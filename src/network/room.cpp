#include "network/room.hpp"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

namespace minigolf::network {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// To be increased when the messages or the way to play change.
constexpr std::uint16_t kProtocol = 1;
constexpr std::uint32_t kMagic = 0x4e47334d;     // "M3GN"
constexpr std::uint32_t kQuestion = 0x3f47334d;  // "M3G?"
constexpr std::uint32_t kAnswer = 0x2147334d;    // "M3G!"

constexpr std::size_t kLongestMessage = 8192;
constexpr std::size_t kMostWaiting = 8 << 20;  // Bytes that a computer does not take.
constexpr std::size_t kMostEvents = 1 << 20;
constexpr std::size_t kMostStrangers = 8;      // Connected but not yet members.
constexpr auto kStep = 5ms;
constexpr auto kPingPeriod = 2s;
constexpr auto kPatience = 12s;                // Without any message.
constexpr auto kGreetingPatience = 5s;
constexpr auto kConnectionPatience = 6s;

// The first byte of a message.
enum Kind : std::uint8_t {
    kHello = 1,
    kWelcome,
    kRefused,
    kLobby,
    kStart,
    kPlay,
    kLeft,
    kPing,
};

// A message starts with its length.
void append(Bytes& out, const Bytes& message) {
    const auto size = static_cast<std::uint32_t>(message.size());
    out.push_back(static_cast<std::uint8_t>(size));
    out.push_back(static_cast<std::uint8_t>(size >> 8));
    out.insert(out.end(), message.begin(), message.end());
}

// The first whole message of a buffer, which loses it.
std::optional<Bytes> takeMessage(Bytes& in) {
    if (in.size() < 2) {
        return std::nullopt;
    }
    const std::size_t size = in[0] | std::size_t{in[1]} << 8;
    if (size == 0 || size > kLongestMessage) {
        throw ProtocolError("A message has a wrong length");
    }
    if (in.size() < size + 2) {
        return std::nullopt;
    }
    const auto begin = in.begin() + 2;
    Bytes message(begin, begin + static_cast<std::ptrdiff_t>(size));
    in.erase(in.begin(), begin + static_cast<std::ptrdiff_t>(size));
    return message;
}

void write(Writer& writer, const std::vector<Member>& members) {
    writer.u8(static_cast<std::uint32_t>(members.size()));
    for (const Member& member : members) {
        writer.u8(static_cast<std::uint32_t>(member.id));
        writer.text(member.name);
    }
}

std::vector<Member> readMembers(Reader& reader) {
    std::vector<Member> members(reader.u8());
    if (members.size() > static_cast<std::size_t>(kMostMembers)) {
        throw ProtocolError("There are too many players");
    }
    for (Member& member : members) {
        member.id = reader.u8();
        member.name = reader.text();
        if (member.id < 1 || member.id > kMostMembers || member.name.size() > kLongestName) {
            throw ProtocolError("A player is not valid");
        }
    }
    return members;
}

void write(Writer& writer, const Plan& plan) {
    writer.u8(plan.mode);
    writer.u8(plan.round);
    writer.u8(static_cast<std::uint32_t>(plan.holes.size()));
    for (const std::string& hole : plan.holes) {
        writer.text(hole);
    }
}

Plan readPlan(Reader& reader) {
    constexpr std::size_t kMostHoles = 18;
    constexpr int kChoices = 3;  // Of modes, and of rounds.
    Plan plan;
    plan.mode = reader.u8();
    plan.round = reader.u8();
    plan.holes.resize(reader.u8());
    if (plan.mode >= kChoices || plan.round >= kChoices || plan.holes.size() > kMostHoles) {
        throw ProtocolError("The game is not valid");
    }
    for (std::string& hole : plan.holes) {
        hole = reader.text();
    }
    return plan;
}

void write(Writer& writer, const Start& start) {
    write(writer, start.plan);
    writer.u32(start.seed);
    writer.u8(start.quickTransitions ? 1 : 0);
    writer.text(start.courses);
    write(writer, start.players);
}

Start readStart(Reader& reader) {
    Start start;
    start.plan = readPlan(reader);
    start.seed = reader.u32();
    start.quickTransitions = reader.u8() != 0;
    start.courses = reader.text();
    start.players = readMembers(reader);
    if (start.plan.holes.empty() || start.players.empty()) {
        throw ProtocolError("The game is empty");
    }
    return start;
}

std::string cleanName(const std::string& name) {
    std::string result;
    for (const char character : name) {
        if (static_cast<unsigned char>(character) >= 0x20 && result.size() < kLongestName) {
            result += character;
        }
    }
    const std::size_t end = result.find_last_not_of(' ');
    return end == std::string::npos ? "Player" : result.substr(0, end + 1);
}

// The best scores and the menus tell the players apart by their names.
std::string freeName(const std::string& wanted, const std::vector<Member>& members) {
    std::string name = cleanName(wanted);
    for (int number = 2; std::any_of(members.begin(), members.end(), [&](const Member& member) {
             return member.name == name;
         });
         ++number) {
        const std::string suffix = ' ' + std::to_string(number);
        name = cleanName(wanted).substr(0, kLongestName - suffix.size()) + suffix;
    }
    return name;
}

// One end of a connection.
struct Peer {
    Socket socket;
    int id = 0;  // 0 until the player is a member.
    Bytes in;
    Bytes out;
    Clock::time_point heard = Clock::now();
    Clock::time_point told = Clock::now();
    bool lost = false;
    bool leaving = false;  // Once everything is sent.

