#ifndef CLASSIC_IPOD_GAMES_H
#define CLASSIC_IPOD_GAMES_H

#include "hal.h"

#define IPOD_GAME_VORTEX    1
#define IPOD_GAME_KLONDIKE  2
#define IPOD_GAME_MAZE      3
#define IPOD_GAME_MQUIZ     4

typedef void (*IpodQuizPlayTrackFn)(int track_idx);

void ipod_games_launch(int game_id, uint32_t now_ms,
                       const TrackInfo *tracks, int track_count,
                       IpodQuizPlayTrackFn play_cb);

/* Returns 1 when user chooses to exit back to Original iPod Games menu */
int  ipod_games_tick(const InputState *in, uint32_t now_ms, int lang, int landscape);
void ipod_games_render(uint16_t accent, int lang, uint32_t now_ms, int landscape,
                       uint16_t *scratch_fb);
int  ipod_games_active_id(void);
int  ipod_games_needs_fast_loop(void);

/* Render parsed .ipg / Games_RO package info card */
void ipod_games_render_ipg_info(const IpodGameEntry *entry, uint16_t accent, int lang);

#endif
