/* Standalone: cc -std=c11 -Iruntime/src tests/air_shoe_audio.c -lm */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gear_icon.h"
enum { STEP_COUNTER, GAME_MENU_FLAG, GAME_RACE_PHASE, GAME_RACE_FINISHED, RATE = 32000 };
static uint32_t memory[3];
static JetProfile profile;
static int available, bank_ready;
static const int16_t silent = 0;
static int16_t tone[1024], lr[320];
static uint32_t ld32(unsigned addr) { return memory[addr]; }
static int mine(int i) { return i < 2; }
static int shoes_race_started(void) { return 1; }
static int netplay_in_session(void) { return 0; }
const JetProfile* gear_jet_profile(void) { return available ? &profile : NULL; }
#define rt_log(...) ((void)0)
#include "air_shoe_audio.h"

int main(void) {
    for (int j = 0; j < 1024; ++j) tone[j] = 1000;
    profile.contact[0] = .02f;
    profile.contact[1] = .52f;
    for (int j = 0; j < 3; ++j)
        profile.sound[j] = (JetSample){j == 2 ? 44100 : 22050, 1024, j == 2 ? 128 : 0, j == 2 ? 896 : 0, tone};
    assert(!jet_audio_mix(lr, 160, 1));
    available = 1;
    for (int step = 100; step < 300; ++step) {
        memory[0] = step;
        float phase = fmodf(.98f + (step-100)*.02f, 1);
        for (int view = 0; view < 2; ++view) {
            jet_audio_step(0, step, phase, 0, 1, 1, 0);
            jet_audio_step(1, step, 0, 0, 1, 0, 1);
            jet_audio_step(2, step, 0, 0, 1, 0, 1);
        }
        memset(lr, 0, sizeof lr);
        assert(jet_audio_mix(lr, 160, step != 100));
        assert(step != 100 || lr[0] == silent);
        assert(!jet_audio[2].wind.active && jet_audio[1].wind.pos < 896);
        if (step == 103) assert(jet_audio[0].next == 1);
        if (step == 128) assert(jet_audio[0].next == 0);
    }
    assert(jet_audio[0].last_hit >= 275 && jet_audio[1].wind.active);
    for (int i = 0; i < 25; ++i) jet_audio_mix(lr, 160, 1);
    assert(!jet_audio_mix(lr, 160, 1));
    for (int mode = 0; mode < 3; ++mode) {
        memory[0] += 20;
        memory[1] = memory[2] = 0;
        jet_audio_step(1, memory[0], 0, 0, 1, 0, 1);
        assert(jet_audio_mix(lr, 160, 1));
        if (!mode) memory[0] += 6;
        if (mode == 1) memory[1] = 1;
        if (mode == 2) memory[2] = GAME_RACE_FINISHED;
        for (int i = 0; i < 5; ++i) jet_audio_mix(lr, 160, 1);
        assert(!jet_audio_mix(lr, 160, 1));
    }
    puts("Air Shoe audio lifecycle OK");
}
