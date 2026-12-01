// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#pragma once

#include "launcher/application/ports.hpp"

#include <filesystem>

namespace ttrally::launcher {

/// Remembered field values in a CSV file (columns form,flag,value), normally next to the
/// launcher's other settings (see default_form_memory_file).
class CsvFormMemory final : public FormMemory {
  public:
    explicit CsvFormMemory(std::filesystem::path file) : file_(std::move(file)) {}

    [[nodiscard]] std::map<std::string, std::string> load(const std::string& form) override;
    void save(const std::string& form, const std::string& flag,
              const std::string& value) override;

  private:
    std::filesystem::path file_;
};

/// Where the launcher remembers field values: next to default_settings_file().
[[nodiscard]] std::filesystem::path default_form_memory_file();

} // namespace ttrally::launcher
