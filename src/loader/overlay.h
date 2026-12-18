#pragma once
#include "game.h"

// Things drawn on top of the game's frame, just before the buffer swap:
// a PC-style crosshair (the touch build has none) and an F3 debug screen,
// using the game's own Font. Gui::renderDebugInfo exists in the game but is
// never called and only prints the position.
class Overlay {
public:
    bool init(const GameLib &game, unsigned char *app);
    void draw(int width, int height, bool crosshair, bool debug);

private:
    void text(float x, float y, const char *s, int color = 0xe0e0e0);
    void build_debug_lines();

    const GameLib *game_ = nullptr;
    unsigned char *app_ = nullptr;
    void (*draw_shadow_)(void *font, const char *, float, float, int) = nullptr;
    float *inv_gui_scale_ = nullptr;
    void *(*get_biome_)(void *level, int x, int z) = nullptr;
    int (*get_raw_brightness_)(void *level, int x, int y, int z) = nullptr;
    int (*get_tile_)(void *level, int x, int y, int z) = nullptr;
    int (*get_data_)(void *level, int x, int y, int z) = nullptr;
    long (*get_seed_)(void *level) = nullptr;
    long (*get_time_)(void *level) = nullptr;
    bool (*is_creative_)(void *mc) = nullptr;
    void **tiles_ = nullptr; // Tile::tiles[256]

    // FPS
    unsigned frames_ = 0;
    unsigned last_tick_ = 0;
    int fps_ = 0;

    char lines_[16][128] = {};
    int nlines_ = 0;
};
