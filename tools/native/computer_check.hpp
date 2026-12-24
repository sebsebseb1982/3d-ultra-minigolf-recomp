#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Explores the courses, all by default, and writes their maps as the source
// file src/game/known_course_maps.cpp.
bool writeCourseMaps(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                     const std::filesystem::path& output);

// Plays courses, all by default, with a computer of each skill. Prints their
// mean strokes; returns false if a game did not end or if the skills are not in
// the right order.
bool playComputers(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                   int rounds);
