#include "game/collision.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace minigolf::game {
namespace {

constexpr float kProbeDepth = 240.0F;
constexpr float kBackOffDistance = 0.1F;
constexpr float kEdgeMargin = 0.1F;

}  // namespace

Vec3 placeObjectPoint(const CourseObject& object, const Vec3& point) {
    Vec3 result = point;
    if ((object.flags & CourseObject::kRotated) != 0) {
        result = object.pivot + transform(point - object.pivot, object.rotation);
    }
    if ((object.flags & CourseObject::kTranslated) != 0) {
        result = object.offset + result;
    }
    return result;
}

Collider::Collider(const Geometry& geometry, const std::vector<CourseObject>& objects)
    : geometry_(geometry), objects_(objects), collected_(geometry.triangles().size()) {}

// FUN_0040be00.
void Collider::setMovement(const Vec3& from, const Vec3& to) {
    from_ = from;
    to_ = to;
    movement_ = to - from;
    const double distance = length(movement_);
    distance_ = static_cast<float>(distance);
    if (distance > 0) {
        direction_ = withLength(movement_, 1.0);
        step_ = static_cast<float>(double{kBackOffDistance} / distance_);
    } else {
        direction_ = {};
        step_ = 1.0F;
    }
}

// FUN_00413b60.
bool Collider::selectTriangle(std::uint32_t index) {
    const Geometry::Triangle& source = geometry_.triangles().at(index);
    const CourseObject& object = objects_.at(source.object);
    if ((object.flags & CourseObject::kDisabled) != 0) {
        return false;
    }
    triangle_.index = index;
    triangle_.object = source.object;
    const bool moved = (object.flags & (CourseObject::kTranslated | CourseObject::kRotated)) != 0;
    for (std::size_t corner = 0; corner < 3; ++corner) {
        const Vec3& vertex = geometry_.vertices()[source.vertices[corner]];
        triangle_.vertices[corner] = moved ? placeObjectPoint(object, vertex) : vertex;
    }
    if (!moved) {
        triangle_.plane = source.plane;
        return true;
    }
    const auto& [a, b, c] = triangle_.vertices;
    const double abx = double{b.x} - a.x;
    const double aby = double{b.y} - a.y;
    const double abz = double{b.z} - a.z;
    const double acx = double{c.x} - a.x;
    const double acy = double{c.y} - a.y;
    const double acz = double{c.z} - a.z;
    const Vec3 normal =
        makeVec3(acz * aby - acy * abz, abz * acx - acz * abx, acy * abx - aby * acx);
    triangle_.plane.normal = withLength(normal, 1.0);
    triangle_.plane.distance = static_cast<float>(-dot(a, triangle_.plane.normal));
    return true;
}

// FUN_00414450: triangles of the grid cells around the movement, then those of
// the objects that have moved.
void Collider::collectTriangles(const Vec3& from, const Vec3& to) {
    candidates_.clear();
    if (!geometry_.hasGrid()) {
        return;
    }
    Box box;
    box.low.x = std::min(from.x, to.x) - kBallRadius;
    box.low.y = std::min(from.y, to.y) - kBallRadius;
    box.high.x = std::max(from.x, to.x) + kBallRadius;
    box.high.y = std::max(from.y, to.y) + kBallRadius;
    std::fill(collected_.begin(), collected_.end(), false);
    const auto collect = [this](std::size_t triangle) {
        if (!collected_[triangle]) {
            collected_[triangle] = true;
            candidates_.push_back(static_cast<std::uint16_t>(triangle));
        }
    };
    geometry_.visitGrid(box, collect);

    for (std::size_t index = 1; index < geometry_.objects().size(); ++index) {
        const CourseObject& object = objects_.at(index);
        const bool moved =
            (object.flags & (CourseObject::kTranslated | CourseObject::kRotated)) != 0;
        if (((object.flags & CourseObject::kInGrid) != 0 && !moved) ||
            (object.flags & CourseObject::kDisabled) != 0) {
            continue;
        }
        const Geometry::Object& shape = geometry_.objects()[index];
        Vec3 low = placeObjectPoint(object, shape.box.low);
        Vec3 high = placeObjectPoint(object, shape.box.high);
        if ((object.flags & CourseObject::kRotated) != 0) {
            // Only two corners are rotated: the original has the same limit.
            if (high.x < low.x) {
                std::swap(low.x, high.x);
            }
            if (high.y < low.y) {
                std::swap(low.y, high.y);
            }
        }
        if (box.low.x <= high.x && box.low.y <= high.y && low.x <= box.high.x &&
            low.y <= box.high.y) {
            for (std::uint32_t triangle = 0; triangle < shape.triangleCount; ++triangle) {
                collect(shape.firstTriangle + triangle);
            }
        }
    }
}

