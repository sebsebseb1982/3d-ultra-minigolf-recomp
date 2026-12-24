#include "engine/resource.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <utility>

namespace minigolf::engine {
namespace {

constexpr std::uint64_t kMaximumLooseResourceSize = 256 * 1024 * 1024;

std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        throw std::runtime_error("Cannot open resource: " + path.string());
    }
    const std::streamoff end = stream.tellg();
    if (end < 0 || static_cast<std::uint64_t>(end) > kMaximumLooseResourceSize ||
        static_cast<std::uint64_t>(end) > std::numeric_limits<std::size_t>::max()) {
        throw std::runtime_error("Resource is too large: " + path.string());
    }
    std::vector<std::uint8_t> result(static_cast<std::size_t>(end));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(result.data()), static_cast<std::streamsize>(result.size()));
    if (stream.gcount() != static_cast<std::streamsize>(result.size())) {
        throw std::runtime_error("Truncated resource: " + path.string());
    }
    return result;
}

}  // namespace

ResourceManager::ResourceManager(const std::filesystem::path& dataRoot) : data_(dataRoot) {}

void ResourceManager::initialize(const std::vector<std::string>& sources,
                                 const std::vector<std::string>& archiveSearchPrefixes) {
    if (initialized_) {
        throw std::logic_error("ResourceManager is already initialized");
    }
    std::vector<ResourceSource> pendingSources;
    const std::size_t inputLimit = std::min<std::size_t>(sources.size(), 10);
    for (std::size_t index = 0; index < inputLimit; ++index) {
        const std::string& name = sources[index];
        if (name.find('.') == std::string::npos) {
            pendingSources.push_back(ResourceSource{ResourceSourceKind::loosePrefix, name, nullptr});
            continue;
        }
        for (const std::string& prefix : archiveSearchPrefixes) {
            const auto path = data_.find(prefix + name);
            if (!path) {
                continue;
            }
            auto archive = std::make_unique<RbxArchive>(*path);
            pendingSources.push_back(
                ResourceSource{ResourceSourceKind::rbxArchive, name, std::move(archive)});
            break;
        }
    }
    sources_ = std::move(pendingSources);
    initialized_ = true;
}

std::vector<std::uint8_t> ResourceManager::read(const std::string& name) const {
    if (!initialized_) {
        throw std::logic_error("ResourceManager is not initialized");
    }
    for (const ResourceSource& source : sources_) {
        if (source.kind == ResourceSourceKind::loosePrefix) {
            const auto path = data_.find(source.name + name);
            if (path) {
                return readFile(*path);
            }
        } else if (source.archive) {
            const RbxEntry* entry = source.archive->findEntry(name);
            if (entry) {
                return source.archive->readEntry(*entry);
            }
        }
    }
    throw MissingResourceError(name);
}

}  // namespace minigolf::engine
