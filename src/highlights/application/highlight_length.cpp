// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "highlights/application/highlight_length.hpp"

#include <algorithm>
#include <limits>

namespace ttrally::highlights {

std::vector<double> clip_lengths(const std::vector<HighlightRally>& rallies, HighlightVideo video,
                                 cutting::Margins margins, double fps) {
    std::vector<cutting::TimeSpan> marked;
    if (fps <= 0) {
        return {};
    }
    for (const HighlightRally& rally : rallies) {
        if (video == HighlightVideo::MatchDay ? rally.day : rally.game) {
            marked.push_back({static_cast<double>(rally.start_frame) / fps,
                              static_cast<double>(rally.end_frame + 1) / fps});
        }
    }
    std::vector<double> lengths;
    for (const cutting::CutSection& section :
         cutting::plan_cut(std::move(marked), margins, 0.0,
                           std::numeric_limits<double>::max())) {
        lengths.push_back(section.duration_s());
    }
    return lengths;
}

std::vector<double> ordered_clip_lengths(const std::vector<TimedRally>& rallies,
                                         cutting::Margins margins, bool slow_motions) {
    std::vector<double> lengths;
    std::size_t begin = 0;
    while (begin < rallies.size()) {
        std::size_t end = begin + 1;
        while (end < rallies.size() && rallies[end].game == rallies[begin].game &&
               rallies[end].rally.start_frame > rallies[end - 1].rally.start_frame) {
            ++end;
        }
        std::vector<HighlightRally> run;
        for (std::size_t i = begin; i < end; ++i) {
            HighlightRally rally = rallies[i].rally;
            rally.game = rally.day = true; // all of the run count
            run.push_back(rally);
        }
        const auto own =
            clip_lengths(run, HighlightVideo::Game,
                         game_margins(margins, rallies[begin].already_cut), rallies[begin].fps);
        lengths.insert(lengths.end(), own.begin(), own.end());
        for (const HighlightRally& rally : run) {
            if (slow_motions && rally.slow && rallies[begin].fps > 0) {
                lengths.push_back(static_cast<double>(rally.slow->frame_count() *
                                                      rally.slow->factor) /
                                  rallies[begin].fps);
            }
        }
        begin = end;
    }
    return lengths;
}

double joined_length(std::span<const double> clips, double crossfade_s) {
    double total = 0.0;
    for (std::size_t i = 0; i < clips.size(); ++i) {
        total += clips[i];
        if (i > 0) {
            total -= std::min({std::max(0.0, crossfade_s), clips[i - 1] / 2, clips[i] / 2});
        }
    }
    return total;
}

DayFit fit_match_day(std::span<const GameMarks> games, double max_s, cutting::Margins margins,
                     double crossfade_s) {
    std::size_t most = 0;
    for (const GameMarks& game : games) {
        most = std::max(most, game.selection.rallies().size());
    }
    DayFit fit;
    // One more rally per game always makes the video longer, so the first count too long ends
    // the search
    for (std::size_t count = 1; count <= most; ++count) {
        std::vector<double> clips;
        for (const GameMarks& game : games) {
            HighlightSelection trial = game.selection;
            trial.mark_longest_for_day(count);
            const std::vector<double> own =
                clip_lengths(trial.rallies(), HighlightVideo::MatchDay,
                             game_margins(margins, game.already_cut), game.fps);
            clips.insert(clips.end(), own.begin(), own.end());
        }
        const double length = joined_length(clips, crossfade_s);
        if (length > max_s) {
            break;
        }
        fit = {count, length};
    }
    return fit;
}

} // namespace ttrally::highlights
