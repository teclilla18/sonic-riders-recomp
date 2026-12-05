#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int modkit_export(const char* disc, const char* request);
int modkit_unpack(const char* disc, const char* asset, const uint8_t** bytes, size_t* length);

#ifdef __cplusplus
}
#endif
