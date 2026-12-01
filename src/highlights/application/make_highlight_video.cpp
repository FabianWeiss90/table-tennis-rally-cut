// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "highlights/application/make_highlight_video.hpp"

#include "cutting/domain/resolution.hpp"
#include "cutting/application/section_planning.hpp"
#include "highlights/application/highlight_length.hpp"
#include "media/application/media_error.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <format>
#include <stdexcept>

namespace ttrally::highlights {

MakeHighlightVideo::MakeHighlightVideo(media::MediaProbe& probe, media::MediaReader& reader,
                                       HighlightStore& store, HighlightRenderer& renderer,
                                       ProgressReporter& progress)
    : probe_(probe), reader_(reader), store_(store), renderer_(renderer), progress_(progress) {}

namespace {

/// A marked rally of a game in the order of the video.
struct OrderedRally {
    const StoredHighlights* game;
    std::string id;
    HighlightRally rally;
};

/// Runs of rallies that can share clips: one game, rising in time (margins that overlap are
/// merged within a run only, so a chosen order is kept).
std::vector<std::vector<OrderedRally>> runs_of(const std::vector<OrderedRally>& rallies) {
    std::vector<std::vector<OrderedRally>> runs;
    for (const OrderedRally& rally : rallies) {
        const bool continues = !runs.empty() && runs.back().back().id == rally.id &&
                               runs.back().back().rally.start_frame < rally.rally.start_frame;
        if (!continues) {
            runs.emplace_back();
        }
        runs.back().push_back(rally);
    }
    return runs;
}

} // namespace

MakeHighlightsResult MakeHighlightVideo::execute(const MakeHighlightsRequest& request) {
    if (request.slow_motion_only) {
        return slow_motion_preview(request);
    }
    const auto started = std::chrono::steady_clock::now();
    const bool match_day = !request.video_id.has_value();
    std::vector<std::string> ids =
        match_day ? store_.games() : std::vector<std::string>{*request.video_id};
    const std::optional<TitleLayout> layout =
        match_day ? std::optional(store_.match_day_layout()) : std::nullopt;
    const Title match =
        store_.match_title().value_or(default_match_title(request.match_day_name));
    std::map<std::string, StoredHighlights> games;
    for (const std::string& id : ids) {
        std::optional<StoredHighlights> game = store_.load(id);
        if (!game) {
            throw std::invalid_argument("no highlights are marked for " + id);
        }
        games.emplace(id, std::move(*game));
    }
    if (match_day) { // the games in the chosen order, else in the order they were recorded
        std::map<std::string, std::int64_t> recorded;
        for (const auto& [id, game] : games) {
            recorded[id] = probe_.probe(game.video).recorded_at_s;
        }
        std::ranges::stable_sort(ids, {}, [&](const std::string& id) { return recorded[id]; });
        ids = apply_game_order(ids, store_.game_order());
    }
    std::vector<RallyKey> chronological;
    std::map<std::pair<std::string, std::int64_t>, HighlightRally> marked;
    for (const std::string& id : ids) {
        for (const HighlightRally& rally : games.at(id).rallies) {
            if (match_day ? rally.day : rally.game) {
                chronological.push_back({id, rally.start_frame});
                marked[{id, rally.start_frame}] = rally;
            }
        }
    }
    std::vector<OrderedRally> ordered;
    for (const RallyKey& key :
         apply_order(chronological, store_.rally_order(match_day ? "" : ids.front()))) {
        ordered.push_back({&games.at(key.game), key.game, marked.at({key.game, key.start_frame})});
    }
    if (ordered.empty()) {
        throw std::invalid_argument(match_day ? "no match day highlights are marked"
                                              : "no game highlights are marked for " + ids.front());
    }
    MakeHighlightsResult result;
    result.rallies = ordered.size();
    std::vector<Clip> clips;
    std::map<std::string, GameTimeline> timelines;
    for (const auto& run : runs_of(ordered)) {
        const std::string& id = run.front().id;
        if (!timelines.contains(id)) {
            timelines.emplace(id, timeline_of(*run.front().game));
        }
        if (std::ranges::find(result.games, id) == result.games.end()) {
            result.games.push_back(id);
        }
        std::vector<HighlightRally> rallies;
        for (const OrderedRally& rally : run) {
            rallies.push_back(rally.rally);
        }
        std::vector<Clip> own =
            clips_of(*run.front().game, rallies, timelines.at(id), layout, match, request);
        if (request.slow_motions) {
            own = with_slow_motions(std::move(own), rallies, timelines.at(id));
        }
        clips.insert(clips.end(), own.begin(), own.end());
    }
    progress_.report(std::format("{} rallies of {} game(s) in {} clips", result.rallies,
                                 result.games.size(), clips.size()));
    result.clips = clips.size();
    RenderOptions render = request.render;
    if (render.font.empty()) {
        render.font = store_.title_font();
    }
    result.output = request.output;
    if (request.resolution_in_name) {
        // The video takes the size of the first clip's video
        const media::MediaInfo info = probe_.probe(clips.front().video);
        result.output = cutting::with_resolution(
            request.output, cutting::output_height(info.video ? info.video->height : 0,
                                                   render.encoding.max_height));
    }
    result.render = renderer_.render(clips, result.output, render, progress_);
    result.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return result;
}

MakeHighlightsResult MakeHighlightVideo::slow_motion_preview(const MakeHighlightsRequest& request) {
    const auto started = std::chrono::steady_clock::now();
    const RallyKey& key = *request.slow_motion_only;
    const std::optional<StoredHighlights> game = store_.load(key.game);
    if (!game) {
        throw std::invalid_argument("no highlights are marked for " + key.game);
    }
    const auto rally = std::ranges::find(game->rallies, key.start_frame,
                                         &HighlightRally::start_frame);
    if (rally == game->rallies.end() || !rally->slow) {
        throw std::invalid_argument(std::format("rally at frame {} of {} has no slow motion",
                                                key.start_frame, key.game));
    }
    const GameTimeline timeline = timeline_of(*game);
    // The rally's own clip, from which the slow motion is taken right after it
    const Clip whole{.video = game->video,
                     .start_s = timeline.timeline.frame_to_time(rally->start_frame),
                     .end_s = timeline.timeline.frame_to_time(rally->end_frame) + 1.0,
                     .titles = {}};
    std::vector<Clip> clips = with_slow_motions({whole}, {*rally}, timeline);
    clips.erase(clips.begin()); // the slow motion only
    progress_.report(std::format("Slow motion of rally at {} of {}", key.start_frame, key.game));
    MakeHighlightsResult result;
    result.rallies = 1;
    result.clips = clips.size();
    result.games = {key.game};
    result.output = request.output;
    RenderOptions render = request.render;
    render.crossfade_s = 0.0;
    result.render = renderer_.render(clips, result.output, render, progress_);
    result.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return result;
}

std::vector<Clip> MakeHighlightVideo::with_slow_motions(std::vector<Clip> clips,
                                                        const std::vector<HighlightRally>& rallies,
                                                        const GameTimeline& timeline) {
    const double frame_duration = 1.0 / timeline.timeline.nominal_fps().value();
    std::vector<Clip> result;
    for (const Clip& clip : clips) {
        result.push_back(clip);
        for (const HighlightRally& rally : rallies) {
            const double start = timeline.timeline.frame_to_time(rally.start_frame);
            if (!rally.slow || start < clip.start_s || start >= clip.end_s) {
                continue; // no slow motion, or another clip's rally
            }
            const SlowMotion& slow = *rally.slow;
            const std::int64_t last = std::min(slow.end_frame, timeline.frames - 1);
            const std::int64_t first = std::clamp<std::int64_t>(slow.start_frame, 0, last);
            result.push_back({.video = clip.video,
                              .start_s = timeline.timeline.frame_to_time(first),
                              .end_s = timeline.timeline.frame_to_time(last) + frame_duration,
                              .titles = {}, // no titles over a slow motion
                              .slow = SlowPlayback{.factor = slow.factor,
                                                   .left = slow.left,
                                                   .top = slow.top,
                                                   .size = slow.size,
                                                   .sound = slow.sound}});
        }
    }
    return result;
}

GameTimeline MakeHighlightVideo::timeline_of(const StoredHighlights& game) {
    const media::MediaInfo info = probe_.probe(game.video);
    if (!info.video) {
        throw media::MediaError(game.video.string() + " has no video stream");
    }
    const auto timestamps =
        *reader_
             .read(game.video,
                   {.audio_sample_rate = std::nullopt, .video_stream_index = info.video->index})
             .video_timestamps;
    return {timestamps.timeline(info.video->nominal_frame_rate()), timestamps.frame_count()};
}

std::vector<Clip> MakeHighlightVideo::clips_of(const StoredHighlights& game,
                                               const std::vector<HighlightRally>& rallies,
                                               const GameTimeline& timeline,
                                               const std::optional<TitleLayout>& match_day,
                                               const Title& match,
                                               const MakeHighlightsRequest& request) {
    std::vector<cutting::FrameSpan> spans;
    for (const HighlightRally& rally : rallies) {
        spans.push_back({rally.start_frame, rally.end_frame});
    }
    std::vector<Title> titles;
    if (match.visible()) {
        titles.push_back(match);
    }
    if (game.title.visible() && (!match_day || request.rally_titles)) {
        titles.push_back(match_day ? match_day->applied_to(game.title) : game.title);
    }
    std::vector<Clip> clips;
    for (const cutting::CutSection& section :
         cutting::plan_sections(spans, game_margins(request.margins, game.already_cut),
                                timeline.timeline, timeline.frames)) {
        clips.push_back({.video = game.video,
                         .start_s = section.start_s,
                         .end_s = section.end_s,
                         .titles = titles});
    }
    return clips;
}

} // namespace ttrally::highlights
