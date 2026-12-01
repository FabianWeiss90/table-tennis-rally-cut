// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "shots/domain/hard_cuts.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ttrally::shots {

double changed_share(std::span<const std::uint8_t> before, std::span<const std::uint8_t> after,
                     int threshold) {
    if (before.size() != after.size() || before.empty()) {
        return 0.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < before.size(); ++i) {
        changed += std::abs(static_cast<int>(before[i]) - static_cast<int>(after[i])) > threshold
                       ? 1
                       : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(before.size());
}

std::vector<std::int64_t> find_hard_cuts(std::span<const double> changes, double fps,
                                         const HardCutSettings& settings) {
    const auto count = static_cast<std::int64_t>(changes.size());
    const auto window =
        std::max<std::int64_t>(1, std::llround(settings.window_s * std::max(fps, 1.0)));
    const auto at = [&](std::int64_t i) { return changes[static_cast<std::size_t>(i)]; };
    std::vector<std::int64_t> cuts;
    for (std::int64_t i = 1; i < count; ++i) {
        const double change = at(i);
        if (change < settings.min_change) {
            continue;
        }
        // The largest of its neighbours (a cut spread over two frames counts once, at its peak)
        if (at(i - 1) > change || (i + 1 < count && at(i + 1) >= change)) {
            continue;
        }
        double sum = 0.0;
        std::int64_t around = 0;
        for (std::int64_t j = std::max<std::int64_t>(1, i - window);
             j <= std::min(count - 1, i + window); ++j) {
            if (j != i) {
                sum += at(j);
                ++around;
            }
        }
        const double usual =
            std::max(settings.quiet_change, around > 0 ? sum / static_cast<double>(around) : 0.0);
        if (change >= settings.contrast * usual) {
            cuts.push_back(i);
        }
    }
    return cuts;
}

std::vector<Shot> shots_between(std::span<const std::int64_t> cuts, std::int64_t frame_count,
                                 std::int64_t min_frames) {
    std::vector<Shot> shots;
    std::int64_t first = 0;
    const auto add = [&](std::int64_t last) {
        if (last >= first && last - first + 1 >= min_frames) {
            shots.push_back({first, last});
        }
    };
    for (const std::int64_t cut : cuts) {
        if (cut <= first || cut >= frame_count) {
            continue;
        }
        add(cut - 1);
        first = cut;
    }
    add(frame_count - 1);
    return shots;
}

} // namespace ttrally::shots
