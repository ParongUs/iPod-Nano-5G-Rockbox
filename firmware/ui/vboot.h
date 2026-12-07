#ifndef CLASSIC_VBOOT_H
#define CLASSIC_VBOOT_H

#include <stdint.h>

#define VBOOT_INFO 0
#define VBOOT_OK   1
#define VBOOT_WARN 2
#define VBOOT_ERR  3

void vboot_begin(int enabled);
int  vboot_is_active(void);
void vboot_log(int level, const char *subsys, const char *msg);
void vboot_log_u32(int level, const char *subsys, const char *prefix, uint32_t val, const char *suffix);
void vboot_set_progress(int pct);
void vboot_finish(uint32_t hold_ms);

#ifdef HOST_SIM
void vboot_render_sim_demo(void);
#endif

#endif
