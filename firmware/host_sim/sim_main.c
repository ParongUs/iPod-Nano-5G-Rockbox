/* Host visual preview simulator for 2009 Apple Classic Dark OS v2 */
#include <stdio.h>
#include <string.h>
#include "hal.h"
#include "ui_app.h"
#include "vboot.h"
#include "ipod_games.h"
#include "games.h"
#include "gfx.h"

uint16_t g_fb[LCD_H][LCD_W];

void hal_init(void) {}
uint32_t hal_usec(void) { return 0; }
uint32_t hal_msec(void) { return 2400; }
void hal_udelay(uint32_t us) { (void)us; }
void hal_reboot(void) {}
void hal_power_off(void) {}
void hal_irq_enable(void) {}
void hal_irq_disable(void) {}
int  hal_power_init(void) { return 1; }
void hal_cpu_idle(int d) { (void)d; }
void hal_power_set_cpu_level(int l, int u) { (void)l; (void)u; }
void hal_power_get_info(uint16_t *mhz, uint8_t *wfi, uint16_t *mv) {
    if (mhz) *mhz = 275;
    if (wfi) *wfi = 1;
    if (mv)  *mv  = 1200;
}
int  hal_boot_verbose_enabled(void) { return 1; }
void hal_accel_set_power(int on) { (void)on; }
void hal_audio_set_idle_power(int idle) { (void)idle; }
void hal_lcd_present(void) {}
void hal_lcd_blit_rect(int x0, int y0, int x1, int y1) { (void)x0;(void)y0;(void)x1;(void)y1; }
void hal_lcd_present_slide(const uint16_t *o, const uint16_t *n, int sx, int d, int th) { (void)o;(void)n;(void)sx;(void)d;(void)th; }
void hal_lcd_present_land_slide(const uint16_t *o, const uint16_t *n, int slx, int d) { (void)o;(void)n;(void)slx;(void)d; }
void hal_lcd_present_rotate(const uint16_t *fb, int sp) { (void)fb;(void)sp; }
void hal_i2c_pmu_init(void) {}
void hal_backlight_set(int p) { (void)p; }
void hal_rtc_read(RtcTime *t) { t->year = 2026; t->month = 12; t->day = 3; t->hour = 10; t->min = 10; t->sec = 25; t->valid = 1; }
void hal_rtc_write(const RtcTime *t) { (void)t; }
void hal_battery_read(BatteryInfo *b) { b->mv = 4080; b->percent = 86; b->usb_present = 0; b->charging = 0; }
int  hal_hold_is_locked(void) { return 0; }
int  hal_accel_read(int *ax, int *ay, int *az) { if (ax) *ax = 64; if (ay) *ay = 0; if (az) *az = 0; return 0; }
void hal_settings_load(UserSettings *s) {
    s->wallpaper_idx = THEME_DARK_SLATE; s->accent_idx = HI_APPLE_BLUE;
    s->brightness = 80; s->volume = 70; s->wheel_sens = 1;
    s->audio_out = AUDIO_OUT_AUTO; s->sleep_idx = 1; s->eq_preset = 0;
    s->lang = LANG_TR; s->font_size = 1; s->font_bold = 1; s->rotate_mode = 0;
    s->verbose_boot = 1; s->power_mode = PWR_MODE_BALANCED;
}
void hal_settings_save(const UserSettings *s) { (void)s; }
void hal_wheel_init(void) {}
void hal_wheel_set_sensitivity(int l) { (void)l; }
void hal_wheel_poll(InputState *o) { memset(o, 0, sizeof(*o)); }
int  hal_storage_init(void) { return 0; }
int  hal_storage_ready(void) { return 1; }

