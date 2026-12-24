#include "engine/midi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace minigolf::engine {
namespace {

constexpr int kDrumChannel = 9;
constexpr double kEndPause = 0.5;  // Seconds before starting again.
constexpr float kMix = 0.16F;      // Leaves room for many voices.

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}

    std::size_t remaining() const noexcept { return data_.size(); }
    std::uint8_t byte() { return take(1)[0]; }
    std::uint8_t peek() const {
        if (data_.empty()) {
            throw std::runtime_error("Truncated MIDI file");
        }
        return data_.front();
    }
    std::uint32_t number(std::size_t size) {
        std::uint32_t value = 0;
        for (const std::uint8_t byte : take(size)) {
            value = value << 8 | byte;
        }
        return value;
    }
    std::uint32_t variable() {
        std::uint32_t value = 0;
        for (int count = 0; count < 4; ++count) {
            const std::uint8_t next = byte();
            value = value << 7 | (next & 0x7fU);
            if ((next & 0x80) == 0) {
                break;
            }
        }
        return value;
    }
    std::span<const std::uint8_t> take(std::size_t size) {
        if (size > data_.size()) {
            throw std::runtime_error("Truncated MIDI file");
        }
        const auto result = data_.first(size);
        data_ = data_.subspan(size);
        return result;
    }

private:
    std::span<const std::uint8_t> data_;
};

struct TickEvent {
    std::uint64_t tick;
    std::uint32_t tempo;  // Microseconds per quarter note, or 0.
    MidiEvent event;
};

void readTrack(Reader track, std::vector<TickEvent>& events) {
    std::uint64_t tick = 0;
    std::uint8_t status = 0;
    while (track.remaining() != 0) {
        tick += track.variable();
        if ((track.peek() & 0x80) != 0) {
            status = track.byte();
        }
        if (status == 0xff) {
            const std::uint8_t type = track.byte();
            Reader content(track.take(track.variable()));
            if (type == 0x51 && content.remaining() >= 3) {
                events.push_back({tick, std::max(content.number(3), 1U), {}});
            } else if (type == 0x2f) {
                break;
            }
        } else if (status == 0xf0 || status == 0xf7) {
            track.take(track.variable());
        } else if (status >= 0x80 && status < 0xf0) {
            MidiEvent event;
            event.status = status;
            event.first = track.byte() & 0x7f;
            const int kind = status >> 4;
            if (kind != 0xc && kind != 0xd) {
                event.second = track.byte() & 0x7f;
            }
            events.push_back({tick, 0, event});
        } else {
            throw std::runtime_error("Invalid MIDI event");
        }
    }
}

}  // namespace

MidiSong::MidiSong(std::span<const std::uint8_t> file) {
    Reader reader(file);
    if (reader.number(4) != 0x4d546864 || reader.number(4) != 6) {  // "MThd"
        throw std::runtime_error("Not a MIDI file");
    }
    const std::uint32_t format = reader.number(2);
    const std::uint32_t tracks = reader.number(2);
    const std::uint32_t division = reader.number(2);
    if (format > 1 || division == 0 || (division & 0x8000) != 0) {
        throw std::runtime_error("Unsupported MIDI file");
    }
    std::vector<TickEvent> ticks;
    for (std::uint32_t track = 0; track < tracks && reader.remaining() >= 8;) {
        const std::uint32_t type = reader.number(4);
        const std::uint32_t size = reader.number(4);
        const auto content = reader.take(std::min<std::size_t>(size, reader.remaining()));
        if (type == 0x4d54726b) {  // "MTrk"
            readTrack(Reader(content), ticks);
            ++track;
        }
    }
    std::stable_sort(ticks.begin(), ticks.end(),
                     [](const TickEvent& a, const TickEvent& b) { return a.tick < b.tick; });
    double tickLength = 500'000 / 1e6 / division;
    std::uint64_t lastTick = 0;
    for (const TickEvent& entry : ticks) {
        duration += double(entry.tick - lastTick) * tickLength;
        lastTick = entry.tick;
        if (entry.tempo != 0) {
            tickLength = entry.tempo / 1e6 / division;
        } else {
            events.push_back(entry.event);
            events.back().time = duration;
        }
    }
}

Synthesizer::Synthesizer(int sampleRate) : sampleRate_(static_cast<float>(sampleRate)) {
    for (std::size_t index = 0; index < sine_.size(); ++index) {
        sine_[index] = static_cast<float>(
            std::sin(double(index) * 2 * 3.14159265358979323846 / double(sine_.size())));
    }
}

