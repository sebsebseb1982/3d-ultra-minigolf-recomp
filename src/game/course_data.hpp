#pragma once

#include "game/byte_reader.hpp"
#include "game/vector.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace minigolf::game {

// The tables of a CS file, as FUN_00410f20 sees them. Every table starts at
// index 1 in the game's numbering; entry 0 exists but stands for "none".
//
// The structures hold the initial state of the course: a Simulation copies and
// then updates them.
struct CourseObject {
    enum Flag : std::uint32_t {
        kDisabled = 1,
        kScriptFlag = 2,
        kTriggersInPlace = 4,  // A state change starts the animation again.
        kTranslated = 0x10,
        kRotated = 0x20,
        kWrapped = 0x40,
        kCyclic = 0x80,
        kInGrid = 0x8000,
    };
    std::uint32_t id;
    float restitution;
    float friction;
    std::uint32_t sound;
    std::uint32_t camera;
    std::uint32_t animation;
    std::uint32_t stateCount;
    Vec3 center;
    Vec3 pivot;
    std::uint32_t flags;
    std::uint32_t state;
    Vec3 offset;
    Matrix rotation;
};

struct CourseAnimation {
    enum Flag : std::uint32_t { kActive = 1, kPaused = 2 };
    std::uint32_t frameCount;
    std::uint32_t period;       // Ticks between two frames, minus one.
    std::uint32_t repeatCount;  // 0 repeats forever.
    std::uint32_t script;       // Word offset in the bytecode.
    std::uint32_t flags;
    std::uint32_t nextTick;
    std::uint32_t frame;
    std::uint32_t repeat;
    // What started it: a ball (0: the current player's) and the object it hit.
    int ball = 0;
    std::uint32_t object = 0;
};

struct CourseCamera {
    std::uint32_t id;
    Vec3 position;
    Matrix rotation;
    float focal;
    std::int32_t centerX;
    std::int32_t centerY;
};

struct CourseModel {
    enum Flag : std::uint32_t { kPositioned = 1, kVisible = 2, kOptional = 4 };
    std::uint32_t stateCount;
    std::int32_t priority;
    std::int32_t width;
    std::int32_t height;
    std::uint32_t flags;
    std::uint32_t state;
    std::uint32_t scale;
    Vec3 position;
};

struct CourseSound {
    enum Flag : std::uint32_t { kPlaying = 1, kLoop = 2, kPositional = 4 };
    enum Type : std::uint32_t { kAnnouncer = 1, kAmbient = 2 };
    std::int32_t resource;
    std::uint32_t type;
    std::uint32_t flags;
    std::uint32_t endTick;
    std::uint32_t point;
};

class CourseData {
public:
    explicit CourseData(std::vector<std::uint8_t> cs);

    std::string title;
    std::uint32_t startAnimation = 0;
    std::uint32_t par[2] = {};  // Strokes and seconds.
    std::vector<CourseObject> objects;
    std::vector<Vec3> points;
    std::vector<CourseCamera> cameras;
    std::vector<CourseAnimation> animations;
    std::vector<CourseModel> models;
    std::vector<CourseSound> sounds;
    std::vector<std::int32_t> variables;

    struct Array {
        std::int32_t first;
        std::int32_t count;
    };
    Array array(std::uint32_t index) const;
    std::int32_t arrayItem(std::int64_t index) const;

    // Takes what a simulation changes from the data of the same course.
    void copyState(const CourseData& other);

    // Offsets in the file of the 16-bit words of the scripts.
    std::uint32_t initScript() const noexcept { return initScript_; }
    std::uint32_t code(std::uint32_t word) const noexcept { return code_ + word * 2; }
    std::uint32_t expression(std::uint32_t word) const noexcept { return expressions_ + word * 2; }
    std::uint16_t word(std::uint32_t offset) const { return reader().u16(offset); }

    // Name given by the course's authors, or an empty string (FUN_00411490).
    std::string cameraName(std::uint32_t index) const;

private:
    ByteReader reader() const { return ByteReader(data_); }
    std::string text(std::uint64_t offset, std::size_t limit) const;

    std::vector<std::uint8_t> data_;
    std::uint32_t initScript_ = 0;
    std::uint32_t code_ = 0;
    std::uint32_t expressions_ = 0;
    std::uint32_t arrays_ = 0;
    std::uint32_t arrayItems_ = 0;
    std::uint32_t cameraNames_ = 0;
};

}  // namespace minigolf::game
