/* Time Attack leaderboards: links this game to a website account and sends the run queue (time_trial.c).
 *
 * Server: https://riders-rebuilt-race-room.riders-rebuilt.workers.dev/lb/ (server/race-room/boards.js).
 * - Link: POST /lb/link/start {name, platform} -> {code, secret}; the player types the code on the website's
 *   leaderboards page; POST /lb/link/poll {secret} every few seconds -> {pending} or {token, username}. The token
 *   is kept in <saves>/lb_token.txt (the server keeps only its hash); "Unlink" deletes the file.
 * - Upload: POST /lb/runs with "Authorization: Bearer <token>" and the run record. Any answer from the server that
 *   is not "try again" (2xx, 4xx except 401/408/429) moves the file to runs/sent/ with the answer beside it, so a run
 *   is never sent twice by mistake (the server also stores a run id once). Network trouble: tried again later.
 * Everything runs on its own thread; the game thread only reads the status strings.
 * HTTPS: WinHTTP on Windows, the system's curl on Linux. Other platforms: not yet (run_upload_supported() = 0). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#include "runtime.h"
#include "settings.h"

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__) && !defined(__SWITCH__) && !defined(__SWITCH2__))
#define LB_SUPPORTED 1
#endif

#ifndef LB_SUPPORTED
int run_upload_supported(void) { return 0; }
void run_upload_start(const char* dir) { (void)dir; }
void run_upload_kick(void) {}
void run_upload_link(void) {}
void run_upload_unlink(void) {}
int run_upload_status(char* linked, size_t nl, char* code, size_t nc, char* msg, size_t nm, int* waiting) {
    if (linked && nl) linked[0] = 0;
    if (code && nc) code[0] = 0;
    if (msg && nm) msg[0] = 0;
    if (waiting) *waiting = 0;
    return 0;
}
#else

#include <SDL.h>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <direct.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#define LB_HOST "riders-rebuilt-race-room.riders-rebuilt.workers.dev"

static char g_dir[256];
static SDL_mutex* g_lock;
static SDL_sem* g_wake;
static char g_user[64], g_code[16], g_msg[200];
static volatile int g_link_wanted, g_linking;
static int g_queue_count;

int run_upload_supported(void) { return 1; }

static void set_msg(const char* m) {
    SDL_LockMutex(g_lock);
    snprintf(g_msg, sizeof g_msg, "%s", m);
    SDL_UnlockMutex(g_lock);
    rt_log("[lb] %s", m);
}

/* POST https://LB_HOST<path>; returns the HTTP status (0 = no answer) and the body in *out (malloc'd). */
/* SR_LB_URL=http://127.0.0.1:8787 (testing): server/race-room/dev_server.mjs instead of the website */
static const char* base_url(void) {
    const char* e = getenv("SR_LB_URL");
    return e && *e ? e : "https://" LB_HOST;
}

static int lb_post(const char* path, const char* body, const char* token, char** out) {
    *out = NULL;
    int status = 0;
#ifdef _WIN32
    wchar_t wpath[256], whost[128];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 256);
    const char* url = base_url();
    int secure = strncmp(url, "http://", 7) != 0;
    const char* h = strstr(url, "://");
    h = h ? h + 3 : url;
    char host[128];
    snprintf(host, sizeof host, "%.*s", (int)strcspn(h, ":/"), h);
    const char* colon = strchr(h, ':');
    INTERNET_PORT port = colon ? (INTERNET_PORT)atoi(colon + 1) : secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    MultiByteToWideChar(CP_UTF8, 0, host, -1, whost, 128);
    HINTERNET s = WinHttpOpen(L"riders-rebuilt-leaderboards", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return 0;
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 15000);
    HINTERNET c = WinHttpConnect(s, whost, port, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"POST", wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         secure ? WINHTTP_FLAG_SECURE : 0) : NULL;
    char hdr[256];
    snprintf(hdr, sizeof hdr, "Content-Type: application/json\r\n%s%s%s", token ? "Authorization: Bearer " : "",
             token ? token : "", token ? "\r\n" : "");
    wchar_t whdr[256];
    MultiByteToWideChar(CP_UTF8, 0, hdr, -1, whdr, 256);
    DWORD len = (DWORD)strlen(body);
    if (r && WinHttpSendRequest(r, whdr, (DWORD)-1L, (LPVOID)body, len, len, 0) && WinHttpReceiveResponse(r, NULL)) {
        DWORD code = 0, size = sizeof code;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                            &size, WINHTTP_NO_HEADER_INDEX);
        status = (int)code;
        size_t cap = 16384, used = 0;
        char* buf = malloc(cap + 1);
        DWORD got = 0;
        while (buf && used < cap && WinHttpReadData(r, buf + used, (DWORD)(cap - used), &got) && got) used += got;
        if (buf) { buf[used] = 0; *out = buf; }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
