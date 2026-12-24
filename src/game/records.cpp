#include "game/records.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace minigolf::game {
namespace {

constexpr std::size_t kNameSize = 18;
constexpr std::size_t kDateSize = 10;
constexpr std::size_t kEntrySize = kNameSize + kDateSize + 8;

std::string readText(std::span<const std::uint8_t> bytes) {
    return {bytes.begin(), std::find(bytes.begin(), bytes.end(), std::uint8_t{0})};
}
std::uint32_t readNumber(std::span<const std::uint8_t> bytes) {
    return bytes[0] | std::uint32_t{bytes[1]} << 8 | std::uint32_t{bytes[2]} << 16 |
           std::uint32_t{bytes[3]} << 24;
}

void writeText(std::vector<std::uint8_t>& bytes, std::string_view text, std::size_t size) {
    text = text.substr(0, size - 1);
    bytes.insert(bytes.end(), text.begin(), text.end());
    bytes.insert(bytes.end(), size - text.size(), 0);
}
void writeNumber(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

}  // namespace

Records::Records(const std::string& date) {
    for (Entry& entry : entries_) {
        entry.date = date;
    }
}

void Records::read(std::span<const std::uint8_t> file) {
    if (file.size() != entries_.size() * kEntrySize) {
        throw std::runtime_error("Not a file of best scores");
    }
    for (Entry& entry : entries_) {
        entry.name = readText(file.first(kNameSize));
        entry.date = readText(file.subspan(kNameSize, kDateSize));
        entry.score = readNumber(file.subspan(kNameSize + kDateSize));
        entry.aces = readNumber(file.subspan(kNameSize + kDateSize + 4));
        file = file.subspan(kEntrySize);
    }
}

std::vector<std::uint8_t> Records::write() const {
    std::vector<std::uint8_t> bytes;
    for (const Entry& entry : entries_) {
        writeText(bytes, entry.name, kNameSize);
        writeText(bytes, entry.date, kDateSize);
        writeNumber(bytes, entry.score);
        writeNumber(bytes, entry.aces);
    }
    return bytes;
}

bool Records::add(GameMode mode, Round round, const Entry& entry) {
    const auto better = [mode](std::uint32_t score, std::uint32_t other) {
        return other == 0 || (mode == GameMode::skins ? score > other : score < other);
    };
    std::size_t rank = kRanks;
    while (rank != 0 && better(entry.score, entries_[index(mode, round, rank - 1)].score)) {
        --rank;
    }
    if (rank == kRanks) {
        return false;
    }
    for (std::size_t moved = kRanks - 1; moved > rank; --moved) {
        entries_[index(mode, round, moved)] = entries_[index(mode, round, moved - 1)];
    }
    entries_[index(mode, round, rank)] = entry;
    return true;
}

bool Records::add(const Match& match, Round round, const std::string& date) {
    const PlayerTable& players = match.players();
    bool changed = false;
    for (int player = 1; player <= players.count; ++player) {
        if (!players[player].active || players[player].skill != Skill::human) {
            continue;
        }
        Entry entry{players[player].name, date, match.totalScore(player), 0};
        for (std::size_t hole = 0; hole < match.holes().size(); ++hole) {
            entry.aces += match.strokes(player, hole) == 1 ? 1U : 0U;
        }
        changed = add(players.mode, round, entry) || changed;
    }
    return changed;
}

void Records::reset(GameMode mode, Round round, const std::string& date) {
    for (std::size_t rank = 0; rank < kRanks; ++rank) {
        entries_[index(mode, round, rank)] = {{}, date, 0, 0};
    }
}

Records loadRecords(const std::filesystem::path& path, const std::string& date) {
    Records records(date);
    std::ifstream input(path, std::ios::binary);
    if (input) {
        const std::vector<std::uint8_t> file(std::istreambuf_iterator<char>(input), {});
        records.read(file);
    }
    return records;
}

void saveRecords(const std::filesystem::path& path, const Records& records) {
    const std::vector<std::uint8_t> file = records.write();
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(file.data()),
                 static_cast<std::streamsize>(file.size()));
    if (!output.flush()) {
        throw std::runtime_error("Cannot write " + path.string());
    }
}

}  // namespace minigolf::game
