// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

// Forms, command lines and the launcher session with in-memory fakes.

#include "launcher/application/detect_scenes.hpp"
#include "launcher/application/launcher_session.hpp"
#include "launcher/domain/batch.hpp"
#include "launcher/domain/scenes.hpp"
#include "launcher/domain/video_id.hpp"

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <set>
#include <stdexcept>

using namespace ttrally::launcher;
using Catch::Approx;

namespace {

/// A path in the library as the forms build it (native separators).
std::string in_library(const std::string& relative) {
    return (std::filesystem::path("/lib") / relative).make_preferred().string();
}

VideoEntry video(std::string id) {
    VideoEntry entry;
    entry.match_day = "day-1";
    entry.original = "/lib/day-1/" + id + "_FHD.mp4";
    entry.work_dir = (std::filesystem::path("/lib/day-1") / "ttrally-data").string();
    entry.video_id = std::move(id);
    entry.cut_candidates = {"/lib/day-1/Liimba/" + entry.video_id + "_FHD.mp4"};
    return entry;
}

WorkspaceSnapshot workspace() {
    WorkspaceSnapshot snapshot;
    snapshot.library = "/lib";
    snapshot.videos = {video("match-a"), video("match-b")};
    snapshot.videos[1].detected = true;
    snapshot.videos[1].annotation = AnnotationProgress::Complete;
    snapshot.backbones = {"/lib/ttrally-data/models/dinov2-vitb14.onnx",
                          "/lib/ttrally-data/models/dinov2-vitb14-fp16.onnx"};
    snapshot.detectors = {"weights/rally-detector.onnx"};
    snapshot.trainable = {"day-1/match-b", "day-2/match-c"};
    return snapshot;
}

CommandForm form_named(std::vector<CommandForm> forms, const std::string& name) {
    for (CommandForm& form : forms) {
        if (form.name == name) {
            return form;
        }
    }
    FAIL("no form " << name);
    return {};
}

class FakeScanner final : public WorkspaceScanner {
  public:
    WorkspaceSnapshot scan(const std::filesystem::path& library) override {
        ++scans;
        scanned = library;
        return snapshot;
    }
    WorkspaceSnapshot snapshot = workspace();
    int scans = 0;
    std::filesystem::path scanned;
};

class FakeRunner final : public ProcessRunner {
  public:
    void start(const Invocation& invocation) override {
        started = invocation;
        is_running = true;
    }
    bool running() const override { return is_running; }
    std::string take_output() override { return std::exchange(output, {}); }
    std::optional<int> exit_code() const override {
        return is_running ? std::nullopt : std::optional<int>(code);
    }
    void cancel() override { cancelled = true; }

    Invocation started;
    bool is_running = false;
    bool cancelled = false;
    std::string output;
    int code = 0;
};

class FakePreCutStore final : public PreCutStore {
  public:
    std::map<std::string, std::filesystem::path>
    load(const std::filesystem::path& work_dir) override {
        return stored[work_dir];
    }
    void save(const std::filesystem::path& work_dir,
              const std::map<std::string, std::filesystem::path>& pre_cuts) override {
        stored[work_dir] = pre_cuts;
    }

    std::map<std::filesystem::path, std::map<std::string, std::filesystem::path>> stored;
};

class FakeAlreadyCutStore final : public ttrally::shots::AlreadyCutStore {
  public:
    std::set<std::string> load(const std::filesystem::path& work_dir) override {
        return stored[work_dir];
    }
    void save(const std::filesystem::path& work_dir, const std::set<std::string>& ids) override {
        stored[work_dir] = ids;
    }
    std::map<std::filesystem::path, std::set<std::string>> stored;
};

class FakeFormMemory final : public FormMemory {
  public:
    std::map<std::string, std::string> load(const std::string& form) override {
        return stored[form];
    }
    void save(const std::string& form, const std::string& flag,
              const std::string& value) override {
        if (value.empty()) {
            stored[form].erase(flag);
        } else {
            stored[form][flag] = value;
        }
    }
    std::map<std::string, std::map<std::string, std::string>> stored;
};

class FakeMatchStore final : public MatchStore {
  public:
    std::vector<Match> load(const std::filesystem::path& work_dir) override {
        return stored[work_dir];
    }
    void save(const std::filesystem::path& work_dir, const std::vector<Match>& matches) override {
        stored[work_dir] = matches;
    }
    std::map<std::filesystem::path, std::vector<Match>> stored;
};

} // namespace

TEST_CASE("a match's id is proposed from what its parts have in common") {
    const std::vector<std::string> none;
    CHECK(propose_match_id(std::vector<std::string>{"kaether-baumgarten-1", "kaether-baumgarten-2"},
                           none) == "kaether-baumgarten");
    CHECK(propose_match_id(std::vector<std::string>{"weiss-becker_a", "weiss-becker_b"}, none) ==
          "weiss-becker");
    CHECK(propose_match_id(std::vector<std::string>{"gx010042", "gx020042"}, none) == "gx010042");
    const std::vector<std::string> taken{"kaether-baumgarten"};
    CHECK(propose_match_id(std::vector<std::string>{"kaether-baumgarten-1", "kaether-baumgarten-2"},
                           taken) == "kaether-baumgarten-2");
    CHECK(is_valid_match_id("kaether-baumgarten_2"));
    CHECK_FALSE(is_valid_match_id(""));
    CHECK_FALSE(is_valid_match_id("a/b"));
    CHECK_FALSE(is_valid_match_id("a b"));
    CHECK(part_list_name("m") == "m.ffconcat");
    CHECK(pre_cut_list_name("m") == "m.pre-cut.ffconcat");
}

