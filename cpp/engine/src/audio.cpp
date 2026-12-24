#include "bg/audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace bg::audio {

namespace {

uint32_t u32(std::span<const uint8_t> b, size_t at) {
    return static_cast<uint32_t>(b[at]) | static_cast<uint32_t>(b[at + 1]) << 8 | static_cast<uint32_t>(b[at + 2]) << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}
uint16_t u16(std::span<const uint8_t> b, size_t at) { return static_cast<uint16_t>(b[at] | b[at + 1] << 8); }

float sampleAt(std::span<const uint8_t> data, size_t at, int bits, bool isFloat) {
    switch (bits) {
    case 8: return (static_cast<float>(data[at]) - 128.0f) / 128.0f;
    case 16: return static_cast<float>(static_cast<int16_t>(u16(data, at))) / 32768.0f;
    case 24: {
        int32_t v = static_cast<int32_t>(static_cast<uint32_t>(data[at]) << 8 | static_cast<uint32_t>(data[at + 1]) << 16 | static_cast<uint32_t>(data[at + 2]) << 24);
        return static_cast<float>(v >> 8) / 8388608.0f;
    }
    case 32:
        if (isFloat) {
            const uint32_t bitsValue = u32(data, at);
            float f;
            std::memcpy(&f, &bitsValue, sizeof f);
            return f;
        }
        return static_cast<float>(static_cast<double>(static_cast<int32_t>(u32(data, at))) / 2147483648.0);
    default: return 0;
    }
}

} // namespace

Clip decodeWav(std::span<const uint8_t> b) {
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) throw std::runtime_error("not a RIFF WAVE file");
    int format = 0, channels = 0, rate = 0, bits = 0;
    std::span<const uint8_t> data;
    for (size_t at = 12; at + 8 <= b.size();) {
        const uint32_t size = u32(b, at + 4);
        const size_t body = at + 8;
        const size_t available = std::min<size_t>(size, b.size() - body);
        if (std::memcmp(b.data() + at, "fmt ", 4) == 0 && available >= 16) {
            format = u16(b, body);
            channels = u16(b, body + 2);
            rate = static_cast<int>(u32(b, body + 4));
            bits = u16(b, body + 14);
            if (format == 0xFFFE && available >= 26) format = u16(b, body + 24); // WAVE_FORMAT_EXTENSIBLE: the sub-format
        } else if (std::memcmp(b.data() + at, "data", 4) == 0) {
            data = b.subspan(body, available);
        }
        at = body + size + (size & 1);
    }
    const bool isFloat = format == 3;
    if ((format != 1 && format != 3) || channels < 1 || rate <= 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32) || (isFloat && bits != 32))
        throw std::runtime_error("unsupported WAVE format");
    if (data.empty()) throw std::runtime_error("WAVE file has no data");
    Clip clip;
    clip.sampleRate = rate;
    clip.channels = channels >= 2 ? 2 : 1;
    const size_t bytes = static_cast<size_t>(bits / 8);
    const size_t frameBytes = bytes * static_cast<size_t>(channels);
    const size_t frames = data.size() / frameBytes;
    clip.samples.resize(frames * static_cast<size_t>(clip.channels));
    for (size_t f = 0; f < frames; f++) {
        const size_t base = f * frameBytes;
        if (channels == 1) {
            clip.samples[f] = sampleAt(data, base, bits, isFloat);
        } else {
            // Even channels go left, odd ones right (stereo stays as it is).
            float left = 0, right = 0;
            for (int c = 0; c < channels; c++) {
                const float s = sampleAt(data, base + static_cast<size_t>(c) * bytes, bits, isFloat);
                (c % 2 == 0 ? left : right) += s;
            }
            const float folds = static_cast<float>((channels + 1) / 2);
            clip.samples[f * 2] = left / folds;
            clip.samples[f * 2 + 1] = right / std::max(1.0f, static_cast<float>(channels / 2));
        }
    }
    return clip;
}

Clip loadWavFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try {
        return decodeWav(bytes);
    } catch (const std::exception& e) {
        throw std::runtime_error(path + ": " + e.what());
    }
}

Mixer::Mixer(int outputRate, int maxVoices) : outputRate_(std::max(outputRate, 8000)), maxVoices_(std::max(maxVoices, 1)) {}

ClipId Mixer::add(Clip clip) {
    std::lock_guard lock(mutex_);
    clips_.push_back(std::move(clip));
    return static_cast<ClipId>(clips_.size());
}

const Clip* Mixer::clip(ClipId id) const {
    std::lock_guard lock(mutex_);
    return id >= 1 && id <= clips_.size() ? &clips_[id - 1] : nullptr;
}

