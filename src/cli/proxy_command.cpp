// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cli/proxy_command.hpp"

#include "cli/stream_progress_reporter.hpp"
#include "media/infrastructure/caching_media_reader.hpp"
#include "media/infrastructure/ffmpeg_frame_decoder.hpp"
#include "media/infrastructure/ffmpeg_media_probe.hpp"
#include "media/infrastructure/ffmpeg_media_reader.hpp"
#include "proxy/application/make_proxy.hpp"
#include "proxy/infrastructure/ffmpeg_proxy_writer.hpp"

#include <format>
#include <iostream>
#include <stdexcept>

namespace ttrally::cli {

bool ensure_proxy(const std::filesystem::path& original, const media::VideoTimestamps& timestamps,
                  Rational fps, const std::filesystem::path& proxy, media::DecodeBackend backend,
                  media::MediaReader& reader, bool force, std::size_t parallel,
                  std::size_t cpu_helpers) {
    const std::int64_t count = timestamps.frame_count();
    if (!force && proxy::proxy_is_current(original, proxy, count, reader)) {
        std::cout << "The proxy is up to date: " << proxy.string() << std::endl;
        return true;
    }
    media::FfmpegFrameDecoderFactory decoders;
    proxy::FfmpegProxyFileFactory files;
    StreamProgressReporter progress(std::cout);
    proxy::MakeProxy(decoders, files, progress)
        .run({.original = original, .timestamps = timestamps, .fps = fps, .proxy = proxy,
              .backend = backend, .decoders = parallel, .cpu_helpers = cpu_helpers});
    if (!proxy::proxy_is_current(original, proxy, count, reader)) {
        std::cout << std::format("Warning: the proxy {} does not have the original's {} frames; "
                                 "it is not used\n",
                                 proxy.string(), count)
                  << std::flush;
        return false;
    }
    return true;
}

ProxyCommand::ProxyCommand(CLI::App& app)
    : command_(app.add_subcommand(
          "proxy", "Make a small copy of a video (540p, a keyframe every few frames) that "
                   "annotate shows instead of the original, so that scrubbing is smooth")) {
    command_->add_option("VIDEO", original_, "Original video (or a match's part list)")
        ->required()
        ->check(CLI::ExistingFile);
    command_->add_option("--out", out_, "Proxy file (MP4)")->required();
    command_->add_option("--cache-dir", cache_dir_, "Cache for frame timestamps")
        ->capture_default_str();
    command_->add_option("--decode-backend", decode_backend_, "Video decoding of the original")
        ->check(CLI::IsMember(media::decode_backend_names()))
        ->capture_default_str();
    command_->add_flag("--force", force_, "Make it again even if it is up to date");
    command_->add_option("--parallel", decoders_,
                         "Decoders working at the same time (with --decode-backend), each on its "
                         "own 20 s section of the video")
        ->check(CLI::Range(1, 32))
        ->capture_default_str();
    command_->add_option("--cpu-helpers", cpu_helpers_,
                         "Software decoders added when the others run on the GPU")
        ->check(CLI::Range(0, 32))
        ->capture_default_str();
}

int ProxyCommand::run() {
    media::FfmpegMediaProbe probe;
    const media::MediaInfo info = probe.probe(original_);
    if (!info.video) {
        throw std::runtime_error(original_.string() + " has no video stream");
    }
    media::FfmpegMediaReader ffmpeg_reader;
    media::CachingMediaReader reader(ffmpeg_reader, cache_dir_);
    std::cout << "Reading frame timestamps...\n";
    const media::VideoTimestamps timestamps =
        *reader.read(original_, {.audio_sample_rate = std::nullopt,
                                 .video_stream_index = info.video->index})
             .video_timestamps;
    const Rational fps = timestamps.timeline(info.video->nominal_frame_rate()).nominal_fps();
    return ensure_proxy(original_, timestamps, fps, out_,
                        *media::parse_decode_backend(decode_backend_), reader, force_, decoders_,
                        cpu_helpers_)
               ? 0
               : 1;
}

} // namespace ttrally::cli
