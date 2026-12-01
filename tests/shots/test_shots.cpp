// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "shots/application/find_cut_rallies.hpp"
#include "shots/domain/hard_cuts.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <random>
#include <vector>

using namespace ttrally;
using namespace ttrally::shots;

namespace {

constexpr int kWidth = 40;
constexpr int kHeight = 20;
constexpr double kFps = 50.0;

/// A small grey picture of a fixed camera: a noisy background (the same in every shot) and two
/// players, dark blocks of 6x10 pixels, at the given columns.
std::vector<std::uint8_t> picture(int near_player, int far_player, std::mt19937& noise) {
    std::uniform_int_distribution<int> grain(-4, 4);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kWidth * kHeight));
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            int value = 120 + (x * 3 + y * 2) % 40 + grain(noise);
            const bool near = y >= 10 && x >= near_player && x < near_player + 6;
            const bool far = y < 10 && x >= far_player && x < far_player + 6;
            if (near || far) {
                value = 30 + grain(noise);
            }
            pixels[static_cast<std::size_t>(y * kWidth + x)] = static_cast<std::uint8_t>(value);
        }
    }
    return pixels;
}

/// Changes from frame to frame of a video with the given player positions per frame.
std::vector<double> changes_of(const std::vector<std::pair<int, int>>& positions) {
    std::mt19937 noise(7);
    std::vector<double> changes(positions.size(), 0.0);
    std::vector<std::uint8_t> previous;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        auto current = picture(positions[i].first, positions[i].second, noise);
        if (!previous.empty()) {
            changes[i] = changed_share(previous, current, HardCutSettings{}.pixel_threshold);
        }
        previous = std::move(current);
    }
    return changes;
}

/// A rally of `frames` frames: the players step one pixel to and fro every frame, from where
/// they start.
void add_rally(std::vector<std::pair<int, int>>& positions, int frames, int near, int far) {
    for (int i = 0; i < frames; ++i) {
        positions.emplace_back(near + i % 2, far + (i / 2) % 2);
    }
}

} // namespace

TEST_CASE("changed_share counts the pixels that changed clearly") {
    const std::vector<std::uint8_t> a{10, 10, 10, 10};
    const std::vector<std::uint8_t> b{10, 25, 40, 200};
    CHECK(changed_share(a, b, 20) == Catch::Approx(0.5));
    CHECK(changed_share(a, a, 20) == 0.0);
    CHECK(changed_share(a, std::vector<std::uint8_t>{1, 2}, 20) == 0.0); // sizes differ
}

TEST_CASE("hard cuts between rallies of the same camera are found where the players jump") {
    std::vector<std::pair<int, int>> positions;
    add_rally(positions, 200, 5, 25);  // frames 0-199
    add_rally(positions, 150, 20, 8);  // 200-349: the players are elsewhere
    add_rally(positions, 300, 12, 18); // 350-649
    const auto changes = changes_of(positions);
    CHECK(find_hard_cuts(changes, kFps) == std::vector<std::int64_t>{200, 350});
}

TEST_CASE("movement within a shot and a single flicker are no cuts") {
    std::vector<std::pair<int, int>> positions;
    add_rally(positions, 400, 5, 25);
    std::vector<double> changes = changes_of(positions);
    CHECK(find_hard_cuts(changes, kFps).empty());
    // A whole picture changing by a little (light flicker) stays below the pixel threshold
    // anyway; a change below min_change never counts
    changes[100] = HardCutSettings{}.min_change / 2;
    CHECK(find_hard_cuts(changes, kFps).empty());
}

TEST_CASE("a cut must stand out from the frames around it") {
    // Wild movement: every frame changes a lot, so a slightly larger change is no cut
    std::vector<double> changes(200, 0.10);
    changes[100] = 0.2;
    CHECK(find_hard_cuts(changes, kFps).empty());
    changes[100] = 0.5;
    CHECK(find_hard_cuts(changes, kFps) == std::vector<std::int64_t>{100});
}

TEST_CASE("a cut spread over two frames counts once, at its larger change") {
    std::vector<double> changes(200, 0.001);
    changes[100] = 0.3;
    changes[101] = 0.6;
    CHECK(find_hard_cuts(changes, kFps) == std::vector<std::int64_t>{101});
}

