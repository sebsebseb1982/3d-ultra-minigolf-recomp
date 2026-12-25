// Movement of the balls.
#include "game/simulation.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace minigolf::game {
namespace {

constexpr float kGravity = 0.426666677F;     // Per tick of movement, squared.
constexpr float kPlacingMargin = 12.0F;      // Above and below a new position.
constexpr double kFlatSurface = 0.9;         // Normals steeper than that...
constexpr float kRollingSurface = 0.75F;     // ...or that are not kept.
constexpr double kRollingImpact = 0.46;      // Speed above which a ball bounces.
constexpr float kNegligible = 0.01F;
constexpr float kStill = 0.1F;               // Movement of a ball about to stop.
constexpr std::uint32_t kLongestMove = 300;  // Moves before stopping a slow ball.
constexpr std::uint32_t kStillMoves = 10;
constexpr std::uint32_t kLeaveSurfaceMoves = 5;
constexpr float kLowestHeight = -600.0F;
constexpr float kLift = 0.1F;                // Displacements that free a stuck ball.
constexpr float kNudge = 0.075F;
constexpr float kFastBall = 0.5F;
constexpr std::size_t kRollingPasses = 5;
constexpr float kImpactVolume = 24.0F;
constexpr int kImpactBase = 10;
constexpr int kLoudestImpact = 0x20;
constexpr int kQuietestImpact = 0x10;
constexpr int kBallCollisionSound = 0x2a;
constexpr int kShotSound = 2;
constexpr float kBallRestitution = 0.8F;
constexpr float kPairDistance = 48.0F;       // Farther balls are not compared.
constexpr float kDiameter = kBallRadius * 2;
constexpr float kPairMovement = 0.01F;
constexpr float kPairPenetration = 0.001F;
constexpr float kPairStep = 0.1F;

// "point + movement * time", rounded once per coordinate.
Vec3 along(const Vec3& point, const Vec3& movement, double time) {
    return makeVec3(point.x + time * movement.x, point.y + time * movement.y,
                    point.z + time * movement.z);
}

// FUN_004266a0: where the line meets the plane, unless that is behind it.
bool intersectRay(const Plane& plane, const Vec3& start, const Vec3& direction, Vec3& result) {
    const auto slope = static_cast<float>(dot(direction, plane.normal));
    if (slope == 0) {
        return false;
    }
    const auto offset = static_cast<float>(-(dot(start, plane.normal) + plane.distance));
    if ((slope > 0) != (offset > 0)) {
        return false;
    }
    result = makeVec3(double{direction.x} / slope * offset + start.x,
                      double{direction.y} / slope * offset + start.y,
                      double{direction.z} / slope * offset + start.z);
    return true;
}

}  // namespace

// FUN_0041f0b0 and FUN_0041a8d0.
void Simulation::resetBalls() {
    for (int number = 1; number <= kMaximumPlayers; ++number) {
        Ball& target = ball(number);
        target = Ball{};
        target.index = number;
        target.color = players_[number].color;
        placeBall(target, {});
        target.flags = Ball::kHidden | 8;
    }
}

// FUN_0041a900.
void Simulation::wakeBall(Ball& target) {
    target.flags &= ~std::uint32_t{Ball::kResting};
    target.movingTicks = 0;
    target.stillTicks = 0;
    target.trail.fill(std::nullopt);
    target.trailNext = 0;
}

// FUN_0041ae30.
void Simulation::pushBall(Ball& target, const Vec3& velocity) {
    target.velocity = velocity + target.velocity;
    wakeBall(target);
}

// FUN_0041ae70.
void Simulation::setBallVelocity(Ball& target, const Vec3& velocity) {
    target.velocity = velocity;
    wakeBall(target);
}

void Simulation::placeBall(Ball& target, const Vec3& position) {
    target.flags = (target.flags & (Ball::kHidden | Ball::kFrozen | Ball::kNoShadow)) |
                   Ball::kPlaced;
    target.position = position;
    target.velocity = {};
    target.gravity = {0, 0, -kGravity};
    target.contact.type = ContactType::none;
    target.surface.type = ContactType::none;
    wakeBall(target);
}

// FUN_0041f100: puts all the balls on the object where the course starts.
void Simulation::placeAllBalls(std::uint32_t start) {
    const Vec3 center = objectCenter(start);
    for (int number = 1; number <= kMaximumPlayers; ++number) {
        Ball& target = ball(number);
        placeBall(target, center);
        target.cameraObject = start;
        target.camera = 2;
        dropBall(target);
    }
    simulatedBall_ = 0;
}

