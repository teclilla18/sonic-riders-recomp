#include <string.h>

#include "runtime.h"
#include "modkit.h"

#ifdef _WIN32
int disc_open_base(const char* path);

static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | p[2]<<8 | p[3];
}

/* These are the GameCube racer-pack names. Restrict the list to full-detail
 * files and verify the envelope before advertising them to the launcher. */
int modkit_catalog(const char* disc, void (*add)(const char*, void*), void* user) {
    if (!disc_open_base(disc)) return 0;
    uint32_t size;
    const uint8_t* table = disc_fst(&size);
    if (size < 12) return 0;
    uint32_t count = be32(table+8);
    if (!count || count > size/12) return 0;
    const char* names = (const char*)table + 12*count;
    size_t names_size = size - 12*count;
    for (uint32_t i = 1; i < count;) {
        const uint8_t* e = table + 12*i;
        if (e[0]) {
            uint32_t next = be32(e+8);
            if (next <= i || next > count) return 0;
            i = next;
            continue;
        }
        i++;
        uint32_t name_offset = be32(e) & 0xffffff;
        if (name_offset >= names_size || names_size-name_offset < 5) continue;
        const char* n = names + name_offset;
        unsigned digits = 0;
        while (digits < 3 && n[digits] >= '0' && n[digits] <= '9') digits++;
        int stage = digits && n[digits] == 0 && be32(e+8) > 100000;
        if (!stage && (n[0] != 'P' || !((n[1] >= 'A' && n[1] <= 'Z') || (n[1] >= '0' && n[1] <= '9')) ||
            n[2] < '0' || n[2] > '9' || n[3] < '0' || n[3] > '9' || n[4] != 0)) continue;
        uint8_t header[8];
        if (be32(e+8) > 0x20 && disc_read(be32(e+4), header, sizeof header) == sizeof header &&
            (be32(header) & ~3u) == 0x80000000u && be32(header+4)) {
            if (stage) {
                char label[10] = "stage/";
                memcpy(label+6,n,digits);
                add(label,user);
            } else add(n,user);
        }
    }
    return 1;
}

/* Player Entry pairs flag indices with sprite indices in the linked REL. */
void modkit_gear_name_ids(int* labels, int* defaults) {
    for (unsigned i = 0; i < 100; ++i) labels[i] = -1;
    for (unsigned id = 1; id <= 40; ++id) {
        unsigned flag = ld8(0x819D38B0u + id);
        if (flag < 100) labels[flag] = ld8(0x819D37BCu + id - 1);
    }
    for (unsigned i = 0; i < 17; ++i) defaults[i] = ld8(0x819D37BCu + 40 + i);
}

static int unpack_racer(const char* disc, const char* name, const uint8_t** bytes, size_t* unpacked, int use_mods) {
    static int loaded;
    if (!loaded) {
        mem_init();
        if (!(use_mods ? disc_open(disc) : disc_open_base(disc))) return 0;
        load_game();
        loaded = 1;
    }
    uint32_t offset, size;
    if (!disc_find(name, &offset, &size)) return 0;
    /* Scratch in unused MEM1 at this point, before running the game boot code. */
    enum { state = 0x806F0000u, source = 0x80700000u, dest = 0x80D00000u };
    const uint32_t source_capacity = 6u * 1024u * 1024u;
    const uint32_t dest_capacity = 10u * 1024u * 1024u;
    if (size <= 0x20 || size > source_capacity || disc_read(offset, mem_phys(source), size) != size) return 0;
    uint32_t flags = ld32(source), length = ld32(source + 4);
    if ((flags & ~3u) != 0x80000000u || !length || length > dest_capacity) return 0;

    memset(mem_phys(state), 0, 0x50);
    st32(state + 0x40, size);
    Cpu cpu;
    cpu_init(&cpu);
    cpu.r[1] = 0x81780000u;
    cpu.r[3] = state;
    cpu.r[4] = dest;
    cpu.r[5] = flags & 3u;
    cpu.r[6] = length;
    guest_call(&cpu, 0x81959DB8u);
    cpu.r[3] = state;
    cpu.r[4] = source + 0x20;
    cpu.r[5] = size - 0x20;
    cpu.r[6] = state + 0x40;
    cpu.r[7] = state + 0x44;
    guest_call(&cpu, 0x819594F4u);
    if (ld32(state + 4) - ld32(state) != length) return 0;
    *bytes = mem_phys(dest);
    *unpacked = length;
    return 1;
}

int modkit_unpack(const char* disc, const char* name, const uint8_t** bytes, size_t* unpacked) {
    return unpack_racer(disc, name, bytes, unpacked, 0);
}

int modkit_unpack_with_mods(const char* disc, const char* name, const uint8_t** bytes, size_t* unpacked) {
    return unpack_racer(disc, name, bytes, unpacked, 1);
}
#endif