int hal_scan_music(TrackInfo *tracks, int max_tracks, ArtistInfo *artists, int max_artists, int *out_artists)
{
    (void)max_tracks; (void)max_artists;
    static const char *demo[][3] = {
        { "Virtual Insanity (2006 Remastered Deluxe Edition)", "Jamiroquai", "Travelling Without Moving" },
        { "Instant Crush (feat. Julian Casablancas)", "Daft Punk", "Random Access Memories" },
        { "After Dark (Extended)", "Mr.Kitty", "After Dark" },
        { "505", "Arctic Monkeys", "Favourite Worst Nightmare" },
        { "Smooth Criminal", "Michael Jackson", "Bad 25" },
        { "Enjoy the Silence", "Depeche Mode", "Violator" },
    };
    int n = (int)(sizeof(demo) / sizeof(demo[0]));
    for (int i = 0; i < n; i++) {
        if (i == 0)
            strcpy(tracks[i].path, "C:/Users/Eymen/.gemini/antigravity/scratch/ipod-nano-5g/dark_classic/build/art_test/test_apic.mp3");
        else
            strcpy(tracks[i].path, "/iPod_Control/Music/demo.mp3");
        strcpy(tracks[i].title, demo[i][0]);
        strcpy(tracks[i].artist, demo[i][1]);
        strcpy(tracks[i].album, demo[i][2]);
        tracks[i].size = 5800000;
        tracks[i].artist_idx = (uint16_t)i;
        strcpy(artists[i].name, demo[i][1]);
        artists[i].track_count = 3;
    }
    *out_artists = n;
    return n;
}

int hal_scan_wallpapers(DiskWallpaper *w, int m) {
    if (m <= 0) return 0;
    strcpy(w[0].path, "/Wallpapers/Istanbul.bmp");
    strcpy(w[0].name, "Istanbul");
    return 1;
}
int hal_load_bmp_wallpaper(const char *p, uint16_t *d) {
    (void)p;
    for (int y = 0; y < LCD_H; y++)
        for (int x = 0; x < LCD_W; x++)
            d[y * LCD_W + x] = rgb565(22 + (y * 85) / LCD_H, 28 + (x * 48) / LCD_W, 44 + ((LCD_H - y) * 72) / LCD_H);
    return 0;
}
int hal_list_dir(const char *p, FsEntry *e, int m) {
    (void)p;
    static const struct { const char *n; uint32_t sz; uint8_t d; } DEMO[] = {
        { "Games",               0,        1 },
        { "Music",               0,        1 },
        { "Virtual_Insanity.opus", 3420000, 0 },
        { "Instant_Crush.flac",   28400000, 0 },
        { "After_Dark.m4a",        5240000, 0 },
        { "Bohemian.ogg",          4120000, 0 },
        { "Smooth_Criminal.mp3",   5800000, 0 },
        { "Studio_Master.wav",    42100000, 0 },
        { "Podcast_Ep1.aac",       2640000, 0 },
        { "Pokemon_Emerald.gba",  16777216, 0 },
    };
    int n = (int)(sizeof(DEMO) / sizeof(DEMO[0]));
    if (n > m) n = m;
    for (int i = 0; i < n; i++) {
        strcpy(e[i].name, DEMO[i].n);
        e[i].size = DEMO[i].sz;
        e[i].is_dir = DEMO[i].d;
    }
    return n;
}
int hal_scan_gb_roms(DiskWallpaper *roms, int max_roms) {
    if (max_roms < 2) return 0;
    strcpy(roms[0].path, "/Games/Tetris.gb"); strcpy(roms[0].name, "Tetris");
    strcpy(roms[1].path, "/Games/SuperMarioLand.gb"); strcpy(roms[1].name, "Super Mario Land");
    return 2;
}
int hal_scan_gba_roms(DiskWallpaper *roms, int max_roms) {
    if (max_roms < 2) return 0;
    strcpy(roms[0].path, "/Games/PokemonEmerald.gba"); strcpy(roms[0].name, "Pokemon Emerald");
    strcpy(roms[1].path, "/Games/MetroidZero.gba"); strcpy(roms[1].name, "Metroid Zero Mission");
    return 2;
}
int hal_scan_ipod_games(IpodGameEntry *games, int max_games) {
    if (max_games < 2) return 0;
    memset(games, 0, sizeof(IpodGameEntry) * 2);
    strcpy(games[0].path, "/Games/PacMan.ipg"); strcpy(games[0].name, "Pac-Man");
    strcpy(games[0].game_id, "433333"); strcpy(games[0].exec_name, "PacMan.bin");
    games[0].size = 3840000; games[0].has_drm = 1;
    strcpy(games[1].path, "/Games/Vortex.ipg"); strcpy(games[1].name, "Vortex");
    strcpy(games[1].game_id, "111111"); strcpy(games[1].exec_name, "Vortex.bin");
    games[1].size = 2420000; games[1].has_eapp = 1; games[1].native_match = 1;
    return 2;
}
int hal_load_file_buf(const char *p, uint8_t *d, int m) { (void)p; (void)d; (void)m; return -1; }
int hal_save_file_buf(const char *p, const uint8_t *s, int l) { (void)p; (void)s; return l; }
int hal_settings_load_disk(UserSettings *s) { (void)s; return -1; }
int hal_settings_save_disk(const UserSettings *s) { (void)s; return 0; }

