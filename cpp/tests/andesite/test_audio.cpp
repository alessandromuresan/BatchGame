// Sound: WAV decoding, the mixer, the shipped sound files, and the director turning what the
// client sees into sound events.
#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <filesystem>

#include "andesite/audio.hpp"
#include "bg/audio.hpp"
#include "harness.hpp"

using namespace andesite;
using bg::audio::Clip;
using bg::audio::Mixer;

namespace {

std::vector<uint8_t> wav(int format, int channels, int rate, int bits, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> b;
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto put16 = [&](uint16_t v) { b.push_back(static_cast<uint8_t>(v)); b.push_back(static_cast<uint8_t>(v >> 8)); };
    auto tag = [&](const char* t) { b.insert(b.end(), t, t + 4); };
    tag("RIFF");
    put32(static_cast<uint32_t>(4 + 8 + 16 + 8 + 6 + 8 + data.size()));
    tag("WAVE");
    tag("fmt ");
    put32(16);
    put16(static_cast<uint16_t>(format));
    put16(static_cast<uint16_t>(channels));
    put32(static_cast<uint32_t>(rate));
    put32(static_cast<uint32_t>(rate * channels * bits / 8));
    put16(static_cast<uint16_t>(channels * bits / 8));
    put16(static_cast<uint16_t>(bits));
    tag("LIST"); // a chunk to skip (odd size: padded)
    put32(5);
    for (int i = 0; i < 6; i++) b.push_back(0);
    tag("data");
    put32(static_cast<uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    return b;
}

Clip tone(int frames, float value) {
    Clip c;
    c.sampleRate = 48000;
    c.channels = 1;
    c.samples.assign(static_cast<size_t>(frames), value);
    return c;
}

} // namespace

TEST_CASE("audio: WAV files decode to floats") {
    Clip mono16;
    REQUIRE(bg::audio::decodeWav(wav(1, 1, 22050, 16, {0x00, 0x40, 0x00, 0xC0, 0xFF, 0x7F}), &mono16) == bg::Error::None);
    CHECK(mono16.sampleRate == 22050);
    CHECK(mono16.channels == 1);
    REQUIRE(mono16.frames() == 3);
    CHECK(mono16.samples[0] == doctest::Approx(0.5));
    CHECK(mono16.samples[1] == doctest::Approx(-0.5));
    CHECK(mono16.samples[2] == doctest::Approx(1.0).epsilon(0.001));

    Clip stereo24;
    REQUIRE(bg::audio::decodeWav(wav(1, 2, 48000, 24, {0x00, 0x00, 0x40, 0x00, 0x00, 0xC0}), &stereo24) == bg::Error::None);
    REQUIRE(stereo24.frames() == 1);
    CHECK(stereo24.samples[0] == doctest::Approx(0.5));
    CHECK(stereo24.samples[1] == doctest::Approx(-0.5));

    float f = 0.25f;
    std::vector<uint8_t> bytes(4);
    std::memcpy(bytes.data(), &f, 4);
    Clip float32;
    REQUIRE(bg::audio::decodeWav(wav(3, 1, 44100, 32, bytes), &float32) == bg::Error::None);
    CHECK(float32.samples[0] == doctest::Approx(0.25));

    Clip unsigned8;
    REQUIRE(bg::audio::decodeWav(wav(1, 1, 8000, 8, {128, 255, 0}), &unsigned8) == bg::Error::None);
    CHECK(unsigned8.samples[0] == doctest::Approx(0.0));
    CHECK(unsigned8.samples[2] == doctest::Approx(-1.0));

    Clip bad;
    CHECK(bg::audio::decodeWav(std::vector<uint8_t>{1, 2, 3}, &bad) == bg::Error::BadFormat);
    CHECK(bg::audio::decodeWav(wav(2, 1, 8000, 4, {0}), &bad) == bg::Error::Unsupported); // ADPCM
    CHECK(bg::audio::loadWavFile("no such file.wav", &bad) == bg::Error::NotFound);
}

TEST_CASE("audio: the mixer plays, pans, pitches, loops, fades and caps voices") {
    Mixer m(48000, 4);
    const auto c = m.add(tone(100, 0.5f));
    std::vector<float> out(2 * 200);

    // Centre pan: equal power, so each side gets 0.5 * cos(45) * sqrt 2 = 0.5.
    const auto v = m.play(c, {});
    m.mix(out.data(), 50);
    CHECK(out[0] == doctest::Approx(0.5));
    CHECK(out[1] == doctest::Approx(0.5));
    CHECK(m.playing(v));
    m.mix(out.data(), 200); // runs out
    CHECK(!m.playing(v));
    CHECK(out[2 * 49] == doctest::Approx(0.5));
    CHECK(out[2 * 60] == doctest::Approx(0.0));

    // Hard left.
    bg::audio::PlayParams left;
    left.pan = -1;
    m.play(c, left);
    m.mix(out.data(), 10);
    CHECK(out[0] == doctest::Approx(0.5 * std::sqrt(2.0)));
    CHECK(out[1] == doctest::Approx(0.0).epsilon(1e-6));
    m.mix(out.data(), 200);

    // Double pitch: done in half the frames.
    bg::audio::PlayParams fast;
    fast.pitch = 2;
    const auto f = m.play(c, fast);
    m.mix(out.data(), 49);
    CHECK(m.playing(f));
    m.mix(out.data(), 2);
    CHECK(!m.playing(f));

    // A loop keeps going until stopped; a fade-out ends it after the fade.
    bg::audio::PlayParams looping;
    looping.loop = true;
    const auto l = m.play(c, looping);
    m.mix(out.data(), 200);
    m.mix(out.data(), 200);
    CHECK(m.playing(l));
    m.stop(l, 0.001f); // 48 frames
    m.mix(out.data(), 30);
    CHECK(m.playing(l));
    m.mix(out.data(), 30);
    CHECK(!m.playing(l));

    // A fade-in starts silent.
    bg::audio::PlayParams fadeIn;
    fadeIn.fadeInSeconds = 0.001f;
    fadeIn.loop = true;
    const auto fi = m.play(c, fadeIn);
    m.mix(out.data(), 1);
    CHECK(std::abs(out[0]) < 0.05f);
    m.mix(out.data(), 100);
    CHECK(out[2 * 99] == doctest::Approx(0.5));
    m.stop(fi);

    // The cap: the quietest voice makes room; a quieter newcomer is refused.
    std::vector<bg::audio::VoiceId> voices;
    for (int i = 0; i < 4; i++) {
        bg::audio::PlayParams p;
        p.volume = 0.2f + 0.2f * static_cast<float>(i);
        voices.push_back(m.play(c, p));
    }
    CHECK(m.activeVoices() == 4);
    bg::audio::PlayParams quiet;
    quiet.volume = 0.1f;
    CHECK(m.play(c, quiet) == 0);
    bg::audio::PlayParams loud;
    loud.volume = 1;
    CHECK(m.play(c, loud) != 0);
    CHECK(m.activeVoices() == 4);
    CHECK(!m.playing(voices[0]));
    CHECK(m.playing(voices[1]));

    // Many loud voices limit softly instead of wrapping.
    Mixer big(48000, 16);
    const auto full = big.add(tone(10, 1.0f));
    for (int i = 0; i < 10; i++) big.play(full, {});
    big.mix(out.data(), 5);
    CHECK(out[0] <= 1.0f);
    CHECK(out[0] > 0.99f);
}

TEST_CASE("audio: every shipped sound decodes, and each tuned event has a sound") {
    const std::filesystem::path dir = std::filesystem::path(ANDESITE_ASSETS_DIR) / "audio" / "sfx";
    REQUIRE(std::filesystem::is_directory(dir));
    int files = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        if (e.path().extension() != ".wav") continue;
        Clip c;
        REQUIRE(bg::audio::loadWavFile(e.path().string(), &c) == bg::Error::None);
        CHECK(c.frames() > 0);
        CHECK(c.seconds() < 30);
        files++;
    }
    CHECK(files > 100);
    Mixer m;
    SoundBank bank(m, atest::gameData(), (std::filesystem::path(ANDESITE_ASSETS_DIR) / "audio").string());
    for (const SoundDef& d : atest::gameData().sounds().sounds) CHECK_MESSAGE(bank.exists(d.event), d.event);
    CHECK(!bank.exists("No.Such.Event"));
}

