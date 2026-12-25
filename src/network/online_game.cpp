#include "network/online_game.hpp"

#include "core/data_locator.hpp"
#include "core/rbx.hpp"
#include "core/sha256.hpp"
#include "engine/course.hpp"
#include "engine/resource.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace minigolf::network {
namespace {

constexpr std::uint32_t kDelay = 90;          // Milliseconds kept waiting.
constexpr std::uint32_t kLongestFrame = 100;  // A pause is not made again.
constexpr std::size_t kLate = 25;             // Frames: then it goes faster,
constexpr std::size_t kVeryLate = 150;        // and as fast as it can.
constexpr int kMostFrames = 60;               // Between two pictures.

class Hash {  // FNV-1a.
public:
    void add(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            hash_ = (hash_ ^ (value >> shift & 0xff)) * 16777619U;
        }
    }
    void add(float value) { add(std::bit_cast<std::uint32_t>(value)); }
    void add(const game::Vec3& value) {
        add(value.x);
        add(value.y);
        add(value.z);
    }
    std::uint32_t value() const noexcept { return hash_; }

private:
    std::uint32_t hash_ = 2166136261U;
};

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return text;
}

}  // namespace

std::string courseFingerprint(const std::filesystem::path& gameDirectory,
                              const std::vector<std::string>& holes) {
    const auto shared = engine::openGameResources(gameDirectory);
    const DataDirectory files(gameDirectory);
    Sha256 hash;
    const auto add = [&hash](const std::vector<std::uint8_t>& data) {
        const auto size = std::to_string(data.size()) + ' ';
        hash.update(size.data(), size.size());
        hash.update(data.data(), data.size());
    };
    add(shared->read("P0.MOD"));  // The length of the putter.
    for (const std::string& hole : holes) {
        const RbxArchive archive(files.require("Data\\" + hole + ".RBX"));
        for (const char* const extension : {".CS", ".MOD"}) {
            // Like engine::Course::read().
            try {
                add(shared->read(hole + extension));
            } catch (const engine::MissingResourceError&) {
                const RbxEntry* const entry = archive.findEntry(hole + extension);
                add(entry != nullptr ? archive.readEntry(*entry) : std::vector<std::uint8_t>{});
            }
        }
        // The scripts wait for the end of the sounds: their sizes are enough.
        std::vector<std::string> sizes;
        for (const RbxEntry& entry : archive.entries()) {
            sizes.push_back(lower(entry.name) + ' ' + std::to_string(entry.size) + '\n');
        }
        std::sort(sizes.begin(), sizes.end());
        for (const std::string& size : sizes) {
            hash.update(size.data(), size.size());
        }
    }
    return hash.finishHex();
}

OnlineGame::OnlineGame(game::Session& session, Room& room, const Start& start)
    : session_(session), room_(room), players_(start.players), self_(room.self()) {
    match().setQuickTransitions(start.quickTransitions);
}

OnlineGame::~OnlineGame() {
    if (match().course() != nullptr) {
        match().course()->setSceneLog(nullptr);
    }
}

int OnlineGame::memberOf(int player) const {
    const auto index = static_cast<std::size_t>(player - 1);
    return index < players_.size() ? players_[index].id : 0;
}

bool OnlineGame::present(int member) const {
    return std::find(gone_.begin(), gone_.end(), member) == gone_.end();
}

int OnlineGame::leader() const {
    constexpr int kHost = 1;
    const int member = memberOf(match().players().current);
    return member != 0 && present(member) ? member : kHost;
}

bool OnlineGame::mine() const {
    return memberOf(match().players().current) == self_ && problem_ == Problem::none;
}

const std::string& OnlineGame::playerName() const { return match().players().active().name; }

void OnlineGame::addMove(int x, int y, std::uint32_t milliseconds) {
    if (mine() && session_.mouseTrail().enabled()) {
        moves_.push_back({x, y, milliseconds});
    }
}

std::string OnlineGame::takeDeparture() {
    if (departures_.empty()) {
        return {};
    }
    std::string name = std::move(departures_.front());
    departures_.erase(departures_.begin());
    return name;
}

