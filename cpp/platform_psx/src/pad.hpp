#pragma once
// The first pad, read once a frame.
#include <psxapi.h>
#include <psxpad.h>

#include <cstdint>

namespace psx {

class Pad {
public:
    void open() {
        InitPAD(raw_[0], sizeof raw_[0], raw_[1], sizeof raw_[1]);
        StartPAD();
        ChangeClearPAD(0);
    }
    /// Shares what another one, that is open, gets from the BIOS.
    void readFrom(const Pad& other) { source_ = other.source_; }
    void poll() {
        const auto* pad = reinterpret_cast<const PADTYPE*>(source_);
        const bool usable = pad->stat == 0 && (pad->type == PAD_ID_DIGITAL || pad->type == PAD_ID_ANALOG || pad->type == PAD_ID_ANALOG_STICK);
        const auto down = usable ? static_cast<uint16_t>(~pad->btn) : uint16_t{0};
        ignored_ &= down;
        before_ = now_;
        now_ = static_cast<uint16_t>(down & ~ignored_);
        const uint16_t arrows = now_ & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);
        heldFor_ = arrows != 0 && arrows == (before_ & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)) ? heldFor_ + 1 : 0;
        used_ = used_ || now_ != 0;
    }
    bool held(int button) const { return (now_ & button) != 0; }
    bool pressed(int button) const { return held(button) && (before_ & button) == 0; }
    /// Pressed, and again and again while an arrow stays held.
    bool repeated(int button) const { return pressed(button) || (held(button) && heldFor_ > 18 && heldFor_ % 5 == 0); }
    /// What is held now does nothing until it is let go: it was meant for a menu that just closed.
    void ignoreHeld() {
        ignored_ = static_cast<uint16_t>(ignored_ | now_);
        now_ = 0;
    }
    bool everUsed() const { return used_; }

private:
    alignas(4) uint8_t raw_[2][34] = {};
    const uint8_t* source_ = raw_[0];
    uint16_t now_ = 0, before_ = 0, ignored_ = 0;
    int heldFor_ = 0;
    bool used_ = false;
};

} // namespace psx
