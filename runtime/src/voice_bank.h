/* voice_bank.c: voices for added characters, host-side (see the file's header). */
#pragma once
#include <stdint.h>

enum { VOICE_SELECT, VOICE_BOOST, VOICE_TRICK, VOICE_JUMP, VOICE_ATTACK, VOICE_DAMAGE, VOICE_VICTORY, VOICE_PLACE,
       VOICE_DEFEAT, VOICE_START, VOICE_INTRO, VOICE_EVENTS };

int voice_event_from_name(const char* s);
const char* voice_event_name(int event);
int voice_bank_owns(int racer);          /* an added character or test voice: the game's own lines are muted */
void voice_bank_play(int racer, int event);
int voice_bank_mix(int16_t* lr, unsigned frames, float volume);  /* audio_out.c; 1 = something was added */
void voice_bank_set_racer(int racer, const char* name);  /* custom_racer.c: this racer speaks as <name> */
