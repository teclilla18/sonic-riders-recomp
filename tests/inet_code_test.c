/* Invite codes (inet.c): check digit, typo tolerance, older codes still read. No network is opened.
 * Build (PC, llvm-mingw): clang -Iruntime/include -Iruntime/src tests/inet_code_test.c -lws2_32 -liphlpapi -o build/inet_code_test.exe */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/src/inet.c"

void rt_log(const char* f, ...) { (void)f; }
uint64_t platform_now_ns(void) { return 0; }
void platform_sleep_ns(uint64_t ns) { (void)ns; }
int rt_atexit(void (*fn)(void)) { (void)fn; return 0; }
void rt_thread_start(int (*fn)(void*), void* arg) { (void)fn; (void)arg; }

static void roundtrip(uint32_t ip, int port, int len) {
    char code[20], pretty[40]; uint32_t got; int gp;
    inet_code_encode(ip, port, code);
    assert((int)strlen(code) == len);
    assert(!inet_code_decode(code, &got, &gp) && got == ip && gp == port);
    inet_code_pretty(code, pretty, sizeof pretty);
    assert(!inet_code_decode(pretty, &got, &gp) && got == ip && gp == port);
    /* every single wrong digit and every swap of two neighbours is caught */
    for (int i = 0; i < len; i++) {
        char bad[20]; memcpy(bad, code, sizeof bad);
        bad[i] = (char)('0' + (bad[i] - '0' + 3) % 10);
        assert(inet_code_decode(bad, &got, &gp));
        if (i + 1 < len && code[i] != code[i + 1]) {
            memcpy(bad, code, sizeof bad); char t = bad[i]; bad[i] = bad[i + 1]; bad[i + 1] = t;
            assert(inet_code_decode(bad, &got, &gp));
        }
    }
}
int main(void) {
    uint32_t ip; int port;
    roundtrip(0x08080808u, 7777, 11);   /* 8.8.8.8 */
    roundtrip(0xCB007107u, 7787, 16);   /* 203.0.113.7 */
    roundtrip(0x5DB8D822u, 51234, 16);
    /* older codes: no check digit */
    assert(!inet_code_decode("0134744072", &ip, &port) && ip == 0x08080808u && port == 7777);
    assert(!inet_code_decode("013474407207787", &ip, &port) && ip == 0x08080808u && port == 7787);
    /* typo tolerance: O for 0, l for 1, separators */
    char code[20]; inet_code_encode(0x08080808u, 7777, code);
    char loose[40]; snprintf(loose, sizeof loose, "O%c%c%c %c%c%c%c.%c%c%c", code[1], code[2], code[3], code[4], code[5],
                             code[6], code[7], code[8], code[9], code[10]);
    for (char* p = loose; *p; p++) if (*p == '1') { *p = 'l'; break; }
    assert(!inet_code_decode(loose, &ip, &port) && ip == 0x08080808u);
    assert(inet_code_decode("12345", &ip, &port));
    assert(inet_code_decode("abcdefghijk", &ip, &port));
    assert(inet_code_complete("1234-5678-901") && !inet_code_complete("1234-5678-90123"));
    char pretty[40]; inet_code_pretty("12345678901", pretty, sizeof pretty);
    assert(!strcmp(pretty, "1234-5678-901"));
    puts("inet_code_test: all passed");
    return 0;
}
