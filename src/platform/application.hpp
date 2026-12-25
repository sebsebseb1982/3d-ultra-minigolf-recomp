#pragma once

#include "core/data_locator.hpp"
#include "game/enhancements.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace minigolf {

struct ApplicationOptions {
    std::filesystem::path gameDirectory;
    std::filesystem::path dataDirectory;  // That one or its parent: may hold the CD image.
    Edition edition = Edition::english11;
    std::filesystem::path userDirectory;  // Settings and best scores.
    bool fullscreen = false;
    bool synthesizer = false;  // Instead of the MIDI sequencer of the system.
    bool introduction = true;
    std::filesystem::path script;        // See InputScript.
    std::optional<std::uint32_t> seed;   // Of the random numbers.
    // Port additions.
    std::filesystem::path executable;    // Of this program; empty if unknown.
    std::string version;                 // Of this program.
    bool offline = false;                // Never looks for updates.
    std::optional<game::Enhancements::Edition> playedEdition;  // Instead of asking.
};

// Plays the game until the player quits. Returns true if the program was
// replaced by a newer version, which has to be started.
bool runApplication(const ApplicationOptions& options);

}  // namespace minigolf
