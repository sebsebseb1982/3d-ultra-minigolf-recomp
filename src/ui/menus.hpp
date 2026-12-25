#pragma once

#include "game/configuration.hpp"
#include "game/enhancements.hpp"
#include "game/extra_courses.hpp"
#include "game/match.hpp"
#include "game/records.hpp"
#include "ui/assets.hpp"
#include "ui/dialog.hpp"
#include "ui/host.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace minigolf::ui {

// What the player asked to play.
struct GameRequest {
    std::vector<game::HoleInfo> holes;
    std::vector<game::Match::Entrant> players;
    game::GameMode mode = game::GameMode::strokes;
    game::Round round = game::Round::whole;
    bool ranked = false;    // Can enter the best scores.
    bool practice = false;
};

// The dialogs of the game and the way they follow each other (FUN_0042b0b0).
// They only return once the player has chosen.
class Menus {
public:
    enum class Screen {
        main, newGame, holes, moreHoles, signIn, preferences, records,
        game,  // Everything is known.
        exit
    };

    // What the port adds to them.
    struct Port {
        const game::Enhancements& enhancements;
        std::function<std::string()> notice;  // Of an update; empty if there is none.
        // Gets what is shown, to put its window over it.
        std::function<void(const Canvas& shown)> showUpdate;
        std::function<void()> showEnhancements;
    };

    Menus(const Assets& assets, Host& host, game::Configuration& configuration,
          std::filesystem::path userDirectory, Port port);

    // Goes through the menus until a game starts; nothing if the player quits.
    std::optional<GameRequest> chooseGame(Screen first);

    // During a game.
    enum class Action { resume, mainMenu, restart, otherHole, giveUp };
    Action showOptions(const game::Match& match, bool practice);
    void showScorecard(const game::Match& match, const GameRequest& request);
    bool confirmExit(const Canvas& backdrop);
    bool confirmPractice();  // To go on after the last course.

    enum class Next { sameGame, mainMenu, records };
    Next showResults(const game::Match& match, const GameRequest& request);

private:
    Screen showMain();
    Screen showNewGame();
    Screen showHoles();
    Screen showMoreHoles();
    std::optional<Screen> showSignIn();  // Nothing once the players are known.
    int askPlayerCount();
    bool askPlayer(std::size_t player);
    void translateTitles();
    // Nothing once the language has changed: its pictures have to be loaded.
    std::optional<Screen> showPreferences(const game::Configuration& before);
    Screen showRecords();
    bool confirm(std::uint32_t id, const Dialog* below, const Canvas* backdrop = nullptr);
    void saveConfiguration() const;
    std::filesystem::path recordsPath() const;

    const Assets& assets_;
    Host& host_;
    game::Configuration& configuration_;
    std::filesystem::path userDirectory_;
    Port port_;
    std::vector<game::HoleInfo> holes_;
    game::Records records_;
    GameRequest request_;
    game::GameMode recordsMode_ = game::GameMode::strokes;
    game::Round recordsRound_ = game::Round::whole;
};

}  // namespace minigolf::ui
