/* The typed address of Local Network Play. Include after the platform's socket headers (inet_pton). */
#pragma once
#include <stdint.h>
#include <string.h>
#include "lan_lobby.h"

/* splits "name[:port]"; 1 = a number address (in *ip, network order), 2 = a name to look up, 0 = not an address */
static int lan_parse_address(const char* text,char name[LAN_ADDRESS],int* port,uint32_t* ip) {
    size_t n=strcspn(text,":");
    if (!n || n>63) return 0;
    memcpy(name,text,n); name[n]=0; *port=7778;
    if (text[n]==':') {
        const char* d=text+n+1; int p=0, k=0;
        for (;d[k]>='0' && d[k]<='9' && k<6;k++) p=p*10+d[k]-'0';
        if (!k || d[k] || p<1 || p>65535) return 0;
        *port=p;
    }
    struct in_addr a;
    if (inet_pton(AF_INET,name,&a)==1) { *ip=a.s_addr; return 1; }
    /* labels of letters, digits and '-'; the last one has a letter, or it is a mistyped number address */
    size_t label=0; int letter=0;
    for (size_t i=0;i<n;i++) {
        char c=name[i];
        int alpha=(c>='a' && c<='z') || (c>='A' && c<='Z');
        if (c=='.') { if (label==i || name[i-1]=='-') return 0; label=i+1; letter=0; }
        else if (alpha || (c>='0' && c<='9') || (c=='-' && i>label)) letter|=alpha;
        else return 0;
    }
    return letter && name[n-1]!='-' ? 2 : 0;
}