// A player leaves between two shots, or two courses: the balls are still.
bool OnlineGame::canRemove() const {
    return match().course() == nullptr
               ? match().stage() != game::Match::Stage::finished
               : match().players().state == game::TurnState::aiming;
}

int OnlineGame::playerToRemove() const {
    if (!canRemove()) {
        return 0;
    }
    int count = 0;
    int removed = 0;
    for (int player = 1; player <= match().players().count; ++player) {
        if (match().players()[player].active) {
            ++count;
            removed = present(memberOf(player)) ? removed : player;
        }
    }
    return count > 1 ? removed : 0;
}

void OnlineGame::update(const game::Input& input, int ticks, bool menuUsed) {
    if (problem_ != Problem::none) {
        return;
    }
    const std::uint32_t now = input.milliseconds;
    receive(now);
    if (leader() == self_) {
        // The frames of the others are all played: their last one gave the turn.
        if (!waiting_.empty()) {
            problem_ = Problem::different;
            return;
        }
        lead(input, ticks, menuUsed);
        heard_ = now;
    } else {
        undo_ = giveUp_ = false;
        moves_.clear();
        follow(now);
    }
    lastUpdate_ = now;
    if (problem_ == Problem::none && room_.state() == Room::State::closed &&
        waiting_.empty() && match().stage() != game::Match::Stage::finished) {
        problem_ = Problem::lost;
    }
}

void OnlineGame::receive(std::uint32_t now) {
    while (const std::optional<Event> event = room_.next()) {
        switch (event->type) {
            case Event::Type::played:
                try {
                    if (waiting_.empty()) {
                        firstWaiting_ = now;
                    }
                    waiting_.push_back({event->member, false, decode(event->data)});
                    heard_ = now;
                } catch (const ProtocolError&) {
                    problem_ = Problem::different;
                }
                break;
            case Event::Type::left: waiting_.push_back({event->member, true, {}}); break;
            case Event::Type::started: break;  // Not before this game ends.
        }
    }
    takeDepartures();
}

void OnlineGame::takeDepartures() {
    while (!waiting_.empty() && waiting_.front().left) {
        for (const Member& player : players_) {
            if (player.id == waiting_.front().member) {
                gone_.push_back(player.id);
                departures_.push_back(player.name);
            }
        }
        waiting_.pop_front();
    }
}

void OnlineGame::lead(const game::Input& input, int ticks, bool menuUsed) {
    Frame frame;
    frame.removed = playerToRemove();
    frame.ticks = std::min(ticks, game::SceneLog::kMost);
    frame.input.milliseconds = input.milliseconds;
    if (mine()) {
        frame.input = input;
        frame.menuUsed = menuUsed;
        frame.undo = std::exchange(undo_, false);
        frame.giveUp = std::exchange(giveUp_, false);
        frame.moves = std::move(moves_);
        const auto& own = settings_.players[kOwnSettings];
        frame.barControl = own.barControl;
        frame.powerBar = own.powerBar;
        frame.aimLine = own.aimLine;
    }
    frame.preciseAim = settings_.preciseAim;
    frame.targeting = settings_.targeting != 0;
    moves_.clear();
    // What is played is what the others will read.
    frame = decode(encode(frame));
    frame.check = play(frame, false);
    room_.play(encode(frame));
}

void OnlineGame::follow(std::uint32_t now) {
    const auto elapsed =
        static_cast<std::int64_t>(std::min(now - lastUpdate_, kLongestFrame));
    if (waiting_.empty()) {
        buffering_ = true;
        credit_ = 0;
        return;
    }
    if (buffering_) {
        if (now - firstWaiting_ < kDelay) {
            return;
        }
        buffering_ = false;
        credit_ = 0;
    }
    credit_ += waiting_.size() > kLate ? 2 * elapsed : elapsed;
    for (int count = 0; count < kMostFrames && !waiting_.empty(); ++count) {
        // The one who leads may have changed, or left.
        const int expected = leader();
        Waiting& next = waiting_.front();
        if (next.member != expected) {
            problem_ = Problem::different;
            return;
        }
        const std::uint32_t date = next.frame.input.milliseconds;
        const auto cost = expected == lastLeader_
                              ? static_cast<std::int64_t>(std::min(date - lastFrame_,
                                                                   kLongestFrame))
                              : 0;
        if (waiting_.size() > kVeryLate) {
            credit_ = 0;
        } else if (cost > credit_) {
            return;
        } else {
            credit_ -= cost;
        }
        lastLeader_ = expected;
        lastFrame_ = date;
        Frame frame = std::move(next.frame);
        waiting_.pop_front();
        if (play(frame, true) != frame.check) {
            problem_ = Problem::different;
            return;
        }
        takeDepartures();
        if (match().stage() == game::Match::Stage::finished) {
            return;
        }
    }
}

