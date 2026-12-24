// The interpreter of the scripts of CS files.
#include "game/simulation.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace minigolf::game {
namespace {

constexpr int kMaximumNesting = 20;        // Asserted by FUN_004103f0.
constexpr int kMaximumIterations = 500;    // Asserted by FUN_00411190.
constexpr int kMaximumExpressionDepth = 64;
constexpr int kMaximumStatements = 1'000'000;
constexpr std::int32_t kLipDuration = 20;  // Ticks.
constexpr float kMilli = 0.001F;
constexpr float kLipPull = 0.1F;

std::int32_t add(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}
std::int32_t subtract(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) - static_cast<std::uint32_t>(b));
}
std::int32_t multiply(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}

std::int32_t binaryOperator(std::uint16_t code, std::int32_t left, std::int32_t right) {
    const auto shift = static_cast<std::uint32_t>(right) & 0x1f;
    switch (code) {
        case 0x2012: return add(left, right);
        case 0x2022: return subtract(left, right);
        case 0x2032: return multiply(left, right);
        case 0x2042:
        case 0x2052:
            if (right == 0) {
                throw ScriptError("Division by zero");
            }
            if (right == -1) {  // Avoids the overflow of the lowest integer.
                return code == 0x2042 ? subtract(0, left) : 0;
            }
            return code == 0x2042 ? left / right : left % right;
        case 0x2062: return left & right;
        case 0x2072: return left ^ right;
        case 0x2082: return left | right;
        case 0x2092: return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) << shift);
        case 0x20a2: return left >> shift;
        case 0x3012: return left < right;
        case 0x3022: return left <= right;
        case 0x3032: return left > right;
        case 0x3042: return left >= right;
        case 0x3052: return left == right;
        case 0x3062: return left != right;
        case 0x4012: return left != 0 && right != 0;
        case 0x4022: return left != 0 || right != 0;
        default: throw ScriptError("Unknown operator " + std::to_string(code));
    }
}

std::int32_t unaryOperator(std::uint16_t code, std::int32_t value) {
    switch (code) {
        case 0x1011: return subtract(0, value);
        case 0x1021: return ~value;
        case 0x1031: return value == 0;
        default: throw ScriptError("Unknown operator " + std::to_string(code));
    }
}

std::int32_t thousandths(float value) { return truncate(double{value} * 1000.0F); }

Vec3 vectorArgument(const std::array<std::int32_t, 16>& arguments) {
    return makeVec3(double(arguments[1]) * kMilli, double(arguments[2]) * kMilli,
                    double(arguments[3]) * kMilli);
}

}  // namespace

// FUN_004110e0. Offset 0 stands for the end of a script.
void Simulation::runScript(std::uint32_t offset) {
    int statements = 0;
    while (offset != 0) {
        offset = statement(offset, 0);
        if (++statements > kMaximumStatements) {
            throw ScriptError("Endless script");
        }
    }
}

