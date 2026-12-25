#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Plays network games between computers that this program imitates, through the
// real connections, with different sounds, speeds and pictures. Returns false
// if they do not show the same game until the end. All the courses if there is
// no name.
bool checkNetworkGames(const std::filesystem::path& gameDirectory, std::vector<std::string> names);