std::uint32_t OnlineGame::play(Frame& frame, bool replayed) {
    // What only changes the picture stays that of this computer.
    game::Settings settings = settings_;
    settings.sameSounds = true;
    settings.freeHeldBalls = true;
    settings.targeting = frame.targeting ? 1 : 0;
    settings.preciseAim = frame.preciseAim;
    settings.players.fill({frame.powerBar, frame.barControl, frame.aimLine});
    session_.settings() = settings;

    game::SceneLog log;
    log.replayed = replayed;
    log.hidden = frame.hidden;
    if (game::Simulation* const course = match().course()) {
        course->setSceneLog(&log);
        if (course->putter().realPutting == frame.barControl &&
            match().players().state == game::TurnState::aiming) {
            course->setRealPutting(!frame.barControl);
        }
    }
    if (frame.removed != 0 && canRemove() && match().players()[frame.removed].active) {
        session_.mouseTrail().disable();
        if (match().course() != nullptr) {
            match().course()->ball(frame.removed).flags |= game::Ball::kHidden;
        }
        match().removePlayer(frame.removed);
    }
    if (frame.undo) {
        match().undoShot();
    }
    if (frame.giveUp) {
        match().giveUp();
    }
    for (const Frame::Move& move : frame.moves) {
        session_.mouseTrail().add(move.x, move.y, move.milliseconds);
    }
    session_.update(frame.input, frame.ticks, frame.menuUsed);
    if (match().course() != nullptr) {
        match().course()->setSceneLog(nullptr);
    }
    if (!replayed) {
        frame.hidden = log.hidden;
    }
    return check();
}

std::uint32_t OnlineGame::check() const {
    Hash hash;
    const game::PlayerTable& players = match().players();
    hash.add(static_cast<std::uint32_t>(match().stage()));
    hash.add(static_cast<std::uint32_t>(players.state));
    hash.add(static_cast<std::uint32_t>(players.current));
    hash.add(static_cast<std::uint32_t>(players.hole));
    for (int number = 1; number <= players.count; ++number) {
        const game::Player& player = players[number];
        hash.add(player.active ? 1U : 0U);
        hash.add(player.strokes);
        hash.add(player.penalties);
        hash.add(player.seconds);
    }
    const game::Simulation* const course = match().course();
    if (course == nullptr) {
        return hash.value();
    }
    hash.add(course->ticks());
    hash.add(course->camera());
    hash.add(course->flags());
    for (int number = 1; number <= players.count; ++number) {
        const game::Ball& ball = course->ball(number);
        hash.add(ball.flags);
        hash.add(ball.position);
        hash.add(ball.velocity);
    }
    const game::Putter& putter = course->putter();
    hash.add(static_cast<std::uint32_t>(putter.phase));
    hash.add(static_cast<std::uint32_t>(putter.mode));
    hash.add(putter.power);
    hash.add(putter.mouseX);
    hash.add(putter.mouseY);
    for (const game::CourseObject& object : course->data().objects) {
        hash.add(object.flags);
        hash.add(object.state);
        hash.add(object.offset);
    }
    for (const game::CourseAnimation& animation : course->data().animations) {
        hash.add(animation.flags);
        hash.add(animation.frame);
        hash.add(animation.nextTick);
    }
    for (const std::int32_t variable : course->data().variables) {
        hash.add(static_cast<std::uint32_t>(variable));
    }
    return hash.value();
}

}  // namespace minigolf::network
