#include "ui/network_menus.hpp"

#include "core/translation.hpp"
#include "ui/dialog.hpp"
#include "ui/signs.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace minigolf::ui {
namespace {

constexpr Color kTextColor{33, 57, 107};
constexpr Color kNameColor{156, 0, 24};
constexpr int kTextTop = 64;
constexpr int kTextSize = 16;
constexpr int kMargin = 20;

std::string fill(std::string text, const std::string& value) {
    if (const std::size_t place = text.find("%s"); place != std::string::npos) {
        text.replace(place, 2, value);
    }
    return text;
}

// At a place of the window, whatever its sky.
void addSign(Dialog& dialog, std::uint32_t id, Lawn& lawn, const Rect& place, SignColor color,
             const std::string& text, bool star = false) {
    dialog.addPicture(id, place, lawn.sign(place, color, text, star), Control::Type::button);
}

// Shows that something is being done until ready returns true; false if the
// player does not want to wait.
bool waitFor(const Assets& assets, Host& host, const std::string& title, const std::string& text,
             const std::function<bool()>& ready) {
    enum : int { done = 100 };
    Lawn lawn(assets, title);
    lawn.write(text, kMargin, Lawn::kWidth - kMargin, kTextTop, kTextSize, kTextColor);
    Dialog dialog(assets, host, lawn.background());
    addSign(dialog, Dialog::kCancel, lawn, Lawn::kHoleSign, SignColor::red, tr("Cancel"));
    dialog.everyFrame = [&] { return ready() ? done : 0; };
    return dialog.wait() == done;
}

}  // namespace

std::string failureText(network::Failure failure) {
    using network::Failure;
    switch (failure) {
        case Failure::unreachable: return tr("No game answers at this address.");
        case Failure::otherVersion:
            return tr("All the players need the same version of this program.");
        case Failure::otherEdition:
            return tr("All the players need the same edition of the game: English or French.");
        case Failure::full: return tr("There are already four players.");
        case Failure::alreadyPlaying: return tr("This game has already started.");
        case Failure::lost: return tr("The connection with the other players is lost.");
        case Failure::none: break;
    }
    return {};
}

void tellNetworkProblem(const Assets& assets, Host& host, const std::string& text) {
    Lawn lawn(assets, tr("Network game"));
    lawn.write(text, kMargin, Lawn::kWidth - kMargin, kTextTop, kTextSize, kTextColor);
    Dialog dialog(assets, host, lawn.background());
    addSign(dialog, Dialog::kOk, lawn, Lawn::kHoleSign, SignColor::red, tr("Close"));
    while (dialog.wait() == 0) {
    }
}

NetworkChoice askNetworkGame(const Assets& assets, Host& host, std::string& name,
                             const std::vector<std::string>& names) {
    enum : int { create = 100, join, edit };
    Lawn lawn(assets, tr("Network game"));
    lawn.write(tr("Your name:"), kMargin, Lawn::kWidth - kMargin, 68, kTextSize, kTextColor);
    Dialog dialog(assets, host, lawn.background());
    Control& text = dialog.addEdit(edit, {81, 100, 376, 24});
    text.longestText = network::kLongestName;
    text.text = name;
    text.choices = names;
    addSign(dialog, create, lawn, Lawn::kLeftSign, SignColor::orange, tr("Create"), true);
    addSign(dialog, join, lawn, Lawn::kMiddleSign, SignColor::turquoise, tr("Join"));
    addSign(dialog, Dialog::kCancel, lawn, Lawn::kHoleSign, SignColor::red, tr("Back"));
    dialog.focus(edit);
    for (;;) {
        const int choice = dialog.wait();
        if (choice == Dialog::kCancel) {
            return NetworkChoice::back;
        }
        const std::string& typed = dialog[edit].text;
        const bool named = typed.find_first_not_of(' ') != std::string::npos;
        if ((choice == create || choice == join) && named) {
            name = typed;
            return choice == create ? NetworkChoice::create : NetworkChoice::join;
        }
        dialog.focus(edit);
    }
}

