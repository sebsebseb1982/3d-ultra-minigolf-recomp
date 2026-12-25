#include "game/computer_player.hpp"
#include "game/match.hpp"
#include "game/rehearsal.hpp"
#include "game/simulation.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace minigolf::game;
using Bytes = std::vector<std::uint8_t>;

constexpr float kGroundHeight = 5;
constexpr float kWall = 60;
constexpr float kDoor = 30;
constexpr std::uint32_t kFloorMoves = 1500;  // Ticks.

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void put(Bytes& bytes, std::size_t offset, std::uint32_t value, std::size_t size = 4) {
    if (bytes.size() < offset + size) {
        bytes.resize(offset + size);
    }
    for (std::size_t index = 0; index < size; ++index) {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
    }
}
void putFloat(Bytes& bytes, std::size_t offset, float value) {
    put(bytes, offset, std::bit_cast<std::uint32_t>(value));
}
void putVec3(Bytes& bytes, std::size_t offset, const Vec3& value) {
    putFloat(bytes, offset, value.x);
    putFloat(bytes, offset + 4, value.y);
    putFloat(bytes, offset + 8, value.z);
}

// Object 1 is a square floor and object 2 a wall at x = kWall. Objects 3 and 4
// are the leaves of a door at y = kDoor, in the same place, which can move.
Bytes makeMod() {
    constexpr float kSize = 100;
    const Vec3 vertices[] = {
        {-kSize, -kSize, kGroundHeight}, {kSize, -kSize, kGroundHeight},
        {kSize, kSize, kGroundHeight},   {-kSize, kSize, kGroundHeight},
        {kWall, -kSize, -kSize},         {kWall, kSize, -kSize},
        {kWall, kSize, kSize},           {kWall, -kSize, kSize},
        {-10, kDoor, 0},                 {10, kDoor, 0},
        {10, kDoor, 20},                 {-10, kDoor, 20},
    };
    struct Face {
        std::uint16_t object, a, b, c;
        Vec3 normal;
        float distance;
    };
    const Face faces[] = {{1, 0, 1, 2, {0, 0, 1}, -kGroundHeight},
                          {1, 0, 2, 3, {0, 0, 1}, -kGroundHeight},
                          {2, 4, 6, 5, {-1, 0, 0}, kWall},
                          {2, 4, 7, 6, {-1, 0, 0}, kWall},
                          {3, 8, 9, 10, {0, -1, 0}, kDoor},
                          {3, 8, 10, 11, {0, -1, 0}, kDoor},
                          {4, 8, 9, 10, {0, -1, 0}, kDoor},
                          {4, 8, 10, 11, {0, -1, 0}, kDoor}};
    constexpr std::size_t kBase = 0x2c;
    constexpr std::size_t kObjects = 0x100, kTriangles = 0x300, kVertices = 0x400,
                          kTranslations = 0x4a0, kGrid = 0x500;
    Bytes bytes;
    put(bytes, kGrid + 0x100, 0);
    put(bytes, 0, 0xbaaabaaa);
    put(bytes, 4, 100);
    put(bytes, 8, 4);
    put(bytes, 0x0c, kObjects - kBase);
    put(bytes, 0x10, kTriangles - kBase);
    put(bytes, 0x14, kVertices - kBase);
    put(bytes, 0x18, kTranslations - kBase);
    put(bytes, 0x28, kGrid - kBase);
    const auto object = [&](std::size_t index, std::uint32_t first, std::uint32_t count,
                            const Vec3& low, const Vec3& high) {
        const std::size_t entry = kObjects + index * 0x4c;
        put(bytes, entry, first);
        put(bytes, entry + 4, count);
        putVec3(bytes, entry + 0x28, low);
        putVec3(bytes, entry + 0x34, high);
    };
    object(0, 0, 8, {-kSize, -kSize, -kSize}, {kSize, kSize, kSize});
    object(1, 0, 2, vertices[0], vertices[2]);
    object(2, 2, 2, vertices[4], vertices[6]);
    for (std::size_t leaf = 3; leaf <= 4; ++leaf) {
        object(leaf, static_cast<std::uint32_t>(leaf) * 2 - 2, 2, vertices[8], vertices[10]);
        put(bytes, kObjects + leaf * 0x4c + 0x1c, 1);  // One key, at the frame 1.
    }
    put(bytes, kTranslations, 1);
    putVec3(bytes, kTranslations + 4, {0, 0, 50});
    for (std::size_t index = 0; index < std::size(faces); ++index) {
        const std::size_t entry = kTriangles + index * 0x18;
        const Face& face = faces[index];
        put(bytes, entry, face.object, 2);
        put(bytes, entry + 2, face.a, 2);
        put(bytes, entry + 4, face.b, 2);
        put(bytes, entry + 6, face.c, 2);
        putVec3(bytes, entry + 8, face.normal);
        putFloat(bytes, entry + 0x14, face.distance);
    }
    for (std::size_t index = 0; index < std::size(vertices); ++index) {
        putVec3(bytes, kVertices + index * 0x0c, vertices[index]);
    }
    // A single cell with every triangle.
    putFloat(bytes, kGrid, -kSize);
    putFloat(bytes, kGrid + 4, -kSize);
    put(bytes, kGrid + 8, 1);
    put(bytes, kGrid + 0x0c, 1);
    put(bytes, kGrid + 0x10, 8);
    put(bytes, kGrid + 0x1c, 0);
    put(bytes, kGrid + 0x20, 4);
    put(bytes, kGrid + 0x28, 8, 2);
    for (std::uint32_t index = 0; index < 8; ++index) {
        put(bytes, kGrid + 0x2a + index * 2, index, 2);
    }
    return bytes;
}

