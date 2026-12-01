// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "launcher/domain/batch.hpp"

#include <algorithm>
#include <array>

namespace ttrally::launcher {

namespace {

constexpr std::string_view kOutputFlag = "--out";
constexpr std::string_view kProxyStep = "proxy";
constexpr std::string_view kShotsStep = "shots";
/// Commands only for videos that were not already cut (they need the untrimmed original).
constexpr std::array<std::string_view, 5> kOriginalOnly{"align", "annotate", "features", "detect",
                                                        "cut"};

const Field* find(const CommandForm& form, const Field& like) {
    const auto it = std::ranges::find_if(form.fields, [&](const Field& field) {
        return field.flag == like.flag && field.label == like.label;
    });
    return it == form.fields.end() ? nullptr : &*it;
}

} // namespace

bool supports_batch(std::string_view command) {
    return std::ranges::find(kPipelineSteps, command) != kPipelineSteps.end();
}

bool applies(std::string_view command, const VideoEntry& video) {
    if (command == kShotsStep) {
        return video.already_cut;
    }
    return !video.already_cut || std::ranges::find(kOriginalOnly, command) == kOriginalOnly.end();
}

bool step_done(std::string_view command, const VideoEntry& video) {
    if (command == kShotsStep) {
        return video.shots;
    }
    if (command == "align") {
        return video.aligned;
    }
    if (command == "features") {
        return !video.features_model.empty();
    }
    if (command == "detect") {
        return video.detected;
    }
    if (command == "proxy") {
        return video.proxy;
    }
    if (command == "cut") {
        return !video.cuts.empty();
    }
    return false;
}

std::string missing_input(std::string_view command, const VideoEntry& video) {
    if (!applies(command, video)) {
        return video.already_cut ? "already cut" : "not already cut";
    }
    if (command == "align" && video.cut_candidates.empty()) {
        return "no pre-cut video";
    }
    if (command == "cut" && video.annotation == AnnotationProgress::None && !video.detected) {
        return "no labels or detections";
    }
    return {};
}

std::vector<std::string> default_pipeline() { return {"shots", "features", "detect", "proxy"}; }

std::vector<std::string> pipeline_for(std::span<const std::string> steps, const VideoEntry& video,
                                      BatchScope scope) {
    std::vector<std::string> planned;
    bool stale = false; // an earlier step runs, so this one's result is out of date
    for (const std::string_view step : kPipelineSteps) {
        if (std::ranges::find(steps, step) == steps.end() || !applies(step, video)) {
            continue;
        }
        // The proxy and the shots depend only on the video, and nothing depends on them
        const bool independent = step == kProxyStep || step == kShotsStep;
        if (scope == BatchScope::All || (stale && !independent) || !step_done(step, video)) {
            planned.emplace_back(step);
            stale = stale || !independent;
        }
    }
    return planned;
}

std::vector<bool> video_dependent_fields(std::string_view command, const VideoEntry& video,
                                         const WorkspaceSnapshot& workspace) {
    // Another video of the same match day: what differs follows from the video itself
    VideoEntry other = video;
    other.video_id += "\x01other";
    other.original += "\x01other";
    const auto named = [command](const std::vector<CommandForm>& forms) {
        const auto it = std::ranges::find(forms, command, &CommandForm::name);
        return it == forms.end() ? CommandForm{} : *it;
    };
    const CommandForm mine = named(forms_for(video, workspace));
    const CommandForm theirs = named(forms_for(other, workspace));
    std::vector<bool> dependent;
    for (const Field& field : mine.fields) {
        const Field* same = find(theirs, field);
        // One output file for every game would be overwritten by each: always the game's own
        const bool own_output = field.flag == kOutputFlag;
        dependent.push_back(same == nullptr || same->value != field.value || own_output);
    }
    return dependent;
}

CommandForm carry_over_edits(const CommandForm& edited, const CommandForm& selected,
                             CommandForm other) {
    other.program_path = edited.program_path;
    for (Field& field : other.fields) {
        const Field* edit = find(edited, field);
        const Field* unedited = find(selected, field);
        if (edit != nullptr && unedited != nullptr && unedited->value == field.value) {
            field.value = edit->value;
        }
    }
    return other;
}

} // namespace ttrally::launcher
