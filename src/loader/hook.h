#pragma once
#include <cstdint>

// Overwrite the start of a game function with `jmp replacement`. The
// original is not callable afterwards (no trampoline). Returns false if the
// code page could not be made writable.
bool hook_replace(uintptr_t target, void *replacement);