// Words of the scripts below, relative to their tables.
struct Script {
    std::vector<std::uint16_t> code;
    std::vector<std::uint16_t> expressions = {0};  // 0 means "no expression".

    std::uint16_t expression(std::uint16_t operators, const std::vector<std::uint16_t>& words) {
        const auto offset = static_cast<std::uint16_t>(expressions.size());
        expressions.push_back(static_cast<std::uint16_t>(words.size()));
        expressions.push_back(operators);
        expressions.insert(expressions.end(), words.begin(), words.end());
        return offset;
    }
    std::uint16_t constant(std::int16_t value) {
        return expression(static_cast<std::uint16_t>(value), {});
    }
    void run(std::uint16_t expression) {
        code.push_back(0x71);
        code.push_back(expression);
    }
};

constexpr std::uint16_t kSetVariable = 0xc022;
constexpr std::uint16_t kGetVariable = 0xc011;
constexpr std::uint16_t kSetBall = 0x7022;
constexpr std::uint16_t kSetObject = 0x6023;

Bytes makeCs() {
    Script script;
    // Balls start on object 1.
    script.run(script.expression(0b100, {305, 1, kSetBall}));
    // variable 1 = 7 * 6 - 2
    script.run(script.expression(0b1010100, {7, 6, 0x2032, 2, 0x2022, 1, kSetVariable}));
    // while (variable 2 < 5) variable 2 = variable 2 + 1
    const std::uint16_t condition = script.expression(0b1010, {2, kGetVariable, 5, 0x3012});
    const std::uint16_t increment =
        script.expression(0b101010, {2, kGetVariable, 1, 0x2012, 2, kSetVariable});
    const auto loop = static_cast<std::uint16_t>(script.code.size());
    script.code.insert(script.code.end(), {0x32, condition, 0});
    const auto body = static_cast<std::uint16_t>(script.code.size());
    script.run(increment);
    script.code.insert(script.code.end(), {0x61, body});
    script.code[loop + 2U] = static_cast<std::uint16_t>(script.code.size());
    // if (0) variable 3 = 1 else variable 3 = 2
    const auto choice = static_cast<std::uint16_t>(script.code.size());
    script.code.insert(script.code.end(), {0x13, script.constant(0), 0, 0});
    script.run(script.expression(0b100, {1, 3, kSetVariable}));
    script.code[choice + 2U] = static_cast<std::uint16_t>(script.code.size());
    script.run(script.expression(0b100, {2, 3, kSetVariable}));
    script.code[choice + 3U] = static_cast<std::uint16_t>(script.code.size());
    script.code.push_back(0x50);
    // The animation 1 sets the state of the floor, which stays in place.
    const std::size_t animationScript = script.code.size();
    script.run(script.expression(0b1000, {203, 0, 1, kSetObject}));
    script.code.push_back(0x50);

    constexpr std::size_t kBase = 0x18;
    Bytes bytes;
    put(bytes, 0, 0xacacacac);
    put(bytes, 4, 0x11);
    put(bytes, 0x10, 3);
    put(bytes, 0x14, 45);
    std::size_t end = 0x100;
    const auto section = [&](std::size_t field, std::size_t size) {
        const std::size_t offset = end;
        put(bytes, kBase + field, static_cast<std::uint32_t>(offset - kBase));
        end += size;
        bytes.resize(end);
        return offset;
    };
    const auto table = [&](std::size_t field, std::size_t countField, std::uint32_t count,
                           std::size_t size) {
        put(bytes, section(countField, 0x20), count);
        return section(field, (count + 1) * size);
    };
    table(0x00, 0x24, 5, 4);
    table(0x04, 0x28, 1, 0x0c);
    const std::size_t objects = table(0x08, 0x2c, 4, 0x78);
    for (std::size_t index = 1; index <= 4; ++index) {
        putFloat(bytes, objects + index * 0x78 + 4, 0.5F);
        putFloat(bytes, objects + index * 0x78 + 8, 0.95F);
        put(bytes, objects + index * 0x78 + 0x38, CourseObject::kInGrid);
    }
    const std::size_t cameras = table(0x0c, 0x30, 2, 0x6c);
    for (std::size_t index = 1; index <= 2; ++index) {  // Both look down.
        const std::size_t entry = cameras + index * 0x6c;
        putVec3(bytes, entry + 8, {0, 0, 200});
        putFloat(bytes, entry + 0x38, 1);
        putFloat(bytes, entry + 0x44, 1);
        putFloat(bytes, entry + 0x58, 1);
        putFloat(bytes, entry + 0x60, 400);
        put(bytes, entry + 0x64, 320);
        put(bytes, entry + 0x68, 240);
    }
    const std::size_t animation = table(0x10, 0x34, 1, 0x28) + 0x28;
    put(bytes, animation, 1);
    put(bytes, animation + 0x08, 1);
    put(bytes, animation + 0x0c, static_cast<std::uint32_t>(animationScript));
    put(bytes, animation + 0x10, CourseAnimation::kActive);
    put(bytes, animation + 0x14, kFloorMoves);
    table(0x18, 0x3c, 1, 0x34);
    table(0x1c, 0x40, 1, 0x18);
    section(0x20, 8);
    section(0x58, 4);
    section(0x54, 4);
    const std::size_t code = section(0x4c, script.code.size() * 2);
    put(bytes, kBase + 0x48, static_cast<std::uint32_t>(code - kBase));
    for (std::size_t index = 0; index < script.code.size(); ++index) {
        put(bytes, code + index * 2, script.code[index], 2);
    }
    const std::size_t expressions = section(0x50, script.expressions.size() * 2);
    for (std::size_t index = 0; index < script.expressions.size(); ++index) {
        put(bytes, expressions + index * 2, script.expressions[index], 2);
    }
    return bytes;
}

