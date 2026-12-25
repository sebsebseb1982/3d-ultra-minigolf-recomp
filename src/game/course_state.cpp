// Objects, models, sounds and cameras of a course.
#include "game/simulation.hpp"

#include <algorithm>
#include <utility>

namespace minigolf::game {
namespace {

constexpr float kSoundNearby = 72.0F;       // Full volume up to this distance.
constexpr float kSoundSlope = -1.0F / 12;   // Volume lost per unit beyond it.
constexpr std::int32_t kFullVolume = 100;
constexpr int kPanShift = 7;
constexpr float kDepthScale = 16.0F;
constexpr float kFarthestDepth = 65535.0F;
constexpr int kFrameWidth = 640;
// Part of the frame where the ball counts as visible, and pixels needed.
constexpr int kVisibleLeft = 40;
constexpr int kVisibleTop = 30;
constexpr int kVisibleRight = 600;
constexpr int kVisibleBottom = 450;
constexpr int kVisiblePixels = 16;
constexpr int kLargestBall = 16;

std::uint32_t clampIndex(std::int32_t value, std::size_t tableSize) {
    return static_cast<std::uint32_t>(
        std::clamp(value, 0, static_cast<std::int32_t>(tableSize) - 1));
}

void setFlag(std::uint32_t& flags, std::uint32_t mask, bool enabled) {
    flags = enabled ? flags | mask : flags & ~mask;
}

// Rejects negative indices like the ones that are too large.
template <typename Table>
auto& entry(Table& table, std::int32_t index) {
    if (index < 0 || static_cast<std::size_t>(index) >= table.size()) {
        throw ScriptError("No such course element: " + std::to_string(index));
    }
    return table[static_cast<std::size_t>(index)];
}

}  // namespace

CourseObject& Simulation::object(std::int32_t index) { return entry(data_.objects, index); }
CourseAnimation& Simulation::animation(std::int32_t index) {
    return entry(data_.animations, index);
}
CourseModel& Simulation::model(std::int32_t index) { return entry(data_.models, index); }
CourseSound& Simulation::sound(std::int32_t index) { return entry(data_.sounds, index); }

Vec3 Simulation::objectCenter(std::uint32_t index) const {
    const CourseObject& source = data_.objects.at(index);
    return placeObjectPoint(source, source.center);
}

// FUN_0041c160.
std::int32_t Simulation::objectProperty(std::int32_t index, std::int32_t property) {
    const CourseObject& source = object(index);
    switch (property) {
        case 200: return (source.flags & CourseObject::kDisabled) != 0;
        case 201: return (source.flags & CourseObject::kScriptFlag) != 0;
        case 202:
            return truncate(length(placeObjectPoint(source, source.center) -
                                   currentBall().position));
        case 203: return static_cast<std::int32_t>(source.state);
        case 204: return (source.flags & CourseObject::kCyclic) != 0;
        case 205: return static_cast<std::int32_t>(source.id);
        case 206: return static_cast<std::int32_t>(source.stateCount);
        case 207: return static_cast<std::int32_t>(source.camera);
        case 208: return static_cast<std::int32_t>(source.animation);
        default: return 0;
    }
}

// FUN_0041c290.
void Simulation::setObjectProperty(std::int32_t index, std::int32_t property,
                                   std::int32_t value) {
    CourseObject& target = object(index);
    switch (property) {
        case 200:
            setFlag(target.flags, CourseObject::kDisabled, value != 0);
            wakeBalls(static_cast<std::uint32_t>(index));
            break;
        case 201: setFlag(target.flags, CourseObject::kScriptFlag, value != 0); break;
        case 203: setObjectState(target, value); break;
        case 204: setFlag(target.flags, CourseObject::kCyclic, value != 0); break;
        case 207: target.camera = clampIndex(value, data_.cameras.size()); break;
        case 208: target.animation = clampIndex(value, data_.animations.size()); break;
        case 209: setFlag(target.flags, CourseObject::kTriggersInPlace, value != 0); break;
        default: break;
    }
}

// FUN_0041c3a0.
void Simulation::setObjectState(CourseObject& target, std::int32_t state) {
    target.flags &= ~std::uint32_t{CourseObject::kTranslated | CourseObject::kRotated};
    target.state = static_cast<std::uint32_t>(
        std::max(0, std::min(state, static_cast<std::int32_t>(target.stateCount))));
    const auto index = static_cast<std::uint32_t>(&target - data_.objects.data());
    if (geometry_.translation(index, target.state, target.offset)) {
        target.flags |= CourseObject::kTranslated;
    }
    if (geometry_.rotation(index, target.state, target.rotation)) {
        target.flags |= CourseObject::kRotated;
    }
    wakeBalls(index);
    if ((target.flags & CourseObject::kTriggersInPlace) != 0) {
        triggerObject(index);
    }
}

// FUN_0041c420.
void Simulation::nextObjectState(CourseObject& target) {
    ++target.state;
    if (target.stateCount < target.state && (target.flags & CourseObject::kCyclic) != 0) {
        target.state = 2;
        target.flags |= CourseObject::kWrapped;
    }
    setObjectState(target, static_cast<std::int32_t>(target.state));
}

// FUN_0041f180: the balls lying on an object that moves start rolling again.
void Simulation::wakeBalls(std::uint32_t index) {
    if (index == 0) {
        return;
    }
    for (int number = 1; number <= kMaximumPlayers; ++number) {
        Ball& target = ball(number);
        for (std::size_t rest = 0; rest <= target.restIndex; ++rest) {
            if (target.rests[rest].object == index) {
                target.rests[rest].object = 0;
            }
        }
        if (target.has(Ball::kResting) && target.rests[target.restIndex].object == 0) {
            if (target.restIndex != 0) {
                --target.restIndex;  // It will stop again: still the same shot.
            }
            wakeBall(target);
        }
    }
}

// FUN_0041f200: starts the animation of an object for the balls touching it.
void Simulation::triggerObject(std::uint32_t index) {
    const std::uint32_t started = index != 0 ? data_.objects[index].animation : 0;
    if (started == 0) {
        return;
    }
    const std::uint32_t caller = std::exchange(currentAnimation_, 0U);
    for (int number = 1; number <= kMaximumPlayers; ++number) {
        simulatedBall_ = number;
        Ball& target = ball(number);
        if (!target.has(Ball::kHidden | 8) && collider_.touches(index, target.position)) {
            target.contact = {ContactType::overlap, 0, target.position, {0, 0, 1}, index, 0, 0};
            target.nextPosition = target.position;
            startAnimation(started);
        }
    }
    simulatedBall_ = 0;
    currentAnimation_ = caller;
}

// FUN_00410300.
std::int32_t Simulation::animationProperty(std::int32_t index, std::int32_t property) {
    const CourseAnimation& source = animation(index);
    switch (property) {
        case 500: return static_cast<std::int32_t>(source.frame);
        case 501: return (source.flags & CourseAnimation::kPaused) != 0;
        case 502: return (source.flags & CourseAnimation::kActive) != 0;
        case 503: return static_cast<std::int32_t>(source.object);
        default: return 0;
    }
}

// FUN_00422200.
std::int32_t Simulation::modelProperty(std::int32_t index, std::int32_t property) {
    const CourseModel& source = model(index);
    switch (property) {
        case 600: return static_cast<std::int32_t>(source.state);
        case 601: return static_cast<std::int32_t>(source.scale);
        case 602: return static_cast<std::int32_t>(source.stateCount);
        case 603: return (source.flags & CourseModel::kOptional) != 0;
        default: return 0;
    }
}

// FUN_00422250.
void Simulation::setModelProperty(std::int32_t index, std::int32_t property, std::int32_t value) {
    CourseModel& target = model(index);
    switch (property) {
        case 600: setModelState(target, value); break;
        case 601: target.scale = static_cast<std::uint32_t>(value); break;
        case 603: setFlag(target.flags, CourseModel::kOptional, value != 0); break;
        default: break;
    }
}

// FUN_004222d0.
void Simulation::setModelState(CourseModel& target, std::int32_t state) {
    target.state = static_cast<std::uint32_t>(
        std::max(0, std::min(state, static_cast<std::int32_t>(target.stateCount))));
    setFlag(target.flags, CourseModel::kVisible, target.state >= 2);
}

// FUN_00422340.
void Simulation::nextModelState(CourseModel& target) {
    ++target.state;
    if (target.stateCount < target.state) {
        target.state = 2;
    }
    setModelState(target, static_cast<std::int32_t>(target.state));
}

void Simulation::hideModel(std::uint32_t index) {
    if (index != 0) {
        CourseModel& target = data_.models[index];
        target.flags &= ~std::uint32_t{CourseModel::kPositioned};
        setModelState(target, 0);
    }
}

// FUN_0041e880.
std::int32_t Simulation::soundProperty(std::int32_t index, std::int32_t property) {
    const CourseSound& source = sound(index);
    switch (property) {
        case 700: return (source.flags & CourseSound::kPlaying) != 0;
        case 701: return (source.flags & CourseSound::kLoop) != 0;
        case 702: return (source.flags & CourseSound::kPositional) != 0;
        case 703: return scriptVolume_;
        default: return 0;
    }
}

// FUN_0041e8f0.
void Simulation::setSoundProperty(std::int32_t index, std::int32_t property, std::int32_t value) {
    CourseSound& target = sound(index);
    switch (property) {
        case 701: setFlag(target.flags, CourseSound::kLoop, value != 0); break;
        case 702: setFlag(target.flags, CourseSound::kPositional, value != 0); break;
        case 703: scriptVolume_ = std::clamp(value, 0, kFullVolume); break;
        default: break;
    }
}

// FUN_0041e960.
void Simulation::playSound(std::int32_t index, const SoundParameters* given) {
    CourseSound& target = sound(index);
    if ((target.flags & CourseSound::kPlaying) != 0) {
        return;
    }
    SoundParameters parameters{(target.flags & CourseSound::kLoop) != 0, 0, scriptVolume_};
    if (given != nullptr) {
        parameters = *given;
    }
    if ((target.flags & CourseSound::kPositional) != 0 && target.point != 0) {
        placeSound(pointAt(target.point), parameters);
        if (given == &defaultSound_) {
            defaultSound_ = parameters;
        }
    }
    const bool wanted = (target.type != CourseSound::kAnnouncer || settings_.announcer) &&
                        (target.type != CourseSound::kAmbient || settings_.ambientSounds);
    const bool played = wanted && output_.play(-target.resource, parameters);
    if (settings_.sameSounds ? parameters.volume > 0 : played) {
        target.flags |= CourseSound::kPlaying;
        target.endTick = soundTicks_ + output_.duration(-target.resource);
        playingSounds_.push_back(static_cast<std::uint32_t>(index));
    }
}

// FUN_0041eae0.
void Simulation::stopSound(std::int32_t index) {
    CourseSound& target = sound(index);
    if ((target.flags & CourseSound::kPlaying) != 0) {
        output_.stop(-target.resource);
        target.flags &= ~std::uint32_t{CourseSound::kPlaying};
        std::erase(playingSounds_, static_cast<std::uint32_t>(index));
    }
}

// FUN_0041eb30.
void Simulation::tickSounds() {
    std::erase_if(playingSounds_, [this](std::uint32_t index) {
        CourseSound& target = data_.sounds[index];
        if ((target.flags & CourseSound::kLoop) != 0 || soundTicks_ < target.endTick) {
            return false;
        }
        target.flags &= ~std::uint32_t{CourseSound::kPlaying};
        return true;
    });
    ++soundTicks_;
}

// FUN_0040f7c0: adapts a sound to its distance and place in the frame.
void Simulation::placeSound(const Vec3& position, SoundParameters& parameters) const {
    const CourseCamera& view = data_.cameras[camera_];
    const double distance = length(view.position - position);
    if (distance > kSoundNearby) {
        const int volume =
            truncate((double{static_cast<float>(distance)} - kSoundNearby) * kSoundSlope) +
            kFullVolume;
        parameters.volume *= volume;
    }
    parameters.volume = std::clamp(parameters.volume, 0, kFullVolume);
    ScreenPoint place;
    if (project(position, 1, place)) {
        parameters.pan = std::clamp((place.x - view.centerX) >> kPanShift, -100, 100);
    }
}

// The original writes to the parameters shared by all sounds played without
// their own: one sound far away silences all the following ones.
const SoundParameters& Simulation::soundAt(const Vec3& position) {
    placeSound(position, defaultSound_);
    return defaultSound_;
}

// FUN_0040f9d0.
bool Simulation::selectCamera(std::int64_t camera) {
    if (camera < 1 || camera >= static_cast<std::int64_t>(data_.cameras.size())) {
        return false;
    }
    camera_ = static_cast<std::uint32_t>(camera);
    ++cameraChanges_;
    for (Ball& target : balls_) {
        target.trail.fill(std::nullopt);
        target.trailNext = 0;
    }
    return true;
}

// FUN_0040fb50: goes back to the camera that shows the current ball.
void Simulation::returnCamera() {
    tracking_ = true;
    const Ball& target = currentBall();
    if (!target.has(Ball::kHidden | 8) && target.camera != 0 && target.camera != camera_) {
        selectCamera(target.camera);
    }
}

// FUN_0040fbb0: follows the ball once the current camera does not show it.
void Simulation::tickCamera() {
    const Ball& target = currentBall();
    if (!tracking_ || target.has(Ball::kHidden | 8) || target.camera == camera_ ||
        (players_.state != TurnState::aiming && players_.state != TurnState::rolling)) {
        return;
    }
    ScreenPoint place;
    if (!project(target.position, kBallRadius * 2, place)) {
        returnCamera();
        return;
    }
    const bool hidden = (sceneLog_ == nullptr || !sceneLog_->replayed) && hiddenByScenery(place);
    if (sceneLog_ != nullptr ? sceneLog_->next(hidden) : hidden) {
        returnCamera();
    }
}

// FUN_0040fa20.
bool Simulation::hiddenByScenery(const ScreenPoint& place) const {
    const int size = std::min(truncate(place.size), kLargestBall);
    int visible = 0;
    for (int row = 0; row < size; ++row) {
        for (int column = 0; column < size; ++column) {
            const int x = place.x - (size >> 1) + column;
            const int y = place.y - (size >> 1) + row;
            if (x >= kVisibleLeft && x <= kVisibleRight && y >= kVisibleTop &&
                y <= kVisibleBottom &&
                (sceneDepth_ == nullptr ||
                 place.depth <= (*sceneDepth_)[static_cast<std::size_t>(y * kFrameWidth + x)])) {
                ++visible;
            }
        }
    }
    return visible < kVisiblePixels;
}

// FUN_0040f5d0.
bool Simulation::project(const Vec3& point, float size, ScreenPoint& result) const {
    const CourseCamera& view = data_.cameras[camera_];
    const Vec3 local = transform(point - view.position, view.rotation);
    const float distance = -local.z;
    if (!(distance > 0)) {
        return false;
    }
    const double scale = double{view.focal} / distance;
    result.x = view.centerX + truncate(local.x * scale);
    result.y = view.centerY - truncate(static_cast<float>(local.y * scale));
    result.exactX = static_cast<float>(view.centerX + local.x * scale);
    result.exactY = static_cast<float>(view.centerY - local.y * scale);
    result.depth = static_cast<std::uint16_t>(
        std::clamp(static_cast<float>(double{distance} * kDepthScale), 0.0F, kFarthestDepth));
    result.size = static_cast<float>(scale * size);
    return true;
}

// FUN_0040f6c0.
bool Simulation::unproject(double x, double y, std::uint16_t depth, Vec3& result) const {
    const CourseCamera& view = data_.cameras[camera_];
    const auto distance = static_cast<float>(depth * (1.0 / kDepthScale));
    if (!(distance > 0) || !(view.focal > 0)) {
        return false;
    }
    const Vec3 local = makeVec3((x - view.centerX) / view.focal * distance,
                                (view.centerY - y) / view.focal * distance, -distance);
    result = view.position + transform(local, transpose(view.rotation));
    return true;
}

}  // namespace minigolf::game
