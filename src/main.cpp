#include "core/data_locator.hpp"
#include "engine/cd_music.hpp"
#include "platform/application.hpp"
#include "platform/course_viewer.hpp"
#include "platform/process.hpp"
#include "platform/sdl_platform.hpp"

#include <SDL.h>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

void printUsage(const char* executable) {
    std::cout << "Usage:\n"
              << "  " << executable << " [--play GAME_DIRECTORY] [--fullscreen] [--no-intro]\n"
              << "      [--synthesizer] [--user-directory DIRECTORY] [--seed N] [--script FILE]\n"
              << "      [--original | --enhanced] [--offline]\n"
              << "  " << executable << " --version\n"
              << "  " << executable << " --check-data GAME_DIRECTORY\n"
              << "  " << executable << " --smoke-test [--frames N]\n"
              << "  " << executable << " --view GAME_DIRECTORY COURSE [--camera N] [--no-models]\n"
              << "      [--frames N] [--screenshot NEW_FILE.bmp]\n\n"
              << "--view shows a course such as BIGSHOE. Left/Right: camera, M: models, "
                 "Space: pause, Esc: quit.\n"
              << "Without --play, the game is looked for in the current directory and in that of "
                 "the program.\n"
              << "Settings and best scores are kept in the user directory. Alt+Enter: full "
                 "screen.\n";
}

int parseCount(const std::string& text) {
    std::size_t consumed = 0;
    const int value = std::stoi(text, &consumed);
    if (consumed != text.size() || value < 0) {
        throw std::invalid_argument("invalid number: " + text);
    }
    return value;
}

// The files of the game, in the directory or in its MINIGOLF directory.
std::optional<minigolf::DataReport> findGame(const std::filesystem::path& root) {
    std::error_code error;
    if (!std::filesystem::is_directory(root, error)) {
        return std::nullopt;
    }
    minigolf::DataReport report = minigolf::inspectGameData(root);
    return report.ok() ? std::optional(std::move(report)) : std::nullopt;
}

// Memory that SDL allocated for a path.
std::filesystem::path takePath(char* text) {
    const std::filesystem::path path = text != nullptr ? text : ".";
    SDL_free(text);
    return path;
}

int playGame(int argc, char** argv) {
    minigolf::ApplicationOptions options;
    std::filesystem::path root;
    for (int index = 1; index < argc; ++index) {
        const std::string option = argv[index];
        const bool hasValue = index + 1 < argc;
        if (option == "--play" && hasValue) {
            root = argv[++index];
        } else if (option == "--user-directory" && hasValue) {
            options.userDirectory = argv[++index];
        } else if (option == "--script" && hasValue) {
            options.script = argv[++index];
        } else if (option == "--seed" && hasValue) {
            options.seed = static_cast<std::uint32_t>(parseCount(argv[++index]));
        } else if (option == "--fullscreen") {
            options.fullscreen = true;
        } else if (option == "--no-intro") {
            options.introduction = false;
        } else if (option == "--synthesizer") {
            options.synthesizer = true;
        } else if (option == "--original") {
            options.playedEdition = minigolf::game::Enhancements::Edition::original;
        } else if (option == "--enhanced") {
            options.playedEdition = minigolf::game::Enhancements::Edition::enhanced;
        } else if (option == "--offline") {
            options.offline = true;
        } else {
            printUsage(argv[0]);
            return 2;
        }
    }
    std::optional<minigolf::DataReport> found = findGame(root.empty() ? "." : root);
    if (!found && root.empty()) {
        found = findGame(takePath(SDL_GetBasePath()));
    }
    if (!found) {
        throw std::runtime_error(
            "the files of 3D Ultra Minigolf, English 1.1 or French 1.0, were not found; "
            "use --play GAME_DIRECTORY");
    }
    options.gameDirectory = found->root / found->prefix;
    options.dataDirectory = found->root;
    options.edition = found->edition;
    if (options.userDirectory.empty()) {
        options.userDirectory = takePath(SDL_GetPrefPath("", "3d-ultra-minigolf"));
    }
    options.executable = minigolf::currentExecutable();
    options.version = MINIGOLF_VERSION;
    if (minigolf::runApplication(options) &&
        !minigolf::relaunch(options.executable, argc, argv)) {
        throw std::runtime_error("the new version is installed; please start the game again");
    }
    return 0;
}

int viewCourse(int argc, char** argv) {
    minigolf::CourseViewerOptions options;
    // Accept the installation directory or its parent, like --check-data.
    const std::string root = argv[2];
    options.gameDirectory =
        std::filesystem::path(root) / minigolf::inspectGameData(root).prefix;
    options.course = argv[3];
    for (int index = 4; index < argc; ++index) {
        const std::string option = argv[index];
        const bool hasValue = index + 1 < argc;
        if (option == "--no-models") {
            options.showModels = false;
        } else if (option == "--camera" && hasValue) {
            options.camera = static_cast<std::uint32_t>(parseCount(argv[++index]));
        } else if (option == "--frames" && hasValue) {
            options.frames = parseCount(argv[++index]);
        } else if (option == "--screenshot" && hasValue) {
            options.screenshot = argv[++index];
        } else {
            printUsage(argv[0]);
            return 2;
        }
    }
    return minigolf::runCourseViewer(options);
}

int checkData(const std::string& root) {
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
    std::cout << "Data layout: " << (report.ok() ? "ok" : "failed")
              << " (sizes only; use tools/verify_release.py for SHA-256)\n";
    if (const auto cd = minigolf::engine::findCdImage(report.root, report.root / report.prefix)) {
        std::cout << "CD music: " << cd->trackCount() << " tracks\n";
    } else {
        std::cout << "CD music: none (optional .cue and .bin files)\n";
    }
    return report.ok() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--version") {
            std::cout << "minigolf-reconstruction " << MINIGOLF_VERSION << "\n"
                      << "Playable reconstruction in progress; needs the files of the game.\n";
            return 0;
        }
        if (argc == 3 && std::string(argv[1]) == "--check-data") {
            return checkData(argv[2]);
        }
        if (argc >= 2 && std::string(argv[1]) == "--smoke-test") {
            int frames = 120;
            if (argc == 4 && std::string(argv[2]) == "--frames") {
                frames = parseCount(argv[3]);
            } else if (argc != 2) {
                printUsage(argv[0]);
                return 2;
            }
            return minigolf::runSdlSmokeTest(frames);
        }
        if (argc >= 4 && std::string(argv[1]) == "--view") {
            return viewCourse(argc, argv);
        }
        if (argc == 2 && std::string(argv[1]) == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        return playGame(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        // Whoever starts the game from its icon does not see the console.
        if (argc == 1) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "3D Ultra Minigolf", error.what(),
                                     nullptr);
        }
        return 1;
    }
}
