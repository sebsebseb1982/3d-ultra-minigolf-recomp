#pragma once

#include "core/win_resources.hpp"
#include "game/configuration.hpp"
#include "ui/canvas.hpp"

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace minigolf::ui {

// Windows virtual keys, which the game itself uses.
enum Key : int {
    kBackspace = 0x08,
    kTab = 0x09,
    kEnter = 0x0d,
    kEscape = 0x1b,
    kControl = 0x11,
    kSpace = 0x20,
    kPageUp = 0x21,
    kPageDown = 0x22,
    kEnd = 0x23,
    kHome = 0x24,
    kLeft = 0x25,
    kUp = 0x26,
    kRight = 0x27,
    kDown = 0x28,
    kDelete = 0x2e,
    kF1 = 0x70,
};

struct Event {
    enum class Type { move, leftDown, leftUp, rightDown, rightUp, key, character, wheel };

    Type type = Type::move;
    int x = 0;  // Of the pointer.
    int y = 0;
    float offsetX = 0;  // See game::Mouse.
    float offsetY = 0;
    int key = 0;  // Also the direction of the wheel.
    bool shift = false;
    bool controller = false;  // A key made of a game controller button.
    char character = 0;  // Windows-1252.
    std::uint32_t milliseconds = 0;
};

// Thrown by Host::nextFrame() to leave the menus when the window is closed.
class WindowClosed : public std::exception {
public:
    const char* what() const noexcept override { return "The window was closed"; }
};

// What the menus need from the program that shows them.
class Host {
public:
    virtual ~Host() = default;

    // Shows a picture with a pointer over it, if any, and waits for the next
    // frame. Returns what happened meanwhile.
    virtual const std::vector<Event>& nextFrame(const Canvas& canvas,
                                                const PointerImage* pointer) = 0;
    virtual void pointerPosition(int& x, int& y) const = 0;
    // What a larger window adds to this position, for a precise aim.
    virtual void pointerOffset(float& x, float& y) const { x = y = 0; }
    virtual void movePointer(int x, int y) = 0;
    virtual std::uint32_t milliseconds() const = 0;
    virtual bool keyHeld(int key) const = 0;

    // Applies the volumes and the brightness.
    virtual void applyPreferences(const game::Configuration& configuration) = 0;
    virtual void openAddress(const std::string& address) = 0;
};

}  // namespace minigolf::ui
