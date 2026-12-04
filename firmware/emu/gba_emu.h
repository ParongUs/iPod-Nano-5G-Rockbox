#ifndef DARK_CLASSIC_GBA_EMU_H
#define DARK_CLASSIC_GBA_EMU_H

#include "hal.h"

/* Load a .gba ROM file (up to 32 MiB) into shared SDRAM arena (unloads AI model first). */
int  gba_emu_load_rom_file(const char *path, const char *display_name);

/* Load built-in real ARM7TDMI interactive GBA mini-game demo ROM. */
void gba_emu_load_builtin_demo(void);

/* Save cartridge SRAM to .sav file if modified. */
int  gba_emu_save_sram(void);

/* Query state */
int         gba_emu_is_loaded(void);
const char *gba_emu_get_name(void);

/* Run one tick (returns 1 if user chose Quit from pause menu). */
int  gba_emu_tick(const InputState *in, uint32_t now_ms, int landscape);

/* Render GBA display (240x160 native in Portrait, crisp 360x240 widescreen in Landscape). */
void gba_emu_render(int landscape, int lang);

#ifdef HOST_SIM
const uint16_t *gba_emu_get_fb(void);
#endif

#endif
