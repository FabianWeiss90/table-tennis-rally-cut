// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cli/annotate_command.hpp"

#include "alignment/infrastructure/csv_alignment_writer.hpp"
#include "annotation/application/annotation_session.hpp"
#include "annotation/application/detection_review_source.hpp"
#include "annotation/infrastructure/alignment_review_source.hpp"
#include "annotation/infrastructure/csv_annotation_repository.hpp"
#include "annotation/infrastructure/csv_review_state_store.hpp"
#include "annotation/infrastructure/seeded_annotation_repository.hpp"
#include "cli/proxy_command.hpp"
#include "gui/annotator_app.hpp"
#include "media/application/frame_prefetcher.hpp"
#include "media/infrastructure/caching_media_reader.hpp"
#include "media/infrastructure/ffmpeg_frame_decoder.hpp"
#include "media/infrastructure/ffmpeg_media_probe.hpp"
#include "media/infrastructure/ffmpeg_media_reader.hpp"

#include <format>
#include <iostream>
#include <stdexcept>

namespace ttrally::cli {

AnnotateCommand::AnnotateCommand(CLI::App& app)
    : command_(app.add_subcommand(
          "annotate", "Set exact rally start and end frames, starting from the align output (or "
                      "by hand in the whole video)")) {
    command_->add_option("ORIGINAL", original_, "Untrimmed original video")
        ->required()
        ->check(CLI::ExistingFile);
    command_->add_option("--segments", segments_csv_,
                         "Segments CSV written by `ttrally align`; without it the whole video is "
                         "one gap in which every rally is marked by hand (needs --video-id)")
        ->check(CLI::ExistingFile);
    command_->add_option("--gaps", gaps_csv_, "Gaps CSV (default: <segments>.gaps.csv)");
    command_->add_option("--detections", detections_csv_,
                         "Refine the rallies found by `ttrally detect` instead: they are loaded "
                         "into the labels (until those exist) and the stretches between them "
                         "are the gaps to check; use another --annotations-dir than the labels "
                         "for training (e.g. <work dir>/refined)")
        ->check(CLI::ExistingFile)
        ->excludes("--segments");
    command_->add_option("--video-id", video_id_,
                         "Video id in the label file (default: name of the segments or "
                         "detections CSV)");
    command_->add_option("--annotations-dir", annotations_dir_,
                         "Directory of the label files and the review progress")
        ->capture_default_str();
    command_->add_option("--cache-dir", cache_dir_, "Cache for frame timestamps")
        ->capture_default_str();
    command_->add_option("--decode-backend", decode_backend_,
                         "Video decoding (cpu is fastest for stepping through frames)")
        ->check(CLI::IsMember(media::decode_backend_names()))
        ->capture_default_str();
    command_->add_option("--proxy", proxy_,
                         "Small copy of the video (see `ttrally proxy`) shown instead of the "
                         "original, made first if it is missing or out of date; scrubbing is "
                         "only smooth with it. Empty: the original");
    command_->add_flag("--no-proxy", no_proxy_, "Show the original even if --proxy is given");
    command_->add_option("--display-height", display_height_,
                         "Height frames are decoded at for display")
        ->check(CLI::Range(144, 4320))
        ->capture_default_str();
    command_->add_option("--frame-memory", frame_memory_mb_,
                         "Memory for decoded frames in MB (more allows longer steps back)")
        ->check(CLI::Range(64, 65536))
        ->capture_default_str();
}

int AnnotateCommand::run() {
    const bool aligned = !segments_csv_.empty();
    const bool refining = !detections_csv_.empty();
    if (!aligned && !refining && video_id_.empty()) {
        throw std::runtime_error("--video-id is needed without --segments or --detections");
    }
    if (aligned && gaps_csv_.empty()) {
        gaps_csv_ = alignment::gaps_path_for(segments_csv_);
    }
    if (video_id_.empty()) {
        video_id_ = (refining ? detections_csv_ : segments_csv_).stem().string();
    }

    // Original video: frame rate, frame count and timestamps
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

    // Annotation session with its repositories; when refining, the detected rallies (a cut
    // list named after the video id) are the starting point and the candidates
    annotation::CsvAnnotationRepository annotations(annotations_dir_);
    annotation::CsvAnnotationRepository detections(detections_csv_.parent_path());
    const std::string detections_id = detections_csv_.stem().string();
    annotation::SeededAnnotationRepository refined(annotations, detections, detections_id);
    annotation::AlignmentReviewSource aligned_items(segments_csv_, gaps_csv_);
    annotation::DetectionReviewSource detected_items(detections, detections_id,
                                                     timestamps.frame_count());
    annotation::WholeVideoReviewSource whole_video(timestamps.frame_count());
    annotation::ReviewItemSource& items =
        refining ? static_cast<annotation::ReviewItemSource&>(detected_items)
        : aligned ? static_cast<annotation::ReviewItemSource&>(aligned_items)
                  : whole_video;
    if (refining) {
        std::cout << "Refining the detected rallies: drag their edges on the timeline, add "
                     "missed rallies and check the gaps (R).\n";
    } else if (!aligned) {
        std::cout << "No segments: the whole video is one gap; mark every rally by hand and "
                     "check the gap (R) at the end.\n";
    }
    annotation::CsvReviewStateStore states(annotations_dir_, legacy_state_dir_);
    const Rational fps = timestamps.timeline(info.video->nominal_frame_rate()).nominal_fps();
    annotation::AnnotationRepository& labels =
        refining ? static_cast<annotation::AnnotationRepository&>(refined) : annotations;
    annotation::AnnotationSession session({video_id_, fps, timestamps.frame_count()}, labels,
                                          items, states);

    // Frame access for display: the proxy if there is one (frame n is the original's frame n)
    std::filesystem::path shown = original_;
    media::VideoTimestamps shown_timestamps = timestamps;
    if (!proxy_.empty() && !no_proxy_ && ensure_proxy(original_, timestamps, fps, proxy_,
                                        media::DecodeBackend::Auto, reader, false)) {
        shown = proxy_;
        shown_timestamps = *reader.read(proxy_, {.audio_sample_rate = std::nullopt,
                                                 .video_stream_index = 0})
                                .video_timestamps;
        std::cout << "Showing the proxy " << proxy_.string() << std::endl;
    }
    media::FfmpegFrameDecoderFactory decoders;
    auto decoder = decoders.open(shown, shown_timestamps,
                                 *media::parse_decode_backend(decode_backend_),
                                 {.height = display_height_});
    const std::size_t frame_bytes = media::VideoFrame::bytes_for(decoder->frame_size());
    const std::size_t capacity =
        static_cast<std::size_t>(frame_memory_mb_) * 1024 * 1024 / frame_bytes;
    media::FramePrefetcher frames(std::move(decoder), capacity);

    std::cout << std::format("Labels: {}\n", annotations.file_for(video_id_).string());
    gui::AnnotatorOptions options;
    options.title = (refining ? "ttrally refine - " : "ttrally annotate - ") + video_id_;
    options.refining = refining;
    gui::run_annotator(session, frames, fps, options);
    return 0;
}

} // namespace ttrally::cli
