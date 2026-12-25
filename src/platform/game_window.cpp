#include "platform/game_window.hpp"

#include "platform/pixel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace minigolf {
namespace {

using ui::Event;

constexpr std::uint32_t kFrameDuration = 16;  // Milliseconds, a tick of the game.
constexpr int kDeadZone = 6000;               // Of the sticks, out of 32767.
constexpr float kStickSpeed = 0.6F;           // Pixels per millisecond.
constexpr float kDirectionSpeed = 0.05F;

// Windows virtual keys of the others: letters, digits and function keys follow
// the same order.
int virtualKey(SDL_Keycode key) {
    if (key >= SDLK_a && key <= SDLK_z) {
        return key - SDLK_a + 'A';
    }
    if (key >= SDLK_0 && key <= SDLK_9) {
        return key;
    }
    if (key >= SDLK_F1 && key <= SDLK_F12) {
        return key - SDLK_F1 + ui::kF1;
    }
    switch (key) {
        case SDLK_BACKSPACE: return ui::kBackspace;
        case SDLK_TAB: return ui::kTab;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return ui::kEnter;
        case SDLK_ESCAPE: return ui::kEscape;
        case SDLK_SPACE: return ui::kSpace;
        case SDLK_PAGEUP: return ui::kPageUp;
        case SDLK_PAGEDOWN: return ui::kPageDown;
        case SDLK_END: return ui::kEnd;
        case SDLK_HOME: return ui::kHome;
        case SDLK_LEFT: return ui::kLeft;
        case SDLK_UP: return ui::kUp;
        case SDLK_RIGHT: return ui::kRight;
        case SDLK_DOWN: return ui::kDown;
        case SDLK_DELETE: return ui::kDelete;
        default: return 0;
    }
}

// The characters of a UTF-8 text that Windows-1252 shares with Latin-1.
std::string toLatin(std::string_view text) {
    std::string result;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto byte = static_cast<unsigned char>(text[index]);
        if (byte < 0x80) {
            result += text[index];
        } else if ((byte == 0xc2 || byte == 0xc3) && index + 1 < text.size()) {
            const auto next = static_cast<unsigned char>(text[++index]);
            result += static_cast<char>((byte & 3) << 6 | (next & 0x3f));
        }
    }
    return result;
}

}  // namespace

InputScript::InputScript(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Cannot open " + path.string());
    }
    for (std::string line; std::getline(input, line);) {
        std::istringstream words(line);
        Action action;
        if (!(words >> action.name) || action.name.starts_with('#')) {
            continue;
        }
        if (action.name == "type" || action.name == "shot") {
            std::getline(words >> std::ws, action.text);
        } else if (action.name != "quit" && action.name != "pace") {
            words >> action.x;
            if (action.name != "key" && action.name != "wait") {
                words >> action.y;
            }
            if (!words) {
                throw std::runtime_error("Invalid action: " + line);
            }
        }
        actions_.push_back(std::move(action));
    }
}

const InputScript::Action* InputScript::next() {
    if (waiting_ > 0) {
        --waiting_;
        return nullptr;
    }
    if (position_ == actions_.size()) {
        return nullptr;
    }
    const Action& action = actions_[position_++];
    if (action.name == "wait") {
        waiting_ = action.x - 1;
        return nullptr;
    }
    return &action;
}

GameWindow::GameWindow(const Options& options, SdlAudio& audio)
    : audio_(audio), display_("3D Ultra Minigolf") {
    if (options.fullscreen) {
        display_.toggleFullscreen();
    }
    if (!options.script.empty()) {
        script_.emplace(options.script);
    }
    SDL_ShowCursor(SDL_DISABLE);
    SDL_StartTextInput();
    display_.mousePosition(exactX_, exactY_);
    followMouse(static_cast<int>(exactX_), static_cast<int>(exactY_));
    lastFrame_ = milliseconds();
}

