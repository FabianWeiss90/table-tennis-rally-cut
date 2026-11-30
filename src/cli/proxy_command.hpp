// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "media/application/media_reader.hpp"
#include "media/domain/decode_backend.hpp"
#include "media/domain/video_timestamps.hpp"
#include "proxy/application/make_proxy.hpp"
#include "shared/kernel/rational.hpp"

#include <CLI/CLI.hpp>
#include <filesystem>
#include <string>

namespace ttrally::cli {

/// Makes the proxy of `original` unless it is current (or `force`); returns whether a usable
/// proxy exists afterwards. Progress goes to stdout.
bool ensure_proxy(const std::filesystem::path& original, const media::VideoTimestamps& timestamps,
                  Rational fps, const std::filesystem::path& proxy, media::DecodeBackend backend,
                  media::MediaReader& reader, bool force,
                  std::size_t parallel = proxy::kDefaultDecoders,
                  std::size_t cpu_helpers = proxy::kDefaultCpuHelpers);

/// `ttrally proxy`: makes the small copy of a video that the annotation window shows instead of
/// the original, so that scrubbing and stepping are smooth.
class ProxyCommand {
  public:
    explicit ProxyCommand(CLI::App& app);

    [[nodiscard]] bool selected() const { return command_->parsed(); }
    int run();

  private:
    CLI::App* command_;
    std::filesystem::path original_;
    std::filesystem::path out_;
    std::filesystem::path cache_dir_ = "data/cache";
    std::string decode_backend_ = "auto";
    bool force_ = false;
    std::size_t decoders_ = proxy::kDefaultDecoders;
    std::size_t cpu_helpers_ = proxy::kDefaultCpuHelpers;
};

} // namespace ttrally::cli