// FUN_0040b930.
bool Collider::testTriangle() {
    type_ = ContactType::none;
    Vec3 normal = triangle_.plane.normal;
    float distance = triangle_.plane.distance;
    if (dot(normal, from_) < -distance) {
        normal = -normal;
        distance = -distance;
    }
    // The point of the ball nearest to the plane.
    const Vec3 offset = withLength(normal, kBallRadius);
    const Vec3 start = from_ - offset;
    const Vec3 end = to_ - offset;
    const auto startHeight = static_cast<float>(dot(normal, start));
    if (startHeight < -distance) {
        const auto height = static_cast<float>(dot(normal, from_) + distance);
        const Vec3 projection =
            makeVec3(double{from_.x} - double{normal.x} * height,
                     double{from_.y} - double{normal.y} * height,
                     double{from_.z} - double{normal.z} * height);
        if (insideTriangle(projection)) {
            normal_ = normal;
            point_ = from_;
            type_ = ContactType::overlap;
            time_ = height;
        }
        return type_ != ContactType::none;
    }
    if (startHeight <= dot(normal, end)) {
        return false;
    }
    const auto slope = static_cast<float>(dot(normal, movement_));
    if (slope == 0) {
        return false;
    }
    const auto time = static_cast<float>(-((double{startHeight} + distance) / slope));
    if (!(time >= 0 && time <= 1)) {
        return false;
    }
    const Vec3 hit = makeVec3(double{movement_.x} * time + start.x,
                              double{movement_.y} * time + start.y,
                              double{movement_.z} * time + start.z);
    if (!insideTriangle(hit)) {
        return type_ != ContactType::none;
    }
    type_ = ContactType::face;
    time_ = time;
    normal_ = normal;
    point_ = hit + offset;
    return true;
}

// FUN_0040b300. When the point is outside, looks for a contact with the edge
// that separates it from the triangle.
bool Collider::insideTriangle(const Vec3& point) {
    const Vec3* previous = &triangle_.vertices[2];
    const Vec3* current = nullptr;
    Vec3 edge;
    for (const Vec3& vertex : triangle_.vertices) {
        edge = vertex - *previous;
        const Vec3 outward = withLength(cross(edge, triangle_.plane.normal), 1.0);
        if (dot(point - *previous, outward) > 0) {
            current = &vertex;
            break;
        }
        previous = &vertex;
    }
    if (current == nullptr) {
        return true;
    }

    float time = 0;
    if (distance_ > 0) {
        // Closest approach of the movement and of the edge, as two lines.
        edge = withLength(edge, 1.0);
        const Vec3 axis = cross(edge, direction_);
        const auto scale = static_cast<float>(dot(axis, axis));
        if (scale == 0) {
            return false;
        }
        const auto triple = [](const Vec3& a, const Vec3& b, const Vec3& c) {
            return a.x * (double{b.y} * c.z - double{c.y} * b.z) -
                   a.y * (double{b.x} * c.z - double{c.x} * b.z) +
                   a.z * (double{b.x} * c.y - double{c.x} * b.y);
        };
        const Vec3 start = from_ - *previous;
        const double alongEdge = triple(start, direction_, axis) / scale;
        const Vec3 onEdge = *previous + edge * alongEdge;
        const auto alongPath = static_cast<float>(triple(start, edge, axis) / scale);
        const Vec3 onPath = from_ + direction_ * alongPath;
        if (length(onEdge - onPath) > double{kBallRadius} + kEdgeMargin) {
            return false;
        }
        if (alongPath >= 0) {
            time = alongPath <= distance_ ? static_cast<float>(double{alongPath} / distance_)
                                          : 1.0F;
        }
    }
    if (distanceToEdge(*previous, *current, time) < kBallRadius) {
        type_ = ContactType::edge;
    }
    if (type_ != ContactType::none) {
        normal_ = withLength(normal_, 1.0);
    }
    return false;
}

