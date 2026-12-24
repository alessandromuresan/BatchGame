#pragma once
// The SDL audio device, pulling stereo float frames from an engine Mixer on SDL's audio thread.
// SDL is only included in the .cpp file.
#include <string>

#include "bg/audio.hpp"

namespace bg::sdl {

class SdlAudio {
public:
    /// Opens the default output at the mixer's rate. When there is no device it stays silent
    /// (ok() is false and error() says why); the game runs on.
    explicit SdlAudio(audio::Mixer& mixer);
    ~SdlAudio();
    SdlAudio(const SdlAudio&) = delete;
    SdlAudio& operator=(const SdlAudio&) = delete;

    bool ok() const { return device_ != 0; }
    const std::string& error() const { return error_; }

private:
    static void callback(void* user, unsigned char* stream, int length);

    audio::Mixer& mixer_;
    unsigned device_ = 0;
    std::string error_;
};

} // namespace bg::sdl
