#pragma once
// Port addition: the languages of the port. The files of the "languages" folder
// hold, in UTF-8:
//   # a comment
//   @name = Deutsch
//   English text of the port = its translation
//   @text.8101 = translation of a text of the original game
// "\n" stands for a line break and "\\" for a backslash. The codes such as %s
// must be kept, in the same order. docs/TRANSLATING.md tells it all.
//
// The game draws its texts in Windows-1252, and so does everything here.

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace minigolf {

// What Windows-1252 lacks becomes '?'.
std::string utf8ToWindows1252(std::string_view text);

class Translation {
public:
    // Invalid lines are left out, and told to warnings if given.
    static Translation parse(std::string_view utf8, std::vector<std::string>* warnings = nullptr);

    const std::string& name() const noexcept { return name_; }
    // Null if there is none.
    const std::string* find(std::string_view key) const;

private:
    std::string name_;
    std::map<std::string, std::string, std::less<>> texts_;
};

// The languages found next to the program, and the one in use.
struct Language {
    std::string id;    // Name of its folder; empty to follow the game files.
    std::string name;  // As the player reads it.
};
void setLanguagesDirectory(const std::filesystem::path& directory);
// The first one follows the game files.
std::vector<Language> availableLanguages();
// Uses a language; an unknown one follows the game files, whose own language
// is given too.
void useLanguage(std::string_view id, std::string_view gameLanguage);
// The language that the texts are in.
const std::string& currentLanguage();
// The folder of the language chosen by the player; empty if it is that of the
// game files, which need no replacement.
std::filesystem::path replacementDirectory();

// A text of the port in the current language.
std::string tr(std::string_view english);
// A text of the original game, given by its key: the original one is kept if
// the player uses the language of the game files.
std::string translateGameText(std::string_view key, std::string original);

}  // namespace minigolf
