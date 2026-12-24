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

struct DataReport {
    std::filesystem::path root;
    std::string prefix;
    std::vector<DataFileStatus> files;

    bool ok() const noexcept;
};

DataReport inspectV11Data(const std::filesystem::path& root);

}  // namespace minigolf
