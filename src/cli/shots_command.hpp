// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "shots/domain/hard_cuts.hpp"
#include "shots/application/find_cut_rallies.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <string>

namespace ttrally::cli {

/// `ttrally shots`: the rallies of a video someone else already cut to its rallies, from its
/// hard cuts (only for highlights; such a video gets no features, labels or detections).
class ShotsCommand {
  public:
    explicit ShotsCommand(CLI::App& app);

    [[nodiscard]] bool selected() const { return command_->parsed(); }
    int run();

  private:
    CLI::App* command_;
    std::filesystem::path video_;
    std::string video_id_;
    std::filesystem::path out_dir_ = "data/shots";
    std::filesystem::path cache_dir_ = "data/cache";
    std::string decode_backend_ = "auto";
    double min_rally_s_ = shots::kDefaultMinRallySeconds;
    double min_change_percent_ = shots::HardCutSettings{}.min_change * 100.0;
    double contrast_ = shots::HardCutSettings{}.contrast;
};

} // namespace ttrally::cli
