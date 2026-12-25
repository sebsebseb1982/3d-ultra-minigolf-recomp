#pragma once
// Port addition: the windows of the network games. The English files have some
// of the original, for services that are gone; these exist in every language.

#include "network/room.hpp"
#include "ui/assets.hpp"
#include "ui/host.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace minigolf::ui {

enum class NetworkChoice { create, join, back };
// Asks the name of the player, whose usual ones are given, then what to do.
NetworkChoice askNetworkGame(const Assets& assets, Host& host, std::string& name,
                             const std::vector<std::string>& names);

// Shows the games of the local network, or goes to a typed address, which is
// kept. No room if the player goes back.
std::unique_ptr<network::Room> joinRoom(const Assets& assets, Host& host,
                                        const network::Identity& identity, std::string& address);

// The players around the tee before a game.
struct LobbyResult {
    enum class Choice { start, courses, leave, closed };
    Choice choice = Choice::leave;
    std::optional<network::Start> started;  // By the host, on the other computers.
};
LobbyResult showLobby(const Assets& assets, Host& host, network::Room& room,
                      const std::function<std::string(const network::Plan&)>& describe);

// Why a room is closed.
std::string failureText(network::Failure failure);
void tellNetworkProblem(const Assets& assets, Host& host, const std::string& text);

}  // namespace minigolf::ui
