#pragma once
// Port addition: a game whose players are on several computers.
//
// Every computer plays the whole game. That of the player who plays sends each
// of its frames, and the others play the same ones a little later: they show
// the putter, the balls and the course exactly like the first one. Since the
// rules say who plays next, the computers agree without asking.

#include "game/session.hpp"
#include "network/frame.hpp"
#include "network/room.hpp"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace minigolf::network {

// The same for two computers whose files give the same game.
std::string courseFingerprint(const std::filesystem::path& gameDirectory,
                              const std::vector<std::string>& holes);

class OnlineGame {
public:
    // The players of the session are those of the start, in the same order.
    OnlineGame(game::Session& session, Room& room, const Start& start);
    ~OnlineGame();
    OnlineGame(const OnlineGame&) = delete;
    OnlineGame& operator=(const OnlineGame&) = delete;

    // It is the turn of the player of this computer.
    bool mine() const;
    // The one that the others wait for.
    const std::string& playerName() const;

    // The settings of this computer. Those of its player are the first ones,
    // whatever the number of that player in the game.
    static constexpr int kOwnSettings = 1;
    void setSettings(const game::Settings& settings) { settings_ = settings; }
    // Done at the next frame, if it is still the turn of this player.
    void undoShot() { undo_ = mine(); }
    void giveUp() { giveUp_ = mine(); }
    // A move of the mouse, before the frame that it belongs to.
    void addMove(int x, int y, std::uint32_t milliseconds);

    // Plays a frame of this computer, or those that came from another one.
    void update(const game::Input& input, int ticks, bool menuUsed);

    enum class Problem {
        none,
        lost,       // See Room::failure().
        different,  // The computers do not agree any more.
    };
    Problem problem() const noexcept { return problem_; }
    // Who left since the last call, or an empty text.
    std::string takeDeparture();
    // How long the player of another computer has done nothing.
    std::uint32_t silence(std::uint32_t now) const noexcept { return now - heard_; }

private:
    struct Waiting {
        int member = 0;
        bool left = false;  // Instead of a frame, after the last one.
        Frame frame;
    };

    game::Match& match() { return session_.match(); }
    const game::Match& match() const { return session_.match(); }
    int memberOf(int player) const;
    bool present(int member) const;
    // The member whose computer sends the frames.
    int leader() const;
    void receive(std::uint32_t now);
    // Those of the next events that tell that someone left.
    void takeDepartures();
    void lead(const game::Input& input, int ticks, bool menuUsed);
    void follow(std::uint32_t now);
    int playerToRemove() const;
    bool canRemove() const;
    // Returns what Frame::check has to be.
    std::uint32_t play(Frame& frame, bool replayed);
    std::uint32_t check() const;

    game::Session& session_;
    Room& room_;
    std::vector<Member> players_;  // The first one is the player number 1.
    int self_;
    std::vector<int> gone_;        // Members who left.
    std::vector<std::string> departures_;
    game::Settings settings_;
    Problem problem_ = Problem::none;
    bool undo_ = false;
    bool giveUp_ = false;
    std::vector<Frame::Move> moves_;

    // Frames of the others, played at the speed at which they were made. A few
    // are kept waiting, because they do not arrive regularly.
    std::deque<Waiting> waiting_;
    bool buffering_ = true;
    std::uint32_t firstWaiting_ = 0;  // When the first one arrived.
    std::uint32_t lastUpdate_ = 0;
    std::uint32_t heard_ = 0;
    std::uint32_t lastFrame_ = 0;     // Of the clock of its computer.
    int lastLeader_ = 0;
    std::int64_t credit_ = 0;         // Milliseconds that can be played.
};

}  // namespace minigolf::network
