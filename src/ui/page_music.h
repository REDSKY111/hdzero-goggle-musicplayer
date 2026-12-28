#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "ui/ui_main_menu.h"

extern page_pack_t pp_music;

// true while a track is loaded (playing or paused)
bool music_player_active(void);
// send the music to the headphone jack
void music_player_route(void);
void music_player_stop(void);
void music_player_next(void);
void music_player_toggle_pause(void);
void music_player_apply_volume(void);

// Volume bar shown while flying
void music_player_volume_hud(void);
void music_player_hud_roll(uint8_t key);
void music_player_hud_close(void);
bool music_player_hud_active(void);

#ifdef __cplusplus
}
#endif
