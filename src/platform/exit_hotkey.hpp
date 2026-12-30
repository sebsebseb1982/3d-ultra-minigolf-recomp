#pragma once

#include <SDL.h>

namespace minigolf {

// Guide + Start leaves the game, like closing its window: M + Start on Anbernic handhelds, the
// exit hotkey of the other games there. Watching the events covers every screen, and
// the game sees SDL_QUIT before Start does anything.
struct ExitHotkey {
    bool guide = false;
    bool start = false;

    static int SDLCALL watch(void* user_data, SDL_Event* event) {
        auto& held = *static_cast<ExitHotkey*>(user_data);
        if (event->type == SDL_CONTROLLERDEVICEREMOVED) {
            held = {};
        }
        if (event->type != SDL_CONTROLLERBUTTONDOWN && event->type != SDL_CONTROLLERBUTTONUP) {
            return 0;
        }
        const bool down = event->type == SDL_CONTROLLERBUTTONDOWN;
        if (event->cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) {
            held.guide = down;
        } else if (event->cbutton.button == SDL_CONTROLLER_BUTTON_START) {
            held.start = down;
        } else {
            return 0;
        }
        if (held.guide && held.start) {
            SDL_Event quit{};
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
        }
        return 0;
    }
};

// Once, after SDL_Init. SDL_Quit removes it.
inline void watchExitHotkey() {
    static ExitHotkey hotkey;
    hotkey = {};
    SDL_AddEventWatch(&ExitHotkey::watch, &hotkey);
}

}  // namespace minigolf
