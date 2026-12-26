#pragma once
// Sound: clips decoded from WAV files, and a software mixer that plays them as voices (volume,
// pitch, stereo pan, loops, fades, a voice cap). The mixer knows nothing of any platform: the
// platform layer opens an output device and pulls mixed frames from it on its audio thread
// (Mixer::mix is safe to call from there while the game thread plays and stops voices).
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "bg/error.hpp"

namespace bg::audio {

/// Decoded PCM: interleaved floats in [-1, 1].
struct Clip {
    int sampleRate = 44100;
    int channels = 1; // 1 or 2
    std::vector<float> samples;
    size_t frames() const { return channels > 0 ? samples.size() / static_cast<size_t>(channels) : 0; }
    double seconds() const { return sampleRate > 0 ? static_cast<double>(frames()) / sampleRate : 0; }
};

/// RIFF WAVE: PCM 8/16/24/32-bit or 32-bit float, mono or stereo (more channels are folded to
/// stereo). Anything else is an error.
Error decodeWav(std::span<const uint8_t> bytes, Clip* result);
Error loadWavFile(const std::string& path, Clip* result);

using ClipId = uint32_t;  // 0 = none
using VoiceId = uint32_t; // 0 = none

struct PlayParams {
    float volume = 1.0f;
    float pitch = 1.0f;  // playback-rate multiplier
    float pan = 0.0f;    // -1 left .. 1 right
    bool loop = false;
    float fadeInSeconds = 0.0f;
};

class Mixer {
public:
    explicit Mixer(int outputRate = 48000, int maxVoices = 32);

    int outputRate() const { return outputRate_; }

    /// Keeps a clip (resampled on the fly at play time). Returns its id.
    ClipId add(Clip clip);
    const Clip* clip(ClipId id) const;

    /// Starts a voice. When maxVoices are playing, the quietest one (then the oldest) stops.
    VoiceId play(ClipId clip, const PlayParams& params);
    /// Fades a voice out and stops it (0 s: at once).
    void stop(VoiceId voice, float fadeSeconds = 0.0f);
    void setVolume(VoiceId voice, float volume);
    bool playing(VoiceId voice) const;
    int activeVoices() const;
    void setMaxVoices(int count);
    /// The master gain (all voices).
    void setMasterVolume(float volume);

    /// Mixes `frames` stereo frames (interleaved L R) into `out`, overwriting it.
    void mix(float* out, int frames);

private:
    struct Voice {
        VoiceId id = 0;
        ClipId clip = 0;
        double position = 0; // in source frames
        double step = 1;     // source frames per output frame
        float volume = 1, pan = 0;
        float gain = 1;      // the fade envelope
        float fadeDelta = 0; // per output frame
        bool loop = false;
        bool stopping = false;
        uint64_t startedAt = 0;
    };

    int outputRate_;
    int maxVoices_;
    float master_ = 1.0f;
    std::vector<Clip> clips_;
    std::vector<Voice> voices_;
    VoiceId nextVoice_ = 1;
    uint64_t mixedFrames_ = 0;
    mutable std::mutex mutex_;
};

} // namespace bg::audio