// FUN_00411190: runs a statement and returns the offset of the next one.
//
// The loops below run until a given offset is reached, exactly as in the
// original: leaving a block with "break" therefore runs what follows from
// inside the loop of the block that contained it.
std::uint32_t Simulation::statement(std::uint32_t offset, std::uint32_t breakTarget) {
    const std::uint16_t code = data_.word(offset);
    std::uint32_t next = offset + 2 + (code & 0xf) * 2U;
    const auto operand = [&](std::uint32_t index) { return data_.word(offset + 2 + index * 2); };
    const auto target = [&](std::uint32_t index) { return data_.code(operand(index)); };
    switch (code) {
        case 0x13: {  // if (0) ... else at (1) ... end at (2)
            const std::uint32_t elseOffset = target(1);
            const std::uint32_t endOffset = target(2);
            if (evaluate(operand(0)) == 0) {
                next = elseOffset;
                while (next != 0 && next != endOffset) {
                    next = statement(next, breakTarget);
                }
                return next;
            }
            while (next != 0 && next != elseOffset) {
                next = statement(next, breakTarget);
            }
            return next != 0 ? endOffset : 0;
        }
        case 0x22: {  // switch (0) with the table at (1)
            const std::int32_t value = evaluate(operand(0));
            const std::uint32_t table = target(1);
            const std::uint32_t count = data_.word(table);
            const std::uint32_t cases = table + 4;
            const std::uint32_t values = cases + count * 2;
            const std::uint32_t endOffset = values + count * 2;
            next = data_.code(data_.word(table + 2));
            for (std::uint32_t index = 0; index < count; ++index) {
                if (value == evaluate(data_.word(values + index * 2))) {
                    next = data_.code(data_.word(cases + index * 2));
                    break;
                }
            }
            while (next != 0 && next != endOffset) {
                next = statement(next, endOffset);
            }
            return next;
        }
        case 0x32: {  // while (0) ... end at (1)
            const std::uint32_t endOffset = target(1);
            for (int iteration = 1; evaluate(operand(0)) != 0; ++iteration) {
                if (iteration >= kMaximumIterations) {
                    throw ScriptError("Endless loop");
                }
                const std::uint32_t body = next;
                while (next != 0) {
                    next = statement(next, endOffset);
                    if (next == body) {
                        break;
                    }
                }
            }
            return endOffset;
        }
        case 0x40: return breakTarget;
        case 0x50: return 0;
        case 0x61: return target(0);
        case 0x71: evaluate(operand(0)); return next;
        default: throw ScriptError("Unknown statement " + std::to_string(code));
    }
}

// FUN_00412380.
std::int32_t Simulation::evaluate(std::int32_t expression) {
    if (expression == 0) {
        return 0;
    }
    std::uint32_t offset = data_.expression(static_cast<std::uint32_t>(expression));
    const std::uint16_t count = data_.word(offset);
    const std::uint16_t operators = data_.word(offset + 2);
    if (count == 0) {
        return static_cast<std::int16_t>(operators);
    }
    if (++expressionDepth_ > kMaximumExpressionDepth) {
        throw ScriptError("Endless expression");
    }
    std::vector<std::int32_t> stack;
    for (std::uint32_t index = 0; index < count; ++index) {
        const std::uint16_t word = data_.word(offset + 4 + index * 2);
        // The mask has 16 bits: later words are always literals.
        if (index < 16 && ((operators >> index) & 1) != 0) {
            applyOperator(word, stack);
        } else {
            stack.push_back(static_cast<std::int16_t>(word));
        }
    }
    --expressionDepth_;
    if (stack.size() != 1) {
        throw ScriptError("Unbalanced expression");
    }
    return stack.back();
}

// FUN_00411f50. The back of the vector is the top of the original stack.
void Simulation::applyOperator(std::uint16_t code, std::vector<std::int32_t>& stack) {
    const auto pop = [&stack] {
        if (stack.empty()) {
            throw ScriptError("Empty stack");
        }
        const std::int32_t value = stack.back();
        stack.pop_back();
        return value;
    };
    // Removes the arguments of a call; the first is the last one pushed.
    const auto popArguments = [&](std::uint16_t callCode) {
        std::array<std::int32_t, 16> arguments{};
        for (std::size_t index = 0; index < (callCode & 0xfU); ++index) {
            arguments[index] = pop();
        }
        return arguments;
    };
    switch (code & 0xf000) {
        case 0x1000: stack.push_back(unaryOperator(code, pop())); return;
        case 0x2000:
        case 0x3000:
        case 0x4000: {
            const std::int32_t right = pop();
            const std::int32_t left = pop();
            stack.push_back(binaryOperator(code, left, right));
            return;
        }
        case 0x5000: {  // A call for one item of an array, or for each of them.
            const std::int32_t itemExpression = pop();
            const auto callCode = static_cast<std::uint16_t>(pop());
            auto arguments = popArguments(callCode);
            const CourseData::Array array = data_.array(static_cast<std::uint32_t>(arguments[0]));
            std::int32_t result = 0;
            if (itemExpression == 0) {
                for (std::int32_t item = 0; item < array.count; ++item) {
                    arguments[0] = data_.arrayItem(std::int64_t{array.first} + item);
                    auto copy = arguments;
                    const std::int32_t value = call(callCode, copy.data());
                    if (result == 0) {
                        result = value;
                    }
                }
            } else {
                const std::int32_t item = evaluate(itemExpression);
                if (item >= 0 && item < array.count) {
                    arguments[0] = data_.arrayItem(std::int64_t{array.first} + item);
                    result = call(callCode, arguments.data());
                }
            }
            stack.push_back(result);
            return;
        }
        default: {
            auto arguments = popArguments(code);
            stack.push_back(call(code, arguments.data()));
        }
    }
}

