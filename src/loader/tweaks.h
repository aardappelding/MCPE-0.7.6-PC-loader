#pragma once
#include "game.h"

// Small hooks that apply settings.h values inside the game:
// - GameRenderer::getFov scaled to the FOV setting (effects such as the
//   water zoom keep working, relative to it)
// - Minecraft::setSize: a fixed GUI scale instead of the automatic one
namespace tweaks {
bool install(const GameLib &game);
}