#else
    /* curl reads the body and the headers from files: the token never appears in the process list */
    char bf[300], hf[300], cmd[1200];
    snprintf(bf, sizeof bf, "%s/runs/.post-body", g_dir);
    snprintf(hf, sizeof hf, "%s/runs/.post-headers", g_dir);
    FILE* f = fopen(bf, "wb");
    if (!f) return 0;
    fputs(body, f);
    fclose(f);
    f = fopen(hf, "wb");
    if (!f) return 0;
    fprintf(f, "Content-Type: application/json\n");
    if (token) fprintf(f, "Authorization: Bearer %s\n", token);
    fclose(f);
    snprintf(cmd, sizeof cmd, "curl -s -m 20 -X POST -H @'%s' --data-binary @'%s' -w '\\n%%{http_code}' '%s%s'",
             hf, bf, base_url(), path);
    FILE* p = popen(cmd, "r");
    if (p) {
        size_t cap = 16384, used = 0;
        char* buf = malloc(cap + 1);
        size_t got;
        while (buf && used < cap && (got = fread(buf + used, 1, cap - used, p)) > 0) used += got;
        pclose(p);
        if (buf) {
            buf[used] = 0;
            char* nl = strrchr(buf, '\n');
            if (nl) { status = atoi(nl + 1); *nl = 0; }
            *out = buf;
        }
    }
    remove(bf);
    remove(hf);
#endif
    return status;
}

/* a string field of a small JSON answer, unescaped only for \" and \\ */
static int json_str(const char* json, const char* key, char* out, size_t n) {
    char k[64];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char* p = json ? strstr(json, k) : NULL;
    if (!p) return 0;
    p = strchr(p + strlen(k), ':');
    if (!p) return 0;
    while (*++p == ' ') {}
    if (*p != '"') return 0;
    size_t i = 0;
    for (p++; *p && *p != '"' && i + 1 < n; p++) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p;
    }
    out[i] = 0;
    return 1;
}
static int json_num(const char* json, const char* key, int* v) {
    char k[64];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char* p = json ? strstr(json, k) : NULL;
    if (!p || !(p = strchr(p + strlen(k), ':'))) return 0;
    if (p[1] == 'n') return 0;  /* null */
    *v = atoi(p + 1);
    return 1;
}

static void token_path(char* p, size_t n) { snprintf(p, n, "%s/lb_token.txt", g_dir); }

static int read_token(char* tok, size_t n, char* user, size_t un) {
    char p[300];
    token_path(p, sizeof p);
    FILE* f = fopen(p, "rb");
    if (!f) return 0;
    char line[200] = "";
    tok[0] = 0;
    if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; snprintf(tok, n, "%s", line); }
    if (user && fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; snprintf(user, un, "%s", line); }
    fclose(f);
    return tok[0] != 0;
}

static const char* plat(void) {
#ifdef _WIN32
    return "windows";
#else
    return "linux";
#endif
}

