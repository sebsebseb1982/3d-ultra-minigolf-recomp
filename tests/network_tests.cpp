// The connections between the players, on this computer and without the files
// of the game. tools/native/network_check.cpp plays whole games.
#include "network/frame.hpp"
#include "network/room.hpp"

#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace minigolf;
using namespace minigolf::network;
using namespace std::chrono_literals;

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Callback>
void checkRejected(Callback&& callback, const std::string& message) {
    try {
        callback();
    } catch (const ProtocolError&) {
        return;
    }
    throw std::runtime_error(message);
}

void waitUntil(const std::function<bool()>& ready, const std::string& message) {
    const auto end = std::chrono::steady_clock::now() + 5s;
    while (!ready()) {
        check(std::chrono::steady_clock::now() < end, message);
        std::this_thread::sleep_for(2ms);
    }
}

Event nextEvent(Room& room, const std::string& message) {
    std::optional<Event> event;
    waitUntil([&] { return (event = room.next()).has_value(); }, message);
    return *event;
}

Frame someFrame() {
    Frame frame;
    frame.input.mouse = {639, 12, 0.25F, 0.5F, true, false, false, true};
    frame.input.key = 0x60;
    frame.input.shift = true;
    frame.input.milliseconds = 0xfedcba98;
    frame.ticks = 24;
    frame.giveUp = true;
    frame.removed = 3;
    frame.barControl = false;
    frame.preciseAim = true;
    frame.moves = {{1, 2, 3}, {4, 5, 6}};
    frame.hidden = 0x80000001;
    frame.check = 42;
    return frame;
}

void testFrames() {
    const Frame first = someFrame();
    const Bytes bytes = encode(first);
    const Frame second = decode(bytes);
    check(encode(second) == bytes, "A frame is not the same once read");
    check(second.input.mouse.x == 639 && second.input.mouse.offsetX == 0.25F &&
              second.input.mouse.left && !second.input.mouse.right &&
              second.input.mouse.rightBefore && second.input.shift && second.input.key == 0x60 &&
              second.input.milliseconds == 0xfedcba98 && second.ticks == 24 && second.giveUp &&
              !second.undo && second.removed == 3 && !second.barControl && second.preciseAim &&
              second.moves.size() == 2 && second.moves[1].y == 5 && second.hidden == 0x80000001 &&
              second.check == 42,
          "A frame is read wrong");
    for (std::size_t size = 0; size < bytes.size(); ++size) {
        checkRejected([&] { decode(std::span(bytes).first(size)); }, "A cut frame is accepted");
    }
    Bytes longer = bytes;
    longer.push_back(0);
    checkRejected([&] { decode(longer); }, "A long frame is accepted");
    const auto rejected = [&](const std::function<void(Frame&)>& change, const char* message) {
        Frame frame = someFrame();
        change(frame);
        checkRejected([&] { decode(encode(frame)); }, message);
    };
    rejected([](Frame& frame) { frame.ticks = 200; }, "A frame lasts too long");
    rejected([](Frame& frame) { frame.removed = 5; }, "A fifth player is accepted");
    rejected([](Frame& frame) {
        frame.input.mouse.offsetX = std::numeric_limits<float>::quiet_NaN();
    }, "A pointer that is nowhere is accepted");
}

void testAddresses() {
    const auto is = [](const std::string& text, const std::string& host, int port) {
        const auto address = parseAddress(text, 7);
        return address && address->host == host && address->port == port;
    };
    check(is("192.168.1.12", "192.168.1.12", 7) && is(" host.name:80 ", "host.name", 80) &&
              is("[::1]:9", "::1", 9) && is("[::1]", "::1", 7) && is("fe80::1", "fe80::1", 7),
          "An address is read wrong");
    for (const char* text : {"", "  ", ":80", "host:", "host:0", "host:70000", "host:8x", "[::1",
                             "[::1]9", "two words"}) {
        check(!parseAddress(text, 7), std::string("A wrong address is accepted: ") + text);
    }
}

std::unique_ptr<Room> join(const Room& host, Identity identity) {
    auto room = Room::join(std::move(identity), {"127.0.0.1", host.port()});
    waitUntil([&] { return room->state() != Room::State::connecting; }, "Nobody answers");
    return room;
}

