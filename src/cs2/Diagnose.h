#pragma once
#include "cs2/Offsets.h"

namespace cs2wall::cs2 {

// One-shot, read-only layout probe against a running cs2.exe. Tries a small grid of entity-list
// layouts (chunk-pointer offset x entity stride) and reports which one makes the controllers'
// designer names match. Prints suggested values for offsets/cs2_layout.json. Returns a process
// exit code (0 = a layout was verified).
int runDiagnose(const Offsets& offsets);

}  // namespace cs2wall::cs2
