#include "core/data_locator.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace minigolf {
namespace {

std::string upperAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(character >= 'a' && character <= 'z'
                                     ? character - ('a' - 'A')
                                     : character);
    });
    return value;
}

std::string normalizeRelative(const std::string& relative) {
    std::string normalized = relative;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (normalized.empty() || normalized.front() == '/' || normalized.find(':') != std::string::npos) {
        throw std::runtime_error("Invalid game-data path: " + relative);
    }
    std::string clean;
    std::size_t start = 0;
    while (start <= normalized.size()) {
        const std::size_t end = normalized.find('/', start);
        const std::string component = normalized.substr(start, end - start);
        if (component == "..") {
            throw std::runtime_error("Game-data path escapes its root: " + relative);
        }
        if (!component.empty() && component != ".") {
            if (!clean.empty()) {
                clean += '/';
            }
            clean += component;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    if (clean.empty()) {
        throw std::runtime_error("Empty game-data path");
    }
    return clean;
}

}  // namespace

DataDirectory::DataDirectory(const std::filesystem::path& root) : root_(root) {
    namespace fs = std::filesystem;
    if (!fs::is_directory(root_)) {
        throw std::runtime_error("Game-data directory not found: " + root_.string());
    }
    std::error_code error;
    fs::recursive_directory_iterator iterator(
        root_, fs::directory_options::skip_permission_denied, error);
    const fs::recursive_directory_iterator end;
    if (error) {
        throw std::runtime_error("Cannot enumerate game data: " + error.message());
    }
    while (iterator != end) {
        const fs::directory_entry entry = *iterator;
        if (!entry.is_symlink(error) && entry.is_regular_file(error) && !error) {
            const fs::path relative = entry.path().lexically_relative(root_);
            const std::string key = upperAscii(relative.generic_string());
            const auto [existing, inserted] = files_.emplace(key, entry.path());
            if (!inserted) {
                throw std::runtime_error(
                    "Game-data path collision (case-insensitive) at " + key + ": " +
                    existing->second.generic_string() + " and " + entry.path().generic_string());
            }
        }
        iterator.increment(error);
        if (error) {
            throw std::runtime_error("Cannot enumerate game data: " + error.message());
        }
    }
}

std::optional<std::filesystem::path> DataDirectory::find(const std::string& relative) const {
    const auto found = files_.find(upperAscii(normalizeRelative(relative)));
    if (found == files_.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::filesystem::path DataDirectory::require(const std::string& relative) const {
    const auto found = find(relative);
    if (!found) {
        throw std::runtime_error("Required game-data file not found: " + relative);
    }
    return *found;
}

bool DataReport::ok() const noexcept {
    return std::all_of(files.begin(), files.end(), [](const DataFileStatus& file) { return file.ok(); });
}

const char* editionName(Edition edition) noexcept {
    return edition == Edition::french10 ? "French 1.0" : "English 1.1";
}

DataReport inspectGameData(const std::filesystem::path& root) {
    struct RequiredFile {
        const char* name;
        std::uint64_t size;
    };
    struct Release {
        Edition edition;
        std::array<RequiredFile, 5> files;
    };
    // The first one is reported when nothing is recognized.
    static constexpr std::array<Release, 2> kReleases = {
        {{Edition::english11,
          {{{"MINIGOLF.EXE", 468992},
            {"DATA/MAIN.RBX", 1890479},
            {"MENGLISH.DLX", 50176},
            {"MENGDIBS.DLX", 7350784},
            {"MID/THEME.MID", 12160}}}},
         {Edition::french10,
          {{{"MINIGOLF.EXE", 419328},
            {"DATA/MAIN.RBX", 1851709},
            {"MFRENCH.DLX", 44032},
            {"MFREDIBS.DLX", 5769728},
            {"MID/THEME.MID", 12160}}}}}};

    const DataDirectory data(root);
    const auto makeReport = [&](const Release& release, const std::string& prefix) {
        DataReport report{release.edition, root, prefix, {}};
        for (const RequiredFile& file : release.files) {
            DataFileStatus status{file.name, file.size};
            const auto path = data.find(prefix + file.name);
            status.found = path.has_value();
            if (path) {
                std::error_code error;
                status.actualSize = std::filesystem::file_size(*path, error);
                if (error) {
                    status.actualSize = 0;
                }
            }
            report.files.push_back(status);
        }
        return report;
    };
    // Files of the right size first, then files that are only there.
    const auto score = [](const DataReport& report) {
        std::size_t valid = 0;
        std::size_t found = 0;
        for (const DataFileStatus& file : report.files) {
            valid += file.ok() ? 1U : 0U;
            found += file.found ? 1U : 0U;
        }
        return std::pair(valid, found);
    };
    DataReport best = makeReport(kReleases.front(), "");
    for (const Release& release : kReleases) {
        for (const char* prefix : {"", "MINIGOLF/"}) {
            DataReport report = makeReport(release, prefix);
            if (score(report) > score(best)) {
                best = std::move(report);
            }
        }
    }
    return best;
}

}  // namespace minigolf