TEST_CASE("videos of a match day are joined into a match and split again") {
    FakeScanner scanner;
    scanner.snapshot.videos.push_back(video("match-c"));
    scanner.snapshot.videos[2].match_day = "day-2";
    scanner.snapshot.videos.push_back(video("match-d"));
    FakeRunner runner;
    FakeMatchStore store;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib", nullptr, &store);
    session.select_match_day("day-1");
    const std::string a = "/lib/day-1/match-a_FHD.mp4";
    const std::string b = "/lib/day-1/match-b_FHD.mp4";
    session.join_match({a, b}, "match");
    const auto work = scanner.snapshot.videos[0].work_dir;
    REQUIRE(store.stored[work].size() == 1);
    CHECK(store.stored[work][0] ==
          Match{"match", {"match-a_FHD.mp4", "match-b_FHD.mp4"}});
    CHECK(session.selected_match_day() == "day-1"); // still the whole match day
    CHECK_THROWS_AS(session.join_match({a}, "x"), std::invalid_argument);
    CHECK_THROWS_AS(session.join_match({a, b}, "no spaces"), std::invalid_argument);
    CHECK_THROWS_AS(session.join_match({a, "/lib/day-1/match-c_FHD.mp4"}, "x"),
                    std::invalid_argument); // another match day
    CHECK_THROWS_AS(session.join_match({a, b}, "match-d"), std::invalid_argument); // a video's
    CHECK_THROWS_AS(session.join_match({a, b}, "match"), std::invalid_argument);   // a match's
    CHECK_NOTHROW(session.join_match({a, b}, "match-a")); // the name of one of its own parts
    VideoEntry match = video("match");
    match.parts = {a, b};
    session.split_match(match);
    REQUIRE(store.stored[work].size() == 1);
    CHECK(store.stored[work][0].id == "match-a");
    LauncherSession without(scanner, runner, "ttrally", ".", "/lib");
    CHECK_THROWS_AS(without.join_match({a, b}, "m"), std::logic_error);
}

TEST_CASE("video ids are suggested from file names like the existing ones") {
    CHECK(suggest_video_id("Weiss-Heinemeier_FHD") == "weiss-heinemeier");
    CHECK(suggest_video_id("Club Match 2026_4K") == "club-match-2026");
    CHECK(suggest_video_id("FHD") == "fhd"); // nothing else left
    CHECK(suggest_video_id("") == "video");
    CHECK(is_derived_from("Weiss-Heinemeier_FHD_cut_33_rallies", "Weiss-Heinemeier_FHD"));
    CHECK(is_pre_cut_of("4_Weiss-Heinemeier_FHD", "Weiss-Heinemeier_FHD"));
    CHECK(is_pre_cut_of("Weiss-Heinemeier_FHD", "Weiss-Heinemeier_FHD"));
    CHECK_FALSE(is_pre_cut_of("4_Weiss-Handte_FHD", "Weiss-Heinemeier_FHD"));
    CHECK_FALSE(is_derived_from("Weiss-Heinemeier_FHD", "Weiss-Heinemeier_FHD"));
    CHECK_FALSE(is_derived_from("Weiss-Handte_FHD", "Weiss-H"));
}

TEST_CASE("command lines leave out defaults and quote where needed") {
    CommandForm form{"cut", "Cut", "", Program::Ttrally, "", "", {"cut"}, {}};
    form.fields = {
        {"", "Video", FieldKind::File, "data/a b.mp4", "", {}, {}, true, false, false, "", {}, ""},
        {"--before", "Before", FieldKind::Text, "2", "2", {}, {}, false, false, false, "", {}, ""},
        {"--after", "After", FieldKind::Text, "3", "2", {}, {}, false, false, false, "", {}, ""},
        {"--fast", "Fast", FieldKind::Flag, "1", "", {}, {}, false, false, false, "", {}, ""},
        {"--bitrate", "Bit rate", FieldKind::Text, "", "", {}, {}, false, false, false, "", {}, ""}};
    CHECK(form.arguments() ==
          std::vector<std::string>{"cut", "data/a b.mp4", "--after", "3", "--fast"});
    CHECK(command_line("ttrally", form.arguments()) ==
          "ttrally cut \"data/a b.mp4\" --after 3 --fast");
    CHECK(form.missing().empty());
    form.fields[0].value.clear();
    CHECK(form.missing() == std::vector<std::string>{"Video"});
}

TEST_CASE("forms are filled in for the selected video, with its files in the work folder") {
    const auto snapshot = workspace();
    auto align = form_named(forms_for(snapshot.videos[0], snapshot), "align");
    CHECK(align.arguments() ==
          std::vector<std::string>{"align", "/lib/day-1/match-a_FHD.mp4",
                                   "/lib/day-1/Liimba/match-a_FHD.mp4", "--out",
                                   in_library("day-1/ttrally-data/align/match-a.csv"), "--report",
                                   in_library("day-1/ttrally-data/align/match-a.html"),
                                   "--cache-dir", in_library("day-1/ttrally-data/cache")});
    auto features = form_named(forms_for(snapshot.videos[0], snapshot), "features");
    CHECK(features.field("--model")->value == "/lib/ttrally-data/models/dinov2-vitb14-fp16.onnx");

    // Cut without refined rallies: complete labels, then the detections, then labels in progress
    auto cut_a = form_named(forms_for(snapshot.videos[0], snapshot), "cut");
    CHECK(cut_a.field("--rallies")->value ==
          in_library("day-1/ttrally-data/detections/match-a.csv"));
    auto cut_b = form_named(forms_for(snapshot.videos[1], snapshot), "cut");
    CHECK(cut_b.field("--rallies")->value ==
          in_library("day-1/ttrally-data/annotations/match-b.csv"));
    CHECK(cut_b.field("--rallies")->suggestions ==
          std::vector<std::string>{in_library("day-1/ttrally-data/annotations/match-b.csv"),
                                   in_library("day-1/ttrally-data/detections/match-b.csv")});
    auto in_progress = snapshot;
    in_progress.videos[1].annotation = AnnotationProgress::InProgress;
    auto cut_c = form_named(forms_for(in_progress.videos[1], in_progress), "cut");
    CHECK(cut_c.field("--rallies")->value ==
          in_library("day-1/ttrally-data/detections/match-b.csv"));
    in_progress.videos[1].detected = false;
    auto cut_d = form_named(forms_for(in_progress.videos[1], in_progress), "cut");
    CHECK(cut_d.field("--rallies")->value ==
          in_library("day-1/ttrally-data/annotations/match-b.csv"));
    // Refined rallies come first, even partly refined and before complete labels
    auto refined = snapshot;
    refined.videos[0].detected = true;
    refined.videos[0].refinement = AnnotationProgress::InProgress;
    auto cut_e = form_named(forms_for(refined.videos[0], refined), "cut");
    CHECK(cut_e.field("--rallies")->value ==
          in_library("day-1/ttrally-data/refined/match-a.csv"));
    CHECK(cut_e.field("--rallies")->suggestions ==
          std::vector<std::string>{in_library("day-1/ttrally-data/refined/match-a.csv"),
                                   in_library("day-1/ttrally-data/detections/match-a.csv")});
    refined.videos[1].refinement = AnnotationProgress::InProgress; // labels complete too
    auto cut_f = form_named(forms_for(refined.videos[1], refined), "cut");
    CHECK(cut_f.field("--rallies")->value ==
          in_library("day-1/ttrally-data/refined/match-b.csv"));
}