    void tell(const Bytes& message) {
        append(out, message);
        lost = lost || out.size() > kMostWaiting;
    }
    void read() {
        const std::size_t before = in.size();
        if (!receive(socket, in)) {
            lost = true;
        }
        if (in.size() != before) {
            heard = Clock::now();
        }
    }
    void flush() {
        const Clock::time_point now = Clock::now();
        if (out.empty() && now - told >= kPingPeriod) {
            tell({kPing});
        }
        if (!out.empty()) {
            const std::size_t before = out.size();
            if (!send(socket, out)) {
                lost = true;
            }
            if (out.size() != before) {
                told = now;
            }
        }
        lost = lost || now - heard >= (id == 0 ? Clock::duration(kGreetingPatience)
                                               : Clock::duration(kPatience)) ||
               (leaving && out.empty());
    }
};

}  // namespace

// What the thread and the game share.
class Room::Link {
public:
    explicit Link(Identity identity) : identity(std::move(identity)) {}
    virtual ~Link() = default;

    // Called by the thread until stop is true.
    virtual void run() = 0;
    virtual void sendPlay(const Bytes& message) = 0;
    virtual bool hosts() const noexcept = 0;

    // Gives a chance to the last messages, such as that of the last shot: they
    // could be lost if the connection was cut before the others read them.
    static void leave(const std::vector<Peer*>& peers) {
        std::vector<Peer*> waiting = peers;
        for (const auto end = Clock::now() + 500ms; Clock::now() < end;) {
            std::erase_if(waiting, [](Peer* peer) {
                if (!peer->leaving) {
                    if (!send(peer->socket, peer->out)) {
                        return true;
                    }
                    if (peer->out.empty()) {
                        finishSending(peer->socket);
                        peer->leaving = true;
                    }
                }
                peer->in.clear();
                return !receive(peer->socket, peer->in);
            });
            if (waiting.empty()) {
                return;
            }
            std::this_thread::sleep_for(kStep);
        }
    }

    void add(Event event) {
        if (events.size() < kMostEvents) {
            events.push_back(std::move(event));
        }
    }

    const Identity identity;
    std::atomic<bool> stop = false;
    std::thread thread;
    mutable std::mutex mutex;  // Of all that follows.
    State state = State::connecting;
    Failure failure = Failure::none;
    int self = 0;
    std::vector<Member> members;
    Plan plan;
    std::deque<Event> events;
    std::uint16_t port = 0;
};

class Room::Host final : public Room::Link {
public:
    Host(Identity given, std::uint16_t wantedPort)
        : Link(std::move(given)), listener_(listenOn(wantedPort)) {
        port = portOf(listener_);
        try {
            datagrams_ = openDatagrams(port);
        } catch (const NetworkError&) {
            // The room can still be joined with its address.
        }
        self = 1;
        state = State::open;
        members = {{1, cleanName(identity.name)}};
    }

    bool hosts() const noexcept override { return true; }

    void run() override {
        while (!stop) {
            // Only this thread changes the sockets.
            std::vector<const Socket*> sockets{&listener_};
            if (datagrams_.open()) {
                sockets.push_back(&datagrams_);
            }
            for (const Peer& peer : peers_) {
                sockets.push_back(&peer.socket);
            }
            waitForInput(sockets, kStep);
            const std::lock_guard lock(mutex);
            step();
        }
        const std::lock_guard lock(mutex);
        std::vector<Peer*> peers;
        for (Peer& peer : peers_) {
            peers.push_back(&peer);
        }
        leave(peers);
        peers_.clear();
    }