struct World {
    PlayerTable players;
    Settings settings;
    SilentOutput sound;
    Random random{1};
    MouseTrail trail;

    std::unique_ptr<Simulation> load(PlayerTable& table) {
        return std::make_unique<Simulation>(
            CourseData(makeCs()), Geometry(makeMod()), 1.0F,
            Simulation::Dependencies{table, settings, sound, random, trail});
    }
    std::unique_ptr<Simulation> single() {
        players.count = 1;
        players[1].active = true;
        return load(players);
    }
};

void testRandom() {
    Random random(0);
    check(random.next() != 0, "The random generator is stuck on zero");
    for (int index = 0; index < 1000; ++index) {
        const int value = random.range(3, 5);
        check(value >= 3 && value <= 5, "Random value out of range");
    }
}

void testMouseTrail() {
    MouseTrail trail;
    trail.enable(100, 100, 0);
    trail.add(110, 100, 16);
    trail.add(120, 100, 32);
    float x = 0;
    float y = 0;
    check(trail.velocity(x, y) && x > 0 && y == 0, "Wrong mouse speed");
    check(!trail.velocity(x, y), "A still mouse has a speed");
}

void testScript() {
    World world;
    const auto course = world.single();
    check(course->data().variables.at(1) == 40, "Wrong arithmetic in a script");
    check(course->data().variables.at(2) == 5, "Wrong script loop");
    check(course->data().variables.at(3) == 2, "Wrong script condition");
}

