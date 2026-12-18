#pragma once
#include <cstddef>
#include <cstdint>

// Overwrite the start of a game function with `jmp replacement`. The
// original is not callable afterwards (no trampoline). Returns false if the
// code page could not be made writable.
bool hook_replace(uintptr_t target, void *replacement);

// Like hook_replace, but first copies the first `prologue_len` bytes into an
// executable stub that then jumps back, and returns that stub: calling it
// runs the original function. Those bytes must be whole instructions that
// do not depend on their address (check with objdump) and be >= 5.
// Exception: `pc_thunk_call_at` is the offset of a `call __x86.get_pc_thunk.bx`
// inside them (-1: none); the stub loads the address after it into %ebx
// instead, which is what the thunk would have produced at the original (any
// register: it is read from the thunk's mov (%esp),%reg).
void *hook_trampoline(uintptr_t target, size_t prologue_len, void *replacement, int pc_thunk_call_at = -1);

// Point one slot of a vtable (byte offset from the address point, i.e.
// symbol + 8) at `replacement`; returns the previous function.
void *hook_vtable(void *vtable_symbol, size_t slot_offset, void *replacement);
