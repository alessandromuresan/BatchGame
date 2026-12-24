#pragma once
#include <cstdint>
#include <stdexcept>

#include "bg/ledger.hpp"

namespace bg {

/// Engine-owned key and button codes. Platform layers map their native codes to these.
enum class Key : int32_t {
    None = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
    Space, Enter, Escape, Tab, Backspace,
    LeftShift, RightShift, LeftControl, RightControl,
    Up, Down, Left, Right,
    MouseLeft, MouseMiddle, MouseRight,
    // Appended (journals store key codes: never renumber the ones above).
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Count,
};

constexpr size_t KeyCount = static_cast<size_t>(Key::Count);

struct KeyEvent {
    Key key;
    bool down;
};

struct PointerEvent {
    int32_t x;
    int32_t y;
};

inline bool pushKey(FrameEventBuffer& frame, uint32_t time, Key key, bool down) {
    return frame.push(EventType::Key, time, static_cast<int32_t>(key), down ? 1 : 0);
}

inline bool pushPointer(FrameEventBuffer& frame, uint32_t time, int32_t x, int32_t y) {
    return frame.push(EventType::PointerPosition, time, x, y);
}

inline KeyEvent asKey(const Event& e) {
    if (e.type != EventType::Key) throw std::logic_error("Expected a Key event.");
    return {static_cast<Key>(e.a), e.b != 0};
}

inline PointerEvent asPointer(const Event& e) {
    if (e.type != EventType::PointerPosition) throw std::logic_error("Expected a PointerPosition event.");
    return {e.a, e.b};
}

} // namespace bg
