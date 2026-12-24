#pragma once

#include "game/match.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace minigolf::game {

enum class Round { whole = 0, front = 1, back = 2 };

// The best scores, stored like SCORES.BST.
class Records {
public:
    static constexpr std::size_t kRanks = 5;
    static constexpr std::size_t kModes = 3;
    static constexpr std::size_t kRounds = 3;

    struct Entry {
        std::string name;
        std::string date;
        std::uint32_t score = 0;  // 0 when nobody holds the rank.
        std::uint32_t aces = 0;
    };

    // The ranks that nobody holds have a date too.
    explicit Records(const std::string& date = {});

    void read(std::span<const std::uint8_t> file);
    std::vector<std::uint8_t> write() const;

    const Entry& entry(GameMode mode, Round round, std::size_t rank) const {
        return entries_[index(mode, round, rank)];
    }
    // True if the score enters the list.
    bool add(GameMode mode, Round round, const Entry& entry);
    // Adds the results of a finished game (FUN_00430540).
    bool add(const Match& match, Round round, const std::string& date);
    // Frees the ranks of one list (FUN_004301c0).
    void reset(GameMode mode, Round round, const std::string& date);

private:
    static std::size_t index(GameMode mode, Round round, std::size_t rank) noexcept {
        return (rank * kModes + static_cast<std::size_t>(mode)) * kRounds +
               static_cast<std::size_t>(round);
    }

    std::array<Entry, kRanks * kModes * kRounds> entries_;
};

// Free ranks with the given date if there is no file.
Records loadRecords(const std::filesystem::path& path, const std::string& date);
void saveRecords(const std::filesystem::path& path, const Records& records);

}  // namespace minigolf::game
