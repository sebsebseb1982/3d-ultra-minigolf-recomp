#include "platform/sdl_audio.hpp"

#include "engine/course.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

namespace minigolf {
namespace {

constexpr int kSampleRate = 44100;
constexpr int kBufferFrames = 1024;
constexpr int kWaitingMusic = 0x2b;  // Follows the volume of the music.
constexpr float kSynthesizerGain = 2;
constexpr std::string_view kDefaultSong = "theme";

// Attenuation in decibels of each volume, at 0x4580b8 in the original.
constexpr std::array<std::uint8_t, 100> kAttenuations = {
    100, 93, 87, 80, 73, 67, 60, 56, 52, 48, 44, 40, 40, 38, 36, 34, 32, 30, 28, 27,
    26,  25, 24, 23, 22, 20, 20, 19, 19, 18, 18, 17, 17, 17, 16, 16, 16, 15, 15, 14,
    14,  14, 13, 13, 13, 12, 12, 12, 11, 11, 10, 10, 10, 9,  9,  9,  9,  8,  8,  8,
    8,   8,  7,  7,  7,  7,  7,  6,  6,  6,  6,  6,  5,  5,  5,  5,  4,  4,  4,  4,
    3,   3,  3,  3,  2,  2,  2,  2,  2,  1,  1,  1,  1,  1,  0,  0,  0,  0,  0,  0};

float decibels(int attenuation) {
    return std::pow(10.0F, static_cast<float>(-attenuation) / 20);
}

// Keeps the audio thread away while voices and music change.
class DeviceLock {
public:
    explicit DeviceLock(SDL_AudioDeviceID device) : device_(device) {
        if (device_ != 0) {
            SDL_LockAudioDevice(device_);
        }
    }
    ~DeviceLock() {
        if (device_ != 0) {
            SDL_UnlockAudioDevice(device_);
        }
    }
    DeviceLock(const DeviceLock&) = delete;
    DeviceLock& operator=(const DeviceLock&) = delete;

private:
    SDL_AudioDeviceID device_;
};

}  // namespace

SdlAudio::SdlAudio(const std::filesystem::path& gameDirectory, bool synthesizer,
                   std::optional<engine::CdImage> cd)
    : resources_(engine::openGameResources(gameDirectory)),
      files_(gameDirectory),
      cd_(std::move(cd)),
      synthesizer_(kSampleRate) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        SDL_AudioSpec wanted{};
        wanted.freq = kSampleRate;
        wanted.format = AUDIO_F32SYS;
        wanted.channels = 2;
        wanted.samples = kBufferFrames;
        wanted.userdata = this;
        wanted.callback = [](void* self, Uint8* stream, int size) {
            static_cast<SdlAudio*>(self)->mix(
                {reinterpret_cast<float*>(stream), static_cast<std::size_t>(size) / sizeof(float)});
        };
        SDL_AudioSpec obtained{};
        device_ = SDL_OpenAudioDevice(nullptr, 0, &wanted, &obtained, 0);
    }
    if (device_ == 0) {
        std::cerr << "No sound: " << SDL_GetError() << '\n';
        return;
    }
    // Tests use the dummy driver, and have to stay silent.
    if (!synthesizer && std::string_view(SDL_GetCurrentAudioDriver()) != "dummy") {
        systemMusic_ = openSystemMusic();
    }
    SDL_PauseAudioDevice(device_, 0);
}

SdlAudio::~SdlAudio() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
    }
}

void SdlAudio::setCourse(const engine::Course* course) {
    course_ = course;
    std::erase_if(sounds_, [](const auto& entry) { return entry.first < 0; });
}