TEST_CASE("refine opens the annotation window on the detections") {
    const auto snapshot = workspace();
    auto refine = form_named(forms_for(snapshot.videos[0], snapshot), "refine");
    CHECK(refine.arguments() ==
          std::vector<std::string>{"annotate", "/lib/day-1/match-a_FHD.mp4", "--detections",
                                   in_library("day-1/ttrally-data/detections/match-a.csv"),
                                   "--video-id", "match-a", "--annotations-dir",
                                   in_library("day-1/ttrally-data/refined"), "--proxy",
                                   in_library("day-1/ttrally-data/proxy/match-a.mp4"),
                                   "--cache-dir", in_library("day-1/ttrally-data/cache")});
    CHECK_FALSE(supports_batch("refine"));
}

TEST_CASE("highlights are made from the match day's highlights folder") {
    const auto snapshot = workspace();
    auto highlights = form_named(forms_for(snapshot.videos[0], snapshot), "highlights");
    CHECK(highlights.arguments() ==
          std::vector<std::string>{"highlights", "--video-id", "match-a", "--rally-titles",
                                   "--highlights-dir",
                                   in_library("day-1/ttrally-data/highlights"),
                                   "--white-balance",
                                   in_library("day-1/ttrally-data/white-balance.csv"),
                                   "--shapes-dir",
                                   in_library("ttrally-data/title-shapes"), "--cache-dir",
                                   in_library("day-1/ttrally-data/cache")});
    // The match day video: no video id, the flag instead
    highlights.field("--video-id")->value.clear();
    highlights.field("--video-id")->initial_value.clear(); // as the match day button does
    highlights.field("--match-day")->value = "1";
    CHECK(highlights.arguments() ==
          std::vector<std::string>{"highlights", "--match-day", "--rally-titles",
                                   "--highlights-dir",
                                   in_library("day-1/ttrally-data/highlights"),
                                   "--white-balance",
                                   in_library("day-1/ttrally-data/white-balance.csv"),
                                   "--shapes-dir",
                                   in_library("ttrally-data/title-shapes"), "--cache-dir",
                                   in_library("day-1/ttrally-data/cache")});
    // Players on each rally is on by default and can be switched off
    highlights.field("--rally-titles")->value.clear();
    const std::vector<std::string> without = highlights.arguments();
    CHECK(std::ranges::find(without, "--rally-titles") == without.end());
    CHECK_FALSE(supports_batch("highlights"));
}

TEST_CASE("an emptied field stands for the value the form proposed") {
    const auto snapshot = workspace();
    auto cut = form_named(forms_for(snapshot.videos[0], snapshot), "cut");
    const std::vector<std::string> proposed = cut.arguments();
    for (const char* flag : {"--rallies", "--out", "--before", "--bitrate", "--cache-dir"}) {
        cut.field(flag)->value.clear();
    }
    CHECK(cut.arguments() == proposed);
    CHECK(cut.missing().empty());
    // Flags stay off when emptied
    cut.field("--fast")->value = "1";
    cut.field("--fast")->value.clear();
    const std::vector<std::string> without_fast = cut.arguments();
    CHECK(std::ranges::find(without_fast, "--fast") == without_fast.end());
}

TEST_CASE("the bit rate follows the codec and resolution until one of the user's own is entered") {
    const auto snapshot = workspace();
    auto cut = form_named(forms_for(snapshot.videos[0], snapshot), "cut");
    CHECK(cut.field("--resolution")->value == "original");
    CHECK(cut.field("--bitrate")->effective_value().empty()); // the encoder chooses
    const auto proposed = cut.arguments();
    CHECK(std::ranges::find(proposed, "--bitrate") == proposed.end());
    CHECK(std::ranges::find(proposed, "--resolution") == proposed.end());
    cut.field("--resolution")->value = "1080p";
    propose_bitrate(cut);
    CHECK(cut.field("--bitrate")->value == "4");
    cut.field("--codec")->value = "h264";
    propose_bitrate(cut);
    CHECK(cut.field("--bitrate")->value == "8");
    cut.field("--bitrate")->value.clear(); // emptied: the proposal for H.264
    CHECK(cut.field("--bitrate")->effective_value() == "8");
    cut.field("--resolution")->value = "2160p";
    propose_bitrate(cut);
    CHECK(cut.field("--bitrate")->value == "32");
    cut.field("--codec")->value = "h265";
    cut.field("--resolution")->value = "1440p";
    propose_bitrate(cut);
    CHECK(cut.field("--bitrate")->value == "7");
    const auto arguments = cut.arguments();
    const auto resolution = std::ranges::find(arguments, "--resolution");
    REQUIRE(resolution != arguments.end());
    CHECK(*std::next(resolution) == "1440p");
    cut.field("--bitrate")->value = "12";
    cut.field("--resolution")->value = "original";
    propose_bitrate(cut);
    CHECK(cut.field("--bitrate")->value == "12"); // the user's own stays
    CHECK(cut.field("--bitrate")->effective_value() == "12");
}

