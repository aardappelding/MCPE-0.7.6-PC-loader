#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Minimal PNG decoder (8-bit gray/RGB/palette/gray+alpha/RGBA, no
// interlace), which covers every image in the 0.7.6 assets. Output is RGBA.
bool png_decode(const std::vector<unsigned char> &file, int &w, int &h, std::vector<unsigned char> &rgba,
                std::string *err = nullptr);

// Write RGBA pixels as a PNG (used for debug screenshots).
bool png_write(const std::string &path, int w, int h, const unsigned char *rgba, bool flip_y);
