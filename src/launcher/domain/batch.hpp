// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "launcher/domain/command_form.hpp"
#include "launcher/domain/forms.hpp"
#include "launcher/domain/workspace.hpp"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ttrally::launcher {

/// Which videos a batch runs for.
enum class BatchScope {
    All,     ///< every video of the match day, computed again
    Missing, ///< only the videos without the command's result
};

/// Whether and how the pipeline runs for one game of the match day.
struct PipelineChoice {
    bool included = true;                    ///< ticked to run
    BatchScope scope = BatchScope::Missing; ///< all ticked steps, or only what is missing
};

/// The steps a pipeline can run for every game of a match day, in their order. "shots" finds
/// the rallies of an already cut video from its hard cuts.
inline constexpr std::array<std::string_view, 6> kPipelineSteps{"shots",  "align", "features",
                                                                 "detect", "proxy", "cut"};

/// The steps a pipeline runs unless the user chooses others: shots, features, detect, proxy
/// (cut only when ticked: it needs the rallies refined first).
[[nodiscard]] std::vector<std::string> default_pipeline();

/// Whether a command is meant for the video: an already cut video only finds its rallies from
/// its hard cuts (shots), gets a proxy, is refined and goes into the highlights; the other
/// videos get everything but shots.
[[nodiscard]] bool applies(std::string_view command, const VideoEntry& video);

/// The ticked `steps` (in the order of kPipelineSteps) a pipeline runs for a video, of those
/// that apply to it: with All every one; with Missing those from the first one without its
/// result on (a step that runs makes the results of the later ones stale), except shots and the
/// proxy, which run only if they are missing and make nothing stale.
[[nodiscard]] std::vector<std::string> pipeline_for(std::span<const std::string> steps,
                                                    const VideoEntry& video, BatchScope scope);

/// Per field of the command's form for `video`: whether its proposed value depends on the video
/// itself (its id or original), not only on its match day. The match day's form leaves those out.
[[nodiscard]] std::vector<bool> video_dependent_fields(std::string_view command,
                                                       const VideoEntry& video,
                                                       const WorkspaceSnapshot& workspace);

/// Whether a command can run for all videos of a match day at once (align, features, detect,
/// proxy, cut; not annotate, which needs the user, nor train, which takes all videos anyway).
[[nodiscard]] bool supports_batch(std::string_view command);

/// Whether the command's result exists for the video.
[[nodiscard]] bool step_done(std::string_view command, const VideoEntry& video);

/// Why the command cannot run for the video (e.g. align without a pre-cut video); empty if it
/// can.
[[nodiscard]] std::string missing_input(std::string_view command, const VideoEntry& video);

/// The form `other` (filled in for another video) with the edits made in `edited` (the form of
/// the selected video) to fields that do not depend on the video, i.e. whose unedited value
/// `selected` is the same for both videos. Paths and ids of the other video are kept.
[[nodiscard]] CommandForm carry_over_edits(const CommandForm& edited, const CommandForm& selected,
                                           CommandForm other);

} // namespace ttrally::launcher
