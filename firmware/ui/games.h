#ifndef LIQUID27_GAMES_H
#define LIQUID27_GAMES_H

#include "hal.h"

#define GAME_ID_HUB      0
#define GAME_ID_BRICKOUT 1
#define GAME_ID_TETRIX   2
#define GAME_ID_STARWING 3

void games_init(void);
void games_enter_hub(void);
void games_launch(int game_id, uint32_t now_ms);
int  games_is_in_hub(void);
int  games_is_active_loop(void);
int  games_tick(const InputState *in, uint32_t now_ms, int lang, int landscape);
void games_render(uint16_t accent, int lang, uint32_t now_ms, int landscape, uint16_t *scratch_fb);

#ifdef HOST_SIM
void games_sim_set_mode(int game_id);
#endif

#endif
