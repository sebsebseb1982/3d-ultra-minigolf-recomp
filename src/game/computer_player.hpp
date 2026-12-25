#pragma once

#include "game/course_map.hpp"
#include "game/match.hpp"
#include "game/rehearsal.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace minigolf::game {

// Chooses the shot of a computer: tries many of them in the simulation, keeps
// the best ones, and prefers those that forgive the errors that its skill makes
// it commit. Returns the shot that it really makes, error included. ready is at
// the moment of the shot; hurry ends the search early, with what is known.
BarShot planShot(const Rehearsal& ready, Rehearsal& trial, const CourseMap& map, Skill skill,
                 Random& random, const std::atomic<bool>& hurry);

// Plays the turns of the computers in place of the mouse. It thinks in a thread
// of its own while the obstacles of the course move: the shot is planned for a
// tick to come, and made at this very tick. Port addition: the original can
// only be played by people.
class ComputerPlayer {
public:
    using MakeRehearsal = std::function<std::unique_ptr<Rehearsal>()>;

    explicit ComputerPlayer(std::uint32_t seed) : random_(seed) {}
    ~ComputerPlayer() { leaveCourse(); }
    ComputerPlayer(const ComputerPlayer&) = delete;
    ComputerPlayer& operator=(const ComputerPlayer&) = delete;

    // To be called when a course is loaded, and with nothing before its files
    // are closed.
    void setCourse(const MakeRehearsal& makeRehearsal, const std::string& name);
    void leaveCourse();
    // To be called while someone else plays.
    void rest() { forgetPlan(); }
    // Always lets the search end, so that a game only depends on its seed.
    void setPatient(bool patient) noexcept { patient_ = patient; }

    static bool plays(const Match& match);
    // Match::update() for a frame of a computer's turn.
    void update(Match& match, const Input& input, int ticks, bool menuUsed);

private:
    struct Plan {
        std::uint32_t tick = 0;  // Of the shot.
        std::uint32_t start = 0;
        std::atomic<bool> hurry{false};
        std::atomic<bool> done{false};
        BarShot shot;  // Once done.
        std::thread thread;
    };
    // Of a course whose map is not known.
    struct Survey {
        std::vector<std::unique_ptr<Rehearsal>> copies;
        std::atomic<bool> stop{false};
        std::atomic<bool> done{false};
        CourseMap map;  // Once done.
        std::thread thread;
    };

    // True once the map of the course is known.
    bool survey(const Simulation& course);

    void startPlan(const Match& match, const Simulation& course);
    void think(Plan& plan, Skill skill, std::uint32_t seed);
    void forgetPlan();
    void shoot(Simulation& course);
    Mouse pointer(const Simulation& course) const;

    Random random_;
    bool patient_ = false;
    std::unique_ptr<Rehearsal> start_;
    std::unique_ptr<Rehearsal> trial_;
    CourseMap map_;
    std::unique_ptr<Survey> survey_;  // While there is no map.
    std::unique_ptr<Plan> plan_;
    int overviewFrames_ = 0;
    bool clicked_ = false;
    float aimX_ = 0;            // Where it holds the pointer, from the ball.
    float aimY_ = 60;
};

}  // namespace minigolf::game
