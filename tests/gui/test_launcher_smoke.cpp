// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

// Smoke test of the launcher window: opens it with SDL's invisible "offscreen" video driver,
// renders a few frames with in-memory workspace and runner and saves a screenshot.

#include "gui/launcher_app.hpp"
#include "media/application/media_error.hpp"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <map>
#include <utility>

using namespace ttrally;

namespace {

class OneVideo final : public launcher::WorkspaceScanner {
  public:
    launcher::WorkspaceSnapshot scan(const std::filesystem::path& library) override {
        launcher::WorkspaceSnapshot workspace;
        workspace.library = library.string();
        launcher::VideoEntry video;
        video.match_day = "2026-10-03 Club";
        video.original = "/lib/2026-10-03 Club/Match_FHD.mp4";
        video.video_id = "match";
        video.work_dir = "/lib/2026-10-03 Club/ttrally-data";
        video.cut_candidates = {"/lib/2026-10-03 Club/Liimba/Match_FHD.mp4"};
        video.aligned = true;
        video.annotation = launcher::AnnotationProgress::InProgress;
        video.scene = with_match ? "A" : "";
        workspace.videos = {video};
        if (with_match) {
            launcher::VideoEntry match = video;
            match.video_id = "kaether-baumgarten";
            match.original =
                "/lib/2026-10-03 Club/ttrally-data/matches/kaether-baumgarten.ffconcat";
            match.parts = {"/lib/2026-10-03 Club/Kaether-Baumgarten-1.MP4",
                           "/lib/2026-10-03 Club/Kaether-Baumgarten-2.MP4"};
            workspace.videos.push_back(match);
        }
        for (int i = 2; i <= extra_videos + 1; ++i) {
            video.video_id = std::format("match-{}", i);
            video.original = std::format("/lib/2026-10-03 Club/Match{}_FHD.mp4", i);
            video.detected = true;
            workspace.videos.push_back(video);
        }
        if (already_cut) {
            launcher::VideoEntry cut = video;
            cut.video_id = "cut-by-others";
            cut.original = "/lib/2026-10-03 Club/Cut-By-Others.mp4";
            cut.cut_candidates.clear();
            cut.aligned = false;
            cut.detected = false;
            cut.annotation = launcher::AnnotationProgress::None;
            cut.already_cut = true;
            cut.shots = true;
            workspace.videos.push_back(cut);
        }
        if (second_day) {
            launcher::VideoEntry away = video;
            away.match_day = "2026-10-10 Away";
            away.video_id = "away";
            away.original = "/lib/2026-10-10 Away/Away_FHD.mp4";
            away.work_dir = "/lib/2026-10-10 Away/ttrally-data";
            workspace.videos.push_back(away);
        }
        workspace.trainable = {video.key(), "2026-10-10 Away/other"};
        if (training) {
            // the first video labelled in annotate, the second day's only refined
            workspace.videos.front().annotation = launcher::AnnotationProgress::Complete;
            workspace.videos.back().refinement = launcher::AnnotationProgress::Complete;
            workspace.trainable = {workspace.videos.front().key(), workspace.videos.back().key()};
        }
        return workspace;
    }
    int extra_videos = 0; ///< more videos of the match day
    bool with_match = false; ///< a match of two files too
    bool second_day = false; ///< a second match day with one video
    bool already_cut = false; ///< a video already cut by someone else too
    bool training = false; ///< the first video aligned, the second day's refined for training
};

/// White balance settings in memory.
class MemoryWhiteBalance final : public cutting::WhiteBalanceStore {
  public:
    cutting::WhiteBalanceSettings load(const std::filesystem::path&) override { return saved; }
    void save(const std::filesystem::path&,
              const cutting::WhiteBalanceSettings& settings) override {
        saved = settings;
    }
    cutting::WhiteBalanceSettings saved{
        .files = {{"Match_FHD.mp4", cutting::RelativeRect{0.2, 0.2, 0.4, 0.3}}},
        .reference_video = "Match_FHD.mp4",
        .reference_start_s = 120.0,
        .reference_end_s = 126.0,
        .temperature = 0.2,
        .tint = 0.0,
        .brightness = 0.0,
        .match_brightness = true};
};

/// Scenes in memory.
class MemoryScenes final : public launcher::SceneStore {
  public:
    std::map<std::string, std::string> load(const std::filesystem::path&) override { return {}; }
    void save(const std::filesystem::path&, const std::map<std::string, std::string>&) override {}
};

class IdleRunner final : public launcher::ProcessRunner {
  public:
    void start(const launcher::Invocation&) override {}
    bool running() const override { return false; }
    std::string take_output() override { return {}; }
    std::optional<int> exit_code() const override { return 0; }
    void cancel() override {}
};

/// A grey frame of the requested height.
class GreyPreview final : public launcher::VideoPreview {
  public:
    std::optional<media::VideoFrame> frame_at_time(const std::filesystem::path& video,
                                                   double seconds, int height) override {
        return frame_at(video, seconds / 600.0, height);
    }
    std::optional<media::VideoFrame> frame_at(const std::filesystem::path&, double fraction,
                                              int height) override {
        media::VideoFrame frame;
        frame.time_s = 600.0 * fraction;
        frame.size = {height * 16 / 9 / 2 * 2, height};
        frame.planes.assign(media::VideoFrame::bytes_for(frame.size), 128);
        ++requests;
        return frame;
    }
    std::atomic<int> requests = 0; // called by the preview and the thumbnail threads
};

/// Highlights of a match day in memory: 12 rallies of growing length for every game.
class MemoryHighlights final : public highlights::MatchDayHighlights {
  public:
    class Store final : public highlights::HighlightStore {
      public:
        std::vector<std::string> games() override { return {}; }
        std::optional<highlights::StoredHighlights> load(const std::string&) override {
            return saved;
        }
        void save(const std::string&, const highlights::StoredHighlights& stored) override {
            saved = stored;
        }
        highlights::TitleLayout match_day_layout() override { return {}; }
        void save_match_day_layout(const highlights::TitleLayout&) override {}
        std::optional<highlights::Title> match_title() override { return std::nullopt; }
        void save_match_title(const highlights::Title&) override {}
        std::filesystem::path title_font() override { return {}; }
        void save_title_font(const std::filesystem::path&) override {}
        std::vector<highlights::RallyKey> rally_order(const std::string&) override { return {}; }
        void save_rally_order(const std::string&,
                              const std::vector<highlights::RallyKey>&) override {}
        std::vector<std::string> game_order() override { return {}; }
        void save_game_order(const std::vector<std::string>&) override {}
        std::optional<highlights::StoredHighlights> saved;
    };
    class Rallies final : public highlights::RallySource {
      public:
        std::vector<std::string> sources(const std::string&) override {
            return {"detections"};
        }
        std::optional<highlights::RallyList> rallies(const std::string&,
                                                     const std::string&) override {
            highlights::RallyList list{.rallies = {}, .fps = 59.94, .source = "detections"};
            for (int i = 0; i < 12; ++i) {
                list.rallies.push_back({.start_frame = i * 1000,
                                        .end_frame = i * 1000 + 100 + 37 * i,
                                        .game = false,
                                        .day = false});
                list.rallies.back().stars = i % 6; // some rated, to see the stars
            }
            return list;
        }
    };
    std::unique_ptr<highlights::HighlightStore> store(const std::filesystem::path&) override {
        return std::make_unique<Store>();
    }
    std::unique_ptr<highlights::RallySource> rallies(const std::filesystem::path&) override {
        return std::make_unique<Rallies>();
    }
    std::int64_t recorded_at(const std::filesystem::path& video) override {
        return static_cast<std::int64_t>(video.string().size()); // any fixed order
    }
};

/// Titles as solid blocks, without reading any font.
class BlockFonts final : public highlights::TitleFonts {
  public:
    std::vector<highlights::FontChoice> installed() override { return {{"/f/a.ttf", "Alpha"}}; }
    highlights::FontChoice fallback() override { return {"/f/default.ttf", "Default Bold"}; }
    highlights::TitleImage render(const std::filesystem::path&, const highlights::Title& title,
                                  int line_height, const std::filesystem::path&) override {
        highlights::TitleImage image;
        image.width = std::max(1, line_height * static_cast<int>(title.text.size()) / 2);
        image.height = line_height;
        image.rgba.assign(static_cast<std::size_t>(image.width * image.height) * 4, 255);
        return image;
    }
    std::vector<std::string> shapes(const std::filesystem::path&) override {
        return {"banner.svg"};
    }
};

class NoPlayback final : public highlights::PlaybackSource {
  public:
    std::unique_ptr<media::FrameDecoder> open(const std::filesystem::path& video,
                                              const std::filesystem::path&, int) override {
        throw media::MediaError("cannot open " + video.string());
    }
};

/// Launcher settings in memory.
class MemorySettings final : public launcher::LauncherSettings {
  public:
    std::optional<std::filesystem::path> library() override { return "/lib"; }
    void save_library(const std::filesystem::path&) override {}
    std::optional<std::filesystem::path> last_video() override { return video; }
    void save_last_video(const std::filesystem::path& original) override { video = original; }
    std::optional<launcher::OpenMatchDay> last_match_day() override { return day; }
    void save_last_match_day(const launcher::OpenMatchDay& open) override { day = open; }
    std::optional<std::filesystem::path> video;
    std::optional<launcher::OpenMatchDay> day;
};

void use_offscreen_video_driver() {
#ifdef _WIN32
    _putenv_s("SDL_VIDEO_DRIVER", "offscreen");
#else
    setenv("SDL_VIDEO_DRIVER", "offscreen", 1);
#endif
}

} // namespace

