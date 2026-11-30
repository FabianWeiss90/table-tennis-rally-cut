// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "media/application/media_reader.hpp"
#include "proxy/application/make_proxy.hpp"

#include <cstdint>
#include <filesystem>

namespace ttrally::proxy {

/// Writes proxies as MP4 with FFmpeg's own MPEG-4 Part 2 encoder (LGPL, in every FFmpeg, fast
/// to decode), a keyframe every few frames and a constant quantizer. Each section is written to
/// its own file next to the proxy (`<proxy>.section<n>`); joining copies their packets into
/// `<proxy>.part`, which is renamed when complete, so a proxy that exists is complete.
class FfmpegProxyFileFactory final : public ProxyFileFactory {
  public:
    [[nodiscard]] std::unique_ptr<ProxyFile> create(const std::filesystem::path& original,
                                                    const std::filesystem::path& proxy,
                                                    media::FrameSize size, Rational fps) override;
};

/// Whether the proxy exists, is not older than the original and has as many frames as the
/// original (`frame_count`). Its timestamps are read through `reader` (cached).
[[nodiscard]] bool proxy_is_current(const std::filesystem::path& original,
                                    const std::filesystem::path& proxy, std::int64_t frame_count,
                                    media::MediaReader& reader);

} // namespace ttrally::proxy