std::unique_ptr<network::Room> joinRoom(const Assets& assets, Host& host,
                                        const network::Identity& identity, std::string& address) {
    enum : int { join = 100, games, edit };
    constexpr int kSky = 46;
    constexpr std::size_t kLongestAddress = 60;
    network::Browser browser(identity);
    for (;;) {
        Lawn lawn(assets, tr("Join a game"), kSky);
        lawn.write(tr("Games on this network:"), 40, Lawn::kWidth - 40, 54, 14, kTextColor);
        lawn.write(tr("or the address of another one:"), 40, Lawn::kWidth - 40, 139, 14,
                   kTextColor);
        Dialog dialog(assets, host, lawn.background());
        dialog.addList(games, {81, 74, 376, 64}).value = -1;
        Control& typed = dialog.addEdit(edit, {81, 160, 376, 24});
        typed.longestText = kLongestAddress;
        typed.text = address;
        addSign(dialog, join, lawn, lawn.moved(Lawn::kFirstOfTwo), SignColor::orange, tr("Join"),
                true);
        addSign(dialog, Dialog::kCancel, lawn, lawn.moved(Lawn::kHoleSign), SignColor::red,
                tr("Back"));
        dialog.focus(join);
        std::vector<network::Browser::Found> found;
        dialog.everyFrame = [&] {
            found = browser.update();
            Control& list = dialog[games];
            list.choices.clear();
            list.value = -1;
            for (const auto& game : found) {
                if (game.address == dialog[edit].text) {
                    list.value = static_cast<int>(list.choices.size());
                }
                std::string line = game.host.empty()
                                       ? tr("Other version of the game")
                                       : game.host + "  -  " + std::to_string(game.members) +
                                             " / " + std::to_string(network::kMostMembers);
                if (!game.host.empty() && !game.open) {
                    line += "  (" + tr("not open") + ')';
                }
                list.choices.push_back(line + "  -  " + game.address);
            }
            if (found.empty()) {
                list.choices.push_back(tr("Looking..."));
            }
            return 0;
        };
        std::optional<network::HostPort> target;
        while (!target) {
            const int choice = dialog.wait();
            if (choice == Dialog::kCancel) {
                return nullptr;
            }
            std::string& text = dialog[edit].text;
            const auto line = static_cast<std::size_t>(dialog[games].value);
            const bool fromList = choice == games || (choice == Dialog::kOk && line < found.size());
            if (fromList && line < found.size()) {
                text = found[line].address;
                dialog[edit].replaceText = true;
            }
            if (choice != join && choice != Dialog::kOk) {
                continue;
            }
            // The only game of the network does not need to be chosen.
            if (text.empty() && found.size() == 1) {
                text = found.front().address;
            }
            target = network::parseAddress(text, network::kUsualPort);
            if (!target) {
                dialog.focus(edit);
                dialog[edit].replaceText = true;
            }
        }
        address = dialog[edit].text;
        std::unique_ptr<network::Room> room = network::Room::join(identity, *target);
        const bool answered =
            waitFor(assets, host, tr("Join a game"), fill(tr("Connecting to %s..."), address),
                    [&] { return room->state() != network::Room::State::connecting; });
        if (answered && room->state() == network::Room::State::open) {
            return room;
        }
        if (answered) {
            tellNetworkProblem(assets, host, failureText(room->failure()));
        }
    }
}

