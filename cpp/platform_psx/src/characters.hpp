#pragma once
// The low-poly characters: which clip each one plays (the rules of the PC version's Animator, in
// integers) and drawing them with the geometry coprocessor.
#include <cstdint>
#include <vector>

#include "andesite/data.hpp"
#include "andesite/snapshot.hpp"
#include "model_format.hpp"
#include "screen.hpp"

namespace psx {

class Characters {
public:
    /// Looks up every character's model and clips by name.
    void load(const void* file, const andesite::GameData& data);

    struct Body {
        int key = 0;       // tells characters apart from frame to frame
        int character = 0; // GameData::characters() index
        int worldX = 0, worldY = 0; // where it is (for its speed)
        int x = 0, y = 0;  // relative to the camera's target
        int dirX = 4096, dirY = 0; // facing, 4096 = 1
        bool dead = false;
        andesite::Action action = andesite::Action::None;
        uint8_t actionSeq = 0;
        int light[3] = {4096, 4096, 4096}; // red, green and blue that fall on it, 4096 = 1
    };
    /// Call before drawing a frame, with the ticks since the last one.
    void beginFrame(int ticks);
    /// Advances the character's animation and draws it. False if it has no model.
    bool draw(Screen& screen, const Body& body);

private:
    static constexpr int Actions = 12;
    enum Motion { Idle = Actions, Move, Run, Motions };
    struct Playable {
        int16_t clip = -1;
        uint16_t step = 0; // 1/4096 keys per tick, the character's rate included
    };
    struct Kind {
        int16_t model = -1;
        int16_t scale = 0;    // model units to world units, 4096 = 1
        int moveSpeed = 0;    // world units a second
        int moveAnimSpeed = 0;
        Playable plays[Motions];
    };
    /// One character's animation. Forgotten when it has not been on the screen for a while.
    struct Track {
        int key = -1;
        uint32_t seenAt = 0;
        int x = 0, y = 0;
        int speed = 0; // world units a second, smoothed
        uint8_t playing = Idle;
        uint8_t lastSeq = 0;
        bool acting = false, dead = false;
        uint32_t time = 0; // 1/4096 keys
    };

    Track& track(const Body& body);
    void advance(Track& t, const Kind& kind, const Body& body) const;
    void start(Track& t, int what) const;

    model::File file_{nullptr};
    std::vector<Kind> kinds_;
    std::vector<Track> tracks_;
    uint32_t frame_ = 0;
    int ticks_ = 1;
};

} // namespace psx