TEST_CASE("the encoder is chosen from a list that explains each entry") {
    const auto snapshot = workspace();
    for (const char* name : {"cut", "highlights"}) {
        auto form = form_named(forms_for(snapshot.videos[0], snapshot), name);
        const Field& encoder = *form.field("--encoder");
        CHECK(encoder.kind == FieldKind::Choice);
        CHECK(encoder.value == "auto");
        CHECK(encoder.choices.front() == "auto");
        CHECK(std::ranges::find(encoder.choices, "libopenh264") != encoder.choices.end());
        REQUIRE(encoder.choice_help.size() == encoder.choices.size());
        CHECK(std::ranges::none_of(encoder.choice_help,
                                   [](const std::string& help) { return help.empty(); }));
        // Only a chosen encoder is passed
        const std::vector<std::string> automatic = form.arguments();
        CHECK(std::ranges::find(automatic, "--encoder") == automatic.end());
        form.field("--encoder")->value = "libopenh264";
        const std::vector<std::string> chosen = form.arguments();
        CHECK(std::ranges::find(chosen, "libopenh264") != chosen.end());
    }
}

TEST_CASE("the training gets the library and the selected videos by match day") {
    const auto snapshot = workspace();
    auto train = form_named(forms_for(snapshot.videos[0], snapshot), "train");
    CHECK(train.program == Program::Uv);
    CHECK(train.working_directory == "training");
    CHECK(train.missing() == std::vector<std::string>{"Training videos"}); // none ticked yet
    CHECK(train.field("--videos")->choices == snapshot.trainable);
    train.field("--videos")->value = "day-2/match-c\n";
    CHECK(train.arguments() ==
          std::vector<std::string>{"run", "python", "-u", "-m", "ttrally_training.train",
                                   "--videos", "day-2/match-c", "--library", "/lib", "--out",
                                   in_library("ttrally-data/models/rally-detector.onnx")});
}

TEST_CASE("the ticked training videos survive choosing another video and rescans") {
    FakeScanner scanner;
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    auto train = [&]() -> CommandForm& { return session.forms()[9]; };
    REQUIRE(train().name == "train");
    train().field("--videos")->value = "day-1/match-b\nday-2/match-c\n";
    session.select_video(1);
    CHECK(train().field("--videos")->value == "day-1/match-b\nday-2/match-c\n");
    scanner.snapshot.trainable = {"day-2/match-c"}; // match-b got an open gap again
    session.rescan();
    CHECK(train().field("--videos")->value == "day-2/match-c\n");
}

TEST_CASE("the session runs a command and reports its result") {
    FakeScanner scanner;
    FakeRunner runner;
    LauncherSession session(scanner, runner, "/bin/ttrally", "/project", "/lib");
    CHECK(scanner.scanned == "/lib");
    REQUIRE(session.selected_video() == 0);
    auto& cut = session.forms()[7];
    REQUIRE(cut.name == "cut");
    cut.field("--before")->value = "3";

    session.run(cut);
    CHECK(runner.started.program == "/bin/ttrally");
    CHECK(runner.started.working_directory == "/project");
    CHECK(runner.started.arguments[0] == "cut");
    CHECK(session.running());
    CHECK_THROWS_AS(session.run(cut), std::logic_error); // one at a time

    runner.output = "  50 %\n";
    session.poll();
    CHECK(session.log().ends_with("  50 %\n"));
    session.cancel();
    CHECK(runner.cancelled);

    runner.is_running = false;
    runner.code = 1;
    session.poll();
    CHECK_FALSE(session.running());
    CHECK(session.status() == "cut failed (exit code 1)");
    CHECK(scanner.scans == 2); // rescanned after the command
    CHECK(session.forms()[7].field("--before")->value == "3"); // edits survive the rescan
}

TEST_CASE("a pre-cut video chosen in the align form is kept for the video") {
    FakeScanner scanner;
    FakeRunner runner;
    FakePreCutStore pre_cuts;
    LauncherSession session(scanner, runner, "ttrally", "/project", "/lib", &pre_cuts);
    session.select_video(1);
    const std::string work_dir = session.workspace().videos[1].work_dir;
    pre_cuts.stored[work_dir] = {{"another-video", "/x.mp4"}};
    auto& align = session.forms()[0];
    REQUIRE(align.name == "align");

    align.fields[1].value = "/elsewhere/other-name.mp4";
    session.field_edited(align, align.fields[1]);
    CHECK(pre_cuts.stored[work_dir] ==
          std::map<std::string, std::filesystem::path>{
              {"another-video", "/x.mp4"}, {"match-b", "/elsewhere/other-name.mp4"}});
    CHECK(scanner.scans == 2); // shown at once
    CHECK(runner.started.program.empty()); // without running align

    align.fields[1].value = "cuts/relative.mp4"; // as the file dialog gives paths in the project
    session.field_edited(align, align.fields[1]);
    CHECK(pre_cuts.stored[work_dir].at("match-b") == "/project/cuts/relative.mp4");
    align.fields[1].value.clear();
    session.field_edited(align, align.fields[1]);
    CHECK_FALSE(pre_cuts.stored[work_dir].contains("match-b"));
    session.field_edited(align, align.fields[2]); // other fields keep nothing
    CHECK(pre_cuts.stored.size() == 1);
}