// FUN_00411860. The low digit of a code is the number of its arguments.
std::int32_t Simulation::call(std::uint16_t code, std::int32_t* arguments) {
    const std::int32_t first = arguments[0];
    const std::int32_t second = arguments[1];
    const std::int32_t third = arguments[2];
    switch (code) {
        case 0x6012: return objectProperty(first, second);
        case 0x6023: setObjectProperty(first, third, second); return 0;
        case 0x6031: return first;
        case 0x6041: nextObjectState(object(first)); return 0;
        case 0x7011: return ballProperty(scriptBall(), first);
        case 0x7022: setBallProperty(scriptBall(), second, first); return 0;
        case 0x7030: return 0;
        case 0x7041: placeBall(scriptBall(), pointAt(static_cast<std::uint32_t>(first))); return 0;
        case 0x8012:
            if (second == 400) {
                return first == static_cast<std::int32_t>(camera_);
            }
            return second == 401
                       ? static_cast<std::int32_t>(
                             data_.cameras.at(static_cast<std::uint32_t>(first)).id)
                       : 0;
        case 0x8023: return 0;
        case 0x8031:
            if (selectCamera(first)) {
                tracking_ = false;
            }
            return 0;
        case 0x9012: return animationProperty(first, second);
        case 0x9023:
            if (third == 501) {
                std::uint32_t& flags = animation(first).flags;
                flags = second != 0 ? flags | CourseAnimation::kPaused
                                    : flags & ~std::uint32_t{CourseAnimation::kPaused};
            }
            return 0;
        case 0x9031: startAnimation(static_cast<std::uint32_t>(first)); return 0;
        case 0x9041:
            animation(first).flags &= ~std::uint32_t{CourseAnimation::kActive};
            return 0;
        case 0xa012: return modelProperty(first, second);
        case 0xa023: setModelProperty(first, third, second); return 0;
        case 0xa031: nextModelState(model(first)); return 0;
        case 0xa042: {
            CourseModel& target = model(first);
            if (target.priority != 0) {
                target.position = pointAt(static_cast<std::uint32_t>(second));
                target.flags |= CourseModel::kPositioned;
            }
            return 0;
        }
        case 0xb012: return soundProperty(first, second);
        case 0xb023: setSoundProperty(first, third, second); return 0;
        case 0xb031: playSound(first, nullptr); return 0;
        case 0xb041: stopSound(first); return 0;
        case 0xb052:
            sound(first).flags |= CourseSound::kPositional;
            sound(first).point = static_cast<std::uint32_t>(second);
            return 0;
        case 0xc011: return data_.variables.at(static_cast<std::uint32_t>(first));
        case 0xc022: data_.variables.at(static_cast<std::uint32_t>(first)) = second; return 0;
        case 0xf011: return gameProperty(first);
        case 0xf022: setGameProperty(second, first); return 0;
        case 0xf031:
            return first < 2 ? 0
                             : static_cast<std::int32_t>(random_.next() %
                                                         static_cast<std::uint32_t>(first));
        case 0xf040: returnCamera(); return 0;
        default: break;
    }
    if ((code & 0xfff0) == 0xf050 && (code & 0xf) != 0) {
        // The gadget is the first argument written; the others follow it.
        const int count = (code & 0xf) - 1;
        std::array<std::int32_t, 16> others{};
        for (int index = 0; index < count; ++index) {
            others[static_cast<std::size_t>(index)] = arguments[count - 1 - index];
        }
        return callGadget(arguments[count], others);
    }
    if ((code & 0xfff0) == 0xf060) {
        return 0;
    }
    throw ScriptError("Unknown call " + std::to_string(code));
}

