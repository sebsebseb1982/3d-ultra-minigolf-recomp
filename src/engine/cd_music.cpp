#include "engine/cd_music.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace minigolf::engine {
namespace {

namespace fs = std::filesystem;

constexpr int kSampleRate = 44100;
constexpr int kChannels = 2;
constexpr std::uint64_t kFrameSize = kChannels * sizeof(std::int16_t);
constexpr std::uint64_t kAudioSector = 2352;
constexpr std::uint64_t kSectorsPerSecond = 75;
// Tracks are kept in memory: none of the game reaches three minutes.
constexpr std::uint64_t kLongestTrack = 15 * 60 * kSectorsPerSecond * kAudioSector;
constexpr std::uintmax_t kLargestCue = 1 << 20;

static_assert(std::endian::native == std::endian::little, "The samples are read as they are");

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    });
    return result;
}

// In UTF-8 and in small letters, to compare names.
std::string nameOf(const fs::path& path) {
    const std::u8string name = path.filename().u8string();
    return lower({reinterpret_cast<const char*>(name.data()), name.size()});
}

std::vector<fs::path> filesOf(const fs::path& directory) {
    std::vector<fs::path> files;
    std::error_code error;
    for (fs::directory_iterator entry(directory, error), end; !error && entry != end;
         entry.increment(error)) {
        std::error_code ignored;
        if (entry->is_regular_file(ignored)) {
            files.push_back(entry->path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// The file that a cue sheet names, next to it whatever its case, or else that
// of the same name as the sheet: both are often renamed.
fs::path imageFile(const fs::path& cueFile, const std::string& name) {
    const std::string wanted = lower(name.substr(name.find_last_of("/\\") + 1));
    const std::string usual = nameOf(fs::path(cueFile).replace_extension(".bin"));
    const std::vector<fs::path> files = filesOf(cueFile.parent_path());
    for (const std::string& candidate : {wanted, usual}) {
        const auto found = std::find_if(files.begin(), files.end(), [&](const fs::path& file) {
            return nameOf(file) == candidate;
        });
        if (found != files.end()) {
            return *found;
        }
    }
    throw std::runtime_error("the file " + name + " is missing");
}

// The first word, or what is between quotation marks.
std::string takeWord(std::istream& line) {
    std::string word;
    line >> std::ws;
    if (line.peek() == '"') {
        line.get();
        std::getline(line, word, '"');
    } else {
        line >> word;
    }
    return word;
}

// Minutes, seconds and sectors.
std::uint64_t parseTime(const std::string& text) {
    unsigned minutes = 0;
    unsigned seconds = 0;
    unsigned sectors = 0;
    char first = 0;
    char second = 0;
    std::istringstream input(text);
    if (!(input >> minutes >> first >> seconds >> second >> sectors) || first != ':' ||
        second != ':' || minutes > 999 || seconds >= 60 || sectors >= kSectorsPerSecond) {
        throw std::runtime_error("invalid time: " + text);
    }
    return (std::uint64_t{minutes} * 60 + seconds) * kSectorsPerSecond + sectors;
}

// Bytes of each sector of a track such as AUDIO or MODE1/2352.
std::uint64_t sectorSize(const std::string& type) {
    if (type == "audio") {
        return kAudioSector;
    }
    for (const std::uint64_t size : {2048, 2336, 2352}) {
        if (type.ends_with('/' + std::to_string(size))) {
            return size;
        }
    }
    throw std::runtime_error("unknown type of track: " + type);
}

}  // namespace

CdImage::CdImage(const fs::path& cueFile) : cueFile_(cueFile) {
    std::error_code error;
    const std::uintmax_t cueSize = fs::file_size(cueFile, error);
    std::ifstream input(cueFile, std::ios::binary);
    if (error || !input || cueSize > kLargestCue) {
        throw std::runtime_error("the file cannot be read");
    }

    fs::path file;
    std::uint64_t fileSize = 0;
    int number = 0;               // Of the current track.
    bool audio = false;
    bool started = false;         // It has an index.
    std::uint64_t size = 0;       // Of its sectors.
    std::uint64_t sizeBefore = 0;  // Of those of the track before it.
    // The last known place of the file: sectors may change size between tracks.
    std::uint64_t sector = 0;
    std::uint64_t offset = 0;
    int open = 0;                 // The audio track whose end is not known yet.
    const auto close = [&](std::uint64_t end) {
        if (open != 0) {
            Track& track = tracks_.at(open);
            track.end = std::min(end, fileSize);
            if (track.begin >= track.end) {
                tracks_.erase(open);  // The file is cut before it.
            }
            open = 0;
        }
    };

    for (std::string text; std::getline(input, text);) {
        std::istringstream line(text);
        const std::string command = lower(takeWord(line));
        if (command == "file") {
            close(fileSize);
            const std::string name = takeWord(line);
            if (lower(takeWord(line)) != "binary") {
                throw std::runtime_error("only BINARY files can be used");
            }
            file = imageFile(cueFile, name);
            fileSize = fs::file_size(file);
            sector = offset = 0;
        } else if (command == "track") {
            const int last = number;
            line >> number;
            const std::string type = lower(takeWord(line));
            if (file.empty() || number <= last || number > 99) {
                throw std::runtime_error("invalid track: " + text);
            }
            sizeBefore = size;
            size = sectorSize(type);
            audio = type == "audio";
            started = false;
        } else if (command == "index") {
            int index = -1;
            line >> index;
            const std::uint64_t place = parseTime(takeWord(line));
            if (number == 0 || index < 0 || place < sector) {
                throw std::runtime_error("invalid index: " + text);
            }
            // What is before the first index belongs to the previous track.
            offset += (place - sector) * (started ? size : sizeBefore);
            sector = place;
            if (!started) {
                close(offset);
                started = true;
            }
            if (index == 1 && audio) {
                tracks_[number] = {file, offset, fileSize};
                open = number;
            }
        }
    }
    close(fileSize);
}

std::optional<CdImage> CdImage::find(const fs::path& directory) {
    for (const fs::path& file : filesOf(directory)) {
        if (!nameOf(file).ends_with(".cue")) {
            continue;
        }
        try {
            CdImage image(file);
            if (image.trackCount() != 0) {
                return image;
            }
        } catch (const std::runtime_error& error) {
            std::cerr << nameOf(file) << ": " << error.what() << '\n';
        }
    }
    return std::nullopt;
}

std::optional<CdImage> findCdImage(const fs::path& dataDirectory, const fs::path& gameDirectory) {
    std::optional<CdImage> image = CdImage::find(dataDirectory);
    return image ? image : CdImage::find(gameDirectory);
}

Sound CdImage::read(int number) const {
    const auto found = tracks_.find(number);
    if (found == tracks_.end()) {
        throw std::runtime_error("the CD has no audio track " + std::to_string(number));
    }
    const Track& track = found->second;
    const std::uint64_t frames =
        std::min(track.end - track.begin, kLongestTrack) / kFrameSize;
    Sound sound;
    sound.channels = kChannels;
    sound.sampleRate = kSampleRate;
    sound.samples.resize(static_cast<std::size_t>(frames * kChannels));
    std::ifstream input(track.file, std::ios::binary);
    input.seekg(static_cast<std::streamoff>(track.begin));
    input.read(reinterpret_cast<char*>(sound.samples.data()),
               static_cast<std::streamsize>(frames * kFrameSize));
    if (!input) {
        throw std::runtime_error("the audio track " + std::to_string(number) +
                                 " cannot be read");
    }
    sound.ticks = static_cast<std::uint32_t>(frames * 60 / kSampleRate);
    return sound;
}

// The table at 0x4578d8, and at 0x44c6c0 in the French version. Its numbers do
// not count the track of the data.
int cdTrack(std::string_view course) {
    struct Entry {
        std::string_view course;
        int track;
    };
    constexpr std::array<Entry, 18> kTracks = {{
        {"windmill", 3}, {"rocket", 4},    {"litehous", 5},  {"neptunes", 6}, {"sawmill", 8},
        {"fairylnd", 7}, {"bigshoe", 8},   {"fort", 9},      {"lostmine", 10}, {"hauntedh", 11},
        {"volcano", 12}, {"jungle", 13},   {"mooncrat", 14}, {"bugs", 15},    {"snowman", 16},
        {"dinosaur", 17}, {"moonbase", 4}, {"wackytim", 18},
    }};
    constexpr int kMenus = 2;
    const std::string name = lower(course);
    const auto found = std::find_if(kTracks.begin(), kTracks.end(),
                                    [&](const Entry& entry) { return entry.course == name; });
    return found != kTracks.end() ? found->track : kMenus;
}

}  // namespace minigolf::engine