void testBall() {
    World world;
    const auto course = world.single();
    Ball& ball = course->ball(1);
    const float height = ball.position.z;
    check(ball.has(Ball::kResting), "The ball does not start at rest");
    check(height > kGroundHeight + kBallRadius - 0.01F && height < kGroundHeight + kBallRadius + 0.2F,
          "The ball does not lie on the ground");

    ball.flags &= ~std::uint32_t{Ball::kHidden};
    course->shoot(ball, {5, 0, 0});
    check(world.players[1].strokes == 1, "The stroke was not counted");
    float farthest = 0;
    int ticks = 0;
    for (; ticks < 5000 && !ball.has(Ball::kResting); ++ticks) {
        course->tick();
        farthest = std::max(farthest, ball.position.x);
        check(ball.position.z > kGroundHeight, "The ball went through the ground");
    }
    check(ticks < 5000, "The ball never stops");
    check(farthest > 30 && farthest < kWall, "The ball did not reach the wall, or crossed it");
    check(ball.position.x < farthest - 0.5F, "The ball did not bounce on the wall");
    check(std::abs(ball.position.y) < 0.01F, "The ball did not roll straight");

    check(course->undoShot(ball), "The shot cannot be undone");
    check(ball.position.x == 0 && ball.position.z == height, "Wrong position after an undo");
    check(!course->undoShot(ball), "The first position can be undone");
}

// A ball lying on something that moves rolls and stops again: it is still the
// same shot, which a single undo takes back.
void testMovedFloor() {
    World world;
    const auto course = world.single();
    Ball& ball = course->ball(1);
    ball.flags &= ~std::uint32_t{Ball::kHidden};
    course->shoot(ball, {1, 0, 0});
    while (course->ticks() < kFloorMoves) {
        course->tick();
    }
    check(ball.has(Ball::kResting) && ball.restIndex == 1, "The ball rolls for too long");
    course->tick();
    check(!ball.has(Ball::kResting), "The ball did not feel the floor move");
    for (int tick = 0; tick < 1000 && !ball.has(Ball::kResting); ++tick) {
        course->tick();
    }
    check(ball.has(Ball::kResting) && ball.restIndex == 1, "The same shot was kept twice");
    check(course->undoShot(ball) && ball.position.x == 0, "The shot was not undone at once");
}

// The door has closed on the ball, which is inside both of its leaves.
float leaveDoor(bool freeHeldBalls, const Vec3& velocity) {
    World world;
    world.settings.freeHeldBalls = freeHeldBalls;
    const auto course = world.single();
    Ball& ball = course->ball(1);
    ball.flags &= ~std::uint32_t{Ball::kHidden};
    ball.position.y = kDoor - 0.3F;
    course->shoot(ball, velocity);
    for (int tick = 0; tick < 1000 && !ball.has(Ball::kResting); ++tick) {
        course->tick();
    }
    check(ball.has(Ball::kResting), "The ball near the door never stops");
    return ball.position.y - kDoor;
}

void testHeldBall() {
    check(std::abs(leaveDoor(false, {0, -1, 0})) < 0.5F, "The original does not free the ball");
    check(leaveDoor(true, {0, -1, 0}) < -5, "The ball is still held by the door");
    check(leaveDoor(true, {0, 1, 0}) > 5, "The ball does not leave where it is shot");
}

void testBallCollision() {
    World world;
    world.players.count = 2;
    world.players[2].active = true;
    const auto course = world.single();
    world.players.count = 2;
    Ball& first = course->ball(1);
    Ball& second = course->ball(2);
    for (Ball* ball : {&first, &second}) {
        ball->flags &= ~std::uint32_t{Ball::kHidden};
    }
    second.position.x = 20;
    course->shoot(first, {2, 0, 0});
    for (int tick = 0; tick < 5000 && !(first.has(Ball::kResting) && second.has(Ball::kResting));
         ++tick) {
        course->tick();
    }
    check(second.position.x > 22, "The second ball was not pushed");
    check(first.position.x < second.position.x, "The balls went through each other");
}

