// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ttrally::cutting {

/// The rallies a video is cut to, in the label format.
struct CutListChoice {
    std::filesystem::path file; ///< may not exist (nothing detected yet)
    /// "refined detections", "complete annotations", "detections" or "annotations in progress"
    std::string kind;
};

/// The cut lists a video has, the default first: the refined detections (also partly refined),
/// complete annotations, the detections, annotations still in progress.
[[nodiscard]] std::vector<CutListChoice> available_cut_lists(
    const std::filesystem::path& annotations_dir, const std::filesystem::path& refined_dir,
    const std::filesystem::path& detections_dir, const std::string& video_id);

/// The refined detections <refined>/<id>.csv if they exist (also when refining is not finished),
/// else the annotations <annotations>/<id>.csv if they are complete (every segment and gap of
/// the review done), else the detections <detections>/<id>.csv.
[[nodiscard]] CutListChoice choose_cut_list(const std::filesystem::path& annotations_dir,
                                            const std::filesystem::path& refined_dir,
                                            const std::filesystem::path& detections_dir,
                                            const std::string& video_id);

} // namespace ttrally::cutting
