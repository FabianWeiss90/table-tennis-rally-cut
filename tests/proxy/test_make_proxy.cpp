// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "proxy/application/make_proxy.hpp"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

using namespace ttrally;
using namespace ttrally::proxy;

namespace {

/// Delivers the frames of a video except the missing ones; each frame's first byte is its index.
class GappyDecoder final : public media::FrameDecoder {
  public:
    GappyDecoder(std::int64_t count, std::set<std::int64_t> missing)
        : count_(count), missing_(std::move(missing)) {}

    [[nodiscard]] media::DecodeBackend backend() const override {
        return media::DecodeBackend::Vaapi; // as if on the GPU: CPU helpers are added
    }
    [[nodiscard]] std::int64_t frame_count() const override { return count_; }
    [[nodiscard]] media::FrameSize frame_size() const override { return {4, 2}; }

    void decode(std::int64_t first, std::int64_t last, const FrameConsumer& consume) override {
        for (std::int64_t i = first; i <= last; ++i) {
            if (missing_.contains(i)) {
                continue;
            }
            media::VideoFrame frame;
            frame.index = i;
            frame.size = frame_size();
            frame.planes.assign(media::VideoFrame::bytes_for(frame.size),
                                static_cast<std::uint8_t>(i));
            if (!consume(std::move(frame))) {
                return;
            }
        }
    }

    void decode_selected(std::span<const std::int64_t> /*indices*/,
                         const FrameConsumer& /*consume*/) override {}

  private:
    std::int64_t count_;
    std::set<std::int64_t> missing_;
};

class FakeDecoders final : public media::FrameDecoderFactory {
  public:
    std::int64_t count = 10;
    std::set<std::int64_t> missing;
    int requested_height = 0;
    int opened = 0;

    std::unique_ptr<media::FrameDecoder> open(const std::filesystem::path& /*path*/,
                                              const media::VideoTimestamps& /*timestamps*/,
                                              media::DecodeBackend /*requested*/,
                                              const media::FrameOutput& output) override {
        requested_height = output.height;
        ++opened;
        return std::make_unique<GappyDecoder>(count, missing);
    }
};

/// What the sections received: first byte of each frame, per section.
struct Written {
    std::mutex mutex;
    std::map<std::size_t, std::int64_t> first_frames;
    std::map<std::size_t, std::vector<int>> frames;
    std::set<std::size_t> finished;
    std::optional<std::size_t> joined;

    /// The frames of all sections in order.
    std::vector<int> all() {
        std::vector<int> frames_in_order;
        for (const auto& [index, section] : frames) {
            frames_in_order.insert(frames_in_order.end(), section.begin(), section.end());
        }
        return frames_in_order;
    }
};

class FakeFiles final : public ProxyFileFactory {
  public:
    Written written;
    Rational fps;

    std::unique_ptr<ProxyFile> create(const std::filesystem::path& /*original*/,
                                      const std::filesystem::path& /*proxy*/,
                                      media::FrameSize /*size*/, Rational rate) override {
        fps = rate;
        return std::make_unique<File>(written);
    }

  private:
    class Writer final : public ProxyWriter {
      public:
        Writer(Written& written, std::size_t index) : written_(written), index_(index) {}
        void write(const media::VideoFrame& frame) override {
            const std::lock_guard lock(written_.mutex);
            written_.frames[index_].push_back(frame.planes.front());
        }
        void finish() override {
            const std::lock_guard lock(written_.mutex);
            written_.finished.insert(index_);
        }

      private:
        Written& written_;
        std::size_t index_;
    };

    class File final : public ProxyFile {
      public:
        explicit File(Written& written) : written_(written) {}
        std::unique_ptr<ProxyWriter> section(std::size_t index,
                                             std::int64_t first_frame) override {
            const std::lock_guard lock(written_.mutex);
            written_.first_frames[index] = first_frame;
            return std::make_unique<Writer>(written_, index);
        }
        void join(std::size_t count) override { written_.joined = count; }

      private:
        Written& written_;
    };
};

} // namespace

TEST_CASE("a video is split into sections of nearly equal length") {
    const auto sections = split_into_sections(10, 3, 2);
    REQUIRE(sections.size() == 3);
    CHECK((sections[0].first == 0 && sections[0].last == 2));
    CHECK((sections[1].first == 3 && sections[1].last == 5));
    CHECK((sections[2].first == 6 && sections[2].last == 9));
    CHECK(split_into_sections(10, 4, 4).size() == 2); // none shorter than 4 frames
    CHECK(split_into_sections(3, 4, 600).size() == 1);
    CHECK(split_into_sections(10, 0, 1).size() == 1);
}

TEST_CASE("a proxy has exactly the original's frames, in order") {
    FakeDecoders decoders;
    FakeFiles files;
    SilentProgressReporter progress;
    MakeProxy make(decoders, files, progress);
    // 1 fps, so that sections of 20 s are 20 frames long
    ProxyRequest request{.original = "match.mp4", .timestamps = {}, .fps = {1, 1},
                         .proxy = "proxy.mp4", .decoders = 1, .cpu_helpers = 0};

    SECTION("every frame decoded") {
        make.run(request);
        CHECK(decoders.requested_height == kProxyHeight);
        CHECK(files.fps.num == 1);
        CHECK(files.written.all() == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
        CHECK(files.written.finished == std::set<std::size_t>{0});
        CHECK(files.written.joined == 1u);
    }
    SECTION("frames the decoder cannot deliver are filled, so frame n stays frame n") {
        decoders.missing = {0, 1, 5, 6, 9};
        make.run(request);
        // The first ones show the first decoded frame, later gaps their predecessor
        CHECK(files.written.all() == std::vector<int>{2, 2, 2, 3, 4, 4, 4, 7, 8, 8});
        CHECK(files.written.joined == 1u);
    }
    SECTION("sections are made at the same time and joined in order") {
        decoders.count = 80;
        decoders.missing = {20, 21};
        request.decoders = 2;
        request.cpu_helpers = 1;
        make.run(request);
        CHECK(files.written.first_frames ==
              std::map<std::size_t, std::int64_t>{{0, 0}, {1, 20}, {2, 40}, {3, 60}});
        CHECK(decoders.opened == 3); // two on the backend, one CPU helper
        std::vector<int> expected;
        for (int i = 0; i < 80; ++i) {
            expected.push_back(i == 20 || i == 21 ? 22 : i); // a section starts with its first
        }
        CHECK(files.written.all() == expected);
        CHECK(files.written.finished.size() == 4);
        CHECK(files.written.joined == 4u);
    }
    SECTION("never more decoders than sections") {
        request.decoders = 4;
        request.cpu_helpers = 2;
        make.run(request); // 10 frames: one section
        CHECK(files.written.first_frames.size() == 1);
        CHECK(decoders.opened == 1);
    }
    SECTION("without any decodable frame there is no proxy") {
        decoders.count = 3;
        decoders.missing = {0, 1, 2};
        CHECK_THROWS_AS(make.run(request), std::runtime_error);
        CHECK_FALSE(files.written.joined);
    }
    SECTION("a failing section stops the proxy") {
        decoders.count = 80;
        decoders.missing = {};
        for (int i = 60; i < 80; ++i) {
            decoders.missing.insert(i);
        }
        request.decoders = 3;
        CHECK_THROWS_AS(make.run(request), std::runtime_error);
        CHECK_FALSE(files.written.joined);
    }
}
