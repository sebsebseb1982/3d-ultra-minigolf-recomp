#pragma once

#include <cstdint>

namespace minigolf::game {

struct SoundParameters {
    bool loop = false;
    int pan = 0;       // -100 (left) to 100 (right).
    int volume = 100;  // 0 to 100.
};

// Plays the sounds that the simulation asks for. A positive number n is the
// shared resource DIGI_n.WAX, a negative one the resource -n of the course.
class SoundOutput {
public:
    virtual ~SoundOutput() = default;

    // False if the sound was not started, for example when already playing.
    virtual bool play(int sound, const SoundParameters& parameters) = 0;
    virtual void stop(int sound) = 0;
    virtual void setVolume(int sound, int volume) = 0;
    // Starts the music of a course, numbered from 1; 0 stops the music.
    virtual void playMusic(int course) = 0;
    // Length in ticks, rounded up.
    virtual std::uint32_t duration(int sound) = 0;
};

// For tests and data checks: every sound plays, and lasts one second.
class SilentOutput final : public SoundOutput {
public:
    bool play(int, const SoundParameters&) override { return true; }
    void stop(int) override {}
    void setVolume(int, int) override {}
    void playMusic(int) override {}
    std::uint32_t duration(int) override { return 60; }
};

}  // namespace minigolf::game