TEST_CASE("annotate opens the segments once a pre-cut video is chosen") {
    FakeScanner scanner;
    scanner.snapshot.videos[0].cut_candidates.clear();
    FakeRunner runner;
    FakePreCutStore pre_cuts;
    LauncherSession session(scanner, runner, "ttrally", "/project", "/lib", &pre_cuts);
    CHECK(session.forms()[1].field("--segments")->value.empty());
    scanner.snapshot.videos[0].cut_candidates = {"/elsewhere/a.mp4"}; // as the store makes it
    session.forms()[0].fields[1].value = "/elsewhere/a.mp4";
    session.field_edited(session.forms()[0], session.forms()[0].fields[1]);
    CHECK(session.forms()[1].field("--segments")->value ==
          in_library("day-1/ttrally-data/align/match-a.csv"));
}

TEST_CASE("a batch runs a command for the videos of the match day") {
    FakeScanner scanner;
    scanner.snapshot.videos.push_back(video("match-c"));
    scanner.snapshot.videos.push_back(video("match-d"));
    scanner.snapshot.videos[3].match_day = "day-2"; // another match day: left out
    scanner.snapshot.videos[0].aligned = true;
    scanner.snapshot.videos[2].cut_candidates.clear(); // no pre-cut: skipped
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    auto& align = session.forms()[0];
    align.field("--min-confidence")->value = "3";       // the same for every video: carried over
    align.field("--out")->value = "/edited/match-a.csv"; // depends on the video: not carried over

    SECTION("only the videos without a result") {
        session.run_batch(align, BatchScope::Missing);
        CHECK(runner.started.arguments[1] == "/lib/day-1/match-b_FHD.mp4");
        CHECK(session.log().find("1 already done") != std::string::npos);
        CHECK(session.log().find("Skipped: match-c (no pre-cut video)") != std::string::npos);
        runner.is_running = false;
        session.poll();
        CHECK_FALSE(session.running());
        CHECK(session.status() == "align finished for 1 videos");
    }
    SECTION("all again; a failed video does not stop the others") {
        session.run_batch(align, BatchScope::All);
        const auto first = runner.started.arguments;
        CHECK(first[1] == "/lib/day-1/match-a_FHD.mp4");
        CHECK(std::ranges::find(first, "/edited/match-a.csv") != first.end());
        CHECK_THROWS_AS(session.run(align), std::logic_error);
        runner.is_running = false;
        runner.code = 2;
        session.poll();
        REQUIRE(session.running());
        const auto second = runner.started.arguments;
        CHECK(second[1] == "/lib/day-1/match-b_FHD.mp4");
        CHECK(std::ranges::find(second, in_library("day-1/ttrally-data/align/match-b.csv")) !=
              second.end());
        const auto confidence = std::ranges::find(second, "--min-confidence");
        REQUIRE(confidence != second.end());
        CHECK(*std::next(confidence) == "3");
        runner.is_running = false;
        runner.code = 0;
        session.poll();
        CHECK_FALSE(session.running());
        CHECK(session.status() == "align failed for 1 of 2 videos: match-a");
    }
    SECTION("cancelling stops the rest") {
        session.run_batch(align, BatchScope::All);
        session.cancel();
        runner.is_running = false;
        runner.code = -15;
        session.poll();
        CHECK_FALSE(session.running());
        CHECK(session.status() ==
              "align failed for 2 of 2 videos: match-b (cancelled), match-a");
    }
}

TEST_CASE("a batch computes the features again only when all are asked for") {
    FakeScanner scanner;
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    auto& features = session.forms()[2];
    REQUIRE(features.name == "features");
    session.run_batch(features, BatchScope::All);
    CHECK(std::ranges::find(runner.started.arguments, "--force") != runner.started.arguments.end());
    session.cancel();
    runner.is_running = false;
    session.poll();
    session.run_batch(features, BatchScope::Missing);
    CHECK(std::ranges::find(runner.started.arguments, "--force") == runner.started.arguments.end());
    CHECK_THROWS_AS(session.run_batch(session.forms()[1], BatchScope::All), std::logic_error);
}

TEST_CASE("which steps a batch can run, has done and lacks the input for") {
    VideoEntry entry = video("match-a");
    CHECK(supports_batch("cut"));
    CHECK_FALSE(supports_batch("annotate"));
    CHECK_FALSE(supports_batch("train"));
    CHECK_FALSE(step_done("detect", entry));
    entry.detected = true;
    CHECK(step_done("detect", entry));
    CHECK(missing_input("align", entry).empty());
    CHECK(missing_input("cut", entry).empty()); // detections
    entry.detected = false;
    CHECK(missing_input("cut", entry) == "no labels or detections");
    entry.cut_candidates.clear();
    CHECK(missing_input("align", entry) == "no pre-cut video");
    CHECK(missing_input("features", entry).empty());
}

TEST_CASE("a pipeline plans per video the ticked steps still to do") {
    VideoEntry entry = video("match-a");
    CHECK(default_pipeline() ==
          std::vector<std::string>{"shots", "features", "detect", "proxy"});
    const std::vector<std::string> steps{"features", "detect", "proxy", "cut"};
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) == steps);
    entry.features_model = "dinov2";
    entry.detected = true;
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) ==
          std::vector<std::string>{"proxy", "cut"});
    CHECK(pipeline_for(steps, entry, BatchScope::All) == steps);
    entry.proxy = true;
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) == std::vector<std::string>{"cut"});
    entry.cuts = {"/lib/day-1/ttrally-data/cuts/match-a.mp4"};
    CHECK(pipeline_for(steps, entry, BatchScope::Missing).empty());
    entry.features_model.clear(); // features again: detect and cut follow, the proxy stays
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) ==
          std::vector<std::string>{"features", "detect", "cut"});
    entry.features_model = "dinov2";
    entry.proxy = false; // a missing proxy makes nothing else stale
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) == std::vector<std::string>{"proxy"});
    // In the order of the steps, whatever order they were ticked in
    const std::vector<std::string> ticked{"cut", "align"};
    CHECK(pipeline_for(ticked, video("match-b"), BatchScope::All) ==
          std::vector<std::string>{"align", "cut"});
}

