// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "media/application/frame_decoder.hpp"
#include "media/domain/decode_backend.hpp"
#include "media/domain/video_frame.hpp"
#include "media/domain/video_timestamps.hpp"
#include "shared/application/progress_reporter.hpp"
#include "shared/kernel/rational.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace ttrally::proxy {

/// Height of a proxy: small enough that every frame decodes in a moment, big enough to see the
/// ball leave the hand.
inline constexpr int kProxyHeight = 540;

/// Decoders working at the same time by default. One decoder waits for every frame (GPU scaling
/// and the copy back), several keep the GPU busy. Measured on a 4 min 4K HEVC clip (RX 7800 XT,
/// VAAPI, 24 threads, 2026-11-30), in times real time: GPU decoders + CPU helpers
/// 1+0: 2.3, 4+0: 5.4, 6+0: 5.9, 8+0: 5.4, 4+2: 6.3, 6+2: 7.9, 6+3: 7.4, 8+2: 7.4, 10+2: 6.8.
inline constexpr std::size_t kDefaultDecoders = 6;

/// Software decoders added by default when the others decode on the GPU, which leaves the CPU
/// mostly idle (see kDefaultDecoders).
inline constexpr std::size_t kDefaultCpuHelpers = 2;

/// Length of the pieces the video is made in: each decoder takes the next free one, so a slower
/// decoder never holds up the end. Each piece starts with a seek, a fraction of a second.
inline constexpr double kSectionSeconds = 20.0;

/// A stretch of frames [first, last] of the video, made on its own.
struct Section {
    std::int64_t first = 0;
    std::int64_t last = -1;
};

/// Splits `frame_count` frames into at most `wanted` sections of nearly equal length, none
/// shorter than `min_frames` (at least one section).
[[nodiscard]] std::vector<Section> split_into_sections(std::int64_t frame_count,
                                                       std::size_t wanted,
                                                       std::int64_t min_frames);

/// Port: writes the frames of one section, one after the other.
class ProxyWriter {
  public:
    virtual ~ProxyWriter() = default;
    virtual void write(const media::VideoFrame& frame) = 0;
    /// Completes the section.
    virtual void finish() = 0;
};

/// Port: a proxy being made, written in sections (several at the same time) and joined at the
/// end. Until
/// join() succeeds, nothing of it exists; destroyed before, it leaves no file behind.
class ProxyFile {
  public:
    virtual ~ProxyFile() = default;
    /// Writer of the section `index`, whose first frame is the video's frame `first_frame`.
    /// Called once per section, possibly from several threads.
    [[nodiscard]] virtual std::unique_ptr<ProxyWriter> section(std::size_t index,
                                                               std::int64_t first_frame) = 0;
    /// Joins the finished sections 0..count-1 into the proxy.
    virtual void join(std::size_t count) = 0;
};

/// Port: starts proxies.
class ProxyFileFactory {
  public:
    virtual ~ProxyFileFactory() = default;
    /// `original` is the video the proxy is made from (for its colours).
    [[nodiscard]] virtual std::unique_ptr<ProxyFile>
    create(const std::filesystem::path& original, const std::filesystem::path& proxy,
           media::FrameSize size, Rational fps) = 0;
};

struct ProxyRequest {
    std::filesystem::path original;
    media::VideoTimestamps timestamps; ///< of the original
    Rational fps;                      ///< nominal frame rate of the original
    std::filesystem::path proxy;
    media::DecodeBackend backend = media::DecodeBackend::Auto;
    std::size_t decoders = kDefaultDecoders; ///< with `backend`, working at the same time
    /// Software decoders added if `backend` turns out to be a GPU
    std::size_t cpu_helpers = kDefaultCpuHelpers;
};

/// Use case: makes a proxy of a video, a small copy with a keyframe every few frames that the
/// annotation window shows instead of the original, so that moving around in it is smooth.
/// Frame n of the proxy is frame n of the original: a frame the decoder cannot deliver is filled
/// with its predecessor (at a section's start: its first decoded frame), so the counts always
/// match. The video is made in sections of kSectionSeconds; several decoders (on the GPU and,
/// as helpers, on the CPU) each take the next section that is not made yet.
class MakeProxy {
  public:
    MakeProxy(media::FrameDecoderFactory& decoders, ProxyFileFactory& files,
              ProgressReporter& progress)
        : decoders_(decoders), files_(files), progress_(progress) {}

    void run(const ProxyRequest& request);

  private:
    media::FrameDecoderFactory& decoders_;
    ProxyFileFactory& files_;
    ProgressReporter& progress_;
};

} // namespace ttrally::proxy
