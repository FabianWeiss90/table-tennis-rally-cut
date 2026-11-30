// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "proxy/infrastructure/ffmpeg_proxy_writer.hpp"

#include "cutting/infrastructure/ffmpeg_encoding.hpp"
#include "media/application/media_error.hpp"
#include "media/infrastructure/ffmpeg_api.hpp"

#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <system_error>

namespace ttrally::proxy {

namespace {

namespace ff = media::ff;

constexpr const char* kEncoder = "mpeg4";
/// Frames from one keyframe to the next: at most this many are decoded to show any frame.
constexpr int kKeyframeInterval = 10;
/// MPEG-4 quantizer (2 best .. 31): clearly sharp at 540p, about 1-2 GB per hour at 60 fps.
constexpr int kQuantizer = 5;
constexpr const char* kPartialSuffix = ".part";

/// The colour tags of the original's video stream (the proxy's frames keep its colour matrix).
cutting::VideoFormat colours_of(const std::filesystem::path& original) {
    cutting::VideoFormat format;
    const ff::FormatPtr input = ff::open_input(original);
    const int index = av_find_best_stream(input.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index >= 0) {
        const AVCodecParameters& parameters = *input->streams[index]->codecpar;
        format.colorspace = parameters.color_space;
        format.color_primaries = parameters.color_primaries;
        format.color_trc = parameters.color_trc;
    }
    return format;
}

/// Writes one section: frames numbered from the section's first frame.
class FfmpegSectionWriter final : public ProxyWriter {
  public:
    FfmpegSectionWriter(const std::filesystem::path& path, const cutting::VideoFormat& format,
                        std::int64_t first_frame)
        : next_pts_(first_frame) {
        encoder_ = cutting::VideoEncoder::open(
            kEncoder, format, 0,
            {.keyframe_interval = kKeyframeInterval, .quantizer = kQuantizer, .threads = 0});
        if (!encoder_) {
            throw media::MediaError("FFmpeg's MPEG-4 encoder cannot be opened");
        }
        output_.emplace(path, false); // no fast start: it would copy the file once more
        stream_ = cutting::add_encoded_stream(*output_, *encoder_->context());
        output_->open();

        frame_ = ff::make_frame();
        frame_->format = AV_PIX_FMT_YUV420P;
        frame_->width = format.width;
        frame_->height = format.height;
        frame_->color_range = AVCOL_RANGE_MPEG;
        frame_->colorspace = format.colorspace;
        frame_->color_primaries = format.color_primaries;
        frame_->color_trc = format.color_trc;
    }

    void write(const media::VideoFrame& frame) override {
        // The encoder converts (copies) the frame, so pointing at its planes is enough
        auto* planes = const_cast<std::uint8_t*>(frame.planes.data());
        const auto luma = static_cast<std::size_t>(frame.size.width) *
                          static_cast<std::size_t>(frame.size.height);
        frame_->data[0] = planes;
        frame_->data[1] = planes + luma;
        frame_->data[2] = planes + luma + luma / 4;
        frame_->linesize[0] = frame.size.width;
        frame_->linesize[1] = frame.chroma_width();
        frame_->linesize[2] = frame.chroma_width();
        encoder_->send(*frame_, next_pts_++);
        encoder_->drain(stream_, *output_, false);
    }

    void finish() override {
        encoder_->drain(stream_, *output_, true);
        output_->finish();
        output_.reset(); // closes the file
    }

  private:
    std::optional<cutting::VideoEncoder> encoder_;
    std::optional<cutting::Output> output_;
    AVStream* stream_ = nullptr;
    ff::FramePtr frame_;
    std::int64_t next_pts_;
};

/// The single video stream of a section file.
struct SectionInput {
    ff::FormatPtr format;
    AVStream* stream = nullptr;
};

SectionInput open_section(const std::filesystem::path& path) {
    SectionInput input{ff::open_input(path), nullptr};
    if (input.format->nb_streams != 1) {
        throw media::MediaError(path.string() + " is not a proxy section");
    }
    input.stream = input.format->streams[0];
    return input;
}

class FfmpegProxyFile final : public ProxyFile {
  public:
    FfmpegProxyFile(const std::filesystem::path& original, std::filesystem::path proxy,
                    media::FrameSize size, Rational fps)
        : proxy_(std::move(proxy)), partial_(proxy_.string() + kPartialSuffix),
          frame_time_{static_cast<int>(fps.den), static_cast<int>(fps.num)} {
        format_ = colours_of(original);
        format_.width = size.width;
        format_.height = size.height;
        format_.sample_aspect_ratio = {1, 1};
        format_.frame_rate = {static_cast<int>(fps.num), static_cast<int>(fps.den)};
        format_.full_range = false; // decoded frames are converted to limited range
    }

