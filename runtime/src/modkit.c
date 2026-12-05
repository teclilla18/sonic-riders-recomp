#include <string.h>

#include "runtime.h"
#include "modkit.h"

#ifdef _WIN32
int disc_open_base(const char* path);

int modkit_unpack(const char* disc, const char* name, const uint8_t** bytes, size_t* unpacked) {
    mem_init();
    if (!disc_open_base(disc)) return 0;
    uint32_t offset, size;
    if (!disc_find(name, &offset, &size)) return 0;
    load_game();
    /* Scratch in unused MEM1 at this point, before running the game boot code. */
    enum { state = 0x81200000u, source = 0x81210000u, dest = 0x81500000u };
    const uint32_t capacity = 2u * 1024u * 1024u;
    if (size <= 0x20 || size > capacity || disc_read(offset, mem_phys(source), size) != size) return 0;
    uint32_t flags = ld32(source), length = ld32(source + 4);
    if ((flags & ~3u) != 0x80000000u || !length || length > capacity) return 0;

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
#endif
