#include "core/bmx.hpp"
#include "core/data_locator.hpp"
#include "core/rbx.hpp"
#include "engine/course.hpp"
#include "engine/resource.hpp"
#include "engine/wax.hpp"
#include "computer_check.hpp"
#include "network_check.hpp"
#include "play_check.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage:\n"
              << "  " << executable << " list ARCHIVE.RBX\n"
              << "  " << executable << " verify ARCHIVE.RBX\n"
              << "  " << executable << " extract ARCHIVE.RBX OUTPUT [--overwrite]\n"
              << "  " << executable << " bmx-verify ARCHIVE.RBX...\n"
              << "  " << executable << " wax-verify ARCHIVE.RBX...\n"
              << "  " << executable << " scene-verify GAME_DIRECTORY [COURSE...]\n"
              << "  " << executable << " play-verify GAME_DIRECTORY ROUNDS [COURSE...]\n"
              << "  " << executable << " network-verify GAME_DIRECTORY [COURSE...]\n"
              << "  " << executable << " computer-verify GAME_DIRECTORY ROUNDS [COURSE...]\n"
              << "  " << executable << " computer-maps GAME_DIRECTORY OUTPUT.cpp [COURSE...]\n"
              << "  " << executable << " check-data GAME_DIRECTORY\n"
              << "  " << executable << " resource-smoke GAME_DIRECTORY\n";
}

int checkData(const std::filesystem::path& root) {
    const minigolf::DataReport report = minigolf::inspectGameData(root);
    std::cout << "Edition: " << minigolf::editionName(report.edition) << '\n';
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

// CRC-32 as computed by zlib, to compare with "tools/bmx.py verify".
class Crc32 {
public:
    Crc32() {
        for (std::uint32_t index = 0; index < table_.size(); ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value >> 1) ^ ((value & 1) != 0 ? 0xedb88320u : 0u);
            }
            table_[index] = value;
        }
    }
    void update(std::uint8_t byte) { state_ = (state_ >> 8) ^ table_[(state_ ^ byte) & 0xff]; }
    std::uint32_t value() const { return ~state_; }

private:
    std::array<std::uint32_t, 256> table_{};
    std::uint32_t state_ = 0xffffffffu;
};

