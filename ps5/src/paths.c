/*
 * Sonic Riders for the PlayStation 5 - relative paths start in the title's folder.
 *
 * A title has no working directory it can use (chdir("/app0") fails, and the console answers a relative path
 * with EINVAL; the Brawl Recompiled port found both). The runtime opens many files by their short name, as a
 * PC build does from its own folder: settings, the memory card's folder, the pipeline cache, mods. Linked with
 * --wrap for each name below but opendir (tools/link-title.sh: the ones the runtime calls), these take a relative path from
 * /app0, the title's folder
 * (/data/homebrew/<TITLE_ID>), and pass an absolute one through unchanged. stat() is shims.c's.
 *
 * SPDX-License-Identifier: MIT
 */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TITLE_DIR "/app0"

/* `path` as the console accepts it: unchanged when absolute, else under the title's folder. NULL (errno set)
 * when the result does not fit. */
const char *
ps5_title_path(const char *path, char *buffer, size_t size)
{
   if (path == NULL || path[0] == '/' || path[0] == '\0')
      return path;
   while (path[0] == '.' && path[1] == '/')
      path += 2;
   const int n = path[0] == '.' && path[1] == '\0' ? snprintf(buffer, size, "%s", TITLE_DIR)
                                                    : snprintf(buffer, size, "%s/%s", TITLE_DIR, path);
   if (n < 0 || (size_t)n >= size) {
      errno = ENAMETOOLONG;
      return NULL;
   }
   return buffer;
}

#define TITLE_PATH(name, path)                                                                                \
   char name##_buffer[PATH_MAX];                                                                              \
   const char *name = ps5_title_path(path, name##_buffer, sizeof(name##_buffer))

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
   TITLE_PATH(p, path);
   return p ? __real_fopen(p, mode) : NULL;
}



int __real_mkdir(const char *path, mode_t mode);
int __wrap_mkdir(const char *path, mode_t mode)
{
   TITLE_PATH(p, path);
   return p ? __real_mkdir(p, mode) : -1;
}



int __real_remove(const char *path);
int __wrap_remove(const char *path)
{
   TITLE_PATH(p, path);
   return p ? __real_remove(p) : -1;
}

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
   TITLE_PATH(a, from);
   TITLE_PATH(b, to);
   return a && b ? __real_rename(a, b) : -1;
}

/* Not a --wrap: the build kit binds opendir to the platform layer's ps5_opendir (--defsym), and with both the wrap
 * was passed over without a word: a relative folder was never found, so gear/ and characters/ stayed empty on every
 * PS5 (2026-12-27). The link binds opendir to this one instead (tools/link_title.py, link-title.sh). */
DIR *ps5_opendir(const char *path);
DIR *ps5_title_opendir(const char *path)
{
   TITLE_PATH(p, path);
   return p ? ps5_opendir(p) : NULL;
}