// FUN_0041a9a0: lays the ball on the surface around its position.
bool Simulation::dropBall(Ball& target) {
    Vec3 above = target.position;
    Vec3 below = target.position;
    above.z += kPlacingMargin;
    below.z -= kPlacingMargin;
    Contact contact;
    if (!collider_.sweep(above, below, contact)) {
        return false;
    }
    collider_.backOff(above, below, contact);
    target.position = contact.point;
    target.flags &= Ball::kHidden | Ball::kHoled;
    restBall(target);
    target.flags |= Ball::kPlaced;
    return true;
}

// FUN_0041aa50: the same for a ball that the player moves on the tee.
bool Simulation::moveRestingBall(Ball& target, const Vec3& position) {
    if (!target.has(Ball::kResting)) {
        return false;
    }
    Vec3 above = position;
    Vec3 below = position;
    above.z += kPlacingMargin;
    below.z -= kPlacingMargin;
    Contact contact;
    if (!collider_.sweep(above, below, contact)) {
        return false;
    }
    collider_.backOff(above, below, contact);
    target.position = contact.point;
    target.rests[target.restIndex].position = contact.point;
    target.flags |= Ball::kPlaced;
    return true;
}

void Simulation::restBall(Ball& target) {
    if (target.has(Ball::kResting)) {
        return;
    }
    target.flags = (target.flags & (Ball::kHidden | Ball::kHoled)) | Ball::kResting;
    target.velocity = {};
    Ball::Rest& rest = target.rests[target.restIndex];
    rest = {target.flags, target.position, {0, 0, 1}, target.camera, 0,
            players_[target.index].total()};
    Contact below;
    if (collider_.probeDown(target.position, below)) {
        rest.object = below.object;
        if (below.normal.z > static_cast<float>(kFlatSurface)) {
            rest.normal = below.normal;
        }
    }
}

// FUN_0041ac70: brings the ball back to where it was last shot from, with a
// penalty. Returns whether the penalty was counted.
bool Simulation::returnBall(Ball& target) {
    if (target.has(Ball::kResting) && target.restIndex != 0) {
        --target.restIndex;
    }
    Ball::Rest& rest = target.rests[target.restIndex];
    target.flags = rest.flags | Ball::kPlaced;
    target.cameraObject = 0;
    target.camera = rest.camera;
    target.position = rest.position;
    target.velocity = {};
    Player& player = players_[target.index];
    const bool penalty = player.total() <= rest.total + 1;
    if (penalty) {
        ++player.penalties;
    }
    rest.total = player.total();
    if (rest.object == 0) {
        if (target.restIndex != 0) {
            --target.restIndex;
        }
        wakeBall(target);
    }
    return penalty;
}

bool Simulation::undoShot(Ball& target) {
    if (!target.has(Ball::kResting) || target.restIndex == 0) {
        return false;
    }
    --target.restIndex;
    const Ball::Rest& rest = target.rests[target.restIndex];
    target.flags = rest.flags | Ball::kPlaced;
    target.cameraObject = 0;
    target.camera = rest.camera;
    target.position = rest.position;
    target.velocity = {};
    if (rest.object == 0) {
        if (target.restIndex != 0) {
            --target.restIndex;
        }
        wakeBall(target);
    }
    return true;
}

void Simulation::shoot(Ball& target, const Vec3& velocity) {
    tracking_ = true;
    ++players_.active().strokes;
    players_.state = TurnState::rolling;
    flags_ &= ~std::uint32_t{kPlayerName};
    setBallVelocity(target, velocity);
    output_.play(kShotSound, soundAt(target.position));
}

// FUN_0041a660: notes the animation of a touched object, to start it once all
// the balls have moved. Objects can also choose the camera.
void Simulation::addTrigger(Ball& target, const Contact& contact) {
    if (contact.type == ContactType::ball) {
        return;
    }
    const CourseObject& touched = data_.objects[contact.object];
    if (touched.animation != 0 && target.triggerCount < target.triggers.size()) {
        const auto end = target.triggers.begin() + static_cast<std::ptrdiff_t>(target.triggerCount);
        if (std::none_of(target.triggers.begin(), end, [&](const Ball::Trigger& trigger) {
                return trigger.animation == touched.animation;
            })) {
            target.triggers[target.triggerCount] = {contact, touched.animation};
            ++target.triggerCount;
        }
    }
    if (touched.camera != 0) {
        target.cameraObject = contact.object;
        target.camera = touched.camera;
    }
}

