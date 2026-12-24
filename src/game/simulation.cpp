#include "game/simulation.hpp"

#include <utility>

namespace minigolf::game {

// FUN_00411000.
Simulation::Simulation(CourseData data, Geometry geometry, float putterThickness,
                       const Dependencies& dependencies)
    : players_(dependencies.players),
      settings_(dependencies.settings),
      output_(dependencies.sound),
      random_(dependencies.random),
      mouseTrail_(dependencies.mouseTrail),
      data_(std::move(data)),
      geometry_(std::move(geometry)),
      collider_(geometry_, data_.objects),
      putterThickness_(putterThickness) {
    if (geometry_.objects().size() > data_.objects.size()) {
        // Every triangle refers to the state of its object.
        throw std::runtime_error("The MOD file has more objects than the CS file");
    }
    // FUN_0041c540.
    for (std::size_t index = 1; index < geometry_.objects().size(); ++index) {
        CourseObject& target = data_.objects[index];
        const Geometry::Object& shape = geometry_.objects()[index];
        target.stateCount = geometry_.stateCount(index);
        target.center = shape.center();
        target.pivot = shape.pivot;
        target.offset = {};
        target.flags |= CourseObject::kCyclic;
    }
    selectCamera(1);
    resetBalls();
    resetPutter();
    runScript(data_.initScript());
    startAnimation(data_.startAnimation);
}

// The part of FUN_004075f0 repeated for each tick.
void Simulation::tick() {
    tickGadgets();
    for (std::uint32_t index = 1; index < data_.animations.size(); ++index) {
        runAnimation(index);
    }
    ++animationTicks_;
    tickSounds();
    tickCamera();
    ++scriptTicks_;
    tickPutter();
    tickBalls();
    ++clock_;
}

}  // namespace minigolf::game
