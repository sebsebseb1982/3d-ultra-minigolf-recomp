#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace minigolf {

class DataDirectory {
public:
    explicit DataDirectory(const std::filesystem::path& root);

    std::size_t size() const noexcept { return files_.size(); }
    std::optional<std::filesystem::path> find(const std::string& relative) const;
    std::filesystem::path require(const std::string& relative) const;

private:
    std::filesystem::path root_;
    std::map<std::string, std::filesystem::path> files_;
};

struct DataFileStatus {
    std::string path;
    std::uint64_t expectedSize;
    std::uint64_t actualSize = 0;
    bool found = false;

    bool ok() const noexcept { return found && actualSize == expectedSize; }
};

// The releases of the game whose files can be used.
enum class Edition { english11, french10 };

const char* editionName(Edition edition) noexcept;

struct DataReport {
    Edition edition;
    std::filesystem::path root;
    std::string prefix;
    std::vector<DataFileStatus> files;

    bool ok() const noexcept;
};

// Compares the files with those of the edition they look most like, in the
// directory itself or in its MINIGOLF directory.
DataReport inspectGameData(const std::filesystem::path& root);

}  // namespace minigolf
