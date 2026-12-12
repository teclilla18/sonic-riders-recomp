/* The maintainer's handmade Riders Rebuilt logo (launcher/logo.png, 600x235 RGBA PNG), built into the game so every
 * platform has it without an extra file: the start-up tip shows it (menu.cpp tip_window). The compiler runs from the
 * repository root (ninja), where the assembler finds the file. */
#include <stddef.h>

extern const unsigned char sr_logo_png_begin[] __asm__("sr_logo_png_begin");
extern const unsigned char sr_logo_png_end[] __asm__("sr_logo_png_end");

#if defined(__APPLE__)
#define SR_LOGO_SECTION ".const_data"
#elif defined(_WIN32)
#define SR_LOGO_SECTION ".section .rdata,\"dr\""
#else
#define SR_LOGO_SECTION ".section .rodata"
#endif

__asm__(SR_LOGO_SECTION "\n"
        ".balign 16\n"
        ".globl sr_logo_png_begin\n"
        "sr_logo_png_begin:\n"
        ".incbin \"launcher/logo.png\"\n"
        ".globl sr_logo_png_end\n"
        "sr_logo_png_end:\n"
        ".byte 0\n"
#if defined(__APPLE__) || defined(_WIN32)
        ".text\n"
#else
        ".previous\n"
#endif
);

const unsigned char* sr_logo_png(size_t* size) {
    *size = (size_t)(sr_logo_png_end - sr_logo_png_begin);
    return sr_logo_png_begin;
}