// FUN_0041af10.
void Simulation::removeNormalSpeed(Ball& target, const Vec3& normal) {
    const auto speed = static_cast<float>(dot(normal, target.velocity));
    target.normalSpeed = normal * speed;
    target.velocity = target.velocity - target.normalSpeed;
}

// FUN_0041afb0: keeps the energy that the ball had, up to the contact.
void Simulation::limitSpeed(Ball& target, float time) {
    const auto speed = static_cast<float>(length(target.velocity));
    if (speed > 0) {
        const Vec3 expected = along(target.lastVelocity, target.gravity, time);
        target.velocity = target.velocity * (length(expected) / speed);
    }
}

// FUN_0041b050: whether the ball rolls on the surface it touches.
bool Simulation::startRolling(Ball& target) {
    if (target.surface.type != ContactType::none &&
        target.contact.triangle == target.surface.triangle) {
        return false;
    }
    if (target.contact.type != ContactType::face || !(target.contact.normal.z > kRollingSurface) ||
        !(length(target.normalSpeed) < kRollingImpact)) {
        return false;
    }
    target.surface = target.contact;
    target.velocity = target.velocity * data_.objects[target.contact.object].friction;
    addTrigger(target, target.contact);
    return true;
}

// FUN_0041b180.
bool Simulation::bounces(const Ball& target) {
    const auto impact = static_cast<float>(length(target.normalSpeed));
    return (target.contact.time < kNegligible || impact < kNegligible) &&
           length(target.velocity) + impact > kStill;
}

// The moving objects that the ball is inside of (port addition).
std::vector<std::uint32_t> Simulation::objectsHolding(const Ball& target) {
    std::vector<std::uint32_t> holding;
    for (std::uint32_t index = 1; index < geometry_.objects().size(); ++index) {
        if (data_.objects[index].stateCount != 0 && collider_.touches(index, target.position)) {
            holding.push_back(index);
        }
    }
    return holding;
}

// FUN_0041b1e0: when the ball hits something at the very beginning of its
// movement, tries in turn several small displacements to free it.
bool Simulation::bounce(Ball& target) {
    collider_.backOff(target.position, target.nextPosition, target.contact);
    if (!bounces(target)) {
        return false;
    }
    CourseObject& hit = data_.objects[target.contact.object];
    target.normalSpeed = target.normalSpeed * -hit.restitution;
    target.velocity = target.velocity + target.normalSpeed;
    addTrigger(target, target.contact);

    const bool stuckInMovingObject = target.contact.time == 0 && hit.stateCount != 0 &&
                                     collider_.touches(target.contact.object, target.position);
    const auto speed = static_cast<float>(
        std::sqrt(double{target.lastVelocity.y} * target.lastVelocity.y +
                  double{target.lastVelocity.x} * target.lastVelocity.x));
    // 0: ignore the object, 1: raise the whole movement, 2: raise the ball
    // and use its previous velocity, 3: move away from the surface.
    // 4 (port addition): ignore all the objects that hold the ball.
    const std::string attempts =
        std::string(stuckInMovingObject ? "0" : "") + (speed <= kFastBall ? "321" : "123") +
        (stuckInMovingObject && settings_.freeHeldBalls ? "4" : "");
    std::vector<std::uint32_t> ignored;

    bool freed = false;
    for (const char attempt : attempts) {
        Vec3 start = target.position;
        switch (attempt) {
            case '0': hit.flags |= CourseObject::kDisabled; break;
            case '1':
                start.z += kLift;
                target.nextPosition.z += kLift;
                break;
            case '2':
                start.z += kLift;
                target.nextPosition = start + target.lastVelocity;
                break;
            case '4':  // The first one is still ignored since the attempt 0.
                ignored = objectsHolding(target);
                for (const std::uint32_t index : ignored) {
                    data_.objects[index].flags |= CourseObject::kDisabled;
                }
                target.velocity = target.lastVelocity;
                target.nextPosition = target.position + target.velocity;
                break;
            default:
                target.normalSpeed = target.contact.normal * kNudge;
                target.nextPosition = target.normalSpeed + target.position;
                break;
        }
        if (!collider_.sweep(start, target.nextPosition, target.contact)) {
            freed = true;
            break;
        }
        removeNormalSpeed(target, target.contact.normal);
        if (!startRolling(target)) {
            collider_.backOff(start, target.nextPosition, target.contact);
            if (!bounces(target)) {
                target.nextPosition = target.contact.point;
                freed = true;
                break;
            }
            addTrigger(target, target.contact);
            target.velocity = target.velocity + target.normalSpeed;
        }
    }
    if (!freed) {
        target.nextPosition = target.position;
        target.contact.type = ContactType::none;
    }
    hit.flags &= ~std::uint32_t{CourseObject::kDisabled};
    for (const std::uint32_t index : ignored) {
        data_.objects[index].flags &= ~std::uint32_t{CourseObject::kDisabled};
    }
    target.flags |= Ball::kBounced;
    target.surface.type = ContactType::none;
    target.contact.time = 0;
    return true;
}

