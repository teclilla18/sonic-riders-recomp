#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#include "gear_icon.h"

namespace modkit {
inline constexpr unsigned kShoeVertexGrid = 1024;
void select_sonic_shoes(Model& model);
}

extern "C" {
#endif

// Call after mod discovery, on an unrelocated Sonic PS00 archive for Sonic's Shoes.
// Returns 1 for applied, 0 for absent or disabled, -1 for rejected. A rejected
// file leaves the caller's archive untouched.
int modkit_apply_sonic_shoes(uint8_t* archive, size_t size);

#ifdef __cplusplus
}
#endif