int  hal_audio_init(void) { return 0; }
int  hal_audio_ready(void) { return 1; }
void hal_audio_set_volume(int p) { (void)p; }
void hal_audio_set_output(int m) { (void)m; }
void hal_audio_set_eq(int p) { (void)p; }
void hal_audio_seek_delta(int s) { (void)s; }
int  hal_audio_hp_inserted(void) { return 0; }
int  hal_audio_play_file(const char *p, uint32_t s) { (void)p; (void)s; return 0; }
void hal_audio_pause(int p) { (void)p; }
void hal_audio_stop(void) {}
int  hal_audio_is_playing(void) { return 1; }
int  hal_audio_is_paused(void) { return 0; }
int  hal_audio_track_ended(void) { return 0; }
void hal_audio_service(void) {}
void hal_audio_get_progress(uint32_t *el, uint32_t *tot, int *pm) { *el = 94; *tot = 228; *pm = 412; }
void hal_audio_get_spectrum(uint8_t bars[12]) { memset(bars, 40, 12); }
const char *hal_audio_format_tag(void) { return "OPUS"; }

int  hal_camera_start(void) { return 0; }
void hal_camera_stop(void) {}
void hal_camera_get_status(CameraStatus *st) {
    st->active = 1; st->sensor_id = 0x7692; st->camif_id = 0x0A; st->aux_id = 0x03; st->frames = 142; st->overflows = 0;
}
int hal_camera_render_viewfinder(uint16_t dst[LCD_H][LCD_W], int y_top, int y_bot, int fx, int zoom)
{
    (void)fx; (void)zoom;
    for (int y = y_top; y < y_bot; y++)
        for (int x = 0; x < LCD_W; x++)
            dst[y][x] = rgb565(34 + (y * 42) / LCD_H, 46 + (y * 32) / LCD_H, 64 + (x * 24) / LCD_W);
    return 1;
}
int hal_camera_capture_to_buf(uint16_t *dst, int fx, int z) { (void)dst; (void)fx; (void)z; return 0; }

void hal_hw_get_diag(HwDiagInfo *out) {
    memset(out, 0, sizeof(*out));
    out->accel_addr = 0x12; out->accel_who = 0x12; out->ax = 2; out->ay = 64; out->az = 0;
    out->spk_bus = 1; out->spk_ack = 1; out->mikey_bus = 1; out->mikey_id = 0x52; out->usb_state = 0;
}
int  hal_storage_remount(void) { return 0; }
void hal_usb_msc_poll(int v) { (void)v; }
int  hal_usb_msc_is_active(void) { return 0; }
void hal_usb_msc_dismiss(void) {}
int  hal_usb_msc_take_ejected_event(void) { return 0; }
void hal_usb_msc_get_stats(uint32_t *rd, uint32_t *wr, int *busy) {
    if (rd)   *rd   = 128;
    if (wr)   *wr   = 64;
    if (busy) *busy = 2;
}