// Same classification as tools/minigolf/resources.py.
std::optional<minigolf::BmxFile> parseSprites(const std::string& name,
                                              const std::vector<std::uint8_t>& data) {
    constexpr std::array<std::array<std::uint8_t, 4>, 4> otherMagics{{
        {'W', 'A', 'X', ':'},
        {0xaa, 0xba, 0xaa, 0xba},
        {0xac, 0xac, 0xac, 0xac},
        {'F', 'N', 'X', ':'},
    }};
    for (const auto& magic : otherMagics) {
        if (data.size() >= 4 && std::equal(magic.begin(), magic.end(), data.begin())) {
            return std::nullopt;
        }
    }
    std::string extension = name.size() < 4 ? "" : name.substr(name.size() - 4);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".inf" || extension == ".rmp") {
        return std::nullopt;
    }
    try {
        minigolf::BmxFile file(data);
        if (file.entries().empty()) {
            return std::nullopt;
        }
        return file;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

// Decodes every sprite, then every depth map against the first image resource
// whose opaque pixel counts match.
void verifySprites(const std::filesystem::path& path) {
    struct Resource {
        std::string name;
        minigolf::BmxFile file;
        bool depth;
        std::vector<std::size_t> opaque;
    };
    const minigolf::RbxArchive archive(path);
    std::vector<Resource> resources;
    for (const auto& entry : archive.entries()) {
        if (auto file = parseSprites(entry.name, archive.readEntry(entry))) {
            const bool depth = file->holdsDepth();
            resources.push_back(Resource{entry.name, std::move(*file), depth, {}});
        }
    }
    std::size_t images = 0;
    std::size_t empty = 0;
    std::size_t depthMaps = 0;
    Crc32 crc;
    for (Resource& resource : resources) {
        if (resource.depth) {
            continue;
        }
        for (std::size_t index = 0; index < resource.file.entries().size(); ++index) {
            const auto pixels = resource.file.decodeImage(index);
            ++(resource.file.entries()[index].empty() ? empty : images);
            std::size_t opaque = 0;
            for (const std::uint8_t pixel : pixels) {
                crc.update(pixel);
                opaque += pixel != 0;
            }
            resource.opaque.push_back(opaque);
        }
    }
    for (const Resource& resource : resources) {
        if (!resource.depth) {
            continue;
        }
        const std::size_t count = resource.file.entries().size();
        const auto matches = [&](const Resource& candidate) {
            if (candidate.depth || candidate.opaque.size() != count) {
                return false;
            }
            for (std::size_t index = 0; index < count; ++index) {
                if (resource.file.payloadSize(index) != candidate.opaque[index] * 2) {
                    return false;
                }
            }
            return true;
        };
        const auto companion = std::find_if(resources.begin(), resources.end(), matches);
        if (companion == resources.end()) {
            throw std::runtime_error("No image resource matches the depth maps of " +
                                     resource.name);
        }
        for (std::size_t index = 0; index < count; ++index) {
            for (const std::uint16_t depth :
                 resource.file.decodeDepth(index, companion->opaque[index])) {
                crc.update(static_cast<std::uint8_t>(depth & 0xff));
                crc.update(static_cast<std::uint8_t>(depth >> 8));
            }
            ++depthMaps;
        }
    }
    std::cout << path.filename().string() << ": " << resources.size() << " resources, " << images
              << " images, " << empty << " empty, " << depthMaps << " depth maps, crc32 "
              << std::hex << std::setw(8) << std::setfill('0') << crc.value() << std::dec
              << std::setfill(' ') << '\n';
}

// Renders courses, all by default, from every camera and in every model state.
void verifyScenes(const std::filesystem::path& gameDirectory, std::vector<std::string> names) {
    if (names.empty()) {
        names = minigolf::engine::readCourseNames(
            *minigolf::engine::openGameResources(gameDirectory));
    }
    for (const std::string& name : names) {
        minigolf::engine::Course course(gameDirectory, name);
        const auto& scene = course.scene();
        const auto& models = scene.models();
        minigolf::engine::Screen screen;
        std::size_t frames = 0;
        Crc32 crc;
        const auto render = [&](std::uint32_t camera, const std::vector<std::uint32_t>& states) {
            course.render(screen, camera, states);
            for (const std::uint8_t pixel : screen.pixels()) {
                crc.update(pixel);
            }
            ++frames;
        };
        for (std::uint32_t camera = 1; camera <= scene.cameraCount(); ++camera) {
            std::uint32_t steps = 1;
            for (const auto& model : models) {
                if (scene.findView(model, camera) != nullptr) {
                    steps = std::max(steps, model.stateCount);
                }
            }
            // Step 0 shows the background; then all models advance together.
            for (std::uint32_t step = 0; step < steps; ++step) {
                std::vector<std::uint32_t> states;
                for (const auto& model : models) {
                    const bool shown = step != 0 && step < model.stateCount;
                    states.push_back(shown ? step + 1 : 0);
                }
                render(camera, states);
            }
        }
        std::cout << name << ": " << scene.cameraCount() << " cameras, " << models.size()
                  << " models, " << frames << " frames, crc32 " << std::hex << std::setw(8)
                  << std::setfill('0') << crc.value() << std::dec << std::setfill(' ') << '\n';
    }
}

// Decodes every sound.
void verifySounds(const std::filesystem::path& path) {
    const minigolf::RbxArchive archive(path);
    std::size_t count = 0;
    Crc32 crc;
    for (const auto& entry : archive.entries()) {
        const auto data = archive.readEntry(entry);
        constexpr std::array<std::uint8_t, 4> magic{'W', 'A', 'X', ':'};
        if (data.size() < magic.size() || !std::equal(magic.begin(), magic.end(), data.begin())) {
            continue;
        }
        for (const std::int16_t sample : minigolf::engine::decodeWax(data).samples) {
            crc.update(static_cast<std::uint8_t>(sample));
            crc.update(static_cast<std::uint8_t>(sample >> 8));
        }
        ++count;
    }
    std::cout << path.filename().string() << ": " << count << " sounds, crc32 " << std::hex
              << std::setw(8) << std::setfill('0') << crc.value() << std::dec << std::setfill(' ')
              << '\n';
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
        if (command == "bmx-verify" && argc >= 3) {
            for (const char* path : std::span(argv + 2, static_cast<std::size_t>(argc - 2))) {
                verifySprites(path);
            }
            return 0;
        }
        if (command == "wax-verify" && argc >= 3) {
            for (const char* path : std::span(argv + 2, static_cast<std::size_t>(argc - 2))) {
                verifySounds(path);
            }
            return 0;
        }
        if (command == "scene-verify" && argc >= 3) {
            verifyScenes(argv[2], {argv + 3, argv + argc});
            return 0;
        }
        if (command == "computer-verify" && argc >= 4) {
            return playComputers(argv[2], {argv + 4, argv + argc}, std::stoi(argv[3])) ? 0 : 1;
        }
        if (command == "computer-maps" && argc >= 4) {
            return writeCourseMaps(argv[2], {argv + 4, argv + argc}, argv[3]) ? 0 : 1;
        }
        if (command == "network-verify" && argc >= 3) {
            return checkNetworkGames(argv[2], {argv + 3, argv + argc}) ? 0 : 1;
        }
        if (command == "play-verify" && argc >= 4) {
            return playCourses(argv[2], {argv + 4, argv + argc}, std::stoi(argv[3])) ? 0 : 1;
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