// Turns the pointer around the ball by small steps: returns the smallest and the
// largest angle, in degrees, that the putter made at once.
std::pair<double, double> turnPutter(bool precise) {
    constexpr double kDegree = 3.14159265358979 / 180;
    constexpr double kDistance = 100;
    World world;
    world.settings.preciseAim = precise;
    const auto course = world.single();
    world.players.current = 1;
    world.players.state = TurnState::aiming;
    course->currentBall().flags &= ~std::uint32_t{Ball::kHidden};
    course->startTurn();
    Input input;
    input.mouse.x = 0;        // Far from the ball, which it would drag.
    input.mouse.left = true;  // Leaves the view from above.
    course->updateInput(input);
    input.mouse.left = false;
    course->updateInput(input);
    std::pair<double, double> steps{360, 0};
    double last = 0;
    for (int step = 0; step <= 1440; ++step) {
        const double angle = step * 0.25 * kDegree;
        const double x = course->putter().ball.exactX + std::cos(angle) * kDistance;
        const double y = course->putter().ball.exactY + std::sin(angle) * kDistance;
        input.mouse.x = truncate(x);
        input.mouse.y = truncate(y);
        input.mouse.offsetX = static_cast<float>(x - input.mouse.x);
        input.mouse.offsetY = static_cast<float>(y - input.mouse.y);
        course->updateInput(input);
        const Putter& putter = course->putter();
        check((putter.flags & Putter::kShown) != 0, "The putter is not shown");
        const auto& m = putter.orientation.m;
        const Vec3 shot = course->shotVelocity(putter.mouseX, putter.mouseY, 10);
        check(std::abs(shot.x + 3 * m[0]) < 0.001 && std::abs(shot.y + 3 * m[2]) < 0.001,
              "The ball does not leave where the putter points");
        const double shown = std::atan2(m[2], m[0]) / kDegree;
        if (step > 0) {
            const double turned = std::abs(std::remainder(shown - last, 360.0));
            steps = {std::min(steps.first, turned), std::max(steps.second, turned)};
        }
        last = shown;
    }
    return steps;
}

void testAim() {
    const auto original = turnPutter(false);
    check(original.first == 0 && original.second > 3, "The original aim has no steps");
    const auto precise = turnPutter(true);
    check(precise.first > 0.24 && precise.second < 0.26, "The precise aim has steps");
}

// Clicks through a two-player game in which each player gives up at once.
void testMatch(GameMode mode, std::uint32_t expectedScore) {
    World world;
    const std::vector<HoleInfo> holes = {{"A", "First", 3, 45}, {"B", "Second", 4, 60}};
    Match match(holes, {{"One", 2}, {"Two", 1}}, mode, world.sound,
                [&](const HoleInfo&, PlayerTable& players) { return world.load(players); });
    Input input;
    std::vector<int> order;
    for (int frame = 0; frame < 5000 && match.stage() != Match::Stage::finished; ++frame) {
        input.milliseconds += 16;
        input.mouse.leftBefore = input.mouse.left;
        input.mouse.left = match.stage() == Match::Stage::leaderboard && !input.mouse.left;
        match.update(input, 1);
        if (match.players().state == TurnState::aiming) {
            order.push_back(match.players().current);
            match.giveUp();
        }
    }
    check(match.stage() == Match::Stage::finished, "The game does not end");
    // Ties are decided by color: that of player 2 comes first.
    check(order == std::vector<int>{1, 2, 2, 1}, "Wrong order of play");
    check(match.totalScore(1) == expectedScore && match.totalScore(2) == expectedScore,
          "Wrong score");
}

// Remembers the sounds being played; none ends by itself.
class RecordingOutput final : public SoundOutput {
public:
    void setCourse(const minigolf::engine::Course*) override {}
    bool play(int sound, const SoundParameters&) override { return playing.insert(sound).second; }
    void stop(int sound) override { playing.erase(sound); }
    void stopAll() override { playing.clear(); }
    void setVolume(int, int) override {}
    void playMusic(const std::string&) override {}
    std::uint32_t duration(int) override { return 60; }

    std::set<int> playing;
};

