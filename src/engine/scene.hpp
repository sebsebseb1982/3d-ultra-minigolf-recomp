#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::engine {

// What a camera shows: numbers of BMX resources of the course archive.
struct SceneView {
    std::uint32_t camera;  // 0 applies to every camera.
    std::uint32_t image;   // 0 means none.
    std::uint32_t depth;   // 0 means none.
};

struct SceneModel {
    std::uint32_t firstView;
    std::uint32_t viewCount;
    // States 0 and 1 are hidden; state n shows sprite n - 2 of the view.
    std::uint32_t stateCount;
    std::int32_t priority;  // Drawn in increasing order.
};

// The static tables of a CS file read by FUN_00410f20: cameras, models and
// views. Scripts, sounds and collision data are not interpreted.
//
// Models all start hidden; in the game only scripts change their state.
class Scene {
public:
    explicit Scene(std::span<const std::uint8_t> cs);

    // Cameras are numbered from 1, as in the game.
    std::uint32_t cameraCount() const noexcept {
        return static_cast<std::uint32_t>(backgrounds_.size());
    }
    const SceneView& background(std::uint32_t camera) const;

    const std::vector<SceneModel>& models() const noexcept { return models_; }
    // The view of a model from a camera, or null if it is not visible there.
    const SceneView* findView(const SceneModel& model, std::uint32_t camera) const;
    // Model indices in the order of FUN_00422430, which decides overlaps.
    const std::vector<std::size_t>& drawOrder() const noexcept { return drawOrder_; }

private:
    std::vector<SceneView> backgrounds_;
    std::vector<SceneModel> models_;
    std::vector<SceneView> views_;
    std::vector<std::size_t> drawOrder_;
};

}  // namespace minigolf::engine
