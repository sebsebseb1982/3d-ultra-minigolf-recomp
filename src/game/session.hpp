#pragma once

#include "core/palette.hpp"
#include "engine/course.hpp"
#include "engine/resource.hpp"
#include "engine/screen.hpp"
#include "game/computer_player.hpp"
#include "game/course_renderer.hpp"
#include "game/leaderboard.hpp"
#include "game/match.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace minigolf::game {

// A game with its files and its display: what remains is to give it input and
// to show its frames.
class Session {
public:
    struct Setup {
        std::filesystem::path gameDirectory;
        std::vector<HoleInfo> holes;
        std::vector<Match::Entrant> players;
        GameMode mode = GameMode::strokes;
        std::uint32_t seed = 1;
    };

    Session(const Setup& setup, SoundOutput& sound);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // A computer takes its turn (port addition).
    bool computerPlays() const { return ComputerPlayer::plays(match_); }
    // Makes a game depend on nothing but its seed (see ComputerPlayer).
    void setPatient(bool patient) noexcept { computer_.setPatient(patient); }

    // One frame of the game, during which the given number of ticks elapsed.
    void update(const Input& input, int ticks, bool menuUsed = false);
    // Draws the frame; the screen has to be kept from one call to the next.
    void render(engine::Screen& screen);
    // Colors of the last frame drawn.
    const Palette& palette() const noexcept { return *palette_; }

    Match& match() noexcept { return match_; }
    const Match& match() const noexcept { return match_; }
    Settings& settings() noexcept { return settings_; }
    // Brightness from 1 to 100; 50 leaves the colors of the files.
    void setBrightness(int brightness);
    MouseTrail& mouseTrail() noexcept { return mouseTrail_; }

private:
    std::unique_ptr<Simulation> loadCourse(const HoleInfo& hole, PlayerTable& players);

    std::filesystem::path gameDirectory_;
    std::unique_ptr<engine::ResourceManager> resources_;
    SharedGraphics graphics_;
    Leaderboard leaderboard_;
    SoundOutput& sound_;
    Settings settings_;
    Random random_;
    MouseTrail mouseTrail_;
    int brightness_ = 50;
    std::unique_ptr<engine::Course> files_;
    std::vector<std::uint16_t> depth_;  // Of the last frame of the course.
    ComputerPlayer computer_;
    Match match_;
    std::optional<CourseRenderer> renderer_;
    const Palette* palette_;
};

// The holes of a complete game, in the order of the original, without the
// practice course.
std::vector<HoleInfo> fullGame(std::vector<HoleInfo> holes);

}  // namespace minigolf::game
