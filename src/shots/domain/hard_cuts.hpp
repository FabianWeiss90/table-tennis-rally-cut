// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace ttrally::shots {

/// How hard cuts are told apart from movement in the picture. A hard cut changes much of the
/// picture from one frame to the next, at once: between two shots of another camera everything,
/// between two rallies filmed by the same fixed camera at least the players, who jump to other
/// places. Within a shot, consecutive frames differ only a little (players and ball move a few
/// pixels).
struct HardCutSettings {
    /// Luma steps (0-255) a pixel of the small picture must change by to count as changed;
    /// above compression noise and flicker.
    int pixel_threshold = 20;
    /// Share of the pixels that must change at a cut (players jumping to other places change a
    /// few percent of the picture).
    double min_change = 0.015;
    /// A cut changes at least this many times more than the frames around it do on average.
    double contrast = 4.0;
    /// The smallest average change around a frame assumed (a still picture would otherwise make
    /// any flicker a cut).
    double quiet_change = 0.002;
    /// Seconds before and after a frame whose changes are compared with it.
    double window_s = 0.5;
};

/// Share of the pixels (0-1) that differ by more than `threshold` between two pictures of the
/// same size (luma planes); 0 if their sizes differ or they are empty.
[[nodiscard]] double changed_share(std::span<const std::uint8_t> before,
                                   std::span<const std::uint8_t> after, int threshold);

/// The frames that start a new shot. `changes[i]` is the change from frame i-1 to frame i
/// (changed_share; changes[0] is ignored). A frame starts a shot if its change is at least
/// min_change, `contrast` times the mean change of the frames within window_s around it, and
/// the largest of its neighbours. Sorted ascending.
[[nodiscard]] std::vector<std::int64_t> find_hard_cuts(std::span<const double> changes, double fps,
                                                       const HardCutSettings& settings = {});

/// A stretch of frames between two cuts, [first, last].
struct Shot {
    std::int64_t first = 0;
    std::int64_t last = 0;

    [[nodiscard]] std::int64_t frame_count() const noexcept { return last - first + 1; }
    friend bool operator==(const Shot&, const Shot&) = default;
};

/// The shots of a video of `frame_count` frames cut at `cuts` (sorted, as find_hard_cuts gives
/// them), without those shorter than `min_frames` (e.g. a flash or a title of a moment).
[[nodiscard]] std::vector<Shot> shots_between(std::span<const std::int64_t> cuts,
                                              std::int64_t frame_count, std::int64_t min_frames);

} // namespace ttrally::shots
