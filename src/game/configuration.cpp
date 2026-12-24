#include "game/configuration.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace minigolf::game {
namespace {

constexpr std::string_view kSection = "[Minigolf]";

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r\n";
    const std::size_t first = text.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

bool sameText(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

// Calls the visitor with the name and the variable of every number.
template <typename Self, typename Visitor>
void visitNumbers(Self& self, Visitor&& visit) {
    visit("Sound", self.sound);
    visit("Music", self.music);
    visit("SoundVolume", self.soundVolume);
    visit("MusicVolume", self.musicVolume);
    visit("Ambient", self.settings.optionalModels);
    visit("Targeting", self.settings.targeting);
    visit("Gamma", self.brightness);
    visit("Voice", self.settings.ambientSounds);
    visit("Announcer", self.settings.announcer);
    visit("Blur", self.settings.ballTrail);
    for (std::size_t player = 1; player < self.settings.players.size(); ++player) {
        const std::string prefix = "Player" + std::to_string(player);
        visit(prefix + "PowerBar", self.settings.players[player].powerBar);
        visit(prefix + "Putting", self.settings.players[player].barControl);
        visit(prefix + "Aiming", self.settings.players[player].aimLine);
    }
    visit("Default", self.introduced);
}

}  // namespace

Configuration::Configuration(std::string_view player) {
    for (std::size_t index = 0; index < names.size(); ++index) {
        names[index] = std::string(player) + std::to_string(index + 1);
    }
}

void Configuration::read(std::string_view text) {
    bool inSection = false;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = trim(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.starts_with('[')) {
            inSection = sameText(line, kSection);
            continue;
        }
        const std::size_t equal = line.find('=');
        if (!inSection || equal == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(line.substr(0, equal));
        const std::string_view value = trim(line.substr(equal + 1));
        int number = 0;
        if (std::from_chars(value.data(), value.data() + value.size(), number).ec ==
            std::errc()) {
            visitNumbers(*this, [&](const std::string& name, auto& variable) {
                if (sameText(key, name)) {
                    variable = static_cast<std::remove_reference_t<decltype(variable)>>(number);
                }
            });
        }
        for (std::size_t index = 0; index < names.size(); ++index) {
            if (sameText(key, "Player" + std::to_string(index + 1)) && !value.empty()) {
                names[index] = value.substr(0, kLongestName);
            }
        }
    }
    soundVolume = std::clamp(soundVolume, 0, 100);
    musicVolume = std::clamp(musicVolume, 0, 100);
    brightness = std::clamp(brightness, 1, 100);
}

std::string Configuration::write() const {
    std::ostringstream text;
    text << kSection << '\n';
    visitNumbers(*this, [&text](const std::string& name, const auto& variable) {
        text << name << '=' << static_cast<int>(variable) << '\n';
    });
    for (std::size_t index = 0; index < names.size(); ++index) {
        text << "Player" << index + 1 << '=' << names[index] << '\n';
    }
    return text.str();
}

void Configuration::rename(std::size_t player, const std::string& name) {
    if (names.at(player) == name) {
        return;
    }
    const auto known = std::find(names.begin(), names.end(), name);
    if (known != names.end()) {
        std::swap(*known, names[player]);
        return;
    }
    const auto spare = names.begin() + kMaximumPlayers;
    std::move_backward(spare, names.end() - 1, names.end());
    *spare = std::exchange(names[player], name);
}

Configuration loadConfiguration(const std::filesystem::path& path, std::string_view player) {
    Configuration configuration(player);
    std::ifstream input(path, std::ios::binary);
    if (input) {
        configuration.read(std::string(std::istreambuf_iterator<char>(input), {}));
    }
    return configuration;
}

void saveConfiguration(const std::filesystem::path& path, const Configuration& configuration) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << configuration.write();
    if (!output.flush()) {
        throw std::runtime_error("Cannot write " + path.string());
    }
}

}  // namespace minigolf::game
