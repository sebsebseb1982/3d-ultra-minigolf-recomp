// What the port adds, without the network nor the files of the game: versions,
// translations, choices of the player and look for updates.
#include "core/release.hpp"
#include "core/translation.hpp"
#include "core/update_checker.hpp"
#include "game/enhancements.hpp"

#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace minigolf;

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testVersions() {
    check(parseVersion("v1.79.0") == Version{1, 79, 0}, "A version is not read");
    check(*parseVersion("0.10.0") > *parseVersion("0.9.12"), "Versions compared as texts");
    for (const char* wrong : {"", "v", "1.2", "1.2.3.4", "1.2.x", "dev-15cd307", "1.-2.3"}) {
        check(!parseVersion(wrong), std::string("Accepted as a version: ") + wrong);
    }
    check(Version{1, 2, 3}.text() == "1.2.3", "Wrong text of a version");
}

UpdateChecker::State look(const std::string& version, const std::optional<std::string>& answer) {
    UpdateChecker checker([&](const std::string&) { return answer; }, version);
    checker.start();
    for (int tries = 0; tries < 500 && checker.state() == UpdateChecker::State::checking; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(checker.release().has_value() == (checker.state() == UpdateChecker::State::available),
          "A release without an update");
    return checker.state();
}

void testUpdateChecker() {
    using State = UpdateChecker::State;
    const std::string answer = R"({"tag_name": "v0.3.0", "html_url": "https://x", "assets": []})";
    check(look("0.2.0", answer) == State::available, "A new release is not found");
    check(look("0.3.0", answer) == State::upToDate, "The same release is new");
    check(look("0.4.0", answer) == State::upToDate, "An old release is new");
    check(look("0.2.0", std::nullopt) == State::failed, "No failure without an answer");
    check(look("0.2.0", "{}") == State::failed, "No failure with a wrong answer");
    check(look("dev-15cd307", answer) == State::idle, "A development build looks for updates");
}

void testEncoding() {
    check(utf8ToWindows1252("\xc3\xa9t\xc3\xa9 \xe2\x82\xac \xc5\x93") == "\xe9t\xe9 \x80 \x9c",
          "Wrong Windows-1252 text");
    check(utf8ToWindows1252("\xe6\x97\xa5") == "?", "A missing character is not replaced");
    check(utf8ToWindows1252("a\xc3") == "a?", "A cut character is not replaced");
}

void testTranslation() {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() /
        ("minigolf-languages-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory / "xx");
    std::ofstream(directory / "xx" / "port.txt", std::ios::binary)
        << "# comment\n@name = Test\nYes = Oui\nVersion %s = %d\nTwo\\nlines = Deux\\nlignes\n"
           "@text.8101 = Jouer\nNo =\nbroken\n";
    std::vector<std::string> warnings;
    Translation::parse("Version %s = %d\nbroken\n", &warnings);
    check(warnings.size() == 2, "Wrong lines are not told");

    setLanguagesDirectory(directory);
    const auto languages = availableLanguages();
    check(languages.size() == 2 && languages[0].id.empty() && languages[1].name == "Test",
          "Wrong list of languages");
    useLanguage("xx", "en");
    check(currentLanguage() == "xx" && tr("Yes") == "Oui", "A text is not translated");
    check(tr("No") == "No" && tr("Unknown") == "Unknown", "A missing text is not in English");
    check(tr("Version %s") == "Version %s", "A translation without its code is used");
    check(tr("Two\nlines") == "Deux\nlignes", "Wrong line breaks");
    check(translateGameText("@text.8101", "Play") == "Jouer" &&
              translateGameText("@text.1", "Play") == "Play",
          "Wrong texts of the game");
    check(replacementDirectory() == directory / "xx", "Wrong folder of pictures");
    // The files of the game are already in this language: they win.
    useLanguage("", "xx");
    check(tr("Yes") == "Oui" && translateGameText("@text.8101", "Play") == "Play" &&
              replacementDirectory().empty(),
          "The texts of the game were replaced");
    useLanguage("../xx", "en");
    check(currentLanguage() == "en" && tr("Yes") == "Yes", "A folder elsewhere is used");
    std::filesystem::remove_all(directory);
}

void testEnhancements() {
    using game::Enhancements;
    Enhancements first;
    check(!first.edition && !first.checkUpdates, "Something is chosen before the player");
    check(!first.inUse().computers && !first.inUse().smoothing && !first.inUse().longAimLine &&
              !first.inUse().preciseAim && !first.inUse().fastForward && !first.inUse().quickTransitions,
          "The original has enhancements");
    first.edition = Enhancements::Edition::enhanced;
    first.checkUpdates = false;
    first.computerSpeed = 4;
    first.longAimLine = false;
    check(first.cdMusic, "The CD does not come first, as in the original");
    first.cdMusic = false;
    first.language = "fr";
    first.networkAddress = "golf.example:19971";
    Enhancements second;
    second.read(first.write());
    check(second.enhanced() && second.checkUpdates == false && second.computerSpeed == 4 &&
              !second.longAimLine && !second.cdMusic && second.language == "fr" &&
              second.inUse().computers &&
              second.networkAddress == first.networkAddress,
          "The choices are not kept");
    second.read("Edition=original\r\nComputerSpeed=3\r\nComputers=maybe\r\nnothing\r\n");
    check(!second.enhanced() && second.computerSpeed == 4 && second.computers,
          "Wrong values are used");
    second.computerSpeed = 4;
    check(second.inUse().computerSpeed == 1, "The original is faster");
}

}  // namespace

int main() {
    try {
        testVersions();
        testUpdateChecker();
        testEncoding();
        testTranslation();
        testEnhancements();
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Port tests passed\n";
    return 0;
}
