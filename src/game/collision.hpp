#pragma once

#include "game/course_data.hpp"
#include "game/geometry.hpp"

#include <cstdint>
#include <vector>

namespace minigolf::game {

inline constexpr float kBallRadius = 0.5F;

enum class ContactType { none = 0, overlap = 1, edge = 2, face = 3, ball = 4 };

struct Contact {
    ContactType type = ContactType::none;
    // Fraction of the movement made before the contact. For an overlap found
    // at the starting point, its distance to the surface instead.
    float time = 0;
    Vec3 point;   // Center of the ball at the contact.
    Vec3 normal;  // Points toward the ball.
    std::uint32_t object = 0;
    std::uint32_t triangle = 0;
    int ball = 0;  // The other ball, for ContactType::ball.
};

// The position of a point of an object after its translation and rotation
// (FUN_0041c450).
Vec3 placeObjectPoint(const CourseObject& object, const Vec3& point);

// Sweeps a ball through the triangles of a course (FUN_0040b930 and callers).
class Collider {
public:
    // Both must outlive the collider. objects changes as the course moves.
    Collider(const Geometry& geometry, const std::vector<CourseObject>& objects);

    // First contact of a ball moving from one point to another. As in the
    // original, a result without contact only updates contact.type.
    bool sweep(const Vec3& from, const Vec3& to, Contact& contact);
    // The same against a single triangle.
    bool sweepTriangle(std::uint32_t triangle, const Vec3& from, const Vec3& to, Contact& contact);
    // Whether a ball at rest touches an object.
    bool touches(std::uint32_t object, const Vec3& point);
    // The surface up to 240 units below a point.
    bool probeDown(const Vec3& from, Contact& contact);
    // Moves the point of a contact back until the ball overlaps nothing.
    void backOff(const Vec3& from, const Vec3& to, Contact& contact);

    // A triangle where its object is now.
    struct ActiveTriangle {
        std::uint32_t index = 0;
        std::uint32_t object = 0;
        Vec3 vertices[3];
        Plane plane;
    };
    // Null if the object is disabled. Valid until the next call to any method.
    const ActiveTriangle* triangle(std::uint32_t index) {
        return selectTriangle(index) ? &triangle_ : nullptr;
    }

private:

    void setMovement(const Vec3& from, const Vec3& to);
    bool selectTriangle(std::uint32_t index);
    void collectTriangles(const Vec3& from, const Vec3& to);
    bool testTriangle();
    bool insideTriangle(const Vec3& point);
    double distanceToEdge(const Vec3& a, const Vec3& b, float time);
    Contact found() const;
    bool backOffTriangle(const Vec3& from, const Vec3& start, const Vec3& movement, float step,
                         Contact& contact);

    const Geometry& geometry_;
    const std::vector<CourseObject>& objects_;
    std::vector<std::uint16_t> candidates_;
    std::vector<bool> collected_;

    // The movement tested.
    Vec3 from_;
    Vec3 to_;
    Vec3 movement_;
    Vec3 direction_;
    float distance_ = 0;
    float step_ = 1;  // Back-off step, as a fraction of the movement.
    ActiveTriangle triangle_;
    // The result of the last test.
    ContactType type_ = ContactType::none;
    float time_ = 0;
    Vec3 point_;
    Vec3 normal_;
};

}  // namespace minigolf::game
