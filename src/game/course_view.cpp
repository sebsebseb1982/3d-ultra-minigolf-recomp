// What the simulation computes for the display alone.
#include "game/simulation.hpp"

#include <algorithm>
#include <cmath>

namespace minigolf::game {
namespace {

constexpr float kAimLength = 8.0F;
constexpr float kAimHeight = 0.1F;
constexpr std::size_t kAimPoints = 3;
constexpr float kLongAimLength = 40.0F;  // Port addition, like the next one.
constexpr std::size_t kLongAimPoints = 6;
constexpr double kShortestAim = 0.5;

constexpr double kShadowSlope = 0.6;       // Of the normal of the ground.
constexpr double kShadowHeight = 1.2;      // Of the ball above the ground.
constexpr float kShadowOffset = 0.1F;      // Raises the shadow off the ground.
constexpr float kShadowRadius = 0.4F;
constexpr float kShadowReach = 120.0F;
constexpr double kEighthOfTurn = 0.785398163;

}  // namespace

std::vector<ScreenPoint> Simulation::aimLine() {
    std::vector<ScreenPoint> line;
    constexpr std::uint32_t kNeeded = Putter::kShown | Putter::kAimLine;
    if ((putter_.flags & kNeeded) != kNeeded) {
        return line;
    }
    const auto& m = putter_.orientation.m;
    Vec3 position = currentBall().position;
    position.z += kAimHeight;
    const bool isLong = settings_.longAimLine;
    const std::size_t mostPoints = isLong ? kLongAimPoints : kAimPoints;
    const Vec3 end =
        withLength({m[0], m[2], m[6]}, isLong ? -kLongAimLength : -kAimLength) + position;
    Vec3 movement = end - position;
    double remaining = length(movement);
    const auto addPoint = [&](const Vec3& point) {
        ScreenPoint projected;
        const bool visible = project(point, 1, projected);
        if (visible) {
            line.push_back(projected);
        }
        return visible;
    };
    if (!(remaining > 0) || !addPoint(position)) {
        return line;
    }
    bool finished = false;
    while (!finished && line.size() < mostPoints) {
        Vec3 next = position + movement;
        Contact contact;
        if (!collider_.sweep(position, next, contact)) {
            finished = true;
        } else {
            collider_.backOff(position, next, contact);
            const Vec3 across = contact.normal * dot(movement, contact.normal);
            movement = movement - across +
                       across * -data_.objects[contact.object].restitution;
            next = contact.point;
        }
        finished = !addPoint(next) || finished;
        remaining -= length(position - next);
        const double speed = length(movement);
        if (remaining <= kShortestAim || speed <= kShortestAim) {
            finished = true;
        } else {
            position = next;
            movement = movement * (remaining / speed);
        }
    }
    return line;
}

std::optional<std::array<ScreenPoint, 9>> Simulation::ballShadow(const Ball& target) {
    if (target.has(Ball::kNotMoving | Ball::kNoShadow) ||
        target.surface.type != ContactType::none) {
        return std::nullopt;
    }
    Contact below;
    if (!collider_.probeDown(target.position, below)) {
        return std::nullopt;
    }
    const Collider::ActiveTriangle* ground = collider_.triangle(below.triangle);
    if (ground == nullptr || !(ground->plane.normal.z > kShadowSlope) ||
        !(ground->vertices[0].z < target.position.z - kShadowHeight)) {
        return std::nullopt;
    }
    const Vec3 normal = ground->plane.normal;
    const Plane plane = planeThrough(ground->vertices[0] + normal * kShadowOffset, normal);
    std::array<ScreenPoint, 9> outline;
    for (std::size_t index = 0; index < outline.size(); ++index) {
        Vec3 center = target.position;
        if (index != 0) {
            const double angle = -kEighthOfTurn * double(index);
            center.x = static_cast<float>(center.x + kShadowRadius * std::cos(angle));
            center.y = static_cast<float>(center.y + kShadowRadius * std::sin(angle));
        }
        const Vec3 reach{0, 0, kShadowReach};
        Vec3 point;
        if (!intersectSegment(plane, center + reach, center - reach, point) ||
            !project(point, 1, outline[index])) {
            return std::nullopt;
        }
    }
    return outline;
}

}  // namespace minigolf::game
