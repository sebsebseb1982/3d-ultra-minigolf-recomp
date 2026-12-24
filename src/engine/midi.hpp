#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::engine {

struct MidiEvent {
    double time = 0;  // Seconds from the start.
    std::uint8_t status = 0;
    std::uint8_t first = 0;
    std::uint8_t second = 0;
};

// The channel events of a standard MIDI file of format 0 or 1, in order.
struct MidiSong {
    explicit MidiSong(std::span<const std::uint8_t> file);

    std::vector<MidiEvent> events;
    double duration = 0;
};

// Plays songs with simple synthetic instruments, for systems without a MIDI
// sequencer. It does not imitate any particular sound card of the time.
class Synthesizer {
public:
    explicit Synthesizer(int sampleRate);

    // The song must outlive its playback; null stops the music.
    void play(const MidiSong* song);
    // Adds stereo samples to the buffer, scaled by the given gain. The song
    // starts again at its end.
    void render(std::span<float> interleaved, float gain);

private:
    struct Channel {
        int program = 0;
        float volume = 100.0F / 127;
        float expression = 1;
        float pan = 0.5F;
        float bend = 0;  // Semitones.
        float bendRange = 2;
        bool sustain = false;
        int parameter = 0x3fff;  // Registered parameter being set.
    };
    struct Voice {
        bool active = false;
        bool held = false;       // Its key is down.
        bool sustained = false;  // Kept by the pedal.
        bool drum = false;
        int channel = 0;
        int note = 0;
        float velocity = 0;
        float carrier = 0;       // Phases, in turns.
        float modulator = 0;
        float ratio = 1;         // Of the frequency of the modulator.
        float depth = 0;         // Of the modulation.
        float depthDecay = 1;    // Multipliers per sample.
        float depthFloor = 0;
        float level = 0;
        float attack = 0;        // Added per sample until the peak.
        bool rising = true;
        float decay = 1;
        float sustainLevel = 0;
        float release = 1;
        float noise = 0;         // Share of noise.
        float lastNoise = 0;
        float frequency = 0;     // Turns per sample without pitch bend.
        float sweep = 1;         // Of the frequency, per sample.
        std::uint32_t age = 0;
    };

    void handle(const MidiEvent& event);
    void controlChange(Channel& channel, int index, int control, int value);
    void startNote(int channel, int note, int velocity);
    void setInstrument(Voice& voice, int program) const;
    void setDrum(Voice& voice, int note) const;
    void stopNote(int channel, int note);
    void silence(int channel);
    void reset();
    void renderVoices(float* output, std::size_t frames, float gain);
    float perSecond(float remaining) const;

    float sampleRate_;
    std::array<float, 1024> sine_;
    std::array<Channel, 16> channels_;
    std::array<Voice, 40> voices_;
    const MidiSong* song_ = nullptr;
    std::size_t next_ = 0;
    double time_ = 0;
    std::uint32_t age_ = 0;
    std::uint32_t noiseState_ = 1;
};

}  // namespace minigolf::engine
