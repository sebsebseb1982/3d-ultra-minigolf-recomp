#include "game/computer_player.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace minigolf::game {
namespace {

constexpr double kTurn = 2 * 3.14159265358979;
constexpr float kPointerDistance = 60.0F;  // Pixels, from the ball.
constexpr float kLostBall = 9.0F;          // Strokes for a ball that never stops.
constexpr std::uint32_t kThinkingTicks = 130;
constexpr std::uint32_t kShortThinkingTicks = 45;  // When every second counts.
constexpr std::uint32_t kAimingTicks = 40;  // To bring the pointer to its place.
constexpr int kOverviewFrames = 90;
constexpr std::uint32_t kStrokesBeforeGivingUp = 15;
constexpr double kSearchShare = 0.65;       // The rest compares the best shots.
constexpr float kPointerSpeed = 0.15F;

struct SkillDetails {
    int shots;            // Tried in all directions...
    int refinements;      // ...and around the best ones.
    std::size_t choices;  // Compared with their errors.
    int trials;           // Of each of them.
    double angleError;    // Standard deviations: radians, then a share of the power.
    double powerError;
};

const SkillDetails& details(Skill skill) {
    static constexpr SkillDetails kBeginner{120, 0, 8, 5, 0.052, 0.080};
    static constexpr SkillDetails kAmateur{320, 40, 14, 8, 0.023, 0.038};
    static constexpr SkillDetails kProfessional{420, 80, 16, 9, 0.016, 0.028};
    static constexpr SkillDetails kChampion{900, 240, 24, 12, 0.006, 0.010};
    switch (skill) {
        case Skill::beginner: return kBeginner;
        case Skill::amateur: return kAmateur;
        case Skill::professional: return kProfessional;
        default: return kChampion;
    }
}

struct Aim {
    double angle = 0;  // Of the pointer around the ball.
    double power = 0;
    double strokes = kLostBall;  // To the hole, this one excluded.
};

BarShot toShot(const Aim& aim) {
    return {static_cast<float>(std::cos(aim.angle)) * kPointerDistance,
            static_cast<float>(std::sin(aim.angle)) * kPointerDistance,
            static_cast<float>(aim.power)};
}

double unit(Random& random) { return random.next() / 4294967296.0; }

// Close enough to a normal distribution, and without values far from the mean.
double error(Random& random) {
    double sum = 0;
    for (int index = 0; index < 6; ++index) {
        sum += unit(random);
    }
    return (sum - 3) * std::sqrt(2.0);
}

Aim withError(const Aim& aim, const SkillDetails& skill, Random& random) {
    Aim result = aim;
    result.angle += error(random) * skill.angleError;
    // Errors are made on what exceeds the lowest power, which moves nothing.
    result.power = 2 + (aim.power - 2) * (1 + error(random) * skill.powerError);
    return result;
}

double tryShot(const Rehearsal& ready, Rehearsal& trial, const CourseMap& map, const Aim& aim) {
    trial.copy(ready);
    try {
        const Rehearsal::Outcome outcome = trial.play(toShot(aim));
        if (!outcome.settled) {
            return kLostBall;
        }
        const auto reaches = [&trial](const Vec3& from, const Vec3& to) {
            return trial.reaches(from, to);
        };
        return outcome.penalties + (outcome.holed ? 0 : map.strokes(outcome.position, reaches));
    } catch (const ScriptError&) {
        return kLostBall;  // The game itself would stop: another shot is better.
    }
}

bool better(const Aim& a, const Aim& b) { return a.strokes < b.strokes; }

}  // namespace

