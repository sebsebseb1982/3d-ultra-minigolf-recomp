#pragma once

#include "game/simulation.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace minigolf::game {

// A record of HOLE.INF.
struct HoleInfo {
    std::string file;   // Name of the course files, without extension.
    std::string title;
    std::uint32_t par = 0;
    std::uint32_t parSeconds = 0;
    // Place in the game's own order, from 1 (FUN_00428370).
    int number = 0;
    bool practice = false;  // Not part of the 18 courses.
};

std::vector<HoleInfo> parseHoleList(std::span<const std::uint8_t> holeInf);

// A game: its players, the courses they play in turn and the leaderboard
// shown before each course.
class Match {
public:
    // Loads a course for the given players; throws if that fails.
    using Loader = std::function<std::unique_ptr<Simulation>(const HoleInfo&, PlayerTable&)>;

    struct Entrant {
        std::string name;
        int color;  // 1 to 4.
        Skill skill = Skill::human;
    };

    // What the frame shows. The steps between two courses are those of
    // FUN_00426f70 and FUN_004274c0.
    enum class Stage {
        fadeIn,       // The waiting music starts over the last frame.
        leaderboard,  // Waits for a click.
        fadeOut,
        course,
        finished,
    };

    Match(std::vector<HoleInfo> holes, const std::vector<Entrant>& entrants, GameMode mode,
          SoundOutput& sound, Loader loader);

    // Advances by one frame during which the given number of ticks elapsed.
    void update(const Input& input, int ticks, bool menuUsed = false);

    Stage stage() const noexcept { return stage_; }
    // The course being played, if any.
    Simulation* course() noexcept { return course_.get(); }
    const Simulation* course() const noexcept { return course_.get(); }
    const PlayerTable& players() const noexcept { return players_; }
    PlayerTable& players() noexcept { return players_; }
    const std::vector<HoleInfo>& holes() const noexcept { return holes_; }
    const HoleInfo& hole() const { return holes_[static_cast<std::size_t>(players_.hole)]; }
    // Par of a course, in strokes or in seconds.
    std::uint32_t par(std::size_t hole) const;
    // The leaderboard first shows the progress of the loading, from 0 to 1,
    // then an invitation to click whose pictures are numbered from 0; -1 when
    // it blinks.
    float loadingProgress() const noexcept;
    int promptPicture() const noexcept { return prompt_; }

    // Result of a player: strokes, seconds or skins according to the mode.
    std::uint32_t score(int player, std::size_t hole) const;
    std::uint32_t totalScore(int player) const;
    // Strokes and penalties, whatever the mode.
    std::uint32_t strokes(int player, std::size_t hole) const;

    void restartHole();       // FUN_0040d250
    void giveUp();            // FUN_0040d6d0
    void undoShot();          // FUN_0040cdd0
    void removePlayer(int player);  // FUN_0040cfc0
    // For practice, which only stops on request.
    void setPractice(bool practice) noexcept { practice_ = practice; }
    // Shortens what is shown between two courses (port addition).
    void setQuickTransitions(bool quick) noexcept { transition_ = quick ? kQuick : kUsual; }

private:
    void unloadCourse();
    void loadHole();
    void showLeaderboard();
    void updateTransition(const Input& input);
    void updatePlayers();
    void beginTurn();
    void endTurn();
    void selectPlayer(int player);
    void nextPlayer();
    int choosePlayer(int after) const;
    bool playsBefore(int player, int other) const;
    bool canPlay(int player) const;
    bool turnOver() const;
    void endHole();
    void nextHole();
    void resetHoleScores();
    void tickTime();

    // Durations of the steps between two courses, in frames.
    struct Transition {
        int fadeIn;
        int loading;
        int fadeOut;
    };
    static constexpr Transition kUsual{100, 120, 200};
    static constexpr Transition kQuick{12, 20, 24};

    std::vector<HoleInfo> holes_;
    PlayerTable players_;
    Transition transition_ = kUsual;
    SoundOutput& sound_;
    Loader loader_;
    std::unique_ptr<Simulation> course_;
    Stage stage_ = Stage::fadeIn;
    bool practice_ = false;
    int fade_ = 0;
    int loading_ = 0;
    int prompt_ = -1;
    int promptStep_ = 0;
    std::uint32_t promptTime_ = 0;
    std::uint32_t ticks_ = 0;
    std::uint32_t secondStart_ = 0;
    std::uint32_t secondLength_ = 0;
    std::uint32_t holeEnd_ = 0;
    std::uint32_t skinsCarried_ = 0;
    // By player, then by hole.
    using Scores = std::array<std::array<std::uint32_t, kMaximumHoles>, kMaximumPlayers + 1>;
    Scores scores_{};
    Scores strokes_{};
};

}  // namespace minigolf::game
