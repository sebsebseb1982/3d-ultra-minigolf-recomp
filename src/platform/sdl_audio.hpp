#pragma once

#include "core/data_locator.hpp"
#include "engine/midi.hpp"
#include "engine/resource.hpp"
#include "engine/wax.hpp"
#include "game/sound_output.hpp"
#include "platform/music.hpp"

#include <SDL.h>

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace minigolf {

// Sounds and music of the game. Without an audio device, everything is silent.
class SdlAudio final : public game::SoundOutput {
public:
    struct Options {
        bool sound = true;
        bool music = true;
        int soundVolume = 70;  // 0 to 100.
        int musicVolume = 40;
    };

    // The built-in synthesizer replaces the sequencer of the system if there
    // is none or if asked.
    SdlAudio(const std::filesystem::path& gameDirectory, bool synthesizer);
    ~SdlAudio() override;
    SdlAudio(const SdlAudio&) = delete;
    SdlAudio& operator=(const SdlAudio&) = delete;

    void setOptions(const Options& options);
    // Restarts what has to be; to be called regularly.
    void update();

    void setCourse(const engine::Course* course) override;
    bool play(int sound, const game::SoundParameters& parameters) override;
    void stop(int sound) override;
    void stopAll() override;
    void setVolume(int sound, int volume) override;
    void playMusic(const std::string& course) override;
    std::uint32_t duration(int sound) override;

    // The sound of a film, whatever the options; everything else stops.
    void playFilm(const engine::Sound& sound);
    void stopFilm() { stop(kFilm); }

private:
    static constexpr int kFilm = 1 << 30;  // Number of its sound.

    using SoundPointer = std::shared_ptr<const engine::Sound>;
    struct Voice {
        int id = 0;  // 0 when free.
        SoundPointer sound;
        double position = 0;  // In frames.
        double step = 1;
        bool loop = false;
        float gain = 0;
        float left = 1;
        float right = 1;
    };

    SoundPointer load(int sound);
    void startMusic();
    void mix(std::span<float> output);
    float gain(int sound, int volume) const;
    static void mixVoice(Voice& voice, std::span<float> output);

    std::unique_ptr<engine::ResourceManager> resources_;
    DataDirectory files_;
    const engine::Course* course_ = nullptr;
    std::map<int, SoundPointer> sounds_;  // Null for missing ones.
    Options options_;
    std::string musicCourse_;

    SDL_AudioDeviceID device_ = 0;
    // What follows is shared with the audio thread.
    std::array<Voice, 32> voices_;
    std::optional<engine::MidiSong> song_;
    engine::Synthesizer synthesizer_;
    float musicGain_ = 0;

    std::unique_ptr<SystemMusic> systemMusic_;
};

}  // namespace minigolf