    void sendPlay(const Bytes& message) override { relay(self, message); }

    void announce() {
        Writer writer;
        writer.u8(kLobby);
        write(writer, members);
        write(writer, plan);
        tellMembers(writer.take());
    }

    void begin(const Start& start) {
        playing_ = true;
        Writer writer;
        writer.u8(kStart);
        write(writer, start);
        tellMembers(writer.take());
    }

    void reopen() {
        playing_ = false;
        announce();
    }

private:
    void step() {
        while (std::optional<Socket> socket = accept(listener_)) {
            const auto strangers = std::count_if(peers_.begin(), peers_.end(),
                                                 [](const Peer& peer) { return peer.id == 0; });
            if (static_cast<std::size_t>(strangers) < kMostStrangers) {
                peers_.emplace_back().socket = std::move(*socket);
            }
        }
        for (Peer& peer : peers_) {
            peer.read();
            // What a player sent before leaving still counts.
            try {
                while (!peer.leaving) {
                    const std::optional<Bytes> message = takeMessage(peer.in);
                    if (!message) {
                        break;
                    }
                    handle(peer, *message);
                }
            } catch (const ProtocolError&) {
                peer.lost = true;
            }
        }
        for (Peer& peer : peers_) {
            if (!peer.lost) {
                peer.flush();
            }
        }
        for (std::size_t index = 0; index < peers_.size();) {
            if (!peers_[index].lost) {
                ++index;
                continue;
            }
            const int id = peers_[index].id;
            peers_.erase(peers_.begin() + static_cast<std::ptrdiff_t>(index));
            if (id != 0) {
                forget(id);
            }
        }
        answerQuestions();
    }

    void handle(Peer& peer, const Bytes& message) {
        Reader reader(message);
        const std::uint8_t kind = reader.u8();
        if (kind == kHello && peer.id == 0) {
            greet(peer, reader);
        } else if (kind == kPlay && peer.id != 0) {
            const auto played = reader.rest();
            const Bytes data(played.begin(), played.end());
            relay(peer.id, data);
            Event event;
            event.member = peer.id;
            event.data = data;
            add(std::move(event));
        } else if (kind != kPing) {
            throw ProtocolError("A message is not expected");
        }
    }

    void greet(Peer& peer, Reader& reader) {
        if (reader.u32() != kMagic) {
            throw ProtocolError("Another program is connected");
        }
        // The rest may be different in another version.
        Failure failed = Failure::none;
        std::string name;
        if (reader.u16() != kProtocol || reader.text() != identity.version) {
            failed = Failure::otherVersion;
        } else if (reader.u8() != static_cast<std::uint8_t>(identity.edition)) {
            failed = Failure::otherEdition;
        } else if (playing_) {
            failed = Failure::alreadyPlaying;
        } else if (members.size() >= static_cast<std::size_t>(kMostMembers)) {
            failed = Failure::full;
        } else {
            name = reader.text();
            reader.finish();
        }
        Writer writer;
        if (failed != Failure::none) {
            writer.u8(kRefused);
            writer.u8(static_cast<std::uint32_t>(failed));
            peer.tell(writer.take());
            peer.leaving = true;
            return;
        }
        int id = 1;
        while (std::any_of(members.begin(), members.end(),
                           [id](const Member& member) { return member.id == id; })) {
            ++id;
        }
        peer.id = id;
        members.push_back({id, freeName(name, members)});
        std::sort(members.begin(), members.end(),
                  [](const Member& a, const Member& b) { return a.id < b.id; });
        writer.u8(kWelcome);
        writer.u8(static_cast<std::uint32_t>(id));
        peer.tell(writer.take());
        announce();
    }

    void forget(int id) {
        std::erase_if(members, [id](const Member& member) { return member.id == id; });
        Writer writer;
        writer.u8(kLeft);
        writer.u8(static_cast<std::uint32_t>(id));
        tellMembers(writer.take());
        Event event;
        event.type = Event::Type::left;
        event.member = id;
        add(std::move(event));
        announce();
    }

    void tellMembers(const Bytes& message, int except = 0) {
        for (Peer& peer : peers_) {
            if (peer.id != 0 && peer.id != except && !peer.lost) {
                peer.tell(message);
            }
        }
    }