TEST_CASE("an already cut video only finds its rallies from cuts, gets a proxy and is refined") {
    VideoEntry entry = video("cut-game");
    entry.already_cut = true;
    for (const char* step : {"align", "annotate", "features", "detect", "cut"}) {
        INFO(step);
        CHECK_FALSE(applies(step, entry));
        CHECK(missing_input(step, entry) == "already cut");
    }
    for (const char* step : {"shots", "proxy", "refine", "highlights", "train"}) {
        CHECK(applies(step, entry));
    }
    CHECK_FALSE(applies("shots", video("match-a")));
    CHECK(missing_input("shots", video("match-a")) == "not already cut");

    const std::vector<std::string> steps = default_pipeline();
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) ==
          std::vector<std::string>{"shots", "proxy"});
    entry.shots = true;
    CHECK(pipeline_for(steps, entry, BatchScope::Missing) == std::vector<std::string>{"proxy"});
    CHECK(pipeline_for(steps, entry, BatchScope::All) ==
          std::vector<std::string>{"shots", "proxy"});
    entry.proxy = true;
    CHECK(pipeline_for(steps, entry, BatchScope::Missing).empty());
    // The other videos never find rallies from cuts
    CHECK(pipeline_for(steps, video("match-a"), BatchScope::All) ==
          std::vector<std::string>{"features", "detect", "proxy"});

    WorkspaceSnapshot snapshot = workspace();
    const CommandForm shots = form_named(forms_for(entry, snapshot), "shots");
    CHECK(shots.arguments() ==
          std::vector<std::string>{"shots", "/lib/day-1/cut-game_FHD.mp4", "--video-id",
                                   "cut-game", "--out-dir",
                                   in_library("day-1/ttrally-data/shots"), "--cache-dir",
                                   in_library("day-1/ttrally-data/cache")});
    // Refine corrects the rallies from cuts
    const CommandForm refine = form_named(forms_for(entry, snapshot), "refine");
    CHECK(refine.fields[1].value == in_library("day-1/ttrally-data/shots/cut-game.csv"));
    CHECK(form_named(forms_for(video("match-a"), snapshot), "refine").fields[1].value ==
          in_library("day-1/ttrally-data/detections/match-a.csv"));
}

TEST_CASE("ticking a video as already cut stores it and fills the forms in again") {
    FakeScanner scanner;
    FakeRunner runner;
    FakeAlreadyCutStore store;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib", nullptr, nullptr, &store);
    session.select_match_day("day-1");
    const VideoEntry first = session.workspace().videos[0];
    // The scanner reads what the store holds
    scanner.snapshot.videos[0].already_cut = true;
    session.set_already_cut(first, true);
    CHECK(store.stored[first.work_dir] == std::set<std::string>{"match-a"});
    CHECK(session.selected_match_day() == "day-1"); // still chosen as a whole
    CHECK(form_named(session.forms(), "refine").fields[1].value ==
          in_library("day-1/ttrally-data/shots/match-a.csv"));

    // A batch of features leaves the already cut video out
    session.run_batch(form_named(session.forms(), "features"), BatchScope::All);
    CHECK(session.log().find("features for match day day-1: 1 to run") != std::string::npos);
    CHECK(runner.started.arguments[1] == "/lib/day-1/match-b_FHD.mp4");
    runner.is_running = false;
    session.poll();

    scanner.snapshot.videos[0].already_cut = false;
    session.set_already_cut(session.workspace().videos[0], false);
    CHECK(store.stored[first.work_dir].empty());
    LauncherSession without(scanner, runner, "ttrally", ".", "/lib");
    CHECK_THROWS_AS(without.set_already_cut(first, true), std::logic_error);
}

TEST_CASE("the match day's form leaves out the fields that follow from the video") {
    const WorkspaceSnapshot snapshot = workspace();
    const VideoEntry& entry = snapshot.videos[0];
    const CommandForm cut = form_named(forms_for(entry, snapshot), "cut");
    const std::vector<bool> dependent = video_dependent_fields("cut", entry, snapshot);
    REQUIRE(dependent.size() == cut.fields.size());
    for (std::size_t i = 0; i < cut.fields.size(); ++i) {
        const Field& field = cut.fields[i];
        // --out is empty, but one file for every game would be overwritten by each
        const bool own = field.flag.empty() || field.flag == "--rallies" ||
                         field.flag == "--out" || field.flag == "--video-id";
        INFO(field.label);
        CHECK(dependent[i] == own);
    }
}

TEST_CASE("a match day is chosen as a whole") {
    FakeScanner scanner;
    scanner.snapshot.videos.push_back(video("match-c"));
    scanner.snapshot.videos[2].match_day = "day-2";
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    CHECK_FALSE(session.selected_match_day());
    session.select_video(1);
    session.select_match_day("day-2");
    CHECK(session.selected_match_day() == "day-2");
    CHECK(session.selected_video() == 2u); // its first video fills the forms in
    session.rescan();
    CHECK(session.selected_match_day() == "day-2");
    session.select_match_day("day-1");
    CHECK(session.selected_video() == 0u);
    session.select_video(1);
    CHECK_FALSE(session.selected_match_day());
    CHECK_THROWS_AS(session.select_match_day("day-9"), std::invalid_argument);
}

