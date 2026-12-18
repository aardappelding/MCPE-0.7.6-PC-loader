#include "overlay.h"

#include <SDL.h>
#include <GL/gl.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
template <class T> T field(const void *base, size_t off) { return *reinterpret_cast<const T *>(static_cast<const char *>(base) + off); }

const char *facing_name(float yaw, const char **towards)
{
    // Minecraft yaw: 0 = south (+Z), 90 = west (-X), 180 = north, 270 = east
    float y = std::fmod(std::fmod(yaw, 360.0f) + 360.0f, 360.0f);
    int q = (int)std::floor(y / 90.0f + 0.5f) & 3;
    static const char *names[] = {"south", "west", "north", "east"};
    static const char *dirs[] = {"positive Z", "negative X", "negative Z", "positive X"};
    *towards = dirs[q];
    return names[q];
}

long resident_mb()
{
    long pages = 0, rss = 0;
    if (FILE *f = fopen("/proc/self/statm", "r")) {
        if (fscanf(f, "%ld %ld", &pages, &rss) != 2) rss = 0;
        fclose(f);
    }
    return rss * 4096 / (1024 * 1024);
}
} // namespace

bool Overlay::init(const GameLib &game, unsigned char *app)
{
    game_ = &game;
    app_ = app;
#define LOAD(var, name) var = reinterpret_cast<decltype(var)>(game.sym(name))
    LOAD(draw_shadow_, "_ZN4Font10drawShadowEPKcffi");
    LOAD(inv_gui_scale_, "_ZN3Gui11InvGuiScaleE");
    LOAD(get_biome_, "_ZN5Level8getBiomeEii");
    LOAD(get_raw_brightness_, "_ZN5Level16getRawBrightnessEiii");
    LOAD(get_tile_, "_ZN5Level7getTileEiii");
    LOAD(get_data_, "_ZN5Level7getDataEiii");
    LOAD(get_seed_, "_ZN5Level7getSeedEv");
    LOAD(get_time_, "_ZN5Level7getTimeEv");
    LOAD(is_creative_, "_ZN9Minecraft14isCreativeModeEv");
    LOAD(tiles_, "_ZN4Tile5tilesE");
#undef LOAD
    return draw_shadow_ && inv_gui_scale_ && get_biome_ && get_raw_brightness_ && get_tile_ && get_data_ &&
           get_seed_ && get_time_ && is_creative_ && tiles_;
}

void Overlay::text(float x, float y, const char *s, int color)
{
    void *font = field<void *>(app_, off::mc_font);
    if (font) draw_shadow_(font, s, x, y, color);
}

void Overlay::build_debug_lines()
{
    nlines_ = 0;
    auto add = [&](const char *fmt, auto... args) {
        if (nlines_ < 16) snprintf(lines_[nlines_++], sizeof lines_[0], fmt, args...);
    };
    void *level = field<void *>(app_, off::mc_level);
    void *player = field<void *>(app_, off::mc_player);

    add("Minecraft PE 0.7.6 alpha (PC port, %d fps)", fps_);
    if (!level || !player) return;

    float x = field<float>(player, off::ent_x);
    float y = field<float>(player, off::ent_y) - field<float>(player, off::ent_heightOffset); // feet
    float z = field<float>(player, off::ent_z);
    int bx = (int)std::floor(x), by = (int)std::floor(y), bz = (int)std::floor(z);
    float yaw = field<float>(player, off::ent_yRot), pitch = field<float>(player, off::ent_xRot);
    const char *towards;
    const char *facing = facing_name(yaw, &towards);
    float yaw_wrapped = std::fmod(std::fmod(yaw, 360.0f) + 540.0f, 360.0f) - 180.0f;

    add("");
    add("XYZ: %.3f / %.5f / %.3f", x, y, z);
    add("Block: %d %d %d", bx, by, bz);
    add("Chunk: %d %d %d in %d %d", bx & 15, by, bz & 15, bx >> 4, bz >> 4);
    add("Facing: %s (Towards %s) (%.1f / %.1f)", facing, towards, yaw_wrapped, pitch);

    const char *biome = "?";
    if (void *b = get_biome_(level, bx, bz)) biome = field<const char *>(b, off::biome_name);
    int light = (by >= 0 && by < 128) ? get_raw_brightness_(level, bx, by, bz) : 0;
    add("Biome: %s   Light: %d", biome, light);

    long t = get_time_(level);
    add("Day %ld, time %ld   Seed: %ld", t / 24000, t % 24000, get_seed_(level));
    add("Mode: %s", is_creative_(app_) ? "Creative" : "Survival");

    int hit = field<int>(app_, off::mc_hitType);
    if (hit == 0) {
        int hx = field<int>(app_, off::mc_hitX), hy = field<int>(app_, off::mc_hitY), hz = field<int>(app_, off::mc_hitZ);
        int id = get_tile_(level, hx, hy, hz), data = get_data_(level, hx, hy, hz);
        const char *name = "?";
        if (id > 0 && id < 256 && tiles_[id]) name = field<const char *>(tiles_[id], off::tile_descriptionId);
        static const char *faces[] = {"down", "up", "north", "south", "west", "east"};
        int face = field<int>(app_, off::mc_hitFace);
        add("Looking at: %s (%d:%d) %d %d %d, %s face", name, id, data, hx, hy, hz,
            face >= 0 && face < 6 ? faces[face] : "?");
    } else if (hit == 1) {
        add("Looking at: entity");
    }
    add("");
    add("Mem: %ld MB   GL: %s", resident_mb(), reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
}

void Overlay::draw(int width, int height, bool crosshair, bool debug)
{
    frames_++;
    unsigned now = SDL_GetTicks();
    if (now - last_tick_ >= 1000) {
        fps_ = (int)(frames_ * 1000 / (now - last_tick_ ? now - last_tick_ : 1));
        frames_ = 0;
        last_tick_ = now;
    }
    if (!crosshair && !debug) return;

    // GUI units like the game's own HUD
    float inv = *inv_gui_scale_ > 0 ? *inv_gui_scale_ : 0.5f;
    float gw = width * inv, gh = height * inv;

    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, gw, gh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FOG);
    glDisable(GL_LIGHTING);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);

    if (crosshair) {
        // PC style: a plus that inverts what is behind it
        float cx = gw / 2, cy = gh / 2, arm = 4.5f, half = 0.5f;
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR);
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
        glVertex2f(cx - arm, cy - half); glVertex2f(cx + arm, cy - half);
        glVertex2f(cx + arm, cy + half); glVertex2f(cx - arm, cy + half);
        glVertex2f(cx - half, cy - arm); glVertex2f(cx + half, cy - arm);
        glVertex2f(cx + half, cy - half); glVertex2f(cx - half, cy - half);
        glVertex2f(cx - half, cy + half); glVertex2f(cx + half, cy + half);
        glVertex2f(cx + half, cy + arm); glVertex2f(cx - half, cy + arm);
        glEnd();
    }

    if (debug) {
        build_debug_lines();
        glEnable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(1, 1, 1, 1);
        // survival draws the hearts in the top-left corner: start below them
        bool hearts = field<void *>(app_, off::mc_player) && !is_creative_(app_);
        float top = hearts ? 14.0f : 2.0f;
        for (int i = 0; i < nlines_; i++)
            if (lines_[i][0]) text(2, top + i * 10, lines_[i]);
    }

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glPopClientAttrib();
    glPopAttrib();
}
