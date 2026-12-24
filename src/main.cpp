#include "core/data_locator.hpp"
#include "platform/sdl_platform.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void printUsage(const char* executable) {
    std::cout << "Usage:\n"
              << "  " << executable << " --version\n"
              << "  " << executable << " --check-data GAME_DIRECTORY\n"
              << "  " << executable << " --smoke-test [--frames N]\n\n"
              << "The game engine is under reconstruction. --smoke-test only checks SDL2; "
                 "it is not gameplay.\n";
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
                std::size_t consumed = 0;
                frames = std::stoi(argv[3], &consumed);
                if (consumed != std::string(argv[3]).size()) {
                    throw std::invalid_argument("invalid frame count");
                }
            } else if (argc != 2) {
                printUsage(argv[0]);
                return 2;
            }
            return minigolf::runSdlSmokeTest(frames);
        }
        printUsage(argv[0]);
        return argc == 1 ? 2 : 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
