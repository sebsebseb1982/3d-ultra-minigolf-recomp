#include "platform/sdl_display.hpp"

#include "platform/exit_hotkey.hpp"
#include "platform/pixel.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace minigolf {
namespace {

constexpr int kPitch = SdlDisplay::kWidth * static_cast<int>(sizeof(std::uint32_t));

[[noreturn]] void fail(const char* operation) {
    throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

void requireFrame(const std::vector<std::uint32_t>& pixels) {
    if (pixels.size() != static_cast<std::size_t>(SdlDisplay::kWidth) * SdlDisplay::kHeight) {
        throw std::invalid_argument("A frame has 640x480 pixels");
    }
}

// Where a frame is in the window: centered, with its proportions. SDL can only
// convert coordinates itself since version 2.0.18.
struct Placement {
    float scale = 1;
    float left = 0;
    float top = 0;
};

Placement placeFrame(SDL_Window* window) {
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window, &width, &height);
    Placement place;
    place.scale = std::min(static_cast<float>(width) / SdlDisplay::kWidth,
                           static_cast<float>(height) / SdlDisplay::kHeight);
    if (place.scale <= 0) {  // The window is minimized.
        return {};
    }
    place.left = (static_cast<float>(width) - SdlDisplay::kWidth * place.scale) / 2;
    place.top = (static_cast<float>(height) - SdlDisplay::kHeight * place.scale) / 2;
    return place;
}

}  // namespace

SdlDisplay::Session::Session() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fail("SDL_Init");
    }
    watchExitHotkey();
}

SdlDisplay::Session::~Session() { SDL_Quit(); }

SdlDisplay::SdlDisplay(const std::string& title)
    : window_(SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               kWidth, kHeight, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE),
              &SDL_DestroyWindow),
      renderer_(nullptr, &SDL_DestroyRenderer),
      texture_(nullptr, &SDL_DestroyTexture),
      controller_(nullptr, &SDL_GameControllerClose) {
    if (!window_) {
        fail("SDL_CreateWindow");
    }
    renderer_.reset(SDL_CreateRenderer(window_.get(), -1, SDL_RENDERER_ACCELERATED));
    if (!renderer_) {
        renderer_.reset(SDL_CreateRenderer(window_.get(), -1, SDL_RENDERER_SOFTWARE));
    }
    if (!renderer_) {
        fail("SDL_CreateRenderer");
    }
    if (SDL_RenderSetLogicalSize(renderer_.get(), kWidth, kHeight) != 0) {
        fail("SDL_RenderSetLogicalSize");
    }
    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer_.get(), &info) == 0) {
        std::cout << "Renderer: " << info.name << '\n';
    }
    makeTexture();
    for (int index = 0; index < SDL_NumJoysticks() && !controller_; ++index) {
        if (SDL_IsGameController(index)) {
            controller_.reset(SDL_GameControllerOpen(index));
        }
    }
}

SdlDisplay::~SdlDisplay() = default;

void SdlDisplay::makeTexture() {
    texture_.reset(SDL_CreateTexture(renderer_.get(), kSdlPixelFormat,
                                     SDL_TEXTUREACCESS_STREAMING, kWidth, kHeight));
    if (!texture_) {
        fail("SDL_CreateTexture");
    }
}

void SdlDisplay::setSmoothing(bool smooth) {
    // Read when a texture is made; the function that changes one is more recent
    // than the SDL of some handhelds.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, smooth ? "linear" : "nearest");
    makeTexture();
}

void SdlDisplay::setTitle(const std::string& title) {
    SDL_SetWindowTitle(window_.get(), title.c_str());
}

void SdlDisplay::setIcon(const IconImage& icon) {
#ifdef _WIN32
    // SDL already took the one of the program, which has a picture for each size.
    static_cast<void>(icon);
#else
    std::vector<std::uint32_t> pixels(icon.opaque.size());
    for (std::size_t index = 0; index < pixels.size(); ++index) {
        const Color color = icon.image.color(index);
        pixels[index] = packPixel(color.red, color.green, color.blue, icon.opaque[index] ? 255 : 0);
    }
    const std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(
        SDL_CreateRGBSurfaceWithFormatFrom(
            pixels.data(), icon.image.width, icon.image.height, 32,
            icon.image.width * static_cast<int>(sizeof(std::uint32_t)), kSdlPixelFormat),
        &SDL_FreeSurface);
    if (!surface) {
        std::cerr << "Icon: " << SDL_GetError() << '\n';
        return;
    }
    SDL_SetWindowIcon(window_.get(), surface.get());
#endif
}

void SdlDisplay::present(const std::vector<std::uint32_t>& pixels) {
    requireFrame(pixels);
    if (SDL_UpdateTexture(texture_.get(), nullptr, pixels.data(), kPitch) != 0 ||
        SDL_RenderClear(renderer_.get()) != 0 ||
        SDL_RenderCopy(renderer_.get(), texture_.get(), nullptr, nullptr) != 0) {
        fail("SDL rendering");
    }
    SDL_RenderPresent(renderer_.get());
}

void SdlDisplay::mousePosition(float& x, float& y) const {
    int windowX = 0;
    int windowY = 0;
    SDL_GetMouseState(&windowX, &windowY);
    const Placement place = placeFrame(window_.get());
    x = (static_cast<float>(windowX) - place.left) / place.scale;
    y = (static_cast<float>(windowY) - place.top) / place.scale;
}

void SdlDisplay::moveMouse(int x, int y) {
    // To the middle of the pixel.
    const Placement place = placeFrame(window_.get());
    SDL_WarpMouseInWindow(
        window_.get(),
        static_cast<int>(place.left + (static_cast<float>(x) + 0.5F) * place.scale),
        static_cast<int>(place.top + (static_cast<float>(y) + 0.5F) * place.scale));
}

void SdlDisplay::confineMouse(bool confined) {
    SDL_SetWindowGrab(window_.get(), confined ? SDL_TRUE : SDL_FALSE);
}

bool SdlDisplay::fullscreen() const {
    return (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SdlDisplay::toggleFullscreen() {
    if (SDL_SetWindowFullscreen(window_.get(),
                                fullscreen() ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP) != 0) {
        std::cerr << "Full screen: " << SDL_GetError() << '\n';
    }
}

SDL_GameController* SdlDisplay::controller() const noexcept {
    return controller_ && SDL_GameControllerGetAttached(controller_.get()) ? controller_.get()
                                                                           : nullptr;
}

void SdlDisplay::openController(int index) {
    if (controller() == nullptr) {
        controller_.reset(SDL_GameControllerOpen(index));
    }
}

void saveFrame(const std::filesystem::path& path, const std::vector<std::uint32_t>& pixels) {
    requireFrame(pixels);
    if (std::filesystem::exists(path)) {
        throw std::runtime_error("File already exists: " + path.string());
    }
    // SDL never writes to the pixels of a surface that is only saved.
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(
        SDL_CreateRGBSurfaceWithFormatFrom(const_cast<std::uint32_t*>(pixels.data()),
                                           SdlDisplay::kWidth, SdlDisplay::kHeight, 32, kPitch,
                                           kSdlPixelFormat),
        &SDL_FreeSurface);
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> opaque(
        surface ? SDL_ConvertSurfaceFormat(surface.get(), SDL_PIXELFORMAT_BGR24, 0) : nullptr,
        &SDL_FreeSurface);
    if (!opaque || SDL_SaveBMP(opaque.get(), path.string().c_str()) != 0) {
        fail("Saving the frame");
    }
}

}  // namespace minigolf
