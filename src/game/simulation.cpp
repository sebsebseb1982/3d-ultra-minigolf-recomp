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

bool Simulation::reaches(const Vec3& from, const Vec3& to) {
    constexpr float kAboveGround = 1.0F;
    const Vec3 up{0, 0, kAboveGround};
    Contact contact;
    return !collider_.sweep(from + up, to + up, contact);
}

void Simulation::copyState(const Simulation& other) {
    data_.copyState(other.data_);
    clock_ = other.clock_;
    flags_ = other.flags_;
    scriptTicks_ = other.scriptTicks_;
    animationTicks_ = other.animationTicks_;
    soundTicks_ = other.soundTicks_;
    currentAnimation_ = other.currentAnimation_;
    nesting_ = other.nesting_;
    expressionDepth_ = other.expressionDepth_;
    camera_ = other.camera_;
    cameraChanges_ = other.cameraChanges_;
    tracking_ = other.tracking_;
    startObject_ = other.startObject_;
    fallAnimation_ = other.fallAnimation_;
    balls_ = other.balls_;
    simulatedBall_ = other.simulatedBall_;
    putter_ = other.putter_;
    scriptVolume_ = other.scriptVolume_;
    defaultSound_ = other.defaultSound_;
    playingSounds_ = other.playingSounds_;
    lipBall_ = other.lipBall_;
    lipTick_ = other.lipTick_;
    cursor_ = other.cursor_;
    pointerReset_ = other.pointerReset_;
    mouseX_ = other.mouseX_;
    mouseY_ = other.mouseY_;
    inputTime_ = other.inputTime_;
    cameraNameShown_ = other.cameraNameShown_;
    cameraNameTick_ = other.cameraNameTick_;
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
