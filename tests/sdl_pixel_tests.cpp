#include "platform/pixel.hpp"

#include <SDL.h>

#include <cstdint>
#include <iostream>

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    SDL_PixelFormat* format = SDL_AllocFormat(minigolf::kSdlPixelFormat);
    if (format == nullptr) {
        std::cerr << "SDL_AllocFormat: " << SDL_GetError() << '\n';
        return 1;
    }

    const std::uint32_t pixel = minigolf::packPixel(
        std::uint8_t{0x12}, std::uint8_t{0x34}, std::uint8_t{0x56}, std::uint8_t{0x78});
    Uint8 red = 0;
    Uint8 green = 0;
    Uint8 blue = 0;
    Uint8 alpha = 0;
    SDL_GetRGBA(pixel, format, &red, &green, &blue, &alpha);
    SDL_FreeFormat(format);

    if (pixel != 0x78563412u || red != 0x12 || green != 0x34 || blue != 0x56 || alpha != 0x78) {
        std::cerr << "SDL_PIXELFORMAT_ABGR8888 pixel packing mismatch\n";
        return 1;
    }
    std::cout << "SDL ABGR8888 pixel test passed\n";
    return 0;
}
