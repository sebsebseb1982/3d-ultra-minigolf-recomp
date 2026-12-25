#include "game/enhancements.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace minigolf::game {
namespace {

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r";
    const std::size_t first = text.find_first_not_of(kSpaces);
    return first == std::string_view::npos
               ? std::string_view{}
               : text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

// Calls the visitor with the name and the variable of every choice.
template <typename Self, typename Visitor>
void visit(Self& self, Visitor&& visitor) {
    visitor("AskEdition", self.askEdition);
    visitor("Computers", self.computers);
    visitor("FastForward", self.fastForward);
    visitor("QuickTransitions", self.quickTransitions);
    visitor("LongAimLine", self.longAimLine);
    visitor("PreciseAim", self.preciseAim);
    visitor("Smoothing", self.smoothing);
    visitor("CdMusic", self.cdMusic);
    visitor("Fullscreen", self.fullscreen);
}

}  // namespace

Enhancements Enhancements::inUse() const {
    if (enhanced()) {
        return *this;
    }
    Enhancements result = *this;
    result.computers = false;
    result.computerSpeed = 1;
    result.fastForward = false;
    result.quickTransitions = false;
    result.longAimLine = false;
    result.preciseAim = false;
    result.smoothing = false;
    return result;
}

void Enhancements::read(std::string_view text) {
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = trim(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        const std::size_t equal = line.find('=');
        if (equal == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(line.substr(0, equal));
        const std::string_view value = trim(line.substr(equal + 1));
        const bool yes = value == "1";
        if (!yes && value != "0") {
            if (key == "Edition" && value == "original") {
                edition = Edition::original;
            } else if (key == "Edition" && value == "enhanced") {
                edition = Edition::enhanced;
            } else if (key == "Language") {
                language = value;
            } else if (key == "NetworkAddress") {
                networkAddress = value;
            } else if (key == "ComputerSpeed" && (value == "2" || value == "4")) {
                computerSpeed = value.front() - '0';
            }
            continue;
        }
        if (key == "CheckUpdates") {
            checkUpdates = yes;
        }
        visit(*this, [&](std::string_view name, bool& variable) {
            if (key == name) {
                variable = yes;
            }
        });
    }
}

std::string Enhancements::write() const {
    std::ostringstream text;
    text << "[Enhancements]\n";
    if (edition) {
        text << "Edition=" << (enhanced() ? "enhanced" : "original") << '\n';
    }
    if (checkUpdates) {
        text << "CheckUpdates=" << (*checkUpdates ? 1 : 0) << '\n';
    }
    text << "NetworkAddress=" << networkAddress << '\n';
    text << "Language=" << language << '\n' << "ComputerSpeed=" << computerSpeed << '\n';
    visit(*this, [&text](std::string_view name, bool variable) {
        text << name << '=' << (variable ? 1 : 0) << '\n';
    });
    return text.str();
}

Enhancements loadEnhancements(const std::filesystem::path& path) {
    Enhancements enhancements;
    std::ifstream input(path, std::ios::binary);
    if (input) {
        enhancements.read(std::string(std::istreambuf_iterator<char>(input), {}));
    }
    return enhancements;
}

void saveEnhancements(const std::filesystem::path& path, const Enhancements& enhancements) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << enhancements.write();
    if (!output.flush()) {
        throw std::runtime_error("Cannot write " + path.string());
    }
}

}  // namespace minigolf::game