    void relay(int from, const Bytes& message) {
        Writer writer;
        writer.u8(kPlay);
        writer.u8(static_cast<std::uint32_t>(from));
        writer.raw(message);
        tellMembers(writer.take(), from);
    }

    void answerQuestions() {
        if (!datagrams_.open()) {
            return;
        }
        for (int count = 0; count < 16; ++count) {
            const std::optional<Datagram> question = receiveDatagram(datagrams_);
            if (!question) {
                return;
            }
            try {
                Reader reader(question->bytes);
                if (reader.u32() != kQuestion) {
                    continue;
                }
            } catch (const ProtocolError&) {
                continue;
            }
            Writer writer;
            writer.u32(kAnswer);
            writer.u16(kProtocol);
            writer.text(identity.version);
            writer.u8(static_cast<std::uint32_t>(identity.edition));
            writer.text(members.front().name);
            writer.u8(static_cast<std::uint32_t>(members.size()));
            writer.u8(playing_ ? 1 : 0);
            sendDatagram(datagrams_, question->from, writer.take());
        }
    }

    Socket listener_;
    Socket datagrams_;
    std::deque<Peer> peers_;
    bool playing_ = false;
};

class Room::Guest final : public Room::Link {
public:
    Guest(Identity given, HostPort address)
        : Link(std::move(given)), address_(std::move(address)) {
        port = address_.port;
    }

    bool hosts() const noexcept override { return false; }

    void run() override {
        Socket socket;
        try {
            socket = connectTo(address_.host, address_.port, kConnectionPatience, stop);
        } catch (const NetworkError&) {
            // The same as when nobody answers.
        }
        {
            const std::lock_guard lock(mutex);
            if (!socket.open()) {
                close(Failure::unreachable);
                return;
            }
            peer_.socket = std::move(socket);
            peer_.id = 1;
            peer_.heard = peer_.told = Clock::now();
            Writer writer;
            writer.u8(kHello);
            writer.u32(kMagic);
            writer.u16(kProtocol);
            writer.text(identity.version);
            writer.u8(static_cast<std::uint32_t>(identity.edition));
            writer.text(identity.name);
            peer_.tell(writer.take());
            peer_.flush();
        }
        while (!stop) {
            waitForInput({&peer_.socket}, kStep);
            const std::lock_guard lock(mutex);
            step();
            if (state == State::closed) {
                return;
            }
        }
        const std::lock_guard lock(mutex);
        leave({&peer_});
        peer_.socket.close();
    }

    void sendPlay(const Bytes& message) override {
        if (state != State::open) {
            return;
        }
        Writer writer;
        writer.u8(kPlay);
        writer.raw(message);
        peer_.tell(writer.take());
    }

private:
    void close(Failure why) {
        state = State::closed;
        failure = why;
        peer_.socket.close();
    }

    void step() {
        peer_.read();
        try {
            while (const std::optional<Bytes> message = takeMessage(peer_.in)) {
                handle(*message);
                if (state == State::closed) {
                    return;
                }
            }
        } catch (const ProtocolError&) {
            peer_.lost = true;
        }
        if (!peer_.lost) {
            peer_.flush();
        }
        if (peer_.lost) {
            close(state == State::connecting ? Failure::unreachable : Failure::lost);
        }
    }

    void handle(const Bytes& message) {
        Reader reader(message);
        Event event;
        switch (reader.u8()) {
            case kPing: return;
            case kWelcome:
                self = reader.u8();
                return;
            case kRefused: {
                const std::uint8_t why = reader.u8();
                close(why > static_cast<std::uint8_t>(Failure::none) &&
                              why <= static_cast<std::uint8_t>(Failure::lost)
                          ? static_cast<Failure>(why)
                          : Failure::unreachable);
                return;
            }
            case kLobby:
                members = readMembers(reader);
                plan = readPlan(reader);
                reader.finish();
                // The welcome comes first.
                state = State::open;
                return;
            case kStart:
                event.type = Event::Type::started;
                event.start = readStart(reader);
                reader.finish();
                break;
            case kPlay: {
                event.member = reader.u8();
                const auto played = reader.rest();
                event.data.assign(played.begin(), played.end());
                break;
            }
            case kLeft:
                event.type = Event::Type::left;
                event.member = reader.u8();
                break;
            default: throw ProtocolError("A message is unknown");
        }
        add(std::move(event));
    }

    HostPort address_;
    Peer peer_;
};

