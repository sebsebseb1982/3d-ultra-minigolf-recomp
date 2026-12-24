#include "platform/sdl_platform.hpp"

#include "platform/pixel.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace minigolf {
namespace {

struct SdlQuit {
    ~SdlQuit() { SDL_Quit(); }
};

using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

}  // namespace

int runSdlSmokeTest(int frames) {
    if (frames < 0) {
        std::cerr << "frames must be >= 0 (0 means until quit)\n";
        return 2;
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "SDL_Init: " << SDL_GetError() << '\n';
        return 1;
    }
    SdlQuit quit;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        std::cerr << "SDL audio unavailable (continuing smoke test): " << SDL_GetError() << '\n';
    }
    SDL_version version{};
    SDL_GetVersion(&version);
    std::cout << "SDL " << static_cast<int>(version.major) << '.'
              << static_cast<int>(version.minor) << '.' << static_cast<int>(version.patch) << '\n';

    Window window(
        SDL_CreateWindow("3D Ultra Minigolf - SDL2 smoke test", SDL_WINDOWPOS_CENTERED,
                         SDL_WINDOWPOS_CENTERED, 640, 480, SDL_WINDOW_SHOWN),
        &SDL_DestroyWindow);
    if (!window) {
        std::cerr << "SDL_CreateWindow: " << SDL_GetError() << '\n';
        return 1;
    }
    Renderer renderer(
        SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_ACCELERATED), &SDL_DestroyRenderer);
    if (!renderer) {
        renderer.reset(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE));
    }
    if (!renderer) {
        std::cerr << "SDL_CreateRenderer: " << SDL_GetError() << '\n';
        return 1;
    }
    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer.get(), &info) == 0) {
        std::cout << "Renderer: " << info.name << '\n';
    }
    Texture texture(
        SDL_CreateTexture(renderer.get(), kSdlPixelFormat, SDL_TEXTUREACCESS_STREAMING, 640, 480),
        &SDL_DestroyTexture);
    if (!texture) {
        std::cerr << "SDL_CreateTexture: " << SDL_GetError() << '\n';
        return 1;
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
        if (SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), 640 * sizeof(std::uint32_t)) != 0 ||
            SDL_RenderClear(renderer.get()) != 0 ||
            SDL_RenderCopy(renderer.get(), texture.get(), nullptr, nullptr) != 0) {
            std::cerr << "SDL rendering: " << SDL_GetError() << '\n';
            return 1;
        }
        SDL_RenderPresent(renderer.get());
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
