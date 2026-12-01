// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0

#include "shots/infrastructure/csv_shot_files.hpp"

#include "annotation/domain/annotation_sheet.hpp"
#include "annotation/infrastructure/csv_annotation_repository.hpp"
#include "shared/io/csv.hpp"

namespace ttrally::shots {

namespace fs = std::filesystem;

void CsvCutRallyOutput::save(const CutRallies& rallies) {
    annotation::AnnotationSheet sheet(rallies.video_id, rallies.fps, rallies.frame_count);
    for (const Shot& shot : rallies.rallies) {
        annotation::RallyLabel label;
        label.start_frame = shot.first;
        label.end_frame = shot.last;
        sheet.add(std::move(label));
    }
    fs::create_directories(directory_);
    annotation::CsvAnnotationRepository(directory_).save(sheet);
}

std::string CsvCutRallyOutput::location(const std::string& video_id) const {
    return (directory_ / (video_id + ".csv")).string();
}

std::set<std::string> CsvAlreadyCutStore::load(const fs::path& work_dir) {
    const fs::path file = work_dir / kAlreadyCutFile;
    std::set<std::string> ids;
    if (!fs::exists(file)) {
        return ids;
    }
    const auto rows = io::read_csv(file);
    for (std::size_t r = 1; r < rows.size(); ++r) { // row 0 is the header
        if (!rows[r].empty() && !rows[r][0].empty()) {
            ids.insert(rows[r][0]);
        }
    }
    return ids;
}

void CsvAlreadyCutStore::save(const fs::path& work_dir, const std::set<std::string>& ids) {
    fs::create_directories(work_dir);
    std::vector<io::CsvRow> rows;
    for (const std::string& id : ids) {
        rows.push_back({id});
    }
    io::write_csv(work_dir / kAlreadyCutFile, {"video_id"}, rows);
}

} // namespace ttrally::shots
