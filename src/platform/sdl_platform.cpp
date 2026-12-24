#include "platform/sdl_platform.hpp"

#include "platform/pixel.hpp"
#include "platform/sdl_display.hpp"

#include <SDL.h>

#include <cstdint>
#include <iostream>
#include <vector>

namespace minigolf {

int runSdlSmokeTest(int frames) {
    if (frames < 0) {
        std::cerr << "frames must be >= 0 (0 means until quit)\n";
        return 2;
    }
    SDL_version version{};
    SDL_GetVersion(&version);
    std::cout << "SDL " << static_cast<int>(version.major) << '.'
              << static_cast<int>(version.minor) << '.' << static_cast<int>(version.patch) << '\n';
    SdlDisplay display("3D Ultra Minigolf - SDL2 smoke test");
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL audio unavailable (continuing smoke test): " << SDL_GetError() << '\n';
    }

    std::vector<std::uint32_t> pixels(640 * 480);
    int frame = 0;
    bool running = true;
    while (running && (frames == 0 || frame < frames)) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT ||
                (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
                running = false;
            }
        }
        for (int y = 0; y < 480; ++y) {
            for (int x = 0; x < 640; ++x) {
                const std::uint8_t red = static_cast<std::uint8_t>(x / 4 + frame * 2);
                const std::uint8_t green = static_cast<std::uint8_t>(y / 3);
                const std::uint8_t blue = static_cast<std::uint8_t>((x + y) / 8);
                pixels[static_cast<std::size_t>(y) * 640 + x] =
                    packPixel(red, green, blue, std::uint8_t{0xff});
            }
        }
        display.present(pixels);
        ++frame;
        if (frames != 0) {
            SDL_Delay(1);
        } else {
            SDL_Delay(16);
        }
    }
    std::cout << "SDL smoke test completed: " << frame << " frames\n";
    return 0;
}

}  // namespace minigolf
