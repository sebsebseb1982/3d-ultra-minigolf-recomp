#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace minigolf::game {

// The mouse as the game samples it once per frame (FUN_0041f8e0), in the
// 640x480 frame.
struct Mouse {
    int x = 320;
    int y = 240;
    // What the mouse of a larger window adds to them (port addition).
    float offsetX = 0;
    float offsetY = 0;
    bool left = false;
    bool right = false;
    bool leftBefore = false;  // Buttons of the previous frame.
    bool rightBefore = false;

    bool leftClicked() const noexcept { return left && !leftBefore; }
    bool rightClicked() const noexcept { return right && !rightBefore; }
};

struct Input {
    Mouse mouse;
    int key = 0;  // Windows virtual key pressed since the last frame, or 0.
    bool shift = false;
    std::uint32_t milliseconds = 0;  // On the clock of the MouseTrail.
};

// Mouse movements with their dates, from which the "real putting" mode derives
// the speed of the putter (FUN_0041fa80, FUN_0041fbf0 and FUN_0041fc40).
class MouseTrail {
public:
    bool enabled() const noexcept { return enabled_; }
    // Starts recording with the pointer at the given place.
    void enable(int x, int y, std::uint32_t milliseconds);
    void disable() noexcept { enabled_ = false; }
    void add(int x, int y, std::uint32_t milliseconds);
    // Pixels per tick of the original since the last call; false if the mouse
    // has not moved.
    bool velocity(float& x, float& y);

private:
    struct Point {
        int x = 0;
        int y = 0;
        std::uint32_t time = 0;
    };
    static constexpr std::size_t kSize = 32;

    std::array<Point, kSize> points_{};
    std::size_t first_ = 0;
    std::size_t next_ = 0;
    Point reference_;
    bool enabled_ = false;
};

}  // namespace minigolf::game
