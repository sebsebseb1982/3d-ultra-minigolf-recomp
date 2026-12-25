#pragma once

#include <cstdint>
#include <string>

namespace minigolf::engine {
class Course;
}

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

    // The course that holds the sounds of negative numbers; it must stay valid
    // until the next call. Sounds already playing are not affected.
    virtual void setCourse(const engine::Course* course) = 0;
    // False if the sound was not started, for example when already playing.
    virtual bool play(int sound, const SoundParameters& parameters) = 0;
    virtual void stop(int sound) = 0;
    // Stops every sound, but not the music.
    virtual void stopAll() = 0;
    virtual void setVolume(int sound, int volume) = 0;
    // Loops the music of a course, given by the name of its files, or the
    // theme if it has none. An empty name stops the music.
    virtual void playMusic(const std::string& course) = 0;
    // Length in ticks, rounded up.
    virtual std::uint32_t duration(int sound) = 0;
};

// For tests and data checks: every sound plays, and lasts one second.
class SilentOutput final : public SoundOutput {
public:
    void setCourse(const engine::Course*) override {}
    bool play(int, const SoundParameters&) override { return true; }
    void stop(int) override {}
    void stopAll() override {}
    void setVolume(int, int) override {}
    void playMusic(const std::string&) override {}
    std::uint32_t duration(int) override { return 60; }
};

}  // namespace minigolf::game
