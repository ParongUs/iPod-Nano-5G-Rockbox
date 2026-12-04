/* Freestanding Rockbox-compat shims for emCORE's read+write nand-nano5g.c + ftl-nano4g.c */
#include "hal.h"
#include "s5l8730_regs.h"
#include "rbcompat/storage.h"
#include <stdint.h>

extern void nand_get_info(struct storage_info *info);

void rb_mutex_init(void *m)   { (void)m; }
void rb_mutex_lock(void *m)   { (void)m; }
void rb_mutex_unlock(void *m) { (void)m; }

uint32_t rb_usec_timer(void)  { return USEC_TIMER; }
long rb_current_tick(void)    { return (long)(USEC_TIMER / 10000u); }
void rb_udelay(unsigned us)   { hal_udelay(us); }
void rb_sleep(int ticks)      { if (ticks > 0) hal_udelay((uint32_t)ticks * 10000u); }
void rb_yield(void)           { }

uint32_t hal_storage_num_sectors(void)
{
    struct storage_info info;
    info.sector_size = 0;
    info.num_sectors = 0;
    nand_get_info(&info);
    return (uint32_t)info.num_sectors;
}
