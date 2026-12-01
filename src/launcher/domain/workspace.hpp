// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ttrally::launcher {

/// Folder the tool keeps its own files in: one per match day (next to the videos) and one in the
/// library itself for what belongs to all match days (image models, detectors).
inline constexpr std::string_view kWorkFolder = "ttrally-data";
/// Folder of the library's SVG shapes for title backdrops, inside its own work folder.
inline constexpr std::string_view kShapesFolder = "title-shapes";

/// How far the annotation of a video has got.
enum class AnnotationProgress {
    None,       ///< no labels yet
    InProgress, ///< labels exist, but some segments or gaps are not done
    Complete,   ///< every segment and gap is done: usable for training
};

/// Where the training takes a video's labels from.
enum class TrainingLabels {
    None,    ///< neither the labels nor the refined rallies are completely reviewed
    Aligned, ///< the labels set in annotate (from the align candidates)
    Refined, ///< the detections corrected in refine (no complete labels)
};

/// An original video of a match day and how far it has been processed. Paths are absolute.
struct VideoEntry {
    std::string match_day; ///< name of the match day folder
    std::string original;
    std::string video_id;  ///< unique within the match day
    std::string work_dir;  ///< the match day's ttrally-data folder
    std::vector<std::string> cut_candidates; ///< Pre-cut versions (e.g. from Liimba) for align
    bool aligned = false;
    AnnotationProgress annotation = AnnotationProgress::None;
    std::size_t rallies = 0;
    std::string features_model; ///< Image model of the stored features; empty: none
    bool detected = false;
    bool proxy = false; ///< the small copy annotate shows instead of the original exists
    AnnotationProgress refinement = AnnotationProgress::None; ///< of the detections (refine)
    std::vector<std::string> cuts; ///< Cut videos
    std::string scene; ///< e.g. "A": videos of a match day with the same hall and camera position
    /// A match recorded in several files: its parts (absolute, recording order); `original` is
    /// then their part list, read as one video. Empty for a single file.
    std::vector<std::string> parts;
    std::vector<double> part_starts_s; ///< where each part begins on the match's timeline
    /// Already cut to its rallies by someone else (ticked in the launcher): no labels, features
    /// or detections; its rallies come from its hard cuts (shots), only for the highlights.
    bool already_cut = false;
    bool shots = false; ///< its rallies from the hard cuts were found

    /// Unique in the library: "<match day>/<video id>".
    [[nodiscard]] std::string key() const { return match_day + "/" + video_id; }

    /// The complete labels if there are, else the completely refined rallies (as the training
    /// reads them).
    [[nodiscard]] TrainingLabels training_labels() const noexcept {
        if (annotation == AnnotationProgress::Complete) {
            return TrainingLabels::Aligned;
        }
        return refinement == AnnotationProgress::Complete ? TrainingLabels::Refined
                                                          : TrainingLabels::None;
    }
};

/// Everything the launcher shows and suggests.
struct WorkspaceSnapshot {
    std::string library;                ///< the library folder (absolute)
    std::vector<VideoEntry> videos;     ///< sorted by match day, then name
    std::vector<std::string> backbones; ///< Image models for features
    std::vector<std::string> detectors; ///< Trained rally detectors, the newest first
    /// Keys of videos with features and training labels (complete labels or refined rallies)
    std::vector<std::string> trainable;
    std::string uv = "uv";              ///< Program that runs the Python training

    /// The library's own ttrally-data folder.
    [[nodiscard]] std::string shared_dir() const { return library + "/" + std::string(kWorkFolder); }
    /// The library's SVG shapes for title backdrops.
    [[nodiscard]] std::string shapes_dir() const {
        return shared_dir() + "/" + std::string(kShapesFolder);
    }
};

} // namespace ttrally::launcher
