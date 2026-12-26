#include "bg/error.hpp"

#include <cstdio>
#include <cstdlib>

namespace bg {

const char* errorText(Error e) {
    switch (e) {
    case Error::None: return "no error";
    case Error::NotFound: return "cannot be opened";
    case Error::BadFormat: return "malformed";
    case Error::Unsupported: return "unsupported";
    case Error::OutOfRange: return "value out of range";
    }
    return "unknown error";
}

void logError(const char* tag, const char* detail) { std::fprintf(stderr, "[%s] %s\n", tag, detail); }

void assertFailed(const char* message) {
#if defined(__cpp_exceptions)
    throw AssertionFailed(message);
#else
    logError("assert", message);
    std::abort();
#endif
}

} // namespace bg