// FUN_0041b5e0: follows the surfaces that the ball rolls on, up to four at a
// time, then looks for the first obstacle.
void Simulation::roll(Ball& target) {
    const Vec3 initialVelocity = target.velocity;
    std::size_t surfaces = 0;
    Vec3 normal;
    float friction = 0;
    if (target.surface.type != ContactType::none) {
        target.nextPosition = target.gravity + target.position;
        if (!collider_.sweepTriangle(target.surface.triangle, target.position, target.nextPosition,
                                     target.contact)) {
            target.surface.type = ContactType::none;
        } else {
            addTrigger(target, target.surface);
            removeNormalSpeed(target, target.surface.normal);
            normal = target.surface.normal;
            friction = data_.objects[target.surface.object].friction;
            surfaces = 1;
        }
    }
    for (; surfaces < kRollingPasses; ++surfaces) {
        target.nextPosition = target.velocity + target.position;
        if (!collider_.sweep(target.position, target.nextPosition, target.contact)) {
            break;
        }
        removeNormalSpeed(target, target.contact.normal);
        if ((target.surface.type != ContactType::none &&
             target.contact.triangle == target.surface.triangle) ||
            target.contact.type != ContactType::face ||
            !(target.contact.normal.z > kRollingSurface) ||
            !(length(target.normalSpeed) < kRollingImpact)) {
            break;
        }
        target.surface = target.contact;
        addTrigger(target, target.contact);
        if (surfaces == 0 || normal.z < target.surface.normal.z) {
            normal = target.surface.normal;
        }
        friction = static_cast<float>(
            double{data_.objects[target.surface.object].friction} + friction);
    }

    if (surfaces == 0) {
        return;
    }
    if (surfaces == kRollingPasses) {  // Stuck between several surfaces.
        target.nextPosition = target.position;
        target.contact.type = ContactType::none;
        return;
    }
    if (surfaces == 1) {
        target.normalSpeed = target.normalSpeed * friction;
        target.velocity = target.velocity * friction;
        return;
    }
    friction = static_cast<float>(double{friction} / double(surfaces));
    if (target.contact.type != ContactType::none) {
        target.velocity = target.velocity + target.normalSpeed;
    }
    // The direction comes from all the surfaces, the speed from the flattest.
    const Vec3 direction = target.velocity;
    target.velocity = initialVelocity;
    removeNormalSpeed(target, normal);
    target.velocity = target.velocity * friction;
    const auto speed = static_cast<float>(length(target.velocity));
    target.velocity = speed == 0 ? Vec3{} : withLength(direction, speed);
    if (target.contact.type != ContactType::none) {
        removeNormalSpeed(target, target.contact.normal);
    }
}

// FUN_0041bb10.
void Simulation::moveBall(Ball& target) {
    target.triggerCount = 0;
    target.flags &= ~std::uint32_t{Ball::kPlaced | Ball::kBounced};
    if (target.contact.type == ContactType::none && target.surface.type == ContactType::none) {
        target.flags &= ~std::uint32_t{Ball::kTouching};
    } else {
        target.flags |= Ball::kTouching;
    }
    if (target.has(Ball::kNotMoving)) {
        target.nextPosition = target.position;
        target.contact.type = ContactType::none;
        return;
    }
    ++target.movingTicks;
    target.lastVelocity = target.velocity;
    target.velocity = target.gravity + target.velocity;
    roll(target);
    if (target.contact.type != ContactType::none && !bounce(target)) {
        target.nextPosition = target.contact.point;
    }
}

