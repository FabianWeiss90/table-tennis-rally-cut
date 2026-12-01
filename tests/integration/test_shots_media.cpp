// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

// Rallies from the hard cuts of a clip generated with the ffmpeg command-line tool (skipped
// without it): three test pictures joined without fades.

#include "annotation/infrastructure/csv_annotation_repository.hpp"
#include "media/infrastructure/ffmpeg_frame_decoder.hpp"
#include "media/infrastructure/ffmpeg_logging.hpp"
#include "media/infrastructure/ffmpeg_media_reader.hpp"
#include "shots/application/find_cut_rallies.hpp"
#include "shots/infrastructure/csv_shot_files.hpp"

#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <random>

using namespace ttrally;

namespace {

#ifdef _WIN32
constexpr const char* kNullRedirect = " >NUL 2>&1";
#else
constexpr const char* kNullRedirect = " >/dev/null 2>&1";
#endif

bool run(const std::string& command) {
    return std::system((command + kNullRedirect).c_str()) == 0;
}

} // namespace

TEST_CASE("the rallies of an already cut clip are the pieces between its hard cuts") {
    if (!run("ffmpeg -hide_banner -version")) {
        SKIP("ffmpeg command-line tool not found");
    }
    media::configure_ffmpeg_logging(false);
    std::random_device device;
    const auto dir = std::filesystem::temp_directory_path() /
                     std::format("ttrally_shots_test_{:08x}", device());
    std::filesystem::create_directories(dir);
    const auto video = dir / "cut-game.mp4";
    // 30 fps, three pictures of 2, 3 and 2 s one after another -> cuts at frames 60 and 150
    REQUIRE(run(std::format(
        "ffmpeg -hide_banner -y -f lavfi -i testsrc2=size=640x360:rate=30:duration=2 "
        "-f lavfi -i smptebars=size=640x360:rate=30:duration=3 "
        "-f lavfi -i testsrc=size=640x360:rate=30:duration=2 "
        "-filter_complex \"[0][1][2]concat=n=3[v]\" -map \"[v]\" "
        "-c:v mpeg4 -q:v 3 -g 30 -bf 2 \"{}\"",
        video.string())));

    media::FfmpegMediaReader reader;
    const media::VideoTimestamps timestamps =
        *reader.read(video, {.audio_sample_rate = std::nullopt, .video_stream_index = 0})
             .video_timestamps;
    REQUIRE(timestamps.frame_count() == 210);
    media::FfmpegFrameDecoderFactory decoders;
    shots::CsvCutRallyOutput output(dir / "shots");
    SilentProgressReporter progress;
    const shots::CutRallies found =
        shots::FindCutRallies(decoders, output, progress)
            .run({.video = video,
                  .video_id = "cut-game",
                  .timestamps = timestamps,
                  .fps = {30, 1},
                  .backend = media::DecodeBackend::Cpu});
    CHECK(found.cuts == std::vector<std::int64_t>{60, 150});

    const auto stored = annotation::CsvAnnotationRepository(dir / "shots").load("cut-game");
    REQUIRE(stored.rallies.size() == 3);
    CHECK(stored.rallies[0].start_frame == 0);
    CHECK(stored.rallies[0].end_frame == 59);
    CHECK(stored.rallies[1].start_frame == 60);
    CHECK(stored.rallies[1].end_frame == 149);
    CHECK(stored.rallies[2].start_frame == 150);
    CHECK(stored.rallies[2].end_frame == 209);

    // The list of already cut videos of a match day
    shots::CsvAlreadyCutStore already_cut;
    CHECK(already_cut.load(dir).empty());
    already_cut.save(dir, {"cut-game", "other"});
    CHECK(already_cut.load(dir) == std::set<std::string>{"cut-game", "other"});
    already_cut.save(dir, {});
    CHECK(already_cut.load(dir).empty());
    std::filesystem::remove_all(dir);
}
