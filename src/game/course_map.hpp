#pragma once

#include "game/rehearsal.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace minigolf::game {

// How many strokes a good player still needs from the places of a course where
// a ball can stop. The computer uses it to compare the shots that miss the
// hole. Port addition.
class CourseMap {
public:
    struct Place {
        Vec3 position;
        float strokes = 0;
        std::uint32_t camera = 0;  // The one that shows the place.
    };

    CourseMap() = default;
    explicit CourseMap(std::vector<Place> places) : places_(std::move(places)) {}

    bool empty() const noexcept { return places_.empty(); }
    const std::vector<Place>& places() const noexcept { return places_; }
    // An estimate for any place, from the nearest known one.
    float strokes(const Vec3& position) const;
    // A better one, from all the places that a ball could reach straight away:
    // the others may be on the other side of a wall.
    using Reaches = std::function<bool(const Vec3& from, const Vec3& to)>;
    float strokes(const Vec3& position, const Reaches& reaches) const;

private:
    std::vector<Place> places_;
};

// The map of a course of the original game, made beforehand with
// "minigolf-data computer-maps"; empty for the other courses.
CourseMap knownCourseMap(std::string_view course);

// Makes the map of a course by playing at random from everywhere the ball can
// go. start is at the beginning of a turn; makeCopy gives other rehearsals of
// the course. Stops early when asked to.
struct Exploration {
    std::size_t mostPlaces = 600;
    int shotsFromPlace = 150;
    unsigned threads = 1;
};
CourseMap exploreCourse(const Rehearsal& start,
                        const std::function<std::unique_ptr<Rehearsal>()>& makeCopy,
                        const Exploration& options, const std::atomic<bool>& stop);

}  // namespace minigolf::game
