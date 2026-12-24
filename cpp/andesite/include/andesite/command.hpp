#pragma once
// What a player's machine asks for each tick. Like the original (where the player controller
// fed AddMovementInput and activated GAS abilities), the client turns clicks into a walking
// direction and ability requests; the server decides what actually happens. Plain integers:
// the wire format does not depend on the simulation scalar.
#include <cstdint>

namespace andesite {

struct Config {
    static constexpr int TicksPerSecond = 60;
    static constexpr int SnapshotIntervalTicks = 2; // 30 snapshots a second
    static constexpr int MaxPlayers = 4;
    /// Largest region side in world units (fixed-point headroom: positions x 16 stay in range).
    static constexpr int MaxRegionSize = 30000;
};

namespace command_flags {
constexpr uint8_t None = 0;
constexpr uint8_t Run = 1 << 0;      // reserved (stamina was never in the original)
constexpr uint8_t Interact = 1 << 1; // reserved for talk / pick up via reliable messages
} // namespace command_flags

#pragma pack(push, 1)
struct HeroCommand {
    /// Walking direction, each component -1024..1024 (normalized by the server). 0,0 = stand.
    int16_t moveX = 0;
    int16_t moveY = 0;
    /// The hero's travel count the client had seen: movement from before a teleport is
    /// ignored instead of walking the hero somewhere else in the new region.
    uint8_t travelSeq = 0;
    /// Ability requests: `abilitySeq` changes once per request (redundant sends repeat it).
    uint8_t abilitySeq = 0;
    uint8_t ability = 0;  // skill slot (0 = primary attack, 1.. = hero skills)
    int16_t targetX = 0;  // region-local world units
    int16_t targetY = 0;
    uint16_t targetEntity = 0; // entity id + 1 (0 = ground)
    uint8_t flags = command_flags::None;
};
#pragma pack(pop)
static_assert(sizeof(HeroCommand) == 14);

} // namespace andesite
