The part of the C++ standard library the simulation uses, for the PlayStation 1. The PSn00bSDK
compiler is freestanding: it brings `<type_traits>`, `<limits>`, `<compare>`, `<new>` and the like,
but no containers, strings or algorithms.

Behaviour follows the standard, except that errors halt (there are no exceptions) and only what
the game needs is here. Add to it when the compiler asks.
