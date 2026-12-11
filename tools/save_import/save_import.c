/* Riders Rebuilt Save Importer: puts a downloaded Sonic Riders (USA) save into the game's memory card.
 *
 * The game keeps its memory card in saves/card_a.raw: a 59-block GameCube card image (512 KiB, runtime/src/exi.c).
 * This program takes a save file (.gci, .gcs, or a whole Dolphin memory card .raw holding a Sonic Riders save),
 * finds the game's folder by itself (the folder it sits in, the usual PC folders, a Switch SD card), backs up the
 * old card next to it and writes the save in, replacing the Sonic Riders save that was there.
 *
 * Windows: double-click (a file picker opens) or drop the save file onto the program. No console window.
 * Command line (any system; on Windows built with -DSAVE_IMPORT_CLI): save_import <save file> <game folder or card file>
 *
 * Card layout (YAGCD / Dolphin GCMemcard): block 0 header, blocks 1-2 directory (two copies), 3-4 block allocation
 * table (two copies), data from block 5. The copy with the higher update counter is the live one; the program writes
 * the new state into the other copy with a higher counter, then makes both copies equal. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BLOCK 0x2000u
#define CARD_MBITS 4u
#define CARD_SIZE (CARD_MBITS * 0x20000u)  /* 512 KiB, 64 blocks, 59 for saves */
#define CARD_BLOCKS (CARD_SIZE / BLOCK)
#define DIR_ENTRIES 127
#define ENTRY 0x40u
#define GAME "GXEE"
#define MAKER "8P"
#define MAX_SAVE_BLOCKS (CARD_BLOCKS - 5)

static uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static void checksum(const uint8_t* p, uint32_t len, uint8_t* out) {  /* same as exi.c card_checksum */
    uint16_t c1 = 0, c2 = 0;
    for (uint32_t i = 0; i + 1 < len; i += 2) {
        uint16_t w = be16(p + i);
        c1 = (uint16_t)(c1 + w);
        c2 = (uint16_t)(c2 + (uint16_t)~w);
    }
    if (c1 == 0xFFFF) c1 = 0;
    if (c2 == 0xFFFF) c2 = 0;
    put16(out, c1);
    put16(out + 2, c2);
}
static int checksum_ok(const uint8_t* p, uint32_t len, const uint8_t* stored) {
    uint8_t c[4];
    checksum(p, len, c);
    return !memcmp(c, stored, 4);
}

/* ---------------------------------------------------------------- messages */
static char g_msg[2048];
static int fail(const char* fmt, const char* a) {
    snprintf(g_msg, sizeof g_msg, fmt, a ? a : "");
    return 0;
}

/* ---------------------------------------------------------------- reading the save */
typedef struct {
    uint8_t entry[ENTRY];  /* the directory entry as it is on a card */
    uint8_t* data;         /* blockcount * BLOCK */
    unsigned blocks;
} Save;
#define MAX_FILES 8  /* the game makes two: SONICRIDERS_GAMEDATA_01 and SONICRIDERS_GHOSTDATA_01 */
typedef struct {
    Save f[MAX_FILES];
    int n;
} Saves;

static uint8_t* read_file(const char* path, size_t* size);

static int is_riders(const uint8_t* e) { return !memcmp(e, GAME, 4) && !memcmp(e + 4, MAKER, 2); }

static int live_copy(const uint8_t* card, unsigned first) {  /* 0 or 1: the copy (block first or first+1) in use */
    const uint8_t* a = card + first * BLOCK;
    const uint8_t* b = a + BLOCK;
    int ok_a, ok_b;
    if (first == 1) {
        ok_a = checksum_ok(a, 0x1FFC, a + 0x1FFC);
        ok_b = checksum_ok(b, 0x1FFC, b + 0x1FFC);
        if (ok_a && ok_b) return (int16_t)(be16(b + 0x1FFA) - be16(a + 0x1FFA)) > 0;
    } else {
        ok_a = checksum_ok(a + 4, 0x1FFC, a);
        ok_b = checksum_ok(b + 4, 0x1FFC, b);
        if (ok_a && ok_b) return (int16_t)(be16(b + 4) - be16(a + 4)) > 0;
    }
    if (ok_a) return 0;
    if (ok_b) return 1;
    return -1;
}

static int card_header_ok(const uint8_t* card) {
    return checksum_ok(card, 0x1FC, card + 0x1FC) && live_copy(card, 1) >= 0 && live_copy(card, 3) >= 0;
}

