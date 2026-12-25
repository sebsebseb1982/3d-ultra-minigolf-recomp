#include "game/match.hpp"

#include "game/byte_reader.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace minigolf::game {
namespace {

constexpr std::size_t kHoleRecordSize = 0x34;
constexpr std::size_t kFileSize = 0x0c;
constexpr std::size_t kTitleSize = 0x20;
constexpr std::uint32_t kStrokesOnGivingUp = 16;
constexpr std::uint32_t kSecondsOnGivingUp = 99;
constexpr std::uint32_t kHoleEndDuration = 120;  // Ticks.
constexpr int kFullVolume = 100;
constexpr int kWaitingMusic = 0x2b;
constexpr int kLeaderboardSound = 10;
constexpr int kPromptFrames = 0x13;       // Frames of its first appearance.
constexpr std::uint32_t kPromptDelay = 100;      // Milliseconds.
constexpr std::uint32_t kPromptBlinkDelay = 500;
constexpr std::uint32_t kTeeCamera = 2;

// The table at 0x459870.
constexpr std::array<std::string_view, 18> kCourseOrder = {
    "windmill", "rocket", "litehous", "neptunes", "sawmill", "fairylnd",
    "bigshoe", "fort", "lostmine", "hauntedh", "volcano", "jungle",
    "mooncrat", "bugs", "snowman", "dinosaur", "moonbase", "wackytim"};

bool sameName(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

}  // namespace

std::vector<HoleInfo> parseHoleList(std::span<const std::uint8_t> holeInf) {
    if (holeInf.empty() || holeInf.size() % kHoleRecordSize != 0) {
        throw std::runtime_error("Unexpected HOLE.INF size");
    }
    const ByteReader reader(holeInf);
    const auto text = [&](std::size_t offset, std::size_t size) {
        const auto field = holeInf.subspan(offset, size);
        return std::string(field.begin(), std::find(field.begin(), field.end(), 0));
    };
    std::vector<HoleInfo> holes;
    for (std::size_t offset = 0; offset < holeInf.size(); offset += kHoleRecordSize) {
        const std::string file = text(offset, kFileSize);
        const auto place = std::find_if(kCourseOrder.begin(), kCourseOrder.end(),
                                        [&](std::string_view name) { return sameName(name, file); });
        const int number = place != kCourseOrder.end()
                               ? static_cast<int>(place - kCourseOrder.begin())
                               : static_cast<int>(holes.size());
        holes.push_back({file, text(offset + kFileSize, kTitleSize), reader.u32(offset + 0x2c),
                         reader.u32(offset + 0x30), number + 1, sameName(file, "practice")});
    }
    return holes;
}

// FUN_0040ceb0 and FUN_0040d0d0.
Match::Match(std::vector<HoleInfo> holes, const std::vector<Entrant>& entrants, GameMode mode,
             SoundOutput& sound, Loader loader)
    : holes_(std::move(holes)), sound_(sound), loader_(std::move(loader)) {
    if (holes_.empty() || holes_.size() > static_cast<std::size_t>(kMaximumHoles) ||
        entrants.empty() || entrants.size() > static_cast<std::size_t>(kMaximumPlayers)) {
        throw std::invalid_argument("A game has 1 to 4 players and 1 to 18 holes");
    }
    for (const Entrant& entrant : entrants) {
        Player& player = players_[++players_.count];
        player.active = true;
        player.name = entrant.name;
        player.color = entrant.color;
        player.skill = entrant.skill;
    }
    players_.mode = mode;
    players_.current = 1;
    showLeaderboard();
}

std::uint32_t Match::par(std::size_t hole) const {
    const HoleInfo& info = holes_.at(hole);
    return players_.mode == GameMode::time ? info.parSeconds : info.par;
}

std::uint32_t Match::strokes(int player, std::size_t hole) const {
    return strokes_.at(static_cast<std::size_t>(player)).at(hole);
}

std::uint32_t Match::score(int player, std::size_t hole) const {
    return scores_.at(static_cast<std::size_t>(player)).at(hole);
}

std::uint32_t Match::totalScore(int player) const {
    std::uint32_t total = 0;
    for (std::size_t hole = 0; hole < holes_.size(); ++hole) {
        total += score(player, hole);
    }
    return total;
}

// FUN_00410e50. The scripts do not stop the sounds that they loop.
void Match::unloadCourse() {
    course_.reset();
    sound_.stopAll();
}

// FUN_0040d430 and FUN_00426e00.
void Match::showLeaderboard() {
    unloadCourse();
    players_.state = TurnState::loading;
    stage_ = Stage::fadeIn;
    fade_ = 0;
}

// FUN_00426e40.
void Match::loadHole() {
    unloadCourse();
    sound_.playMusic(hole().file);
    course_ = loader_(hole(), players_);
}

float Match::loadingProgress() const noexcept {
    return static_cast<float>(loading_) / static_cast<float>(transition_.loading);
}

// States 4 to 13 of FUN_00426f70 and FUN_004274c0. The original copies the
// course from the CD while it shows the leaderboard. Here the progress only
// lasts long enough to read the name of the course.
void Match::updateTransition(const Input& input) {
    switch (stage_) {
        case Stage::fadeIn:
            if (fade_ == 0) {
                sound_.playMusic({});
                sound_.play(kWaitingMusic, {true, 0, 1});
            }
            if (++fade_ > transition_.fadeIn) {
                stage_ = Stage::leaderboard;
                loading_ = 0;
                prompt_ = -1;
            } else {
                sound_.setVolume(kWaitingMusic, fade_ * kFullVolume / transition_.fadeIn);
            }
            break;
        case Stage::leaderboard: {  // FUN_00427f70
            if (loading_ < transition_.loading) {
                if (++loading_ == transition_.loading) {
                    sound_.play(kLeaderboardSound, {});
                    prompt_ = 0;
                    promptStep_ = 0;
                    promptTime_ = input.milliseconds;
                }
                break;
            }
            const std::uint32_t delay =
                promptStep_ < kPromptFrames ? kPromptDelay : kPromptBlinkDelay;
            if (input.milliseconds - promptTime_ >= delay) {
                promptTime_ = input.milliseconds;
                if (promptStep_ < kPromptFrames) {
                    ++promptStep_;
                    prompt_ = std::min(promptStep_, kPromptFrames - 1);
                } else {
                    prompt_ = prompt_ < 0 ? kPromptFrames - 1 : -1;
                }
            }
            if (input.mouse.leftClicked()) {
                stage_ = Stage::fadeOut;
                fade_ = 0;
            }
            break;
        }
        case Stage::fadeOut:
            if (++fade_ < transition_.fadeOut) {
                sound_.setVolume(kWaitingMusic,
                                 (transition_.fadeOut - fade_) * kFullVolume / transition_.fadeOut);
            } else {
                sound_.stop(kWaitingMusic);
                loadHole();
                stage_ = Stage::course;
            }
            break;
        case Stage::course:
        case Stage::finished: break;
    }
}

// FUN_004075f0.
void Match::update(const Input& input, int ticks, bool menuUsed) {
    updatePlayers();
    if (stage_ != Stage::course) {
        updateTransition(input);
        return;
    }
    if (players_.state == TurnState::loading) {
        return;
    }
    course_->updateInput(input, menuUsed);
    for (int tick = 0; tick < ticks; ++tick) {
        tickTime();
        course_->tick();
        ++ticks_;
    }
}

// FUN_0040d960.
void Match::updatePlayers() {
    switch (players_.state) {
        case TurnState::loading:
            if (course_ != nullptr) {
                players_.state = TurnState::turnStart;
            }
            break;
        case TurnState::holeEnd:
            if (ticks_ - holeEnd_ >= kHoleEndDuration) {
                nextHole();
            }
            break;
        case TurnState::turnStart: beginTurn(); break;
        case TurnState::rolling:
            if (turnOver()) {
                endTurn();
            }
            break;
        case TurnState::turnEnd: nextPlayer(); break;
        case TurnState::newGame:
        case TurnState::aiming:
        case TurnState::finished: break;
    }
}

// FUN_0040d560: hides the balls that have not been played yet or are holed.
void Match::beginTurn() {
    for (int number = 1; number <= players_.count; ++number) {
        Ball& ball = course_->ball(number);
        if (players_[number].active && (ball.has(Ball::kHoled) || ball.restIndex == 0)) {
            ball.flags |= Ball::kHidden;
        }
    }
    course_->currentBall().flags &= ~std::uint32_t{Ball::kHidden};
    players_.state = TurnState::aiming;
    course_->setFlags(Simulation::kTurnStart);
    course_->startTurn();
    if (course_->putter().mode != Putter::Mode::overview) {
        course_->returnCamera();
    }
}

// FUN_0040d8e0.
bool Match::turnOver() const {
    if ((course_->flags() & Simulation::kBusy) != 0) {
        return false;
    }
    for (int number = 1; number <= players_.count; ++number) {
        if (canPlay(number) && !course_->ball(number).has(Ball::kResting)) {
            return false;
        }
    }
    return true;
}

// FUN_0040d600.
void Match::endTurn() {
    players_.state = TurnState::turnEnd;
    const auto player = static_cast<std::size_t>(players_.current);
    const auto hole = static_cast<std::size_t>(players_.hole);
    const Player& current = players_.active();
    strokes_[player][hole] = current.total();
    if (players_.mode == GameMode::strokes) {
        scores_[player][hole] = current.total();
    } else if (players_.mode == GameMode::time) {
        scores_[player][hole] = current.seconds;
    }
}

// FUN_0040cca0.
bool Match::canPlay(int player) const {
    return players_[player].active &&
           (course_ == nullptr || !course_->ball(player).has(Ball::kHoled));
}

// FUN_0040d070.
void Match::selectPlayer(int player) {
    players_.current = player;
    if (course_ != nullptr) {
        course_->clearFlags(Simulation::kPlayerName | Simulation::kPenalty |
                            Simulation::kTurnStart);
    }
    if (players_.state != TurnState::loading) {
        players_.state = TurnState::turnStart;
    }
}

// FUN_0040d860.
void Match::nextPlayer() {
    if (players_.mode == GameMode::time && players_.current != 0 &&
        !course_->currentBall().has(Ball::kHoled)) {
        selectPlayer(players_.current);
        return;
    }
    const int next = choosePlayer(players_.current);
    if (next == 0) {
        endHole();
    } else {
        selectPlayer(next);
    }
}

// FUN_0040d760: fewest strokes first, then best on the last holes, then color.
bool Match::playsBefore(int player, int other) const {
    if (players_[player].strokes != players_[other].strokes) {
        return players_[player].strokes < players_[other].strokes;
    }
    const Scores& scores = players_.mode == GameMode::time ? scores_ : strokes_;
    for (int hole = players_.hole - 1; hole >= 0; --hole) {
        const std::uint32_t mine =
            scores[static_cast<std::size_t>(player)][static_cast<std::size_t>(hole)];
        const std::uint32_t theirs =
            scores[static_cast<std::size_t>(other)][static_cast<std::size_t>(hole)];
        if (mine != theirs) {
            return mine < theirs;
        }
    }
    return players_[player].color < players_[other].color;
}

// FUN_0040e2c0: the player to play after another one, or the first of a hole
// if after is 0. Returns 0 if nobody can play.
int Match::choosePlayer(int after) const {
    int chosen = 0;
    if (after == 0) {
        for (int number = 1; number <= players_.count; ++number) {
            if (players_[number].active && (chosen == 0 || playsBefore(number, chosen))) {
                chosen = number;
            }
        }
        return chosen;
    }
    int number = after;
    for (int count = 0; count < players_.count; ++count) {
        number = number % players_.count + 1;
        if (canPlay(number) &&
            (chosen == 0 || (number != after && playsBefore(number, chosen)))) {
            chosen = number;
        }
    }
    return chosen;
}

// FUN_0040d460.
void Match::endHole() {
    const auto hole = static_cast<std::size_t>(players_.hole);
    for (int number = 1; number <= players_.count; ++number) {
        Player& player = players_[number];
        if (player.active) {
            player.records[hole].strokes += player.total();
            ++player.records[hole].rounds;
        }
    }
    if (players_.mode == GameMode::skins) {
        int winner = 0;
        bool tied = false;
        for (int number = 1; number <= players_.count; ++number) {
            if (!players_[number].active) {
                continue;
            }
            if (winner == 0 || players_[number].total() < players_[winner].total()) {
                winner = number;
                tied = false;
            } else if (players_[number].total() == players_[winner].total()) {
                tied = true;
            }
        }
        if (tied) {
            ++skinsCarried_;
        } else if (winner != 0) {
            scores_[static_cast<std::size_t>(winner)][hole] = skinsCarried_ + 1;
            skinsCarried_ = 0;
        }
    }
    players_.state = TurnState::holeEnd;
    holeEnd_ = ticks_;
}

void Match::resetHoleScores() {
    for (int number = 1; number <= players_.count; ++number) {
        Player& player = players_[number];
        player.strokes = 0;
        player.penalties = 0;
        player.seconds = 0;
        const auto index = static_cast<std::size_t>(number);
        scores_[index][static_cast<std::size_t>(players_.hole)] = 0;
        strokes_[index][static_cast<std::size_t>(players_.hole)] = 0;
    }
}

// FUN_0040d2e0 and FUN_0040d1e0.
void Match::nextHole() {
    if (static_cast<std::size_t>(players_.hole) + 1 < holes_.size()) {
        ++players_.hole;
        resetHoleScores();
        players_.current = choosePlayer(0);
        showLeaderboard();
        return;
    }
    players_.state = TurnState::finished;
    stage_ = Stage::finished;
}

void Match::restartHole() {
    for (int number = 1; number <= players_.count; ++number) {
        players_[number].replayed = players_[number].replayed || players_[number].strokes != 0;
    }
    resetHoleScores();
    players_.current = choosePlayer(0);
    loadHole();
    players_.state = TurnState::loading;
    stage_ = Stage::course;
    if (practice_) {
        course_->selectCamera(kTeeCamera);
        course_->setTracking(true);
    }
}

void Match::giveUp() {
    if (stage_ != Stage::course || players_.state != TurnState::aiming) {
        return;
    }
    Ball& ball = course_->currentBall();
    ball.flags |= Ball::kHoled;
    course_->restBall(ball);
    ball.flags |= Ball::kHidden;
    Player& player = players_.active();
    if (players_.mode == GameMode::time) {
        player.seconds = std::max(player.seconds, kSecondsOnGivingUp);
    } else if (player.total() < kStrokesOnGivingUp) {
        player.strokes += kStrokesOnGivingUp - player.total();
    }
    course_->clearFlags(Simulation::kPlayerName);
    players_.state = TurnState::rolling;
}

void Match::undoShot() {
    if (stage_ != Stage::course || players_.current == 0) {
        return;
    }
    Ball& ball = course_->currentBall();
    if (!ball.has(Ball::kHoled) && course_->undoShot(ball)) {
        players_.active().replayed = true;
        ball.flags &= ~std::uint32_t{Ball::kHidden};
        course_->returnCamera();
    }
}

void Match::removePlayer(int player) {
    players_[player].active = false;
    if (player != players_.current) {
        return;
    }
    int next = choosePlayer(player);
    if (next == 0) {
        next = choosePlayer(0);
    }
    if (next == 0) {
        return;
    }
    selectPlayer(next);
    if (!canPlay(next)) {
        endHole();
    }
}

// FUN_0040daf0.
void Match::tickTime() {
    if (ticks_ - secondStart_ < secondLength_) {
        return;
    }
    if (players_.mode == GameMode::time && players_.current != 0 &&
        players_.active().strokes != 0 && !course_->currentBall().has(Ball::kHoled)) {
        ++players_.active().seconds;
    }
    secondStart_ = ticks_;
    secondLength_ = kTicksPerSecond;
}

}  // namespace minigolf::game
