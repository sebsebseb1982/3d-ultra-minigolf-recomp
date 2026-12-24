#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace minigolf::game {

inline constexpr int kMaximumPlayers = 4;
inline constexpr int kMaximumHoles = 18;

// Values used by the scripts.
enum class GameMode { strokes = 0, skins = 1, time = 2 };

// Who plays; the original only has people.
enum class Skill { human = 0, beginner, amateur, professional, champion };
inline constexpr int kSkills = 5;

enum class TurnState {
    newGame = 0,
    finished = 1,
    loading = 2,
    holeEnd = 3,
    turnStart = 4,
    aiming = 5,
    rolling = 6,
    turnEnd = 7,
};

struct Player {
    bool active = false;
    bool replayed = false;  // Has taken a shot back or restarted the hole.
    int color = 0;          // 1 to 4.
    Skill skill = Skill::human;
    std::string name;
    std::uint32_t strokes = 0;
    std::uint32_t penalties = 0;
    std::uint32_t seconds = 0;
    struct Record {
        std::uint32_t strokes = 0;
        std::uint32_t rounds = 0;
    };
    // Kept between games, for each hole of the current course list.
    std::array<Record, kMaximumHoles> records{};

    std::uint32_t total() const noexcept { return strokes + penalties; }
};

// Players are numbered from 1.
struct PlayerTable {
    std::array<Player, kMaximumPlayers + 1> players;
    int count = 0;
    int current = 1;
    TurnState state = TurnState::newGame;
    GameMode mode = GameMode::strokes;
    int hole = 0;  // Index in the list of courses.

    Player& operator[](int player) { return players.at(static_cast<std::size_t>(player)); }
    const Player& operator[](int player) const {
        return players.at(static_cast<std::size_t>(player));
    }
    Player& active() { return (*this)[current]; }
    const Player& active() const { return (*this)[current]; }
};

}  // namespace minigolf::game