TEST_CASE("the launcher window opens and renders the forms") {
    use_offscreen_video_driver();
    OneVideo scanner;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    const auto screenshot = std::filesystem::temp_directory_path() / "ttrally_launcher_smoke.bmp";
    std::filesystem::remove(screenshot);
    GreyPreview preview;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    gui::run_launcher(session, preview, options);
    CHECK(preview.requests >= 1);
    CHECK(std::filesystem::file_size(screenshot) > 0);
    std::filesystem::remove(screenshot);
}

TEST_CASE("the launcher opens the match day opened last, chosen as a whole if it was") {
    use_offscreen_video_driver();
    OneVideo scanner;
    scanner.second_day = true;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    MemorySettings settings;
    settings.video = "/lib/2026-10-03 Club/Match_FHD.mp4"; // a video of the first day
    settings.day = launcher::OpenMatchDay{.name = "2026-10-10 Away", .whole = true};
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                             : std::filesystem::temp_directory_path()) /
                            "launcher_last_day.bmp";
    GreyPreview preview;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    options.settings = &settings;
    gui::run_launcher(session, preview, options);
    CHECK(session.selected_match_day() == "2026-10-10 Away");
    // Restoring is no new choice: what was stored stays
    REQUIRE(settings.day);
    CHECK(settings.day->name == "2026-10-10 Away");
    CHECK(settings.day->whole);
    if (keep == nullptr) {
        std::filesystem::remove(screenshot);
    }
}

