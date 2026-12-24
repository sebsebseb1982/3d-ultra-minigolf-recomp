#include "ui/scorecard.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace minigolf::ui {
namespace {

using game::GameMode;
using game::Match;
using game::Round;

constexpr std::size_t kNine = 9;

// Half of the card, for nine courses.
struct Side {
    int title;
    int par;
    std::array<int, game::kMaximumPlayers> scores;  // Columns of the players.
    std::array<Rect, game::kMaximumPlayers> names;
};

constexpr Side kFront{25,
                      150,
                      {276, 245, 214, 183},
                      {{{150, 91, 126, 20}, {129, 112, 116, 20}, {108, 133, 106, 20},
                        {87, 154, 96, 20}}}};
constexpr Side kBack{335,
                     461,
                     {587, 556, 525, 494},
                     {{{461, 91, 126, 20}, {440, 112, 116, 20}, {419, 133, 106, 20},
                       {398, 154, 96, 20}}}};

std::string clockText(std::uint32_t seconds) {
    std::array<char, 24> text{};
    std::snprintf(text.data(), text.size(), "%u:%02u", static_cast<unsigned>(seconds / 60),
                  static_cast<unsigned>(seconds % 60));
    return text.data();
}

class Writer {
public:
    Writer(Dialog& dialog, const Match& match)
        : dialog_(dialog), match_(match), mode_(match.players().mode) {}

    // Writes the results of nine courses at most.
    void writeSide(const Side& side, std::size_t firstHole) {
        const game::PlayerTable& players = match_.players();
        const std::size_t end = std::min(firstHole + kNine, match_.holes().size());
        for (int player = 1; player <= players.count; ++player) {
            dialog_.addText(side.names[column(player)], Align::right, players[player].name);
        }
        for (std::size_t hole = firstHole; hole < end; ++hole) {
            const int y = 199 + 20 * static_cast<int>(hole - firstHole);
            dialog_.addText({side.title, y, 123, 19}, Align::left, match_.holes()[hole].title);
            writeNumber(side.par, y, par(hole, hole + 1), false);
            for (int player = 1; player <= players.count; ++player) {
                writeNumber(side.scores[column(player)], y, score(player, hole, hole + 1),
                            false);
            }
        }
        writeTotals(side, 381, firstHole, end);
    }

    void writeTotals(const Side& side, int y, std::size_t begin, std::size_t end) {
        writeNumber(side.par, y, par(begin, end), true);
        for (int player = 1; player <= match_.players().count; ++player) {
            writeNumber(side.scores[column(player)], y, score(player, begin, end), true);
        }
    }

private:
    static std::size_t column(int player) { return static_cast<std::size_t>(player - 1); }

    std::uint32_t par(std::size_t begin, std::size_t end) const {
        std::uint32_t total = 0;
        for (; mode_ != GameMode::skins && begin < end; ++begin) {
            total += match_.par(begin);
        }
        return total;
    }
    std::uint32_t score(int player, std::size_t begin, std::size_t end) const {
        const auto current = static_cast<std::size_t>(match_.players().hole);
        std::uint32_t total = 0;
        for (; begin < std::min(end, current + 1); ++begin) {
            total += match_.score(player, begin);
        }
        return total;
    }
    void writeNumber(int x, int y, std::uint32_t value, bool total) {
        if (value != 0) {
            dialog_.addText({x, y, 30, 19}, Align::center,
                            total && mode_ == GameMode::time ? clockText(value)
                                                             : std::to_string(value));
        }
    }

    Dialog& dialog_;
    const Match& match_;
    GameMode mode_;
};

}  // namespace

void addScores(Dialog& dialog, const Match& match, Round round) {
    Writer writer(dialog, match);
    const std::size_t count = match.holes().size();
    if (round == Round::back) {
        writer.writeSide(kBack, 0);
    } else {
        writer.writeSide(kFront, 0);
        if (count > kNine) {
            writer.writeSide(kBack, kNine);
        }
    }
    writer.writeTotals(kBack, 403, 0, count);
}

void addRecords(Dialog& dialog, const game::Records& records, GameMode mode, Round round) {
    dialog.addText({203, 121, 234, 15}, Align::center, records.entry(mode, round, 0).name);
    for (std::size_t rank = 0; rank < game::Records::kRanks; ++rank) {
        const game::Records::Entry& entry = records.entry(mode, round, rank);
        const int y = 190 + 21 * static_cast<int>(rank);
        dialog.addText({104, y, 170, 17}, Align::left, entry.name);
        dialog.addText({277, y, 75, 17}, Align::center, entry.date);
        dialog.addText({358, y, 94, 17}, Align::center,
                       mode == GameMode::time ? clockText(entry.score)
                                              : std::to_string(entry.score));
        dialog.addText({468, y, 36, 17}, Align::center, std::to_string(entry.aces));
    }
}

}  // namespace minigolf::ui
