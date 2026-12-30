// M + Start on a handheld: SDL_QUIT, which every screen obeys, when both are held.
#include "platform/exit_hotkey.hpp"

#include <SDL.h>

#include <iostream>

namespace {

void send(Uint32 type, SDL_GameControllerButton button) {
    SDL_Event event{};
    event.type = type;
    event.cbutton.button = static_cast<Uint8>(button);
    SDL_PushEvent(&event);
}

}  // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    if (SDL_Init(SDL_INIT_EVENTS) != 0) {
        std::cerr << "SDL_Init: " << SDL_GetError() << '\n';
        return 1;
    }
    minigolf::watchExitHotkey();
    send(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_GUIDE);
    send(SDL_CONTROLLERBUTTONUP, SDL_CONTROLLER_BUTTON_GUIDE);
    send(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_START);
    const bool early = SDL_HasEvent(SDL_QUIT) == SDL_TRUE;
    send(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_GUIDE);
    const bool leaves = SDL_HasEvent(SDL_QUIT) == SDL_TRUE;
    SDL_Quit();
    if (early || !leaves) {
        std::cerr << "Guide + Start must quit, and only together\n";
        return 1;
    }
    std::cout << "Exit hotkey test passed\n";
    return 0;
}