TEST_CASE("an already cut video shows only its own steps and tabs") {
    use_offscreen_video_driver();
    OneVideo scanner;
    scanner.already_cut = true;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_video(1);
    REQUIRE(session.workspace().videos[1].already_cut);
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                             : std::filesystem::temp_directory_path()) /
                            "launcher_already_cut.bmp";
    GreyPreview preview;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    options.first_tab = "shots";
    gui::run_launcher(session, preview, options);
    CHECK(std::filesystem::file_size(screenshot) > 0);
    if (keep == nullptr) {
        std::filesystem::remove(screenshot);
    }
}

TEST_CASE("the train tab marks every video as aligned or refined") {
    use_offscreen_video_driver();
    OneVideo scanner;
    scanner.second_day = true;
    scanner.training = true;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_video(0);
    REQUIRE(session.workspace().videos[0].training_labels() == launcher::TrainingLabels::Aligned);
    REQUIRE(session.workspace().videos[1].training_labels() == launcher::TrainingLabels::Refined);
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                             : std::filesystem::temp_directory_path()) /
                            "launcher_train.bmp";
    GreyPreview preview;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    options.first_tab = "train";
    gui::run_launcher(session, preview, options);
    CHECK(std::filesystem::file_size(screenshot) > 0);
    if (keep == nullptr) {
        std::filesystem::remove(screenshot);
    }
}

