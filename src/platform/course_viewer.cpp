#include "platform/course_viewer.hpp"

#include "engine/course.hpp"
#include "platform/pixel.hpp"
#include "platform/sdl_display.hpp"

#include <SDL.h>

#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace minigolf {
namespace {

constexpr int kFrameDelay = 16;
constexpr int kFramesPerState = 6;

struct ViewerState {
    std::uint32_t camera;
    std::uint32_t cameraCount;
    bool showModels;
    bool paused = false;
    bool running = true;
    bool changed = true;

    void moveCamera(std::uint32_t offset) {
        camera = (camera - 1 + offset) % cameraCount + 1;
        changed = true;
    }
    void toggleModels() {
        showModels = !showModels;
        changed = true;
    }
};

void handleEvent(const SDL_Event& event, ViewerState& state) {
    if (event.type == SDL_QUIT) {
        state.running = false;
    } else if (event.type == SDL_KEYDOWN) {
        switch (event.key.keysym.sym) {
            case SDLK_ESCAPE: state.running = false; break;
            case SDLK_LEFT: state.moveCamera(state.cameraCount - 1); break;
            case SDLK_RIGHT: state.moveCamera(1); break;
            case SDLK_m: state.toggleModels(); break;
            case SDLK_SPACE: state.paused = !state.paused; break;
            default: break;
        }
    } else if (event.type == SDL_CONTROLLERBUTTONDOWN) {
        switch (event.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_START: state.running = false; break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: state.moveCamera(state.cameraCount - 1); break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: state.moveCamera(1); break;
            case SDL_CONTROLLER_BUTTON_A: state.toggleModels(); break;
            case SDL_CONTROLLER_BUTTON_B: state.paused = !state.paused; break;
            default: break;
        }
    }
}

// Hides models that are not tied to this camera: the game places them itself.
std::vector<std::uint32_t> modelStates(const engine::Scene& scene, const ViewerState& viewer,
                                       std::uint32_t step) {
    std::vector<std::uint32_t> states;
    for (const engine::SceneModel& model : scene.models()) {
        const engine::SceneView* view = scene.findView(model, viewer.camera);
        const bool shown = viewer.showModels && view != nullptr && view->camera != 0 &&
                           model.stateCount >= 2;
        states.push_back(shown ? 2 + step % (model.stateCount - 1) : 0);
    }
    return states;
}

}  // namespace

int runCourseViewer(const CourseViewerOptions& options) {
    engine::Course course(options.gameDirectory, options.course);
    const engine::Scene& scene = course.scene();
    if (options.camera == 0 || options.camera > scene.cameraCount()) {
        throw std::invalid_argument("This course has cameras 1 to " +
                                    std::to_string(scene.cameraCount()));
    }
    std::array<std::uint32_t, 256> colors{};
    for (std::size_t index = 0; index < colors.size(); ++index) {
        const Color color = course.palette()[index];
        colors[index] = packPixel(color.red, color.green, color.blue, std::uint8_t{0xff});
    }

    SdlDisplay display("3D Ultra Minigolf");
    ViewerState viewer{options.camera, scene.cameraCount(), options.showModels};
    engine::Screen screen;
    std::vector<std::uint32_t> frame(screen.pixels().size());
    std::uint32_t step = 0;
    int count = 0;
    while (viewer.running && (options.frames == 0 || count < options.frames)) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            handleEvent(event, viewer);
        }
        if (count != 0 && count % kFramesPerState == 0 && !viewer.paused) {
            ++step;
            viewer.changed = true;
        }
        if (viewer.changed) {
            course.render(screen, viewer.camera, modelStates(scene, viewer, step));
            for (std::size_t index = 0; index < frame.size(); ++index) {
                frame[index] = colors[screen.pixels()[index]];
            }
            display.setTitle(options.course + " - camera " + std::to_string(viewer.camera) + "/" +
                             std::to_string(viewer.cameraCount));
            viewer.changed = false;
        }
        display.present(frame);
        ++count;
        SDL_Delay(kFrameDelay);
    }
    if (!options.screenshot.empty()) {
        saveFrame(options.screenshot, frame);
    }
    std::cout << options.course << ": " << count << " frames, camera " << viewer.camera << '/'
              << viewer.cameraCount << '\n';
    return 0;
}

}  // namespace minigolf
