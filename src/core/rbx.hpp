#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace minigolf {

struct RbxEntry {
    // Names are decoded from CP1252 and stored as UTF-8.
    std::string name;
    std::uint64_t offset;
    std::uint64_t size;
    std::uint64_t dataOffset;
};

class RbxArchive {
public:
    explicit RbxArchive(const std::filesystem::path& path);

    const std::vector<RbxEntry>& entries() const noexcept { return entries_; }
    std::uint64_t fileSize() const noexcept { return fileSize_; }
    bool directorySorted() const noexcept { return directorySorted_; }
    const RbxEntry* findEntry(const std::string& name) const;
    std::vector<std::uint8_t> readEntry(const RbxEntry& entry) const;
    void extract(const std::filesystem::path& output, bool overwrite = false) const;

private:
    void readExact(void* destination, std::size_t size, const std::string& description) const;
    void validateEntryBounds(const RbxEntry& entry) const;

    std::filesystem::path path_;
    mutable std::ifstream stream_;
    std::uint64_t fileSize_ = 0;
    std::uint64_t directorySize_ = 0;
    std::vector<RbxEntry> entries_;
    std::vector<std::string> foldedNames_;
    bool directorySorted_ = true;
};

}  // namespace minigolf
