// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "media/application/frame_decoder.hpp"
#include "media/domain/decode_backend.hpp"
#include "media/domain/video_timestamps.hpp"
#include "shared/application/progress_reporter.hpp"
#include "shared/kernel/rational.hpp"
#include "shots/domain/hard_cuts.hpp"

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace ttrally::shots {

/// Height of the pictures compared (enough to see the players, small enough to decode fast).
inline constexpr int kComparedHeight = 90;
/// Shots shorter than this are no rallies (a flash, a title of a moment).
inline constexpr double kDefaultMinRallySeconds = 1.0;

/// The rallies of an already cut video: the shots between its hard cuts.
struct CutRallies {
    std::string video_id;
    Rational fps;
    std::int64_t frame_count = 0;
    std::vector<std::int64_t> cuts; ///< frames that start a new shot
    std::vector<Shot> rallies;      ///< the shots long enough
};

/// Port: keeps the rallies found (in the label format, so that refine, cut lists and highlights
/// read them like detections).
class CutRallyOutput {
  public:
    virtual ~CutRallyOutput() = default;
    virtual void save(const CutRallies& rallies) = 0;
    /// Where the rallies of a video are kept, for messages.
    [[nodiscard]] virtual std::string location(const std::string& video_id) const = 0;
};

/// Port: the videos of a match day that were already cut to their rallies by someone else (by
/// video id). They get no features, labels or detections: their rallies come from their hard
/// cuts, only for the highlights.
class AlreadyCutStore {
  public:
    virtual ~AlreadyCutStore() = default;
    /// Empty if none are stored.
    [[nodiscard]] virtual std::set<std::string> load(const std::filesystem::path& work_dir) = 0;
    virtual void save(const std::filesystem::path& work_dir, const std::set<std::string>& ids) = 0;
};

struct CutRallyRequest {
    std::filesystem::path video;
    std::string video_id;
    media::VideoTimestamps timestamps;
    Rational fps; ///< nominal frame rate
    media::DecodeBackend backend = media::DecodeBackend::Auto;
    HardCutSettings settings{};
    double min_rally_s = kDefaultMinRallySeconds;
};

/// Use case behind `ttrally shots`: finds the hard cuts of an already cut video by comparing
/// every frame with the one before (small grey pictures), and keeps the shots between them as
/// its rallies.
class FindCutRallies {
  public:
    FindCutRallies(media::FrameDecoderFactory& decoders, CutRallyOutput& output,
                   ProgressReporter& progress)
        : decoders_(decoders), output_(output), progress_(progress) {}

    CutRallies run(const CutRallyRequest& request);

  private:
    media::FrameDecoderFactory& decoders_;
    CutRallyOutput& output_;
    ProgressReporter& progress_;
};

} // namespace ttrally::shots