/* every Sonic Riders file out of a whole memory card image (Dolphin's .raw, any size) */
static int save_from_card(const uint8_t* card, size_t size, Saves* all) {
    if (size < 5 * BLOCK || size % BLOCK || !card_header_ok(card))
        return fail("This memory card file looks damaged or is not a GameCube memory card.", NULL);
    const uint8_t* dir = card + (1 + live_copy(card, 1)) * BLOCK;
    const uint8_t* bat = card + (3 + live_copy(card, 3)) * BLOCK;
    for (int i = 0; i < DIR_ENTRIES; i++) {
        const uint8_t* e = dir + i * ENTRY;
        if (!is_riders(e) || all->n >= MAX_FILES) continue;
        unsigned n = be16(e + 0x38), b = be16(e + 0x36);
        if (!n || n > MAX_SAVE_BLOCKS) return fail("The Sonic Riders save on this card is damaged.", NULL);
        Save* s = &all->f[all->n];
        s->data = malloc((size_t)n * BLOCK);
        for (unsigned k = 0; k < n; k++) {
            if (b < 5 || (size_t)(b + 1) * BLOCK > size) { free(s->data); return fail("The Sonic Riders save on this card is damaged.", NULL); }
            memcpy(s->data + (size_t)k * BLOCK, card + (size_t)b * BLOCK, BLOCK);
            b = be16(bat + 0x0A + 2 * (b - 5));
        }
        memcpy(s->entry, e, ENTRY);
        s->blocks = n;
        all->n++;
    }
    if (all->n) return 1;
    for (int i = 0; i < DIR_ENTRIES; i++) {
        const uint8_t* e = dir + i * ENTRY;
        if (!memcmp(e, "GXE", 3) && memcmp(e, GAME, 4))
            return fail("This card holds a Sonic Riders save from another region (%s). Riders Rebuilt needs a USA save (GXEE).",
                        (const char[5]){(char)e[0], (char)e[1], (char)e[2], (char)e[3], 0});
    }
    return fail("There is no Sonic Riders save on this memory card.", NULL);
}

static int load_save(const char* path, Saves* all) {
    size_t size;
    uint8_t* f = read_file(path, &size);
    if (!f) return fail("Could not open the save file:\n%s", path);
    int ok = 0;
    size_t off = 0;
    if (size >= 5 * BLOCK && size % BLOCK == 0 && card_header_ok(f)) {
        ok = save_from_card(f, size, all);
        free(f);
        return ok;
    }
    /* .gci: entry + data; .gcs (GameShark): a 0x110-byte header first */
    if (size >= 0x110 + ENTRY && !memcmp(f, "GCSAVE", 6)) off = 0x110;
    else if (size >= 0x80 + ENTRY && !memcmp(f, "DATELGC_SAVE", 12)) {
        free(f);
        return fail("This is a MaxDrive (.sav) save, which this program cannot read yet. Look for the .gci version of the save.", NULL);
    }
    if (size < off + ENTRY) { free(f); return fail("This file is too small to be a GameCube save.", NULL); }
    const uint8_t* e = f + off;
    unsigned n = be16(e + 0x38);
    if (memcmp(e, "GXE", 3) || size < off + ENTRY + (size_t)n * BLOCK || !n) {
        free(f);
        return fail("This is not a Sonic Riders save (.gci). Pick the save file you downloaded for Sonic Riders (USA).", NULL);
    }
    if (!is_riders(e)) {
        char code[5] = {(char)e[0], (char)e[1], (char)e[2], (char)e[3], 0};
        free(f);
        return fail("This save is for another region of Sonic Riders (%s). Riders Rebuilt needs a USA save (GXEE).", code);
    }
    if (n > MAX_SAVE_BLOCKS) { free(f); return fail("This save is too big for the game's memory card.", NULL); }
    Save* s = &all->f[0];
    memcpy(s->entry, e, ENTRY);
    s->blocks = n;
    s->data = malloc((size_t)n * BLOCK);
    memcpy(s->data, e + ENTRY, (size_t)n * BLOCK);
    all->n = 1;
    free(f);
    return 1;
}

