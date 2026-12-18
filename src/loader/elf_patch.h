#pragma once
#include <string>

// Writes a copy of the Android library at `in` to `out` with glibc-
// incompatible bits fixed (init/fini array sentinels). Returns false on error.
bool patch_android_so(const std::string &in, const std::string &out);
