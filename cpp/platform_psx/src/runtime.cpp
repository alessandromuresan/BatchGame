// What the C++ runtime needs from the machine: memory, the error log, time.
#include "runtime.hpp"

#include <hwregs_c.h>
#include <psxgpu.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

namespace {
char lastError[256] = "";

void* allocate(size_t size) {
    void* p = malloc(size == 0 ? 1 : size);
    if (p == nullptr) {
        static char message[64];
        snprintf(message, sizeof message, "OUT OF MEMORY (%u BYTES WANTED)", static_cast<unsigned>(size));
        psx::halt(message);
    }
    return p;
}
} // namespace

void* operator new(size_t size) { return allocate(size); }
void* operator new[](size_t size) { return allocate(size); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

namespace std {
int fprintf(void*, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(lastError, sizeof lastError, format, args);
    va_end(args);
    ::printf("%s", lastError);
    return n;
}
} // namespace std

extern "C" {
void __cxa_pure_virtual() { psx::halt("PURE VIRTUAL CALL"); }
void abort() { psx::halt(lastError); }
void _assert_abort(const char* file, int line, const char* expression) {
    printf("%s:%d: %s\n", file, line, expression);
    psx::halt(expression);
}
// Nothing ever exits, so destructors of globals never run.
int atexit(void (*)()) { return 0; }
}

namespace psx {

// Timer 2 counts clock / 8 but wraps after 15.5 ms; timer 1 counts scanlines and tells how often.
void Stopwatch::setup() {
    TIMER_CTRL(1) = 0x0100;
    TIMER_CTRL(2) = 0x0200;
}

void Stopwatch::start() {
    fine_ = static_cast<uint16_t>(TIMER_VALUE(2));
    lines_ = static_cast<uint16_t>(TIMER_VALUE(1));
}

uint32_t Stopwatch::elapsed() const {
    const uint32_t fine = static_cast<uint16_t>(TIMER_VALUE(2) - fine_);
    const uint32_t lines = static_cast<uint16_t>(TIMER_VALUE(1) - lines_);
    const uint32_t coarse = lines * 269; // a scanline is 63.56 us = 269.1 units
    return coarse <= fine ? fine : fine + ((coarse - fine + 32768) & ~uint32_t{65535});
}

size_t heapUsed() {
    HeapUsage usage;
    GetHeapUsage(&usage);
    return usage.alloc;
}
size_t heapPeak() {
    HeapUsage usage;
    GetHeapUsage(&usage);
    return usage.alloc_max;
}

void halt(const char* message) {
    printf("HALT: %s\n", message);
    DrawSync(0);
    static uint32_t order[2];
    static uint8_t primitives[8192];
    static DISPENV display;
    static DRAWENV draw;
    ResetGraph(0);
    SetVideoMode(MODE_NTSC);
    FntLoad(960, 0);
    SetDefDispEnv(&display, 0, 0, 320, 240);
    SetDefDrawEnv(&draw, 0, 0, 320, 240);
    setRGB0(&draw, 96, 0, 0);
    draw.isbg = 1;
    ClearOTagR(order, 2);
    void* next = FntSort(order, primitives, 16, 24, "THE GAME STOPPED:");
    char line[36];
    for (int y = 48; *message != '\0' && y < 220; y += 12) {
        int n = 0;
        while (*message != '\0' && *message != '\n' && n < 35) line[n++] = *message++;
        if (*message == '\n') message++;
        line[n] = '\0';
        next = FntSort(order, next, 16, y, line);
    }
    DrawOTagEnv(&order[1], &draw);
    DrawSync(0);
    PutDispEnv(&display);
    SetDispMask(1);
    while (true) __asm__ volatile("");
}

} // namespace psx
