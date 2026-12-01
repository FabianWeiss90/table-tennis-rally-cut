// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cutting/infrastructure/cut_list_choice.hpp"

#include "annotation/infrastructure/csv_review_state_store.hpp"

#include <algorithm>

namespace ttrally::cutting {

namespace {

/// The labels of a video are complete once every segment and gap of its review is done.
bool labels_complete(const std::filesystem::path& annotations_dir, const std::string& video_id) {
    if (!std::filesystem::exists(annotations_dir / (video_id + ".csv"))) {
        return false;
    }
    const auto statuses = annotation::CsvReviewStateStore(annotations_dir).load(video_id);
    return !statuses.empty() && std::ranges::none_of(statuses, [](const auto& entry) {
        return entry.second == annotation::ReviewStatus::Open;
    });
}

} // namespace

std::vector<CutListChoice> available_cut_lists(const std::filesystem::path& annotations_dir,
                                               const std::filesystem::path& refined_dir,
                                               const std::filesystem::path& detections_dir,
                                               const std::string& video_id,
                                               const std::filesystem::path& shots_dir) {
    const std::string file = video_id + ".csv";
    std::vector<CutListChoice> lists;
    const bool detected = std::filesystem::exists(detections_dir / file);
    const bool from_cuts = !shots_dir.empty() && std::filesystem::exists(shots_dir / file);
    // Refined rallies first: what the user corrected for this video, even if only partly
    if (std::filesystem::exists(refined_dir / file)) {
        lists.push_back({refined_dir / file, from_cuts && !detected ? "refined rallies from cuts"
                                                                    : "refined detections"});
    }
    const bool complete = labels_complete(annotations_dir, video_id);
    if (complete) {
        lists.push_back({annotations_dir / file, "complete annotations"});
    }
    if (detected) {
        lists.push_back({detections_dir / file, "detections"});
    }
    if (from_cuts) {
        lists.push_back({shots_dir / file, "rallies from cuts"});
    }
    if (!complete && std::filesystem::exists(annotations_dir / file)) {
        lists.push_back({annotations_dir / file, "annotations in progress"});
    }
    return lists;
}

CutListChoice choose_cut_list(const std::filesystem::path& annotations_dir,
                              const std::filesystem::path& refined_dir,
                              const std::filesystem::path& detections_dir,
                              const std::string& video_id,
                              const std::filesystem::path& shots_dir) {
    const auto lists =
        available_cut_lists(annotations_dir, refined_dir, detections_dir, video_id, shots_dir);
    // Annotations in progress only when chosen: they would leave out unmarked rallies
    if (!lists.empty() && lists.front().kind != "annotations in progress") {
        return lists.front();
    }
    return {detections_dir / (video_id + ".csv"), "detections"};
}

} // namespace ttrally::cutting
