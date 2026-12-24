#pragma once

#include "core/data_locator.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>

namespace minigolf {

struct ApplicationOptions {
    std::filesystem::path gameDirectory;
    Edition edition = Edition::english11;
    std::filesystem::path userDirectory;  // Settings and best scores.
    bool fullscreen = false;
    bool synthesizer = false;  // Instead of the MIDI sequencer of the system.
    bool introduction = true;
    std::filesystem::path script;        // See InputScript.
    std::optional<std::uint32_t> seed;   // Of the random numbers.
};

// Plays the game until the player quits.
int runApplication(const ApplicationOptions& options);

}  // namespace minigolf
