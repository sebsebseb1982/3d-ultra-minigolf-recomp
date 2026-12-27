#pragma once

#include "platform/sdl_audio.hpp"
#include "platform/sdl_display.hpp"
#include "ui/host.hpp"
#include "ui/menu_bar.hpp"

#include <SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace minigolf {

// Actions replayed instead of those of a player, to test the program. Each
// line of the file is one of:
//   move X Y | click X Y | right X Y | press X Y | release X Y
//   key NUMBER | type TEXT | wait FRAMES | shot NEW_FILE.bmp | pace | quit
// The clock then only depends on the number of frames. They follow each other
// at once, or as fast as in a game after "pace", for the network games.
class InputScript {
public:
    struct Action {
        std::string name;
        std::string text;
        int x = 0;
        int y = 0;
    };

    explicit InputScript(const std::filesystem::path& path);
    // The next action to do in this frame, if any.
    const Action* next();

private:
    std::vector<Action> actions_;
    std::size_t position_ = 0;
    int waiting_ = 0;
};

// The window of the game, its keyboard, its mouse and its controllers.
class GameWindow final : public ui::Host {
public:
    struct Options {
        bool fullscreen = false;
        std::filesystem::path script;  // Of an InputScript, if not empty.
    };

    GameWindow(const Options& options, SdlAudio& audio);

    const std::vector<ui::Event>& nextFrame(const ui::Canvas& canvas,
                                            const PointerImage* pointer) override;
    void pointerPosition(int& x, int& y) const override;
    void pointerOffset(float& x, float& y) const override;
    void movePointer(int x, int y) override;
    std::uint32_t milliseconds() const override;
    bool keyHeld(int key) const override;
    void applyPreferences(const game::Configuration& configuration) override;
    void openAddress(const std::string& address) override;

    // Shows a menu bar over the game when the pointer goes to it.
    struct MenuCommands {
        std::function<std::vector<MenuEntry>()> entries;  // In their current state.
        // Gets what is shown to put its dialogs over it.
        std::function<void(std::uint32_t command, const ui::Canvas& shown)> execute;
    };
    void setMenuBar(ui::MenuBar& bar, MenuCommands commands);

    void setIcon(const IconImage& icon) { display_.setIcon(icon); }
    bool fullscreen() const { return display_.fullscreen(); }
    void setFullscreen(bool fullscreen) {
        if (fullscreen != display_.fullscreen()) {
            display_.toggleFullscreen();
        }
    }
    void setSmoothing(bool smooth) { display_.setSmoothing(smooth); }
    // The space bar, or a button of the controller, is held to go faster.
    bool fasterHeld() const;

    // Keeps the mouse inside the window.
    void confinePointer(bool confined);
    // The direction pad moves the pointer slowly instead of sending keys.
    void useDirectionsAsPointer(bool enabled) noexcept { directionsMovePointer_ = enabled; }

private:
    void showFrame(const ui::Canvas& canvas, const PointerImage* pointer);
    void readEvents();
    void readEvent(const SDL_Event& event);
    void readKey(const SDL_KeyboardEvent& event);
    void readControllerButton(const SDL_ControllerButtonEvent& event);
    void movePointerWithController();
    void replay(const InputScript::Action& action);
    void add(ui::Event::Type type, int key = 0);
    void setPointer(int x, int y);
    // Where SDL says that the mouse is, in whole pixels of the frame.
    void followMouse(int x, int y);
    void waitForNextFrame();

    SdlAudio& audio_;
    SdlDisplay display_;
    ui::MenuBar* menuBar_ = nullptr;
    MenuCommands commands_;
    bool usingMenu_ = false;
    std::vector<ui::Event> events_;
    std::vector<std::uint32_t> frame_;
    std::optional<InputScript> script_;
    std::uint32_t scriptTime_ = 0;
    bool paced_ = false;
    int x_ = SdlDisplay::kWidth / 2;
    int y_ = SdlDisplay::kHeight / 2;
    // The same position without rounding, from the mouse or a controller.
    float exactX_ = SdlDisplay::kWidth / 2;
    float exactY_ = SdlDisplay::kHeight / 2;
    bool shift_ = false;
    bool directionsMovePointer_ = false;
    std::uint32_t frameEnd_ = 0;
    std::uint32_t lastFrame_ = 0;
};

}  // namespace minigolf
