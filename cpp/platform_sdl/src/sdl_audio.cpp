#include "bg/sdl/sdl_audio.hpp"

#include <SDL.h>

namespace bg::sdl {

SdlAudio::SdlAudio(audio::Mixer& mixer) : mixer_(mixer) {
    SDL_SetMainReady();
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        error_ = SDL_GetError();
        return;
    }
    SDL_AudioSpec want{};
    want.freq = mixer.outputRate();
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 1024; // ~21 ms at 48 kHz
    want.callback = &SdlAudio::callback;
    want.userdata = this;
    SDL_AudioSpec have{};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0); // SDL converts if the device differs
    if (device_ == 0) {
        error_ = SDL_GetError();
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return;
    }
    SDL_PauseAudioDevice(device_, 0);
}

SdlAudio::~SdlAudio() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
}

void SdlAudio::callback(void* user, unsigned char* stream, int length) {
    auto* self = static_cast<SdlAudio*>(user);
    self->mixer_.mix(reinterpret_cast<float*>(stream), length / static_cast<int>(2 * sizeof(float)));
}

} // namespace bg::sdl