// FUN_00425f30.
bool Simulation::collideBalls(Ball& first, Ball& second) {
    if (first.has(Ball::kHidden | 8) || second.has(Ball::kHidden | 8)) {
        return false;
    }
    const auto distance = static_cast<float>(length(first.position - second.position));
    if (distance > kPairDistance) {
        return false;
    }
    const Vec3 firstMove = first.nextPosition - first.position;
    const Vec3 secondMove = second.nextPosition - second.position;
    const Vec3 relative = firstMove - secondMove;
    const auto movement = static_cast<float>(length(relative));
    if (movement < kPairMovement || distance > double{kDiameter} + movement ||
        distance < kDiameter || dot(relative, first.position - second.position) > 0) {
        return false;
    }
    // Closest point to the second ball on the path of the first.
    const Plane plane = planeThrough(second.position, relative);
    Vec3 nearest;
    if (!intersectRay(plane, first.position, relative, nearest)) {
        return false;
    }
    const auto gap = static_cast<float>(length(nearest - second.position));
    if (gap > kDiameter) {
        return false;
    }
    const auto half = static_cast<float>(
        std::sqrt(double{kDiameter} * kDiameter - double{gap} * gap));
    if (half < kPairPenetration) {
        return false;
    }
    const auto ratio = static_cast<float>(double{half} / movement);
    const Vec3 touch = -(relative * ratio) + nearest;
    const Vec3 rest = makeVec3(double{relative.x} + first.position.x - touch.x,
                               double{relative.y} + first.position.y - touch.y,
                               double{relative.z} + first.position.z - touch.z);
    if (dot(relative, rest) < 0) {
        return false;
    }
    const auto covered = static_cast<float>(length(first.position - touch));
    float time = covered <= movement ? static_cast<float>(double{covered} / movement) : 0.0F;
    Vec3 firstPoint = along(first.position, firstMove, time);
    Vec3 secondPoint = along(second.position, secondMove, time);
    while (time > 0 && length(firstPoint - secondPoint) < kDiameter) {
        time = static_cast<float>(double{time} - kPairStep);
        if (time <= kPairStep) {
            time = 0;
        }
        firstPoint = along(first.position, firstMove, time);
        secondPoint = along(second.position, secondMove, time);
    }

    float times[2];
    std::size_t index = 0;
    for (Ball* target : {&first, &second}) {
        if (target->has(Ball::kNotMoving)) {
            setBallVelocity(*target, {});
        }
    }
    for (Ball* target : {&first, &second}) {
        times[index] = time;
        if (target->contact.type != ContactType::none) {
            target->velocity = target->normalSpeed + target->velocity;
            times[index] = static_cast<float>(double{target->contact.time} * time);
        }
        ++index;
    }
    const Vec3 normal = withLength(firstPoint - secondPoint, 1.0);
    const auto touchBall = [this](Ball& target, float contactTime, const Vec3& point,
                                  const Vec3& contactNormal, int other) {
        target.contact = {ContactType::ball, contactTime, point, contactNormal, 0, 0, other};
        removeNormalSpeed(target, contactNormal);
        target.nextPosition = point;
    };
    touchBall(first, times[0], firstPoint, normal, second.index);
    touchBall(second, times[1], secondPoint, -normal, first.index);
    return true;
}

