#pragma once

#include "game/simulation.hpp"

#include <cstdint>
#include <map>
#include <memory>

namespace minigolf::game {

// A shot made with the power bar: where the pointer is, compared to the ball,
// and the power at which the button is released. Port addition.
struct BarShot {
    float x = 0;
    float y = 0;
    float power = 0;
};

// The sounds of a course that nobody hears: only their lengths matter, because
// the scripts wait for some of them.
class RehearsalOutput final : public SoundOutput {
public:
    RehearsalOutput() = default;
    // Asks the real output, once, for all the sounds that the course can play.
    RehearsalOutput(SoundOutput& output, const CourseData& data);

    void setCourse(const engine::Course*) override {}
    bool play(int, const SoundParameters&) override { return true; }
    void stop(int) override {}
    void stopAll() override {}
    void setVolume(int, int) override {}
    void playMusic(const std::string&) override {}
    std::uint32_t duration(int sound) override;

private:
    std::map<int, std::uint32_t> durations_;
};

// A copy of a course being played, where the computer tries its shots before
// making one. Port addition: the original has no such player.
class Rehearsal {
public:
    // The files are those of the course.
    Rehearsal(CourseData data, Geometry geometry, float putterThickness, RehearsalOutput output);

    // Takes the state of the course or of another copy of it.
    void copy(const Simulation& course);
    void copy(const Rehearsal& other) { copy(*other.course_); }
    // Lets the time pass while the player aims.
    void wait(int ticks);

    struct Outcome {
        bool holed = false;
        bool settled = false;         // Else the ball was still moving at the end.
        Vec3 position;                // Where the ball stops.
        std::uint32_t penalties = 0;  // Those of the shot.
        std::uint32_t ticks = 0;      // Until the end of the turn.
    };
    // Makes the shot of the current player and waits for the end of the turn.
    // The next shot can be tried after another copy().
    Outcome play(const BarShot& shot);

    // Whether nothing stops a ball that goes straight from a place to another.
    bool reaches(const Vec3& from, const Vec3& to) { return course_->reaches(from, to); }

    const Simulation& course() const noexcept { return *course_; }
    Simulation& course() noexcept { return *course_; }
    PlayerTable& players() noexcept { return players_; }

private:
    void refresh();

    PlayerTable players_;
    Settings settings_;
    RehearsalOutput output_;
    Random random_{1};
    MouseTrail trail_;
    std::unique_ptr<Simulation> course_;
};

}  // namespace minigolf::game