BarShot planShot(const Rehearsal& ready, Rehearsal& trial, const CourseMap& map, Skill skill,
                 Random& random, const std::atomic<bool>& hurry) {
    const SkillDetails& level = details(skill);
    static const std::vector<float> powers = Simulation::barPowers();
    std::vector<Aim> aims;
    const auto add = [&](Aim aim) {
        aim.power = std::clamp<double>(aim.power, powers.front(), powers.back());
        aim.strokes = tryShot(ready, trial, map, aim);
        aims.push_back(aim);
    };
    // Directions far from each other first: the search can stop at any time.
    constexpr double kGoldenRatio = 0.61803398875;
    double direction = unit(random);
    for (int index = 0; index < level.shots && !(hurry && !aims.empty()); ++index) {
        direction = std::fmod(direction + kGoldenRatio, 1.0);
        add({direction * kTurn, powers[random.next() % powers.size()]});
    }
    std::stable_sort(aims.begin(), aims.end(), better);
    const std::size_t seeds = std::min(aims.size(), level.choices);
    for (int index = 0; index < level.refinements && !hurry; ++index) {
        Aim aim = aims[static_cast<std::size_t>(index) % seeds];
        aim.angle += error(random) * 0.03;
        aim.power *= 1 + error(random) * 0.04;
        add(aim);
    }
    std::stable_sort(aims.begin(), aims.end(), better);
    aims.resize(std::min(aims.size(), level.choices));

    // One more trial of each at a time, to stop at any time too.
    std::vector<double> totals(aims.size(), 0);
    int trials = 0;
    for (; trials < level.trials && !(hurry && trials > 0); ++trials) {
        for (std::size_t index = 0; index < aims.size(); ++index) {
            totals[index] += tryShot(ready, trial, map, withError(aims[index], level, random));
        }
    }
    const auto best = std::min_element(totals.begin(), totals.end()) - totals.begin();
    Aim made = withError(aims[static_cast<std::size_t>(best)], level, random);
    made.power = std::clamp<double>(made.power, powers.front(), powers.back());
    return toShot(made);
}

void ComputerPlayer::setCourse(const MakeRehearsal& makeRehearsal, const std::string& name) {
    leaveCourse();
    start_ = makeRehearsal();
    trial_ = makeRehearsal();
    map_ = knownCourseMap(name);
    if (map_.empty()) {
        survey_ = std::make_unique<Survey>();
        const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 1U, 8U);
        for (unsigned index = 0; index < 2 * threads; ++index) {
            survey_->copies.push_back(makeRehearsal());
        }
    }
}

void ComputerPlayer::leaveCourse() {
    forgetPlan();
    if (survey_ != nullptr && survey_->thread.joinable()) {
        survey_->stop = true;
        survey_->thread.join();
    }
    survey_.reset();
    start_.reset();
    trial_.reset();
    map_ = {};
    overviewFrames_ = 0;
    clicked_ = false;
}

bool ComputerPlayer::plays(const Match& match) {
    return match.stage() == Match::Stage::course && match.course() != nullptr &&
           match.players().current != 0 && match.players().active().skill != Skill::human;
}

void ComputerPlayer::forgetPlan() {
    if (plan_ != nullptr) {
        plan_->hurry = true;
        if (plan_->thread.joinable()) {
            plan_->thread.join();
        }
        plan_.reset();
    }
}

bool ComputerPlayer::survey(const Simulation& course) {
    if (survey_ == nullptr) {
        return true;
    }
    if (!survey_->thread.joinable()) {
        start_->copy(course);
        survey_->thread = std::thread([this, survey = survey_.get()] {
            try {
                std::size_t next = 0;
                Exploration options;
                options.threads = static_cast<unsigned>(survey->copies.size() / 2);
                survey->map = exploreCourse(
                    *start_, [&] { return std::move(survey->copies.at(next++)); }, options,
                    survey->stop);
            } catch (const std::exception&) {
                // Plays without a map: only the shots that reach the hole matter.
            }
            survey->done = true;
        });
    }
    if (!survey_->done && !patient_) {
        return false;
    }
    survey_->thread.join();
    map_ = std::move(survey_->map);
    survey_.reset();
    return true;
}

