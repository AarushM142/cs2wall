#pragma once
// Used only by the headless UI test: turns every Dear ImGui assertion (unbalanced Begin/End,
// PushID/PopID, BeginDisabled/EndDisabled, duplicate-ID misuse, ...) into a hard test failure.
void cs2wall_imgui_assert(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) \
  do {                   \
    if (!(_EXPR)) cs2wall_imgui_assert(#_EXPR, __FILE__, __LINE__); \
  } while (0)
