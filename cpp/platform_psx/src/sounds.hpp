#pragma once
// The sound chip and the music. All effects lie in the sound memory from the start (sound_format.hpp);
// the song is an audio track of the disc, which plays without the CPU's help.
#include <cstdint>
#include <vector>

#include "andesite/data.hpp"

namespace psx {

class Sounds {
public:
    static constexpr int Loudest = 10; // of the volume settings

    /// Reads the effects from the disc. Without them (or a disc) the game is silent.
    void load(const andesite::GameData& data);
    void startMusic();

    /// An event's number, or -1 if there is no sound for it.
    int find(const char* event) const;
    /// `gain` 0..4096, `pan` -4096 (left) .. 4096.
    void play(int event, int gain = 4096, int pan = 0);
    void play(const char* event) { play(find(event)); }
    /// Once a frame: starts what was asked for since.
    void update();

    int effects() const { return effects_; }
    int music() const { return music_; }
    void setVolumes(int effects, int music);

private:
    static constexpr int Voices = 24;
    struct Event {
        char name[24];
        uint16_t first, count;
        uint16_t volume, pitchMin, pitchMax; // 4096 = 1
    };
    struct Clip {
        uint16_t address, blocks, pitch;
    };
    std::vector<Event> events_;
    std::vector<Clip> clips_;
    uint32_t until_[Voices] = {}; // when each voice will be done
    uint32_t start_ = 0;          // voices to start
    uint32_t random_ = 1;
    int effects_ = Loudest, music_ = 8; // the PC's settings start at 1.0 and 0.8
    int songVolume_ = 4096;       // sounds.json's
    bool playing_ = false;
};

extern Sounds sounds;

} // namespace psx
