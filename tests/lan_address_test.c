/* The typed address of Local Network Play (runtime/src/lan_address.h).
 * Build and run (Windows): clang -Iruntime/src tests/lan_address_test.c -lws2_32 -o lan_address_test */
#include <stdio.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif
#include "lan_address.h"

int main(void) {
    static const struct { const char* text; int kind, port; } t[] = {
        {"10.0.0.114", 1, 7778}, {"10.0.0.114:5000", 1, 5000}, {"localhost", 2, 7778},
        {"play.example.com", 2, 7778}, {"my-room.example.com:12345", 2, 12345}, {"PLAY.Example.Com:1", 2, 1},
        {"3com.com:65535", 2, 65535},
        {"", 0, 0}, {":7778", 0, 0}, {"10.0.0", 0, 0}, {"10.0.0.300", 0, 0}, {"1234", 0, 0}, {"example.com:", 0, 0},
        {"example.com:0", 0, 0}, {"example.com:65536", 0, 0}, {"example.com:9999999999", 0, 0}, {"example.com:12a", 0, 0},
        {"a:1:2", 0, 0}, {"a..b", 0, 0}, {".a", 0, 0}, {"a.", 0, 0}, {"-a.com", 0, 0}, {"a-.com", 0, 0}, {"a.com-", 0, 0},
        {"a b.com", 0, 0}, {"play.example.123", 0, 0},
        {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.com", 0, 0},
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        char name[LAN_ADDRESS]; int port = 0; uint32_t ip = 0;
        int kind = lan_parse_address(t[i].text, name, &port, &ip);
        if (kind != t[i].kind || (kind && port != t[i].port)) { printf("FAIL: \"%s\": %d port %d\n", t[i].text, kind, port); bad++; }
    }
    printf("%s\n", bad ? "FAILED" : "PASS");
    return bad != 0;
}
