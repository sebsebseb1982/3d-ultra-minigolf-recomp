#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Plays courses, all by default, without display: two players shoot at random
// through the mouse, for the given number of rounds. Prints what happened on
// each course; returns false if one failed.
bool playCourses(const std::filesystem::path& gameDirectory, std::vector<std::string> names,
                 int rounds);
