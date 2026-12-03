// No free-roam Drivatars while creating (see drivatars.cpp).
#pragma once

namespace el {

void drivatars_install(); // hooks; after wait_for_code
void creator_tick();       // each world update: other mods (NitroSystem, FH2 ANNA) told while creating

} // namespace el
