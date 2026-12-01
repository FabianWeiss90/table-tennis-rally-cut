// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cli/shots_command.hpp"

#include "cli/stream_progress_reporter.hpp"
#include "media/infrastructure/caching_media_reader.hpp"
#include "media/infrastructure/ffmpeg_frame_decoder.hpp"
#include "media/infrastructure/ffmpeg_media_probe.hpp"
#include "media/infrastructure/ffmpeg_media_reader.hpp"
#include "shots/infrastructure/csv_shot_files.hpp"

#include <iostream>
#include <stdexcept>

namespace ttrally::cli {

ShotsCommand::ShotsCommand(CLI::App& app)
    : command_(app.add_subcommand(
          "shots", "Find the rallies of a video someone else already cut to its rallies: the "
                   "shots between its hard cuts (for highlights)")) {
    command_->add_option("VIDEO", video_, "The already cut video (or a match's part list)")
        ->required()
        ->check(CLI::ExistingFile);
    command_->add_option("--video-id", video_id_, "Name of the rally file (default: file name)");
    command_->add_option("--out-dir", out_dir_, "Folder of the rally files")
        ->capture_default_str();
    command_->add_option("--cache-dir", cache_dir_, "Cache for frame timestamps")
        ->capture_default_str();
    command_->add_option("--decode-backend", decode_backend_, "Video decoding")
        ->check(CLI::IsMember(media::decode_backend_names()))
        ->capture_default_str();
    command_->add_option("--min-length", min_rally_s_,
                         "Shots shorter than this (seconds) are no rallies")
        ->check(CLI::Range(0.0, 60.0))
        ->capture_default_str();
    command_->add_option("--min-change", min_change_percent_,
                         "Percent of the picture that must change at a cut (lower: also cuts "
                         "where only the players jump)")
        ->check(CLI::Range(0.1, 100.0))
        ->capture_default_str();
    command_->add_option("--contrast", contrast_,
                         "A cut changes this many times more than the frames around it")
        ->check(CLI::Range(1.0, 100.0))
        ->capture_default_str();
}

int ShotsCommand::run() {
    if (video_id_.empty()) {
        video_id_ = video_.stem().string();
    }
    media::FfmpegMediaProbe probe;
    const media::MediaInfo info = probe.probe(video_);
    if (!info.video) {
        throw std::runtime_error(video_.string() + " has no video stream");
    }
    media::FfmpegMediaReader ffmpeg_reader;
    media::CachingMediaReader reader(ffmpeg_reader, cache_dir_);
    std::cout << "Reading frame timestamps...\n";
    const media::VideoTimestamps timestamps =
        *reader.read(video_, {.audio_sample_rate = std::nullopt,
                              .video_stream_index = info.video->index})
             .video_timestamps;
    const Rational fps = timestamps.timeline(info.video->nominal_frame_rate()).nominal_fps();
    media::FfmpegFrameDecoderFactory decoders;
    shots::CsvCutRallyOutput output(out_dir_);
    StreamProgressReporter progress(std::cout);
    shots::HardCutSettings settings;
    settings.min_change = min_change_percent_ / 100.0;
    settings.contrast = contrast_;
    shots::FindCutRallies(decoders, output, progress)
        .run({.video = video_,
              .video_id = video_id_,
              .timestamps = timestamps,
              .fps = fps,
              .backend = *media::parse_decode_backend(decode_backend_),
              .settings = settings,
              .min_rally_s = min_rally_s_});
    return 0;
}

} // namespace ttrally::cli
