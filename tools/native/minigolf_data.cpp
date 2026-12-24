#include "core/data_locator.hpp"
#include "core/rbx.hpp"
#include "engine/resource.hpp"

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

void usage(const char* executable) {
    std::cout << "Usage:\n"
              << "  " << executable << " list ARCHIVE.RBX\n"
              << "  " << executable << " verify ARCHIVE.RBX\n"
              << "  " << executable << " extract ARCHIVE.RBX OUTPUT [--overwrite]\n"
              << "  " << executable << " check-data GAME_DIRECTORY\n"
              << "  " << executable << " resource-smoke GAME_DIRECTORY\n";
}

int checkData(const std::filesystem::path& root) {
    const minigolf::DataReport report = minigolf::inspectV11Data(root);
    for (const auto& file : report.files) {
        std::cout << (file.ok() ? "ok       " : "FAILED   ") << report.prefix << file.path;
        if (file.found) {
            std::cout << " (expected " << file.expectedSize << ", actual " << file.actualSize << ')';
        } else {
            std::cout << " (missing)";
        }
        std::cout << '\n';
    }
    std::cout << "Data layout: " << (report.ok() ? "ok" : "failed") << '\n';
    return report.ok() ? 0 : 1;
}

int resourceSmoke(const std::filesystem::path& root) {
    minigolf::engine::ResourceManager manager(root);
    // Original v1.1 order: "", "Data\", "MAIN.RBX"; archive lookup starts in "Data\".
    // Its second prefix is the absolute C:\SIERRA\MINIGOLF\DATA\, which denotes the
    // same rooted Data directory here and is therefore not duplicated.
    manager.initialize({"", "Data\\", "MAIN.RBX"}, {"Data\\"});
    const auto putters = manager.read("PUTTERS.TXT");
    const auto balls = manager.read("balls.raw");
    std::cout << "Resource sources: " << manager.sourceCount() << '\n'
              << "PUTTERS.TXT: " << putters.size() << " bytes\n"
              << "BALLS.RAW (case-insensitive): " << balls.size() << " bytes\n";
    return putters.size() == 76 && balls.size() == 179712 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            usage(argv[0]);
            return 2;
        }
        const std::string command = argv[1];
        if (command == "check-data" && argc == 3) {
            return checkData(argv[2]);
        }
        if (command == "resource-smoke" && argc == 3) {
            return resourceSmoke(argv[2]);
        }
        if (command == "list" && argc == 3) {
            const minigolf::RbxArchive archive(argv[2]);
            for (const auto& entry : archive.entries()) {
                std::cout << std::left << std::setw(14) << entry.name << std::right << std::setw(12)
                          << entry.size << " 0x" << std::hex << std::setw(8) << std::setfill('0')
                          << entry.offset << std::dec << std::setfill(' ') << '\n';
            }
            std::cout << archive.entries().size() << " entries; " << archive.fileSize() << " bytes\n";
            return 0;
        }
        if (command == "verify" && argc == 3) {
            const minigolf::RbxArchive archive(argv[2]);
            std::uint64_t total = 0;
            for (const auto& entry : archive.entries()) {
                total += archive.readEntry(entry).size();
            }
            std::cout << "Verified " << archive.entries().size() << " entries, " << total
                      << " payload bytes\n";
            return 0;
        }
        if (command == "extract" && (argc == 4 || argc == 5)) {
            const bool overwrite = argc == 5 && std::string(argv[4]) == "--overwrite";
            if (argc == 5 && !overwrite) {
                usage(argv[0]);
                return 2;
            }
            const minigolf::RbxArchive archive(argv[2]);
            archive.extract(argv[3], overwrite);
            std::cout << "Extracted " << archive.entries().size() << " entries to " << argv[3] << '\n';
            return 0;
        }
        usage(argv[0]);
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
