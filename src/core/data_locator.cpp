#include "core/data_locator.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <system_error>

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

DataReport inspectV11Data(const std::filesystem::path& root) {
    const DataDirectory data(root);
    const std::pair<const char*, std::uint64_t> required[] = {
        {"MINIGOLF.EXE", 468992},
        {"DATA/MAIN.RBX", 1890479},
        {"MENGLISH.DLX", 50176},
        {"MENGDIBS.DLX", 7350784},
        {"MID/THEME.MID", 12160},
    };
    const auto makeReport = [&](const std::string& prefix) {
        DataReport report{root, prefix, {}};
        for (const auto& [name, size] : required) {
            DataFileStatus status{name, size};
            const auto path = data.find(prefix + name);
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
    DataReport direct = makeReport("");
    DataReport nested = makeReport("MINIGOLF/");
    const auto score = [](const DataReport& report) {
        return static_cast<std::size_t>(std::count_if(
            report.files.begin(), report.files.end(),
            [](const DataFileStatus& file) { return file.ok(); }));
    };
    return score(nested) > score(direct) ? nested : direct;
}

}  // namespace minigolf