void ComputerPlayer::startPlan(const Match& match, const Simulation& course) {
    start_->copy(course);
    plan_ = std::make_unique<Plan>();
    plan_->start = course.ticks();
    plan_->tick = course.ticks() + (match.players().mode == GameMode::time ? kShortThinkingTicks
                                                                           : kThinkingTicks);
    plan_->thread = std::thread([this, plan = plan_.get(), skill = match.players().active().skill,
                                 seed = random_.next()] { think(*plan, skill, seed); });
}

void ComputerPlayer::think(Plan& plan, Skill skill, std::uint32_t seed) {
    Random random(seed);
    // Nothing to aim at: shoots anywhere rather than stopping the game.
    plan.shot = {0, kPointerDistance, 6};
    try {
        start_->wait(static_cast<int>(plan.tick - plan.start));
        plan.shot = planShot(*start_, *trial_, map_, skill, random, plan.hurry);
    } catch (const std::exception&) {
        // Keeps the shot made at random.
    }
    plan.done = true;
}

void ComputerPlayer::shoot(Simulation& course) {
    plan_->hurry = plan_->hurry || !patient_;
    plan_->thread.join();
    const ScreenPoint& ball = course.putter().ball;
    const BarShot shot = plan_->shot;
    plan_.reset();
    aimX_ = shot.x;
    aimY_ = shot.y;
    course.startComputerShot(static_cast<float>(ball.x) + shot.x,
                             static_cast<float>(ball.y) + shot.y, shot.power);
}

Mouse ComputerPlayer::pointer(const Simulation& course) const {
    Mouse mouse;
    mouse.x = course.putter().ball.x + truncate(aimX_);
    mouse.y = course.putter().ball.y + truncate(aimY_);
    mouse.offsetX = aimX_ - static_cast<float>(truncate(aimX_));
    mouse.offsetY = aimY_ - static_cast<float>(truncate(aimY_));
    return mouse;
}

void ComputerPlayer::update(Match& match, const Input& input, int ticks, bool menuUsed) {
    Input played;
    played.milliseconds = input.milliseconds;
    Simulation* course = match.course();
    if (match.players().state != TurnState::aiming) {
        forgetPlan();
        overviewFrames_ = 0;
        clicked_ = false;
        played.mouse = pointer(*course);
        match.update(played, ticks, menuUsed);
        return;
    }
    if (menuUsed) {
        forgetPlan();
    }
    course->setRealPutting(false);
    if (course->putter().mode == Putter::Mode::overview) {
        played.mouse.left = ++overviewFrames_ > kOverviewFrames && !clicked_;
        clicked_ = played.mouse.left;
        match.update(played, ticks, menuUsed);
        return;
    }
    if (match.players().active().total() >= kStrokesBeforeGivingUp) {
        match.giveUp();
        match.update(played, ticks, menuUsed);
        return;
    }
    const bool ready = course->putter().mode == Putter::Mode::ready &&
                       course->putter().phase == Putter::Phase::aiming;
    if (ready && plan_ == nullptr && survey(*course)) {
        startPlan(match, *course);  // Also when a menu interrupted the shot.
    }
    if (plan_ != nullptr) {
        const std::uint32_t left = plan_->tick - course->ticks();
        const std::uint32_t total = plan_->tick - plan_->start;
        if (!patient_ && left < total * (1 - kSearchShare)) {
            plan_->hurry = true;
        }
        if (plan_->done && left < kAimingTicks) {
            const float share = std::min(1.0F, kPointerSpeed * static_cast<float>(ticks));
            aimX_ += (plan_->shot.x - aimX_) * share;
            aimY_ += (plan_->shot.y - aimY_) * share;
        }
        const int before = std::min(ticks, static_cast<int>(left));
        played.mouse = pointer(*course);
        match.update(played, before, menuUsed);
        ticks -= before;
        if (course->ticks() == plan_->tick && match.players().state == TurnState::aiming) {
            shoot(*course);
        }
    }
    if (ticks > 0 || plan_ == nullptr) {
        played.mouse = pointer(*course);
        match.update(played, ticks, false);
    }
}

}  // namespace minigolf::game