VoiceId Mixer::play(ClipId clipId, const PlayParams& params) {
    std::lock_guard lock(mutex_);
    if (clipId < 1 || clipId > clips_.size() || clips_[clipId - 1].frames() == 0 || params.volume <= 0) return 0;
    const Clip& c = clips_[clipId - 1];
    if (static_cast<int>(voices_.size()) >= maxVoices_) {
        // Drop the quietest voice (the oldest among equals) to make room; loops are kept.
        auto victim = voices_.end();
        for (auto it = voices_.begin(); it != voices_.end(); ++it) {
            if (it->loop) continue;
            if (victim == voices_.end() || it->volume * it->gain < victim->volume * victim->gain ||
                (it->volume * it->gain == victim->volume * victim->gain && it->startedAt < victim->startedAt))
                victim = it;
        }
        if (victim == voices_.end() || (victim->volume * victim->gain > params.volume && !params.loop)) return 0;
        voices_.erase(victim);
    }
    Voice v;
    v.id = nextVoice_++;
    if (nextVoice_ == 0) nextVoice_ = 1;
    v.clip = clipId;
    v.step = static_cast<double>(c.sampleRate) / outputRate_ * std::clamp(static_cast<double>(params.pitch), 0.05, 8.0);
    v.volume = params.volume;
    v.pan = std::clamp(params.pan, -1.0f, 1.0f);
    v.loop = params.loop;
    v.startedAt = mixedFrames_;
    if (params.fadeInSeconds > 0) {
        v.gain = 0;
        v.fadeDelta = 1.0f / (params.fadeInSeconds * static_cast<float>(outputRate_));
    }
    voices_.push_back(v);
    return v.id;
}

void Mixer::stop(VoiceId id, float fadeSeconds) {
    std::lock_guard lock(mutex_);
    for (auto it = voices_.begin(); it != voices_.end(); ++it) {
        if (it->id != id) continue;
        if (fadeSeconds <= 0) {
            voices_.erase(it);
        } else {
            it->stopping = true;
            it->fadeDelta = -1.0f / (fadeSeconds * static_cast<float>(outputRate_));
        }
        return;
    }
}

void Mixer::setVolume(VoiceId id, float volume) {
    std::lock_guard lock(mutex_);
    for (Voice& v : voices_)
        if (v.id == id) v.volume = volume;
}

bool Mixer::playing(VoiceId id) const {
    std::lock_guard lock(mutex_);
    return std::any_of(voices_.begin(), voices_.end(), [&](const Voice& v) { return v.id == id; });
}

int Mixer::activeVoices() const {
    std::lock_guard lock(mutex_);
    return static_cast<int>(voices_.size());
}

void Mixer::setMaxVoices(int count) {
    std::lock_guard lock(mutex_);
    maxVoices_ = std::max(count, 1);
}

void Mixer::setMasterVolume(float volume) {
    std::lock_guard lock(mutex_);
    master_ = std::max(volume, 0.0f);
}

void Mixer::mix(float* out, int frames) {
    std::fill(out, out + static_cast<size_t>(frames) * 2, 0.0f);
    std::lock_guard lock(mutex_);
    for (auto it = voices_.begin(); it != voices_.end();) {
        Voice& v = *it;
        const Clip& c = clips_[v.clip - 1];
        const size_t length = c.frames();
        // Equal-power pan.
        const float angle = (v.pan + 1.0f) * 0.25f * 3.14159265f;
        const float left = std::cos(angle) * 1.41421356f, right = std::sin(angle) * 1.41421356f;
        bool done = false;
        for (int f = 0; f < frames; f++) {
            if (v.position >= static_cast<double>(length)) {
                if (!v.loop) {
                    done = true;
                    break;
                }
                v.position = std::fmod(v.position, static_cast<double>(length));
            }
            // Linear interpolation between source frames.
            const auto i = static_cast<size_t>(v.position);
            const float t = static_cast<float>(v.position - static_cast<double>(i));
            const size_t j = i + 1 < length ? i + 1 : (v.loop ? 0 : i);
            float l, r;
            if (c.channels == 2) {
                l = c.samples[i * 2] + (c.samples[j * 2] - c.samples[i * 2]) * t;
                r = c.samples[i * 2 + 1] + (c.samples[j * 2 + 1] - c.samples[i * 2 + 1]) * t;
            } else {
                l = r = c.samples[i] + (c.samples[j] - c.samples[i]) * t;
            }
            if (v.fadeDelta != 0) {
                v.gain = std::clamp(v.gain + v.fadeDelta, 0.0f, 1.0f);
                if (v.gain >= 1.0f && !v.stopping) v.fadeDelta = 0;
                if (v.gain <= 0.0f && v.stopping) {
                    done = true;
                    break;
                }
            }
            const float g = v.volume * v.gain * master_;
            out[f * 2] += l * g * left;
            out[f * 2 + 1] += r * g * right;
            v.position += v.step;
        }
        if (done) it = voices_.erase(it);
        else ++it;
    }
    // A soft limit so many voices clip gently.
    for (int i = 0; i < frames * 2; i++) {
        const float s = out[i];
        out[i] = s > 1.0f || s < -1.0f ? std::tanh(s) : s;
    }
    mixedFrames_ += static_cast<uint64_t>(frames);
}

} // namespace bg::audio