static void do_link(void) {
    char body[200], *ans = NULL, secret[100] = "", code[16] = "", name[40];
    snprintf(name, sizeof name, "%s", g_settings.online_name[0] ? g_settings.online_name : "My game");
    for (char* c = name; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = ' ';
    snprintf(body, sizeof body, "{\"name\":\"%s's %s game\",\"platform\":\"%s\"}", name,
#ifdef _WIN32
             "Windows",
#else
             "Linux",
#endif
             plat());
    int st = lb_post("/lb/link/start", body, NULL, &ans);
    if (st != 200 || !json_str(ans, "code", code, sizeof code) || !json_str(ans, "secret", secret, sizeof secret)) {
        char err[150] = "";
        if (!json_str(ans, "error", err, sizeof err)) snprintf(err, sizeof err, "No answer from the website. Check the internet connection.");
        set_msg(err);
        free(ans);
        return;
    }
    free(ans);
    SDL_LockMutex(g_lock);
    snprintf(g_code, sizeof g_code, "%s", code);
    SDL_UnlockMutex(g_lock);
    rt_log("[lb] link code %s (10 minutes)", code);
    set_msg("Type this code on the website's Leaderboards page (signed in). It works for 10 minutes.");
    snprintf(body, sizeof body, "{\"secret\":\"%s\"}", secret);
    for (int i = 0; i < 150 && g_link_wanted; i++) {  /* 10 minutes */
        SDL_SemWaitTimeout(g_wake, 4000);
        if (!g_link_wanted) break;
        st = lb_post("/lb/link/poll", body, NULL, &ans);
        char tok[100] = "", user[64] = "";
        if (st == 200 && json_str(ans, "token", tok, sizeof tok)) {
            json_str(ans, "username", user, sizeof user);
            char p[300];
            token_path(p, sizeof p);
            FILE* f = fopen(p, "wb");
            if (f) { fprintf(f, "%s\n%s\n", tok, user); fclose(f); }
            SDL_LockMutex(g_lock);
            snprintf(g_user, sizeof g_user, "%s", user[0] ? user : "your account");
            g_code[0] = 0;
            SDL_UnlockMutex(g_lock);
            free(ans);
            set_msg("Linked. Finished Time Attack runs upload by themselves.");
            g_link_wanted = 0;
            return;
        }
        if (st == 404 || st == 400) { free(ans); break; }
        free(ans);
    }
    SDL_LockMutex(g_lock);
    g_code[0] = 0;
    SDL_UnlockMutex(g_lock);
    if (g_link_wanted) set_msg("The code ran out. Press Link again for a new one.");
    g_link_wanted = 0;
}

static void track_name(int id, char* out, size_t n) {
    static const char* const k[17] = {"", "Metal City", "Splash Canyon", "Egg Factory", "Green Cave", "Sand Ruins",
        "Babylon Garden", "Digital Dimension", "SEGA Carnival", "Night Chase", "Red Canyon", "Ice Factory", "White Cave",
        "Dark Desert", "Sky Road", "", "SEGA Illusion"};
    snprintf(out, n, "%s", id >= 1 && id <= 16 && k[id][0] ? k[id] : "Track");
}

/* one queued run; returns 1 when it is done with (sent or refused for good), 0 to try again later, -1 not linked */
static int send_one(const char* file, const char* token) {
    char qp[400], sp[400];
    snprintf(qp, sizeof qp, "%s/runs/queue/%s", g_dir, file);
    FILE* f = fopen(qp, "rb");
    if (!f) return 1;
    char* body = malloc(300000);
    size_t n = body ? fread(body, 1, 299999, f) : 0;
    fclose(f);
    if (!body) return 0;
    body[n] = 0;
    int track = 0, frames = 0;
    json_num(body, "track", &track);
    json_num(body, "time_frames", &frames);
    char *ans = NULL;
    int st = lb_post("/lb/runs", body, token, &ans);
    free(body);
    if (st == 0 || st == 408 || st == 429 || st >= 500) { free(ans); return 0; }
    if (st == 401) {
        char err[150] = "This game is not linked any more. Link it again.";
        json_str(ans, "error", err, sizeof err);
        set_msg(err);
        free(ans);
        return -1;
    }
    char tn[32], line[200], status[32] = "", reason[150] = "", err[150] = "";
    track_name(track, tn, sizeof tn);
    unsigned s = (unsigned)frames / 60u, cs = (unsigned)frames % 60u * 100u / 60u;
    if (st >= 200 && st < 300) {
        json_str(ans, "status", status, sizeof status);
        json_str(ans, "reason", reason, sizeof reason);
        int rank = 0, pb = 0;
        int has_rank = json_num(ans, "rank", &rank);
        pb = ans && strstr(ans, "\"pb\":true") != NULL;
        if (!strcmp(status, "rejected")) snprintf(line, sizeof line, "%s %u'%02u\"%02u: not counted. %s", tn, s / 60u, s % 60u, cs, reason);
        else if (!strcmp(status, "pending_review")) snprintf(line, sizeof line, "%s %u'%02u\"%02u: uploaded. %s", tn, s / 60u, s % 60u, cs, reason);
        else if (has_rank) snprintf(line, sizeof line, "%s %u'%02u\"%02u: uploaded%s, place %d.", tn, s / 60u, s % 60u, cs,
                                    pb ? ", new personal best" : "", rank);
        else snprintf(line, sizeof line, "%s %u'%02u\"%02u: uploaded%s.", tn, s / 60u, s % 60u, cs, pb ? ", new personal best" : "");
    } else {
        if (!json_str(ans, "error", err, sizeof err)) snprintf(err, sizeof err, "error %d", st);
        snprintf(line, sizeof line, "%s %u'%02u\"%02u: the website refused it. %s", tn, s / 60u, s % 60u, cs, err);
    }
    set_msg(line);
    /* keep the run and the answer in runs/sent/ */
    snprintf(sp, sizeof sp, "%s/runs/sent/%s", g_dir, file);
    remove(sp);
    rename(qp, sp);
    snprintf(sp, sizeof sp, "%s/runs/sent/%.*s.answer.txt", g_dir, (int)(strlen(file) - 5), file);
    if ((f = fopen(sp, "wb"))) { fprintf(f, "%d\n%s\n", st, ans ? ans : ""); fclose(f); }
    free(ans);
    return 1;
}

/* the queued file names (up to 64) */
static int list_queue(char names[][64], int max) {
    char p[300];
    snprintf(p, sizeof p, "%s/runs/queue", g_dir);
    int n = 0;
#ifdef _WIN32
    char pat[320];
    snprintf(pat, sizeof pat, "%s/*.json", p);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do { if (n < max && strlen(fd.cFileName) < 64) snprintf(names[n++], 64, "%s", fd.cFileName); } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(p);
    if (!d) return 0;
    struct dirent* e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (n < max && l > 5 && l < 64 && !strcmp(e->d_name + l - 5, ".json")) snprintf(names[n++], 64, "%s", e->d_name);
    }
    closedir(d);
#endif
    return n;
}