TEST_CASE("shots between cuts, without short ones") {
    const std::vector<std::int64_t> cuts{100, 103, 250};
    CHECK(shots_between(cuts, 400, 50) == std::vector<Shot>{{0, 99}, {103, 249}, {250, 399}});
    CHECK(shots_between({}, 400, 50) == std::vector<Shot>{{0, 399}});
    CHECK(shots_between(cuts, 400, 1) ==
          std::vector<Shot>{{0, 99}, {100, 102}, {103, 249}, {250, 399}});
}

namespace {

/// A video whose frames are given as pictures (all kWidth x kHeight).
class PictureDecoder final : public media::FrameDecoder {
  public:
    explicit PictureDecoder(std::vector<std::vector<std::uint8_t>> pictures)
        : pictures_(std::move(pictures)) {}
    [[nodiscard]] media::DecodeBackend backend() const override {
        return media::DecodeBackend::Cpu;
    }
    [[nodiscard]] std::int64_t frame_count() const override {
        return static_cast<std::int64_t>(pictures_.size());
    }
    [[nodiscard]] media::FrameSize frame_size() const override { return {kWidth, kHeight}; }
    void decode(std::int64_t first, std::int64_t last, const FrameConsumer& consume) override {
        for (std::int64_t i = first; i <= last; ++i) {
            media::VideoFrame frame;
            frame.index = i;
            frame.size = frame_size();
            frame.planes.assign(media::VideoFrame::bytes_for(frame.size), 128);
            const auto& luma = pictures_[static_cast<std::size_t>(i)];
            std::ranges::copy(luma, frame.planes.begin());
            if (!consume(std::move(frame))) {
                return;
            }
        }
    }
    void decode_selected(std::span<const std::int64_t> /*indices*/,
                         const FrameConsumer& /*consume*/) override {}

  private:
    std::vector<std::vector<std::uint8_t>> pictures_;
};

class PictureDecoders final : public media::FrameDecoderFactory {
  public:
    std::vector<std::vector<std::uint8_t>> pictures;
    int requested_height = 0;
    std::unique_ptr<media::FrameDecoder> open(const std::filesystem::path& /*path*/,
                                              const media::VideoTimestamps& /*timestamps*/,
                                              media::DecodeBackend /*requested*/,
                                              const media::FrameOutput& output) override {
        requested_height = output.height;
        return std::make_unique<PictureDecoder>(pictures);
    }
};

class MemoryOutput final : public CutRallyOutput {
  public:
    std::optional<CutRallies> saved;
    void save(const CutRallies& rallies) override { saved = rallies; }
    [[nodiscard]] std::string location(const std::string& video_id) const override {
        return video_id + ".csv";
    }
};

} // namespace

TEST_CASE("the rallies of an already cut video are the shots between its hard cuts") {
    std::vector<std::pair<int, int>> positions;
    add_rally(positions, 120, 5, 25);
    add_rally(positions, 20, 20, 8); // a short shot (0.4 s): left out
    add_rally(positions, 150, 12, 18);
    std::mt19937 noise(3);
    PictureDecoders decoders;
    for (const auto& [near, far] : positions) {
        decoders.pictures.push_back(picture(near, far, noise));
    }
    MemoryOutput output;
    SilentProgressReporter progress;
    const CutRallies found = FindCutRallies(decoders, output, progress)
                                 .run({.video = "game.mp4",
                                       .video_id = "game",
                                       .timestamps = {},
                                       .fps = {50, 1},
                                       .backend = media::DecodeBackend::Cpu,
                                       .settings = {},
                                       .min_rally_s = 1.0});
    CHECK(decoders.requested_height == kComparedHeight);
    CHECK(found.cuts == std::vector<std::int64_t>{120, 140});
    CHECK(found.rallies == std::vector<Shot>{{0, 119}, {140, 289}});
    CHECK(found.frame_count == 290);
    REQUIRE(output.saved);
    CHECK(output.saved->video_id == "game");
    CHECK(output.saved->rallies == found.rallies);
}
