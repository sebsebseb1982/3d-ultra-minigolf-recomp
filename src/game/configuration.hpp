#pragma once

#include "game/simulation.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace minigolf::game {

// Preferences kept from one run to the next, in the format of MINIGOLF.INI.
struct Configuration {
    static constexpr std::size_t kNames = 10;
    static constexpr std::size_t kLongestName = 16;

    bool sound = true;
    bool music = true;
    int soundVolume = 70;  // 0 to 100.
    int musicVolume = 40;
    int brightness = 50;   // 1 to 100.
    Settings settings;     // Its players are those of the current game.
    bool introduced = false;  // The putting lesson has been shown.
    std::array<std::string, kNames> names;  // The first four are the last players.

    // The names are the given one, followed by a number.
    explicit Configuration(std::string_view player = "Player");
    // Unknown lines are ignored; missing ones leave the default value.
    void read(std::string_view text);
    std::string write() const;

    // Moves the replaced name to the names that can be chosen again.
    void rename(std::size_t player, const std::string& name);
};

Configuration loadConfiguration(const std::filesystem::path& path, std::string_view player);
void saveConfiguration(const std::filesystem::path& path, const Configuration& configuration);

}  // namespace minigolf::game