TEST_CASE("a pipeline runs the steps for one video after another") {
    FakeScanner scanner;
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_match_day("day-1");
    session.pipeline_steps() = {"features", "detect", "proxy", "cut"};
    // match-b has detections and complete labels already
    for (CommandForm& form : session.forms()) {
        if (form.name == "cut") {
            form.field("--before")->value = "2"; // carried over to every video
        }
    }
    const auto step_of = [&] {
        return runner.started.arguments.empty() ? std::string() : runner.started.arguments[0];
    };
    const auto finish = [&](int code) {
        runner.is_running = false;
        runner.code = code;
        session.poll();
    };

    SECTION("only what is missing") {
        session.run_pipeline(BatchScope::Missing);
        CHECK(session.log().find("match-a: features, detect, proxy, cut") != std::string::npos);
        CHECK(session.log().find("match-b: features, detect, proxy, cut") != std::string::npos);
        CHECK(step_of() == "features");
        CHECK(runner.started.arguments[1] == "/lib/day-1/match-a_FHD.mp4");
        finish(0);
        CHECK(step_of() == "detect");
        // detect writes the detections: cut is filled in for them when its turn comes
        scanner.snapshot.videos[0].detected = true;
        finish(0);
        CHECK(step_of() == "proxy");
        CHECK(runner.started.arguments[3] == in_library("day-1/ttrally-data/proxy/match-a.mp4"));
        finish(0);
        REQUIRE(step_of() == "cut");
        const auto before = std::ranges::find(runner.started.arguments, "--before");
        REQUIRE(before != runner.started.arguments.end());
        CHECK(*std::next(before) == "2");
        CHECK(std::ranges::find(runner.started.arguments,
                                in_library("day-1/ttrally-data/detections/match-a.csv")) !=
              runner.started.arguments.end());
        finish(0);
        CHECK(runner.started.arguments[1] == "/lib/day-1/match-b_FHD.mp4");
        finish(0);
        finish(0);
        finish(0);
        finish(0);
        CHECK_FALSE(session.running());
        CHECK(session.status() == "pipeline finished for 8 steps");
    }
    SECTION("a failed step skips the rest of its video") {
        session.run_pipeline(BatchScope::All);
        finish(1); // features of match-a
        CHECK(session.log().find("Not run: match-a: detect, match-a: proxy, match-a: cut") !=
              std::string::npos);
        CHECK(step_of() == "features");
        CHECK(runner.started.arguments[1] == "/lib/day-1/match-b_FHD.mp4");
        finish(0);
        finish(0);
        CHECK(step_of() == "proxy");
        CHECK(std::ranges::find(runner.started.arguments, "--force") !=
              runner.started.arguments.end()); // "all" makes it again
        finish(0);
        finish(0);
        CHECK_FALSE(session.running());
        CHECK(session.status() == "pipeline failed for 1 of 5 steps: match-a: features");
    }
    SECTION("only the ticked games, each with its own scope") {
        const auto& videos = session.workspace().videos;
        session.pipeline_choice(videos[0]).included = false;   // match-a not
        session.pipeline_choice(videos[1]).scope = BatchScope::All; // match-b everything again
        session.run_pipeline();
        CHECK(session.log().find("match-a: not ticked") != std::string::npos);
        CHECK(session.log().find("match-b (all): features, detect, proxy, cut") !=
              std::string::npos);
        CHECK(step_of() == "features");
        CHECK(runner.started.arguments[1] == "/lib/day-1/match-b_FHD.mp4");
        finish(0);
        finish(0);
        finish(0);
        finish(0);
        CHECK_FALSE(session.running());
        CHECK(session.status() == "pipeline finished for 4 steps");
    }
    SECTION("the scope for all games at once keeps the ticks") {
        session.pipeline_choice(session.workspace().videos[1]).included = false;
        session.run_pipeline(BatchScope::All);
        CHECK(session.log().find("match-b: not ticked") != std::string::npos);
        CHECK(session.pipeline_choice(session.workspace().videos[0]).scope == BatchScope::All);
    }
    SECTION("a step without its input is skipped by itself") {
        session.pipeline_steps() = {"align", "features"};
        scanner.snapshot.videos[0].cut_candidates.clear();
        session.rescan();
        session.run_pipeline(BatchScope::All);
        CHECK(step_of() == "features"); // align of match-a skipped
        CHECK(session.log().find("match-a: align skipped: no pre-cut video") != std::string::npos);
        finish(0);
        CHECK(step_of() == "align");
        finish(0);
        finish(0);
        CHECK(session.status() == "pipeline finished for 3 steps (1 skipped)");
    }
}

TEST_CASE("a form with empty required fields is not run") {
    FakeScanner scanner;
    scanner.snapshot.videos[0].cut_candidates.clear();
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    CHECK_THROWS_AS(session.run(session.forms()[0]), std::logic_error); // no pre-cut video
    CHECK_FALSE(runner.is_running);
    session.select_video(1);
    CHECK(session.forms()[0].field("--out")->value ==
          in_library("day-1/ttrally-data/align/match-b.csv"));
}

TEST_CASE("switching the library scans it") {
    FakeScanner scanner;
    FakeRunner runner;
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib");
    session.select_video(1);
    scanner.snapshot.videos.pop_back();
    session.set_library("/other");
    CHECK(session.library() == "/other");
    CHECK(scanner.scanned == "/other");
    CHECK(session.selected_video() == 0);
    session.run(session.forms()[1]);
    CHECK_THROWS_AS(session.set_library("/lib"), std::logic_error);
}

TEST_CASE("scenes are grouped from the similarity of the backgrounds") {
    // Measured on one match day: four games from one camera position, one from another
    const std::vector<std::vector<double>> similarities{{1.00, 0.91, 0.88, 0.92, 0.41},
                                                        {0.91, 1.00, 0.87, 0.96, 0.40},
                                                        {0.88, 0.87, 1.00, 0.87, 0.43},
                                                        {0.92, 0.96, 0.87, 1.00, 0.40},
                                                        {0.41, 0.40, 0.43, 0.40, 1.00}};
    CHECK(group_into_scenes(similarities) ==
          std::vector<std::string>{"A", "A", "A", "A", "B"});
    CHECK(group_into_scenes({{1.0, 0.9, 0.2}, {0.9, 1.0, 0.2}, {0.2, 0.2, 1.0}}, 0.95) ==
          std::vector<std::string>{"A", "B", "C"});
    CHECK(group_into_scenes({}).empty());
    CHECK(scene_name(0) == "A");
    CHECK(scene_name(25) == "Z");
    CHECK(scene_name(26) == "AA");
}

