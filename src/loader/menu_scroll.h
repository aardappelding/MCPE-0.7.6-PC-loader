#pragma once
#include "game.h"

// Mouse wheel for the game's touch-scrolled menus. On a phone they scroll by
// dragging; the wheel moves the same widgets directly:
//   ScrollingPane          options panes, inventory, crafting, containers
//   RolledSelectionListH/V world list, LAN games list
// Live widgets are found by hooking render()/tick(); the wheel goes to the
// ScrollingPane under the cursor, else to the list that ticked last.
namespace menu_scroll {
bool install(const GameLib &game, unsigned char *mc);
// notches > 0 = wheel up (towards the start of the list)
void wheel(int notches);
} // namespace menu_scroll
