#include "engine/resource.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

struct SyntheticEntry {
    std::string name;
    Bytes payload;
};

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void appendU32(Bytes& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

Bytes makeArchive(const std::vector<SyntheticEntry>& entries) {
    Bytes bytes{0x9e, 0x9a, 0xa9, 0x0b};
    appendU32(bytes, static_cast<std::uint32_t>(entries.size()));
    std::uint32_t offset = static_cast<std::uint32_t>(8 + entries.size() * 16);
    for (const auto& entry : entries) {
        check(entry.name.size() <= 12, "synthetic name too long");
        for (std::size_t index = 0; index < 12; ++index) {
            bytes.push_back(index < entry.name.size() ? static_cast<std::uint8_t>(entry.name[index]) : 0);
        }
        appendU32(bytes, offset);
        offset += static_cast<std::uint32_t>(4 + entry.payload.size());
    }
    for (const auto& entry : entries) {
        appendU32(bytes, static_cast<std::uint32_t>(entry.payload.size()));
        bytes.insert(bytes.end(), entry.payload.begin(), entry.payload.end());
    }
    return bytes;
}

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        const auto unique = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("minigolf-resource-" + std::to_string(unique));
        std::filesystem::create_directories(path_);
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

void writeFile(const std::filesystem::path& path, const Bytes& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    check(static_cast<bool>(stream), "cannot write test input");
}

void testOriginalResourceOrder() {
    TemporaryDirectory temporary;
    const Bytes rootPayload{'r', 'o', 'o', 't'};
    const Bytes dataPayload{'d', 'a', 't', 'a'};
    const Bytes archivePayload{'a', 'r', 'c', 'h', 'i', 'v', 'e'};
    const Bytes rootArchivePayload{'r', 'o', 'o', 't', '-', 'a', 'r', 'c', 'h', 'i', 'v', 'e'};

    writeFile(temporary.path() / "ROOT.RAW", rootPayload);
    writeFile(temporary.path() / "Data" / "ROOT.RAW", dataPayload);
    writeFile(temporary.path() / "Data" / "DATA.RAW", dataPayload);
    writeFile(temporary.path() / "MAIN.RBX",
              makeArchive({{"ARCHIVE.RAW", rootArchivePayload}}));
    writeFile(temporary.path() / "Data" / "MAIN.RBX",
              makeArchive({{"ARCHIVE.RAW", archivePayload},
                           {"B.WAX", {'b', 'b'}},
                           {"DATA.RAW", archivePayload},
                           {"ROOT.RAW", archivePayload}}));

    minigolf::engine::ResourceManager manager(temporary.path());
    manager.initialize({"", "Data\\", "MAIN.RBX"}, {"Data\\"});
    check(manager.initialized(), "manager did not initialize");
    check(manager.sourceCount() == 3, "expected two loose sources and one archive");
    check(manager.source(0).kind == minigolf::engine::ResourceSourceKind::loosePrefix &&
              manager.source(0).name.empty(),
          "the empty loose prefix must be first");
    check(manager.source(1).kind == minigolf::engine::ResourceSourceKind::loosePrefix &&
              manager.source(1).name == "Data\\",
          "the Data loose prefix must be second");
    check(manager.source(2).kind == minigolf::engine::ResourceSourceKind::rbxArchive &&
              manager.source(2).name == "MAIN.RBX" && manager.source(2).archive != nullptr,
          "MAIN.RBX must be the third source");

    check(manager.read("root.raw") == rootPayload,
          "the empty loose prefix must beat Data and the archive");
    check(manager.read("data.raw") == dataPayload,
          "the Data loose prefix must beat the archive");
    check(manager.read("archive.raw") == archivePayload,
          "Data\\MAIN.RBX must beat the root archive decoy");

    // Synthetic second prefix: verify ordering independently of the original absolute path.
    minigolf::engine::ResourceManager prefixManager(temporary.path());
    prefixManager.initialize({"MAIN.RBX"}, {"Data\\", ""});
    check(prefixManager.read("archive.raw") == archivePayload,
          "archive search prefixes must be evaluated in their supplied order");
    check(manager.read("b.wax") == Bytes({'b', 'b'}), "case-insensitive archive read");

    bool missing = false;
    try {
        manager.read("MISSING.RAW");
    } catch (const minigolf::engine::MissingResourceError&) {
        missing = true;
    }
    check(missing, "missing resource was not reported");
    bool repeated = false;
    try {
        manager.initialize({}, {});
    } catch (const std::logic_error&) {
        repeated = true;
    }
    check(repeated, "second initialization was accepted");
}

void testInitializeRollback() {
    TemporaryDirectory temporary;
    const auto archivePath = temporary.path() / "Data" / "MAIN.RBX";
    writeFile(archivePath, Bytes(8, 0));

    minigolf::engine::ResourceManager manager(temporary.path());
    const std::vector<std::string> sources{"", "Data\\", "MAIN.RBX"};
    const std::vector<std::string> archivePrefixes{"Data\\"};
    bool failed = false;
    try {
        manager.initialize(sources, archivePrefixes);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    check(failed, "invalid archive was accepted");
    check(!manager.initialized(), "failed initialization marked the manager initialized");
    const std::size_t sourcesAfterFailure = manager.sourceCount();

    writeFile(archivePath, makeArchive({{"RETRY.RAW", {'r', 'e', 't', 'r', 'y'}}}));
    manager.initialize(sources, archivePrefixes);
    check(manager.sourceCount() == 3, "retry after failure retained duplicate sources");
    check(sourcesAfterFailure == 0, "failed initialization published partial sources");
    check(manager.read("retry.raw") == Bytes({'r', 'e', 't', 'r', 'y'}),
          "retry did not publish the corrected archive");
}

void testDataDirectoryCaseCollision() {
#ifdef __linux__
    TemporaryDirectory temporary;
    writeFile(temporary.path() / "Data" / "Same.RAW", {'a'});
    writeFile(temporary.path() / "DATA" / "same.raw", {'b'});

    bool rejected = false;
    try {
        const minigolf::DataDirectory data(temporary.path());
        static_cast<void>(data);
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("collision") != std::string::npos;
    }
    check(rejected, "case-only path collision was not rejected");
#endif
}

}  // namespace

int main() {
    try {
        testOriginalResourceOrder();
        testInitializeRollback();
        testDataDirectoryCaseCollision();
        std::cout << "All resource tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