void testCourseSounds() {
    constexpr int kCourseSound = -1;
    World world;
    RecordingOutput sound;
    const std::vector<HoleInfo> holes = {{"A", "First", 3, 45}, {"B", "Second", 4, 60}};
    Match match(holes, {{"One", 1}}, GameMode::strokes, sound,
                [&](const HoleInfo&, PlayerTable& players) { return world.load(players); });
    Input input;
    const auto advance = [&](Match::Stage stage) {
        for (int frame = 0; frame < 5000 && match.stage() != stage; ++frame) {
            input.milliseconds += 16;
            input.mouse.leftBefore = input.mouse.left;
            input.mouse.left = match.stage() == Match::Stage::leaderboard && !input.mouse.left;
            match.update(input, 1);
            if (match.players().state == TurnState::aiming) {
                match.giveUp();
            }
        }
        check(match.stage() == stage, "The game does not go on");
    };
    advance(Match::Stage::course);
    sound.play(kCourseSound, {true});
    match.restartHole();
    check(sound.playing.empty(), "A sound goes on when the course starts again");
    sound.play(kCourseSound, {true});
    advance(Match::Stage::fadeIn);
    check(!sound.playing.contains(kCourseSound), "A sound goes on after its course");
    advance(Match::Stage::course);
    check(sound.playing.empty(), "A sound goes on in the next course");
}

// The computer plays a whole game: the course has no hole, so that it gives up.
void testComputer() {
    World world;
    const std::vector<HoleInfo> holes = {{"A", "First", 3, 45}};
    const auto play = [&](std::uint32_t seed) {
        world.random = Random(seed);
        ComputerPlayer computer(seed);
        computer.setPatient(true);
        Match match(holes, {{"One", 1, Skill::beginner}}, GameMode::strokes, world.sound,
                    [&](const HoleInfo&, PlayerTable& players) { return world.load(players); });
        match.setQuickTransitions(true);
        computer.setCourse(
            [] {
                return std::make_unique<Rehearsal>(CourseData(makeCs()), Geometry(makeMod()),
                                                   1.0F, RehearsalOutput());
            },
            "A");
        Input input;
        std::vector<float> path;
        for (int frame = 0; frame < 60000 && match.stage() != Match::Stage::finished; ++frame) {
            input.milliseconds += 16;
            input.mouse.leftBefore = input.mouse.left;
            input.mouse.left = match.stage() == Match::Stage::leaderboard && !input.mouse.left;
            if (ComputerPlayer::plays(match)) {
                computer.update(match, input, 2, false);
                if (match.players().state == TurnState::turnEnd) {
                    path.push_back(match.course()->ball(1).position.x);
                }
            } else {
                match.update(input, 2);
            }
        }
        check(match.stage() == Match::Stage::finished, "The computer does not end the game");
        check(match.totalScore(1) == 16, "Wrong score of a computer that gives up");
        computer.leaveCourse();
        return path;
    };
    const std::vector<float> path = play(3);
    check(path.size() > 5, "The computer does not shoot");
    check(path == play(3), "The same seed gives another game");
}

void testRehearsal() {
    World world;
    const auto course = world.single();
    Rehearsal first(CourseData(makeCs()), Geometry(makeMod()), 1.0F, RehearsalOutput());
    first.copy(*course);
    check(first.reaches({0, 0, kGroundHeight + 0.5F}, {40, 0, kGroundHeight + 0.5F}),
          "Nothing is in the way");
    check(!first.reaches({0, 0, kGroundHeight + 0.5F}, {90, 0, kGroundHeight + 0.5F}),
          "The wall is not seen");
    const CourseMap map({{{0, 0, 5}, 3, 0}, {{40, 0, 5}, 1, 0}});
    const auto open = [](const Vec3&, const Vec3&) { return true; };
    const auto closed = [](const Vec3&, const Vec3&) { return false; };
    check(map.strokes({1, 0, 5}, open) < 2 && map.strokes({1, 0, 5}, closed) > 2.9F,
          "Wrong estimate of the strokes left");
}

void testHoleList() {
    Bytes bytes(0x34 * 2);
    bytes[0] = 'A';
    bytes[0x0c] = 'B';
    put(bytes, 0x2c, 3);
    put(bytes, 0x30, 45);
    const auto holes = parseHoleList(bytes);
    check(holes.size() == 2 && holes[0].file == "A" && holes[0].title == "B" &&
              holes[0].par == 3 && holes[0].parSeconds == 45,
          "Wrong list of holes");
}

}  // namespace

int main() {
    try {
        testRandom();
        testMouseTrail();
        testScript();
        testBall();
        testMovedFloor();
        testHeldBall();
        testBallCollision();
        testAim();
        testMatch(GameMode::strokes, 32);
        testMatch(GameMode::skins, 0);
        testMatch(GameMode::time, 198);
        testCourseSounds();
        testComputer();
        testRehearsal();
        testHoleList();
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Game tests passed\n";
    return 0;
}
