// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "launcher/application/ports.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace ttrally::launcher {

/// Reads a video library:
///   <library>/<match day>/            the original videos (untouched)
///   <library>/<match day>/<...liimba...>/  pre-cut versions (any subfolder named like "Liimba")
///   <library>/<match day>/ttrally-data/    the tool's files: align, annotations, features,
///                                          detections, cuts, cache, refined, the chosen pre-cuts
///   <library>/ttrally-data/models/    image models and trained detectors
/// plus the detectors in the project's weights/ and the uv program in its external/uv/.
class LibraryScanner final : public WorkspaceScanner {
  public:
    explicit LibraryScanner(std::filesystem::path project_directory)
        : project_(std::move(project_directory)) {}

    [[nodiscard]] WorkspaceSnapshot scan(const std::filesystem::path& library) override;

  private:
    std::filesystem::path project_;
};

/// Settings in a small text file: the library folder, then the video chosen last (one line each).
class FileLauncherSettings final : public LauncherSettings {
  public:
    explicit FileLauncherSettings(std::filesystem::path file) : file_(std::move(file)) {}

    [[nodiscard]] std::optional<std::filesystem::path> library() override;
    void save_library(const std::filesystem::path& library) override;
    [[nodiscard]] std::optional<std::filesystem::path> last_video() override;
    void save_last_video(const std::filesystem::path& original) override;
    [[nodiscard]] std::optional<OpenMatchDay> last_match_day() override;
    void save_last_match_day(const OpenMatchDay& day) override;

  private:
    /// Line `index` of the file (0: library, 1: last video, 2: last match day, 3: "whole" if it
    /// was chosen as a whole); nullopt if missing or empty.
    [[nodiscard]] std::optional<std::string> line(std::size_t index) const;
    [[nodiscard]] std::vector<std::string> lines() const;
    /// Replaces line `index`, keeping the others.
    void set_line(std::size_t index, const std::string& text) const;
    void write(const std::vector<std::string>& lines) const;

    std::filesystem::path file_;
};

/// Where the launcher keeps its settings: $XDG_CONFIG_HOME/ttrally (else ~/.config/ttrally) on
/// Linux, %APPDATA%\\ttrally on Windows.
[[nodiscard]] std::filesystem::path default_settings_file();

} // namespace ttrally::launcher