/* ---------------------------------------------------------------- the game's card */
/* a fresh card exactly like the game's own (exi.c card_format: console flash ID 0, counter bias 0, English) */
static void format_card(uint8_t* m) {
    memset(m, 0xFF, CARD_SIZE);
    uint64_t secs = (uint64_t)time(NULL) - 946684800ull;  /* since 2000 */
    uint64_t t = secs * 40500000ull, r = t;
    for (int i = 0; i < 12; i++) {
        r = (r * 0x41C64E6Dull + 0x3039) >> 16;
        m[i] = (uint8_t)r;
        r = ((r * 0x41C64E6Dull + 0x3039) >> 16) & 0x7FFF;
    }
    put32(m + 0x0C, (uint32_t)(t >> 32));
    put32(m + 0x10, (uint32_t)t);
    put32(m + 0x14, 0);
    put32(m + 0x18, 0);
    put32(m + 0x1C, 0);
    put16(m + 0x20, 0);
    put16(m + 0x22, CARD_MBITS);
    put16(m + 0x24, 0);
    checksum(m, 0x1FC, m + 0x1FC);
    for (int k = 0; k < 2; k++) {
        uint8_t* d = m + (1 + k) * BLOCK;
        put16(d + 0x1FFA, (uint16_t)k);
        checksum(d, 0x1FFC, d + 0x1FFC);
    }
    for (int k = 0; k < 2; k++) {
        uint8_t* b = m + (3 + k) * BLOCK;
        memset(b, 0, BLOCK);
        put16(b + 4, (uint16_t)k);
        put16(b + 6, (uint16_t)(CARD_BLOCKS - 5));
        put16(b + 8, 4);
        checksum(b + 4, 0x1FFC, b);
    }
}

static int same_file(const uint8_t* a, const uint8_t* b) {  /* game, maker and file name */
    return !memcmp(a, b, 6) && !memcmp(a + 0x08, b + 0x08, 32);
}

/* writes these files into the card, each replacing the file of the same name (other saves stay).
 * card: CARD_SIZE bytes, checked. */
static int put_saves(uint8_t* card, const Saves* all) {
    int dl = live_copy(card, 1), bl = live_copy(card, 3);
    uint8_t dir[BLOCK], bat[BLOCK];
    memcpy(dir, card + (1 + dl) * BLOCK, BLOCK);
    memcpy(bat, card + (3 + bl) * BLOCK, BLOCK);
#define NEXT(b) (bat + 0x0A + 2 * ((b) - 5))
    for (int f = 0; f < all->n; f++) {  /* free the files being replaced */
        for (int i = 0; i < DIR_ENTRIES; i++) {
            uint8_t* e = dir + i * ENTRY;
            if (!same_file(e, all->f[f].entry)) continue;
            unsigned b = be16(e + 0x36), n = be16(e + 0x38);
            for (unsigned k = 0; k < n && b >= 5 && b < CARD_BLOCKS; k++) {
                unsigned next = be16(NEXT(b));
                put16(NEXT(b), 0);
                b = next;
            }
            memset(e, 0xFF, ENTRY);
        }
    }
    unsigned last = be16(bat + 8);
    for (int f = 0; f < all->n; f++) {
        const Save* s = &all->f[f];
        unsigned chain[MAX_SAVE_BLOCKS], got = 0;
        for (unsigned b = 5; b < CARD_BLOCKS && got < s->blocks; b++)
            if (be16(NEXT(b)) == 0) chain[got++] = b;
        if (got < s->blocks) return fail("The game's memory card is full. Delete some saves in the game first.", NULL);
        int slot = -1;
        for (int i = 0; i < DIR_ENTRIES && slot < 0; i++)
            if (be32(dir + i * ENTRY) == 0xFFFFFFFFu) slot = i;
        if (slot < 0) return fail("The game's memory card has no free file slot.", NULL);
        for (unsigned k = 0; k < s->blocks; k++) {
            put16(NEXT(chain[k]), k + 1 < s->blocks ? (uint16_t)chain[k + 1] : 0xFFFF);
            memcpy(card + (size_t)chain[k] * BLOCK, s->data + (size_t)k * BLOCK, BLOCK);
        }
        uint8_t* e = dir + slot * ENTRY;
        memcpy(e, s->entry, ENTRY);
        put16(e + 0x36, (uint16_t)chain[0]);
        put16(e + 0x38, (uint16_t)s->blocks);
        last = chain[s->blocks - 1];
    }
    unsigned free_blocks = 0;
    for (unsigned b = 5; b < CARD_BLOCKS; b++) free_blocks += be16(NEXT(b)) == 0;
#undef NEXT
    put16(bat + 6, (uint16_t)free_blocks);
    put16(bat + 8, (uint16_t)last);
    /* new counters, then both copies the same */
    put16(dir + 0x1FFA, (uint16_t)(be16(dir + 0x1FFA) + 1));
    checksum(dir, 0x1FFC, dir + 0x1FFC);
    put16(bat + 4, (uint16_t)(be16(bat + 4) + 1));
    checksum(bat + 4, 0x1FFC, bat);
    memcpy(card + 1 * BLOCK, dir, BLOCK);
    memcpy(card + 2 * BLOCK, dir, BLOCK);
    memcpy(card + 3 * BLOCK, bat, BLOCK);
    memcpy(card + 4 * BLOCK, bat, BLOCK);
    return 1;
}

