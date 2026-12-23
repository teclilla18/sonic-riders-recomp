/*
 * Sonic Riders for the PlayStation 5 - a link stub for libSceCommonDialog, which the payload SDK has none of.
 *
 * Like the SDK's own stubs (sce_stubs/): names only. ps5/tools/link_title.py and link-title.sh build it into
 * build/ps5/link/stubs/libSceCommonDialog.so (soname libSceCommonDialog.sprx) and hand it to PS5_Vulkan's tool with
 * --stub, which makes the title import the module; the console's loader binds the functions by NID at start.
 * keyboard_ps5.c needs sceCommonDialogInitialize before the IME dialog: sceKernelDlsym finds nothing by name on a
 * console, and libSceImeDialog without it crashes.
 *
 * SPDX-License-Identifier: MIT
 */
__asm__(".global sceCommonDialogInitialize\n"
    ".type sceCommonDialogInitialize @function\n"
    "sceCommonDialogInitialize:\n");

__asm__(".global sceCommonDialogIsUsed\n"
    ".type sceCommonDialogIsUsed @function\n"
    "sceCommonDialogIsUsed:\n");
