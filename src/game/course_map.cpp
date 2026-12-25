#include "game/course_map.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>
#include <utility>

namespace minigolf::game {
namespace {

constexpr float kCell = 6.0F;          // Side of the cubes that hold one place.
constexpr float kFarPlace = 60.0F;     // Distance that costs one more stroke.
constexpr float kHeightWeight = 3.0F;  // Another height is another road.
constexpr float kLongestLook = 60.0F;  // To a place that describes another one.
constexpr float kUnknown = 9.0F;       // Strokes when no way was found.
constexpr float kPenalty = 1.0F;
// Added to the strokes of a shot, divided by the share of those that do as well:
// a player does not aim exactly, nor finds the only good shot.
constexpr float kRarity = 0.005F;
constexpr int kDirections = 360;
constexpr float kPointerDistance = 60.0F;
constexpr int kSettlingTicks = 240;
constexpr int kRounds = 40;

using Cell = std::tuple<int, int, int>;

Cell cellOf(const Vec3& position) {
    const auto index = [](float value) { return static_cast<int>(std::floor(value / kCell)); };
    return {index(position.x), index(position.y), index(position.z)};
}

constexpr std::size_t kHole = std::numeric_limits<std::size_t>::max();

struct Road {
    std::size_t end = kHole;
    float cost = 0;  // Penalties.
};

struct Node {
    Vec3 position;
    std::uint32_t camera = 0;
    std::vector<Road> roads;
    float strokes = kUnknown;
    bool explored = false;
    float distance = 0;  // To the nearest explored place.
};

// Puts the ball of the player at rest on a place.
bool placeBall(Rehearsal& rehearsal, const Node& node) {
    Simulation& course = rehearsal.course();
    Ball& ball = course.currentBall();
    Vec3 position = node.position;
    position.z += 0.05F;
    course.placeBall(ball, position);
    ball.camera = node.camera;
    ball.cameraObject = 0;
    if (node.camera != 0) {
        course.selectCamera(node.camera);
    }
    for (int tick = 0; tick < kSettlingTicks && !ball.has(Ball::kResting); ++tick) {
        course.tick();
    }
    return ball.has(Ball::kResting) && !ball.has(Ball::kHoled) &&
           length(ball.position - node.position) < kCell;
}

class Explorer {
public:
    Explorer(const Rehearsal& start, const Exploration& options, const std::atomic<bool>& stop)
        : start_(start), options_(options), stop_(stop) {
        const Ball& ball = start.course().currentBall();
        addNode(ball.position, ball.camera != 0 ? ball.camera : start.course().camera());
    }

    void work(Rehearsal& ready, Rehearsal& trial, std::uint32_t seed) {
        const std::vector<float> powers = Simulation::barPowers();
        Random random(seed);
        while (!stop_) {
            Node node;
            std::size_t index = 0;
            {
                const std::lock_guard lock(mutex_);
                index = chooseNode();
                if (index == kHole) {
                    if (busy_ == 0) {
                        return;
                    }
                } else {
                    explore(index);
                    node = nodes_[index];
                    ++busy_;
                }
            }
            if (node.camera == 0) {
                std::this_thread::yield();
                continue;
            }
            ready.copy(start_);
            ready.players().active().strokes = std::max(ready.players().active().strokes, 1U);
            std::vector<std::pair<Rehearsal::Outcome, std::uint32_t>> outcomes;
            if (index == 0 || placeBall(ready, node)) {
                for (int shot = 0; shot < options_.shotsFromPlace && !stop_; ++shot) {
                    trial.copy(ready);
                    const double angle =
                        random.range(0, kDirections - 1) * 2 * 3.14159265358979 / kDirections;
                    const auto power = static_cast<std::size_t>(
                        random.range(0, static_cast<int>(powers.size()) - 1));
                    const Rehearsal::Outcome outcome =
                        trial.play({static_cast<float>(std::cos(angle)) * kPointerDistance,
                                    static_cast<float>(std::sin(angle)) * kPointerDistance,
                                    powers[power]});
                    if (outcome.settled) {
                        const std::uint32_t camera = trial.course().currentBall().camera;
                        outcomes.emplace_back(outcome,
                                              camera != 0 ? camera : trial.course().camera());
                    }
                }
            }
            const std::lock_guard lock(mutex_);
            for (const auto& [outcome, camera] : outcomes) {
                const std::size_t end = outcome.holed ? kHole : addNode(outcome.position, camera);
                if (end != index && (outcome.holed || end != kHole)) {
                    nodes_[index].roads.push_back(
                        {end, static_cast<float>(outcome.penalties) * kPenalty});
                }
            }
            --busy_;
        }
    }

