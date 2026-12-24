#pragma once

#include "core/data_locator.hpp"
#include "ui/canvas.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace minigolf::ui {

// What the program of an edition of the game holds in its code: the names of
// its files, a few texts, and the places of the buttons whose pictures were
// redrawn. All the rest is read from the files.
struct EditionDetails {
    const char* texts;     // File of the dialogs and texts.
    const char* pictures;  // File of the pictures of the menus.
    const char* menu;      // Resource of the menu bar.

    const char* player;     // Name of a player who did not sign in.
    const char* date;       // Format of the dates of the best scores.
    const char* firstDate;  // Of the ranks that nobody holds.
    const char* resetDate;  // Of the ranks freed by the player.

    // Addresses, in the memory of the program, of the entries of the menu bar
    // named after the player: putt, power bar and aim line.
    std::array<std::uint32_t, 3> namedEntries;
    // Hidden messages of the credits, and how far they are below those of 1.1.
    std::size_t dedications;
    std::uint32_t dedicationShift;

    // A game of the 18 holes without signing in, in place of the network games.
    bool quickGame;

    struct {
        Rect normal, byHole, race, mainMenu;
    } newGame;
    struct {
        Rect cancel, help;
    } holes;
    Rect playerPicture;
    struct {
        Rect cancel, targeting;
    } preferences;
    struct {
        Rect resume, mainMenu, restart, otherHole, realPutting, barPutting, aimLine, powerBar;
    } options;
};

const EditionDetails& editionDetails(Edition edition);

}  // namespace minigolf::ui
