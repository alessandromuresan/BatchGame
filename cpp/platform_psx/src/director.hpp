#pragma once
// What is heard and when: the PC's SoundDirector (andesite/audio.hpp), looking at the simulation itself
// in place of snapshots, and with integers.
#include <cstdint>
#include <vector>

#include "game.hpp"

namespace psx {

class Director {
public:
    explicit Director(const Simulation& sim);

    /// After every tick, with its events.
    void ticked(const andesite::GameEvents& events);
    void feedback(andesite::Feedback what);
    /// Once a frame.
    void update();

private:
    static constexpr int Actions = 16; // andesite::Action
    /// Remembers a number for a few hundred ids. Two ids that share a place forget each other; then
    /// one sound is missed at worst.
    struct Memory {
        static constexpr unsigned Size = 512;
        uint16_t id[Size];
        uint8_t value[Size];
        void clear() {
            for (uint16_t& i : id) i = 0xFFFF;
        }
        /// True if the id was known with another value.
        bool changed(uint16_t key, uint8_t now) {
            const unsigned at = key % Size;
            const bool news = id[at] == key && value[at] != now;
            id[at] = key;
            value[at] = now;
            return news;
        }
        bool isNew(uint16_t key) {
            const unsigned at = key % Size;
            if (id[at] == key) return false;
            id[at] = key;
            return true;
        }
    };

    void at(andesite::Point p, int event);
    void step(int character, andesite::Point p, bool dead, int* travelled, andesite::Point* last);

    const Simulation& sim_;
    struct Voice {
        int8_t action[Actions];
        int8_t step;
        int stride;
    };
    std::vector<Voice> characters_; // by GameData::characters()
    std::vector<int> greetings_;    // by GameData::npcs()
    int hero_ = 0;
    int impact_, warning_, portal_, slain_, dropGold_, dropPotion_, drop_;
    int dropRarity_[static_cast<size_t>(andesite::ItemRarity::Count)];
    Memory acted_, effects_;
    int region_ = -1;
    bool primed_ = false;
    andesite::Point listener_, heroLast_, bossLast_;
    int heroTravelled_ = 0, bossTravelled_ = 0, falloff_ = 1, radius_ = 0;
};

} // namespace psx