int Simulation::scriptBallIndex() const {
    const int ball = data_.animations.at(currentAnimation_).ball;
    return currentAnimation_ != 0 && ball != 0 ? ball : players_.current;
}

// FUN_00411110.
Ball& Simulation::scriptBall() { return ball(scriptBallIndex()); }

// FUN_00411130.
Vec3 Simulation::pointAt(std::uint32_t reference) {
    if ((reference & 0x8000) == 0) {
        return data_.points.at(reference);
    }
    const std::int32_t target = evaluate(static_cast<std::int32_t>(reference & 0x7fff));
    return target == 0 ? scriptBall().position
                       : objectCenter(static_cast<std::uint32_t>(target));
}

// FUN_00411560.
std::int32_t Simulation::gameProperty(std::int32_t property) const {
    const Player& player = players_.active();
    const auto hole = static_cast<std::size_t>(players_.hole);
    const auto flag = [this](std::uint32_t mask) { return (flags_ & mask) != 0 ? 1 : 0; };
    switch (property) {
        case 100: return players_.count;
        case 101: return players_.current;
        case 102: return players_.count > 1;
        case 103: return static_cast<std::int32_t>(scriptTicks_);
        case 104: return tracking_;
        case 105: return static_cast<std::int32_t>(player.strokes);
        case 106: return putter_.mode == Putter::Mode::overview;
        case 107: return flag(kBusy);
        case 108: return static_cast<std::int32_t>(data_.cameras[camera_].id);
        case 109: return settings_.targeting;
        case 112: return static_cast<std::int32_t>(player.records.at(hole).strokes);
        case 113: return static_cast<std::int32_t>(player.records.at(hole).rounds);
        case 114: return player.color;
        case 115: return flag(kPlayerName);
        case 116: return flag(kTurnStart);
        case 117: return static_cast<std::int32_t>(players_.mode);
        case 118: return flag(kPenalty);
        case 119: return flag(kLeftClick);
        case 120: return flag(kRightClick);
        default: return 0;
    }
}

// FUN_004116d0.
void Simulation::setGameProperty(std::int32_t property, std::int32_t value) {
    const auto flag = [&](std::uint32_t mask) {
        flags_ = value != 0 ? flags_ | mask : flags_ & ~mask;
    };
    const auto index = [value](std::size_t tableSize) {
        return static_cast<std::uint32_t>(
            std::clamp(value, 0, static_cast<std::int32_t>(tableSize) - 1));
    };
    switch (property) {
        case 104: tracking_ = value != 0; break;
        case 107: flag(kBusy); break;
        case 108:
            if (selectCamera(value)) {
                tracking_ = false;
            }
            break;
        case 110: putter_.barLeft = index(data_.models.size()); break;
        case 111: putter_.barRight = index(data_.models.size()); break;
        case 115: flag(kPlayerName); break;
        case 116: flag(kTurnStart); break;
        case 118: flag(kPenalty); break;
        case 119: flag(kLeftClick); break;
        case 120: flag(kRightClick); break;
        case 121: fallAnimation_ = index(data_.animations.size()); break;
        default: break;
    }
}

// The native functions of the table at 0x458918.
std::int32_t Simulation::callGadget(std::int32_t gadget,
                                    const std::array<std::int32_t, 16>& arguments) {
    if (gadget == 1) {
        return holeGadget(arguments[0]);
    }
    if (gadget < 1 || gadget > 4) {
        return 0;
    }
    Ball& target = scriptBall();
    if (gadget == 4) {
        return returnBall(target);
    }
    const std::int32_t operation = arguments[0];
    if (gadget == 2) {  // FUN_00410a00
        const Vec3& velocity = target.velocity;
        switch (operation) {
            case 0: return std::abs(thousandths(velocity.x));
            case 1: return std::abs(thousandths(velocity.y));
            case 2: return std::abs(thousandths(velocity.z));
            case 3: setBallVelocity(target, vectorArgument(arguments)); return 0;
            case 4: pushBall(target, vectorArgument(arguments)); return 0;
            case 5: return thousandths(velocity.x);
            case 6: return thousandths(velocity.y);
            case 7: return thousandths(velocity.z);
            default: return 0;
        }
    }
    switch (operation) {  // 0x41e280
        case 3: placeBall(target, vectorArgument(arguments)); return 0;
        case 4: placeBall(target, target.position + vectorArgument(arguments)); return 0;
        case 5: return thousandths(target.position.x);
        case 6: return thousandths(target.position.y);
        case 7: return thousandths(target.position.z);
        case 8: return thousandths(target.nextPosition.x);
        default: return 0;
    }
}

