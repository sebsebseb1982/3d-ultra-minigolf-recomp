#include "computer_check.hpp"

#include "engine/course.hpp"
#include "game/computer_player.hpp"
#include "game/match.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {

using namespace minigolf;

constexpr int kMostFrames = 60'000;
constexpr int kTicksPerFrame = 2;
constexpr std::uint32_t kFrameMilliseconds = 32;

float putterThickness(const engine::ResourceManager& resources) {
    const game::Geometry putter(resources.read("P0.MOD"));
    const auto& shape = putter.objects().at(0);
    return shape.box.high.x - shape.box.low.x;
}

std::vector<game::HoleInfo> chooseHoles(const engine::ResourceManager& resources,
                                        const std::vector<std::string>& names) {
    auto holes = game::parseHoleList(resources.read("HOLE.INF"));
    std::erase_if(holes, [&](const game::HoleInfo& hole) {
        return !names.empty() && std::find(names.begin(), names.end(), hole.file) == names.end();
    });
    return holes;
}

// A course with its files, for one thread.
class Table {
public:
    Table(const std::filesystem::path& gameDirectory, const game::HoleInfo& hole, float thickness)
        : hole_(hole), cs_(), thickness_(thickness) {
        const engine::Course files(gameDirectory, hole.file);
        cs_ = files.read(".CS");
        mod_ = files.read(".MOD");
        settings_.preciseAim = true;  // As in the enhanced version.
        settings_.freeHeldBalls = true;
    }

    std::unique_ptr<game::Rehearsal> makeRehearsal() const {
        return std::make_unique<game::Rehearsal>(game::CourseData(cs_), game::Geometry(mod_),
                                                 thickness_, game::RehearsalOutput());
    }

    // Plays until the player can aim, or until the end if there is a computer.
    // Returns nothing when the game does not end.
    std::unique_ptr<game::Match> play(game::Skill skill, std::uint32_t seed) {
        random_ = game::Random(seed);
        game::ComputerPlayer computer(seed);
        computer.setPatient(true);
        auto match = std::make_unique<game::Match>(
            std::vector{hole_}, std::vector<game::Match::Entrant>{{"One", 1, skill}},
            game::GameMode::strokes, sound_,
            [this](const game::HoleInfo&, game::PlayerTable& players) {
                return std::make_unique<game::Simulation>(
                    game::CourseData(cs_), game::Geometry(mod_), thickness_,
                    game::Simulation::Dependencies{players, settings_, sound_, random_, trail_});
            });
        if (skill != game::Skill::human) {
            computer.setCourse([this] { return makeRehearsal(); }, hole_.file);
        }
        game::Input input;
        input.mouse.x = 0;  // Far from the ball.
        input.mouse.y = 479;
        for (int frame = 0; frame < kMostFrames; ++frame) {
            input.mouse.leftBefore = input.mouse.left;
            input.milliseconds += kFrameMilliseconds;
            if (match->stage() == game::Match::Stage::finished) {
                return match;
            }
            if (game::ComputerPlayer::plays(*match)) {
                computer.update(*match, input, kTicksPerFrame, false);
                continue;
            }
            input.mouse.left = match->stage() == game::Match::Stage::leaderboard &&
                               !input.mouse.leftBefore;
            if (match->course() != nullptr &&
                match->players().state == game::TurnState::aiming) {
                const auto mode = match->course()->putter().mode;
                if (mode == game::Putter::Mode::ready) {
                    return match;
                }
                input.mouse.left = mode == game::Putter::Mode::overview;
            }
            match->update(input, kTicksPerFrame);
        }
        return nullptr;
    }

private:
    game::HoleInfo hole_;
    std::vector<std::uint8_t> cs_;
    std::vector<std::uint8_t> mod_;
    float thickness_;
    game::Settings settings_;
    game::SilentOutput sound_;
    game::Random random_{1};
    game::MouseTrail trail_;
};

