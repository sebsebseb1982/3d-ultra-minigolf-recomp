#pragma once

#include "game/collision.hpp"
#include "game/course_data.hpp"
#include "game/geometry.hpp"
#include "game/input.hpp"
#include "game/players.hpp"
#include "game/random.hpp"
#include "game/sound_output.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace minigolf::game {

inline constexpr std::uint32_t kTicksPerSecond = 60;

// Thrown when a course script does what the original would only assert.
class ScriptError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Where a point of the course appears in the frame.
struct ScreenPoint {
    int x = 0;
    int y = 0;
    std::uint16_t depth = 0;
    float size = 0;  // Pixels covered by the length given to project().
    float exactX = 0;  // Before rounding (port addition).
    float exactY = 0;
};

struct Ball {
    enum Flag : std::uint32_t {
        kResting = 1,
        kHidden = 2,
        kPlaced = 4,  // Its position is final for this tick.
        kHoled = 0x10,
        kFrozen = 0x20,
        kNoShadow = 0x40,
        kBounced = 0x80,
        kTouching = 0x100,
        kNotMoving = kResting | kHidden | 8 | kFrozen,
    };
    struct Trigger {
        Contact contact;
        std::uint32_t animation = 0;
    };
    // Where the ball lay before each of the last shots.
    struct Rest {
        std::uint32_t flags = 0;
        Vec3 position;
        Vec3 normal;
        std::uint32_t camera = 0;
        std::uint32_t object = 0;  // What it lay on; 0 once that has moved.
        std::uint32_t total = 0;   // Strokes and penalties of the player.
    };
    struct TrailPoint {
        ScreenPoint place;
        int frame = 0;
        std::uint32_t tick = 0;
    };

    int index = 0;  // 1 to 4, also that of its player.
    std::uint32_t flags = 0;
    std::uint32_t cameraObject = 0;  // The object that chose the camera.
    std::uint32_t camera = 0;
    Vec3 position;
    int color = 0;
    // Rolling animation, updated when drawing.
    int frame = 7;
    int lastX = 0;
    int lastY = 0;
    std::size_t trailNext = 0;
    std::array<std::optional<TrailPoint>, 4> trail;

    std::uint32_t movingTicks = 0;
    Vec3 normalSpeed;  // Part of the velocity along the last contact normal.
    Vec3 velocity;
    Vec3 gravity;
    Vec3 lastVelocity;
    Contact contact;
    Contact surface;  // What the ball rolls on, if anything.
    Vec3 nextPosition;
    std::size_t triggerCount = 0;
    std::array<Trigger, 4> triggers;
    std::uint32_t stillTicks = 0;
    std::size_t restIndex = 0;
    std::array<Rest, 4> rests;

    bool has(std::uint32_t flag) const noexcept { return (flags & flag) != 0; }
};

struct Putter {
    enum class Phase { idle = 0, placing = 1, aiming = 2, power = 3, holding = 4, swing = 5,
                       cancel = 6 };
    enum class Mode { ready = 0, overview = 1, waitRelease = 2 };
    enum Flag : std::uint32_t { kShown = 1, kAimLine = 2, kTeeOutline = 4 };

    std::uint32_t barLeft = 0;   // Models of the power bar, chosen by scripts.
    std::uint32_t barRight = 0;
    Phase phase = Phase::idle;
    Mode mode = Mode::overview;
    bool realPutting = false;
    std::uint32_t flags = 0;
    Matrix orientation;
    float power = 0;  // Also the distance from the ball to the putter.
    float powerStep = 0;
    float releasedPower = 0;
    std::uint32_t timerStart = 0;
    std::uint32_t timerDuration = 0;
    float mouseX = 0;  // Position that sets the direction.
    float mouseY = 0;
    ScreenPoint ball;
    float computerPower = 0;  // Of the shot that the computer is making, or 0.
    float directionX = 0;  // Of the mouse movements in the real putting mode.
    float directionY = 0;
};

enum class Cursor { arrow, hand, wait, hidden };

