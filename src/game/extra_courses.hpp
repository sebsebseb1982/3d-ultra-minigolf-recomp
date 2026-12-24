#pragma once

#include "core/win_resources.hpp"
#include "game/match.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace minigolf::game {

// Reads the title and the pars that a CS file holds (FUN_00410ed0).
HoleInfo describeCourse(std::span<const std::uint8_t> cs, const std::string& file);

struct ExtraCourse {
    HoleInfo hole;
    std::optional<IndexedImage> picture;
};

// Courses added to the game: archives of the Data directory that HOLE.INF
// does not mention (FUN_00426bc0).
std::vector<ExtraCourse> findExtraCourses(const std::filesystem::path& gameDirectory,
                                          const std::vector<HoleInfo>& known);

}  // namespace minigolf::game