// Calls work for each number, in several threads.
void forEach(std::size_t count, const std::function<void(std::size_t)>& work) {
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> threads;
    const std::size_t most = std::max(1U, std::thread::hardware_concurrency() / 2);
    for (std::size_t index = 0; index < std::min(count, most); ++index) {
        threads.emplace_back([&] {
            for (std::size_t item = 0; (item = next++) < count;) {
                work(item);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
}

// Leaves out the places that the others already describe.
std::vector<game::CourseMap::Place> usefulPlaces(const game::CourseMap& map) {
    constexpr float kTolerance = 0.2F;
    auto places = map.places();
    std::stable_sort(places.begin(), places.end(),
                     [](const auto& a, const auto& b) { return a.strokes < b.strokes; });
    std::vector<game::CourseMap::Place> kept;
    std::vector<bool> used(places.size(), false);
    // A place kept later may become the nearest one of a place left out before.
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t index = 0; index < places.size(); ++index) {
            const auto& place = places[index];
            if (!used[index] && (kept.empty() || std::abs(game::CourseMap(kept).strokes(
                                                              place.position) -
                                                          place.strokes) > kTolerance)) {
                kept.push_back(place);
                used[index] = changed = true;
            }
        }
    }
    return kept;
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

}  // namespace

bool writeCourseMaps(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                     const std::filesystem::path& output) {
    const auto resources = engine::openGameResources(gameDirectory);
    const float thickness = putterThickness(*resources);
    std::vector<std::pair<std::string, std::vector<game::CourseMap::Place>>> maps;
    for (const game::HoleInfo& hole : chooseHoles(*resources, names)) {
        Table table(gameDirectory, hole, thickness);
        const auto match = table.play(game::Skill::human, 1);
        const auto start = table.makeRehearsal();
        start->copy(*match->course());
        game::Exploration options;
        options.mostPlaces = 2500;
        options.threads = std::max(1U, std::thread::hardware_concurrency() * 3 / 4);
        const std::atomic<bool> stop{false};
        const game::CourseMap map =
            game::exploreCourse(*start, [&] { return table.makeRehearsal(); }, options, stop);
        maps.emplace_back(lower(hole.file), usefulPlaces(map));
        std::cout << hole.file << ": par " << hole.par << ", " << map.places().size()
                  << " places, " << maps.back().second.size() << " kept, "
                  << map.strokes(match->course()->currentBall().position)
                  << " strokes from the start" << std::endl;
        if (map.empty()) {
            return false;
        }
    }
    std::sort(maps.begin(), maps.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    file << "// Written by \"minigolf-data computer-maps\": do not edit.\n"
            "#include \"game/course_map.hpp\"\n\n"
            "#include <algorithm>\n#include <cctype>\n#include <cstdint>\n#include <iterator>\n"
            "#include <span>\n\n"
            "namespace minigolf::game {\nnamespace {\n\n"
            "// Position, and tenths of strokes from there to the hole.\n"
            "struct Known {\n    std::int16_t x, y, z;\n    std::uint8_t strokes;\n};\n";
    const auto rounded = [](float value) { return static_cast<int>(std::lround(value)); };
    for (const auto& [name, places] : maps) {
        file << "\nconstexpr Known k_" << name << "[] = {";
        for (std::size_t index = 0; index < places.size(); ++index) {
            const auto& place = places[index];
            file << (index % 5 == 0 ? "\n    " : " ") << '{' << rounded(place.position.x) << ", "
                 << rounded(place.position.y) << ", " << rounded(place.position.z) << ", "
                 << rounded(place.strokes * 10) << "},";
        }
        file << "\n};\n";
    }
    file << "\nstruct KnownMap {\n    std::string_view course;\n    std::span<const Known> places;\n"
            "};\n\nconstexpr KnownMap kMaps[] = {\n";
    for (const auto& [name, places] : maps) {
        file << "    {\"" << name << "\", k_" << name << "},\n";
    }
    file << "};\n\n}  // namespace\n\n"
            "CourseMap knownCourseMap(std::string_view course) {\n"
            "    const auto same = [course](const KnownMap& map) {\n"
            "        return std::equal(map.course.begin(), map.course.end(), course.begin(),\n"
            "                          course.end(), [](char a, char b) {\n"
            "                              return a == std::tolower(static_cast<unsigned char>(b));\n"
            "                          });\n    };\n"
            "    const auto found = std::find_if(std::begin(kMaps), std::end(kMaps), same);\n"
            "    std::vector<CourseMap::Place> places;\n"
            "    if (found != std::end(kMaps)) {\n"
            "        for (const Known& known : found->places) {\n"
            "            places.push_back({{static_cast<float>(known.x), "
            "static_cast<float>(known.y),\n"
            "                               static_cast<float>(known.z)},\n"
            "                              static_cast<float>(known.strokes) / 10});\n"
            "        }\n    }\n    return CourseMap(std::move(places));\n}\n\n"
            "}  // namespace minigolf::game\n";
    return static_cast<bool>(file.flush());
}

bool playComputers(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                   int rounds) {
    const auto resources = engine::openGameResources(gameDirectory);
    const float thickness = putterThickness(*resources);
    const auto holes = chooseHoles(*resources, names);
    constexpr std::size_t kLevels = game::kSkills - 1;
    std::vector<std::array<double, kLevels>> means(holes.size());
    std::vector<std::string> errors(holes.size());
    std::mutex mutex;
    forEach(holes.size() * kLevels * static_cast<std::size_t>(rounds), [&](std::size_t item) {
        const std::size_t hole = item % holes.size();
        const std::size_t level = item / holes.size() % kLevels;
        const auto round = static_cast<std::uint32_t>(item / holes.size() / kLevels + 1);
        std::string error;
        double strokes = 0;
        try {
            Table table(gameDirectory, holes[hole], thickness);
            const auto match = table.play(static_cast<game::Skill>(level + 1), round);
            if (match == nullptr) {
                error = "the game does not end";
            } else {
                strokes = match->players()[1].total();
            }
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        const std::lock_guard lock(mutex);
        means[hole][level] += strokes / rounds;
        if (!error.empty()) {
            errors[hole] = error;
        }
    });
    std::array<double, kLevels> totals{};
    std::uint32_t par = 0;
    bool ok = true;
    const auto print = [&](const std::string& name, std::uint32_t expected, const auto& results) {
        std::printf("%-10s par %2u:", name.c_str(), static_cast<unsigned>(expected));
        for (const double mean : results) {
            std::printf(" %6.2f", mean);
        }
    };
    for (std::size_t hole = 0; hole < holes.size(); ++hole) {
        print(holes[hole].file, holes[hole].par, means[hole]);
        std::printf(" %s\n", errors[hole].c_str());
        ok = ok && errors[hole].empty();
        par += holes[hole].par;
        for (std::size_t level = 0; level < kLevels; ++level) {
            totals[level] += means[hole][level];
        }
    }
    print("total", par, totals);
    std::printf("\n");
    return ok && std::is_sorted(totals.rbegin(), totals.rend());
}