Room::Room(std::shared_ptr<Link> link) : link_(std::move(link)) {
    link_->thread = std::thread([shared = link_] { shared->run(); });
}

std::unique_ptr<Room> Room::host(Identity identity, std::uint16_t port) {
    return std::unique_ptr<Room>(new Room(std::make_shared<Host>(std::move(identity), port)));
}

std::unique_ptr<Room> Room::join(Identity identity, const HostPort& address) {
    return std::unique_ptr<Room>(new Room(std::make_shared<Guest>(std::move(identity), address)));
}

Room::~Room() {
    link_->stop = true;
    if (state() == State::connecting) {
        link_->thread.detach();  // It may be looking for a name for a long time.
    } else {
        link_->thread.join();
    }
}

Room::State Room::state() const {
    const std::lock_guard lock(link_->mutex);
    return link_->state;
}

Failure Room::failure() const {
    const std::lock_guard lock(link_->mutex);
    return link_->failure;
}

bool Room::hosts() const noexcept { return link_->hosts(); }

int Room::self() const {
    const std::lock_guard lock(link_->mutex);
    return link_->self;
}

std::vector<Member> Room::members() const {
    const std::lock_guard lock(link_->mutex);
    return link_->members;
}

Plan Room::plan() const {
    const std::lock_guard lock(link_->mutex);
    return link_->plan;
}

std::uint16_t Room::port() const noexcept { return link_->port; }

void Room::setPlan(const Plan& plan) {
    if (auto* const host = dynamic_cast<Host*>(link_.get())) {
        const std::lock_guard lock(link_->mutex);
        host->plan = plan;
        host->announce();
    }
}

void Room::start(const Start& start) {
    if (auto* const host = dynamic_cast<Host*>(link_.get())) {
        const std::lock_guard lock(link_->mutex);
        host->begin(start);
    }
}

void Room::reopen() {
    if (auto* const host = dynamic_cast<Host*>(link_.get())) {
        const std::lock_guard lock(link_->mutex);
        host->reopen();
    }
}

void Room::play(const Bytes& message) {
    const std::lock_guard lock(link_->mutex);
    link_->sendPlay(message);
}

std::optional<Event> Room::next() {
    const std::lock_guard lock(link_->mutex);
    if (link_->events.empty()) {
        return std::nullopt;
    }
    Event event = std::move(link_->events.front());
    link_->events.pop_front();
    return event;
}

Browser::Browser(const Identity& identity, std::uint16_t port)
    : identity_(identity), port_(port) {
    try {
        socket_ = openDatagrams(0);
    } catch (const NetworkError&) {
        // An address can still be typed.
    }
}

const std::vector<Browser::Found>& Browser::update() {
    if (!socket_.open()) {
        return found_;
    }
    const Clock::time_point now = Clock::now();
    if (now - asked_ >= 1s) {
        asked_ = now;
        Writer writer;
        writer.u32(kQuestion);
        const Bytes question = writer.take();
        sendDatagram(socket_, loopback(port_), question);
        for (const LocalNetwork& network : localNetworks(port_)) {
            sendDatagram(socket_, network.broadcast, question);
        }
    }
    while (const std::optional<Datagram> answer = receiveDatagram(socket_)) {
        try {
            Reader reader(answer->bytes);
            if (reader.u32() != kAnswer) {
                continue;
            }
            Found found;
            found.address = answer->from.host();
            const bool same = reader.u16() == kProtocol && reader.text() == identity_.version &&
                              reader.u8() == static_cast<std::uint8_t>(identity_.edition);
            if (same) {
                found.host = cleanName(reader.text());
                found.members = reader.u8();
                found.open = reader.u8() == 0 && found.members < kMostMembers;
            }
            const auto known =
                std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) {
                    return entry.found.address == found.address;
                });
            if (known != entries_.end()) {
                *known = {found, now};
            } else if (entries_.size() < 32) {
                entries_.push_back({found, now});
            }
        } catch (const ProtocolError&) {
            // Another program.
        }
    }
    std::erase_if(entries_, [now](const Entry& entry) { return now - entry.seen > 4s; });
    found_.clear();
    // This computer also answers through its own address.
    const bool elsewhere = std::any_of(entries_.begin(), entries_.end(), [](const Entry& entry) {
        return entry.found.address != "127.0.0.1";
    });
    for (const Entry& entry : entries_) {
        if (!elsewhere || entry.found.address != "127.0.0.1") {
            found_.push_back(entry.found);
        }
    }
    return found_;
}

}  // namespace minigolf::network
