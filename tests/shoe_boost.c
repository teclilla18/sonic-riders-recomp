/* cc -std=c11 -Iruntime/src tests/shoe_boost.c -lm
 * Optional: run from a directory containing the private bank with an output PCM path. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game_addrs.h"
#define RATE 32000
#define FADE_IN (1.f/(.012f*RATE))
#define FADE_OUT (1.f/(.18f*RATE))
#define FADE_TAIL (1.f/(.06f*RATE))
#define R_FLAGS 0xA28u
#define F_BOOST 0x400u
#define STEP_COUNTER 1u
#define rt_log(...) ((void)0)
static int g_log, menu, finish, remote;
static unsigned step, states[8], flags[8];
static int seat(unsigned a) { return (a-GAME_PLAYERS)/GAME_PLAYER_SIZE; }
static unsigned ld32(unsigned a) {
    if (a == STEP_COUNTER) return step;
    if (a == GAME_MENU_FLAG) return menu;
    if (a == GAME_RACE_PHASE) return finish ? GAME_RACE_FINISHED : 14;
    return flags[seat(a)];
}
static unsigned ld8(unsigned a) {
    if ((a-GAME_PLAYERS)%GAME_PLAYER_SIZE == 0x1034) return states[seat(a)];
    if (seat(a) != 2) return 0;
    return (a-GAME_PLAYERS)%GAME_PLAYER_SIZE == GAME_RACER_GEAR ?
           GAME_GEAR_CHAOS_EMERALD : GAME_CHAR_SUPER_SONIC;
}
static int mine(int i) { return i < 5 && (!remote || i == 1); }
static int shoes_race_started(void) { return 1; }
int shoes_racer_on(uint32_t r) { return seat(r) == 0 || seat(r) == 5; }
int shadow_shoes_racer(uint32_t r) { return seat(r) == 1; }
int super_shadow_racer(uint32_t r) { return seat(r) == 3; }
#include "shoe_boost.h"

static FILE *out;
static void tick(int advance) {
    int16_t lr[320] = {0};
    if (advance) ++step;
    shared_boost(lr, 160, .5625f);
    if (out) fwrite(lr, sizeof lr, 1, out);
}
int main(int argc, char **argv) {
    static int16_t tone[2048];
    if (argc > 1) {
        if (!read_boost_bank()) return 2;
        out = fopen(argv[1], "wb");
        assert(out);
    } else {
        for (int j = 0; j < 2048; ++j) tone[j] = j % 64;
        for (int j = 0; j < LAYERS; ++j)
            layers[j] = (BoostLayer){44100, 1024, 50, j == WIND || j == BODY ? 1024 : 0, 2, tone};
    }
    for (int j = 0; j < 8; ++j) states[j] = 5;
    flags[0] = flags[4] = flags[5] = F_BOOST;
    for (int i = 0; i < 2200; ++i) {
        if (i == 1000) states[0] = 7;
        if (i == 1500) states[0] = 5;
        tick(1);
        assert(!seat_mix[4].active && !seat_mix[5].active && seat_mix[0].active);
        BoostLayer *w = &layers[WIND];
        uint64_t t = (uint64_t)(i+1)*160*w->hz;
        if (t >= (uint64_t)w->end*RATE) t = (uint64_t)w->start*RATE +
            (t-(uint64_t)w->start*RATE)%((uint64_t)(w->end-w->start)*RATE);
        assert(seat_mix[0].now.cursor[WIND] == t);
        assert(!seat_mix[0].now.cursor[AIR]);
    }
    for (int i = 0; i < 90; ++i) tick(0);
    assert(seat_mix[0].paused);
    uint64_t p = seat_mix[0].now.cursor[RISE];
    tick(1);
    assert(seat_mix[0].active && seat_mix[0].now.cursor[RISE] >= p);
    p = seat_mix[0].now.cursor[SWEEP];
    flags[0] = 0;
    tick(1);
    tick(1);
    flags[0] = F_BOOST;
    tick(1);
    assert(seat_mix[0].now.cursor[SWEEP] >= p);
    flags[0] = 0;
    for (int i = 0; i < 60; ++i) tick(1);
    assert(!seat_mix[0].now.mix);
    flags[0] = F_BOOST;
    tick(1);
    assert(seat_mix[0].now.cursor[SWEEP] == 160u * layers[SWEEP].hz);
    flags[0] = 0;
    states[1] = 6;
    flags[1] = F_BOOST;
    for (int i = 0; i < 240; ++i) tick(1);
    assert(seat_mix[1].now.cursor[AIR] && !seat_mix[1].now.cursor[SWEEP]);
    if (out) { fclose(out); out = NULL; }
    for (int i = 0; i < 4; ++i) flags[i] = F_BOOST;
    tick(1);
    for (int i = 0; i < 4; ++i) assert(seat_mix[i].active);
    for (int i = 0; i < 80; ++i) { flags[1] ^= F_BOOST; tick(1); }
    remote = 1;
    for (int i = 0; i < 50; ++i) tick(1);
    assert(!seat_mix[0].now.mix && seat_mix[1].active && !seat_mix[2].now.mix);
    uint64_t before = seat_mix[1].now.cursor[RISE];
    states[1] = 20;
    tick(0);
    tick(0);
    states[1] = 5;
    tick(1);
    assert(seat_mix[1].now.cursor[RISE] >= before);
    states[1] = 20;
    for (int i = 0; i < 4; ++i) tick(1);
    assert(!seat_mix[1].active);
    states[1] = 5;
    tick(1);
    finish = 1;
    for (int i = 0; i < 40; ++i) tick(1);
    assert(!seat_mix[1].now.mix && !seat_mix[1].tail.mix);
    puts("Shared boost lifecycle OK");
}