struct Settings {
    bool optionalModels = true;
    std::int32_t targeting = 1;  // Read by scripts.
    bool announcer = true;
    bool ambientSounds = true;
    bool ballTrail = true;
    struct PlayerSettings {
        bool powerBar = true;     // Display of the power bar.
        bool barControl = true;   // Else the real putting mode.
        bool aimLine = false;
    };
    std::array<PlayerSettings, kMaximumPlayers + 1> players;
    bool longAimLine = false;  // Port addition, like the next one.
    bool preciseAim = false;   // Else the putter turns by steps of up to 3 degrees.
    // Frees a ball held by several moving objects, such as the two leaves of the
    // door of Jungle (port addition). In the original, no shot moves it any more.
    bool freeHeldBalls = false;
    // Scripts wait for the end of the sounds that were really played, which
    // depends on the volume and on the sound card. With this, they wait for all
    // of them, so that the course does the same on several computers.
    bool sameSounds = false;
};

// Whether the scenery hid the ball at each tick, which depends on the last
// picture that was drawn: kept by the computer of the player who plays, and
// replayed by those of the others (port addition).
struct SceneLog {
    static constexpr int kMost = 32;

    bool replayed = false;
    std::uint32_t hidden = 0;  // One bit for each time.
    int count = 0;             // Of those already kept or replayed.

    bool next(bool now) noexcept {
        const std::uint32_t bit = count < kMost ? std::uint32_t{1} << count : 0;
        ++count;
        if (!replayed && now) {
            hidden |= bit;
        }
        return replayed ? (hidden & bit) != 0 : now;
    }
};

// One course being played: the state that the original keeps in global
// variables between the loading of two CS files, and its rules.
//
// Functions mention the original they come from. The state is public to the
// renderer through const accessors.
class Simulation {
public:
    struct Dependencies {
        PlayerTable& players;
        const Settings& settings;
        SoundOutput& sound;
        Random& random;
        MouseTrail& mouseTrail;
    };

    Simulation(CourseData data, Geometry geometry, float putterThickness,
               const Dependencies& dependencies);
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    // To be called once per displayed frame, before its ticks.
    // menuUsed tells that the click went to the menu instead of the course.
    void updateInput(const Input& input, bool menuUsed = false);
    void tick();
    // Takes the state of another simulation of the same course, but not what it
    // was built with: the players are to be copied too (port addition).
    void copyState(const Simulation& other);
    // Shoots like a player who holds the button, with the pointer at a place of
    // the frame, until the power reaches the given one. False if the putter is
    // not ready (port addition).
    bool startComputerShot(float mouseX, float mouseY, float power);
    // Whether nothing would stop a ball that goes straight from a place to
    // another, a little above the ground (port addition).
    bool reaches(const Vec3& from, const Vec3& to);
    // The powers at which the button can be released, tick after tick.
    static std::vector<float> barPowers();
    // Prepares the balls and the putter for the current player's turn.
    void startTurn();
    // Depths of the last displayed frame, to know whether the ball is hidden.
    void setSceneDepth(const std::vector<std::uint16_t>* depth) noexcept { sceneDepth_ = depth; }
    // Must stay valid until the next call (port addition).
    void setSceneLog(SceneLog* log) noexcept { sceneLog_ = log; }

    std::uint32_t ticks() const noexcept { return clock_; }
    std::uint32_t camera() const noexcept { return camera_; }
    // Incremented when the camera is selected again, even the same one.
    std::uint32_t cameraChanges() const noexcept { return cameraChanges_; }
    const CourseData& data() const noexcept { return data_; }
    const Geometry& geometry() const noexcept { return geometry_; }
    const Putter& putter() const noexcept { return putter_; }
    const Ball& ball(int index) const { return balls_.at(static_cast<std::size_t>(index)); }
    Ball& ball(int index) { return balls_.at(static_cast<std::size_t>(index)); }
    Ball& currentBall() { return ball(players_.current); }
    const Ball& currentBall() const { return ball(players_.current); }
    const PlayerTable& players() const noexcept { return players_; }
    const Settings& settings() const noexcept { return settings_; }
    Cursor cursor() const noexcept { return cursor_; }
    // True once after the pointer has to return to the center of the window.
    bool takePointerReset() noexcept;
    bool showsCameraName() const noexcept { return cameraNameShown_; }