// FUN_0041bc20: applies the contacts, starts the animations of the touched
// objects and moves the ball.
void Simulation::finishMove(Ball& target) {
    if (target.has(Ball::kNotMoving | Ball::kPlaced)) {
        return;
    }
    if (target.contact.type == ContactType::none) {
        if (target.has(Ball::kTouching) && (target.surface.type == ContactType::none ||
                                            target.has(Ball::kBounced))) {
            limitSpeed(target, 0);
        }
    } else {
        const bool hitBall = target.contact.type == ContactType::ball;
        if (hitBall && target.contact.ball != 0) {
            Ball& other = ball(target.contact.ball);
            if (other.contact.type == ContactType::ball && other.contact.ball == target.index) {
                std::swap(target.normalSpeed, other.normalSpeed);
                target.contact.ball = 0;
            }
        }
        if (hitBall) {
            output_.play(kBallCollisionSound, soundAt(target.contact.point));
        } else if (const std::uint32_t sound = data_.objects[target.contact.object].sound;
                   sound != 0) {
            const int impact =
                truncate(length(target.normalSpeed) * kImpactVolume) + kImpactBase;
            if (std::min(impact, kLoudestImpact) >= kQuietestImpact) {
                soundAt(target.contact.point);
                playSound(static_cast<std::int32_t>(sound), &defaultSound_);
            }
        }
        if (target.surface.type == ContactType::none || target.has(Ball::kBounced)) {
            target.velocity = target.velocity + target.normalSpeed;
            limitSpeed(target, target.contact.time);
            removeNormalSpeed(target, target.contact.normal);
        }
        const float restitution =
            hitBall ? kBallRestitution : -data_.objects[target.contact.object].restitution;
        target.normalSpeed = target.normalSpeed * restitution;
        target.velocity = target.velocity + target.normalSpeed;
        if (!hitBall) {
            addTrigger(target, target.contact);
        }
    }

    const Vec3 start = target.position;
    target.flags &= ~std::uint32_t{Ball::kPlaced};
    for (std::size_t index = 0; index < target.triggerCount; ++index) {
        const Ball::Trigger trigger = target.triggers[index];
        target.position = trigger.contact.point;
        target.contact = trigger.contact;
        startAnimation(trigger.animation);
    }
    target.triggerCount = 0;
    if (target.has(Ball::kPlaced)) {
        return;
    }

    target.position = target.nextPosition;
    target.flags |= Ball::kPlaced;
    if (length(start - target.nextPosition) < kStill || target.movingTicks > kLongestMove) {
        ++target.stillTicks;
        if (target.stillTicks >= kStillMoves) {
            if (++target.restIndex >= target.rests.size()) {
                // Keeps the oldest position, the start of the hole.
                target.rests[1] = target.rests[2];
                target.rests[2] = target.rests[3];
                target.restIndex = 3;
            }
            restBall(target);
        } else if (target.stillTicks >= kLeaveSurfaceMoves) {
            target.surface.type = ContactType::none;
        }
        return;
    }
    target.stillTicks = 0;
    if (target.position.z < kLowestHeight) {
        if (fallAnimation_ == 0) {
            returnBall(target);
        } else {
            startAnimation(fallAnimation_);
        }
    }
}

// FUN_0041ef00: the balls move at every other tick.
void Simulation::tickBalls() {
    if ((clock_ & 1) != 0) {
        return;
    }
    for (int number = 1; number <= players_.count; ++number) {
        if (players_[number].active) {
            simulatedBall_ = number;
            moveBall(ball(number));
        }
    }
    for (int first = 1; first <= players_.count; ++first) {
        if (!players_[first].active) {
            continue;
        }
        simulatedBall_ = first;
        for (int second = first + 1; second <= players_.count; ++second) {
            if (players_[second].active) {
                collideBalls(ball(first), ball(second));
            }
        }
    }
    for (int number = 1; number <= players_.count; ++number) {
        if (players_[number].active) {
            simulatedBall_ = number;
            finishMove(ball(number));
        }
    }
    simulatedBall_ = 0;
}

// FUN_0041a740.
std::int32_t Simulation::ballProperty(const Ball& source, std::int32_t property) const {
    switch (property) {
        case 300: return source.has(Ball::kHidden);
        case 301: return source.index;
        case 302: return !source.has(Ball::kNotMoving);
        case 304: return static_cast<std::int32_t>(source.camera);
        case 305: return static_cast<std::int32_t>(startObject_);
        case 306: return source.has(Ball::kFrozen);
        case 307: return !source.has(Ball::kNoShadow);
        case 308: return players_[source.index].replayed;
        default: return 0;
    }
}

// FUN_0041a7f0.
void Simulation::setBallProperty(Ball& target, std::int32_t property, std::int32_t value) {
    const auto flag = [&](std::uint32_t mask, bool enabled) {
        target.flags = enabled ? target.flags | mask : target.flags & ~mask;
    };
    switch (property) {
        case 300: flag(Ball::kHidden, value != 0); break;
        case 303: returnBall(target); break;
        case 304:
            target.cameraObject = 0;
            target.camera = static_cast<std::uint32_t>(
                std::clamp(value, 1, static_cast<std::int32_t>(data_.cameras.size()) - 1));
            break;
        case 305:
            startObject_ = static_cast<std::uint32_t>(
                std::clamp(value, 0, static_cast<std::int32_t>(data_.objects.size()) - 1));
            placeAllBalls(startObject_);
            break;
        case 306: flag(Ball::kFrozen, value != 0); break;
        case 307: flag(Ball::kNoShadow, value == 0); break;
        default: break;
    }
}

}  // namespace minigolf::game