// FUN_00413670: 0 when the ball falls in, anything else when it touches the
// edge of the hole.
std::int32_t Simulation::holeGadget(std::int32_t argument) {
    Ball& target = scriptBall();
    if (target.has(Ball::kHoled)) {
        return 0;
    }
    if (argument == 0) {
        lipBall_ = 0;
        output_.play(1, soundAt(target.contact.point));
        const SoundParameters& parameters = soundAt(target.contact.point);
        output_.play(static_cast<int>(random_.next() % 3) + 5, parameters);
        target.flags |= Ball::kHoled;
        restBall(target);
        return 1;
    }
    const bool started = lipBall_ == target.index;
    lipBall_ = target.index;
    lipTick_ = clock_;
    if (started || target.contact.object == 0) {
        return 0;
    }
    const Vec3& center = data_.objects.at(target.contact.object).center;
    const Vec3 pull = makeVec3(double{center.x} - target.position.x,
                               double{center.y} - target.position.y,
                               double{target.position.z} + kLipPull - target.position.z);
    const auto distance = static_cast<float>(length(pull));
    if (distance != 0) {
        const auto scale = static_cast<float>(1.0F / double{distance});
        pushBall(target, makeVec3(double{pull.x} * scale * kLipPull,
                                  double{pull.y} * scale * kLipPull,
                                  double{pull.z} * scale * kLipPull));
    }
    return 0;
}

// 0x413840.
void Simulation::tickGadgets() {
    if (lipBall_ != 0 && clock_ - lipTick_ >= static_cast<std::uint32_t>(kLipDuration)) {
        output_.play(random_.range(3, 4), SoundParameters{});
        lipBall_ = 0;
    }
}

// FUN_004103f0.
void Simulation::runAnimation(std::uint32_t index) {
    CourseAnimation& state = data_.animations[index];
    if ((state.flags & CourseAnimation::kActive) == 0 ||
        (state.flags & CourseAnimation::kPaused) != 0 || animationTicks_ < state.nextTick) {
        return;
    }
    if (++nesting_ > kMaximumNesting) {
        throw ScriptError("Animations nested too deeply");
    }
    const std::uint32_t caller = currentAnimation_;
    currentAnimation_ = index;
    runScript(data_.code(state.script));
    currentAnimation_ = caller;
    --nesting_;
    state.nextTick = state.period + animationTicks_;
    if (++state.frame >= state.frameCount) {
        if (++state.repeat >= state.repeatCount && state.repeatCount != 0) {
            state.flags &= ~std::uint32_t{CourseAnimation::kActive};
        } else {
            state.frame = 0;
        }
    }
}

// FUN_00410370.
void Simulation::startAnimation(std::uint32_t index) {
    CourseAnimation& state = data_.animations.at(index);
    if ((state.flags & CourseAnimation::kActive) != 0 || state.frameCount == 0) {
        return;
    }
    state.nextTick = 0;
    state.frame = 0;
    state.flags = CourseAnimation::kActive;
    state.repeat = 0;
    if (currentAnimation_ != 0) {
        const CourseAnimation& caller = data_.animations[currentAnimation_];
        state.ball = caller.ball;
        state.object = caller.object;
    } else {
        state.ball = simulatedBall_;
        state.object = simulatedBall_ != 0 ? ball(simulatedBall_).contact.object : 0;
    }
    runAnimation(index);
}

}  // namespace minigolf::game
