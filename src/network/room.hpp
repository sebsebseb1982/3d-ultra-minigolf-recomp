#pragma once
// Port addition: the players of a network game, each on their own computer.
//
// One of them hosts the game: the others connect to that computer, which sends
// what each one does to all the others, in the same order for everybody. A
// thread takes care of it, so that a player who reads a menu does not stop the
// others. Everything can be called from any other thread.

#include "core/data_locator.hpp"
#include "network/bytes.hpp"
#include "network/socket.hpp"

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace minigolf::network {

inline constexpr std::uint16_t kUsualPort = 19970;
inline constexpr int kMostMembers = 4;
inline constexpr std::size_t kLongestName = 16;

// Who plays, and with what: the same versions are needed on both sides.
struct Identity {
    std::string name;     // Windows-1252, like all the texts of the game.
    Edition edition = Edition::english11;
    std::string version;  // Of the port.
};

struct Member {
    int id = 0;  // From 1, that of the host. Also the color of the ball.
    std::string name;
};

// What the host wants to play.
struct Plan {
    std::vector<std::string> holes;  // Names of their files.
    std::uint8_t mode = 0;           // See game::GameMode.
    std::uint8_t round = 0;          // See game::Round.
};

struct Start {
    Plan plan;
    std::uint32_t seed = 1;
    bool quickTransitions = false;
    std::string courses;  // See courseFingerprint().
    std::vector<Member> players;
};

struct Event {
    enum class Type {
        started,
        played,  // A message of the game, from a member.
        left,
    };
    Type type = Type::played;
    int member = 0;
    Bytes data;
    Start start;
};

enum class Failure {
    none,
    unreachable,     // Nobody answers at this address.
    otherVersion,    // Of the port.
    otherEdition,    // Of the files of the game.
    full,
    alreadyPlaying,
    lost,            // The host left, or the connection was cut.
};

class Room {
public:
    // Opens a room on this computer; throws NetworkError if the port is used.
    // Port 0 lets the system choose, for tests.
    static std::unique_ptr<Room> host(Identity identity, std::uint16_t port = kUsualPort);
    // Goes to that of another one, in the background: see state().
    static std::unique_ptr<Room> join(Identity identity, const HostPort& address);
    ~Room();  // Leaves it.
    Room(const Room&) = delete;
    Room& operator=(const Room&) = delete;

    enum class State { connecting, open, closed };
    State state() const;
    Failure failure() const;  // Why it is closed.
    bool hosts() const noexcept;
    int self() const;  // The number of this player.
    std::vector<Member> members() const;
    Plan plan() const;
    std::uint16_t port() const noexcept;

    // For the host.
    void setPlan(const Plan& plan);
    void start(const Start& start);  // Nobody can come in any more,
    void reopen();                   // until then.

    // Sends a message of the game to all the others.
    void play(const Bytes& message);
    // What the others did, in order. Does not wait.
    std::optional<Event> next();

private:
    class Link;
    class Host;
    class Guest;
    explicit Room(std::shared_ptr<Link> link);

    // The thread keeps it too: looking for an address cannot be interrupted.
    std::shared_ptr<Link> link_;
};

// The rooms of the local network, without their addresses being known.
class Browser {
public:
    explicit Browser(const Identity& identity, std::uint16_t port = kUsualPort);

    struct Found {
        std::string address;
        std::string host;
        int members = 0;
        bool open = false;  // This player can go in.
    };
    // To be called often: asks from time to time and reads the answers.
    const std::vector<Found>& update();

private:
    using Clock = std::chrono::steady_clock;
    struct Entry {
        Found found;
        Clock::time_point seen;
    };

    Identity identity_;
    std::uint16_t port_;
    Socket socket_;
    std::vector<Entry> entries_;
    std::vector<Found> found_;
    Clock::time_point asked_{};
};

}  // namespace minigolf::network
