// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

// Writing MP4 files with the FFmpeg libraries: the output file, the video encoder (GPU first)
// and the AAC audio encoder. Internal to the infrastructure that writes videos (cut,
// highlights); includes the FFmpeg headers.

#pragma once

#include "cutting/application/video_cutter.hpp"
#include "cutting/domain/color_match.hpp"
#include "cutting/domain/white_balance.hpp"
#include "media/infrastructure/ffmpeg_api.hpp"

extern "C" {
#include <libavutil/audio_fifo.h>
}

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ttrally::cutting {

struct FifoFreer {
    void operator()(AVAudioFifo* fifo) const noexcept { av_audio_fifo_free(fifo); }
};
using FifoPtr = std::unique_ptr<AVAudioFifo, FifoFreer>;

struct OutputCloser {
    void operator()(AVFormatContext* context) const noexcept;
};
using OutputPtr = std::unique_ptr<AVFormatContext, OutputCloser>;

/// The MP4 file being written: created first, its header written once all streams exist.
class Output {
  public:
    /// With `fast_start`, the index (moov) is moved to the front when finished: playable while
    /// downloading, but the whole file is copied once more at the end.
    explicit Output(const std::filesystem::path& path, bool fast_start = true);

    [[nodiscard]] AVStream* add_stream();
    /// The H.264/H.265 stream's header box is built from the parameter sets in its first packet
    /// (Annex B) rather than from the encoder's own copy, which the VAAPI encoder on Mesa gets
    /// wrong; the file header then waits for that packet. H.265 is tagged hvc1, which Apple's
    /// players need.
    void take_parameter_sets_from_stream(AVStream* stream);
    /// Creates the folder and writes the header.
    void open();
    void write(AVPacket& packet);
    void finish();
    [[nodiscard]] AVFormatContext* context() const noexcept { return context_.get(); }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

  private:
    void write_header();
    /// Sets the stream's header box from the packet's parameter sets.
    void take_parameter_sets(const AVPacket& packet);

    std::filesystem::path path_;
    OutputPtr context_;
    bool fast_start_ = true;
    AVStream* waits_for_ = nullptr;         ///< stream whose first packet completes the header
    bool header_written_ = false;
    std::vector<media::ff::PacketPtr> held_; ///< packets of other streams before that one
};

/// Size, frame rate and colours of the video to encode.
struct VideoFormat {
    int width = 0;
    int height = 0;
    AVRational sample_aspect_ratio{0, 1};
    AVRational frame_rate{0, 1};
    bool full_range = false;
    AVColorSpace colorspace = AVCOL_SPC_UNSPECIFIED;
    AVColorPrimaries color_primaries = AVCOL_PRI_UNSPECIFIED;
    AVColorTransferCharacteristic color_trc = AVCOL_TRC_UNSPECIFIED;
};

/// The format of a decoded stream (camera footage is often full range BT.709).
[[nodiscard]] VideoFormat video_format_of(const AVCodecContext& decoder, const AVStream& stream);

/// The format shrunk to at most `max_height` lines (0: unchanged), keeping the picture's shape;
/// both sizes even, as 4:2:0 needs. Never enlarged.
[[nodiscard]] VideoFormat limited_to(VideoFormat format, int max_height);

class EncoderWatchdog;

/// Settings beyond the bit rate, for videos made for other uses than watching (e.g. proxies).
struct EncoderTuning {
    int keyframe_interval = 0; ///< frames from one keyframe to the next; 0: every 2 s
    int quantizer = 0;         ///< constant quantizer (2 best .. 31) instead of the bit rate; 0: off
    int threads = 1;           ///< 0: one per core (software encoders)
};

class VideoEncoder {
  public:
    /// The encoder, or nullopt if it is missing or cannot be opened on this machine.
    static std::optional<VideoEncoder> open(const std::string& name, const VideoFormat& format,
                                            std::int64_t bitrate,
                                            const EncoderTuning& tuning = {});

    [[nodiscard]] AVCodecContext* context() const noexcept { return context_.get(); }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    /// Converts a frame (any software pixel format and size; scaled to the encoder's) to what
    /// the encoder takes and sends it with the given pts (in the encoder's time base: 1 / frame
    /// rate).
    /// With `curves`, the colours are corrected after the conversion.
    void send(const AVFrame& frame, std::int64_t pts, const ToneCurves* curves = nullptr);
    /// Writes the packets the encoder has ready; with flush, also the delayed ones.
    void drain(AVStream* stream, Output& output, bool flush);

    /// From now on a call into the encoder (send, drain) that does not return within
    /// kEncoderHangTimeout means the driver hangs (h264_vaapi on Mesa did); the
    /// process then prints `advice` to stderr, removes the unfinished `output` and exits with
    /// kEncoderHangExitCode, since the hanging call can neither be cancelled nor recovered from.
    void exit_on_hang(std::string advice, std::filesystem::path output);

  private:
    bool create_hardware_frames(AVHWDeviceType type, AVPixelFormat hardware_format);
    media::ff::FramePtr convert(const AVFrame& decoded);

    std::string name_;
    media::ff::CodecPtr context_;
    media::ff::BufferPtr device_;
    media::ff::BufferPtr frames_; ///< GPU frame pool for hardware encoders that need uploads
    AVPixelFormat software_format_ = AV_PIX_FMT_YUV420P;
    media::ff::SwsPtr scaler_;
    std::shared_ptr<EncoderWatchdog> watchdog_; ///< shared: the encoder is movable
};

/// Exit code of a process whose video encoder hung (see VideoEncoder::exit_on_hang).
inline constexpr int kEncoderHangExitCode = 3;

/// Opens the requested encoder, or with "auto" the first of the codec that works (GPU first).
/// The bit rate is the requested one, else chosen by resolution and frame rate. If the encoder
/// hangs later, the process ends with advice for another bit rate and `output` is removed (see
/// VideoEncoder::exit_on_hang). Throws media::MediaError if none opens.
[[nodiscard]] VideoEncoder open_video_encoder(const CutOptions& options, const VideoFormat& format,
                                              const std::filesystem::path& output,
                                              ProgressReporter& progress);

/// Corrects the colours of an 8-bit YUV 4:2:0 frame (planar or NV12) in place by curves on red,
/// green and blue; other formats are left as they are. `format` describes its YUV
/// values.
void apply_curves(AVFrame& frame, const ToneCurves& curves, YuvFormat format);

/// How the YUV values of a frame relate to RGB (BT.601 for standard definition, else BT.709).
[[nodiscard]] YuvFormat yuv_format_of(const AVFrame& frame);

/// AAC audio, fed through a FIFO because the encoder takes fixed-size frames.
class AudioEncoder {
  public:
    /// Encodes at the given rate and channel layout; frames passed to append() have the sample
    /// format `input_format` (converted if it is not planar float).
    AudioEncoder(int sample_rate, const AVChannelLayout& layout, AVSampleFormat input_format);

    [[nodiscard]] AVCodecContext* context() const noexcept { return context_.get(); }
    [[nodiscard]] int channels() const noexcept { return context_->ch_layout.nb_channels; }

    /// Appends samples [first, first + count) of a decoded frame.
    void append(const AVFrame& frame, int first, int count);
    /// Appends `count` samples of planar float audio, one pointer per channel.
    void append_planar(const float* const* planes, int count);
    /// Sends complete encoder frames from the FIFO (and the rest at the end).
    void send_ready(bool final);

  private:
    media::ff::CodecPtr context_;
    media::ff::SwrPtr resampler_;
    FifoPtr fifo_;
    std::int64_t samples_sent_ = 0;
};

/// Writes all packets an encoder has ready; with flush, also the delayed ones.
void drain(AVCodecContext* encoder, AVStream* stream, Output& output, bool flush);

/// Adds a stream for an encoder's packets to the output (for H.264/H.265 with the header box
/// built from the stream, see Output::take_parameter_sets_from_stream).
[[nodiscard]] AVStream* add_encoded_stream(Output& output, const AVCodecContext& encoder);

/// Options an encoder is always opened with (driver workarounds), e.g. rate control for
/// h264_vaapi.
[[nodiscard]] std::vector<std::pair<std::string, std::string>>
encoder_settings(const std::string& encoder);

/// The encoder's name with those options ("h264_vaapi rc_mode=CBR aud=1"), so that what was
/// learnt about one setting is not applied to another.
[[nodiscard]] std::string encoder_label(const std::string& encoder);

/// H.264 and H.265 encoders are opened without a global header: they repeat their parameter
/// sets in the stream, and the output builds its header box from those.
[[nodiscard]] bool writes_parameter_sets_in_stream(const AVCodec& codec);

} // namespace ttrally::cutting
