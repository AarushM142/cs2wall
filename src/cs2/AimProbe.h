#pragma once
#include "cs2/Offsets.h"

namespace cs2wall::cs2 {

// Read-only watch of every aim-module candidate value while you play. Samples at 50 Hz for
// `seconds`, prints a line twice per second, then a summary of which candidates actually changed.
// Nothing is written to the game and no input is generated.
//
// While it runs: (1) move the mouse left/right and up/down, (2) hold fire at a wall for ~2 s,
// (3) stand where an enemy is visible, then step behind cover. Returns 0 on success.
int runAimProbe(const Offsets& offsets, int seconds);

}  // namespace cs2wall::cs2