TEST_CASE("the launcher shows the cut form of the selected video") {
    use_offscreen_video_driver();
    OneVideo scanner;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_video(0);
    // TTRALLY_SCREENSHOT_DIR keeps a screenshot of the window for looking at the layout.
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                             : std::filesystem::temp_directory_path()) /
                            "launcher_cut.bmp";
    GreyPreview preview;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    options.first_tab = "cut";
    gui::run_launcher(session, preview, options);
    CHECK(std::filesystem::file_size(screenshot) > 0);
    if (keep == nullptr) {
        std::filesystem::remove(screenshot);
    }
}

TEST_CASE("the launcher shows the highlights of the selected game") {
    use_offscreen_video_driver();
    OneVideo scanner;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_video(0);
    // TTRALLY_SCREENSHOT_DIR keeps a screenshot of the window for looking at the layout.
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                             : std::filesystem::temp_directory_path()) /
                            "launcher_highlights.bmp";
    GreyPreview preview;
    MemoryHighlights highlights;
    NoPlayback playback;
    gui::LauncherOptions options;
    options.max_frames = 10;
    options.screenshot = screenshot;
    options.first_tab = "highlights";
    options.highlights = &highlights;
    options.playback = &playback;
    BlockFonts fonts;
    options.fonts = &fonts;
    gui::run_launcher(session, preview, options);
    CHECK(std::filesystem::file_size(screenshot) > 0);
    if (keep == nullptr) {
        std::filesystem::remove(screenshot);
    }
}

TEST_CASE("the launcher shows a whole match day: its pipeline and highlights") {
    use_offscreen_video_driver();
    OneVideo scanner;
    scanner.extra_videos = 2;
    scanner.with_match = true;
    IdleRunner runner;
    launcher::LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_match_day("2026-10-03 Club");
    const char* keep = std::getenv("TTRALLY_SCREENSHOT_DIR");
    GreyPreview preview;
    MemoryHighlights highlights;
    NoPlayback playback;
    BlockFonts fonts;
    MemoryWhiteBalance white_balance;
    MemoryScenes scenes;
    for (const char* tab :
         {"matches", "pipeline", "white-balance", "highlights", "detect", "annotate", "cut"}) {
        const auto screenshot = (keep != nullptr ? std::filesystem::path(keep)
                                                 : std::filesystem::temp_directory_path()) /
                                std::format("launcher_day_{}.bmp", tab);
        gui::LauncherOptions options;
        options.max_frames = 10;
        options.screenshot = screenshot;
        options.first_tab = tab;
        options.highlights = &highlights;
        options.playback = &playback;
        options.fonts = &fonts;
        options.scenes = &scenes;
        options.white_balance = &white_balance;
        options.max_frames = 120; // the backgrounds are read in the background
        gui::run_launcher(session, preview, options);
        CHECK(std::filesystem::file_size(screenshot) > 0);
        if (keep == nullptr) {
            std::filesystem::remove(screenshot);
        }
    }
    CHECK(session.selected_match_day() == "2026-10-03 Club");
}