static void save_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", LCD_W, LCD_H);
    for (int y = 0; y < LCD_H; y++) {
        for (int x = 0; x < LCD_W; x++) {
            uint16_t c = g_fb[y][x];
            uint8_t rgb[3] = {
                (uint8_t)(((c >> 11) & 0x1F) * 255 / 31),
                (uint8_t)(((c >> 5)  & 0x3F) * 255 / 63),
                (uint8_t)((c & 0x1F)         * 255 / 31)
            };
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

int main(void)
{
    ui_init();
    struct { ClassicScreen scr; int mode; int hi; int msel; int fsz; int fbold; int camv; int gb; const char *fn; } shots[] = {
        /* Row 1: Pure-Log Verbose Boot, Default Classic Dark, File Browser (OPUS/FLAC/M4A/OGG/MP3), Now Playing (OPUS tag) */
        { CSCR_MAIN,        THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 9, "v2_01_main_music.ppm" },
        { CSCR_MAIN,        THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_02_main_cam.ppm" },
        { CSCR_FILES,       THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_03_main_games.ppm" },
        { CSCR_NOW_PLAYING, THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_04_main_clock.ppm" },
        /* Row 2: 4 New Themes — Midnight Navy, Product RED, Emerald Pro, Retro Amber */
        { CSCR_MAIN,        THEME_MIDNIGHT_NAVY, HI_APPLE_BLUE, 1, 1, 1, 0, 0, "v2_05_muzikler.ppm" },
        { CSCR_MAIN,        THEME_CRIMSON_DARK,  HI_CRIMSON,    2, 1, 1, 0, 0, "v2_06_caliyor.ppm" },
        { CSCR_MAIN,        THEME_EMERALD_PRO,   HI_EMERALD,    4, 1, 1, 0, 0, "v2_07_coverflow.ppm" },
        { CSCR_MAIN,        THEME_RETRO_AMBER,   HI_AMBER,      5, 1, 1, 0, 0, "v2_08_camera_rec.ppm" },
        /* Row 3: Cyber Violet, Warm Paper + Rose Gold, Cover Flow 3D, GBA Landscape */
        { CSCR_MAIN,        THEME_CYBER_VIOLET,  HI_VIOLET,     0, 1, 1, 0, 0, "v2_09_games.ppm" },
        { CSCR_SETTINGS,    THEME_WARM_PAPER,    HI_ROSE_GOLD,  0, 1, 1, 0, 0, "v2_10_gb_menu.ppm" },
        { CSCR_COVER_FLOW,  THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_11_gb_live.ppm" },
        { CSCR_GBA_PLAY,    THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 2, 2, "v2_12_settings.ppm" },
        /* Row 4: Original iPod Vortex, Settings (Dark + Violet), USB Disk Mode, About Orb */
        { CSCR_IPOD_PLAY,   THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 11, "v2_13_font_thin_sm.ppm" },
        { CSCR_SETTINGS,    THEME_DARK_SLATE,    HI_VIOLET,     0, 1, 1, 0, 0, "v2_14_font_bold_lg.ppm" },
        { CSCR_USB_DISK,    THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_15_light_orig.ppm" },
        { CSCR_ABOUT,       THEME_DARK_SLATE,    HI_APPLE_BLUE, 0, 1, 1, 0, 0, "v2_16_about_orb.ppm" },
    };
    for (int i = 0; i < 16; i++) {
        ui_sim_set_theme(shots[i].mode, shots[i].hi);
        ui_sim_set_font(shots[i].fsz, shots[i].fbold);
        ui_sim_set_main_sel(shots[i].msel);
        ui_sim_set_landscape(shots[i].camv == 2 ? 1 : 0);
        ui_sim_set_cam_video_demo(shots[i].camv == 1 ? 1 : 0);
        if (shots[i].gb == 9) {
            vboot_render_sim_demo();
            save_ppm(shots[i].fn);
            continue;
        } else if (shots[i].gb >= 11 && shots[i].gb <= 14) {
            ui_sim_launch_ipod_game(shots[i].gb - 10);
        } else if (shots[i].gb == 1) ui_sim_launch_gb_demo();
        else if (shots[i].gb == 2) ui_sim_launch_gba_demo();
        else if (shots[i].gb == 3) ui_sim_launch_arcade(GAME_ID_TETRIX);
        else if (shots[i].scr == CSCR_AI_CHAT)
            ui_sim_set_ai_demo("Tell me a short story about a cat.",
                "Once upon a time, a curious little cat climbed onto an old silver music player and listened to gentle melodies under the moonlight.");
        else ui_sim_set_screen(shots[i].scr);
        ui_render();
        save_ppm(shots[i].fn);
    }
    printf("Rendered 16 v2 2009 Classic Dark preview frames!\n");
    return 0;
}
