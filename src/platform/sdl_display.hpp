#pragma once

#include "core/win_resources.hpp"

#include <SDL.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace minigolf {

// A window showing a 640x480 frame of packPixel() values. The frame keeps its
// aspect ratio when the window is resized. Errors throw std::runtime_error.
class SdlDisplay {
public:
    static constexpr int kWidth = 640;
    static constexpr int kHeight = 480;

    explicit SdlDisplay(const std::string& title);
    ~SdlDisplay();
    SdlDisplay(const SdlDisplay&) = delete;
    SdlDisplay& operator=(const SdlDisplay&) = delete;

    void setTitle(const std::string& title);
    // Not on Windows, where the window has the icon of the program.
    void setIcon(const IconImage& icon);
    void present(const std::vector<std::uint32_t>& pixels);

    // Place of the mouse in the frame, which can be outside of it.
    void mousePosition(float& x, float& y) const;
    void moveMouse(int x, int y);
    void confineMouse(bool confined);
    void toggleFullscreen();
    bool fullscreen() const;
    // Blurs the pixels of a frame that is enlarged, or keeps them square.
    void setSmoothing(bool smooth);

    // The controller in use, if any.
    SDL_GameController* controller() const noexcept;
    void openController(int index);

private:
    void makeTexture();

    // Declared first so that SDL_Quit runs after everything else is destroyed.
    struct Session {
        Session();
        ~Session();
    } session_;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window_;
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer_;
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture_;
    std::unique_ptr<SDL_GameController, decltype(&SDL_GameControllerClose)> controller_;
};

// Writes a frame as a new BMP file.
void saveFrame(const std::filesystem::path& path, const std::vector<std::uint32_t>& pixels);

}  // namespace minigolf
