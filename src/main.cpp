#include "core/data_locator.hpp"
#include "platform/course_viewer.hpp"
#include "platform/sdl_platform.hpp"

#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void printUsage(const char* executable) {
    std::cout << "Usage:\n"
              << "  " << executable << " --version\n"
              << "  " << executable << " --check-data GAME_DIRECTORY\n"
              << "  " << executable << " --smoke-test [--frames N]\n"
              << "  " << executable << " --view GAME_DIRECTORY COURSE [--camera N] [--no-models]\n"
              << "      [--frames N] [--screenshot NEW_FILE.bmp]\n\n"
              << "--view shows a course such as BIGSHOE. Left/Right: camera, M: models, "
                 "Space: pause, Esc: quit.\n"
              << "The game engine is under reconstruction. --smoke-test only checks SDL2; "
                 "it is not gameplay.\n";
}

int parseCount(const std::string& text) {
    std::size_t consumed = 0;
    const int value = std::stoi(text, &consumed);
    if (consumed != text.size() || value < 0) {
        throw std::invalid_argument("invalid number: " + text);
    }
    return value;
}

int viewCourse(int argc, char** argv) {
    minigolf::CourseViewerOptions options;
    // Accept the installation directory or its parent, like --check-data.
    const std::string root = argv[2];
    options.gameDirectory =
        std::filesystem::path(root) / minigolf::inspectV11Data(root).prefix;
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
    std::cout << "Data layout: " << (report.ok() ? "ok" : "failed")
              << " (sizes only; use tools/verify_release.py for SHA-256)\n";
    return report.ok() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--version") {
            std::cout << "minigolf-reconstruction " << MINIGOLF_VERSION << "\n"
                      << "Engine status: reconstruction in progress; no gameplay yet.\n";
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
        printUsage(argv[0]);
        return argc == 1 ? 2 : 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
