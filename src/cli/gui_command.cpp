// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cli/gui_command.hpp"

#include "gui/launcher_app.hpp"
#include "cutting/infrastructure/csv_white_balance_store.hpp"
#include "highlights/infrastructure/cut_list_rally_source.hpp"
#include "highlights/infrastructure/ffmpeg_playback_source.hpp"
#include "highlights/infrastructure/system_title_fonts.hpp"
#include "launcher/application/launcher_session.hpp"
#include "launcher/infrastructure/csv_form_memory.hpp"
#include "launcher/infrastructure/csv_match_store.hpp"
#include "launcher/infrastructure/csv_pre_cut_store.hpp"
#include "launcher/infrastructure/csv_scene_store.hpp"
#include "launcher/infrastructure/ffmpeg_video_preview.hpp"
#include "launcher/infrastructure/library_scanner.hpp"
#include "launcher/infrastructure/subprocess_runner.hpp"
#include "shots/infrastructure/csv_shot_files.hpp"

namespace ttrally::cli {

GuiCommand::GuiCommand(CLI::App& app)
    : command_(app.add_subcommand(
          "gui", "Open a window to run the commands with forms filled in for a video")) {
    command_->add_option("--library", library_,
                         "Folder with one folder per match day (default: the one chosen last)")
        ->check(CLI::ExistingDirectory);
    command_->add_option("--project", project_,
                         "Project directory with weights/ and training/ (default: the current "
                         "one)")
        ->check(CLI::ExistingDirectory)
        ->capture_default_str();
}

int GuiCommand::run() {
    launcher::FileLauncherSettings settings(launcher::default_settings_file());
    if (!library_.empty()) {
        settings.save_library(library_);
    }
    const std::filesystem::path library =
        library_.empty() ? settings.library().value_or(std::filesystem::path()) : library_;
    launcher::LibraryScanner scanner(project_);
    launcher::SubprocessRunner runner;
    launcher::CsvPreCutStore pre_cuts;
    launcher::CsvMatchStore matches;
    shots::CsvAlreadyCutStore already_cut;
    launcher::CsvFormMemory memory(launcher::default_form_memory_file());
    launcher::LauncherSession session(scanner, runner, launcher::current_executable().string(),
                                      std::filesystem::absolute(project_), library, &pre_cuts,
                                      &matches, &already_cut, &memory);
    gui::LauncherOptions options;
    options.project_directory = project_;
    options.settings = &settings;
    launcher::CsvSceneStore scenes;
    cutting::CsvWhiteBalanceStore white_balance;
    options.white_balance = &white_balance;
    options.scenes = &scenes;
    highlights::FileMatchDayHighlights highlights;
    options.highlights = &highlights;
    highlights::FfmpegPlaybackSource playback;
    options.playback = &playback;
    highlights::SystemTitleFonts fonts;
    options.fonts = &fonts;
    launcher::FfmpegVideoPreview preview;
    gui::run_launcher(session, preview, options);
    return 0;
}

} // namespace ttrally::cli
