// Diagnostics: logging where the game was when it froze or faulted (see diag.cpp).
#pragma once

#include <cstdint>

namespace el {

void diag_install(void (*on_fault)(), bool (*in_menu)()); // on_fault: extra lines after a fault; in_menu: no freeze then (both may be null)
void diag_beat();                      // each world update, on the game's thread
void diag_arm(uint32_t ms);            // watch for the next ms (after EventLab changes the world)
uint32_t diag_ms_since_beat();

} // namespace el