std::uint32_t GameWindow::milliseconds() const {
    return script_ ? scriptTime_ : static_cast<std::uint32_t>(SDL_GetTicks());
}

bool GameWindow::keyHeld(int key) const {
    if (script_) {
        return false;
    }
    if (key == ui::kControl) {
        return (SDL_GetModState() & KMOD_CTRL) != 0;
    }
    const SDL_Keycode code = key >= 'A' && key <= 'Z' ? key - 'A' + SDLK_a : key;
    return SDL_GetKeyboardState(nullptr)[SDL_GetScancodeFromKey(code)] != 0;
}

bool GameWindow::fasterHeld() const {
    SDL_GameController* const controller = display_.controller();
    return keyHeld(ui::kSpace) ||
           (controller != nullptr && !script_ &&
            SDL_GameControllerGetButton(controller, SDL_CONTROLLER_BUTTON_Y) != 0);
}

void GameWindow::setPointer(int x, int y) {
    x_ = std::clamp(x, 0, SdlDisplay::kWidth - 1);
    y_ = std::clamp(y, 0, SdlDisplay::kHeight - 1);
}

void GameWindow::pointerPosition(int& x, int& y) const {
    x = x_;
    y = y_;
}

void GameWindow::pointerOffset(float& x, float& y) const {
    x = exactX_ - static_cast<float>(x_);
    y = exactY_ - static_cast<float>(y_);
}

void GameWindow::followMouse(int x, int y) {
    setPointer(x, y);
    display_.mousePosition(exactX_, exactY_);
    // The mouse may have moved since the event that gave this position.
    constexpr float kMost = 0.99F;
    const auto left = static_cast<float>(x_);
    const auto top = static_cast<float>(y_);
    exactX_ = std::clamp(exactX_, left, left + kMost);
    exactY_ = std::clamp(exactY_, top, top + kMost);
}

void GameWindow::movePointer(int x, int y) {
    setPointer(x, y);
    exactX_ = static_cast<float>(x_);
    exactY_ = static_cast<float>(y_);
    if (!script_) {
        display_.moveMouse(x_, y_);
    }
}

void GameWindow::confinePointer(bool confined) {
    if (!script_) {
        display_.confineMouse(confined);
    }
}

void GameWindow::applyPreferences(const game::Configuration& configuration) {
    audio_.setOptions({configuration.sound, configuration.music, configuration.soundVolume,
                       configuration.musicVolume});
}

void GameWindow::openAddress(const std::string& address) {
    if (script_) {
        return;
    }
#if SDL_VERSION_ATLEAST(2, 0, 14)
    if (SDL_OpenURL(address.c_str()) == 0) {
        return;
    }
#endif
    std::cerr << "Cannot open " << address << '\n';
}

void GameWindow::add(Event::Type type, int key) {
    Event event;
    event.type = type;
    event.x = x_;
    event.y = y_;
    pointerOffset(event.offsetX, event.offsetY);
    event.key = key;
    event.shift = shift_;
    event.milliseconds = milliseconds();
    events_.push_back(event);
}

void GameWindow::setMenuBar(ui::MenuBar& bar, MenuCommands commands) {
    menuBar_ = &bar;
    commands_ = std::move(commands);
}

const std::vector<Event>& GameWindow::nextFrame(const ui::Canvas& canvas,
                                                const PointerImage* pointer) {
    // The bar does not move while the game hides the pointer.
    if (menuBar_ != nullptr && !usingMenu_ && pointer != nullptr) {
        menuBar_->update(milliseconds(), y_);
    }
    if (menuBar_ == nullptr || usingMenu_ || !menuBar_->visible()) {
        showFrame(canvas, pointer);
        return events_;
    }
    const std::vector<MenuEntry> entries = commands_.entries();
    ui::Canvas withBar = canvas;
    menuBar_->draw(withBar, entries);
    showFrame(withBar, pointer != nullptr && menuBar_->contains(y_) ? &menuBar_->pointer()
                                                                    : pointer);
    if (pointer == nullptr) {
        return events_;
    }
    const auto overBar = [&](const Event& event) {
        return event.type == Event::Type::leftDown && menuBar_->contains(event.y);
    };
    const auto click = std::find_if(events_.begin(), events_.end(), overBar);
    if (click == events_.end()) {
        return events_;
    }
    const int x = click->x;
    const int y = click->y;
    usingMenu_ = true;
    if (const std::uint32_t command = menuBar_->choose(*this, canvas, entries, x, y)) {
        menuBar_->hide();
        commands_.execute(command, canvas);
    }
    usingMenu_ = false;
    events_.clear();
    return events_;
}

