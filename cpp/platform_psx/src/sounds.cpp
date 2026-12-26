#include "sounds.hpp"

#include <psxcd.h>
#include <psxgpu.h>
#include <psxspu.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "report.hpp"
#include "sound_format.hpp"

#pragma GCC diagnostic ignored "-Wvolatile" // the SDK's macros

namespace psx {

Sounds sounds;

namespace {
constexpr uint8_t MusicTrack = 2;
constexpr int Loud = 0x3FFF; // a volume register's full

volatile bool trackEnded = false;
void trackEnd(CdlIntrResult, uint8_t*) { trackEnded = true; }

uint32_t now() { return static_cast<uint32_t>(VSync(-1)); }

bool readSectors(const CdlLOC& from, uint32_t offset, int count, uint32_t* to) {
    CdlLOC at;
    CdIntToPos(CdPosToInt(&from) + static_cast<int>(offset), &at);
    for (int attempt = 0; attempt < 5; attempt++) {
        if (attempt > 0) report::note("disc: sector %d, try %d", static_cast<int>(offset), attempt + 1);
        if (CdControl(CdlSetloc, &at, nullptr) && CdRead(count, to, CdlModeSpeed) && CdReadSync(0, nullptr) == 0) return true;
    }
    return false;
}

int scaled(const andesite::Num& v) { return static_cast<int>(andesite::scaledNum(v, 4096)); }
} // namespace

void Sounds::load(const andesite::GameData& data) {
    SpuInit();
    if (!CdInit()) {
        report::note("no answer from the disc drive");
        return;
    }
    for (const andesite::SoundDef& d : data.sounds().sounds)
        if (d.event == "Music") songVolume_ = std::min(4096, scaled(d.volume));
    setVolumes(effects_, music_);
    CdlFILE file;
    if (CdSearchFile(&file, "\\SOUNDS.BIN;1") == nullptr) {
        report::note("no sounds on the disc");
        return;
    }
    constexpr int Chunk = 16; // sectors at a time
    std::vector<uint32_t> buffer(Chunk * sound::Sector / 4);
    if (!readSectors(file.pos, 0, 4, buffer.data())) return;
    const auto* bytes = reinterpret_cast<const uint8_t*>(buffer.data());
    sound::Header h;
    memcpy(&h, bytes, sizeof h);
    if (memcmp(h.magic, "ASND", 4) != 0 || sound::samplesOffset(h) > 4 * sound::Sector || h.bytes > sound::MemoryBytes - sound::FirstAddress) return;
    std::vector<Event> events;
    bytes += sizeof h;
    for (int i = 0; i < h.events; i++, bytes += sizeof(sound::Event)) {
        sound::Event e;
        memcpy(&e, bytes, sizeof e);
        Event& out = events.emplace_back();
        memcpy(out.name, e.name, sizeof out.name);
        out.first = e.first;
        out.count = e.count;
        out.volume = out.pitchMin = out.pitchMax = 4096;
        for (const andesite::SoundDef& d : data.sounds().sounds)
            if (d.event == out.name) {
                out.volume = static_cast<uint16_t>(scaled(d.volume));
                out.pitchMin = static_cast<uint16_t>(scaled(d.pitchMin));
                out.pitchMax = static_cast<uint16_t>(scaled(d.pitchMax));
            }
    }
    for (int i = 0; i < h.clips; i++, bytes += sizeof(sound::Clip)) {
        sound::Clip c;
        memcpy(&c, bytes, sizeof c);
        clips_.push_back({c.address, c.blocks, c.pitch});
    }

    const uint32_t first = sound::samplesOffset(h) / sound::Sector, sectors = (h.bytes + sound::Sector - 1) / sound::Sector;
    SpuSetTransferMode(SPU_TRANSFER_BY_DMA);
    for (uint32_t at = 0; at < sectors; at += Chunk) {
        const int count = static_cast<int>(std::min<uint32_t>(Chunk, sectors - at));
        if (!readSectors(file.pos, first + at, count, buffer.data())) {
            report::note("sounds: sector %d could not be read", static_cast<int>(first + at));
            return;
        }
        SpuSetTransferStartAddr(sound::FirstAddress + at * sound::Sector);
        SpuWrite(buffer.data(), std::min<uint32_t>(static_cast<uint32_t>(count) * sound::Sector, (h.bytes - at * sound::Sector + 63) / 64 * 64));
        SpuIsTransferCompleted(SPU_TRANSFER_WAIT);
    }
    events_ = std::move(events); // only now: all of them can be heard
}

void Sounds::startMusic() {
    CdAutoPauseCallback(trackEnd);
    const uint8_t mode = CdlModeDA | CdlModeAP; // and tell when the track is over
    if (!CdControl(CdlSetmode, &mode, nullptr)) return;
    VSync(3); // the drive needs a moment after that
    playing_ = CdControl(CdlPlay, &MusicTrack, nullptr) != 0;
}

int Sounds::find(const char* event) const {
    for (size_t i = 0; i < events_.size(); i++)
        if (strcmp(events_[i].name, event) == 0) return static_cast<int>(i);
    return -1;
}

void Sounds::play(int event, int gain, int pan) {
    if (event < 0 || event >= static_cast<int>(events_.size()) || effects_ == 0) return;
    const Event& e = events_[static_cast<size_t>(event)];
    random_ = random_ * 1664525u + 1013904223u;
    const Clip& clip = clips_[static_cast<size_t>(e.first + (random_ >> 16) % e.count)];
    const int speed = e.pitchMin + static_cast<int>((random_ >> 8 & 0xFF) * static_cast<uint32_t>(std::max(0, e.pitchMax - e.pitchMin)) >> 8);
    const int pitch = std::max(1, clip.pitch * speed >> 12);

    // The voice that is done first. One just asked for is not cut off again.
    int voice = -1;
    for (int i = 0; i < Voices; i++)
        if ((start_ >> i & 1) == 0 && (voice < 0 || static_cast<int32_t>(until_[i] - until_[voice]) < 0)) voice = i;
    if (voice < 0) return;
    // 28 samples a block at pitch / 4096 * 44100 a second.
    until_[voice] = now() + static_cast<uint32_t>(clip.blocks) * 28 * 60 / (static_cast<uint32_t>(pitch) * 44100 / 4096) + 1;

    const int loud = (Loud * std::min<int>(e.volume, 4096) >> 12) * std::clamp(gain, 0, 4096) / 4096 * effects_ / Loudest;
    // Turned to one side, the other gets less.
    SpuSetKey(0, 1u << voice);
    SpuSetVoiceVolume(voice, static_cast<uint16_t>(loud * (4096 - std::max(pan, 0)) >> 12), static_cast<uint16_t>(loud * (4096 + std::min(pan, 0)) >> 12));
    SpuSetVoicePitch(voice, static_cast<uint16_t>(pitch));
    SPU_CH_ADDR(voice) = clip.address;
    SpuSetVoiceADSR(voice, 0, 0, 127, 0, 15); // at once, and then as recorded (127: never fades)
    start_ |= 1u << voice;
}

void Sounds::update() {
    if (start_ != 0) SpuSetKey(1, start_);
    start_ = 0;
    if (playing_ && trackEnded) { // from the beginning
        trackEnded = false;
        CdControlF(CdlPlay, &MusicTrack);
    }
}

void Sounds::setVolumes(int effects, int music) {
    effects_ = std::clamp(effects, 0, Loudest);
    music_ = std::clamp(music, 0, Loudest);
    SpuSetCommonMasterVolume(Loud, Loud);
    const auto song = static_cast<uint16_t>((0x7FFF * songVolume_ >> 12) * music_ / Loudest);
    SpuSetCommonCDVolume(song, song);
}

} // namespace psx
