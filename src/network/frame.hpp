#pragma once
// Port addition: what happens in one frame of a network game, on the computer
// of the player who plays. The others only have to do the same.

#include "game/input.hpp"
#include "network/bytes.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::network {

struct Frame {
    game::Input input;
    int ticks = 0;
    bool menuUsed = false;
    bool undo = false;    // Before the rest, like the next ones.
    bool giveUp = false;
    int removed = 0;      // A player who left the game, or 0.

    // The settings that change the game.
    bool barControl = true;
    bool powerBar = true;
    bool aimLine = false;
    bool preciseAim = false;
    bool targeting = true;

    // Of the mouse, when its speed counts.
    struct Move {
        int x = 0;
        int y = 0;
        std::uint32_t milliseconds = 0;
    };
    std::vector<Move> moves;

    // Known once the frame is played.
    std::uint32_t hidden = 0;  // See game::SceneLog.
    std::uint32_t check = 0;   // The state of the game, which must be the same.
};

Bytes encode(const Frame& frame);
// Throws ProtocolError if the port cannot have sent it.
Frame decode(std::span<const std::uint8_t> bytes);

}  // namespace minigolf::network