// Multiplier per sample that leaves the given share after a second.
float Synthesizer::perSecond(float remaining) const {
    return std::pow(remaining, 1 / sampleRate_);
}

void Synthesizer::reset() {
    channels_.fill({});
    voices_.fill({});
    next_ = 0;
    time_ = 0;
}

void Synthesizer::play(const MidiSong* song) {
    reset();
    song_ = song;
}

void Synthesizer::render(std::span<float> interleaved, float gain) {
    if (song_ == nullptr || song_->events.empty()) {
        return;
    }
    std::size_t done = 0;
    const std::size_t frames = interleaved.size() / 2;
    while (done < frames) {
        const double until =
            next_ < song_->events.size() ? song_->events[next_].time : song_->duration + kEndPause;
        const double wait = std::ceil((until - time_) * sampleRate_);
        const auto count = static_cast<std::size_t>(
            std::clamp(wait, 0.0, static_cast<double>(frames - done)));
        if (count != 0) {
            renderVoices(interleaved.data() + done * 2, count, gain);
            done += count;
            time_ += static_cast<double>(count) / sampleRate_;
        } else if (next_ < song_->events.size()) {
            handle(song_->events[next_++]);
        } else {
            reset();
        }
    }
}

void Synthesizer::handle(const MidiEvent& event) {
    const int index = event.status & 0xf;
    Channel& channel = channels_[static_cast<std::size_t>(index)];
    switch (event.status >> 4) {
        case 0x8: stopNote(index, event.first); break;
        case 0x9:
            if (event.second != 0) {
                startNote(index, event.first, event.second);
            } else {
                stopNote(index, event.first);
            }
            break;
        case 0xb: controlChange(channel, index, event.first, event.second); break;
        case 0xc: channel.program = event.first; break;
        case 0xe:
            channel.bend = static_cast<float>((event.second << 7 | event.first) - 8192) / 8192 *
                           channel.bendRange;
            break;
        default: break;
    }
}

void Synthesizer::controlChange(Channel& channel, int index, int control, int value) {
    const float share = static_cast<float>(value) / 127;
    switch (control) {
        case 6:
            if (channel.parameter == 0) {
                channel.bendRange = static_cast<float>(value);
            }
            break;
        case 7: channel.volume = share; break;
        case 10: channel.pan = share; break;
        case 11: channel.expression = share; break;
        case 64:
            channel.sustain = value >= 64;
            if (!channel.sustain) {
                for (Voice& voice : voices_) {
                    if (voice.channel == index) {
                        voice.sustained = false;
                    }
                }
            }
            break;
        case 100: channel.parameter = (channel.parameter & 0x3f80) | value; break;
        case 101: channel.parameter = (channel.parameter & 0x7f) | value << 7; break;
        case 120:
        case 123: silence(index); break;
        case 121:
            channel.expression = 1;
            channel.bend = 0;
            channel.sustain = false;
            break;
        default: break;
    }
}

void Synthesizer::silence(int channel) {
    for (Voice& voice : voices_) {
        if (voice.channel == channel) {
            voice.held = false;
            voice.sustained = false;
        }
    }
}

void Synthesizer::stopNote(int channel, int note) {
    for (Voice& voice : voices_) {
        if (voice.active && voice.held && voice.channel == channel && voice.note == note) {
            voice.held = false;
            voice.sustained = channels_[static_cast<std::size_t>(channel)].sustain;
        }
    }
}

void Synthesizer::startNote(int channel, int note, int velocity) {
    // A free voice, else the oldest among those that are fading, else of all.
    const auto priority = [](const Voice& voice) {
        return voice.active ? (voice.held || voice.sustained ? 2 : 1) : 0;
    };
    Voice& voice = *std::min_element(
        voices_.begin(), voices_.end(), [&](const Voice& a, const Voice& b) {
            return priority(a) != priority(b) ? priority(a) < priority(b) : a.age < b.age;
        });
    voice = {};
    voice.active = true;
    voice.held = true;
    voice.channel = channel;
    voice.note = note;
    voice.velocity = static_cast<float>(velocity * velocity) / (127 * 127);
    voice.age = ++age_;
    voice.frequency =
        440.0F * std::exp2(static_cast<float>(note - 69) / 12) / sampleRate_;
    if (channel == kDrumChannel) {
        setDrum(voice, note);
    } else {
        setInstrument(voice, channels_[static_cast<std::size_t>(channel)].program);
    }
}