static int upload_thread(void* arg) {
    (void)arg;
    char p[300];
    snprintf(p, sizeof p, "%s/runs/sent", g_dir);
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
    int backoff = 5;
    for (;;) {
        if (g_link_wanted) { g_linking = 1; do_link(); g_linking = 0; }
        static char names[64][64];
        int n = list_queue(names, 64);
        g_queue_count = n;
        char tok[100], user[64] = "";
        int wait = 60000;
        if (n && read_token(tok, sizeof tok, user, sizeof user)) {
            int failed = 0;
            for (int i = 0; i < n && !g_link_wanted; i++) {
                int r = send_one(names[i], tok);
                if (r < 0) { failed = 2; break; }
                if (r == 0) { failed = 1; break; }
            }
            g_queue_count = list_queue(names, 64);
            if (failed == 1) {
                set_msg("Could not reach the website. Saved runs upload later.");
                wait = backoff * 1000;
                backoff = backoff < 300 ? backoff * 2 : 600;
            } else backoff = 5;
            if (failed == 2) wait = 600000;
        }
        SDL_SemWaitTimeout(g_wake, (Uint32)wait);
    }
    return 0;
}

void run_upload_start(const char* dir) {
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    g_lock = SDL_CreateMutex();
    g_wake = SDL_CreateSemaphore(0);
    char tok[100];
    if (read_token(tok, sizeof tok, g_user, sizeof g_user) && !g_user[0]) snprintf(g_user, sizeof g_user, "your account");
    if (getenv("SR_LB_LINK")) g_link_wanted = 1;  /* testing: link at start-up (the code is in the log) */
    SDL_Thread* t = SDL_CreateThread(upload_thread, "lb-upload", NULL);
    if (t) SDL_DetachThread(t);
}

void run_upload_kick(void) { if (g_wake) SDL_SemPost(g_wake); }

void run_upload_link(void) {
    if (!g_wake || g_link_wanted) return;
    g_link_wanted = 1;
    SDL_SemPost(g_wake);
}

void run_upload_unlink(void) {
    if (!g_lock) return;
    g_link_wanted = 0;
    char p[300];
    token_path(p, sizeof p);
    remove(p);
    SDL_LockMutex(g_lock);
    g_user[0] = 0;
    g_code[0] = 0;
    SDL_UnlockMutex(g_lock);
    set_msg("Unlinked. To remove this game from your account too, use the website's Leaderboards page.");
}

/* for the menu: 1 = linked (linked = the username), code = a link code to show, msg = the last news */
int run_upload_status(char* linked, size_t nl, char* code, size_t nc, char* msg, size_t nm, int* waiting) {
    if (!g_lock) { if (nl) linked[0] = 0; if (nc) code[0] = 0; if (nm) msg[0] = 0; if (waiting) *waiting = 0; return 0; }
    SDL_LockMutex(g_lock);
    snprintf(linked, nl, "%s", g_user);
    snprintf(code, nc, "%s", g_code);
    snprintf(msg, nm, "%s", g_msg);
    SDL_UnlockMutex(g_lock);
    if (waiting) *waiting = g_queue_count + (g_link_wanted && !g_code[0] ? 0 : 0);
    return linked[0] != 0;
}
#endif

const char* run_upload_page(void) { return "https://teclilla18.github.io/sonic-riders-recomp/leaderboards.html"; }
