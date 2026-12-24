#include "ui/edition.hpp"

namespace minigolf::ui {
namespace {

constexpr EditionDetails kEnglish11{
    .texts = "MENGLISH.DLX",
    .pictures = "MENGDIBS.DLX",
    .menu = "APPMENU",
    .player = "Player",
    .date = "%m/%d/%y",
    .firstDate = "04/15/97",
    .resetDate = "04/15/97",
    .namedEntries = {0x459b90, 0x459ba0, 0x459bb0},
    .dedications = 23,
    .dedicationShift = 0,
    .quickGame = false,
    .newGame = {.normal = {97, 332, 160, 36},
                .byHole = {96, 369, 124, 33},
                .race = {92, 406, 104, 27},
                .mainMenu = {3, 4, 96, 75}},
    .holes = {.cancel = {7, 3, 92, 73}, .help = {4, 425, 52, 51}},
    .playerPicture = {246, 14, 24, 24},
    .preferences = {.cancel = {15, 212, 92, 51}, .targeting = {412, 206, 104, 67}},
    .options = {.resume = {37, 57, 224, 25},
                .mainMenu = {42, 82, 252, 29},
                .restart = {46, 112, 228, 23},
                .otherHole = {51, 134, 188, 26},
                .realPutting = {196, 175, 96, 17},
                .barPutting = {200, 158, 96, 17},
                .aimLine = {74, 159, 112, 16},
                .powerBar = {79, 175, 100, 17}},
};

// Read in its own program: main menu 0x404630, options 0x404930, preferences
// 0x40a860, new game 0x41aa90, holes 0x41ae00, best scores 0x4268e0 and 0x426560.
constexpr EditionDetails kFrench10{
    .texts = "MFRENCH.DLX",
    .pictures = "MFREDIBS.DLX",
    .menu = "APPMENUFRE",
    .player = "Joueur",
    .date = "%d/%m/%y",
    .firstDate = "15/04/97",
    .resetDate = "15/05/97",  // Another month indeed.
    .namedEntries = {0x44e2e0, 0x44e2f0, 0x44e308},
    .dedications = 22,
    .dedicationShift = 0xb8c0,
    .quickGame = true,
    .newGame = {.normal = {97, 339, 130, 29},
                .byHole = {95, 367, 160, 35},
                .race = {92, 400, 178, 34},
                .mainMenu = {0, 0, 98, 80}},
    .holes = {.cancel = {7, 2, 91, 75}, .help = {4, 424, 52, 52}},
    .playerPicture = {210, 11, 24, 24},
    .preferences = {.cancel = {7, 220, 107, 42}, .targeting = {417, 214, 101, 58}},
    .options = {.resume = {41, 57, 178, 26},
                .mainMenu = {45, 82, 273, 26},
                .restart = {49, 110, 216, 22},
                .otherHole = {54, 136, 246, 23},
                .realPutting = {199, 176, 103, 15},
                .barPutting = {202, 159, 114, 15},
                .aimLine = {76, 161, 118, 14},
                .powerBar = {80, 175, 114, 16}},
};

}  // namespace

const EditionDetails& editionDetails(Edition edition) {
    return edition == Edition::french10 ? kFrench10 : kEnglish11;
}

}  // namespace minigolf::ui
