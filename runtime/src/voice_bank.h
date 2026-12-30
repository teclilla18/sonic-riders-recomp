/* voice_bank.c: voices for added characters, host-side (see the file's header). */
#pragma once
#include <stdint.h>

enum { VOICE_SELECT, VOICE_BOOST, VOICE_TRICK, VOICE_JUMP, VOICE_ATTACK, VOICE_DAMAGE, VOICE_VICTORY, VOICE_PLACE,
       VOICE_DEFEAT, VOICE_START, VOICE_INTRO, VOICE_LAND, VOICE_EVENTS };

int voice_event_from_name(const char* s);
const char* voice_event_name(int event);
int voice_bank_owns(int racer);          /* an added character or test voice: the game's own lines are muted */
void voice_bank_play(int racer, int event);
int voice_bank_mix(int16_t* lr, unsigned frames, float volume);  /* audio_out.c; 1 = something was added */
/* effect sounds of an added character (character.ini boost_sound, attack_sound_<level>): laid over the game's own
 * sound on this device only. load: a handle > 0, or 0; play: on = 1 starts it from its beginning, 0 lets it fade out */
int voice_bank_sound_load(const char* path, float gain_db);
void voice_bank_sound(int racer, int handle, int on);
/* the same on the Effects volume; loop_to > 0: repeats between the two times (seconds) while voice_bank_sound_keep is called */
int voice_bank_effect_load(const char* path, float gain_db, float loop_from, float loop_to);
/* a whole song on the Music volume, both sides, over and over while voice_bank_sound_keep is called */
int voice_bank_song_load(const char* path, float gain_db);
void voice_bank_sound_keep(int racer, int handle);
void voice_bank_sound_tune(int racer, int handle, float loud, float pitch);
void voice_bank_set_racer(int racer, const char* name);  /* custom_racer.c: this racer speaks as <name> */
