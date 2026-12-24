#include "game/leaderboard.hpp"

#include "core/translation.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace minigolf::game {
namespace {

using engine::Font;
using engine::Screen;

constexpr std::size_t kBackground = 0;
constexpr std::size_t kLeaderPicture = 1;
constexpr std::size_t kFirstPrompt = 0x18;
constexpr std::size_t kLastPrompt = 0x2a;
// Pictures of the progress of the loading: a bar (FUN_00427cd0) and a ball
// (FUN_00427d70).
constexpr int kFirstBar = 2;
constexpr int kBarSteps = 0x15;
constexpr int kFirstLoadedBall = 0x2b;
constexpr int kLoadedBallSteps = 0x10;

constexpr int kRowHeight = 0x28;
constexpr int kBallX = 0x57;
constexpr int kBallY = 0x7f;
constexpr int kBallSize = 20;
constexpr int kBallFrame = 7;
constexpr int kNameX = 0x77;
constexpr int kTextY = 0x72;
constexpr int kScoreRight = 0x1ee;
constexpr int kParRight = 0x233;
constexpr int kTitleLeft = 0xdd;
constexpr int kTitleRight = 0x214;
constexpr int kTitleTop = 0x189;
constexpr int kTitleBottom = 0x1af;

std::string formatScore(int score, bool time) {
    char text[32];
    if (time) {
        std::snprintf(text, sizeof text, "%d:%02d", score / 60, score % 60);
    } else {
        std::snprintf(text, sizeof text, "%d", score);
    }
    return text;
}

struct Row {
    int player;
    int score;
};

// Best scores first; equal ones stay in the order of the players.
std::vector<Row> sortedRows(const Match& match) {
    const PlayerTable& players = match.players();
    std::vector<Row> rows;
    for (int number = 1; number <= players.count; ++number) {
        if (players[number].active) {
            rows.push_back({number, static_cast<int>(match.totalScore(number))});
        }
    }
    const bool highest = players.mode == GameMode::skins;
    std::stable_sort(rows.begin(), rows.end(), [highest](const Row& a, const Row& b) {
        return highest ? a.score > b.score : a.score < b.score;
    });
    return rows;
}

Palette leaderboardPalette(Palette palette, const std::vector<std::uint8_t>& rmp) {
    installCourseColors(palette, rmp);
    return palette;
}

}  // namespace

Leaderboard::Leaderboard(const engine::ResourceManager& resources, const Palette& basePalette)
    : colorTables_(resources.read("LEADERBO.RMP")),
      palette_(leaderboardPalette(basePalette, colorTables_)),
      pictures_(resources.read("LEADERBO.BMX")),
      font_(resources.read("LEADERBO.FNX")),
      black_(nearestColor(palette_, {0, 0, 0})) {}

void Leaderboard::drawPicture(Screen& screen, std::size_t index) const {
    const BmxEntry& entry = pictures_.entries().at(index);
    screen.drawAt(pictures_, index, nullptr, entry.x, entry.y);
}

void Leaderboard::render(Screen& screen, const SharedGraphics& graphics,
                         const Match& match) const {
    const PlayerTable& players = match.players();
    const bool time = players.mode == GameMode::time;
    screen.setBackground(nullptr, nullptr);
    drawPicture(screen, kBackground);

    const std::vector<Row> rows = sortedRows(match);
    // In a skins game the original never finds a leader either.
    const int leader = rows.size() > 1 && rows[0].score < rows[1].score ? rows[0].player : 0;
    if (leader != 0) {
        drawPicture(screen, kLeaderPicture);
    }
    int par = 0;
    for (int hole = 0; hole < players.hole; ++hole) {
        par += static_cast<int>(match.par(static_cast<std::size_t>(hole)));
    }

    int line = 0;
    for (const Row& row : rows) {
        const Player& player = players[row.player];
        const unsigned style = row.player == leader ? Font::kBold : Font::kPlain;
        const int y = kTextY + line * kRowHeight;
        drawBallImage(screen, graphics,
                      remapTable(colorTables_, static_cast<std::size_t>(player.color)),
                      {kBallX, kBallY + line * kRowHeight, 0, 0}, kBallSize, kBallFrame,
                      Screen::Pattern::solid);
        font_.draw(screen, kNameX, y, player.name, style, black_, black_);
        const auto drawRight = [&](int right, const std::string& text) {
            font_.draw(screen, right - font_.width(text, style), y, text, style, black_, black_);
        };
        drawRight(kScoreRight, formatScore(row.score, time));
        if (players.hole != 0 && players.mode != GameMode::skins) {
            const int difference = row.score - par;
            drawRight(kParRight, difference == 0
                                     ? translateGameText("@text.par", "Par")
                                     : (difference < 0 ? '-' : '+') +
                                           formatScore(std::abs(difference), time));
        }
        ++line;
    }

    const float progress = match.loadingProgress();
    drawPicture(screen, static_cast<std::size_t>(kFirstBar + truncate(progress * kBarSteps)));
    drawPicture(screen, static_cast<std::size_t>(kFirstLoadedBall +
                                                 truncate(progress * kLoadedBallSteps)));
    if (progress >= 1) {
        // The invitation to click takes the place of the title.
        if (match.promptPicture() >= 0) {
            drawPicture(screen, std::min(kFirstPrompt + static_cast<std::size_t>(match.promptPicture()),
                                         kLastPrompt));
        }
        return;
    }
    std::string title = match.hole().title;
    if (match.holes().size() > 1) {
        title = "#" + std::to_string(match.hole().number) + " " + title;
    }
    const int width = font_.width(title, Font::kBold);
    font_.draw(screen, ((kTitleRight - kTitleLeft - width + 1) >> 1) + kTitleLeft,
               ((kTitleBottom - kTitleTop - font_.height() + 1) >> 1) + kTitleTop, title,
               Font::kBold, black_, black_);
}

}  // namespace minigolf::game