// FUN_004179f0.
SdlAudio::SoundPointer SdlAudio::load(int sound) {
    const auto found = sounds_.find(sound);
    if (found != sounds_.end()) {
        return found->second;
    }
    SoundPointer result;
    try {
        char name[32];
        std::vector<std::uint8_t> data;
        if (sound > 0) {
            std::snprintf(name, sizeof name, "DIGI_%03d.WAX", sound);
            data = resources_->read(name);
        } else if (course_ != nullptr) {
            std::snprintf(name, sizeof name, ".%03d", -sound);
            data = course_->read(name);
        }
        if (!data.empty()) {
            result = std::make_shared<engine::Sound>(engine::decodeWax(data));
        }
    } catch (const std::runtime_error& error) {
        std::cerr << "Sound " << sound << ": " << error.what() << '\n';
    }
    sounds_.emplace(sound, result);
    return result;
}

float SdlAudio::gain(int sound, int volume) const {
    const int option = sound == kWaitingMusic ? options_.musicVolume : options_.soundVolume;
    const int level = std::clamp(volume * option / 100, 0, 99);
    return decibels(kAttenuations[static_cast<std::size_t>(level)]);
}

// FUN_004177d0.
bool SdlAudio::play(int sound, const game::SoundParameters& parameters) {
    if (!options_.sound || sound == 0 || device_ == 0 || parameters.volume < 1) {
        return false;
    }
    const SoundPointer data = load(sound);
    if (data == nullptr || data->samples.empty()) {
        return false;
    }
    Voice voice;
    voice.id = sound;
    voice.sound = data;
    voice.step = double(data->sampleRate) / kSampleRate;
    voice.loop = parameters.loop;
    voice.gain = gain(sound, parameters.volume);
    // The setting turns down the opposite side, in decibels.
    const int pan = std::clamp(parameters.pan, -100, 100);
    voice.left = decibels(std::max(pan, 0));
    voice.right = decibels(std::max(-pan, 0));

    const DeviceLock lock(device_);
    Voice* free = nullptr;
    for (Voice& other : voices_) {
        if (other.id == sound) {
            return false;
        }
        if (other.id == 0 && free == nullptr) {
            free = &other;
        }
    }
    if (free == nullptr) {
        return false;
    }
    *free = std::move(voice);
    return true;
}

void SdlAudio::stop(int sound) {
    const DeviceLock lock(device_);
    for (Voice& voice : voices_) {
        if (voice.id == sound) {
            voice = {};
        }
    }
}

// FUN_004176d0.
void SdlAudio::stopAll() {
    const DeviceLock lock(device_);
    voices_.fill({});
}

void SdlAudio::setVolume(int sound, int volume) {
    const DeviceLock lock(device_);
    for (Voice& voice : voices_) {
        if (voice.id == sound) {
            voice.gain = gain(sound, volume);
        }
    }
}

void SdlAudio::playFilm(const engine::Sound& sound) {
    playMusic("");
    Voice voice;
    voice.id = kFilm;
    voice.sound = std::make_shared<engine::Sound>(sound);
    voice.step = double(sound.sampleRate) / kSampleRate;
    voice.gain = 1;
    const DeviceLock lock(device_);
    voices_.fill({});
    if (!sound.samples.empty()) {
        voices_[0] = std::move(voice);
    }
}

std::uint32_t SdlAudio::duration(int sound) {
    const SoundPointer data = sound != 0 ? load(sound) : nullptr;
    return data != nullptr ? data->ticks : 0;
}

void SdlAudio::setOptions(const Options& options) {
    const bool musicChanged = options.music != options_.music;
    {
        const DeviceLock lock(device_);
        options_ = options;
        musicGain_ = static_cast<float>(options.musicVolume) / 100;
        if (!options.sound) {
            voices_.fill({});
        }
    }
    if (musicChanged) {
        startMusic();
    }
}

void SdlAudio::setCdMusic(bool used) {
    if (used != cdMusic_) {
        cdMusic_ = used;
        if (cd_) {
            startMusic();
        }
    }
}

// FUN_00422b00: the CD first, then the MIDI file.
void SdlAudio::playMusic(const std::string& course) {
    musicCourse_ = course;
    startMusic();
}