    // Set by scripts (FUN_004116d0): messages and turn control.
    enum Flag : std::uint32_t {
        kPlayerName = 1,  // Shows the name of the current player.
        kPenalty = 2,     // Shows "Penalty Stroke".
        kTurnStart = 4,
        kBusy = 0x10,     // The turn cannot end.
        kLeftClick = 0x20,
        kRightClick = 0x40,
    };
    std::uint32_t flags() const noexcept { return flags_; }
    void clearFlags(std::uint32_t flags) noexcept { flags_ &= ~flags; }
    void setFlags(std::uint32_t flags) noexcept { flags_ |= flags; }

    bool selectCamera(std::int64_t camera);  // FUN_0040f9d0
    // Changes how the current player shoots.
    void setRealPutting(bool real) noexcept { putter_.realPutting = real; }
    void setTracking(bool tracking) noexcept { tracking_ = tracking; }
    void returnCamera();                     // FUN_0040fb50
    bool project(const Vec3& point, float size, ScreenPoint& result) const;
    bool unproject(double x, double y, std::uint16_t depth, Vec3& result) const;
    Vec3 objectCenter(std::uint32_t object) const;  // FUN_0041c4f0

    // The path of the ball if it were hit now, bounces included; empty when
    // it is not to be drawn (FUN_0042f4d0 and FUN_00430fc0).
    std::vector<ScreenPoint> aimLine();
    // The center, then the edge of the shadow of a ball (FUN_00419020).
    std::optional<std::array<ScreenPoint, 9>> ballShadow(const Ball& ball);

    // Actions of the game's menu.
    bool undoShot(Ball& ball);     // FUN_0041ad70
    void restBall(Ball& ball);     // FUN_0041ab20
    void placeBall(Ball& ball, const Vec3& position);  // FUN_0041a920
    void shoot(Ball& ball, const Vec3& velocity);      // FUN_0041aea0
    // Velocity of a shot toward the opposite of a point of the frame
    // (FUN_0042ed00).
    Vec3 shotVelocity(float mouseX, float mouseY, float power);
    // The quadrilateral of the tee in the frame, if it is visible.
    std::optional<std::array<ScreenPoint, 4>> teeOutline() const;  // FUN_00425ac0

private:
    // script.cpp
    void runScript(std::uint32_t offset);
    std::uint32_t statement(std::uint32_t offset, std::uint32_t breakTarget);
    std::int32_t evaluate(std::int32_t expression);
    void applyOperator(std::uint16_t code, std::vector<std::int32_t>& stack);
    std::int32_t call(std::uint16_t code, std::int32_t* arguments);
    Vec3 pointAt(std::uint32_t reference);
    std::int32_t gameProperty(std::int32_t property) const;
    void setGameProperty(std::int32_t property, std::int32_t value);
    Ball& scriptBall();
    int scriptBallIndex() const;
    std::int32_t callGadget(std::int32_t gadget, const std::array<std::int32_t, 16>& arguments);
    std::int32_t holeGadget(std::int32_t argument);
    void tickGadgets();

    // course_state.cpp: objects, animations, models, sounds and cameras.
    CourseObject& object(std::int32_t index);
    CourseAnimation& animation(std::int32_t index);
    CourseModel& model(std::int32_t index);
    CourseSound& sound(std::int32_t index);
    std::int32_t objectProperty(std::int32_t index, std::int32_t property);
    void setObjectProperty(std::int32_t index, std::int32_t property, std::int32_t value);
    void setObjectState(CourseObject& object, std::int32_t state);
    void nextObjectState(CourseObject& object);
    void wakeBalls(std::uint32_t object);
    void triggerObject(std::uint32_t object);
    std::int32_t animationProperty(std::int32_t index, std::int32_t property);
    void startAnimation(std::uint32_t index);
    void runAnimation(std::uint32_t index);
    std::int32_t modelProperty(std::int32_t index, std::int32_t property);
    void setModelProperty(std::int32_t index, std::int32_t property, std::int32_t value);
    void setModelState(CourseModel& model, std::int32_t state);
    void nextModelState(CourseModel& model);
    void hideModel(std::uint32_t index);
    std::int32_t soundProperty(std::int32_t index, std::int32_t property);
    void setSoundProperty(std::int32_t index, std::int32_t property, std::int32_t value);
    void playSound(std::int32_t index, const SoundParameters* parameters);
    void stopSound(std::int32_t index);
    void tickSounds();
    void placeSound(const Vec3& position, SoundParameters& parameters) const;
    const SoundParameters& soundAt(const Vec3& position);
    void tickCamera();
    bool hiddenByScenery(const ScreenPoint& place) const;

