#pragma once

#include "core/data_locator.hpp"
#include "core/rbx.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace minigolf::engine {

class MissingResourceError : public std::runtime_error {
public:
    explicit MissingResourceError(const std::string& name)
        : std::runtime_error("Missing resource: " + name) {}
};

enum class ResourceSourceKind { loosePrefix, rbxArchive };

struct ResourceSource {
    ResourceSourceKind kind;
    std::string name;
    std::unique_ptr<RbxArchive> archive;
};

// Reconstruction of the resource search implemented around FUN_00401920,
// FUN_00401a30, FUN_0040c5c0 and FUN_0040c6e0.
//
// Deliberate portability differences: RAII vectors replace Win32 file mappings,
// and source prefixes are relative to one data root instead of absolute drive
// paths. At most ten input sources are examined, in their original order.
class ResourceManager {
public:
    explicit ResourceManager(const std::filesystem::path& dataRoot);

    void initialize(const std::vector<std::string>& sources,
                    const std::vector<std::string>& archiveSearchPrefixes);
    std::vector<std::uint8_t> read(const std::string& name) const;

    bool initialized() const noexcept { return initialized_; }
    std::size_t sourceCount() const noexcept { return sources_.size(); }
    const ResourceSource& source(std::size_t index) const { return sources_.at(index); }

private:
    DataDirectory data_;
    std::vector<ResourceSource> sources_;
    bool initialized_ = false;
};

}  // namespace minigolf::engine
