// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "cli/align_command.hpp"
#ifdef TTRALLY_WITH_GUI
#include "cli/annotate_command.hpp"
#include "cli/gui_command.hpp"
#endif
#ifdef TTRALLY_WITH_ORT
#include "cli/detect_command.hpp"
#include "cli/features_command.hpp"
#endif
#include "cli/cut_command.hpp"
#include "cli/proxy_command.hpp"
#include "cli/repair_mp4_command.hpp"
#include "cli/shots_command.hpp"
#include "cli/devices_command.hpp"
#include "cli/highlights_command.hpp"
#include "media/infrastructure/ffmpeg_logging.hpp"
#include "shared/kernel/version.hpp"

#include <CLI/CLI.hpp>
#include <exception>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    CLI::App app{"ttrally - rally detection for table tennis videos"};
    app.set_version_flag("--version", std::string{ttrally::version()});
    app.require_subcommand(1);
    bool verbose = false;
    app.add_flag("-v,--verbose", verbose, "Show FFmpeg diagnostics");

    ttrally::cli::AlignCommand align(app);
#ifdef TTRALLY_WITH_GUI
    ttrally::cli::AnnotateCommand annotate(app);
    ttrally::cli::GuiCommand gui(app);
#endif
#ifdef TTRALLY_WITH_ORT
    ttrally::cli::FeaturesCommand features(app);
    ttrally::cli::DetectCommand detect(app);
#endif
    ttrally::cli::CutCommand cut(app);
    ttrally::cli::HighlightsCommand highlights(app);
    ttrally::cli::ProxyCommand proxy(app);
    ttrally::cli::ShotsCommand shots(app);
    ttrally::cli::DevicesCommand devices(app);
    ttrally::cli::RepairMp4Command repair_mp4(app);

    CLI11_PARSE(app, argc, argv);
    ttrally::media::configure_ffmpeg_logging(verbose);

    try {
        if (align.selected()) {
            return align.run();
        }
#ifdef TTRALLY_WITH_GUI
        if (annotate.selected()) {
            return annotate.run();
        }
        if (gui.selected()) {
            return gui.run();
        }
#endif
#ifdef TTRALLY_WITH_ORT
        if (features.selected()) {
            return features.run();
        }
        if (detect.selected()) {
            return detect.run();
        }
#endif
        if (cut.selected()) {
            return cut.run();
        }
        if (highlights.selected()) {
            return highlights.run();
        }
        if (proxy.selected()) {
            return proxy.run();
        }
        if (shots.selected()) {
            return shots.run();
        }
        if (devices.selected()) {
            return devices.run();
        }
        if (repair_mp4.selected()) {
            return repair_mp4.run();
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
