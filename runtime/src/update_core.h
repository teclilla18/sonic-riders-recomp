/* Update check, shared by the game (update_check.c) and the Windows launcher (launcher/launcher.cpp):
 * asks GitHub for the newest release (its tag and notes) and compares it with this build's version; the launcher
 * can also download that release's zip. One HTTPS GET to api.github.com; nothing is sent beyond the request.
 * Implemented on Windows (WinHTTP); elsewhere the fetch fails. Header-only so that the C runtime and the C++
 * launcher share it without another build step. */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UPDATE_REPO "teclilla18/sonic-riders-recomp"
#define UPDATE_PAGE "https://github.com/" UPDATE_REPO "/releases/latest"

/* build\update\tried.txt: the version last tried by itself, when (seconds; 0 = for good, its build failed), and how often it was started
 * without an end (1, 2, 3: the PC was switched off meanwhile), or x: the download failed. 1: not again by itself now. x or three starts: again a
 * day later; without this a game whose downloads are blocked would show the update screen at every start. */
static int update_tried(const char* text, const char* tag, long long now) {
    size_t n = strcspn(text, "\r\n");
    long long at = 0;
    char how[8] = "x";
    if (!n || n != strlen(tag) || strncmp(text, tag, n)) return 0;
    sscanf(text + n, "%lld %7s", &at, how);
    if (at == 0) return 1;
    return (how[0] == 'x' || atoi(how) >= 3) && now >= at && now - at < 24 * 3600;
}
static int update_tried_for_good(const char* text, const char* tag) {  /* its build failed */
    size_t n = strcspn(text, "\r\n");
    if (!n || n != strlen(tag) || strncmp(text, tag, n)) return 0;
    while (text[n] == '\r' || text[n] == '\n') n++;
    return text[n] == '0' && atoll(text + n) == 0;
}

/* "v0.7.0", "v0.7.0-11-gabc (dirty)", "0.7" -> 1 and v[0..2]; anything else (a dev build without a tag) -> 0 */
static int update_parse_version(const char* s, int v[3]) {
    v[0] = v[1] = v[2] = 0;
    if (!s) return 0;
    while (*s == ' ') s++;
    if (*s == 'v' || *s == 'V') s++;
    if (*s < '0' || *s > '9') return 0;
    for (int i = 0; i < 3; i++) {
        char* end;
        v[i] = (int)strtol(s, &end, 10);
        if (end == s) return i > 0;
        s = end;
        if (*s != '.') return 1;
        s++;
    }
    return 1;
}

/* 1 when tag `latest` is a newer release than `mine` (both as update_parse_version reads them) */
/* "v0.16.7" or "v0.16.7 (af2ee8a7)": a published version. Not one built on the way to the next ("v0.16.7-12-g99a32d41", "... (dirty)"): only
 * published ones are replaced by themselves. */
/* "v0.16.11-test3": 3, the third test build on the way to v0.16.11 (docs/notes/test-channel.md); 0 for everything else */
static int update_test_number(const char* s) {
    if (!s) return 0;
    const char* t = s + strcspn(s, "- ");
    if (strncmp(t, "-test", 5) || t[5] < '1' || t[5] > '9') return 0;
    char* end;
    const long n = strtol(t + 5, &end, 10);
    return (!*end || *end == ' ') && n < 100000 ? (int)n : 0;
}
static int update_is_release(const char* s) {
    int v[3];
    if (!s || !update_parse_version(s, v)) return 0;
    if (update_test_number(s)) return !strstr(s, "dirty");  /* a test build is replaced by itself too: by the next one, or by its release */
    return !s[strcspn(s, "- ")] || (s[strcspn(s, "- ")] == ' ' && !strstr(s, "dirty"));
}

static int update_is_newer(const char* latest, const char* mine) {
    int a[3], b[3];
    if (!update_parse_version(latest, a) || !update_parse_version(mine, b)) return 0;
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] > b[i];
    const int ta = update_test_number(latest), tb = update_test_number(mine);  /* the same numbers: test 1 < test 2 < the release */
    return tb && (!ta || ta > tb);
}

/* the "tag_name" value of a GitHub release JSON object; 0 if missing */
static int update_tag_from_json(const char* json, char* tag, size_t n) {
    const char* p = strstr(json, "\"tag_name\"");
    if (!p) return 0;
    p = strchr(p + 10, '"');
    if (!p) return 0;
    p++;
    size_t k = 0;
    while (*p && *p != '"' && k + 1 < n) tag[k++] = *p++;
    tag[k] = 0;
    return *p == '"' && k > 0;
}