TEST_CASE("audio: the director hears what the client sees") {
    atest::Session<bg::Fixed12> session(1);
    REQUIRE(session.runUntil([&] { return session.client(0).game.hasPrediction() && session.client(0).game.latest() != nullptr; }, 3000));
    Mixer m;
    SoundBank bank(m, atest::gameData(), (std::filesystem::path(ANDESITE_ASSETS_DIR) / "audio").string());
    SoundDirector<bg::Fixed12> director(bank, session.client(0).game);
    auto frames = [&](int n) {
        for (int i = 0; i < n; i++) {
            session.run(16, 16);
            director.update(session.clock.now);
        }
    };
    frames(5);
    auto heard = [&](const std::string& event) { return std::find(bank.played().begin(), bank.played().end(), event) != bank.played().end(); };
    CHECK(!heard("Item.Drop.Gold"));

    // Loot falling next to the hero.
    auto& game = session.client(0).game;
    const Point at = Motion<bg::Fixed12>::toPoint(game.localHero().position);
    session.sim().dropItem(0, {at.x + 800, at.y}, items::makeGold(10, session.sim().uids()));
    frames(10);
    CHECK(heard("Item.Drop.Gold"));

    // Walking there (footsteps) and picking it up (the 2D pickup sound).
    const uint16_t id = session.sim().groundItems().front().id;
    session.client(0).controller.pickUp(id);
    for (int i = 0; i < 400 && !heard("Item.PickUp.Gold"); i++) frames(1);
    CHECK(heard("Item.PickUp.Gold"));
    CHECK(heard("Hero.Step"));
    CHECK(game.latest()->self.gold == 10);

    // Travelling: the portal sound.
    bank.clearPlayed();
    session.sim().teleport(0, 1, session.sim().world().region(1).arrival);
    for (int i = 0; i < 100 && !heard("World.Portal"); i++) frames(1);
    CHECK(heard("World.Portal"));
}
