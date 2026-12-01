// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "launcher/domain/matches.hpp"
#include "launcher/domain/workspace.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ttrally::launcher {

/// Port: what is in a video library (match day folders with videos and the tool's files).
class WorkspaceScanner {
  public:
    virtual ~WorkspaceScanner() = default;
    [[nodiscard]] virtual WorkspaceSnapshot scan(const std::filesystem::path& library) = 0;
};

/// The match day opened last in the launcher.
struct OpenMatchDay {
    std::string name;
    bool whole = false; ///< chosen as a whole (its pipeline, highlights, ...)
};

/// Port: settings kept between sessions of the launcher.
class LauncherSettings {
  public:
    virtual ~LauncherSettings() = default;
    /// The library chosen last, if any.
    [[nodiscard]] virtual std::optional<std::filesystem::path> library() = 0;
    /// Another library than the stored one also forgets the last video and match day (they
    /// belong to the previous library); the same one keeps them.
    virtual void save_library(const std::filesystem::path& library) = 0;
    /// The original video chosen last, if any.
    [[nodiscard]] virtual std::optional<std::filesystem::path> last_video() = 0;
    virtual void save_last_video(const std::filesystem::path& original) = 0;
    /// The match day opened last, if any: the only one shown opened at the start.
    [[nodiscard]] virtual std::optional<OpenMatchDay> last_match_day() = 0;
    virtual void save_last_match_day(const OpenMatchDay& day) = 0;
};

/// Port: field values the launcher keeps between sessions and videos (see remembered()).
class FormMemory {
  public:
    virtual ~FormMemory() = default;
    /// Flag -> value of the remembered fields of a form; empty if none.
    [[nodiscard]] virtual std::map<std::string, std::string> load(const std::string& form) = 0;
    /// An empty value forgets the field (the form proposes its value again).
    virtual void save(const std::string& form, const std::string& flag,
                      const std::string& value) = 0;
};

/// Port: the pre-cut video chosen for each original of a match day, kept so that it need not be
/// found again by name.
class PreCutStore {
  public:
    virtual ~PreCutStore() = default;
    /// Video id -> pre-cut video (absolute path); empty if none are stored.
    [[nodiscard]] virtual std::map<std::string, std::filesystem::path>
    load(const std::filesystem::path& work_dir) = 0;
    virtual void save(const std::filesystem::path& work_dir,
                      const std::map<std::string, std::filesystem::path>& pre_cuts) = 0;
};

/// Port: the matches of a match day recorded in several files.
class MatchStore {
  public:
    virtual ~MatchStore() = default;
    /// Empty if none are stored.
    [[nodiscard]] virtual std::vector<Match> load(const std::filesystem::path& work_dir) = 0;
    /// Stores the matches and writes each one's part list (the parts lie in the match day folder
    /// above `work_dir`); lists of matches no longer there are removed. Throws
    /// std::runtime_error if a part cannot be read or a file cannot be written.
    virtual void save(const std::filesystem::path& work_dir, const std::vector<Match>& matches) = 0;
};

/// A program to start.
struct Invocation {
    std::string program;
    std::vector<std::string> arguments;
    std::filesystem::path working_directory;
};

/// Port: runs one program at a time in its own process and collects its output (stdout and
/// stderr together).
class ProcessRunner {
  public:
    virtual ~ProcessRunner() = default;
    /// Throws std::runtime_error if the program cannot be started.
    virtual void start(const Invocation& invocation) = 0;
    [[nodiscard]] virtual bool running() const = 0;
    /// Output written since the last call.
    [[nodiscard]] virtual std::string take_output() = 0;
    /// Exit code once the program has ended (negative: ended by a signal), nullopt before.
    [[nodiscard]] virtual std::optional<int> exit_code() const = 0;
    /// Asks the program to stop (it may take a moment).
    virtual void cancel() = 0;
};

} // namespace ttrally::launcher