void GameWindow::showFrame(const ui::Canvas& canvas, const PointerImage* pointer) {
    const std::vector<std::uint32_t>* shown = &canvas.pixels();
    if (pointer != nullptr) {
        ui::Canvas withPointer = canvas;
        withPointer.draw(*pointer, x_, y_);
        frame_ = std::move(withPointer.pixels());
        shown = &frame_;
    }
    display_.present(*shown);
    audio_.update();
    events_.clear();
    if (script_) {
        scriptTime_ += kFrameDuration;
        if (paced_) {
            waitForNextFrame();
        }
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                throw ui::WindowClosed();
            }
        }
        if (const InputScript::Action* action = script_->next()) {
            if (action->name == "shot") {
                saveFrame(action->text, *shown);
            } else {
                replay(*action);
            }
        }
        return;
    }
    waitForNextFrame();
    readEvents();
}

void GameWindow::waitForNextFrame() {
    // The time restarts from 0 after 49 days.
    const std::uint32_t now = SDL_GetTicks();
    const std::uint32_t left = frameEnd_ - now;
    if (left <= kFrameDuration) {
        SDL_Delay(left);
        frameEnd_ += kFrameDuration;
    } else {
        frameEnd_ = now + kFrameDuration;
    }
}

void GameWindow::replay(const InputScript::Action& action) {
    if (action.name == "quit") {
        throw ui::WindowClosed();
    }
    if (action.name == "pace") {
        paced_ = true;
        return;
    }
    if (action.name == "key") {
        add(Event::Type::key, action.x);
        return;
    }
    if (action.name == "type") {
        for (const char character : action.text) {
            add(Event::Type::character);
            events_.back().character = character;
        }
        return;
    }
    setPointer(action.x, action.y);
    exactX_ = static_cast<float>(x_);
    exactY_ = static_cast<float>(y_);
    add(Event::Type::move);
    if (action.name == "click" || action.name == "press") {
        add(Event::Type::leftDown);
    }
    if (action.name == "click" || action.name == "release") {
        add(Event::Type::leftUp);
    }
    if (action.name == "right") {
        add(Event::Type::rightDown);
        add(Event::Type::rightUp);
    }
}

void GameWindow::readEvents() {
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {
        readEvent(event);
    }
    movePointerWithController();
}

void GameWindow::readEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_QUIT: throw ui::WindowClosed();
        case SDL_MOUSEMOTION: {
            // Events are already in the coordinates of the frame.
            followMouse(event.motion.x, event.motion.y);
            add(Event::Type::move);
            events_.back().milliseconds = event.motion.timestamp;
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP: {
            followMouse(event.button.x, event.button.y);
            const bool down = event.type == SDL_MOUSEBUTTONDOWN;
            if (event.button.button == SDL_BUTTON_LEFT) {
                add(down ? Event::Type::leftDown : Event::Type::leftUp);
            } else if (event.button.button == SDL_BUTTON_RIGHT) {
                add(down ? Event::Type::rightDown : Event::Type::rightUp);
            }
            break;
        }
        case SDL_MOUSEWHEEL:
            if (event.wheel.y != 0) {
                add(Event::Type::wheel, event.wheel.y > 0 ? 1 : -1);
            }
            break;
        case SDL_KEYDOWN: readKey(event.key); break;
        case SDL_KEYUP: shift_ = (event.key.keysym.mod & KMOD_SHIFT) != 0; break;
        case SDL_TEXTINPUT:
            for (const char character : toLatin(event.text.text)) {
                add(Event::Type::character);
                events_.back().character = character;
            }
            break;
        case SDL_CONTROLLERDEVICEADDED: display_.openController(event.cdevice.which); break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: readControllerButton(event.cbutton); break;
        default: break;
    }
}

