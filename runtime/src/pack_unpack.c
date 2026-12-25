/* Developer tool: unpack the game's packed files (racer packs P<l>00, animation sets ...) with the game's own
 * decompressor, so an added character's pack can be inspected and compared with the native one it was made for.
 *
 *   SR_UNPACK=<input>><output>[;<input>><output>...]
 *
 * <input> is a host file path, or disc:<name> for a file of the player's own disc (read through the virtual disc,
 * so a mods-folder replacement wins). Runs once, at game frame SR_UNPACK_FRAME (default 120), into free RAM above
 * the REL (the same scratch area shoes_gear.c uses for its card picture). Output stays on the player's machine:
 * unpacked disc files are game data and never go into git. */
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f_81959DB8(Cpu* c);
void f_819594F4(Cpu* c);
#define UP_STATE 0x81B3F000u
#define UP_SRC 0x81B40000u
#define UP_SRC_CAP 0x40000u
#define UP_DST 0x81B80000u
#define UP_DST_CAP 0x80000u
#define UP_SKIP 0x20u

static uint8_t* load_input(const char* in, uint32_t* size) {
    if (!strncmp(in, "disc:", 5)) {
        uint32_t off;
        if (!disc_find(in + 5, &off, size)) return NULL;
        uint8_t* raw = malloc(*size);
        if (raw && disc_read(off, raw, *size) != *size) { free(raw); return NULL; }
        return raw;
    }
    FILE* f = fopen(in, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* raw = n > 0 ? malloc((size_t)n) : NULL;
    if (raw && fread(raw, 1, (size_t)n, f) != (size_t)n) { free(raw); raw = NULL; }
    fclose(f);
    *size = (uint32_t)n;
    return raw;
}

static void unpack_one(Cpu* c, const char* in, const char* out_path) {
    uint32_t size = 0;
    uint8_t* raw = load_input(in, &size);
    if (!raw || size < 0x40 || size > UP_SRC_CAP) {
        rt_log("[unpack] %s: not found or too large (%u bytes)", in, size);
        free(raw);
        return;
    }
    uint32_t h0 = (uint32_t)raw[0] << 24 | raw[1] << 16 | raw[2] << 8 | raw[3];
    uint32_t out = (uint32_t)raw[4] << 24 | raw[5] << 16 | raw[6] << 8 | raw[7];
    if (!(h0 & 0x80000000u) || out > UP_DST_CAP) {
        rt_log("[unpack] %s: not a packed file (%08X %08X)", in, h0, out);
        free(raw);
        return;
    }
    mem_write_bytes(UP_SRC, raw, size);
    free(raw);
    for (uint32_t i = 0; i < 0x50; i += 4) st32(UP_STATE + i, 0);
    st32(UP_STATE + 0x40, size);
    Cpu g = *c;
    g.r[3] = UP_STATE; g.r[4] = UP_DST; g.r[5] = h0 & 3; g.r[6] = out; g.r[7] = 0; g.r[8] = 0;
    f_81959DB8(&g);
    g = *c;
    g.r[3] = UP_STATE; g.r[4] = UP_SRC + UP_SKIP; g.r[5] = size - UP_SKIP; g.r[6] = UP_STATE + 0x40;
    g.r[7] = UP_STATE + 0x44;
    f_819594F4(&g);
    uint32_t done = ld32(UP_STATE + 4) - ld32(UP_STATE);
    FILE* f = fopen(out_path, "wb");
    if (f) {
        for (uint32_t i = 0; i < done; i++) fputc(*mem_phys((UP_DST + i) & 0x3FFFFFFF), f);
        fclose(f);
    }
    rt_log("[unpack] %s -> %s: %u of %u bytes%s", in, out_path, done, out, f ? "" : " (cannot write)");
}

void pack_unpack_frame(Cpu* c) {
    static int state = -1;
    static unsigned frame, at;
    if (state < 0) {
        state = getenv("SR_UNPACK") != NULL;
        const char* fe = getenv("SR_UNPACK_FRAME");
        at = fe ? (unsigned)atoi(fe) : 120;
    }
    if (state != 1 || ++frame != at) return;
    state = 2;
    char list[2048];
    snprintf(list, sizeof list, "%s", getenv("SR_UNPACK"));
    for (char* item = strtok(list, ";"); item; item = strtok(NULL, ";")) {
        char* sep = strchr(item, '>');
        if (!sep) continue;
        *sep = 0;
        unpack_one(c, item, sep + 1);
    }
}