    // ball.cpp
    void resetBalls();
    void placeAllBalls(std::uint32_t object);
    bool dropBall(Ball& ball);
    bool moveRestingBall(Ball& ball, const Vec3& position);
    bool returnBall(Ball& ball);
    void wakeBall(Ball& ball);
    void pushBall(Ball& ball, const Vec3& velocity);
    void setBallVelocity(Ball& ball, const Vec3& velocity);
    void addTrigger(Ball& ball, const Contact& contact);
    void removeNormalSpeed(Ball& ball, const Vec3& normal);
    void limitSpeed(Ball& ball, float time);
    bool startRolling(Ball& ball);
    static bool bounces(const Ball& ball);
    bool bounce(Ball& ball);
    std::vector<std::uint32_t> objectsHolding(const Ball& ball);
    void roll(Ball& ball);
    void moveBall(Ball& ball);
    bool collideBalls(Ball& first, Ball& second);
    void finishMove(Ball& ball);
    void tickBalls();
    std::int32_t ballProperty(const Ball& ball, std::int32_t property) const;
    void setBallProperty(Ball& ball, std::int32_t property, std::int32_t value);

    // putter.cpp
    void resetPutter();
    void updatePutter(const Input& input, bool menuUsed);
    void updateBarControl(const Mouse& mouse);
    void updateRealPutting(const Mouse& mouse);
    void placeOnTee(const Mouse& mouse);
    void tickPutter();
    void tickBarControl();
    void tickRealPutting();
    void captureMouse(const Mouse& mouse);
    void restartAiming();
    void hidePowerBar();
    void showPowerBar();
    void orientPutter();
    void startTimer(std::uint32_t duration);
    bool timerElapsed() const;
    float restingDistance() const;
    Vec3 aimDirection(float mouseX, float mouseY, float distance);

    PlayerTable& players_;
    const Settings& settings_;
    SoundOutput& output_;
    Random& random_;
    MouseTrail& mouseTrail_;

    CourseData data_;
    Geometry geometry_;
    Collider collider_;
    float putterThickness_;

    std::uint32_t clock_ = 0;        // Ticks since the course was loaded.
    std::uint32_t flags_ = 0;
    std::uint32_t scriptTicks_ = 0;
    std::uint32_t animationTicks_ = 0;
    std::uint32_t soundTicks_ = 0;
    std::uint32_t currentAnimation_ = 0;
    int nesting_ = 0;
    int expressionDepth_ = 0;
    std::uint32_t camera_ = 1;
    std::uint32_t cameraChanges_ = 0;
    bool tracking_ = false;  // The camera follows the current ball.
    std::uint32_t startObject_ = 0;  // Where the ball can be placed before the first shot.
    std::uint32_t fallAnimation_ = 0;
    std::array<Ball, kMaximumPlayers + 1> balls_;
    int simulatedBall_ = 0;  // The ball being moved, or 0.
    Putter putter_;
    std::int32_t scriptVolume_ = 100;
    SoundParameters defaultSound_;
    std::vector<std::uint32_t> playingSounds_;
    // The ball that circled the hole, until its sound is played.
    int lipBall_ = 0;
    std::uint32_t lipTick_ = 0;
    const std::vector<std::uint16_t>* sceneDepth_ = nullptr;
    SceneLog* sceneLog_ = nullptr;
    Cursor cursor_ = Cursor::arrow;
    bool pointerReset_ = false;
    int mouseX_ = 320;
    int mouseY_ = 240;
    std::uint32_t inputTime_ = 0;
    bool cameraNameShown_ = false;
    std::uint32_t cameraNameTick_ = 0;
};

}  // namespace minigolf::game
