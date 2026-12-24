#include "core/translation.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <utility>

namespace minigolf {
namespace {

// Characters 0x80 to 0x9f; 0 for those that do not exist.
constexpr std::array<std::uint16_t, 32> kWindows1252 = {
    0x20ac, 0,      0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160,
    0x2039, 0x0152, 0,      0x017d, 0,      0,      0x2018, 0x2019, 0x201c, 0x201d, 0x2022,
    0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0,      0x017e, 0x0178};

constexpr const char* kFileName = "port.txt";

char toWindows1252(std::uint32_t character) {
    if (character < 0x80 || (character >= 0xa0 && character <= 0xff)) {
        return static_cast<char>(character);
    }
    const auto found = std::find(kWindows1252.begin(), kWindows1252.end(), character);
    return character != 0 && found != kWindows1252.end()
               ? static_cast<char>(0x80 + (found - kWindows1252.begin()))
               : '?';
}

std::string_view trim(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r";
    const std::size_t first = text.find_first_not_of(kSpaces);
    return first == std::string_view::npos
               ? std::string_view{}
               : text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

std::string unescape(std::string_view text) {
    std::string result;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char next = index + 1 < text.size() ? text[index + 1] : '\0';
        if (text[index] == '\\' && (next == 'n' || next == '\\')) {
            result += next == 'n' ? '\n' : '\\';
            ++index;
        } else {
            result += text[index];
        }
    }
    return result;
}

// The codes of a text, which its translation must keep.
std::string codes(std::string_view text) {
    std::string result;
    for (std::size_t index = 0; index + 1 < text.size(); ++index) {
        if (text[index] == '%') {
            result += text[++index];
        }
    }
    return result;
}

struct Languages {
    std::filesystem::path directory;
    std::string current = "en";
    std::filesystem::path replacements;
    Translation texts;
    bool ofGame = true;  // The language is that of the game files.
};

Languages& languages() {
    static Languages instance;
    return instance;
}

std::optional<Translation> load(const std::filesystem::path& directory,
                                std::vector<std::string>* warnings = nullptr) {
    std::ifstream input(directory / kFileName, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    return Translation::parse(std::string(std::istreambuf_iterator<char>(input), {}), warnings);
}

}  // namespace

std::string utf8ToWindows1252(std::string_view text) {
    std::string result;
    for (std::size_t index = 0; index < text.size();) {
        const auto first = static_cast<unsigned char>(text[index++]);
        std::uint32_t character = first;
        const int following = first < 0x80             ? 0
                              : (first & 0xe0) == 0xc0 ? 1
                              : (first & 0xf0) == 0xe0 ? 2
                              : (first & 0xf8) == 0xf0 ? 3
                                                       : -1;
        if (following < 0) {
            result += '?';
            continue;
        }
        if (following > 0) {
            character = first & (0x3fU >> following);
        }
        bool valid = true;
        for (int count = 0; count < following && valid; ++count) {
            valid = index < text.size() &&
                    (static_cast<unsigned char>(text[index]) & 0xc0) == 0x80;
            if (valid) {
                character = character << 6 | (static_cast<unsigned char>(text[index++]) & 0x3fU);
            }
        }
        result += valid ? toWindows1252(character) : '?';
    }
    return result;
}

Translation Translation::parse(std::string_view utf8, std::vector<std::string>* warnings) {
    Translation result;
    if (utf8.starts_with("\xef\xbb\xbf")) {
        utf8.remove_prefix(3);
    }
    for (int number = 1; !utf8.empty(); ++number) {
        const std::size_t end = std::min(utf8.find('\n'), utf8.size());
        const std::string_view line = trim(utf8.substr(0, end));
        utf8.remove_prefix(std::min(end + 1, utf8.size()));
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t equal = line.find(" =");
        const auto warn = [&](const std::string& reason) {
            if (warnings != nullptr) {
                warnings->push_back("line " + std::to_string(number) + ": " + reason);
            }
        };
        if (equal == std::string_view::npos || equal == 0) {
            warn("no \" = \"");
            continue;
        }
        const std::string key = utf8ToWindows1252(unescape(trim(line.substr(0, equal))));
        const std::string value = utf8ToWindows1252(unescape(trim(line.substr(equal + 2))));
        if (value.empty()) {
            continue;  // Not translated yet.
        }
        if (key == "@name") {
            result.name_ = value;
        } else if (!key.starts_with('@') && codes(key) != codes(value)) {
            warn("the codes of \"" + key + "\" are not kept");
        } else {
            result.texts_.insert_or_assign(key, value);
        }
    }
    return result;
}

const std::string* Translation::find(std::string_view key) const {
    const auto found = texts_.find(key);
    return found != texts_.end() ? &found->second : nullptr;
}

void setLanguagesDirectory(const std::filesystem::path& directory) {
    languages().directory = directory;
}

std::vector<Language> availableLanguages() {
    std::vector<Language> result;
    std::error_code error;
    for (const auto& entry :
         std::filesystem::directory_iterator(languages().directory, error)) {
        const std::string id = entry.path().filename().string();
        if (const std::optional<Translation> texts = load(entry.path())) {
            result.push_back({id, texts->name().empty() ? id : texts->name()});
        }
    }
    std::sort(result.begin(), result.end(),
              [](const Language& a, const Language& b) { return a.id < b.id; });
    result.insert(result.begin(), Language{});
    return result;
}

void useLanguage(std::string_view id, std::string_view gameLanguage) {
    Languages& state = languages();
    const auto use = [&](std::string_view language) {
        const std::filesystem::path directory = state.directory / std::string(language);
        std::vector<std::string> warnings;
        std::optional<Translation> texts = load(directory, &warnings);
        for (const std::string& warning : warnings) {
            std::cerr << (directory / kFileName).string() << ": " << warning << '\n';
        }
        if (texts) {
            state.texts = std::move(*texts);
            state.current = language;
            state.ofGame = language == gameLanguage;
            state.replacements = state.ofGame ? std::filesystem::path{} : directory;
        }
        return texts.has_value();
    };
    // Also refuses what would leave the folder of the languages.
    const bool valid = !id.empty() && id.find_first_of("./\\:") == std::string_view::npos;
    if ((valid && use(id)) || use(gameLanguage)) {
        return;
    }
    state.texts = {};
    state.current = "en";
    state.ofGame = true;
    state.replacements.clear();
}

const std::string& currentLanguage() { return languages().current; }

std::filesystem::path replacementDirectory() { return languages().replacements; }

std::string tr(std::string_view english) {
    const std::string* const text = languages().texts.find(english);
    return text != nullptr ? *text : std::string(english);
}

std::string translateGameText(std::string_view key, std::string original) {
    if (languages().ofGame) {
        return original;
    }
    const std::string* const text = languages().texts.find(key);
    return text != nullptr ? *text : std::move(original);
}

}  // namespace minigolf