/* ---------------------------------------------------------------- files */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
static wchar_t* wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t* w = malloc(sizeof(wchar_t) * (size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
static char* narrow(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char* s = malloc((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}
static FILE* open_utf8(const char* path, const char* mode) {
    wchar_t* p = wide(path);
    wchar_t* m = wide(mode);
    FILE* f = _wfopen(p, m);
    free(p);
    free(m);
    return f;
}
static int exists(const char* path) {
    wchar_t* p = wide(path);
    DWORD a = GetFileAttributesW(p);
    free(p);
    return a != INVALID_FILE_ATTRIBUTES;
}
static int make_dir(const char* path) {
    wchar_t* p = wide(path);
    BOOL ok = CreateDirectoryW(p, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    free(p);
    return ok;
}
static int replace_file(const char* from, const char* to) {
    wchar_t* a = wide(from);
    wchar_t* b = wide(to);
    BOOL ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    free(a);
    free(b);
    return ok;
}
#define SEP "\\"
#else
#include <sys/stat.h>
static FILE* open_utf8(const char* path, const char* mode) { return fopen(path, mode); }
static int exists(const char* path) { struct stat st; return stat(path, &st) == 0; }
static int make_dir(const char* path) { return mkdir(path, 0755) == 0 || exists(path); }
static int replace_file(const char* from, const char* to) { return rename(from, to) == 0; }
#define SEP "/"
#endif

static uint8_t* read_file(const char* path, size_t* size) {
    FILE* f = open_utf8(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64L * 1024 * 1024) { fclose(f); return NULL; }
    uint8_t* b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    *size = (size_t)n;
    return b;
}
static int write_file(const char* path, const uint8_t* b, size_t n) {
    FILE* f = open_utf8(path, "wb");
    if (!f) return 0;
    int ok = fwrite(b, 1, n, f) == n;
    ok = (fclose(f) == 0) && ok;
    return ok;
}

/* folder -> its card path: <folder>/saves/card_a.raw (PC, Linux, Switch: the same layout) */
static void card_path_of(const char* folder, char* out, size_t n) {
    size_t len = strlen(folder);
    int slash = len && (folder[len - 1] == '\\' || folder[len - 1] == '/');
    snprintf(out, n, "%s%ssaves" SEP "card_a.raw", folder, slash ? "" : SEP);
}

/* does this folder look like a Riders Rebuilt game folder? */
static int game_folder(const char* folder) {
    static const char* marks[] = {
        "saves" SEP "card_a.raw", "build" SEP "host-mingw" SEP "sonicriders.exe", "sonicriders.nro",
        "sonicriders-switch2.nro", "build" SEP "host-linux" SEP "sonicriders", "SonicRidersLauncher.exe", "settings.ini",
    };
    char p[1024];
    size_t len = strlen(folder);
    int slash = len && (folder[len - 1] == '\\' || folder[len - 1] == '/');
    for (size_t i = 0; i < sizeof marks / sizeof marks[0]; i++) {
        snprintf(p, sizeof p, "%s%s%s", folder, slash ? "" : SEP, marks[i]);
        if (exists(p)) return 1;
    }
    return 0;
}

/* the import itself: card = the card file to change (made if it does not exist) */
static int import_into(const Saves* s, const char* card_path, char* backup, size_t bn) {
    backup[0] = 0;
    uint8_t* card = NULL;
    size_t size = 0;
    if (exists(card_path)) {
        card = read_file(card_path, &size);
        if (!card) return fail("Could not read the game's memory card:\n%s\n\nIs the game still running? Close it and try again.", card_path);
        if (size != CARD_SIZE || !card_header_ok(card)) {
            free(card);
            return fail("The game's memory card looks damaged, so nothing was changed:\n%s", card_path);
        }
        time_t now = time(NULL);
        struct tm* tm = localtime(&now);
        char stamp[32];
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", tm);
        snprintf(backup, bn, "%.*s.before-import-%s.raw", (int)(strlen(card_path) - 4), card_path, stamp);
        if (!write_file(backup, card, size)) {
            free(card);
            return fail("Could not make a backup of the memory card, so nothing was changed:\n%s", backup);
        }
    } else {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s", card_path);
        char* cut = strrchr(dir, SEP[0]);
        if (cut) { *cut = 0; make_dir(dir); }
        card = malloc(CARD_SIZE);
        format_card(card);
    }
    int ok = put_saves(card, s);
    if (ok) {
        char tmp[1100];
        snprintf(tmp, sizeof tmp, "%s.importing", card_path);
        ok = write_file(tmp, card, CARD_SIZE) && replace_file(tmp, card_path);
        if (!ok) fail("Could not write the game's memory card:\n%s", card_path);
    }
    free(card);
    return ok;
}

static void save_titles(const Saves* all, char* out, size_t n) {  /* "game data and ghost data" */
    out[0] = 0;
    for (int f = 0; f < all->n; f++) {
        char name[33];
        memcpy(name, all->f[f].entry + 0x08, 32);
        name[32] = 0;
        const char* what = strstr(name, "GHOST") ? "ghost data (Time Attack ghosts)" : strstr(name, "GAMEDATA") ? "game data (progress and unlocks)" : name;
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%s- %s\n", "", what);
    }
}

/* ---------------------------------------------------------------- Windows: one click */
#if defined(_WIN32) && !defined(SAVE_IMPORT_CLI)
static const wchar_t* TITLE = L"Riders Rebuilt Save Importer";

static void say(const char* text, UINT icon) {
    wchar_t* w = wide(text);
    MessageBoxW(NULL, w, TITLE, MB_OK | icon | MB_SETFOREGROUND);
    free(w);
}
static int ask(const char* text) {
    wchar_t* w = wide(text);
    int r = MessageBoxW(NULL, w, TITLE, MB_YESNOCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND);
    free(w);
    return r;
}

static char* pick_save(void) {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW o;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.lpstrFilter = L"Sonic Riders save (*.gci, *.gcs, *.raw)\0*.gci;*.gcs;*.raw\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 4;
    o.lpstrTitle = L"Pick the Sonic Riders save you downloaded";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return NULL;
    return narrow(file);
}

static char* pick_folder(void) {
    BROWSEINFOW b;
    memset(&b, 0, sizeof b);
    b.lpszTitle = L"Pick your Riders Rebuilt folder.\n"
                  L"PC: the folder you installed the game in. Switch: the SD card's switch\\sonicriders folder.";
    b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&b);
    if (!id) return NULL;
    wchar_t path[MAX_PATH * 4];
    BOOL ok = SHGetPathFromIDListW(id, path);
    CoTaskMemFree(id);
    return ok ? narrow(path) : NULL;
}

/* places the game is usually in */
#define MAX_FOUND 16
static int add_found(char found[][1024], int n, const char* folder) {
    if (n >= MAX_FOUND || !game_folder(folder)) return n;
    for (int i = 0; i < n; i++)
        if (!_stricmp(found[i], folder)) return n;
    snprintf(found[n], 1024, "%s", folder);
    return n + 1;
}
static int find_folders(char found[][1024]) {
    int n = 0;
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(NULL, self, MAX_PATH * 4);
    char* me = narrow(self);
    /* the program's own folder and the ones above it (it may sit in the game folder or a subfolder) */
    for (int up = 0; up < 4; up++) {
        char* cut = strrchr(me, '\\');
        if (!cut) break;
        *cut = 0;
        n = add_found(found, n, me);
    }
    free(me);
    /* Desktop / Documents / Downloads folders named like the game's */
    static const KNOWNFOLDERID* roots[] = {&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads, &FOLDERID_Profile};
    static const char* names[] = {"SonicRiders-PC", "Sonic Riders", "SonicRiders", "Riders Rebuilt", "RidersRebuilt",
                                  "SonicRiders-PC-Setup"};
    for (size_t r = 0; r < sizeof roots / sizeof roots[0]; r++) {
        PWSTR w = NULL;
        if (SHGetKnownFolderPath(roots[r], 0, NULL, &w) != S_OK) continue;
        char* base = narrow(w);
        CoTaskMemFree(w);
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
            char p[1024];
            snprintf(p, sizeof p, "%s\\%s", base, names[k]);
            n = add_found(found, n, p);
        }
        free(base);
    }
    /* Switch SD cards in a card reader (or over USB) */
    DWORD drives = GetLogicalDrives();
    for (int d = 2; d < 26; d++) {
        if (!(drives & (1u << d))) continue;
        char root[4] = {(char)('A' + d), ':', '\\', 0};
        UINT type = GetDriveTypeA(root);
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED) continue;
        char p[64];
        snprintf(p, sizeof p, "%c:\\switch\\sonicriders", 'A' + d);
        n = add_found(found, n, p);
        snprintf(p, sizeof p, "%c:\\switch\\sonicriders-switch2", 'A' + d);
        n = add_found(found, n, p);
    }
    return n;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show) {
    (void)inst; (void)prev; (void)cmd; (void)show;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char* save_path = argc > 1 ? narrow(argv[1]) : NULL;
    char* target = argc > 2 ? narrow(argv[2]) : NULL;
    if (!save_path) {
        say("This puts a Sonic Riders save you downloaded (for example a 100% save) into Riders Rebuilt.\n\n"
            "Close the game first. Next, pick the save file (.gci).", MB_ICONINFORMATION);
        save_path = pick_save();
        if (!save_path) return 0;
    }
    static Saves s;
    if (!load_save(save_path, &s)) { say(g_msg, MB_ICONERROR); return 1; }

    char card[1100];
    if (target) {
        size_t tl = strlen(target);
        if (tl > 4 && !_stricmp(target + tl - 4, ".raw")) snprintf(card, sizeof card, "%s", target);
        else card_path_of(target, card, sizeof card);
    } else {
        char found[MAX_FOUND][1024];
        int n = find_folders(found), chosen = -1;
        for (int i = 0; i < n && chosen < 0; i++) {
            char q[1400];
            snprintf(q, sizeof q, "Found Riders Rebuilt here:\n\n%s\n\nPut the save into this game?%s", found[i],
                     i + 1 < n ? "\n\n(No = look at the next place I found)" : "\n\n(No = pick the folder yourself)");
            int r = ask(q);
            if (r == IDCANCEL) return 0;
            if (r == IDYES) chosen = i;
        }
        if (chosen >= 0) card_path_of(found[chosen], card, sizeof card);
        else {
            if (!n) say("I could not find Riders Rebuilt by myself. Next, pick the game's folder.\n\n"
                        "PC: the folder you installed the game in.\n"
                        "Switch: put the SD card in the PC and pick its switch\\sonicriders folder.", MB_ICONINFORMATION);
            for (;;) {
                char* f = pick_folder();
                if (!f) return 0;
                if (game_folder(f)) { card_path_of(f, card, sizeof card); free(f); break; }
                char q[1400];
                snprintf(q, sizeof q, "This doesn't look like a Riders Rebuilt folder:\n\n%s\n\n"
                         "Use it anyway? (No = pick another folder)", f);
                int r = ask(q);
                if (r == IDCANCEL) { free(f); return 0; }
                if (r == IDYES) { card_path_of(f, card, sizeof card); free(f); break; }
                free(f);
            }
        }
    }

    char backup[1200];
    if (!import_into(&s, card, backup, sizeof backup)) { say(g_msg, MB_ICONERROR); return 1; }
    char titles[400], done[3000];
    save_titles(&s, titles, sizeof titles);
    snprintf(done, sizeof done, "Done! Put into your game's memory card:\n%s\n%s\n\n%s%s%s\nStart the game and play as usual.", titles, card,
             backup[0] ? "Your old memory card is kept here, in case you want it back:\n" : "", backup,
             backup[0] ? "\n" : "");
    say(done, MB_ICONINFORMATION);
    return 0;
}
#else
int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <save .gci/.gcs/.raw> <game folder or card_a.raw>\n", argv[0]);
        return 2;
    }
    static Saves s;
    if (!load_save(argv[1], &s)) { fprintf(stderr, "%s\n", g_msg); return 1; }
    char card[1100], backup[1200];
    size_t tl = strlen(argv[2]);
    if (tl > 4 && !strcmp(argv[2] + tl - 4, ".raw")) snprintf(card, sizeof card, "%s", argv[2]);
    else card_path_of(argv[2], card, sizeof card);
    if (!import_into(&s, card, backup, sizeof backup)) { fprintf(stderr, "%s\n", g_msg); return 1; }
    char titles[400];
    save_titles(&s, titles, sizeof titles);
    printf("%simported into %s%s%s\n", titles, card, backup[0] ? ", old card kept as " : "", backup);
    return 0;
}
#endif