// Null if the music has to come from a MIDI file.
SdlAudio::SoundPointer SdlAudio::loadCdTrack() const {
    if (!cd_ || !cdMusic_ || !options_.music || musicCourse_.empty() || device_ == 0) {
        return nullptr;
    }
    const int track = engine::cdTrack(musicCourse_);
    if (!cd_->hasTrack(track)) {
        return nullptr;
    }
    try {
        return std::make_shared<engine::Sound>(cd_->read(track));
    } catch (const std::runtime_error& error) {
        std::cerr << "Music of the CD: " << error.what() << '\n';
        return nullptr;
    }
}

void SdlAudio::startMusic() {
    Voice voice;
    voice.sound = loadCdTrack();
    voice.loop = true;
    const bool fromCd = voice.sound != nullptr;
    {
        const DeviceLock lock(device_);
        std::swap(cdVoice_, voice);  // The old track is freed after the lock.
    }
    std::optional<std::filesystem::path> file;
    if (!fromCd && options_.music && !musicCourse_.empty()) {
        file = files_.find("Mid\\" + musicCourse_ + ".mid");
        if (!file) {
            file = files_.find("Mid\\" + std::string(kDefaultSong) + ".mid");
        }
    }
    if (systemMusic_ != nullptr) {
        systemMusic_->play(file.value_or(std::filesystem::path{}));
        return;
    }
    std::optional<engine::MidiSong> song;
    if (file) {
        std::ifstream stream(*file, std::ios::binary);
        const std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(stream), {}};
        try {
            song.emplace(data);
        } catch (const std::runtime_error& error) {
            std::cerr << file->string() << ": " << error.what() << '\n';
        }
    }
    const DeviceLock lock(device_);
    song_ = std::move(song);
    synthesizer_.play(song_ ? &*song_ : nullptr);
}

void SdlAudio::update() {
    if (systemMusic_ != nullptr && systemMusic_->failed()) {
        std::cerr << "The MIDI sequencer of the system does not work: using the built-in one\n";
        systemMusic_.reset();
        startMusic();
    }
}

void SdlAudio::mixVoice(Voice& voice, std::span<float> output) {
    const engine::Sound& sound = *voice.sound;
    const auto channels = static_cast<std::size_t>(sound.channels);
    const std::size_t frames = sound.samples.size() / channels;
    const float left = voice.gain * voice.left / 32768;
    const float right = voice.gain * voice.right / 32768;
    for (std::size_t index = 0; index + 1 < output.size(); index += 2) {
        auto place = static_cast<std::size_t>(voice.position);
        if (place >= frames) {
            if (!voice.loop) {
                voice = {};
                return;
            }
            voice.position -= static_cast<double>(frames);
            place = static_cast<std::size_t>(voice.position) % frames;
        }
        const std::size_t next = place + 1 < frames ? place + 1 : (voice.loop ? 0 : place);
        const auto share = static_cast<float>(voice.position - std::floor(voice.position));
        const auto sample = [&](std::size_t channel) {
            const float first = sound.samples[place * channels + channel];
            const float second = sound.samples[next * channels + channel];
            return first + (second - first) * share;
        };
        output[index] += sample(0) * left;
        output[index + 1] += sample(channels - 1) * right;
        voice.position += voice.step;
    }
}

void SdlAudio::mix(std::span<float> output) {
    std::fill(output.begin(), output.end(), 0.0F);
    synthesizer_.render(output, musicGain_ * kSynthesizerGain);
    if (cdVoice_.sound != nullptr) {
        cdVoice_.gain = musicGain_;  // Like auxSetVolume in FUN_00415150.
        mixVoice(cdVoice_, output);
    }
    for (Voice& voice : voices_) {
        if (voice.id != 0) {
            mixVoice(voice, output);
        }
    }
    for (float& sample : output) {
        sample = std::clamp(sample, -1.0F, 1.0F);
    }
}

}  // namespace minigolf