void testRoom() {
    const Identity identity{"Ann", Edition::french10, "1.2.3"};
    const auto host = Room::host(identity, 0);
    check(host->hosts() && host->self() == 1 && host->members().size() == 1, "An empty room");

    Identity other = identity;
    other.version = "1.2.4";
    check(join(*host, other)->failure() == Failure::otherVersion, "Another version comes in");
    other = identity;
    other.edition = Edition::english11;
    check(join(*host, other)->failure() == Failure::otherEdition, "Another edition comes in");

    // The names are never the same.
    const auto second = join(*host, identity);
    auto third = join(*host, {"  A very long name indeed", identity.edition, "1.2.3"});
    check(second->state() == Room::State::open && second->self() == 2 && third->self() == 3 &&
              !third->hosts(),
          "The players do not come in");
    waitUntil([&] { return second->members().size() == 3; }, "The others are not known");
    const auto members = second->members();
    check(members[0].name == "Ann" && members[1].name == "Ann 2" &&
              members[2].name.size() <= kLongestName,
          "The names are wrong");
    const auto fourth = join(*host, identity);
    check(join(*host, identity)->failure() == Failure::full, "A fifth player comes in");

    Browser browser(identity, host->port());
    waitUntil([&] { return !browser.update().empty(); }, "The room is not found");
    const auto found = browser.update().front();
    check(found.host == "Ann" && found.members == 4 && !found.open, "The room is described wrong");

    Start start;
    start.plan = {{"windmill", "rocket"}, 2, 1};
    host->setPlan(start.plan);
    waitUntil([&] { return third->plan().holes.size() == 2; }, "The courses are not known");
    start.seed = 0x89abcdef;
    start.quickTransitions = true;
    start.courses = std::string(64, 'a');
    start.players = host->members();
    host->start(start);
    for (Room* room : {second.get(), third.get(), fourth.get()}) {
        const Event event = nextEvent(*room, "The game does not start");
        check(event.type == Event::Type::started && event.start.seed == start.seed &&
                  event.start.plan.holes == start.plan.holes && event.start.plan.mode == 2 &&
                  event.start.plan.round == 1 && event.start.quickTransitions &&
                  event.start.courses == start.courses && event.start.players.size() == 4,
              "The start is read wrong");
    }
    check(join(*host, identity)->failure() == Failure::alreadyPlaying,
          "A player comes in too late");

    // Everybody gets what the others do, in order, but not what they did.
    constexpr int kMessages = 500;
    for (int index = 0; index < kMessages; ++index) {
        Writer writer;
        writer.u32(static_cast<std::uint32_t>(index));
        second->play(writer.take());
    }
    for (Room* room : {host.get(), third.get(), fourth.get()}) {
        for (int index = 0; index < kMessages; ++index) {
            const Event event = nextEvent(*room, "A message is lost");
            check(event.type == Event::Type::played && event.member == 2 &&
                      Reader(event.data).u32() == static_cast<std::uint32_t>(index),
                  "The messages are not in order");
        }
    }
    check(!second->next(), "A player gets its own messages");

    // The last messages of a player come before its departure.
    third->play({1, 2, 3});
    third.reset();
    for (Room* room : {host.get(), second.get(), fourth.get()}) {
        const Event last = nextEvent(*room, "The last message is lost");
        const Event left = nextEvent(*room, "The departure is not known");
        check(last.type == Event::Type::played && last.data == Bytes({1, 2, 3}) &&
                  left.type == Event::Type::left && left.member == 3,
              "The departure comes too early");
    }
    host->reopen();
    check(join(*host, identity)->self() == 3, "The place is not free again");
}

void testHostLeaves() {
    const Identity identity{"Ann", Edition::english11, "1"};
    auto host = Room::host(identity, 0);
    const auto guest = join(*host, identity);
    host->play({9});
    host.reset();
    check(nextEvent(*guest, "The last message of the host is lost").data == Bytes({9}),
          "Another message came");
    waitUntil([&] { return guest->state() == Room::State::closed; }, "The host is still there");
    check(guest->failure() == Failure::lost, "The reason is wrong");
}

// Whoever connects, the room stays open.
void testStrangers() {
    const Identity identity{"Ann", Edition::english11, "1"};
    const auto host = Room::host(identity, 0);
    const std::atomic<bool> stop = false;
    const std::vector<Bytes> messages = {
        {0, 0}, {0xff, 0xff, 1}, {1, 0, 99}, {5, 0, 1, 1, 2, 3, 4}, {2, 0, 6, 7}, {'G', 'E', 'T'}};
    for (Bytes message : messages) {
        const Socket socket = connectTo("127.0.0.1", host->port(), 1s, stop);
        check(socket.open() && network::send(socket, message), "A stranger cannot connect");
        std::this_thread::sleep_for(20ms);
    }
    check(host->members().size() == 1 && !host->next(), "A stranger plays");
    check(join(*host, identity)->state() == Room::State::open, "The room is closed");
}

void testNobody() {
    std::uint16_t port = 0;
    {
        const Socket socket = listenOn(0);
        port = portOf(socket);
        try {
            listenOn(port);
        } catch (const NetworkError&) {
            port = portOf(socket);
        }
    }
    const auto room = Room::join({"Ann", Edition::english11, "1"}, {"127.0.0.1", port});
    waitUntil([&] { return room->state() == Room::State::closed; }, "Someone answers");
    check(room->failure() == Failure::unreachable, "The reason is wrong");
}

}  // namespace

int main() {
    try {
        testFrames();
        testAddresses();
        testRoom();
        testHostLeaves();
        testStrangers();
        testNobody();
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Network tests passed\n";
    return 0;
}