LobbyResult showLobby(const Assets& assets, Host& host, network::Room& room,
                      const std::function<std::string(const network::Plan&)>& describe) {
    enum : int { start = 100, courses, started, closed, plan = 200, help, firstBall = 210,
                 firstName = 220 };
    using Choice = LobbyResult::Choice;
    constexpr int kSky = 24;
    constexpr int kGrass = 62;
    constexpr int kSignRow = 256;
    constexpr int kSpacing = 83;  // Between the balls of the window of the names.
    constexpr int kFirstLeft = 82;
    constexpr int kPlayers = network::kMostMembers;
    const bool hosts = room.hosts();
    Lawn lawn(assets, tr("Network game"), kSky, kGrass);
    if (hosts) {
        // The first one is usually that of the local network.
        std::string address;
        for (const network::LocalNetwork& network : network::localNetworks(room.port())) {
            address += (address.empty() ? "" : ' ' + tr("or") + ' ') + network.address;
            if (address.size() > 24) {
                break;
            }
        }
        if (room.port() != network::kUsualPort) {
            address += ':' + std::to_string(room.port());
        }
        lawn.write(address.empty() ? tr("This computer is not on a network.")
                                   : fill(tr("Address of this game: %s"), address),
                   kMargin, Lawn::kWidth - kMargin, 78, 14, kTextColor);
    }
    Dialog dialog(assets, host, lawn.background());
    const Rect planArea{kMargin, 56, Lawn::kWidth - 2 * kMargin, 22};
    const Rect helpArea{kMargin, 100, Lawn::kWidth - 2 * kMargin, 20};
    IndexedImage planText = lawn.line(planArea, "", kTextSize, kNameColor);
    IndexedImage helpText = lawn.line(helpArea, "", 14, kTextColor);
    dialog.addPicture(plan, planArea, planText, Control::Type::image);
    dialog.addPicture(help, helpArea, helpText, Control::Type::image);
    std::array<IndexedImage, kPlayers> balls;
    std::array<IndexedImage, kPlayers> names;
    const auto ballArea = [&](int index) {
        return lawn.moved({kFirstLeft + index * kSpacing, Lawn::kBallTop, Lawn::kBallSide,
                           Lawn::kBallSide});
    };
    const auto nameArea = [&](int index) {
        return lawn.moved({kFirstLeft + index * kSpacing - 1, 122, kSpacing - 1, 20});
    };
    for (int index = 0; index < kPlayers; ++index) {
        const auto place = static_cast<std::size_t>(index);
        balls[place] = lawn.ball(kFirstLeft + index * kSpacing, index + 1);
        dialog.addPicture(static_cast<std::uint32_t>(firstBall + index), ballArea(index),
                          balls[place], Control::Type::image);
        names[place] = lawn.line(nameArea(index), "", 14, kNameColor);
        dialog.addPicture(static_cast<std::uint32_t>(firstName + index), nameArea(index),
                          names[place], Control::Type::image);
    }
    if (hosts) {
        addSign(dialog, start, lawn, {77, kSignRow, 124, 68}, SignColor::orange, tr("Start"),
                true);
        addSign(dialog, courses, lawn, {250, kSignRow, 124, 68}, SignColor::turquoise,
                tr("Courses"));
    }
    addSign(dialog, Dialog::kCancel, lawn, lawn.moved(Lawn::kHoleSign), SignColor::red,
            tr("Leave"));

    LobbyResult result;
    std::array<std::string, kPlayers> shownNames;
    std::string shownPlan;
    std::string shownHelp;
    dialog.everyFrame = [&]() -> int {
        const auto show = [&](IndexedImage& image, std::string& shown, const std::string& text,
                              const Rect& area, int size, const Color& color) {
            if (shown != text) {
                shown = text;
                image = lawn.line(area, text, size, color);
            }
        };
        const std::vector<network::Member> members = room.members();
        for (int index = 0; index < kPlayers; ++index) {
            const auto member =
                std::find_if(members.begin(), members.end(), [index](const network::Member& one) {
                    return one.id == index + 1;
                });
            const bool there = member != members.end();
            dialog[static_cast<std::uint32_t>(firstBall + index)].visible = there;
            const auto place = static_cast<std::size_t>(index);
            show(names[place], shownNames[place], there ? member->name : "", nameArea(index), 14,
                 kNameColor);
        }
        show(planText, shownPlan, describe(room.plan()), planArea, kTextSize, kNameColor);
        const bool enough = members.size() > 1;
        if (hosts) {
            dialog[start].enabled = enough;
            show(helpText, shownHelp, enough ? "" : tr("Waiting for the other players..."),
                 helpArea, 14, kTextColor);
        } else {
            const std::string name = members.empty() ? "" : members.front().name;
            show(helpText, shownHelp, fill(tr("%s will start the game."), name), helpArea, 14,
                 kTextColor);
        }
        // What is left of an earlier game does not matter any more.
        while (std::optional<network::Event> event = room.next()) {
            if (event->type == network::Event::Type::started) {
                result.started = std::move(event->start);
                return started;
            }
        }
        return room.state() == network::Room::State::closed ? closed : 0;
    };
    for (;;) {
        switch (dialog.wait()) {
            case start: result.choice = Choice::start; return result;
            case courses: result.choice = Choice::courses; return result;
            case started: result.choice = Choice::start; return result;
            case closed: result.choice = Choice::closed; return result;
            case Dialog::kCancel: result.choice = Choice::leave; return result;
            default: break;
        }
    }
}

}  // namespace minigolf::ui
