// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ttrally::cutting {

/// The rallies a video is cut to, in the label format.
struct CutListChoice {
    std::filesystem::path file; ///< may not exist (nothing detected yet)
    /// "refined detections", "refined rallies from cuts", "complete annotations",
    /// "detections", "rallies from cuts" or "annotations in progress"
    std::string kind;
};

/// The cut lists a video has, the default first: the refined detections (also partly refined),
/// complete annotations, the detections, the rallies from the hard cuts of an already cut video
/// (in `shots_dir`, if given), annotations still in progress. Refined rallies of a video with
/// rallies from cuts and no detections are "refined rallies from cuts".
[[nodiscard]] std::vector<CutListChoice> available_cut_lists(
    const std::filesystem::path& annotations_dir, const std::filesystem::path& refined_dir,
    const std::filesystem::path& detections_dir, const std::string& video_id,
    const std::filesystem::path& shots_dir = {});

/// The refined detections <refined>/<id>.csv if they exist (also when refining is not finished),
/// else the annotations <annotations>/<id>.csv if they are complete (every segment and gap of
/// the review done), else the detections <detections>/<id>.csv, else the rallies from cuts
/// <shots>/<id>.csv (if `shots_dir` is given and they exist).
[[nodiscard]] CutListChoice choose_cut_list(const std::filesystem::path& annotations_dir,
                                            const std::filesystem::path& refined_dir,
                                            const std::filesystem::path& detections_dir,
                                            const std::string& video_id,
                                            const std::filesystem::path& shots_dir = {});

} // namespace ttrally::cutting