TEST_CASE("backgrounds are compared independent of brightness") {
    const Background a{2, 2, {0, 10, 20, 30}};
    const Background brighter{2, 2, {50, 70, 90, 110}};
    const Background mirrored{2, 2, {30, 20, 10, 0}};
    CHECK(similarity(a, brighter) == Approx(1.0));
    CHECK(similarity(a, mirrored) == Approx(-1.0));
    CHECK(similarity(a, Background{4, 1, a.pixels}) == 0.0); // other size
    CHECK(similarity(a, Background{2, 2, {5, 5, 5, 5}}) == 0.0); // uniform
}

TEST_CASE("a scene in training and validation is reported") {
    auto snapshot = workspace();
    snapshot.videos.push_back(video("match-c"));
    snapshot.videos[0].scene = "A";
    snapshot.videos[1].scene = "A";
    snapshot.videos[2].scene = "B";
    const std::vector<std::string> trainable{"day-1/match-a", "day-1/match-b", "day-1/match-c"};
    CHECK(scenes_in_both(snapshot.videos, trainable, {"day-1/match-a"}) ==
          std::vector<std::string>{"day-1, scene A"});
    CHECK(scenes_in_both(snapshot.videos, trainable, {"day-1/match-a", "day-1/match-b"}).empty());
    CHECK(scenes_in_both(snapshot.videos, {"day-1/match-a", "day-1/match-c"},
                         {"day-1/match-a"})
              .empty()); // match-b cannot be trained on, so it validates nothing
}

TEST_CASE("the scenes of videos are detected from frames spread over them") {
    // Two hall pictures; the "players" (one bright pixel) move from frame to frame
    class Halls final : public VideoPreview {
      public:
        std::optional<ttrally::media::VideoFrame> frame_at(const std::filesystem::path& video,
                                                           double fraction, int) override {
            if (video == "broken.mp4") {
                return std::nullopt;
            }
            ttrally::media::VideoFrame frame;
            frame.size = {8, 4};
            frame.planes.assign(ttrally::media::VideoFrame::bytes_for(frame.size), 128);
            for (int i = 0; i < 32; ++i) {
                const bool left_hall = video.string().starts_with("left");
                frame.planes[i] = static_cast<std::uint8_t>(left_hall ? i * 4 : 255 - i * i / 4);
            }
            frame.planes[static_cast<std::size_t>(fraction * 31)] = 255;
            return frame;
        }
        std::optional<ttrally::media::VideoFrame>
        frame_at_time(const std::filesystem::path& video, double, int height) override {
            return frame_at(video, 0.5, height);
        }
    } halls;
    CHECK(video_background(halls, "broken.mp4").pixels.empty());
    CHECK(video_background(halls, "left-1.mp4").pixels.size() == 32);
    CHECK(detect_scenes(halls, {"left-1.mp4", "right-1.mp4", "left-2.mp4", "broken.mp4"}) ==
          std::vector<std::string>{"A", "B", "A", "C"});
}

TEST_CASE("a video without a pre-cut version is annotated without segments") {
    auto snapshot = workspace();
    snapshot.videos[0].cut_candidates.clear();
    auto manual = form_named(forms_for(snapshot.videos[0], snapshot), "annotate");
    CHECK(manual.field("--segments")->value.empty());
    CHECK(manual.missing().empty());
    const auto arguments = manual.arguments();
    CHECK(std::ranges::find(arguments, "--segments") == arguments.end());
    CHECK(manual.field("--video-id")->value == "match-a");

    auto aligned = form_named(forms_for(snapshot.videos[1], snapshot), "annotate");
    CHECK(aligned.field("--segments")->value ==
          in_library("day-1/ttrally-data/align/match-b.csv"));
}

TEST_CASE("the margins and cross-fade of the highlights are remembered for every video") {
    FakeScanner scanner;
    FakeRunner runner;
    FakeFormMemory memory;
    memory.stored["highlights"]["--crossfade"] = "0.8";
    memory.stored["highlights"]["--resolution"] = "1080p"; // not remembered: ignored
    LauncherSession session(scanner, runner, "ttrally", ".", "/lib", nullptr, nullptr, nullptr,
                            &memory);
    const auto highlights = [&]() -> CommandForm& {
        return *std::ranges::find(session.forms(), std::string("highlights"),
                                  &CommandForm::name);
    };
    CHECK(highlights().field("--crossfade")->value == "0.8");
    CHECK(highlights().field("--resolution")->value != "1080p");

    Field& before = *highlights().field("--before");
    before.value = "2.5";
    session.field_edited(highlights(), before);
    CHECK(memory.stored["highlights"]["--before"] == "2.5");
    // Another video, and the launcher started again, keep them
    session.select_video(1);
    CHECK(highlights().field("--before")->value == "2.5");
    CHECK(highlights().field("--crossfade")->value == "0.8");
    LauncherSession again(scanner, runner, "ttrally", ".", "/lib", nullptr, nullptr, nullptr,
                          &memory);
    CommandForm& restarted =
        *std::ranges::find(again.forms(), std::string("highlights"), &CommandForm::name);
    CHECK(restarted.field("--before")->value == "2.5");
    // Emptied: the proposal again; the margins of cut are not remembered
    Field& crossfade = *highlights().field("--crossfade");
    crossfade.value.clear();
    session.field_edited(highlights(), crossfade);
    CHECK_FALSE(memory.stored["highlights"].contains("--crossfade"));
    CommandForm& cut = *std::ranges::find(session.forms(), std::string("cut"), &CommandForm::name);
    cut.field("--before")->value = "3";
    session.field_edited(cut, *cut.field("--before"));
    CHECK(memory.stored["cut"].empty());
}