/* the value of a JSON string field after `from` (first match), unescaped (\n \" \\ \/ \t, \uXXXX as UTF-8);
 * malloc'd, or NULL */
static char* update_json_string(const char* from, const char* key) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char* p = strstr(from, pat);
    if (!p) return NULL;
    p = strchr(p + strlen(pat), '"');
    if (!p) return NULL;
    p++;
    size_t cap = strlen(p) + 1, k = 0;
    char* out = (char*)malloc(cap);
    if (!out) return NULL;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            char e = *p++;
            if (e == 'n') out[k++] = '\n';
            else if (e == 't') out[k++] = ' ';
            else if (e == 'r') continue;
            else if (e == 'u' && p[0] && p[1] && p[2] && p[3]) {
                char hex[5] = {p[0], p[1], p[2], p[3], 0};
                unsigned cp = (unsigned)strtoul(hex, NULL, 16);
                p += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && p[0] == '\\' && p[1] == 'u' && p[2] && p[3] && p[4] && p[5]) {
                    char lo[5] = {p[2], p[3], p[4], p[5], 0};  /* a surrogate pair: emoji */
                    unsigned l = (unsigned)strtoul(lo, NULL, 16);
                    if (l >= 0xDC00 && l < 0xE000) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (l - 0xDC00);
                        p += 6;
                    }
                }
                if (cp >= 0x10000) {
                    out[k++] = (char)(0xF0 | (cp >> 18));
                    out[k++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                    out[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[k++] = (char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x80) out[k++] = (char)cp;
                else if (cp < 0x800) {
                    out[k++] = (char)(0xC0 | (cp >> 6));
                    out[k++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    out[k++] = (char)(0xE0 | (cp >> 12));
                    out[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    out[k++] = (char)(0x80 | (cp & 0x3F));
                }
            } else out[k++] = e;
        } else out[k++] = *p++;
    }
    out[k] = 0;
    return out;
}

/* the code point of the UTF-8 sequence at s and its length in *n (1 for a stray byte) */
static unsigned update_utf8(const char* s, int* n) {
    const unsigned char* u = (const unsigned char*)s;
    if (u[0] < 0x80) { *n = 1; return u[0]; }
    if ((u[0] & 0xE0) == 0xC0 && (u[1] & 0xC0) == 0x80) { *n = 2; return ((u[0] & 31u) << 6) | (u[1] & 63u); }
    if ((u[0] & 0xF0) == 0xE0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) {
        *n = 3;
        return ((u[0] & 15u) << 12) | ((u[1] & 63u) << 6) | (u[2] & 63u);
    }
    if ((u[0] & 0xF8) == 0xF0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80 && (u[3] & 0xC0) == 0x80) {
        *n = 4;
        return ((u[0] & 7u) << 18) | ((u[1] & 63u) << 12) | ((u[2] & 63u) << 6) | (u[3] & 63u);
    }
    *n = 1;
    return u[0];
}
/* invisible emoji helpers no font draws on its own (they would show as "?"): variation selectors, zero-width
 * joiner, skin tones, keycap */
static int update_is_emoji_joiner(unsigned cp) {
    return (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0x200D || cp == 0x20E3 || (cp >= 0x1F3FB && cp <= 0x1F3FF);
}
/* pictographs (emoji): the game's menu font has none */
static int update_is_emoji(unsigned cp) {
    return cp >= 0x1F000 || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0x2B00 && cp <= 0x2BFF) ||
           update_is_emoji_joiner(cp);
}

/* release notes (GitHub markdown) as plain text for the game's menu, in place: no ** or backticks,
 * [text](url) -> text, no pictures (![alt](url), <img>) or other HTML tags, no "#" heading marks, no emoji */
static void update_plain_text(char* s) {
    char* w = s;
    int line_start = 1;
    for (char* r = s; *r;) {
        if (line_start) {  /* "### Heading" -> "Heading", "> quote" -> "quote" */
            line_start = 0;
            char* q = r;
            while (*q == '#') q++;
            if (q > r && *q == ' ') r = q + 1;
            else if (r[0] == '>' && r[1] == ' ') r += 2;
            while (*r == ' ' && (r[1] == ' ' || (unsigned char)r[1] >= 0xE0)) r++;
            continue;
        }
        if (*r == '\n') { *w++ = *r++; line_start = 1; continue; }
        if (r[0] == '*' && r[1] == '*') { r += 2; continue; }
        if (*r == '`') { r++; continue; }
        if (*r == '*' && ((r[1] && r[1] != ' ') || (w > s && w[-1] != ' '))) { r++; continue; }  /* *italic* */
        if (r[0] == '!' && r[1] == '[') {  /* a picture: dropped */
            char* close = strchr(r, ']');
            if (close && close[1] == '(' && strchr(close, ')')) { r = strchr(close, ')') + 1; continue; }
        }
        if (*r == '<' && (r[1] == '/' || (r[1] >= 'a' && r[1] <= 'z'))) {  /* an HTML tag: dropped */
            char* close = strchr(r, '>');
            char* nl = strchr(r, '\n');
            if (close && (!nl || close < nl)) { r = close + 1; continue; }
        }
        if (*r == '[') {  /* [text](url) */
            char* close = strchr(r, ']');
            if (close && close[1] == '(' && strchr(close, ')')) {
                size_t n = (size_t)(close - r - 1);
                memmove(w, r + 1, n);
                w += n;
                r = strchr(close, ')') + 1;
                continue;
            }
        }
        if ((unsigned char)*r >= 0xE0) {  /* an emoji (and the space after it): dropped */
            int n;
            unsigned cp = update_utf8(r, &n);
            if (update_is_emoji(cp)) {
                r += n;
                if (*r == ' ' && (w == s || w[-1] == ' ' || w[-1] == '\n')) r++;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = 0;
}

/* ---- the test channel (docs/notes/test-channel.md): a game with a key file beside it (testchannel.txt: the key, then optionally
 * <server>:<port>) also asks the project's server for test builds. The folder's name there comes from the key, and latest.json counts only with
 * latest.sig = HMAC-SHA256(key, latest.json): the connection is plain HTTP, so nothing else on it is believed. The zip is checked against the
 * SHA-256 that signed file names. ---- */
#define UPDATE_TEST_FILE "testchannel.txt"
#define UPDATE_TEST_SERVER "129.158.207.246:8080"  /* the relay's status port (relay.c holds the same machine) */
typedef struct { unsigned h[8]; unsigned char buf[64]; unsigned long long len; } UpdateSha;
static void update_sha_block(UpdateSha* c, const unsigned char* p) {
    static const unsigned K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    unsigned w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (unsigned)p[i * 4] << 24 | (unsigned)p[i * 4 + 1] << 16 | (unsigned)p[i * 4 + 2] << 8 | p[i * 4 + 3];
#define UPDATE_ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (UPDATE_ROR(w[i - 15], 7) ^ UPDATE_ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
               (UPDATE_ROR(w[i - 2], 17) ^ UPDATE_ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(a, c->h, sizeof a);
    for (int i = 0; i < 64; i++) {
        const unsigned t1 = a[7] + (UPDATE_ROR(a[4], 6) ^ UPDATE_ROR(a[4], 11) ^ UPDATE_ROR(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
        const unsigned t2 = (UPDATE_ROR(a[0], 2) ^ UPDATE_ROR(a[0], 13) ^ UPDATE_ROR(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        memmove(a + 1, a, 7 * sizeof a[0]);
        a[4] += t1;
        a[0] = t1 + t2;
    }
#undef UPDATE_ROR
    for (int i = 0; i < 8; i++) c->h[i] += a[i];
}
static void update_sha_init(UpdateSha* c) {
    static const unsigned H[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(c->h, H, sizeof H);
    c->len = 0;
}
static void update_sha_add(UpdateSha* c, const void* data, size_t n) {
    const unsigned char* p = (const unsigned char*)data;
    for (; n; n--, p++) {
        c->buf[c->len++ % 64] = *p;
        if (c->len % 64 == 0) update_sha_block(c, c->buf);
    }
}
static void update_sha_end(UpdateSha* c, unsigned char out[32]) {
    const unsigned long long bits = c->len * 8;
    unsigned char pad = 0x80, zero = 0, be[8];
    update_sha_add(c, &pad, 1);
    while (c->len % 64 != 56) update_sha_add(c, &zero, 1);
    for (int i = 0; i < 8; i++) be[i] = (unsigned char)(bits >> (56 - 8 * i));
    update_sha_add(c, be, 8);
    for (int i = 0; i < 32; i++) out[i] = (unsigned char)(c->h[i / 4] >> (24 - 8 * (i % 4)));
}
static void update_hex(const unsigned char* in, int n, char* out) {
    for (int i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02x", in[i]);
}
/* HMAC-SHA256(key, data) as 64 hex digits */
static void update_hmac_hex(const char* key, const void* data, size_t n, char out[65]) {
    unsigned char k[64] = {0}, pad[64], h[32];
    UpdateSha c;
    const size_t kl = strlen(key);
    if (kl > 64) { update_sha_init(&c); update_sha_add(&c, key, kl); update_sha_end(&c, k); }
    else memcpy(k, key, kl);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    update_sha_init(&c); update_sha_add(&c, pad, 64); update_sha_add(&c, data, n); update_sha_end(&c, h);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    update_sha_init(&c); update_sha_add(&c, pad, 64); update_sha_add(&c, h, 32); update_sha_end(&c, h);
    update_hex(h, 32, out);
}
/* the folder's name on the server: the first 32 hex digits of SHA-256("riders-test-channel:" + key) */
static void update_test_folder(const char* key, char out[33]) {
    unsigned char h[32];
    char hex[65];
    UpdateSha c;
    update_sha_init(&c); update_sha_add(&c, "riders-test-channel:", 20); update_sha_add(&c, key, strlen(key)); update_sha_end(&c, h);
    update_hex(h, 32, hex);
    memcpy(out, hex, 32);
    out[32] = 0;
}
/* the key file's text -> key and server; 0 when it holds no usable key (16 to 100 characters, no spaces) */
static int update_test_parse(const char* text, char key[128], char server[128]) {
    size_t n = strcspn(text, "\r\n \t");
    if (n < 16 || n > 100) return 0;
    memcpy(key, text, n);
    key[n] = 0;
    text += n;
    text += strspn(text, "\r\n \t");
    n = strcspn(text, "\r\n \t");
    if (n && n < 100 && memchr(text, ':', n)) { memcpy(server, text, n); server[n] = 0; }
    else strcpy(server, UPDATE_TEST_SERVER);
    return 1;
}

/* the newest release on GitHub: its tag, its notes (plain text, malloc'd) and the download address of one asset */
typedef struct {
    char tag[32];
    char* notes;
    char zip_url[512];
    char zip_sha256[65];  /* GitHub's own checksum of that zip (hex), "" if it gives none */
} UpdateInfo;

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>

/* GET https://host/path (port 0) or http://host:port/path into a malloc'd, 0-terminated buffer (up to `cap` bytes); 0 on success */
static int update_get(const wchar_t* host, int port, const wchar_t* path, char** body, size_t cap) {
    int ok = -1;
    *body = NULL;
    if (!port) {   /* SR_UPDATE_TESTDIR=<folder> (tests): its latest.json stands for GitHub's answer, its zips for the downloads */
        const wchar_t* dir = _wgetenv(L"SR_UPDATE_TESTDIR");
        if (dir && *dir) {
            wchar_t file[MAX_PATH];
            _snwprintf(file, MAX_PATH, L"%ls\\latest.json", dir);
            FILE* f = _wfopen(file, L"rb");
            char* buf = f ? (char*)malloc(cap + 1) : NULL;
            if (buf) { buf[fread(buf, 1, cap, f)] = 0; *body = buf; ok = 0; }
            if (f) fclose(f);
            _snwprintf(file, MAX_PATH, L"%ls\\slow", dir);  /* a file named slow: the answer takes 20 s */
            if (GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) Sleep(20000);
            return ok;
        }
    }
    HINTERNET s = WinHttpOpen(L"sonic-riders-recomp-update-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return -1;
    WinHttpSetTimeouts(s, 5000, 5000, 5000, 5000);
    HINTERNET c = WinHttpConnect(s, host, port ? (INTERNET_PORT)port : INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         port ? 0 : WINHTTP_FLAG_SECURE)
                    : NULL;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0,
                                0, 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &len, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            size_t used = 0;
            char* buf = (char*)malloc(cap + 1);
            DWORD got = 0;
            while (buf && used < cap && WinHttpReadData(r, buf + used, (DWORD)(cap - used), &got) && got) used += got;
            if (buf) {
                buf[used] = 0;
                *body = buf;
                ok = 0;
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}
static int update_https_get(const wchar_t* host, const wchar_t* path, char** body, size_t cap) { return update_get(host, 0, path, body, cap); }

/* the key file; 0 when there is none (nearly everybody) */
static int update_test_channel(char key[128], char server[128]) {
    wchar_t file[MAX_PATH];
    char text[400] = "";
    const wchar_t* tdir = _wgetenv(L"SR_UPDATE_TESTDIR");
    if (tdir && *tdir) return 0;  /* tests of the release path */
    DWORD n = GetModuleFileNameW(NULL, file, MAX_PATH);
    while (n && file[n - 1] != L'\\' && file[n - 1] != L'/') n--;
    if (n + sizeof UPDATE_TEST_FILE >= MAX_PATH) return 0;
    MultiByteToWideChar(CP_UTF8, 0, UPDATE_TEST_FILE, -1, file + n, (int)(MAX_PATH - n));
    FILE* f = _wfopen(L"" UPDATE_TEST_FILE, L"rb");  /* the game's folder (where the launcher lies), else beside this program */
    if (!f) f = _wfopen(file, L"rb");
    if (!f) return 0;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    return update_test_parse(text, key, server);
}
/* the test channel's latest.json, malloc'd, only when its signature is right; NULL otherwise */
static char* update_test_json(void) {
    char key[128], server[128], folder[33], sig[65];
    if (!update_test_channel(key, server)) return NULL;
    update_test_folder(key, folder);
    char* colon = strrchr(server, ':');
    const int port = colon ? atoi(colon + 1) : 0;
    if (port <= 0 || port > 65535) return NULL;
    *colon = 0;
    wchar_t host[128], path[96];
    MultiByteToWideChar(CP_UTF8, 0, server, -1, host, 128);
    char *json = NULL, *got = NULL;
    _snwprintf(path, 96, L"/t/%hs/latest.json", folder);
    if (update_get(host, port, path, &json, 1 << 20)) return NULL;
    _snwprintf(path, 96, L"/t/%hs/latest.sig", folder);
    if (update_get(host, port, path, &got, 200)) { free(json); return NULL; }
    update_hmac_hex(key, json, strlen(json), sig);
    unsigned diff = strlen(got) < 64;
    for (int i = 0; i < 64 && !diff; i++) diff |= (unsigned)(got[i] ^ sig[i]);
    free(got);
    if (diff) { free(json); return NULL; }
    return json;
}

/* blocking (seconds at most); call from a helper thread. asset_fmt: the wanted asset's name with %s for the tag
 * (e.g. "SonicRiders-PC-Setup-%s.zip"), or NULL. 0 on success; free info->notes after */
static int update_read_release(const char* json, UpdateInfo* info, const char* asset_fmt, int markdown) {
    memset(info, 0, sizeof *info);
    int ok = update_tag_from_json(json, info->tag, sizeof info->tag) ? 0 : -1;
    if (ok == 0) {
        info->notes = update_json_string(json, "body");
        if (info->notes && !markdown) update_plain_text(info->notes);
        if (asset_fmt) {
            char name[128], pat[160];
            snprintf(name, sizeof name, asset_fmt, info->tag);
            snprintf(pat, sizeof pat, "\"name\":\"%s\"", name);  /* the asset object, then its download address */
            const char* a = strstr(json, pat);
            char* url = a ? update_json_string(a, "browser_download_url") : NULL;
            if (url && strlen(url) < sizeof info->zip_url) strcpy(info->zip_url, url);
            free(url);
            const char *dg = a ? strstr(a, "\"digest\"") : NULL, *end = a ? strstr(a, "\"browser_download_url\"") : NULL;
            if (dg && end && dg < end) {  /* this asset's, not a later one's */
                char* d = update_json_string(dg, "digest");
                if (d && !strncmp(d, "sha256:", 7) && strlen(d) == 71) strcpy(info->zip_sha256, d + 7);
                free(d);
            }
        }
    }
    return ok;
}
static int update_fetch_info_ex(UpdateInfo* info, const char* asset_fmt, int markdown) {
    char* json;
    int ok = -1;
    memset(info, 0, sizeof *info);
    if (!update_https_get(L"api.github.com", L"/repos/teclilla18/sonic-riders-recomp/releases/latest", &json, 1 << 20)) {
        ok = update_read_release(json, info, asset_fmt, markdown);
        free(json);
    }
    json = update_test_json();  /* a tester's game: the test build, when it is the newer one (or GitHub did not answer) */
    if (json) {
        UpdateInfo test;
        if (update_read_release(json, &test, asset_fmt, markdown) == 0 && update_test_number(test.tag) &&
            (ok || update_is_newer(test.tag, info->tag))) {
            if (ok == 0) free(info->notes);
            *info = test;
            ok = 0;
        } else free(test.notes);
        free(json);
    }
    if (ok) memset(info, 0, sizeof *info);
    return ok;
}

static int update_fetch_info(UpdateInfo* info, const char* asset_fmt) { return update_fetch_info_ex(info, asset_fmt, 0); }

/* only the tag */
static int update_fetch_latest(char* tag, size_t n) {
    UpdateInfo info;
    if (update_fetch_info(&info, NULL)) return -1;
    snprintf(tag, n, "%s", info.tag);
    free(info.notes);
    return 0;
}

/* downloads an https URL (redirects followed) to `file`; *got / *total (bytes) are updated as it goes and a
 * non-zero *cancel stops it. 0 on success; the file is removed on failure */
static int update_download(const char* url, const wchar_t* file, volatile long long* got, volatile long long* total,
                           volatile int* cancel) {
    {
        const wchar_t* dir = _wgetenv(L"SR_UPDATE_TESTDIR");  /* tests: see update_https_get */
        const char* name = strrchr(url, '/');
        if (dir && *dir && name) {
            wchar_t from[MAX_PATH];
            _snwprintf(from, MAX_PATH, L"%ls\\%hs", dir, name + 1);
            FILE *in = _wfopen(from, L"rb"), *out = in ? _wfopen(file, L"wb") : NULL;
            static char part[1 << 18];
            size_t k;
            if (!in || !out) { if (in) fclose(in); return -1; }
            _fseeki64(in, 0, SEEK_END); *total = _ftelli64(in); _fseeki64(in, 0, SEEK_SET);
            _snwprintf(from, MAX_PATH, L"%ls\\slowcopy", dir);  /* a file named slowcopy: about 4 MB a second */
            const int slow = GetFileAttributesW(from) != INVALID_FILE_ATTRIBUTES;
            while (!*cancel && (k = fread(part, 1, sizeof part, in)) > 0) { fwrite(part, 1, k, out); *got += (long long)k; if (slow) Sleep(60); }
            fclose(in);
            fclose(out);
            return *cancel ? -1 : 0;
        }
    }
    wchar_t wurl[1024], host[256], path[1024];
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024);
    URL_COMPONENTS u;
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u)) return -1;
    int ok = -1;
    HINTERNET s = WinHttpOpen(L"sonic-riders-recomp-update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return -1;
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
    HINTERNET c = WinHttpConnect(s, host, u.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         u.nScheme == INTERNET_SCHEME_HTTP ? 0 : WINHTTP_FLAG_SECURE)
                    : NULL;
    if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &len, WINHTTP_NO_HEADER_INDEX);
        wchar_t cl[32];
        len = sizeof cl;
        if (WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &len,
                                WINHTTP_NO_HEADER_INDEX))
            *total = _wtoi64(cl);
        HANDLE f = status == 200 ? CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)
                                 : INVALID_HANDLE_VALUE;
        if (f != INVALID_HANDLE_VALUE) {
            char* buf = (char*)malloc(65536);  /* per call: the launcher downloads release-note pictures in parallel */
            DWORD n = 0, wr;
            ok = buf ? 0 : -1;
            *got = 0;
            for (; buf;) {
                if (*cancel || !WinHttpReadData(r, buf, 65536, &n)) { ok = -1; break; }
                if (!n) break;
                if (!WriteFile(f, buf, n, &wr, NULL) || wr != n) { ok = -1; break; }
                *got += n;
            }
            free(buf);
            if (ok == 0 && *total && *got != *total) ok = -1;  /* cut short */
            CloseHandle(f);
            if (ok) DeleteFileW(file);
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}
#else
static int update_fetch_info(UpdateInfo* info, const char* asset_fmt) {
    (void)asset_fmt;
    memset(info, 0, sizeof *info);
    return -1;
}
static int update_fetch_latest(char* tag, size_t n) {
    (void)tag;
    (void)n;
    return -1;
}
#endif
