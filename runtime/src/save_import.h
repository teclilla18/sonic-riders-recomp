/* Import save: the memory card logic (save_import.c), used by the game at start (saves/import), the PC launcher's
 * Import save button and the command-line test build (-DSAVE_IMPORT_CLI). Paths are UTF-8. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t entry[0x40];  /* the directory entry as it is on a card */
    uint8_t* data;        /* blocks * 0x2000 bytes */
    unsigned blocks;
} Save;

#define MAX_FILES 8  /* the game makes two: SONICRIDERS_GAMEDATA_01 and SONICRIDERS_GHOSTDATA_01 */
typedef struct {
    Save f[MAX_FILES];
    int n;
} Saves;

#define SI_MAX_FOUND 16

extern char save_import_msg[2048];  /* the plain-language reason when a call returns 0 */

int load_save(const char* path, Saves* all);                                     /* .gci / .gcs / card .raw */
void card_path_of(const char* folder, char* out, size_t n);                      /* <folder>/saves/card_a.raw */
int game_folder(const char* folder);                                             /* looks like a game folder? */
int import_into(const Saves* s, const char* card_path, char* backup, size_t bn); /* backup: "" if new card */
void save_titles(const Saves* all, char* out, size_t n);                         /* "- game data ...\n" lines */
int save_import_boot(const char* card_path);  /* saves/import -> the card; returns how many were imported */
const char* save_import_result(void);         /* what the last start imported, NULL if nothing */
#if defined(_WIN32) && defined(SAVE_IMPORT_FIND)
int find_folders(char found[][1024]);                                            /* up to SI_MAX_FOUND */
#endif

#ifdef __cplusplus
}
#endif
