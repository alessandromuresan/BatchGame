#pragma once
// Characters on the memory card in slot 1. Each is a file of two blocks that holds two copies: a save
// replaces the older one, so that pulling the card out while it is written costs one save, not the
// character. What is saved is the PC's format (andesite/save.hpp).
#include <cstdint>
#include <span>
#include <vector>

namespace psx::card {

constexpr int Slots = 3;

enum class Status : uint8_t { Ok, NoCard, Unformatted, Full, Failed };
const char* text(Status);

struct Entry {
    bool used = false, readable = false;
    int level = 0;
};

/// Once, after the pad was opened.
void start();
/// Is there a card that can be used?
Status check();
Status list(Entry (&entries)[Slots]);
/// Kept with a character: the volumes.
struct Settings {
    uint8_t effects = 0, music = 0;
};
/// `settings` stays as it is if there are none.
Status load(int slot, std::vector<uint8_t>* result, Settings* settings);
Status save(int slot, std::span<const uint8_t> bytes, int level, Settings settings);
Status erase(int slot);

} // namespace psx::card
