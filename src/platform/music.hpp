#pragma once

#include <filesystem>
#include <memory>

namespace minigolf {

// Plays a MIDI file in a loop with the sequencer of the system, as the game
// does. It works in its own thread: opening a sequencer can take a second.
class SystemMusic {
public:
    virtual ~SystemMusic() = default;

    // An empty path stops the music.
    virtual void play(const std::filesystem::path& file) = 0;
    // True once a file could not be played.
    virtual bool failed() const = 0;
};

// Null where the system has no sequencer.
std::unique_ptr<SystemMusic> openSystemMusic();

}  // namespace minigolf
