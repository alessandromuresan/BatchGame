#pragma once
#include <cstddef>
#include <cstdint>

namespace psx {

/// Time, in units of CPU clock / 8 (4.2336 MHz). Good for up to 4 seconds.
class Stopwatch {
public:
    static void setup();
    void start();
    uint32_t elapsed() const;
    static constexpr uint32_t toMicroseconds(uint32_t units) { return static_cast<uint32_t>(uint64_t{units} * 10000 / 42336); }

private:
    uint16_t fine_ = 0, lines_ = 0;
};

size_t heapUsed();
size_t heapPeak();

/// Shows the message on the screen and stops.
[[noreturn]] void halt(const char* message);

} // namespace psx
