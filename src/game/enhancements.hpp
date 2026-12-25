#pragma once
// Port addition: what the port adds to the original game, and the choices of
// the player about it. The settings of the original stay in MINIGOLF.INI.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace minigolf::game {

struct Enhancements {
    enum class Edition { original, enhanced };

    // Not chosen yet at the first launch.
    std::optional<Edition> edition;
    bool askEdition = false;  // At each launch.

    // Those that the original edition ignores.
    bool computers = true;         // Can take the place of players.
    int computerSpeed = 1;         // 1, 2 or 4 times faster, during their turns.
    bool fastForward = true;       // While the space bar is held.
    bool quickTransitions = true;  // Between two courses.
    bool longAimLine = true;
    bool preciseAim = true;        // The putter turns without steps.
    bool smoothing = true;         // Of the picture, when it fills a larger window.

    // Those that do not change the game.
    bool cdMusic = true;               // Instead of MIDI, if there is an image of the CD.
    bool fullscreen = false;
    std::string language;              // Empty: that of the game files.
    std::optional<bool> checkUpdates;  // Never goes online before being asked.
    std::string networkAddress;        // Of the last network game that was joined.

    bool enhanced() const noexcept { return edition == Edition::enhanced; }
    // Without what the original edition does not have.
    Enhancements inUse() const;

    void read(std::string_view text);
    std::string write() const;
};

// The default choices if there is no file.
Enhancements loadEnhancements(const std::filesystem::path& path);
void saveEnhancements(const std::filesystem::path& path, const Enhancements& enhancements);

}  // namespace minigolf::game