void GameWindow::readKey(const SDL_KeyboardEvent& event) {
    shift_ = (event.keysym.mod & KMOD_SHIFT) != 0;
    if ((event.keysym.mod & KMOD_ALT) != 0) {
        if (event.keysym.sym == SDLK_RETURN && event.repeat == 0) {
            display_.toggleFullscreen();
        }
        return;
    }
    if (const int key = virtualKey(event.keysym.sym)) {
        add(Event::Type::key, key);
    }
}

void GameWindow::readControllerButton(const SDL_ControllerButtonEvent& event) {
    const bool down = event.type == SDL_CONTROLLERBUTTONDOWN;
    const auto addKey = [&](int key) {
        if (down) {
            add(Event::Type::key, key);
            events_.back().controller = true;
        }
    };
    const auto addDirection = [&](int key) {
        if (!directionsMovePointer_) {
            addKey(key);
        }
    };
    switch (event.button) {
        case SDL_CONTROLLER_BUTTON_A:
            add(down ? Event::Type::leftDown : Event::Type::leftUp);
            break;
        case SDL_CONTROLLER_BUTTON_X:
            add(down ? Event::Type::rightDown : Event::Type::rightUp);
            break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_START:
        case SDL_CONTROLLER_BUTTON_BACK: addKey(ui::kEscape); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: addDirection(ui::kLeft); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: addDirection(ui::kRight); break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: addDirection(ui::kUp); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: addDirection(ui::kDown); break;
        default: break;
    }
}

void GameWindow::movePointerWithController() {
    const std::uint32_t now = milliseconds();
    // A long pause does not make the pointer jump.
    const auto elapsed = static_cast<float>(std::min(now - lastFrame_, 50U));
    lastFrame_ = now;
    SDL_GameController* const controller = display_.controller();
    if (controller == nullptr) {
        return;
    }
    const auto axis = [&](SDL_GameControllerAxis name) {
        const int value = SDL_GameControllerGetAxis(controller, name);
        if (std::abs(value) < kDeadZone) {
            return 0.0F;
        }
        const float strength = static_cast<float>(std::abs(value) - kDeadZone) /
                               static_cast<float>(32767 - kDeadZone);
        // Precise when barely moved.
        return std::copysign(strength * strength, static_cast<float>(value)) * kStickSpeed;
    };
    float x = axis(SDL_CONTROLLER_AXIS_LEFTX) + axis(SDL_CONTROLLER_AXIS_RIGHTX);
    float y = axis(SDL_CONTROLLER_AXIS_LEFTY) + axis(SDL_CONTROLLER_AXIS_RIGHTY);
    if (directionsMovePointer_) {
        const auto pressed = [&](SDL_GameControllerButton button) {
            return SDL_GameControllerGetButton(controller, button) != 0 ? kDirectionSpeed : 0.0F;
        };
        x += pressed(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) - pressed(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        y += pressed(SDL_CONTROLLER_BUTTON_DPAD_DOWN) - pressed(SDL_CONTROLLER_BUTTON_DPAD_UP);
    }
    if (x == 0 && y == 0) {
        return;
    }
    exactX_ = std::clamp(exactX_ + x * elapsed, 0.0F, SdlDisplay::kWidth - 1.0F);
    exactY_ = std::clamp(exactY_ + y * elapsed, 0.0F, SdlDisplay::kHeight - 1.0F);
    setPointer(static_cast<int>(exactX_), static_cast<int>(exactY_));
    add(Event::Type::move);
}

}  // namespace minigolf