// One sound per family of eight programs of General MIDI.
void Synthesizer::setInstrument(Voice& voice, int program) const {
    struct Patch {
        float ratio, depth, depthLeft, depthFloor;  // Modulation.
        float attack;                               // Seconds.
        float left;                                 // Level after a second.
        float sustain;
        float released;                             // Level left a second after the release.
        float gain;
    };
    static constexpr std::array<Patch, 16> kPatches = {{
        {1, 2.2F, 0.05F, 0.2F, 0.002F, 0.35F, 0, 1e-4F, 1.0F},        // Piano
        {3.5F, 1.6F, 0.01F, 0, 0.001F, 0.08F, 0, 1e-3F, 1.0F},        // Chromatic percussion
        {1, 1.2F, 1, 1.2F, 0.01F, 1, 1, 1e-8F, 0.6F},                 // Organ
        {2, 1.8F, 0.03F, 0.1F, 0.002F, 0.25F, 0, 1e-4F, 1.0F},        // Guitar
        {1, 2.4F, 0.05F, 0.3F, 0.004F, 0.4F, 0.1F, 1e-5F, 1.3F},      // Bass
        {1, 1.0F, 1, 1.0F, 0.08F, 0.9F, 0.8F, 1e-3F, 0.6F},           // Strings
        {1, 0.9F, 1, 0.9F, 0.10F, 0.9F, 0.8F, 1e-3F, 0.6F},           // Ensemble
        {1, 2.6F, 0.5F, 1.4F, 0.03F, 0.8F, 0.7F, 1e-5F, 0.7F},        // Brass
        {1, 1.6F, 0.7F, 1.1F, 0.03F, 0.9F, 0.8F, 1e-5F, 0.7F},        // Reed
        {1, 0.4F, 0.8F, 0.2F, 0.04F, 0.9F, 0.8F, 1e-5F, 0.8F},        // Pipe
        {1, 2.8F, 0.8F, 1.8F, 0.01F, 0.9F, 0.7F, 1e-5F, 0.5F},        // Synth lead
        {0.5F, 0.8F, 1, 0.8F, 0.25F, 0.9F, 0.8F, 1e-2F, 0.5F},        // Synth pad
        {1.4F, 1.8F, 0.4F, 0.5F, 0.05F, 0.6F, 0.4F, 1e-2F, 0.5F},     // Synth effects
        {3, 2.0F, 0.02F, 0.1F, 0.002F, 0.12F, 0, 1e-4F, 1.0F},        // Ethnic
        {1.4F, 1.6F, 0.001F, 0, 0.001F, 0.01F, 0, 1e-4F, 1.1F},       // Percussive
        {2.7F, 3.0F, 0.5F, 1, 0.02F, 0.4F, 0.2F, 1e-3F, 0.4F},        // Sound effects
    }};
    const Patch& patch = kPatches[static_cast<std::size_t>(program / 8)];
    voice.ratio = patch.ratio;
    voice.depth = patch.depth * (0.5F + 0.5F * voice.velocity);
    voice.depthDecay = perSecond(patch.depthLeft);
    voice.depthFloor = patch.depthFloor;
    voice.attack = 1 / (patch.attack * sampleRate_);
    voice.decay = perSecond(patch.left);
    voice.sustainLevel = patch.sustain;
    voice.release = perSecond(patch.released);
    voice.velocity *= patch.gain;
    if (program / 8 == 15) {
        voice.noise = 0.5F;
    }
}