// FUN_0040b6a0: also sets the position of the ball and the vector from the
// edge to it.
double Collider::distanceToEdge(const Vec3& a, const Vec3& b, float time) {
    time_ = time;
    point_ = makeVec3(from_.x + double{movement_.x} * time, from_.y + double{movement_.y} * time,
                      from_.z + double{movement_.z} * time);
    const Vec3 offset = point_ - a;
    Vec3 edge = b - a;
    const auto edgeLength = static_cast<float>(length(edge));
    edge = withLength(edge, 1.0);
    const auto along = static_cast<float>(dot(edge, offset));
    if (along < 0) {
        normal_ = offset;
    } else if (along <= edgeLength) {
        normal_ = point_ - (a + edge * along);
    } else {
        normal_ = point_ - b;
    }
    return length(normal_);
}

Contact Collider::found() const {
    return {type_, time_, point_, normal_, triangle_.object, triangle_.index, 0};
}

// FUN_0040bce0.
bool Collider::sweep(const Vec3& from, const Vec3& to, Contact& contact) {
    contact.type = ContactType::none;
    setMovement(from, to);
    collectTriangles(from, to);
    for (const std::uint16_t candidate : candidates_) {
        if (selectTriangle(candidate) && testTriangle() &&
            (contact.type == ContactType::none || time_ < contact.time)) {
            contact = found();
        }
    }
    return contact.type != ContactType::none;
}

// FUN_0040bf20.
bool Collider::sweepTriangle(std::uint32_t triangle, const Vec3& from, const Vec3& to,
                             Contact& contact) {
    contact.type = ContactType::none;
    setMovement(from, to);
    if (selectTriangle(triangle) && testTriangle()) {
        contact = found();
    }
    return contact.type != ContactType::none;
}

// FUN_0040bff0.
bool Collider::touches(std::uint32_t index, const Vec3& point) {
    if (index == 0 || index >= geometry_.objects().size() ||
        (objects_.at(index).flags & CourseObject::kDisabled) != 0) {
        return false;
    }
    setMovement(point, point);
    const Geometry::Object& shape = geometry_.objects()[index];
    for (std::uint32_t triangle = 0; triangle < shape.triangleCount; ++triangle) {
        if (selectTriangle(shape.firstTriangle + triangle) && testTriangle()) {
            return true;
        }
    }
    return false;
}

// FUN_0040c070.
bool Collider::probeDown(const Vec3& from, Contact& contact) {
    Vec3 to = from;
    to.z = static_cast<float>(double{from.z} - kProbeDepth);
    return sweep(from, to, contact);
}

// One loop of FUN_0040c0b0; returns false once the ball is back at its start.
bool Collider::backOffTriangle(const Vec3& from, const Vec3& start, const Vec3& movement,
                               float step, Contact& contact) {
    while (testTriangle()) {
        const double time = double{contact.time} - step;
        contact.time = static_cast<float>(time);
        if (contact.time <= step) {
            contact.time = 0;
            contact.point = from;
            return false;
        }
        contact.point = movement * contact.time + start;
        setMovement(contact.point, contact.point);
    }
    return true;
}

// FUN_0040c0b0.
void Collider::backOff(const Vec3& from, const Vec3& to, Contact& contact) {
    setMovement(from, to);
    if (contact.type == ContactType::none) {
        contact.time = 1.0F;
        contact.point = to_;
    } else if (contact.time == 0) {
        return;
    }
    const Vec3 start = from_;
    const Vec3 movement = movement_;
    const float step = step_;
    setMovement(contact.point, contact.point);
    if (contact.type != ContactType::none && selectTriangle(contact.triangle) &&
        !backOffTriangle(from, start, movement, step, contact)) {
        return;
    }
    collectTriangles(from, to);
    for (const std::uint16_t candidate : candidates_) {
        if (selectTriangle(candidate) &&
            !backOffTriangle(from, start, movement, step, contact)) {
            return;
        }
    }
}

}  // namespace minigolf::game
