// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "launcher/infrastructure/csv_form_memory.hpp"

#include "launcher/infrastructure/library_scanner.hpp"
#include "shared/io/csv.hpp"

#include <algorithm>

namespace ttrally::launcher {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kColumns = 3; ///< form, flag, value

std::vector<io::CsvRow> stored_rows(const fs::path& file) {
    std::vector<io::CsvRow> rows;
    if (!fs::exists(file)) {
        return rows;
    }
    const auto read = io::read_csv(file);
    for (std::size_t r = 1; r < read.size(); ++r) { // row 0 is the header
        if (read[r].size() >= kColumns) {
            rows.push_back(read[r]);
        }
    }
    return rows;
}

} // namespace

std::map<std::string, std::string> CsvFormMemory::load(const std::string& form) {
    std::map<std::string, std::string> values;
    for (const io::CsvRow& row : stored_rows(file_)) {
        if (row[0] == form) {
            values[row[1]] = row[2];
        }
    }
    return values;
}

void CsvFormMemory::save(const std::string& form, const std::string& flag,
                         const std::string& value) {
    std::vector<io::CsvRow> rows = stored_rows(file_);
    std::erase_if(rows, [&](const io::CsvRow& row) { return row[0] == form && row[1] == flag; });
    if (!value.empty()) { // empty: the form's proposal again
        rows.push_back({form, flag, value});
    }
    fs::create_directories(file_.parent_path());
    io::write_csv(file_, {"form", "flag", "value"}, rows);
}

fs::path default_form_memory_file() {
    return default_settings_file().parent_path() / "form-values.csv";
}

} // namespace ttrally::launcher
