#pragma once
// How code that also has to run without C++ exceptions reports problems.
//
// Things that can fail at run time (files, malformed data) return an Error and fill a result
// the caller provides:
//     Error loadThing(Input input, Thing* result);
// `result` comes last and is never null. After a failure its contents are unspecified.
//
// Bugs (dividing by zero, overrunning a fixed capacity) are BG_ASSERTs: always checked, and
// they never return to the caller.
#include <cstdint>

#if defined(__cpp_exceptions)
#include <stdexcept>
#endif

namespace bg {

enum class [[nodiscard]] Error : uint8_t {
    None,
    NotFound,    // cannot be opened
    BadFormat,   // malformed or truncated
    Unsupported, // well-formed, but uses something we do not read
    OutOfRange,  // a value beyond what the game supports
};

const char* errorText(Error e);

/// Details for the developer ("line 12: expected ':'"), logged where they are known: an Error
/// only carries the kind of failure.
void logError(const char* tag, const char* detail);

#if defined(__cpp_exceptions)
/// What a failed BG_ASSERT throws where exceptions exist, so tests can check for it. Not for
/// catching in game code.
class AssertionFailed : public std::logic_error {
public:
    using std::logic_error::logic_error;
};
#endif

[[noreturn]] void assertFailed(const char* message);

} // namespace bg

#define BG_ASSERT(condition, message)                  \
    do {                                               \
        if (!(condition)) ::bg::assertFailed(message); \
    } while (false)
