#pragma once
#include "config.h"

// Startar setup-nätet och webbsidan. Återvänder aldrig: slutar med omstart eller djupsömn.
[[noreturn]] void runPortal(Config cfg);

// Djupsömn i us mikrosekunder. 0 = sov tills någon trycker på BOOT.
[[noreturn]] void deepSleep(uint64_t us);

void led(uint8_t r, uint8_t g, uint8_t b);
