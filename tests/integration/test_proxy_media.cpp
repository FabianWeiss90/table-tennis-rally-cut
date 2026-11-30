// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

// Proxies made from a clip generated with the ffmpeg command-line tool (skipped without it):
// frame n of the proxy shows frame n of the original, and only complete, current proxies count.

#include "media/infrastructure/ffmpeg_frame_decoder.hpp"
#include "media/infrastructure/ffmpeg_logging.hpp"
#include "media/infrastructure/ffmpeg_media_reader.hpp"
#include "proxy/application/make_proxy.hpp"
#include "proxy/infrastructure/ffmpeg_proxy_writer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <random>

using namespace ttrally;
using namespace ttrally::media;

namespace {

#ifdef _WIN32
constexpr const char* kNullRedirect = " >NUL 2>&1";
#else
constexpr const char* kNullRedirect = " >/dev/null 2>&1";
#endif

bool run(const std::string& command) {
    return std::system((command + kNullRedirect).c_str()) == 0;
}

VideoTimestamps timestamps_of(const std::filesystem::path& video) {
    FfmpegMediaReader reader;
    return *reader.read(video, {.audio_sample_rate = std::nullopt, .video_stream_index = 0})
                .video_timestamps;
}

VideoFrame frame_of(FrameDecoder& decoder, std::int64_t index) {
    VideoFrame result;
    decoder.decode(index, index, [&](VideoFrame&& frame) {
        result = std::move(frame);
        return false;
    });
    return result;
}

/// Mean absolute difference of the luma planes.
double luma_difference(const VideoFrame& a, const VideoFrame& b) {
    const auto ya = a.y();
    const auto yb = b.y();
    REQUIRE(ya.size() == yb.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < ya.size(); ++i) {
        sum += std::abs(static_cast<int>(ya[i]) - static_cast<int>(yb[i]));
    }
    return sum / static_cast<double>(ya.size());
}

} // namespace

TEST_CASE("a proxy shows frame for frame the original, smaller") {
    if (!run("ffmpeg -hide_banner -version")) {
        SKIP("ffmpeg command-line tool not found");
    }
    configure_ffmpeg_logging(false);
    std::random_device device;
    const auto dir = std::filesystem::temp_directory_path() /
                     std::format("ttrally_proxy_test_{:08x}", device());
    std::filesystem::create_directories(dir);
    const auto original = dir / "original.mp4";
    // 720p at 59.94 fps with a long GOP and B-frames, like camera footage
    REQUIRE(run(std::format("ffmpeg -hide_banner -y -f lavfi "
                            "-i testsrc2=size=1280x720:rate=60000/1001 -t 42 "
                            "-c:v mpeg4 -q:v 3 -g 60 -bf 2 \"{}\"",
                            original.string())));
    const VideoTimestamps timestamps = timestamps_of(original);
    const auto proxy = dir / "proxy" / "original.mp4";
    FfmpegMediaReader reader;
    CHECK_FALSE(proxy::proxy_is_current(original, proxy, timestamps.frame_count(), reader));

    FfmpegFrameDecoderFactory decoders;
    proxy::FfmpegProxyFileFactory files;
    SilentProgressReporter progress;
    // Two sections of 21 s, made at the same time and joined
    proxy::MakeProxy(decoders, files, progress)
        .run({.original = original, .timestamps = timestamps, .fps = {60000, 1001},
              .proxy = proxy, .backend = DecodeBackend::Cpu, .decoders = 2});

    REQUIRE(std::filesystem::exists(proxy));
    CHECK_FALSE(std::filesystem::exists(proxy.string() + ".part"));
    CHECK_FALSE(std::filesystem::exists(proxy.string() + ".section0"));
    CHECK_FALSE(std::filesystem::exists(proxy.string() + ".section1"));
    CHECK(proxy::proxy_is_current(original, proxy, timestamps.frame_count(), reader));
    CHECK_FALSE(proxy::proxy_is_current(original, proxy, timestamps.frame_count() + 1, reader));
    const VideoTimestamps proxy_timestamps = timestamps_of(proxy);
    REQUIRE(proxy_timestamps.frame_count() == timestamps.frame_count());

    auto from_original =
        decoders.open(original, timestamps, DecodeBackend::Cpu, {.height = proxy::kProxyHeight});
    auto from_proxy =
        decoders.open(proxy, proxy_timestamps, DecodeBackend::Cpu, {.height = 1080});
    CHECK(from_proxy->frame_size().height == proxy::kProxyHeight); // never enlarged
    CHECK(from_proxy->frame_size().width == 960);
    const std::int64_t last = timestamps.frame_count() - 1;
    const std::int64_t second_section = timestamps.frame_count() / 2;
    for (const std::int64_t index :
         {std::int64_t{0}, std::int64_t{1}, std::int64_t{59}, std::int64_t{60},
          std::int64_t{61}, second_section - 1, second_section, second_section + 1,
          second_section + 10, last}) {
        INFO("frame " << index);
        const VideoFrame shown = frame_of(*from_proxy, index);
        REQUIRE(shown.index == index);
        const double same = luma_difference(shown, frame_of(*from_original, index));
        const double next = luma_difference(
            shown, frame_of(*from_original, std::min(index + 1, timestamps.frame_count() - 2)));
        CHECK(same < 4.0); // only the compression differs
        if (index + 1 < timestamps.frame_count() - 1) {
            CHECK(same < next); // not shifted by a frame
        }
    }

    // A newer original makes the proxy out of date
    std::filesystem::last_write_time(original, std::filesystem::last_write_time(proxy) +
                                                   std::chrono::seconds(10));
    CHECK_FALSE(proxy::proxy_is_current(original, proxy, timestamps.frame_count(), reader));
    std::filesystem::remove_all(dir);
}

TEST_CASE("an unfinished proxy leaves no file behind") {
    if (!run("ffmpeg -hide_banner -version")) {
        SKIP("ffmpeg command-line tool not found");
    }
    std::random_device device;
    const auto dir = std::filesystem::temp_directory_path() /
                     std::format("ttrally_proxy_partial_{:08x}", device());
    std::filesystem::create_directories(dir);
    const auto original = dir / "original.mp4";
    REQUIRE(run(std::format("ffmpeg -hide_banner -y -f lavfi -i testsrc2=size=320x180:rate=60 "
                            "-t 1 -c:v mpeg4 \"{}\"",
                            original.string())));
    const auto proxy = dir / "proxy.mp4";
    {
        proxy::FfmpegProxyFileFactory files;
        auto file = files.create(original, proxy, {320, 180}, {60, 1});
        auto writer = file->section(0, 0);
        VideoFrame frame;
        frame.index = 0;
        frame.size = {320, 180};
        frame.planes.assign(VideoFrame::bytes_for(frame.size), 128);
        writer->write(frame);
        writer->finish();
        CHECK(std::filesystem::exists(proxy.string() + ".section0"));
    } // cancelled: destroyed without join()
    CHECK_FALSE(std::filesystem::exists(proxy));
    CHECK_FALSE(std::filesystem::exists(proxy.string() + ".section0"));
    CHECK_FALSE(std::filesystem::exists(proxy.string() + ".part"));
    std::filesystem::remove_all(dir);
}