    ~FfmpegProxyFile() override {
        std::error_code ignored;
        for (const auto& [index, first_frame] : first_frames_) {
            std::filesystem::remove(section_path(index), ignored);
        }
        std::filesystem::remove(partial_, ignored);
    }

    FfmpegProxyFile(const FfmpegProxyFile&) = delete;
    FfmpegProxyFile& operator=(const FfmpegProxyFile&) = delete;

    std::unique_ptr<ProxyWriter> section(std::size_t index, std::int64_t first_frame) override {
        {
            const std::lock_guard lock(mutex_);
            first_frames_[index] = first_frame;
        }
        std::filesystem::create_directories(proxy_.parent_path().empty() ? "."
                                                                         : proxy_.parent_path());
        return std::make_unique<FfmpegSectionWriter>(section_path(index), format_, first_frame);
    }

    void join(std::size_t count) override {
        {
            cutting::Output output(partial_, false);
            AVStream* stream = nullptr;
            for (std::size_t index = 0; index < count; ++index) {
                SectionInput input = open_section(section_path(index));
                if (stream == nullptr) {
                    stream = output.add_stream();
                    ff::check(avcodec_parameters_copy(stream->codecpar, input.stream->codecpar),
                              "proxy stream");
                    stream->codecpar->codec_tag = 0;
                    stream->time_base = frame_time_;
                    output.open();
                }
                copy_packets(input, first_frames_.at(index), stream, output);
            }
            output.finish();
        } // closes the file before it is renamed
        std::filesystem::rename(partial_, proxy_);
    }

  private:
    [[nodiscard]] std::filesystem::path section_path(std::size_t index) const {
        return proxy_.string() + std::format(".section{}", index);
    }

    /// Copies a section's packets, moved so that its first frame is at `first_frame`.
    void copy_packets(SectionInput& input, std::int64_t first_frame, AVStream* stream,
                      cutting::Output& output) const {
        auto packet = ff::make_packet();
        std::optional<std::int64_t> shift;
        while (av_read_frame(input.format.get(), packet.get()) >= 0) {
            av_packet_rescale_ts(packet.get(), input.stream->time_base, stream->time_base);
            if (!shift) {
                // The section file starts at 0 whatever its first frame was
                const std::int64_t start =
                    packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
                shift = av_rescale_q(first_frame, frame_time_, stream->time_base) - start;
            }
            if (packet->pts != AV_NOPTS_VALUE) {
                packet->pts += *shift;
            }
            if (packet->dts != AV_NOPTS_VALUE) {
                packet->dts += *shift;
            }
            packet->stream_index = stream->index;
            packet->pos = -1;
            output.write(*packet);
            av_packet_unref(packet.get());
        }
    }

    std::filesystem::path proxy_;
    std::filesystem::path partial_;
    AVRational frame_time_;
    cutting::VideoFormat format_;
    std::mutex mutex_;
    std::map<std::size_t, std::int64_t> first_frames_;
};

} // namespace

std::unique_ptr<ProxyFile> FfmpegProxyFileFactory::create(const std::filesystem::path& original,
                                                          const std::filesystem::path& proxy,
                                                          media::FrameSize size, Rational fps) {
    return std::make_unique<FfmpegProxyFile>(original, proxy, size, fps);
}

bool proxy_is_current(const std::filesystem::path& original, const std::filesystem::path& proxy,
                      std::int64_t frame_count, media::MediaReader& reader) {
    std::error_code error;
    const auto proxy_time = std::filesystem::last_write_time(proxy, error);
    if (error) {
        return false;
    }
    const auto original_time = std::filesystem::last_write_time(original, error);
    if (error || proxy_time < original_time) {
        return false;
    }
    try {
        const auto content = reader.read(proxy, {.audio_sample_rate = std::nullopt,
                                                 .video_stream_index = 0});
        return content.video_timestamps &&
               content.video_timestamps->frame_count() == frame_count;
    } catch (const media::MediaError&) {
        return false; // unreadable: made again
    }
}

} // namespace ttrally::proxy