void Synthesizer::setDrum(Voice& voice, int note) const {
    struct Drum {
        float frequency;  // Hertz.
        float swept;      // Frequency left after a second.
        float noise;
        float left;       // Level after a second.
        float gain;
    };
    Drum drum{400, 0.5F, 0.3F, 1e-6F, 0.5F};
    switch (note) {
        case 35:
        case 36: drum = {110, 0.002F, 0.02F, 1e-5F, 2.2F}; break;             // Bass drum
        case 37: drum = {900, 0.5F, 0.2F, 1e-14F, 0.8F}; break;               // Side stick
        case 38:
        case 40: drum = {190, 0.1F, 0.75F, 1e-6F, 1.3F}; break;               // Snare
        case 39: drum = {900, 1, 0.95F, 1e-7F, 0.9F}; break;                  // Clap
        case 42:
        case 44: drum = {6000, 1, 1, 1e-13F, 0.6F}; break;                    // Closed hi-hat
        case 46: drum = {6000, 1, 1, 1e-4F, 0.6F}; break;                     // Open hi-hat
        case 49:
        case 52:
        case 55:
        case 57: drum = {5000, 1, 1, 0.02F, 0.8F}; break;                     // Cymbals
        case 51:
        case 53:
        case 59: drum = {5200, 1, 0.8F, 0.005F, 0.4F}; break;                 // Ride
        case 54:
        case 69:
        case 70:
        case 82: drum = {7000, 1, 1, 1e-10F, 0.4F}; break;                    // Shakers
        case 56: drum = {800, 1, 0, 1e-5F, 0.6F}; break;                      // Cowbell
        case 75:
        case 76:
        case 77: drum = {note == 77 ? 800.0F : 1200.0F, 1, 0, 1e-12F, 0.7F}; break;
        case 80:
        case 81: drum = {4200, 1, 0, note == 81 ? 0.05F : 1e-6F, 0.3F}; break;  // Triangle
        case 41:
        case 43:
        case 45:
        case 47:
        case 48:
        case 50:                                                              // Toms
            drum = {70.0F + static_cast<float>(note - 41) * 14, 0.1F, 0.08F, 1e-4F, 1.6F};
            break;
        case 60:
        case 61:
        case 62:
        case 63:
        case 64:
        case 65:
        case 66:                                                              // Hand drums
            drum = {420.0F - static_cast<float>(note - 60) * 35, 0.4F, 0.05F, 1e-6F, 1.0F};
            break;
        default: break;
    }
    voice.drum = true;
    voice.frequency = drum.frequency / sampleRate_;
    voice.sweep = perSecond(drum.swept);
    voice.noise = drum.noise;
    voice.attack = 1 / (0.001F * sampleRate_);
    voice.decay = perSecond(drum.left);
    voice.release = voice.decay;
    voice.velocity *= drum.gain;
}

void Synthesizer::renderVoices(float* output, std::size_t frames, float gain) {
    const auto wave = [this](float phase) {
        const auto position = static_cast<std::int32_t>(phase * static_cast<float>(sine_.size()));
        return sine_[static_cast<std::size_t>(position) & (sine_.size() - 1)];
    };
    for (Voice& voice : voices_) {
        if (!voice.active) {
            continue;
        }
        const Channel& channel = channels_[static_cast<std::size_t>(voice.channel)];
        const float level = gain * kMix * voice.velocity * channel.volume * channel.volume *
                            channel.expression * channel.expression;
        const float left = level * std::sqrt(1 - channel.pan);
        const float right = level * std::sqrt(channel.pan);
        const float bend = voice.drum ? 1 : std::exp2(channel.bend / 12);
        const bool released = !voice.drum && !voice.held && !voice.sustained;
        for (std::size_t frame = 0; frame < frames; ++frame) {
            if (voice.rising) {
                voice.level += voice.attack;
                if (voice.level >= 1) {
                    voice.level = 1;
                    voice.rising = false;
                }
            }
            if (released) {
                voice.rising = false;
                voice.level *= voice.release;
            } else if (!voice.rising && voice.level > voice.sustainLevel) {
                voice.level *= voice.decay;
            }
            if (!voice.rising && voice.level < 1e-4F) {
                voice.active = false;
                break;
            }
            if (voice.depth > voice.depthFloor) {
                voice.depth *= voice.depthDecay;
            }
            float sample = wave(voice.carrier + 1 +
                                voice.depth * 0.159155F * wave(voice.modulator));
            if (voice.noise != 0) {
                noiseState_ = noiseState_ * 1664525U + 1013904223U;
                const float white = static_cast<float>(static_cast<std::int32_t>(noiseState_)) /
                                    2147483648.0F;
                // The difference of successive values removes the low sounds.
                const float bright = (white - voice.lastNoise) * 0.6F;
                voice.lastNoise = white;
                sample += (bright - sample) * voice.noise;
            }
            const float step = voice.frequency * bend;
            voice.frequency *= voice.sweep;
            voice.carrier += step;
            voice.carrier -= std::floor(voice.carrier);
            voice.modulator += step * voice.ratio;
            voice.modulator -= std::floor(voice.modulator);
            sample *= voice.level;
            output[frame * 2] += sample * left;
            output[frame * 2 + 1] += sample * right;
        }
    }
}

}  // namespace minigolf::engine