    CourseMap finish() {
        std::vector<float> costs;
        for (int round = 0; round < kRounds; ++round) {
            for (Node& node : nodes_) {
                costs.clear();
                for (const Road& road : node.roads) {
                    costs.push_back(road.cost +
                                    (road.end == kHole ? 0 : nodes_[road.end].strokes));
                }
                std::sort(costs.begin(), costs.end());
                for (std::size_t rank = 0; rank < costs.size(); ++rank) {
                    const float share = static_cast<float>(rank + 1) /
                                        static_cast<float>(options_.shotsFromPlace);
                    node.strokes = std::min(node.strokes, 1 + costs[rank] + kRarity / share);
                }
            }
        }
        std::vector<CourseMap::Place> places;
        for (const Node& node : nodes_) {
            if (node.strokes < kUnknown) {
                places.push_back({node.position, node.strokes, node.camera});
            }
        }
        return CourseMap(std::move(places));
    }

private:
    // The place farthest from those already explored, to see all of the course
    // before its details; kHole if there is none left.
    std::size_t chooseNode() const {
        std::size_t chosen = kHole;
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            if (!nodes_[index].explored &&
                (chosen == kHole || nodes_[index].distance > nodes_[chosen].distance)) {
                chosen = index;
            }
        }
        return chosen;
    }

    void explore(std::size_t index) {
        nodes_[index].explored = true;
        for (Node& node : nodes_) {
            node.distance = std::min(node.distance,
                                     static_cast<float>(length(node.position -
                                                               nodes_[index].position)));
        }
    }

    // Returns kHole when there is no room for another place.
    std::size_t addNode(const Vec3& position, std::uint32_t camera) {
        const auto known = cells_.find(cellOf(position));
        if (known != cells_.end()) {
            return known->second;
        }
        if (nodes_.size() >= options_.mostPlaces) {
            return kHole;
        }
        Node node{position, camera, {}, kUnknown, false, std::numeric_limits<float>::max()};
        for (const Node& other : nodes_) {
            if (other.explored) {
                node.distance = std::min(
                    node.distance, static_cast<float>(length(other.position - position)));
            }
        }
        nodes_.push_back(std::move(node));
        cells_.emplace(cellOf(position), nodes_.size() - 1);
        return nodes_.size() - 1;
    }

    const Rehearsal& start_;
    const Exploration& options_;
    const std::atomic<bool>& stop_;
    std::mutex mutex_;
    std::vector<Node> nodes_;
    std::map<Cell, std::size_t> cells_;
    int busy_ = 0;
};

float distanceTo(const CourseMap::Place& place, const Vec3& position) {
    const float x = place.position.x - position.x;
    const float y = place.position.y - position.y;
    const float z = (place.position.z - position.z) * kHeightWeight;
    return std::sqrt(x * x + y * y + z * z);
}

}  // namespace

float CourseMap::strokes(const Vec3& position) const {
    float nearest = std::numeric_limits<float>::max();
    float result = kUnknown;
    for (const Place& place : places_) {
        const float distance = distanceTo(place, position);
        if (distance < nearest) {
            nearest = distance;
            result = place.strokes;
        }
    }
    return std::min(result + nearest / kFarPlace, kUnknown);
}

float CourseMap::strokes(const Vec3& position, const Reaches& reaches) const {
    constexpr std::size_t kMostTries = 24;
    const float sure = strokes(position);
    std::vector<std::pair<float, const Place*>> better;
    for (const Place& place : places_) {
        const float distance = distanceTo(place, position);
        const float total = place.strokes + distance / kFarPlace;
        if (total < sure && distance < kLongestLook) {
            better.emplace_back(total, &place);
        }
    }
    const std::size_t tries = std::min(better.size(), kMostTries);
    std::partial_sort(better.begin(), better.begin() + static_cast<std::ptrdiff_t>(tries),
                      better.end());
    for (std::size_t index = 0; index < tries; ++index) {
        if (reaches(position, better[index].second->position)) {
            return better[index].first;
        }
    }
    return sure;
}

CourseMap exploreCourse(const Rehearsal& start,
                        const std::function<std::unique_ptr<Rehearsal>()>& makeCopy,
                        const Exploration& options, const std::atomic<bool>& stop) {
    Explorer explorer(start, options, stop);
    // Made here: the files of a course are not to be read by several threads.
    std::vector<std::unique_ptr<Rehearsal>> copies;
    for (unsigned index = 0; index < 2 * std::max(options.threads, 1U); ++index) {
        copies.push_back(makeCopy());
    }
    std::vector<std::thread> threads;
    for (std::size_t index = 2; index < copies.size(); index += 2) {
        threads.emplace_back([&explorer, &copies, index] {
            explorer.work(*copies[index], *copies[index + 1],
                          static_cast<std::uint32_t>(index));
        });
    }
    explorer.work(*copies[0], *copies[1], 1);
    for (std::thread& thread : threads) {
        thread.join();
    }
    return explorer.finish();
}

}  // namespace minigolf::game
