// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "shots/application/find_cut_rallies.hpp"

#include <chrono>
#include <cmath>
#include <format>
#include <stdexcept>

namespace ttrally::shots {

namespace {

constexpr std::int64_t kProgressSteps = 20; ///< progress lines per video (every 5 %)

std::string clock_text(double seconds) {
    const auto total = static_cast<std::int64_t>(seconds);
    return std::format("{}:{:02}:{:05.2f}", total / 3600, total / 60 % 60,
                       seconds - static_cast<double>(total / 60 * 60));
}

} // namespace

CutRallies FindCutRallies::run(const CutRallyRequest& request) {
    const auto started = std::chrono::steady_clock::now();
    auto decoder = decoders_.open(request.video, request.timestamps, request.backend,
                                  {.height = kComparedHeight});
    const std::int64_t count = decoder->frame_count();
    const double fps = request.fps.value();
    if (count <= 0 || fps <= 0) {
        throw std::runtime_error(request.video.string() + " has no frames");
    }
    progress_.report(std::format("Finding the hard cuts of {} ({} frames, decoding with {})...",
                                 request.video.string(), count,
                                 media::to_string(decoder->backend())));

    // changes[i]: from the frame decoded before i (normally i-1) to i
    std::vector<double> changes(static_cast<std::size_t>(count), 0.0);
    std::vector<std::uint8_t> previous;
    const std::int64_t report_step = std::max<std::int64_t>(1, count / kProgressSteps);
    std::int64_t next_report = report_step;
    std::int64_t decoded = 0;
    decoder->decode(0, count - 1, [&](media::VideoFrame&& frame) {
        const auto luma = frame.y();
        if (!previous.empty() && frame.index > 0 && frame.index < count) {
            changes[static_cast<std::size_t>(frame.index)] =
                changed_share(previous, luma, request.settings.pixel_threshold);
        }
        previous.assign(luma.begin(), luma.end());
        ++decoded;
        if (frame.index >= next_report) {
            const std::chrono::duration<double> elapsed =
                std::chrono::steady_clock::now() - started;
            progress_.report(std::format("  {:3} % ({:.1f}x real time)", 100 * frame.index / count,
                                         static_cast<double>(frame.index) / fps /
                                             std::max(elapsed.count(), 1e-3)));
            next_report = (frame.index / report_step + 1) * report_step;
        }
        return true;
    });
    if (decoded == 0) {
        throw std::runtime_error("no frame of " + request.video.string() + " could be decoded");
    }

    CutRallies result{.video_id = request.video_id,
                      .fps = request.fps,
                      .frame_count = count,
                      .cuts = find_hard_cuts(changes, fps, request.settings),
                      .rallies = {}};
    const auto min_frames =
        std::max<std::int64_t>(1, std::llround(request.min_rally_s * fps));
    result.rallies = shots_between(result.cuts, count, min_frames);
    for (const std::int64_t cut : result.cuts) {
        progress_.report(std::format("  cut at frame {} ({}), {:.1f} % of the picture changed",
                                     cut, clock_text(static_cast<double>(cut) / fps),
                                     100.0 * changes[static_cast<std::size_t>(cut)]));
    }
    if (decoded < count) {
        progress_.report(std::format("Warning: {} frames could not be decoded", count - decoded));
    }
    output_.save(result);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    progress_.report(std::format(
        "{} hard cuts, {} rallies (shots of at least {:.1f} s) in {}; done in {:.0f} s ({:.1f}x "
        "real time).",
        result.cuts.size(), result.rallies.size(), request.min_rally_s,
        output_.location(request.video_id), elapsed.count(),
        static_cast<double>(count) / fps / std::max(elapsed.count(), 1e-3)));
    return result;
}

} // namespace ttrally::shots
