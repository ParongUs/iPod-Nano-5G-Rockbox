#ifndef CLASSIC_GB_EMU_H
#define CLASSIC_GB_EMU_H

#include "hal.h"

int  gb_emu_load_rom_file(const char *path, const char *display_name);
void gb_emu_load_builtin_demo(void);
int  gb_emu_is_loaded(void);
const char *gb_emu_get_name(void);

/* Returns 1 if user chose Exit to Games menu, 0 otherwise */
int  gb_emu_tick(const InputState *in, uint32_t now_ms, int landscape);
void gb_emu_render(int landscape, int lang);

#endif
