// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "shots/application/find_cut_rallies.hpp"

#include <filesystem>
#include <string_view>

namespace ttrally::shots {

/// Folder of the rallies found from hard cuts, inside a match day's work folder.
inline constexpr std::string_view kShotsFolder = "shots";
/// File of the already cut videos, inside a match day's work folder.
inline constexpr std::string_view kAlreadyCutFile = "already-cut.csv";

/// Writes the rallies found to <directory>/<video id>.csv in the label format (like detect).
class CsvCutRallyOutput final : public CutRallyOutput {
  public:
    explicit CsvCutRallyOutput(std::filesystem::path directory)
        : directory_(std::move(directory)) {}
    void save(const CutRallies& rallies) override;
    [[nodiscard]] std::string location(const std::string& video_id) const override;

  private:
    std::filesystem::path directory_;
};

/// The already cut videos of a match day in <work dir>/already-cut.csv, one video id per row.
class CsvAlreadyCutStore final : public AlreadyCutStore {
  public:
    [[nodiscard]] std::set<std::string> load(const std::filesystem::path& work_dir) override;
    void save(const std::filesystem::path& work_dir, const std::set<std::string>& ids) override;
};

} // namespace ttrally::shots
