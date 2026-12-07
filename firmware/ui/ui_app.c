#include "ui_app.h"
#include "gfx.h"
#include "games.h"
#include "ipod_games.h"
#include "vboot.h"
#include "gb_emu.h"
#include "gba_emu.h"
#include "llama_n5g.h"
#include "album_art.h"
#include <string.h>

/* ============================================================================
 *  2009 APPLE iPOD NANO 5G CLASSIC DARK OS v2
 *   - True 2009 Skeuomorphic Dark Titanium + 96x96 Real Apple 3D Artwork
 *   - Real Hardware Photo + Video Recording & Playback
 *   - Real Hardware Accelerometer Auto-Rotate + Iconic 2009 3D Cover Flow
 *   - Live Adjustable Font Size (Small/Normal/Large) & Weight (Thin/Bold)
 *   - Smooth Apple Marquee for Long Song Titles
 *   - Built-in Game Boy (DMG) Emulator (Peanut-GB) + Fixed Arcade Games Menu
 *   - Auto Headphone/Built-in Piezo Speaker Switching
 * ============================================================================ */

#define TOPBAR_H    24
#define ROW_H       29
#define LIST_Y0     (TOPBAR_H + 1)
#define LIST_VIS    12
#define SPLIT_X     126

/* Tile indices matching dark_classic/gen/apple_tiles.c */
#define TILE_MUSIC    0
#define TILE_VIDEOS   1
#define TILE_CAMERA   2
#define TILE_PHOTOS   3
#define TILE_GAMES    4
#define TILE_CLOCK    5
#define TILE_SETTINGS 6
#define TILE_SHUFFLE  7
#define TILE_APPLE    8
#define TILE_NOTE     9
#define TILE_DARKCLK  10

/* ---- Freestanding string & integer helpers ---- */
static void fmt_u32(char *dst, uint32_t v)
{
    char tmp[16]; int n = 0;
    if (v == 0) { dst[0] = '0'; dst[1] = 0; return; }
    while (v && n < 15) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; i++) dst[i] = tmp[n - 1 - i];
    dst[n] = 0;
}

static void fmt_2d(char *dst, int v)
{
    if (v < 0) v = 0;
    dst[0] = (char)('0' + ((v / 10) % 10));
    dst[1] = (char)('0' + (v % 10));
    dst[2] = 0;
}

static void fmt_mmss(char *dst, uint32_t sec)
{
    uint32_t m = sec / 60, s = sec % 60;
    int p = 0;
    if (m >= 10) dst[p++] = (char)('0' + ((m / 10) % 10));
    dst[p++] = (char)('0' + (m % 10));
    dst[p++] = ':';
    dst[p++] = (char)('0' + (s / 10));
    dst[p++] = (char)('0' + (s % 10));
    dst[p] = 0;
}

static void fmt_hex4(char *dst, uint32_t v)
{
    static const char H[] = "0123456789ABCDEF";
    dst[0] = '0'; dst[1] = 'x';
    dst[2] = H[(v >> 12) & 0xF];
    dst[3] = H[(v >> 8) & 0xF];
    dst[4] = H[(v >> 4) & 0xF];
    dst[5] = H[v & 0xF];
    dst[6] = 0;
}

static void str_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static void str_cat(char *dst, int cap, const char *src)
{
    int len = (int)strlen(dst), i = 0;
    while (src[i] && len + i < cap - 1) { dst[len + i] = src[i]; i++; }
    dst[len + i] = 0;
}

/* ---- Integer trig for authentic Apple analog clock hands ---- */
static const int16_t SIN60[60] = {
       0,  27,  53,  79, 104, 128, 150, 171, 190, 207,
     222, 234, 243, 250, 255, 256, 255, 250, 243, 234,
     222, 207, 190, 171, 150, 128, 104,  79,  53,  27,
       0, -27, -53, -79,-104,-128,-150,-171,-190,-207,
    -222,-234,-243,-250,-255,-256,-255,-250,-243,-234,
    -222,-207,-190,-171,-150,-128,-104, -79, -53, -27
};
static inline int sin60(int idx) { return SIN60[((idx % 60) + 60) % 60]; }
static inline int cos60(int idx) { return SIN60[(((idx + 15) % 60) + 60) % 60]; }

/* ---- Static Application State ---- */
static UserSettings  g_cfg;
static BatteryInfo   g_bat;
static RtcTime       g_rtc;
static ClassicScreen g_scr = CSCR_MAIN;
static ClassicScreen g_prev_scr = CSCR_MAIN;
static ClassicScreen g_cf_return_scr = CSCR_MAIN;
static int           g_dirty = 1;
static int           g_hold_locked = 0;
static uint32_t      g_hold_locked_ms = 0;
static int           g_screen_asleep = 0;
static int           g_screen_dimmed = 0;
static int           g_usb_was_active = 0;
static uint32_t      g_audio_idle_ms = 0;
static uint32_t      g_last_input_ms = 0;
static uint32_t      g_last_poll_ms = 0;
static uint32_t      g_last_anim_ms = 0;
static uint32_t      g_last_accel_ms = 0;
static uint32_t      g_now_ms = 0;
static uint32_t      g_rng = 0x5A17C3D1u;

/* Accelerometer & Landscape state */
static int           g_landscape = 0;
static int           g_accel_land_cnt = 0;
static int           g_accel_port_cnt = 0;
static int           g_accel_ok = 0;

/* Music library */
static TrackInfo     g_tracks[MAX_TRACKS];
static ArtistInfo    g_artists[MAX_ARTISTS];
static int           g_track_count = 0;
static int           g_artist_count = 0;
static int           g_cur_track = -1;
static int           g_filter_artist = -1;
static int           g_track_map[MAX_TRACKS];
static int           g_track_map_n = 0;
static int           g_cf_idx = 0;

/* Menu cursors & scrolls */
static int g_main_sel = 0;
static int g_music_sel = 0;
static int g_track_sel = 0, g_track_scr = 0;
static int g_artist_sel = 0, g_artist_scr = 0;
static int g_games_sel = 0;
static int g_in_arcade_game = 0;
static int g_extras_sel = 0;
static int g_set_sel = 0, g_set_scr = 0;

/* Game Boy & Game Boy Advance ROM lists */
#define MAX_GB_ROMS 24
static DiskWallpaper g_gb_roms[MAX_GB_ROMS];
static int           g_gb_rom_count = 0;
static int           g_gb_sel = 0, g_gb_scr = 0;

#define MAX_GBA_ROMS 24
static DiskWallpaper g_gba_roms[MAX_GBA_ROMS];
static int           g_gba_rom_count = 0;
static int           g_gba_sel = 0, g_gba_scr = 0;

/* Original Apple iPod Games (.ipg / Games_RO) list */
static IpodGameEntry g_ipod_games[MAX_IPOD_IPG];
static int           g_ipod_game_count = 0;
static int           g_ipod_sel = 0, g_ipod_scr = 0;
static int           g_ipod_info_idx = 0;

/* 2009 Apple Menu Slide, 3D Rotation & Landscape Song Transition state */
static int           g_trans_dir = 0;      /* Portrait menu horizontal slide (+1/-1) */
static int           g_rot_anim = 0;       /* Portrait <-> Landscape 3D card-flip rotation (1) */
static int           g_land_slide_dir = 0; /* Widescreen Now Playing track slide (+1/-1) */
static int           g_cf_anim_dir = 0;    /* 3D Cover Flow smooth perspective glide (+1/-1) */

/* 2009 Classic Dark LLaMA-32M AI State */
#define AI_MENU_ITEMS 8
static int  g_ai_sel = 0;
static char g_ai_prompt[128] = "";
static char g_ai_reply[1024] = "";
static int  g_ai_scroll = 0;
static int  g_ai_gen_toks = 0;
static int  g_ai_prefill_pct = 0;
static int  g_ai_load_err = 0;
static int  g_ai_kbd_idx = 0;
static uint32_t g_ai_start_ms = 0;
static const char AI_KBD_CHARS[] = "abcdefghijklmnopqrstuvwxyz0123456789?.,! _<>";
#define AI_KBD_LEN ((int)(sizeof(AI_KBD_CHARS) - 1))

/* Now Playing transient volume overlay */
static uint32_t g_vol_show_until = 0;

/* Camera (Photo + Native 240x300 @ ~25 FPS HD Video in Shared 59.75 MiB SDRAM Arena!) */
#define VID_W           LCD_W       /* Native 240 px width (zero downscale blur!) */
#define VID_H           300         /* Native 300 px viewfinder height (y=24..323) */
#define VID_FRAME_PX    (VID_W * VID_H)
#define VID_MAX_FRAMES  360         /* 360 x 144,000 B = 49.4 MiB in shared SDRAM arena (~15s @ 24-25 FPS!) */
#define UI_MAX_PHOTOS   1

static int      g_cam_running = 0;
static int      g_cam_video_mode = 0; /* 0=Photo, 1=Video */
static int      g_cam_recording = 0;
static uint32_t g_cam_rec_start_ms = 0;
static uint32_t g_cam_rec_last_ms = 0;
static uint32_t g_cam_rec_last_hw_frame = 0xFFFFFFFFu;
static int      g_cam_effect = CAM_EFFECT_NORMAL;
static int      g_cam_zoom = 0;
static int      g_cam_grid = 0;
static uint32_t g_cam_flash_until = 0;
static uint32_t g_cam_saved_until = 0;
static char     g_cam_toast[32] = "";

static uint16_t g_cam_photos[UI_MAX_PHOTOS][LCD_W * LCD_H];
static int      g_cam_photo_count = 0;
static int      g_cam_photo_head = 0;

/* Recorded HD Video Clip pointer into shared SDRAM arena (0 static BSS!) */
static uint16_t *g_vid_arena = NULL;
static int      g_vid_frame_count = 0;
static int      g_vid_play_frame = 0;
static int      g_vid_playing = 1;
static uint32_t g_vid_last_ms = 0;
static uint32_t g_vid_frame_ms = 40u; /* Computed from real recording duration for true 1.0x speed! */

static DiskWallpaper g_disk_wps[MAX_WALLPAPERS_DISK];
static int           g_disk_wp_count = 0;
static uint16_t      g_photo_disk_buf[LCD_W * LCD_H];
static int           g_photo_disk_loaded = -1;
static int           g_photo_idx = 0;
static int           g_photo_hud = 1;

/* Clock / Stopwatch / Timer */
static int      g_clock_tab = 0;
static int      g_sw_running = 0;
static uint32_t g_sw_accum_ms = 0;
static uint32_t g_sw_start_ms = 0;
static int      g_tm_running = 0;
static int      g_tm_set_sec = 180;
static int      g_tm_rem_ms = 180000;
static uint32_t g_tm_last_ms = 0;

/* File Browser */
#define MAX_FS_ENTRIES 128
static char          g_fs_path[128] = "/";
static FsEntry       g_fs_entries[MAX_FS_ENTRIES];
static int           g_fs_count = 0;
static int           g_fs_sel = 0, g_fs_scr = 0;
static ClassicScreen g_files_return_scr = CSCR_EXTRAS;

static int str_ends_ci(const char *s, const char *ext)
{
    size_t ls = strlen(s), le = strlen(ext);
    if (ls < le) return 0;
    const char *p = s + ls - le;
    for (size_t i = 0; i < le; i++) {
        char a = p[i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

static const char *audio_ext_badge(const char *name)
{
    if (str_ends_ci(name, ".mp3"))  return "MP3";
    if (str_ends_ci(name, ".opus")) return "OPUS";
    if (str_ends_ci(name, ".flac")) return "FLAC";
    if (str_ends_ci(name, ".ogg"))  return "OGG";
    if (str_ends_ci(name, ".m4a"))  return "M4A";
    if (str_ends_ci(name, ".aac"))  return "AAC";
    if (str_ends_ci(name, ".wav"))  return "WAV";
    if (str_ends_ci(name, ".aif") || str_ends_ci(name, ".aiff")) return "AIF";
    if (str_ends_ci(name, ".mp4"))  return "MP4";
    return NULL;
}

static int is_audio_filename(const char *name)
{
    return audio_ext_badge(name) != NULL;
}

static const char *file_ext_badge(const char *name)
{
    const char *ab = audio_ext_badge(name);
    if (ab) return ab;
    if (str_ends_ci(name, ".gba")) return "GBA";
    if (str_ends_ci(name, ".gb"))  return "GB";
    if (str_ends_ci(name, ".ipg")) return "IPG";
    if (str_ends_ci(name, ".bmp")) return "BMP";
    return NULL;
}

static void clean_fs_title(const char *fname, char *out, size_t max_len)
{
    const char *s = fname;
    if (s[0] == '#' && s[1] == ' ' && s[2] == '-' && s[3] == ' ')
        s += 4;
    else if (s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9') {
        if (s[2] == ' ' && s[3] == '-' && s[4] == ' ') s += 5;
        else if (s[2] == '.' && s[3] == ' ') s += 4;
        else if (s[2] == '-' && s[3] == ' ') s += 4;
    }
    str_copy(out, max_len, s);
    char *dot = strrchr(out, '.');
    if (dot && dot > out) *dot = 0;
}

static inline int is_en(void) { return g_cfg.lang == LANG_EN; }
static inline const char *L(const char *tr, const char *en) { return is_en() ? en : tr; }

static uint32_t xorshift32(void)
{
    uint32_t x = g_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (g_rng = x ? x : 1u);
}

static void apply_theme_and_font(void)
{
    gfx_set_classic_theme(g_cfg.wallpaper_idx % THEME_MODE_COUNT, g_cfg.accent_idx % HI_COUNT);
    gfx_set_ui_font(g_cfg.font_size % 3, g_cfg.font_bold ? 1 : 0);
}

static void rebuild_track_map(int artist_idx)
{
    g_filter_artist = artist_idx;
    g_track_map_n = 0;
    for (int i = 0; i < g_track_count; i++) {
        if (artist_idx < 0 || g_tracks[i].artist_idx == (uint16_t)artist_idx)
            g_track_map[g_track_map_n++] = i;
    }
    g_track_sel = 0;
    g_track_scr = 0;
}

static void start_track(int idx)
{
    if (idx < 0 || idx >= g_track_count) return;
    g_cur_track = idx;
    g_cf_idx = idx;
    hal_audio_play_file(g_tracks[idx].path, g_tracks[idx].size);
    hal_audio_set_volume(g_cfg.volume);
    hal_audio_set_output(g_cfg.audio_out);
    hal_audio_set_eq(g_cfg.eq_preset);
    g_dirty = 1;
}

static void next_track(int delta)
{
    if (g_track_count <= 0) return;
    int idx = (g_cur_track < 0) ? 0 : (g_cur_track + delta + g_track_count) % g_track_count;
    start_track(idx);
}

static int screen_depth(ClassicScreen s)
{
    switch (s) {
    case CSCR_MAIN:        return 0;
    case CSCR_MUSIC_MENU:
    case CSCR_VIDEOS:
    case CSCR_CAMERA:
    case CSCR_PHOTOS:
    case CSCR_GAMES:
    case CSCR_AI_MENU:
    case CSCR_EXTRAS:
    case CSCR_SETTINGS:    return 1;
    case CSCR_ARTISTS:
    case CSCR_TRACKS:
    case CSCR_IPOD_GAMES:
    case CSCR_GB_MENU:
    case CSCR_GBA_MENU:
    case CSCR_AI_INPUT:
    case CSCR_CLOCK:
    case CSCR_FILES:
    case CSCR_ABOUT:       return 2;
    default:               return 3;
    }
}

static void finalize_video_recording(uint32_t now_ms)
{
    if (!g_cam_recording) return;
    g_cam_recording = 0;
    uint32_t dur = (now_ms > g_cam_rec_start_ms) ? (now_ms - g_cam_rec_start_ms) : 0u;
    uint32_t fms = (g_vid_frame_count > 0 && dur > 0u) ? (dur / (uint32_t)g_vid_frame_count) : 40u;
    if (fms < 30u) fms = 30u;
    if (fms > 100u) fms = 100u;
    g_vid_frame_ms = fms;
}

static void invalidate_video_arena(void)
{
    g_cam_recording = 0;
    g_vid_frame_count = 0;
    g_vid_play_frame = 0;
    g_vid_arena = NULL;
}

static void clamp_scroll(int *sel, int *scr, int total, int vis);

static void enter_screen(ClassicScreen scr)
{
    if (g_scr == CSCR_CAMERA && scr != CSCR_CAMERA && g_cam_running) {
        finalize_video_recording(g_now_ms);
        hal_camera_stop();
        g_cam_running = 0;
    }
    if (scr != g_scr) {
        /* Capture outgoing portrait screen into shared g_photo_disk_buf (0 extra BSS!)
         * for authentic 2009 Apple horizontal slide transition! */
        if (!g_landscape &&
            g_scr != CSCR_COVER_FLOW && scr != CSCR_COVER_FLOW &&
            g_scr != CSCR_USB_DISK   && scr != CSCR_USB_DISK &&
            g_scr != CSCR_IPOD_PLAY  && scr != CSCR_IPOD_PLAY &&
            g_scr != CSCR_GB_PLAY    && scr != CSCR_GB_PLAY &&
            g_scr != CSCR_GBA_PLAY   && scr != CSCR_GBA_PLAY) {
            memcpy(g_photo_disk_buf, g_fb, sizeof(g_fb));
            g_photo_disk_loaded = -1;
            g_trans_dir = (screen_depth(scr) >= screen_depth(g_scr)) ? +1 : -1;
        } else {
            g_trans_dir = 0;
        }
        g_prev_scr = g_scr;
    }
    g_scr = scr;
    if (scr == CSCR_CAMERA && !g_cam_running) {
        hal_camera_start();
        g_cam_running = 1;
    }
    if (scr == CSCR_GAMES) {
        g_in_arcade_game = 0;
        games_enter_hub();
    }
    if (scr == CSCR_IPOD_GAMES) {
        g_ipod_game_count = hal_scan_ipod_games(g_ipod_games, MAX_IPOD_IPG);
        if (g_ipod_game_count < 0) g_ipod_game_count = 0;
        g_ipod_sel = 0; g_ipod_scr = 0;
    }
    if (scr == CSCR_GB_MENU) {
        g_gb_rom_count = hal_scan_gb_roms(g_gb_roms, MAX_GB_ROMS);
        if (g_gb_rom_count < 0) g_gb_rom_count = 0;
        g_gb_sel = 0; g_gb_scr = 0;
    }
    if (scr == CSCR_GBA_MENU) {
        g_gba_rom_count = hal_scan_gba_roms(g_gba_roms, MAX_GBA_ROMS);
        if (g_gba_rom_count < 0) g_gba_rom_count = 0;
        g_gba_sel = 0; g_gba_scr = 0;
    }
    if (scr == CSCR_VIDEOS) {
        g_vid_play_frame = 0;
        g_vid_playing = 1;
        g_vid_last_ms = g_now_ms;
    }
    if (scr == CSCR_FILES) {
        g_fs_count = hal_list_dir(g_fs_path, g_fs_entries, MAX_FS_ENTRIES);
        if (g_fs_count < 0) g_fs_count = 0;
        if (g_prev_scr != CSCR_NOW_PLAYING) {
            g_fs_sel = 0; g_fs_scr = 0;
        } else {
            clamp_scroll(&g_fs_sel, &g_fs_scr, g_fs_count, LIST_VIS);
        }
    }
    g_dirty = 1;
}

static int get_play_state(void)
{
    if (hal_audio_is_paused())  return 2;
    if (hal_audio_is_playing()) return 1;
    return 0;
}

static void clamp_scroll(int *sel, int *scr, int total, int vis)
{
    if (total <= 0) { *sel = 0; *scr = 0; return; }
    if (*sel < 0) *sel = 0;
    if (*sel >= total) *sel = total - 1;
    if (*sel < *scr) *scr = *sel;
    if (*sel >= *scr + vis) *scr = *sel - vis + 1;
    if (*scr < 0) *scr = 0;
}

static void capture_video_frame_from_fb(void)
{
    if (!g_vid_arena || g_vid_frame_count >= VID_MAX_FRAMES) return;
    uint16_t *dst = g_vid_arena + (size_t)g_vid_frame_count * VID_FRAME_PX;
    /* Native 1:1 240x300 RGB565 fast SDRAM copy (0.5 ms, crisp full LCD sharpness!) */
    memcpy(dst, &g_fb[TOPBAR_H][0], (size_t)VID_FRAME_PX * sizeof(uint16_t));
    g_vid_frame_count++;
}

/* ============================================================================
 *  INIT
 * ============================================================================ */
void ui_init(void)
{
    hal_settings_load(&g_cfg);
    if (g_cfg.wallpaper_idx >= THEME_MODE_COUNT) g_cfg.wallpaper_idx = THEME_DARK_SLATE;
    if (g_cfg.accent_idx >= HI_COUNT) g_cfg.accent_idx = HI_APPLE_BLUE;
    if (g_cfg.brightness < 15 || g_cfg.brightness > 100) g_cfg.brightness = 78;
    if (g_cfg.volume > 100) g_cfg.volume = 70;
    if (g_cfg.lang > LANG_EN) g_cfg.lang = LANG_TR;
    if (g_cfg.font_size > 2) g_cfg.font_size = 1;
    if (g_cfg.rotate_mode > 2) g_cfg.rotate_mode = 0;
    if (g_cfg.verbose_boot > 1) g_cfg.verbose_boot = 1;
    if (g_cfg.power_mode > 2) g_cfg.power_mode = PWR_MODE_BALANCED;

    vboot_set_progress(62);
    vboot_log(VBOOT_OK, "cfg", "/.rockbox/dark_classic.cfg v2 OK");
    vboot_log(VBOOT_OK, "dvfs",
              g_cfg.power_mode == PWR_MODE_PERF ? "Performans: 275MHz + WFI" :
              g_cfg.power_mode == PWR_MODE_MAXSAVE ? "Maksimum: 137/68MHz 1050mV" :
              "Dengeli: 275/137/68MHz + WFI");

    apply_theme_and_font();
    hal_backlight_set(g_cfg.brightness);
    hal_wheel_set_sensitivity(g_cfg.wheel_sens);
    hal_battery_read(&g_bat);
    hal_rtc_read(&g_rtc);

    int ax = 0, ay = 0, az = 0;
    g_accel_ok = (hal_accel_read(&ax, &ay, &az) == 0);
    g_landscape = (g_cfg.rotate_mode == 2) ? 1 : 0;

    vboot_set_progress(72);
    hal_audio_init();
    hal_audio_set_volume(g_cfg.volume);
    hal_audio_set_output(g_cfg.audio_out);
    hal_audio_set_eq(g_cfg.eq_preset);
    {
        HwDiagInfo dg;
        hal_hw_get_diag(&dg);
        char ab[40];
        strcpy(ab, "CS42L58+LM48557 ");
        str_cat(ab, sizeof(ab), dg.spk_ack ? (dg.spk_bus ? "B1 " : "B0 ") : "NoACK ");
        str_cat(ab, sizeof(ab), hal_audio_hp_inserted() ? "HP:1" : "HP:0");
        vboot_log(dg.spk_ack ? VBOOT_OK : VBOOT_WARN, "audio", ab);
        vboot_log(VBOOT_OK, "codec", "MP3 OPUS FLAC OGG M4A WAV");
    }

    vboot_set_progress(82);
    g_track_count = hal_scan_music(g_tracks, MAX_TRACKS, g_artists, MAX_ARTISTS, &g_artist_count);
    if (g_track_count < 0) g_track_count = 0;
    rebuild_track_map(-1);
    if (g_track_count > 0) { g_cur_track = 0; g_cf_idx = 0; }

    g_disk_wp_count = hal_scan_wallpapers(g_disk_wps, MAX_WALLPAPERS_DISK);
    if (g_disk_wp_count < 0) g_disk_wp_count = 0;
    vboot_log_u32(VBOOT_INFO, "music", "", (uint32_t)g_track_count, " tracks indexed");

    vboot_set_progress(92);
    g_ipod_game_count = hal_scan_ipod_games(g_ipod_games, MAX_IPOD_IPG);
    if (g_ipod_game_count < 0) g_ipod_game_count = 0;
    vboot_log_u32(VBOOT_INFO, "games", "4 iPod + ", (uint32_t)g_ipod_game_count, " .ipg bundles");
    vboot_log(VBOOT_INFO, "ai", "SmolLM2-135M arena 59.75MB");

    games_init();
    g_scr = CSCR_MAIN;
    g_dirty = 1;
}

int  ui_is_dirty(void)   { return g_dirty; }
void ui_mark_dirty(void) { g_dirty = 1; }
int  ui_is_sleeping(void){ return g_screen_asleep; }

int ui_wants_fast_loop(void)
{
    if (g_screen_asleep || g_hold_locked) return 0;
    if (g_scr == CSCR_CAMERA || g_scr == CSCR_VIDEOS ||
        g_scr == CSCR_GB_PLAY || g_scr == CSCR_GBA_PLAY) return 1;
    if (g_scr == CSCR_GAMES && g_in_arcade_game && games_is_active_loop()) return 1;
    if (g_scr == CSCR_IPOD_PLAY && ipod_games_needs_fast_loop()) return 1;
    if (g_scr == CSCR_AI_CHAT && llama_is_generating()) return 1;
    return 0;
}

/* ============================================================================
 *  SHARED 2009 CLASSIC LIST ROW (RESPECTS LIVE ADJUSTABLE FONT SIZE & WEIGHT!)
 * ============================================================================ */
static void draw_classic_list_row(int row_idx, const char *label, const char *right_val,
                                  int selected, int has_chevron, int list_w)
{
    const ClassicTheme *th = gfx_get_theme();
    const FontDef *uf = gfx_ui_font();
    int y = LIST_Y0 + row_idx * ROW_H;
    if (selected) {
        gfx_classic_selbar(0, y, list_w, ROW_H);
    } else if (row_idx > 0) {
        gfx_hairline(8, y, list_w - 16);
    }

    uint16_t fg = selected ? 0xFFFF : th->text;
    uint16_t fg_val = selected ? rgb565(228, 242, 255) : th->text_dim;
    int ty = y + (ROW_H - uf->line_h) / 2;

    int right_pad = has_chevron ? 22 : 10;
    if (right_val && right_val[0]) {
        int vw = gfx_measure_text(uf, right_val);
        if (selected) gfx_draw_text_right(uf, list_w - right_pad, ty + 1, right_val, 0x0000, 120);
        gfx_draw_text_right(uf, list_w - right_pad, ty, right_val, fg_val, 255);
        if (selected) gfx_draw_text_clipped(uf, 10, ty + 1, list_w - 18 - vw - right_pad, label, 0x0000, 140);
        gfx_draw_text_clipped(uf, 10, ty, list_w - 18 - vw - right_pad, label, fg, 255);
    } else {
        if (selected) gfx_draw_text_clipped(uf, 10, ty + 1, list_w - 14 - right_pad, label, 0x0000, 140);
        gfx_draw_text_clipped(uf, 10, ty, list_w - 14 - right_pad, label, fg, 255);
    }

    if (has_chevron)
        gfx_draw_chevron(list_w - 11, y + ROW_H / 2, +1, selected ? 0xFFFF : th->text_dim, selected ? 255 : 190);
}

static void draw_apple_clock_hands(int cx, int cy, int r_scale, int dark_hands)
{
    int h_idx = ((g_rtc.hour % 12) * 5 + (g_rtc.min / 12)) % 60;
    int m_idx = g_rtc.min % 60;
    int s_idx = g_rtc.sec % 60;
    uint16_t hc = dark_hands ? rgb565(22, 24, 30) : 0xFFFF;
    int hr_len = (16 * r_scale) / 100;
    int mn_len = (24 * r_scale) / 100;
    int sc_len = (27 * r_scale) / 100;

    gfx_draw_thick_line(cx, cy, cx + (sin60(h_idx) * hr_len) / 256, cy - (cos60(h_idx) * hr_len) / 256, 2, hc, 255);
    gfx_draw_thick_line(cx, cy, cx + (sin60(m_idx) * mn_len) / 256, cy - (cos60(m_idx) * mn_len) / 256, 1, hc, 255);
    gfx_draw_line_aa(cx - (sin60(s_idx) * 5) / 256, cy + (cos60(s_idx) * 5) / 256,
                     cx + (sin60(s_idx) * sc_len) / 256, cy - (cos60(s_idx) * sc_len) / 256,
                     rgb565(242, 46, 42), 255);
    gfx_fill_circle_aa(cx, cy, 2, rgb565(242, 46, 42), 255);
}

/* ============================================================================
 *  SCREEN 0: 2009 APPLE iPOD NANO 5G SPLIT-SCREEN MAIN MENU ("iPod")
 * ============================================================================ */
#define MAIN_ITEM_COUNT 10

static void render_main(void)
{
    const ClassicTheme *th = gfx_get_theme();
    const FontDef *uf = gfx_ui_font();

    gfx_fill_rect(0, TOPBAR_H, SPLIT_X, LCD_H - TOPBAR_H, th->bg);
    gfx_fill_vgrad(SPLIT_X + 1, TOPBAR_H, LCD_W - SPLIT_X - 1, LCD_H - TOPBAR_H, th->split_top, th->split_bot);
    gfx_fill_rect(SPLIT_X, TOPBAR_H, 1, LCD_H - TOPBAR_H, th->split_div);

    int rcx = SPLIT_X + (LCD_W - SPLIT_X) / 2;
    int rcy = 184;
    /* 2009 Leopard/Nano glossy stage spotlight + reflective glass horizon! */
    gfx_classic_spotlight(SPLIT_X + 1, TOPBAR_H, LCD_W - SPLIT_X - 1, LCD_H - TOPBAR_H, rcx, rcy);

    gfx_classic_topbar("iPod", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    const char *items[MAIN_ITEM_COUNT] = {
        L("Müzikler",    "Music"),
        L("Videolar",    "Videos"),
        L("Kamera",      "Camera"),
        L("Fotoğraflar", "Photos"),
        L("Oyunlar",     "Games"),
        "LLaMA AI",
        L("Ekstralar",   "Extras"),
        L("Ayarlar",     "Settings"),
        L("Karıştır",    "Shuffle Songs"),
        L("Çalıyor",     "Now Playing")
    };

    for (int i = 0; i < MAIN_ITEM_COUNT; i++) {
        int sel = (i == g_main_sel);
        int y = LIST_Y0 + i * ROW_H;
        if (sel)
            gfx_classic_selbar(0, y, SPLIT_X, ROW_H);
        else if (i > 0)
            gfx_hairline(8, y, SPLIT_X - 14);

        uint16_t fg = sel ? 0xFFFF : th->text;
        int ty = y + (ROW_H - uf->line_h) / 2;
        if (sel) gfx_draw_text_clipped(uf, 9, ty + 1, SPLIT_X - 22, items[i], 0x0000, 140);
        gfx_draw_text_clipped(uf, 9, ty, SPLIT_X - 22, items[i], fg, 255);
        if (sel)
            gfx_draw_chevron(SPLIT_X - 10, y + ROW_H / 2, +1, 0xFFFF, 255);
    }

    char sub1[32] = "", sub2[16] = "";
    switch (g_main_sel) {
    case 0: /* Müzikler */
        gfx_classic_tile(rcx, rcy, TILE_MUSIC, 1);
        fmt_u32(sub1, (uint32_t)g_track_count);
        str_cat(sub1, sizeof(sub1), L(" Parça", " Songs"));
        break;
    case 1: /* Videolar */
        gfx_classic_tile(rcx, rcy, TILE_VIDEOS, 1);
        strcpy(sub1, g_vid_frame_count > 0 ? L("1 Klip", "1 Clip") : L("Video", "Videos"));
        break;
    case 2: /* Kamera (Iconic 2009 Sapphire Glass Lens!) */
        gfx_classic_tile(rcx, rcy, TILE_CAMERA, 1);
        strcpy(sub1, L("Foto & Video", "Photo & Video"));
        break;
    case 3: /* Fotoğraflar */
        if (g_cam_photo_count > 0) {
            int last_slot = (g_cam_photo_head - 1 + UI_MAX_PHOTOS) % UI_MAX_PHOTOS;
            const uint16_t *src = g_cam_photos[last_slot];
            int px0 = rcx - 44, py0 = rcy - 44;
            for (int yy = 0; yy < 88; yy++) {
                int sy = (yy * LCD_H) / 88;
                for (int xx = 0; xx < 88; xx++)
                    g_fb[py0 + yy][px0 + xx] = src[sy * LCD_W + (xx * LCD_W) / 88];
            }
            gfx_fill_rect(px0, py0, 88, 1, 0xFFFF);
            gfx_fill_rect(px0, py0 + 87, 88, 1, th->split_div);
            gfx_fill_rect(px0, py0, 1, 88, th->split_div);
            gfx_fill_rect(px0 + 87, py0, 1, 88, th->split_div);
        } else {
            gfx_classic_tile(rcx, rcy, TILE_PHOTOS, 1);
        }
        fmt_u32(sub1, (uint32_t)(g_cam_photo_count + g_disk_wp_count));
        str_cat(sub1, sizeof(sub1), L(" Fotoğraf", " Photos"));
        break;
    case 4: /* Oyunlar */
        gfx_classic_tile(rcx, rcy, TILE_GAMES, 1);
        strcpy(sub1, L("GBA • GB • 3 Oyun", "GBA • GB • 3 Games"));
        break;
    case 5: /* SmolLM2 135M AI (Iconic 2009 Purple Genius Atom!) */
        gfx_classic_tile(rcx, rcy, TILE_SHUFFLE, 1);
        strcpy(sub1, "SmolLM2 135M");
        break;
    case 6: /* Ekstralar */
        gfx_classic_tile(rcx, rcy, TILE_CLOCK, 1);
        fmt_2d(sub1, g_rtc.hour); str_cat(sub1, sizeof(sub1), ":");
        fmt_2d(sub2, g_rtc.min);  str_cat(sub1, sizeof(sub1), sub2);
        break;
    case 7: /* Ayarlar */
        gfx_classic_tile(rcx, rcy, TILE_SETTINGS, 1);
        strcpy(sub1, L("Pil %", "Bat "));
        fmt_u32(sub2, (uint32_t)g_bat.percent);
        str_cat(sub1, sizeof(sub1), sub2);
        if (is_en()) str_cat(sub1, sizeof(sub1), "%");
        break;
    case 8: /* Karıştır */
        gfx_classic_tile(rcx, rcy, TILE_NOTE, 1);
        strcpy(sub1, L("Karışık Çal", "Shuffle All"));
        break;
    default: { /* Çalıyor */
        const uint16_t *art = (g_cur_track >= 0 && g_cur_track < g_track_count)
                                ? album_art_get_hero(g_cur_track, g_tracks[g_cur_track].path) : NULL;
        gfx_classic_album_art_img(rcx - 46, rcy - 46, 92, art, ART_HERO_SZ,
                                  (uint32_t)(g_cur_track >= 0 ? g_cur_track : 0), 1);
        if (g_cur_track >= 0 && g_cur_track < g_track_count)
            str_copy(sub1, sizeof(sub1), g_tracks[g_cur_track].title);
        break;
    }
    }

    if (sub1[0])
        gfx_draw_text_marquee(&font_micro, SPLIT_X + 6, rcy + 82, LCD_W - SPLIT_X - 12,
                              sub1, rgb565(204, 214, 232), g_now_ms, 1);
}

/* ============================================================================
 *  SCREEN 1: MÜZİKLER
 * ============================================================================ */
#define MUSIC_SUB_COUNT 7

static void render_music_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Müzikler", "Music"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    const char *items[MUSIC_SUB_COUNT] = {
        "Cover Flow",
        L("Parçalar",       "Songs"),
        L("Sanatçılar",     "Artists"),
        L("Çalıyor",        "Now Playing"),
        L("Karıştır",       "Shuffle Songs"),
        L("Ekolayzır",      "EQ"),
        L("Dosyalar",       "Files")
    };

    char cnt[16];
    for (int i = 0; i < MUSIC_SUB_COUNT; i++) {
        const char *val = NULL;
        if (i == 1) { fmt_u32(cnt, (uint32_t)g_track_count); val = cnt; }
        else if (i == 2) { fmt_u32(cnt, (uint32_t)g_artist_count); val = cnt; }
        draw_classic_list_row(i, items[i], val, i == g_music_sel, 1, LCD_W);
    }
}

/* ============================================================================
 *  SCREEN 2 & 3: PARÇALAR & SANATÇILAR
 * ============================================================================ */
static void render_tracks(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    const char *hdr = (g_filter_artist >= 0 && g_filter_artist < g_artist_count)
                        ? g_artists[g_filter_artist].name : L("Parçalar", "Songs");
    gfx_classic_topbar(hdr, g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    if (g_track_map_n <= 0) {
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 180, L("Parça bulunamadı", "No songs found"), th->text_dim, 255);
        return;
    }
    int list_w = (g_track_map_n > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_track_scr + i;
        if (idx >= g_track_map_n) break;
        int tid = g_track_map[idx];
        int sel = (idx == g_track_sel);
        draw_classic_list_row(i, g_tracks[tid].title, NULL, sel, 0, list_w);
        if (tid == g_cur_track && hal_audio_is_playing())
            gfx_draw_play_glyph(list_w - 12, LIST_Y0 + i * ROW_H + ROW_H / 2, 4, sel ? 0xFFFF : th->accent);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_track_scr, LIST_VIS, g_track_map_n);
}

static void render_artists(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Sanatçılar", "Artists"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    if (g_artist_count <= 0) {
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 180, L("Sanatçı yok", "No artists"), th->text_dim, 255);
        return;
    }
    int list_w = (g_artist_count > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    char cnt[16];
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_artist_scr + i;
        if (idx >= g_artist_count) break;
        fmt_u32(cnt, g_artists[idx].track_count);
        draw_classic_list_row(i, g_artists[idx].name, cnt, idx == g_artist_sel, 1, list_w);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_artist_scr, LIST_VIS, g_artist_count);
}

/* ============================================================================
 *  SCREEN 4: ÇALIYOR / NOW PLAYING (WITH SMOOTH APPLE MARQUEE — ZERO OVERFLOW!)
 * ============================================================================ */
static const char *eq_name(int idx)
{
    static const char *TR[] = { "Normal", "Bas", "Vokal", "Canlı" };
    static const char *EN[] = { "Flat", "Bass", "Vocal", "Bright" };
    return is_en() ? EN[idx % 4] : TR[idx % 4];
}

static void render_now_playing(void)
{
    const ClassicTheme *th = gfx_get_theme();
    if (g_cur_track < 0 || g_cur_track >= g_track_count) {
        gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
        gfx_classic_topbar(L("Çalıyor", "Now Playing"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 180, L("Parça seçilmedi", "Nothing Playing"), th->text_dim, 255);
        return;
    }

    const TrackInfo *tr = &g_tracks[g_cur_track];
    const uint16_t *art = album_art_get_hero(g_cur_track, tr->path);

    /* Widescreen 376x240 Landscape Now Playing when tilted or Yatay mode active! */
    if (g_landscape) {
        gfx_land_vgrad(0, 0, 376, 178, th->is_light ? rgb565(34, 42, 56) : rgb565(26, 32, 46), rgb565(6, 8, 12));
        gfx_land_vgrad(0, 178, 376, 62, rgb565(14, 17, 24), rgb565(0, 0, 0));
        gfx_land_rect_a(0, 178, 376, 1, 0xFFFF, 34);

        /* Top minimal bar with codec badge + battery % */
        char hdr_l[32], hdr_r[24], bp[8];
        strcpy(hdr_l, L("Çalıyor", "Now Playing"));
        {
            const char *ft = hal_audio_format_tag();
            if (ft && ft[0]) { str_cat(hdr_l, sizeof(hdr_l), " • "); str_cat(hdr_l, sizeof(hdr_l), ft); }
        }
        fmt_u32(bp, (uint32_t)g_bat.percent);
        strcpy(hdr_r, bp); str_cat(hdr_r, sizeof(hdr_r), "%");
        gfx_land_text(&font_micro, 12, 6, hdr_l, rgb565(184, 194, 214));
        gfx_land_text(&font_micro, 332, 6, hdr_r, g_bat.charging ? rgb565(106, 238, 128) : rgb565(220, 228, 244));

        /* Left hero album artwork (144x144) with glossy floor reflection */
        gfx_land_cover_quad_img(92, 108, 140, 140, 140, art, ART_HERO_SZ, (uint32_t)g_cur_track, 1);

        /* Right track metadata + scrubber / volume */
        gfx_land_text_centered(&font_title,      270, 56,  196, tr->title,  0xFFFF);
        gfx_land_text_centered(gfx_ui_font(),    270, 82,  196, tr->artist, rgb565(188, 198, 218));
        gfx_land_text_centered(&font_micro,      270, 106, 196, tr->album,  rgb565(146, 158, 180));

        if (g_now_ms < g_vol_show_until) {
            gfx_land_scrubber(178, 148, 182, 12, g_cfg.volume * 10);
            char vbuf[16]; strcpy(vbuf, L("Ses: ", "Vol: "));
            fmt_u32(bp, g_cfg.volume); str_cat(vbuf, sizeof(vbuf), bp); str_cat(vbuf, sizeof(vbuf), "%");
            gfx_land_text_centered(&font_micro, 269, 166, 180, vbuf, 0xFFFF);
        } else {
            uint32_t el = 0, tot = 1; int pm = 0;
            hal_audio_get_progress(&el, &tot, &pm);
            gfx_land_scrubber(178, 148, 182, 12, pm);
            char s_el[16], s_rem[16];
            fmt_mmss(s_el, el);
            s_rem[0] = '-';
            fmt_mmss(s_rem + 1, tot > el ? (tot - el) : 0);
            gfx_land_text(&font_micro, 178, 165, s_el,  rgb565(174, 184, 204));
            gfx_land_text(&font_micro, 318, 165, s_rem, rgb565(174, 184, 204));
        }
        return;
    }

    gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
    gfx_classic_spotlight(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, LCD_W / 2, 128);
    gfx_classic_topbar(L("Çalıyor", "Now Playing"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    char cbuf[32], tbuf[16];
    fmt_u32(cbuf, (uint32_t)(g_cur_track + 1));
    str_cat(cbuf, sizeof(cbuf), " / ");
    fmt_u32(tbuf, (uint32_t)g_track_count);
    str_cat(cbuf, sizeof(cbuf), tbuf);
    gfx_draw_text(&font_micro, 12, 31, cbuf, th->text_dim, 240);
    {
        char rtag[32];
        const char *ft = hal_audio_format_tag();
        if (ft && ft[0]) {
            str_copy(rtag, sizeof(rtag), ft);
            str_cat(rtag, sizeof(rtag), " • ");
            str_cat(rtag, sizeof(rtag), eq_name(g_cfg.eq_preset));
        } else {
            str_copy(rtag, sizeof(rtag), eq_name(g_cfg.eq_preset));
        }
        gfx_draw_text_right(&font_micro, LCD_W - 12, 31, rtag, th->text_dim, 240);
    }

    gfx_classic_album_art_img((LCD_W - 160) / 2, 48, 160, art, ART_HERO_SZ, (uint32_t)g_cur_track, 1);

    /* STRICTLY CLIPPED SMOOTH APPLE MARQUEE — long titles NEVER overflow screen! */
    gfx_draw_text_marquee(&font_title, 12, 238, LCD_W - 24, tr->title,  th->text,     g_now_ms, 1);
    gfx_draw_text_marquee(gfx_ui_font(), 12, 264, LCD_W - 24, tr->artist, th->text_dim, g_now_ms, 1);
    gfx_draw_text_marquee(&font_micro, 12, 286, LCD_W - 24, tr->album,  th->text_dim, g_now_ms, 1);

    if (g_now_ms < g_vol_show_until) {
        gfx_draw_speaker_glyph(22, 338, th->text);
        gfx_classic_scrubber(36, 332, LCD_W - 76, 12, g_cfg.volume * 10);
        char vbuf[12];
        fmt_u32(vbuf, g_cfg.volume); str_cat(vbuf, sizeof(vbuf), "%");
        gfx_draw_text_right(&font_micro, LCD_W - 10, 333, vbuf, th->text, 245);
    } else {
        uint32_t el = 0, tot = 1; int pm = 0;
        hal_audio_get_progress(&el, &tot, &pm);
        gfx_classic_scrubber(14, 332, LCD_W - 28, 12, pm);
        char s_el[16], s_rem[16];
        fmt_mmss(s_el, el);
        s_rem[0] = '-';
        fmt_mmss(s_rem + 1, tot > el ? (tot - el) : 0);
        gfx_draw_text(&font_micro, 14, 349, s_el, th->text_dim, 240);
        gfx_draw_text_right(&font_micro, LCD_W - 14, 349, s_rem, th->text_dim, 240);
    }
}

/* ============================================================================
 *  SCREEN 5: ICONIC 2009 APPLE 3D COVER FLOW (LANDSCAPE 376x240 + 3D GLIDE!)
 *   frac in -256..+256 smoothly interpolates every cover across 3D slots!
 * ============================================================================ */
static void render_cover_flow_at(int frac)
{
    const ClassicTheme *th = gfx_get_theme();
    /* Glossy 2009 black Cover Flow stage with horizon line */
    gfx_land_vgrad(0, 0, 376, 166, th->is_light ? rgb565(34, 42, 56) : rgb565(22, 26, 38), rgb565(4, 5, 8));
    gfx_land_vgrad(0, 166, 376, 74, rgb565(14, 17, 24), rgb565(0, 0, 0));
    gfx_land_rect_a(0, 166, 376, 1, 0xFFFF, 36);

    /* Minimal translucent Cover Flow top strip with battery % */
    gfx_land_text(&font_micro, 12, 6, "Cover Flow", rgb565(170, 182, 204));
    {
        char bp[12]; fmt_u32(bp, (uint32_t)g_bat.percent); str_cat(bp, sizeof(bp), "%");
        gfx_land_text(&font_micro, 336, 6, bp, g_bat.charging ? rgb565(106, 238, 128) : rgb565(200, 210, 230));
    }
    if (g_track_count > 0) {
        char cbuf[24], tb[12];
        fmt_u32(cbuf, (uint32_t)(g_cf_idx + 1)); str_cat(cbuf, sizeof(cbuf), " / ");
        fmt_u32(tb, (uint32_t)g_track_count); str_cat(cbuf, sizeof(cbuf), tb);
        gfx_land_text_centered(&font_micro, 188, 6, 100, cbuf, rgb565(170, 182, 204));
    }

    int n = g_track_count > 0 ? g_track_count : 5;
    int idx = g_cf_idx % n;

    /* 7 3D Cover Flow slots: d = -3, -2, -1, 0 (hero), +1, +2, +3 */
    static const int CF_CX[7] = { -12,  44,  94, 188, 282, 332, 388 };
    static const int CF_CY[7] = { 104, 104, 104, 102, 104, 104, 104 };
    static const int CF_W[7]  = {  42,  46,  54, 124,  54,  46,  42 };
    static const int CF_HL[7] = {  86,  98, 114, 124,  84,  72,  62 };
    static const int CF_HR[7] = {  62,  72,  84, 124, 114,  98,  86 };

    /* Draw back-to-front so whichever cover is closer to center (188) always sits on top! */
    static const int ORDER_R[5] = { -2, +2, -1, +1, 0 }; /* moving right -> 0 rises over -1 */
    static const int ORDER_L[5] = { +2, -2, +1, -1, 0 }; /* moving left  -> 0 rises over +1 */
    const int *order = (frac < 0) ? ORDER_L : ORDER_R;

    for (int oi = 0; oi < 5; oi++) {
        int d = order[oi];
        if ((d == -2 || d == +2) && n <= 2) continue;
        if ((d == -1 || d == +1) && n <= 1) continue;

        int slot0 = d + 3; /* 1..5 */
        int slot1 = (frac >= 0) ? (slot0 + 1) : (slot0 - 1);
        int t = (frac >= 0) ? frac : -frac; /* 0..256 */
        int cx = CF_CX[slot0] + ((CF_CX[slot1] - CF_CX[slot0]) * t) / 256;
        int cy = CF_CY[slot0] + ((CF_CY[slot1] - CF_CY[slot0]) * t) / 256;
        int w  = CF_W[slot0]  + ((CF_W[slot1]  - CF_W[slot0])  * t) / 256;
        int hl = CF_HL[slot0] + ((CF_HL[slot1] - CF_HL[slot0]) * t) / 256;
        int hr = CF_HR[slot0] + ((CF_HR[slot1] - CF_HR[slot0]) * t) / 256;

        int ti = (idx + d + n * 4) % n;
        int use_hero = (d == 0 && t < 160);
        const uint16_t *art = NULL;
        int art_sz = ART_CF_SZ;
        if (g_track_count > 0) {
            if (use_hero) { art = album_art_get_hero(ti, g_tracks[ti].path); art_sz = ART_HERO_SZ; }
            else          { art = album_art_get_cf(ti, g_tracks[ti].path);   art_sz = ART_CF_SZ; }
        }
        gfx_land_cover_quad_img(cx, cy, w, hl, hr, art, art_sz, (uint32_t)ti, 1);
    }

    /* Song title & artist centered cleanly below stage */
    if (g_track_count > 0) {
        const TrackInfo *tr = &g_tracks[idx];
        gfx_land_text_centered(&font_ui_md_bold, 188, 188, 340, tr->title, 0xFFFF);
        gfx_land_text_centered(&font_ui_sm_reg,  188, 208, 340, tr->artist, rgb565(178, 188, 208));
    } else {
        gfx_land_text_centered(&font_ui_md_bold, 188, 194, 340, L("Parça yok", "No Music"), 0xFFFF);
    }
}

static void render_cover_flow(void)
{
    render_cover_flow_at(0);
}

/* ============================================================================
 *  SCREEN 6: KAMERA (BOTH PHOTO CAPTURE AND REAL MOTION VIDEO RECORDING!)
 * ============================================================================ */
static const char *cam_fx_name(int fx)
{
    static const char *TR[] = { "Normal", "Siyah-Beyaz", "Sepya", "Vintage", "Termal", "Negatif" };
    static const char *EN[] = { "Normal", "Mono", "Sepia", "Vintage", "Thermal", "Negative" };
    return is_en() ? EN[fx % CAM_EFFECT_COUNT] : TR[fx % CAM_EFFECT_COUNT];
}

static void render_camera(void)
{
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, 0x0000);
    int ok = hal_camera_render_viewfinder(g_fb, TOPBAR_H, LCD_H, g_cam_effect, g_cam_zoom);

    CameraStatus cst;
    hal_camera_get_status(&cst);

    /* Capture crisp native 240x300 live video frames at ~24-28 FPS (up to 360 frames / ~15s!) */
    if (g_cam_recording && ok && g_vid_arena &&
        (g_now_ms - g_cam_rec_last_ms) >= 34u &&
        (cst.frames == 0u || cst.frames != g_cam_rec_last_hw_frame)) {
        g_cam_rec_last_ms = g_now_ms;
        g_cam_rec_last_hw_frame = cst.frames;
        capture_video_frame_from_fb();
        if (g_vid_frame_count >= VID_MAX_FRAMES) {
            finalize_video_recording(g_now_ms);
            str_copy(g_cam_toast, sizeof(g_cam_toast), L("Video Kaydedildi", "Video Saved"));
            g_cam_saved_until = g_now_ms + 1800u;
        }
    }
    if (!ok) {
        gfx_draw_text_centered(&font_ui_md_bold, LCD_W / 2, 168,
            L("Kamera başlatılıyor...", "Starting camera..."), rgb565(225, 230, 240), 255);
        char diag[32]; strcpy(diag, "ID "); fmt_hex4(diag + 3, cst.sensor_id);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 194, diag, rgb565(150, 158, 174), 220);
    }

    if (g_cam_grid) {
        int vh = LCD_H - TOPBAR_H - 56;
        gfx_fill_rect_alpha(LCD_W / 3, TOPBAR_H, 1, vh, 0xFFFF, 68);
        gfx_fill_rect_alpha((LCD_W * 2) / 3, TOPBAR_H, 1, vh, 0xFFFF, 68);
        gfx_fill_rect_alpha(0, TOPBAR_H + vh / 3, LCD_W, 1, 0xFFFF, 68);
        gfx_fill_rect_alpha(0, TOPBAR_H + (vh * 2) / 3, LCD_W, 1, 0xFFFF, 68);
    }

    /* Crisp viewfinder corner brackets */
    int bx0 = 14, by0 = TOPBAR_H + 14, bx1 = LCD_W - 15, by1 = LCD_H - 70;
    gfx_fill_rect_alpha(bx0, by0, 12, 1, 0xFFFF, 150); gfx_fill_rect_alpha(bx0, by0, 1, 12, 0xFFFF, 150);
    gfx_fill_rect_alpha(bx1 - 11, by0, 12, 1, 0xFFFF, 150); gfx_fill_rect_alpha(bx1, by0, 1, 12, 0xFFFF, 150);
    gfx_fill_rect_alpha(bx0, by1, 12, 1, 0xFFFF, 150); gfx_fill_rect_alpha(bx0, by1 - 11, 1, 12, 0xFFFF, 150);
    gfx_fill_rect_alpha(bx1 - 11, by1, 12, 1, 0xFFFF, 150); gfx_fill_rect_alpha(bx1, by1 - 11, 1, 12, 0xFFFF, 150);

    /* Iconic 2009 Apple Red Blinking REC Timer when recording video! */
    if (g_cam_recording) {
        gfx_fill_round_rect(68, TOPBAR_H + 10, 104, 22, 11, rgb565(12, 14, 18), 220);
        if (((g_now_ms / 450u) & 1u) == 0)
            gfx_fill_circle_aa(82, TOPBAR_H + 21, 4, rgb565(245, 36, 36), 255);
        char rbuf[20], tmb[12];
        strcpy(rbuf, "REC ");
        fmt_mmss(tmb, (g_now_ms - g_cam_rec_start_ms) / 1000u);
        str_cat(rbuf, sizeof(rbuf), tmb);
        gfx_draw_text(&font_ui_sm_bold, 92, TOPBAR_H + 14, rbuf, 0xFFFF, 255);
    }

    /* 2009 Dark Glossy Camera Control Strip (Photo / Video mode pill!) */
    gfx_fill_rect_alpha(0, LCD_H - 56, LCD_W, 56, rgb565(8, 10, 14), 220);
    gfx_fill_rect_alpha(0, LCD_H - 56, LCD_W, 1, rgb565(78, 86, 104), 200);

    /* Left: Mode indicator (Play toggles Photo <-> Video) + Effect */
    gfx_draw_text(&font_ui_sm_bold, 10, LCD_H - 46,
                  g_cam_video_mode ? L("VİDEO", "VIDEO") : L("FOTO", "PHOTO"),
                  g_cam_video_mode ? rgb565(250, 72, 68) : rgb565(96, 194, 255), 255);
    gfx_draw_text(&font_micro, 10, LCD_H - 22, cam_fx_name(g_cam_effect), rgb565(172, 182, 200), 235);

    /* Center: Iconic Apple Shutter / Video Record Button */
    gfx_stroke_circle_aa(LCD_W / 2, LCD_H - 28, 18, 2, 0xFFFF, 255);
    if (g_cam_video_mode) {
        if (g_cam_recording)
            gfx_fill_round_rect(LCD_W / 2 - 7, LCD_H - 35, 14, 14, 3, rgb565(242, 42, 42), 255);
        else
            gfx_fill_circle_aa(LCD_W / 2, LCD_H - 28, 13, rgb565(236, 38, 38), 255);
    } else {
        gfx_fill_circle_aa(LCD_W / 2, LCD_H - 28, 13, 0xFFFF, 245);
    }

    /* Right: Zoom + Saved count */
    static const char *ZOOMS[] = { "1.0x", "1.5x", "2.0x" };
    gfx_draw_text_right(&font_ui_sm_bold, LCD_W - 10, LCD_H - 46, ZOOMS[g_cam_zoom % 3], rgb565(252, 212, 64), 255);
    char gcnt[20];
    if (g_cam_video_mode) {
        fmt_u32(gcnt, (uint32_t)g_vid_frame_count); str_cat(gcnt, sizeof(gcnt), " fr");
    } else {
        fmt_u32(gcnt, (uint32_t)g_cam_photo_count); str_cat(gcnt, sizeof(gcnt), L(" Foto", " Pics"));
    }
    gfx_draw_text_right(&font_micro, LCD_W - 10, LCD_H - 22, gcnt, rgb565(166, 176, 194), 220);

    if (g_now_ms < g_cam_saved_until && g_cam_toast[0]) {
        gfx_fill_round_rect(54, TOPBAR_H + 14, 132, 22, 11, rgb565(12, 16, 24), 230);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, TOPBAR_H + 20, g_cam_toast, 0xFFFF, 255);
    }
    if (g_now_ms < g_cam_flash_until)
        gfx_fill_rect_alpha(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, 0xFFFF, 205);

    gfx_classic_topbar(g_cam_video_mode ? L("Video Kamera", "Video Camera") : L("Kamera", "Camera"),
                       g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
}

/* ============================================================================
 *  SCREEN 7: VİDEOLAR / RECORDED VIDEO PLAYER (PORTRAIT + WIDESCREEN LANDSCAPE!)
 * ============================================================================ */
static void render_videos(void)
{
    const ClassicTheme *th = gfx_get_theme();
    if (g_vid_frame_count <= 0 || !g_vid_arena) {
        gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
        gfx_classic_topbar(L("Videolar", "Videos"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        gfx_classic_tile(LCD_W / 2, 164, TILE_VIDEOS, 1);
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 246, L("Henüz video kaydı yok", "No recorded videos"), th->text, 255);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 272, L("Kamera -> Play: Video -> Select: Kayıt", "Camera -> Play: Video -> Select: Rec"), th->text_dim, 220);
        return;
    }

    if (g_vid_play_frame >= g_vid_frame_count) g_vid_play_frame = 0;
    const uint16_t *frame = g_vid_arena + (size_t)g_vid_play_frame * VID_FRAME_PX;

    if (g_landscape) {
        /* Widescreen 376x240 Video Playback (aspect-correct crisp 192x240 centered!) */
        gfx_land_rect(0, 0, 376, 240, 0x0000);
        const int vw = 192, vh = 240, ox = (376 - vw) / 2;
        uint16_t sx_lut[192];
        for (int dx = 0; dx < vw; dx++) sx_lut[dx] = (uint16_t)((dx * VID_W) / vw);
        for (int dy = 0; dy < vh; dy++) {
            int sy = (dy * VID_H) / vh;
            const uint16_t *srow = frame + sy * VID_W;
            for (int dx = 0; dx < vw; dx++)
                gfx_land_px(ox + dx, dy, srow[sx_lut[dx]]);
        }
        gfx_land_rect_a(0, 214, 376, 26, rgb565(8, 10, 14), 190);
        int pm = (g_vid_frame_count > 1) ? ((g_vid_play_frame * 340) / (g_vid_frame_count - 1)) : 340;
        gfx_land_rect(18, 224, 340, 6, rgb565(46, 52, 64));
        gfx_land_rect(18, 224, pm, 6, th->accent);
        return;
    }

    /* Native 1:1 240x300 HD Video Playback (zero blur, instant SDRAM memcpy!) */
    memcpy(&g_fb[TOPBAR_H][0], frame, (size_t)VID_FRAME_PX * sizeof(uint16_t));
    gfx_fill_rect(0, TOPBAR_H + VID_H, LCD_W, LCD_H - (TOPBAR_H + VID_H), rgb565(10, 12, 16));
    gfx_fill_rect(0, TOPBAR_H + VID_H, LCD_W, 1, rgb565(56, 62, 76));
    gfx_classic_topbar(L("HD Video (240x300)", "HD Video (240x300)"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    int pm = (g_vid_frame_count > 1) ? ((g_vid_play_frame * 1000) / (g_vid_frame_count - 1)) : 1000;
    gfx_classic_scrubber(16, 332, LCD_W - 32, 12, pm);
    char info[40], f1[8], f2[8], fpsb[8];
    fmt_u32(f1, (uint32_t)(g_vid_play_frame + 1));
    fmt_u32(f2, (uint32_t)g_vid_frame_count);
    uint32_t fps = (g_vid_frame_ms > 0u) ? (1000u / g_vid_frame_ms) : 25u;
    fmt_u32(fpsb, fps);
    strcpy(info, g_vid_playing ? L("Oynat ", "Play ") : L("Duraklat ", "Pause "));
    str_cat(info, sizeof(info), f1); str_cat(info, sizeof(info), "/"); str_cat(info, sizeof(info), f2);
    str_cat(info, sizeof(info), " • "); str_cat(info, sizeof(info), fpsb); str_cat(info, sizeof(info), "fps");
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 352, info, th->text_dim, 240);
}

/* ============================================================================
 *  SCREEN 8: FOTOĞRAFLAR (PORTRAIT + WIDESCREEN LANDSCAPE!)
 * ============================================================================ */
static void render_photos(void)
{
    const ClassicTheme *th = gfx_get_theme();
    int total = g_cam_photo_count + g_disk_wp_count;
    gfx_fill_rect(0, 0, LCD_W, LCD_H, th->bg);

    if (total <= 0) {
        gfx_classic_topbar(L("Fotoğraflar", "Photos"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        gfx_classic_tile(LCD_W / 2, 168, TILE_PHOTOS, 1);
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 248, L("Henüz fotoğraf yok", "No photos yet"), th->text_dim, 255);
        return;
    }

    if (g_photo_idx >= total) g_photo_idx = 0;
    if (g_photo_idx < 0) g_photo_idx = total - 1;

    const uint16_t *src = NULL;
    char title[36];
    if (g_photo_idx < g_cam_photo_count) {
        int slot = (g_cam_photo_head - 1 - g_photo_idx + UI_MAX_PHOTOS * 4) % UI_MAX_PHOTOS;
        src = g_cam_photos[slot];
        strcpy(title, L("Kamera #", "Shot #"));
        char n[8]; fmt_u32(n, (uint32_t)(g_cam_photo_count - g_photo_idx));
        str_cat(title, sizeof(title), n);
    } else {
        int di = g_photo_idx - g_cam_photo_count;
        if (g_photo_disk_loaded != di) {
            if (hal_load_bmp_wallpaper(g_disk_wps[di].path, g_photo_disk_buf) == 0)
                g_photo_disk_loaded = di;
        }
        src = g_photo_disk_buf;
        str_copy(title, sizeof(title), g_disk_wps[di].name);
    }

    if (g_landscape) {
        for (int ly = 0; ly < 240; ly++) {
            int sy = (ly * LCD_H) / 240;
            for (int lx = 0; lx < 376; lx++)
                gfx_land_px(lx, ly, src[sy * LCD_W + (lx * LCD_W) / 376]);
        }
        if (g_photo_hud) {
            gfx_land_rect_a(0, 0, 376, 22, rgb565(8, 10, 14), 195);
            gfx_land_text(&font_ui_sm_bold, 10, 4, title, 0xFFFF);
        }
        return;
    }

    memcpy(g_fb, src, sizeof(g_fb));
    if (g_photo_hud) {
        char hdr[48], b1[12], b2[12];
        fmt_u32(b1, (uint32_t)(g_photo_idx + 1)); fmt_u32(b2, (uint32_t)total);
        strcpy(hdr, title); str_cat(hdr, sizeof(hdr), " (");
        str_cat(hdr, sizeof(hdr), b1); str_cat(hdr, sizeof(hdr), "/");
        str_cat(hdr, sizeof(hdr), b2); str_cat(hdr, sizeof(hdr), ")");
        gfx_classic_topbar(hdr, g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
    }
}

/* ============================================================================
 *  SCREEN 9 & 10: OYUNLAR (2009 CLASSIC DARK MENU + GBA + GB + 3 ARCADE GAMES!)
 * ============================================================================ */
#define GAMES_LIST_COUNT 6

static void render_games_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    if (g_in_arcade_game) {
        if (g_landscape) g_photo_disk_loaded = -1;
        games_render(th->accent, g_cfg.lang, g_now_ms, g_landscape, g_photo_disk_buf);
        return;
    }
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Oyunlar", "Games"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    const char *items[GAMES_LIST_COUNT] = {
        L("Orijinal iPod Oyunları", "Original iPod Games"),
        "Game Boy Advance",
        L("Game Boy Emülatör", "Game Boy Emulator"),
        "Brickout Pro",
        "Tetrix",
        "Starwing"
    };
    const char *tags[GAMES_LIST_COUNT] = { ".ipg", "GBA", "GB", "Arcade", "Puzzle", "30 FPS" };
    for (int i = 0; i < GAMES_LIST_COUNT; i++)
        draw_classic_list_row(i, items[i], tags[i], i == g_games_sel, 1, LCD_W);

    /* Showcase authentic 2009 3D Red Dice artwork in the clean open space below! */
    gfx_classic_tile(LCD_W / 2, 276, TILE_GAMES, 1);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 356,
        L("E:\\Games\\ -> .ipg / .gba / .gb", "Place .ipg / .gba / .gb in E:\\Games\\"),
        th->text_dim, 215);
}

static void render_ipod_games_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Orijinal iPod Oyunları", "Original iPod Games"),
                       g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    const char *builtin_names[4] = {
        "Vortex 360°",
        "Klondike Solitaire",
        L("Maze (İvmeölçer)", "Maze (Tilt)"),
        L("Müzik Testi", "Music Quiz")
    };
    const char *builtin_tags[4] = { "3D", "52", "Tilt", "MP3" };

    int total = 4 + g_ipod_game_count;
    int list_w = (total > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_ipod_scr + i;
        if (idx >= total) break;
        if (idx < 4) {
            draw_classic_list_row(i, builtin_names[idx], builtin_tags[idx], idx == g_ipod_sel, 1, list_w);
        } else {
            const IpodGameEntry *e = &g_ipod_games[idx - 4];
            const char *tag = e->native_match ? "PLAY" : (e->has_drm ? "DRM" : ".ipg");
            draw_classic_list_row(i, e->name, tag, idx == g_ipod_sel, 1, list_w);
        }
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_ipod_scr, LIST_VIS, total);
}

static void render_gba_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar("Game Boy Advance", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    int total = g_gba_rom_count + 1; /* Row 0 = Built-in ARM7 Demo, Rows 1..N = E:\Games\*.gba */
    int list_w = (total > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_gba_scr + i;
        if (idx >= total) break;
        if (idx == 0)
            draw_classic_list_row(i, L("Dahili GBA Demo", "Built-in GBA Demo"), "ARM7", idx == g_gba_sel, 1, list_w);
        else
            draw_classic_list_row(i, g_gba_roms[idx - 1].name, ".gba", idx == g_gba_sel, 1, list_w);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_gba_scr, LIST_VIS, total);
}

static void render_gb_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar("Game Boy (GB)", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    int total = g_gb_rom_count + 1; /* Row 0 = Built-in Demo, Rows 1..N = E:\Games\*.gb */
    int list_w = (total > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_gb_scr + i;
        if (idx >= total) break;
        if (idx == 0)
            draw_classic_list_row(i, L("Dahili GB Demo", "Built-in GB Demo"), "32K", idx == g_gb_sel, 1, list_w);
        else
            draw_classic_list_row(i, g_gb_roms[idx - 1].name, ".gb", idx == g_gb_sel, 1, list_w);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_gb_scr, LIST_VIS, total);
}

/* ============================================================================
 *  2009 CLASSIC DARK LLAMA-32M AI APP (100% NATIVE THEME — ZERO AI SLOP!)
 * ============================================================================ */
static const char *AI_PRESET_PROMPTS[AI_MENU_ITEMS - 1] = {
    "Merhaba! Sen kimsin?",
    "2026 Dünya Kupası'nı kim kazandı?",
    "Artemis II görevi nedir?",
    "Who won the 2026 FIFA World Cup?",
    "What is Apple Intelligence?",
    "Güneş neden oluşur?",
    "Explain gravity simply."
};

static void ai_load_progress_cb(int pct, void *ctx)
{
    (void)ctx;
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
    gfx_classic_topbar("SmolLM2 135M", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
    gfx_classic_tile(LCD_W / 2, 134, TILE_SHUFFLE, 1);
    gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 224, L("135M Model Yükleniyor...", "Loading 135M Model..."), th->text, 255);
    gfx_classic_scrubber(26, 254, LCD_W - 52, 12, pct * 10);
    char pbuf[16]; fmt_u32(pbuf, (uint32_t)pct); str_cat(pbuf, sizeof(pbuf), "%");
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 274, pbuf, th->text_dim, 240);
    hal_lcd_present();
}

static void ai_launch_prompt(const char *prompt)
{
    str_copy(g_ai_prompt, sizeof(g_ai_prompt), prompt);
    g_ai_reply[0] = 0;
    g_ai_scroll = 0;
    g_ai_gen_toks = 0;
    g_ai_prefill_pct = 0;
    g_ai_load_err = 0;
    g_ai_start_ms = g_now_ms;

    if (!llama_is_loaded()) {
        invalidate_video_arena();
        int rc = llama_load_model("/AI/smollm2_135m.n5g", ai_load_progress_cb, NULL);
        if (rc != 0) {
            g_ai_load_err = rc;
            enter_screen(CSCR_AI_CHAT);
            return;
        }
    }
    llama_start_prompt(g_ai_prompt, 56);
    enter_screen(CSCR_AI_CHAT);
}

static void render_ai_menu(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar("SmolLM2 135M", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    const char *labels[AI_MENU_ITEMS] = {
        L("Soru Yaz...",           "Write Prompt..."),
        L("Kendini tanıt",         "Who are you?"),
        L("2026 Dünya Kupası?",    "2026 World Cup (TR)"),
        L("Artemis II nedir?",     "Artemis II Mission"),
        L("2026 World Cup (EN)",   "2026 World Cup"),
        L("Apple Intelligence?",   "Apple Intelligence"),
        L("Güneş neden oluşur?",   "What is the Sun?"),
        L("Yerçekimi nedir?",      "Explain gravity")
    };
    for (int i = 0; i < AI_MENU_ITEMS; i++)
        draw_classic_list_row(i, labels[i], (i == 0) ? L("Klavye", "Type") : NULL, i == g_ai_sel, 1, LCD_W);

    /* Subtle 2009 status footer below list */
    gfx_hairline(8, LCD_H - 28, LCD_W - 16);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 19,
        llama_is_loaded() ? L("SmolLM2 135M • 2026 • SDRAM Hazır", "SmolLM2 135M • 2026 • RAM Ready")
                          : L("SmolLM2 135M • E:\\AI\\smollm2_135m.n5g", "SmolLM2 135M • E:\\AI\\smollm2_135m.n5g"),
        th->text_dim, 225);
}

static void render_ai_input(void)
{
    const ClassicTheme *th = gfx_get_theme();
    const FontDef *uf = gfx_ui_font();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Soru Yaz", "Write Prompt"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    /* Classic 2009 Apple Nano Search input field */
    gfx_fill_rect(10, 40, LCD_W - 20, 74, th->is_light ? rgb565(242, 244, 248) : rgb565(20, 24, 32));
    gfx_fill_rect(10, 40, LCD_W - 20, 1, th->bar_line);
    gfx_fill_rect(10, 113, LCD_W - 20, 1, th->bar_line);
    gfx_fill_rect(10, 40, 1, 74, th->bar_line);
    gfx_fill_rect(LCD_W - 11, 40, 1, 74, th->bar_line);

    char disp[132];
    str_copy(disp, sizeof(disp), g_ai_prompt);
    str_cat(disp, sizeof(disp), "_");
    /* Wrap prompt across 3 lines cleanly */
    int y = 48;
    const char *p = disp;
    for (int ln = 0; ln < 3 && *p; ln++) {
        char row[40]; int rn = 0;
        while (*p && rn < 36) {
            row[rn] = *p; row[rn + 1] = 0;
            if (gfx_measure_text(uf, row) > LCD_W - 34) { row[rn] = 0; break; }
            rn++; p++;
        }
        gfx_draw_text(uf, 17, y, row, th->text, 255);
        y += uf->line_h + 3;
    }

    /* Iconic 2009 iPod Click Wheel Horizontal Letter Ribbon! */
    int ry = 148;
    gfx_fill_vgrad(0, ry - 4, LCD_W, 42, th->bar_top, th->bar_bot);
    gfx_fill_rect(0, ry - 4, LCD_W, 1, th->bar_line);
    gfx_fill_rect(0, ry + 38, LCD_W, 1, th->bar_line);

    /* Center glossy selection pill */
    gfx_classic_selbar(LCD_W / 2 - 18, ry - 1, 36, 36);

    for (int d = -4; d <= 4; d++) {
        int ci = (g_ai_kbd_idx + d + AI_KBD_LEN * 4) % AI_KBD_LEN;
        char ch = AI_KBD_CHARS[ci];
        char s[6];
        if (ch == '_') strcpy(s, "SPC");
        else if (ch == '<') strcpy(s, "DEL");
        else if (ch == '>') strcpy(s, "OK");
        else { s[0] = ch; s[1] = 0; }
        int cx = LCD_W / 2 + d * 30;
        const FontDef *cf = (d == 0) ? (s[1] ? &font_ui_sm_bold : &font_title) : &font_ui_sm_reg;
        int cy = ry + (34 - cf->line_h) / 2;
        gfx_draw_text_centered(cf, cx, cy, s, (d == 0) ? 0xFFFF : th->text_dim, (d == 0) ? 255 : 210);
    }

    gfx_classic_tile(LCD_W / 2, 260, TILE_SHUFFLE, 1);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 344,
        L("Tekerlek: Harf • Sel: Ekle • Play: Gönder", "Wheel: Letter • Sel: Add • Play: Send"),
        th->text_dim, 225);
}

static void render_ai_chat(void)
{
    const ClassicTheme *th = gfx_get_theme();
    const FontDef *uf = gfx_ui_font();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar("SmolLM2 135M", g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    /* Prompt header strip */
    gfx_fill_rect(0, TOPBAR_H, LCD_W, 24, th->is_light ? rgb565(240, 243, 248) : rgb565(20, 24, 32));
    gfx_draw_text_clipped(&font_micro, 10, TOPBAR_H + 6, LCD_W - 20, g_ai_prompt, th->text_dim, 245);
    gfx_hairline(0, TOPBAR_H + 24, LCD_W);

    if (g_ai_load_err != 0) {
        gfx_classic_tile(LCD_W / 2, 152, TILE_SHUFFLE, 1);
        gfx_draw_text_centered(uf, LCD_W / 2, 228, L("Model bulunamadı", "Model not found"), th->text, 255);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 252, "E:\\AI\\smollm2_135m.n5g", th->text_dim, 235);
        return;
    }

    /* Word-wrap live streaming LLaMA output cleanly inside x=10..230 */
    int body_y0 = TOPBAR_H + 30;
    int body_y1 = LCD_H - 26;
    int line_step = uf->line_h + 4;
    int max_vis = (body_y1 - body_y0) / line_step;
    if (max_vis < 4) max_vis = 4;

    char lines[64][48];
    int nlines = 0;
    const char *p = g_ai_reply;
    while (*p == ' ' || *p == '\n') p++;

    while (*p && nlines < 64) {
        if (*p == '\n') { lines[nlines++][0] = 0; p++; continue; }
        int len = 0, last_sp = -1;
        char buf[48];
        while (p[len] && p[len] != '\n' && len < 44) {
            buf[len] = p[len]; buf[len + 1] = 0;
            if (p[len] == ' ') last_sp = len;
            if (gfx_measure_text(uf, buf) > LCD_W - 22) {
                if (last_sp > 0) len = last_sp;
                break;
            }
            len++;
        }
        if (len <= 0) len = 1;
        memcpy(lines[nlines], p, (size_t)len);
        lines[nlines][len] = 0;
        nlines++;
        p += len;
        if (*p == ' ') p++;
    }

    if (llama_is_generating() && nlines > max_vis)
        g_ai_scroll = nlines - max_vis;
    if (g_ai_scroll > nlines - max_vis) g_ai_scroll = nlines - max_vis;
    if (g_ai_scroll < 0) g_ai_scroll = 0;

    if (nlines == 0 && llama_is_generating()) {
        char tbuf[36], nb[8];
        strcpy(tbuf, L("Düşünüyor... ", "Thinking... "));
        fmt_u32(nb, (uint32_t)g_ai_prefill_pct);
        str_cat(tbuf, sizeof(tbuf), nb); str_cat(tbuf, sizeof(tbuf), "%");
        gfx_draw_text_centered(uf, LCD_W / 2, 170, tbuf, th->text_dim, 240);
        gfx_classic_scrubber(40, 198, LCD_W - 80, 10, g_ai_prefill_pct * 10);
    } else {
        for (int i = 0; i < max_vis; i++) {
            int li = g_ai_scroll + i;
            if (li >= nlines) break;
            int y = body_y0 + i * line_step;
            gfx_draw_text(uf, 10, y, lines[li], th->text, 255);
            if (llama_is_generating() && li == nlines - 1) {
                int cx = 10 + gfx_measure_text(uf, lines[li]) + 2;
                if (cx < LCD_W - 14)
                    gfx_fill_rect(cx, y + 2, 6, uf->line_h - 3, th->accent);
            }
        }
        gfx_classic_scrollbar(body_y0, body_y1 - body_y0, g_ai_scroll, max_vis, nlines);
    }

    /* Classic minimal bottom status line */
    gfx_hairline(0, LCD_H - 22, LCD_W);
    char st[48], nb[12];
    if (llama_is_generating()) {
        strcpy(st, L("Üretiliyor • ", "Generating • "));
        fmt_u32(nb, (uint32_t)g_ai_gen_toks); str_cat(st, sizeof(st), nb);
        str_cat(st, sizeof(st), " tok");
    } else {
        strcpy(st, L("Tamamlandı • ", "Done • "));
        fmt_u32(nb, (uint32_t)g_ai_gen_toks); str_cat(st, sizeof(st), nb);
        str_cat(st, sizeof(st), " tok");
    }
    gfx_draw_text(&font_micro, 10, LCD_H - 16, st, th->text_dim, 235);
    gfx_draw_text_right(&font_micro, LCD_W - 10, LCD_H - 16,
        llama_is_generating() ? L("Sel: Durdur", "Sel: Stop") : L("Sel: Tekrar", "Sel: Retry"),
        th->accent, 240);
}

/* ============================================================================
 *  SCREEN 11..13: EKSTRALAR, SAAT, DOSYALAR
 * ============================================================================ */
#define EXTRAS_COUNT 4

static void render_extras(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Ekstralar", "Extras"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
    const char *items[EXTRAS_COUNT] = {
        L("Saat", "Clock"), L("Kronometre", "Stopwatch"),
        L("Sayaç", "Timer"), L("Dosyalar", "File Browser")
    };
    for (int i = 0; i < EXTRAS_COUNT; i++)
        draw_classic_list_row(i, items[i], NULL, i == g_extras_sel, 1, LCD_W);
}

static void render_clock(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
    gfx_classic_spotlight(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, LCD_W / 2, 134);

    const char *tabs[3] = { L("Saat", "Clock"), L("Kronometre", "Stopwatch"), L("Sayaç", "Timer") };
    gfx_classic_topbar(tabs[g_clock_tab % 3], g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    if (g_clock_tab == 0) {
        gfx_classic_tile(LCD_W / 2, 134, TILE_DARKCLK, 1);
        draw_apple_clock_hands(LCD_W / 2, 134, 100, 0);

        char tstr[16], s1[4], s2[4], s3[4];
        fmt_2d(s1, g_rtc.hour); fmt_2d(s2, g_rtc.min); fmt_2d(s3, g_rtc.sec);
        strcpy(tstr, s1); str_cat(tstr, sizeof(tstr), ":");
        str_cat(tstr, sizeof(tstr), s2); str_cat(tstr, sizeof(tstr), ":");
        str_cat(tstr, sizeof(tstr), s3);
        gfx_draw_text_centered(&font_title, LCD_W / 2, 240, tstr, th->text, 255);

        char dstr[24], yr[8];
        fmt_2d(s1, g_rtc.day); fmt_2d(s2, g_rtc.month); fmt_u32(yr, g_rtc.year);
        strcpy(dstr, s1); str_cat(dstr, sizeof(dstr), ".");
        str_cat(dstr, sizeof(dstr), s2); str_cat(dstr, sizeof(dstr), ".");
        str_cat(dstr, sizeof(dstr), yr);
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 272, dstr, th->text_dim, 240);
    } else if (g_clock_tab == 1) {
        uint32_t tot_ms = g_sw_accum_ms + (g_sw_running ? (g_now_ms - g_sw_start_ms) : 0);
        uint32_t sec = tot_ms / 1000, cs = (tot_ms % 1000) / 10;
        char buf[24], scs[4];
        fmt_mmss(buf, sec); str_cat(buf, sizeof(buf), "."); fmt_2d(scs, (int)cs); str_cat(buf, sizeof(buf), scs);
        gfx_draw_text_centered(&font_title, LCD_W / 2, 164, buf, th->text, 255);
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 206,
            g_sw_running ? L("Çalışıyor", "Running") : L("Hazır", "Ready"), th->accent, 255);
    } else {
        int sec = (g_tm_rem_ms + 999) / 1000;
        char buf[16]; fmt_mmss(buf, (uint32_t)(sec > 0 ? sec : 0));
        gfx_draw_text_centered(&font_title, LCD_W / 2, 164, buf, th->text, 255);
        int pm = (g_tm_set_sec > 0) ? (g_tm_rem_ms / g_tm_set_sec) : 0;
        gfx_classic_scrubber(24, 212, LCD_W - 48, 12, pm);
    }

    for (int i = 0; i < 3; i++)
        gfx_fill_circle_aa(LCD_W / 2 - 14 + i * 14, LCD_H - 22, (i == g_clock_tab) ? 4 : 2,
                           (i == g_clock_tab) ? th->accent : th->text_dim, 240);
}

static void render_files(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(g_fs_path, g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    if (g_fs_count <= 0) {
        gfx_draw_text_centered(gfx_ui_font(), LCD_W / 2, 180, L("Klasör boş", "Empty folder"), th->text_dim, 255);
        return;
    }
    int list_w = (g_fs_count > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    char sz[20];
    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_fs_scr + i;
        if (idx >= g_fs_count) break;
        const FsEntry *e = &g_fs_entries[idx];
        const char *val = NULL;
        if (!e->is_dir) {
            const char *badge = file_ext_badge(e->name);
            if (badge) {
                val = badge;
            } else {
                if (e->size >= 1048576u) { fmt_u32(sz, e->size / 1048576u); str_cat(sz, sizeof(sz), "M"); }
                else if (e->size >= 1024u) { fmt_u32(sz, e->size / 1024u); str_cat(sz, sizeof(sz), "K"); }
                else { fmt_u32(sz, e->size); str_cat(sz, sizeof(sz), "B"); }
                val = sz;
            }
        }
        draw_classic_list_row(i, e->name, val, idx == g_fs_sel, e->is_dir, list_w);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_fs_scr, LIST_VIS, g_fs_count);
}

/* ============================================================================
 *  SCREEN 14 & 15: AYARLAR (THEME, COLOR, FONT SIZE/WEIGHT, ROTATE, AUDIO...)
 * ============================================================================ */
#define SET_COUNT 18

static void render_settings(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_rect(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->bg);
    gfx_classic_topbar(L("Ayarlar", "Settings"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    static const char *THEME_TR[] = {
        "Karanlık", "Saf Siyah", "Klasik Açık", "Gece Mavisi",
        "Zümrüt Pro", "Bordo Metal", "Retro Amber", "Siber Mor", "Krem Kağıt"
    };
    static const char *THEME_EN[] = {
        "Dark", "Jet Black", "Classic Light", "Midnight Navy",
        "Emerald Pro", "Product RED", "Retro Amber", "Ultraviolet", "Warm Paper"
    };
    static const char *HI_TR[] = {
        "Apple Mavi", "Grafit", "Kızıl", "Zümrüt", "Turuncu", "Mor", "Gül Altın"
    };
    static const char *HI_EN[] = {
        "Apple Blue", "Graphite", "Crimson", "Emerald", "Amber", "Violet", "Rose Gold"
    };
    static const char *FSZ_TR[]   = { "Küçük", "Normal", "Büyük" };
    static const char *FSZ_EN[]   = { "Small", "Medium", "Large" };
    static const char *ROT_TR[]   = { "Otomatik", "Dikey", "Yatay" };
    static const char *ROT_EN[]   = { "Auto", "Portrait", "Landscape" };
    static const char *OUT_TR[]   = { "Kulaklık", "Hoparlör", "İkisi", "Otomatik" };
    static const char *OUT_EN[]   = { "Headphones", "Speaker", "Both", "Auto" };
    static const char *SENS_TR[]  = { "Düşük", "Orta", "Yüksek" };
    static const char *SENS_EN[]  = { "Low", "Medium", "High" };
    static const char *SLP_TR[]   = { "15 sn", "30 sn", "60 sn", "Kapalı" };
    static const char *SLP_EN[]   = { "15s", "30s", "60s", "Off" };
    static const char *PWR_TR[]   = { "Performans", "Dengeli", "Maksimum" };
    static const char *PWR_EN[]   = { "Perf", "Balanced", "Max Save" };

    int list_w = (SET_COUNT > LIST_VIS) ? (LCD_W - 10) : LCD_W;
    char val[32];

    for (int i = 0; i < LIST_VIS; i++) {
        int idx = g_set_scr + i;
        if (idx >= SET_COUNT) break;
        const char *lbl = "";
        val[0] = 0;
        int chev = 0;
        switch (idx) {
        case 0: lbl = L("Tema", "Theme");
                strcpy(val, is_en() ? THEME_EN[g_cfg.wallpaper_idx % THEME_MODE_COUNT] : THEME_TR[g_cfg.wallpaper_idx % THEME_MODE_COUNT]); break;
        case 1: lbl = L("Seçim Rengi", "Highlight");
                strcpy(val, is_en() ? HI_EN[g_cfg.accent_idx % HI_COUNT] : HI_TR[g_cfg.accent_idx % HI_COUNT]); break;
        case 2: lbl = L("Yazı Boyutu", "Font Size");
                strcpy(val, is_en() ? FSZ_EN[g_cfg.font_size % 3] : FSZ_TR[g_cfg.font_size % 3]); break;
        case 3: lbl = L("Yazı Kalınlığı", "Font Weight");
                strcpy(val, g_cfg.font_bold ? L("Kalın", "Bold") : L("İnce", "Thin")); break;
        case 4: lbl = L("Yatay Mod", "Rotation");
                strcpy(val, is_en() ? ROT_EN[g_cfg.rotate_mode % 3] : ROT_TR[g_cfg.rotate_mode % 3]); break;
        case 5: lbl = L("Ses Çıkışı", "Audio Out");
                strcpy(val, is_en() ? OUT_EN[g_cfg.audio_out % 4] : OUT_TR[g_cfg.audio_out % 4]); break;
        case 6: lbl = L("Pil Tasarrufu", "Battery Opt");
                strcpy(val, is_en() ? PWR_EN[g_cfg.power_mode % 3] : PWR_TR[g_cfg.power_mode % 3]); break;
        case 7: lbl = "Verbose Boot";
                strcpy(val, g_cfg.verbose_boot ? L("Açık", "On") : L("Kapalı", "Off")); break;
        case 8: lbl = L("Dil / Language", "Language");
                strcpy(val, is_en() ? "English" : "Türkçe"); break;
        case 9: lbl = L("Parlaklık", "Brightness");
                fmt_u32(val, g_cfg.brightness); str_cat(val, sizeof(val), "%"); break;
        case 10: lbl = L("Ekolayzır", "EQ");
                 strcpy(val, eq_name(g_cfg.eq_preset)); break;
        case 11: lbl = L("Tekerlek", "Click Wheel");
                 strcpy(val, is_en() ? SENS_EN[g_cfg.wheel_sens % 3] : SENS_TR[g_cfg.wheel_sens % 3]); break;
        case 12: lbl = L("Oto. Uyku", "Backlight");
                 strcpy(val, is_en() ? SLP_EN[g_cfg.sleep_idx % 4] : SLP_TR[g_cfg.sleep_idx % 4]); break;
        case 13: lbl = L("Saat (+1)", "Hour (+1)"); fmt_2d(val, g_rtc.hour); break;
        case 14: lbl = L("Dakika (+1)", "Minute (+1)"); fmt_2d(val, g_rtc.min); break;
        case 15: lbl = L("Hakkında", "About"); chev = 1; break;
        case 16: lbl = L("Yeniden Başlat", "Restart"); break;
        case 17: lbl = L("Kapat", "Power Off"); break;
        }
        draw_classic_list_row(i, lbl, val[0] ? val : NULL, idx == g_set_sel, chev, list_w);
    }
    gfx_classic_scrollbar(LIST_Y0, LCD_H - LIST_Y0, g_set_scr, LIST_VIS, SET_COUNT);
}

static void render_about(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
    gfx_classic_topbar(L("Hakkında", "About"), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());

    /* Iconic 2009 Glossy Black Apple Glass Orb! */
    gfx_classic_tile(LCD_W / 2, 74, TILE_APPLE, 0);

    HwDiagInfo dg;
    hal_hw_get_diag(&dg);

    uint16_t cpu_mhz = 275, vcore_mv = 1200;
    uint8_t  wfi_ok = 0;
    hal_power_get_info(&cpu_mhz, &wfi_ok, &vcore_mv);

    char v1[24], v3[28], v_pwr[28], v_acc[28], v_spk[28];
    fmt_u32(v1, (uint32_t)g_track_count);
    fmt_u32(v3, (uint32_t)g_bat.percent); str_cat(v3, sizeof(v3), "% • ");
    {
        char mv[10]; fmt_u32(mv, (uint32_t)g_bat.mv);
        str_cat(v3, sizeof(v3), mv); str_cat(v3, sizeof(v3), "mV");
    }
    fmt_u32(v_pwr, (uint32_t)cpu_mhz);
    str_cat(v_pwr, sizeof(v_pwr), wfi_ok ? "MHz WFI" : "MHz");

    if (dg.accel_addr) {
        char hx[8];
        strcpy(v_acc, (dg.accel_addr == 0x12u) ? "0x12 " : "0x32 ");
        int ax = dg.ax; if (ax < 0) { str_cat(v_acc, sizeof(v_acc), "-"); ax = -ax; }
        fmt_u32(hx, (uint32_t)ax); str_cat(v_acc, sizeof(v_acc), hx);
        str_cat(v_acc, sizeof(v_acc), ",");
        int ay = dg.ay; if (ay < 0) { str_cat(v_acc, sizeof(v_acc), "-"); ay = -ay; }
        fmt_u32(hx, (uint32_t)ay); str_cat(v_acc, sizeof(v_acc), hx);
    } else {
        strcpy(v_acc, "N/A");
    }

    if (dg.spk_ack) {
        strcpy(v_spk, dg.spk_bus ? "B1 " : "B0 ");
    } else {
        strcpy(v_spk, "NoACK ");
    }
    str_cat(v_spk, sizeof(v_spk), hal_audio_hp_inserted() ? "HP:1 " : "HP:0 ");
    {
        char hx[8];
        fmt_hex4(hx, dg.mikey_r0c);
        str_cat(v_spk, sizeof(v_spk), "0x");
        str_cat(v_spk, sizeof(v_spk), hx + 4);
    }

    struct { const char *k; const char *v; } rows[] = {
        { L("Model", "Model"),         "iPod Nano 5G" },
        { L("Sürüm", "Version"),       "Dark v5 • iPod" },
        { L("Parçalar", "Songs"),      v1 },
        { L("Pil", "Battery"),         v3 },
        { L("Güç / CPU", "Power"),     v_pwr },
        { L("Hoparlör", "Speaker"),    v_spk },
        { L("İvmeölçer", "Accel"),     v_acc },
    };
    int n = (int)(sizeof(rows) / sizeof(rows[0]));
    for (int i = 0; i < n; i++)
        draw_classic_list_row(4 + i, rows[i].k, rows[i].v, 0, 0, LCD_W);
}

static void render_usb_disk(void)
{
    const ClassicTheme *th = gfx_get_theme();
    gfx_fill_vgrad(0, TOPBAR_H, LCD_W, LCD_H - TOPBAR_H, th->split_top, th->bg);
    gfx_classic_topbar(L("USB Disk Modu", "USB Disk Mode"), g_bat.percent, 1, 0, 0);

    uint32_t rd_s = 0, wr_s = 0;
    int busy = 0;
    hal_usb_msc_get_stats(&rd_s, &wr_s, &busy);

    /* Authentic 2009 Apple "Do Not Disconnect" Warning Emblem */
    int cx = LCD_W / 2, cy = 128;
    uint16_t ring = (busy == 2) ? rgb565(250, 152, 36)
                  : (busy == 1) ? rgb565(64, 178, 255)
                                : rgb565(220, 56, 56);
    gfx_fill_circle_aa(cx, cy, 46, rgb565(22, 26, 36), 245);
    gfx_stroke_circle_aa(cx, cy, 44, 5, ring, 255);
    /* Crisp USB / Warning bar inside circle */
    if (busy != 0) {
        int pulse = (int)((g_now_ms / 180u) % 3u);
        for (int i = 0; i < 3; i++) {
            int r = (i == pulse) ? 7 : 4;
            gfx_fill_circle_aa(cx - 20 + i * 20, cy, r, ring, (i == pulse) ? 255 : 140);
        }
    } else {
        gfx_draw_thick_line(cx - 24, cy - 24, cx + 24, cy + 24, 4, ring, 255);
    }

    gfx_draw_text_centered(&font_title, cx, 194,
        L("Bağlantıyı Kesmeyin", "Do Not Disconnect"), th->text, 255);

    const char *st = (busy == 2) ? L("Dosya Yazılıyor...", "Writing Files...")
                   : (busy == 1) ? L("Dosya Okunuyor...",  "Reading Files...")
                                 : L("PC'ye Bağlı • 500 mA Şarj", "PC Connected • 500 mA");
    gfx_draw_text_centered(gfx_ui_font(), cx, 224, st, ring, 255);

    /* Live Read / Write KB counters */
    char info[48], nb[16];
    strcpy(info, "R: "); fmt_u32(nb, rd_s * 4u); str_cat(info, sizeof(info), nb);
    str_cat(info, sizeof(info), " KB   W: "); fmt_u32(nb, wr_s * 4u);
    str_cat(info, sizeof(info), nb); str_cat(info, sizeof(info), " KB");
    gfx_draw_text_centered(&font_micro, cx, 262, info, th->text_dim, 240);

    char binfo[32];
    strcpy(binfo, L("Şarj: %", "Battery: "));
    fmt_u32(nb, (uint32_t)g_bat.percent); str_cat(binfo, sizeof(binfo), nb);
    if (is_en()) str_cat(binfo, sizeof(binfo), "%");
    str_cat(binfo, sizeof(binfo), "  (");
    fmt_u32(nb, (uint32_t)g_bat.mv); str_cat(binfo, sizeof(binfo), nb);
    str_cat(binfo, sizeof(binfo), " mV)");
    gfx_draw_text_centered(&font_micro, cx, 286, binfo, rgb565(106, 238, 128), 245);

    gfx_hairline(16, LCD_H - 42, LCD_W - 32);
    gfx_draw_text_centered(&font_micro, cx, LCD_H - 28,
        L("Orta Tuş (Select): Kapat ve Kullan", "Center (Select): Dismiss & Use"), th->text_dim, 235);
}

/* ============================================================================
 *  MASTER RENDER
 * ============================================================================ */
void ui_render(void)
{
    /* 1. 3D Cover Flow smooth perspective glide when browsing songs sideways! */
    if (g_scr == CSCR_COVER_FLOW && g_cf_anim_dir != 0) {
        int dir = g_cf_anim_dir;
        g_cf_anim_dir = 0;
#ifndef HOST_SIM
        static const int CF_FRACS[4] = { 212, 150, 92, 38 };
        for (int f = 0; f < 4; f++) {
            hal_audio_service();
            render_cover_flow_at(dir * CF_FRACS[f]);
            hal_audio_service();
            hal_lcd_present();
        }
#else
        (void)dir;
#endif
    }

    switch (g_scr) {
    case CSCR_MAIN:        render_main(); break;
    case CSCR_MUSIC_MENU:  render_music_menu(); break;
    case CSCR_TRACKS:      render_tracks(); break;
    case CSCR_ARTISTS:     render_artists(); break;
    case CSCR_NOW_PLAYING: render_now_playing(); break;
    case CSCR_COVER_FLOW:  render_cover_flow(); break;
    case CSCR_VIDEOS:      render_videos(); break;
    case CSCR_CAMERA:      render_camera(); break;
    case CSCR_PHOTOS:      render_photos(); break;
    case CSCR_GAMES:       render_games_menu(); break;
    case CSCR_IPOD_GAMES:  render_ipod_games_menu(); break;
    case CSCR_IPOD_PLAY:
        if (g_landscape) g_photo_disk_loaded = -1;
        ipod_games_render(gfx_get_theme()->accent, g_cfg.lang, g_now_ms, g_landscape, g_photo_disk_buf);
        break;
    case CSCR_IPOD_INFO:
        gfx_classic_topbar(L("iPod Oyunu (.ipg)", "iPod Game (.ipg)"),
                           g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        if (g_ipod_info_idx >= 0 && g_ipod_info_idx < g_ipod_game_count)
            ipod_games_render_ipg_info(&g_ipod_games[g_ipod_info_idx], gfx_get_theme()->accent, g_cfg.lang);
        break;
    case CSCR_GBA_MENU:    render_gba_menu(); break;
    case CSCR_GBA_PLAY:
        gba_emu_render(g_landscape, g_cfg.lang);
        if (!g_landscape) gfx_classic_topbar(gba_emu_get_name(), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        break;
    case CSCR_GB_MENU:     render_gb_menu(); break;
    case CSCR_GB_PLAY:
        gb_emu_render(g_landscape, g_cfg.lang);
        if (!g_landscape) gfx_classic_topbar(gb_emu_get_name(), g_bat.percent, g_bat.charging, g_hold_locked, get_play_state());
        break;
    case CSCR_AI_MENU:     render_ai_menu(); break;
    case CSCR_AI_INPUT:    render_ai_input(); break;
    case CSCR_AI_CHAT:     render_ai_chat(); break;
    case CSCR_EXTRAS:      render_extras(); break;
    case CSCR_CLOCK:       render_clock(); break;
    case CSCR_FILES:       render_files(); break;
    case CSCR_SETTINGS:    render_settings(); break;
    case CSCR_ABOUT:       render_about(); break;
    case CSCR_USB_DISK:    render_usb_disk(); break;
    }

    /* 2. Authentic 2009 3D Screen Rotation Card-Flip Animation (Portrait <-> Landscape!) */
    if (g_rot_anim != 0) {
        g_rot_anim = 0;
        g_trans_dir = 0;
        g_land_slide_dir = 0;
#ifndef HOST_SIM
        static const int ROT_OUT[3] = { 76, 44, 14 };
        static const int ROT_IN[4]  = { 22, 56, 84, 96 };
        for (int f = 0; f < 3; f++) {
            hal_audio_service();
            hal_lcd_present_rotate(g_photo_disk_buf, ROT_OUT[f]);
        }
        for (int f = 0; f < 4; f++) {
            hal_audio_service();
            hal_lcd_present_rotate(&g_fb[0][0], ROT_IN[f]);
        }
#endif
    } else if (g_land_slide_dir != 0) {
        /* 3. Widescreen Landscape Track Switch Horizontal Slide Animation! */
        int dir = g_land_slide_dir;
        g_land_slide_dir = 0;
#ifndef HOST_SIM
        static const int LAND_X[6] = { 78, 158, 232, 294, 338, 364 };
        for (int f = 0; f < 6; f++) {
            hal_audio_service();
            hal_lcd_present_land_slide(g_photo_disk_buf, &g_fb[0][0], LAND_X[f], dir);
        }
#else
        (void)dir;
#endif
    } else if (g_trans_dir != 0) {
        /* 4. Authentic 2009 Apple quadratic ease-out horizontal menu slide transition! */
        int dir = g_trans_dir;
        g_trans_dir = 0;
#ifndef HOST_SIM
        static const int SLIDE_X[7] = { 54, 106, 150, 186, 212, 228, 237 };
        for (int f = 0; f < 7; f++) {
            hal_audio_service();
            hal_lcd_present_slide(g_photo_disk_buf, &g_fb[0][0], SLIDE_X[f], dir, TOPBAR_H);
        }
#else
        (void)dir;
#endif
    }
    g_dirty = 0;
}

/* ============================================================================
 *  INPUT, ACCELEROMETER AUTO-ROTATION & TICK
 * ============================================================================ */
static void handle_settings_activate(int dir)
{
    int d = (dir >= 0) ? 1 : -1;
    switch (g_set_sel) {
    case 0:
        g_cfg.wallpaper_idx = (uint8_t)((g_cfg.wallpaper_idx + d + THEME_MODE_COUNT) % THEME_MODE_COUNT);
        apply_theme_and_font(); hal_settings_save(&g_cfg); break;
    case 1:
        g_cfg.accent_idx = (uint8_t)((g_cfg.accent_idx + d + HI_COUNT) % HI_COUNT);
        apply_theme_and_font(); hal_settings_save(&g_cfg); break;
    case 2:
        g_cfg.font_size = (uint8_t)((g_cfg.font_size + d + 3) % 3);
        apply_theme_and_font(); hal_settings_save(&g_cfg); break;
    case 3:
        g_cfg.font_bold = (uint8_t)(!g_cfg.font_bold);
        apply_theme_and_font(); hal_settings_save(&g_cfg); break;
    case 4:
        g_cfg.rotate_mode = (uint8_t)((g_cfg.rotate_mode + d + 3) % 3);
        if (g_cfg.rotate_mode == 1) g_landscape = 0;
        else if (g_cfg.rotate_mode == 2) g_landscape = 1;
        hal_settings_save(&g_cfg); break;
    case 5:
        g_cfg.audio_out = (uint8_t)((g_cfg.audio_out + d + 4) % 4);
        hal_audio_set_output(g_cfg.audio_out); hal_settings_save(&g_cfg); break;
    case 6:
        g_cfg.power_mode = (uint8_t)((g_cfg.power_mode + d + 3) % 3);
        hal_settings_save(&g_cfg); break;
    case 7:
        g_cfg.verbose_boot = (uint8_t)(!g_cfg.verbose_boot);
        hal_settings_save(&g_cfg); break;
    case 8:
        g_cfg.lang = (uint8_t)(g_cfg.lang == LANG_TR ? LANG_EN : LANG_TR);
        hal_settings_save(&g_cfg); break;
    case 9:
        {
            int b = (int)g_cfg.brightness + d * 12;
            if (b > 100) b = 20; else if (b < 20) b = 100;
            g_cfg.brightness = (uint8_t)b;
            hal_backlight_set(g_cfg.brightness); hal_settings_save(&g_cfg);
        }
        break;
    case 10:
        g_cfg.eq_preset = (uint8_t)((g_cfg.eq_preset + d + 4) % 4);
        hal_audio_set_eq(g_cfg.eq_preset); hal_settings_save(&g_cfg); break;
    case 11:
        g_cfg.wheel_sens = (uint8_t)((g_cfg.wheel_sens + d + 3) % 3);
        hal_wheel_set_sensitivity(g_cfg.wheel_sens); hal_settings_save(&g_cfg); break;
    case 12:
        g_cfg.sleep_idx = (uint8_t)((g_cfg.sleep_idx + d + 4) % 4);
        hal_settings_save(&g_cfg); break;
    case 13:
        g_rtc.hour = (uint8_t)((g_rtc.hour + 1) % 24); hal_rtc_write(&g_rtc); break;
    case 14:
        g_rtc.min = (uint8_t)((g_rtc.min + 1) % 60); hal_rtc_write(&g_rtc); break;
    case 15: enter_screen(CSCR_ABOUT); break;
    case 16: hal_reboot(); break;
    case 17: hal_power_off(); break;
    }
    g_dirty = 1;
}

static void poll_orientation(uint32_t now_ms)
{
    if ((now_ms - g_last_accel_ms) < 200u) return;
    g_last_accel_ms = now_ms;

    int want_land = g_landscape;
    if (g_cfg.rotate_mode == 1) {
        want_land = 0;
    } else if (g_cfg.rotate_mode == 2) {
        want_land = 1;
    } else {
        int ax = 0, ay = 0, az = 0;
        if (hal_accel_read(&ax, &ay, &az) == 0) {
            g_accel_ok = 1;
            int abx = ax < 0 ? -ax : ax;
            int aby = ay < 0 ? -ay : ay;
            /* Hardware Nano 5G accelerometer PCB orientation (90 deg rotated on board):
             *   - Upright (Portrait):  gravity along X (|ax| > |ay|)
             *   - Sideways (Landscape): gravity along Y (|ay| > |ax|)
             * Scale-independent tilt hysteresis works at +/-2g, +/-4g, or +/-8g! */
            if (aby > 18 && aby * 2 > abx * 3) {
                if (++g_accel_land_cnt >= 2) { want_land = 1; g_accel_port_cnt = 0; }
            } else if (abx > 18 && abx * 2 > aby * 3) {
                if (++g_accel_port_cnt >= 2) { want_land = 0; g_accel_land_cnt = 0; }
            }
        }
    }

    if (want_land != g_landscape) {
        /* Snapshot outgoing orientation frame for silky 3D screen-rotation card flip! */
        memcpy(g_photo_disk_buf, g_fb, sizeof(g_fb));
        g_photo_disk_loaded = -1;
        g_landscape = want_land;
        /* Auto-enter / auto-exit iconic 2009 Cover Flow when tilting on Main/Music/Tracks!
         * (Now Playing, GBA, GB, and Arcade games render their own Widescreen 376x240 views directly!) */
        if (g_landscape && (g_scr == CSCR_MAIN || g_scr == CSCR_MUSIC_MENU || g_scr == CSCR_TRACKS)) {
            g_cf_return_scr = g_scr;
            if (g_cur_track >= 0) g_cf_idx = g_cur_track;
            enter_screen(CSCR_COVER_FLOW);
        } else if (!g_landscape && g_scr == CSCR_COVER_FLOW && g_cfg.rotate_mode == 0) {
            enter_screen(g_cf_return_scr);
        }
        g_rot_anim = 1;
        g_trans_dir = 0;
        g_dirty = 1;
    }
}

/* ============================================================================
 *  DYNAMIC HARDWARE BATTERY OPTIMIZATION POLICY (DVFS + Accel + Audio Idle)
 * ============================================================================ */
static void update_power_policy(uint32_t now_ms)
{
    int playing = hal_audio_is_playing();
    if (playing) {
        g_audio_idle_ms = 0;
        hal_audio_set_idle_power(0);
    } else {
        if (g_audio_idle_ms == 0) g_audio_idle_ms = now_ms;
        if ((now_ms - g_audio_idle_ms) >= 4000u)
            hal_audio_set_idle_power(1);
    }

    /* Power down LIS331DLM accelerometer (<1 uA) whenever locked, asleep, or not needed */
    int need_accel = !g_screen_asleep && !g_hold_locked &&
                     (g_cfg.rotate_mode == 0 ||
                      (g_scr == CSCR_IPOD_PLAY && ipod_games_active_id() == IPOD_GAME_MAZE));
    hal_accel_set_power(need_accel);

    /* Dynamic CPU clock & Vcore scaling (hw_docs/pmu.md safe sequence) */
    int heavy = (g_scr == CSCR_CAMERA || g_scr == CSCR_VIDEOS ||
                 g_scr == CSCR_GB_PLAY || g_scr == CSCR_GBA_PLAY ||
                 g_scr == CSCR_USB_DISK || g_scr == CSCR_COVER_FLOW ||
                 (g_scr == CSCR_GAMES && g_in_arcade_game) ||
                 (g_scr == CSCR_IPOD_PLAY && ipod_games_needs_fast_loop()) ||
                 (g_scr == CSCR_AI_CHAT && llama_is_generating()));

    if (heavy || g_cfg.power_mode == PWR_MODE_PERF) {
        hal_power_set_cpu_level(PWR_CPU_HIGH, 0);
    } else if (g_screen_asleep) {
        if (playing) {
            /* MP3 decode needs ~15 MHz; 137 MHz (Balanced) or 68 MHz (Max) saves huge battery! */
            hal_power_set_cpu_level(g_cfg.power_mode == PWR_MODE_MAXSAVE ? PWR_CPU_LOW : PWR_CPU_MED, 0);
        } else {
            /* Pocket standby: 68.67 MHz + 1050 mV undervolt (verified diag sleep state!) */
            hal_power_set_cpu_level(PWR_CPU_LOW, 1);
        }
    } else {
        int idle_recent = (g_last_input_ms && (now_ms - g_last_input_ms) >= 1500u);
        if (g_cfg.power_mode == PWR_MODE_MAXSAVE)
            hal_power_set_cpu_level(idle_recent ? PWR_CPU_LOW : PWR_CPU_MED, 0);
        else
            hal_power_set_cpu_level(idle_recent ? PWR_CPU_MED : PWR_CPU_HIGH, 0);
    }
}

void ui_tick(const InputState *in, uint32_t now_ms)
{
    g_now_ms = now_ms;

    /* ---- Automatic USB 2.0 Hi-Speed Mass Storage (PC File Transfer) ---- */
    int usb_act = hal_usb_msc_is_active();
    if (usb_act) {
        if (!g_usb_was_active) {
            g_usb_was_active = 1;
            hal_audio_stop();
            llama_unload();
            invalidate_video_arena();
            if (g_cam_running) { hal_camera_stop(); g_cam_running = 0; }
            if (g_screen_asleep) { g_screen_asleep = 0; hal_backlight_set(g_cfg.brightness); }
            g_scr = CSCR_USB_DISK;
            g_dirty = 1;
        }
        if (now_ms - g_last_poll_ms >= 250u) {
            g_last_poll_ms = now_ms;
            hal_battery_read(&g_bat);
            g_dirty = 1;
        }
        return;
    }
    if (g_usb_was_active || hal_usb_msc_take_ejected_event()) {
        g_usb_was_active = 0;
        hal_storage_remount();
        album_art_invalidate_all();
        g_track_count = hal_scan_music(g_tracks, MAX_TRACKS, g_artists, MAX_ARTISTS, &g_artist_count);
        if (g_track_count < 0) g_track_count = 0;
        rebuild_track_map(-1);
        g_cur_track = (g_track_count > 0) ? 0 : -1;
        g_cf_idx = 0;
        g_disk_wp_count = hal_scan_wallpapers(g_disk_wps, MAX_WALLPAPERS_DISK);
        if (g_disk_wp_count < 0) g_disk_wp_count = 0;
        g_photo_disk_loaded = -1;
        g_last_input_ms = now_ms;
        if (g_screen_asleep) { g_screen_asleep = 0; hal_backlight_set(g_cfg.brightness); }
        enter_screen(CSCR_MAIN);
        return;
    }

    if (hal_audio_track_ended())
        next_track(+1);

    /* Periodic 1 Hz battery & RTC update */
    if (now_ms - g_last_poll_ms >= 1000u) {
        g_last_poll_ms = now_ms;
        hal_battery_read(&g_bat);
        hal_rtc_read(&g_rtc);
        if (g_scr == CSCR_NOW_PLAYING || g_scr == CSCR_CLOCK || g_scr == CSCR_MAIN || g_scr == CSCR_ABOUT)
            g_dirty = 1;
    }

    /* Smooth marquee refresh on Now Playing & Main Menu (~15 FPS) */
    if ((g_scr == CSCR_NOW_PLAYING || (g_scr == CSCR_MAIN && g_main_sel == 9)) &&
        (now_ms - g_last_anim_ms) >= 66u) {
        g_last_anim_ms = now_ms;
        g_dirty = 1;
    }

    /* Live streaming 1-token-per-tick step for LLaMA-32M (keeps audio & UI responsive!) */
    if (g_scr == CSCR_AI_CHAT && llama_is_generating() && !(in->pressed & (BTN_MENU | BTN_SELECT))) {
        llama_step_token(g_ai_reply, (int)sizeof(g_ai_reply), &g_ai_gen_toks, &g_ai_prefill_pct);
        g_dirty = 1;
    }

    /* Countdown timer tick */
    if (g_tm_running) {
        uint32_t dt = now_ms - g_tm_last_ms;
        g_tm_last_ms = now_ms;
        if ((int)dt >= g_tm_rem_ms) { g_tm_rem_ms = 0; g_tm_running = 0; }
        else g_tm_rem_ms -= (int)dt;
        if (g_scr == CSCR_CLOCK && g_clock_tab == 2) g_dirty = 1;
    }

    /* Live refresh for Camera (~30 FPS), HD Video playback (~25 FPS real-time!), Stopwatch */
    if (g_scr == CSCR_CAMERA && (now_ms - g_last_anim_ms) >= 30u) {
        g_last_anim_ms = now_ms;
        g_dirty = 1;
    } else if (g_scr == CSCR_VIDEOS && g_vid_frame_count > 0 && g_vid_playing &&
               (now_ms - g_vid_last_ms) >= (g_vid_frame_ms ? g_vid_frame_ms : 40u)) {
        g_vid_last_ms = now_ms;
        g_vid_play_frame = (g_vid_play_frame + 1) % g_vid_frame_count;
        g_dirty = 1;
    } else if (g_scr == CSCR_CLOCK && g_clock_tab == 1 && g_sw_running && (now_ms - g_last_anim_ms) >= 66u) {
        g_last_anim_ms = now_ms;
        g_dirty = 1;
    }

    /* ---- Authentic 2009 iPod Physical Hold Switch Sleep / Instant Wake ---- */
    if (in->hold_locked != g_hold_locked) {
        g_hold_locked = in->hold_locked;
        if (g_hold_locked) {
            /* Lock engaged: show padlock briefly (1.5s), then sleep backlight cleanly! */
            g_hold_locked_ms = now_ms;
            g_dirty = 1;
        } else {
            /* Lock released: ALWAYS wake screen immediately & reset idle sleep timer! */
            g_last_input_ms = now_ms;
            if (g_screen_asleep) {
                g_screen_asleep = 0;
                hal_backlight_set(g_cfg.brightness);
            }
            g_dirty = 1;
            return;
        }
    }
    if (g_hold_locked) {
        if (!g_screen_asleep && (now_ms - g_hold_locked_ms) >= 1500u) {
            g_screen_asleep = 1;
            g_screen_dimmed = 0;
            hal_backlight_set(0);
        }
        update_power_policy(now_ms);
        return;
    }

    /* Real hardware accelerometer auto-rotation (~5 Hz) — strictly blocked when Hold locked or asleep! */
    if (!g_screen_asleep)
        poll_orientation(now_ms);

    int any_input = (in->pressed != 0 || in->scroll != 0);
    if (any_input || in->touched) {
        g_last_input_ms = now_ms;
        if (g_screen_asleep) {
            g_screen_asleep = 0;
            g_screen_dimmed = 0;
            hal_power_set_cpu_level(PWR_CPU_HIGH, 0);
            hal_backlight_set(g_cfg.brightness);
            g_dirty = 1;
            update_power_policy(now_ms);
            return;
        } else if (g_screen_dimmed) {
            g_screen_dimmed = 0;
            hal_backlight_set(g_cfg.brightness);
        }
    } else if (!g_screen_asleep && g_scr != CSCR_CAMERA && g_scr != CSCR_VIDEOS &&
               g_scr != CSCR_GB_PLAY && g_scr != CSCR_GBA_PLAY && g_scr != CSCR_IPOD_PLAY &&
               g_scr != CSCR_AI_CHAT &&
               !(g_scr == CSCR_GAMES && g_in_arcade_game) && g_cfg.sleep_idx < 3) {
        static const uint32_t SLEEP_MS[] = { 15000u, 30000u, 60000u };
        uint32_t limit = SLEEP_MS[g_cfg.sleep_idx];
        if (g_cfg.power_mode == PWR_MODE_MAXSAVE && limit > 15000u)
            limit = 15000u; /* Max Save caps backlight timeout to 15s */
        uint32_t idle = g_last_input_ms ? (now_ms - g_last_input_ms) : 0u;
        if (idle >= limit) {
            g_screen_asleep = 1;
            g_screen_dimmed = 0;
            hal_backlight_set(0);
        } else if (!g_screen_dimmed && limit >= 10000u && idle >= (limit - 5000u)) {
            /* Authentic Apple pre-sleep dim 5s before screen off -> cuts LED power ~80%! */
            g_screen_dimmed = 1;
            hal_backlight_set(15);
        }
    }

    update_power_policy(now_ms);

    /* Live Original iPod Game (Vortex / Klondike / Accelerometer Maze / Music Quiz!) */
    if (g_scr == CSCR_IPOD_PLAY) {
        int quit = ipod_games_tick(in, now_ms, g_cfg.lang, g_landscape);
        if (quit) enter_screen(CSCR_IPOD_GAMES);
        else if (any_input || ipod_games_needs_fast_loop()) g_dirty = 1;
        return;
    }

    /* Live Game Boy Advance Emulator screen */
    if (g_scr == CSCR_GBA_PLAY) {
        int quit = gba_emu_tick(in, now_ms, g_landscape);
        if (quit) enter_screen(CSCR_GBA_MENU);
        else g_dirty = 1;
        return;
    }

    /* Live Game Boy Emulator screen */
    if (g_scr == CSCR_GB_PLAY) {
        int quit = gb_emu_tick(in, now_ms, g_landscape);
        if (quit) enter_screen(CSCR_GB_MENU);
        else g_dirty = 1;
        return;
    }

    /* Active Arcade Game (Brickout / Tetrix / Starwing) — Portrait & Widescreen Landscape! */
    if (g_scr == CSCR_GAMES && g_in_arcade_game) {
        int res = games_tick(in, now_ms, g_cfg.lang, g_landscape);
        if (res != 0 || games_is_in_hub()) {
            g_in_arcade_game = 0;
            g_dirty = 1;
        } else if (any_input || games_is_active_loop()) {
            g_dirty = 1;
        }
        return;
    }

    /* Global Play/Pause — FIXED RESUME (never restarts paused track from 0:00!) */
    if ((in->pressed & BTN_PLAY) && g_scr != CSCR_CAMERA && g_scr != CSCR_VIDEOS &&
        g_scr != CSCR_CLOCK && g_scr != CSCR_AI_INPUT) {
        if (hal_audio_is_paused())       hal_audio_pause(0);
        else if (hal_audio_is_playing()) hal_audio_pause(1);
        else if (g_track_count > 0)      start_track(g_cur_track >= 0 ? g_cur_track : 0);
        g_dirty = 1;
    }

    if (!any_input) return;

    switch (g_scr) {
    case CSCR_MAIN:
        if (in->scroll != 0) {
            g_main_sel += in->scroll;
            if (g_main_sel < 0) g_main_sel = 0;
            if (g_main_sel >= MAIN_ITEM_COUNT) g_main_sel = MAIN_ITEM_COUNT - 1;
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            switch (g_main_sel) {
            case 0: enter_screen(CSCR_MUSIC_MENU); break;
            case 1: enter_screen(CSCR_VIDEOS); break;
            case 2: enter_screen(CSCR_CAMERA); break;
            case 3: enter_screen(CSCR_PHOTOS); break;
            case 4: enter_screen(CSCR_GAMES); break;
            case 5: enter_screen(CSCR_AI_MENU); break;
            case 6: enter_screen(CSCR_EXTRAS); break;
            case 7: enter_screen(CSCR_SETTINGS); break;
            case 8:
                if (g_track_count > 0) {
                    start_track((int)(xorshift32() % (uint32_t)g_track_count));
                    enter_screen(CSCR_NOW_PLAYING);
                }
                break;
            case 9: enter_screen(CSCR_NOW_PLAYING); break;
            }
        }
        break;

    case CSCR_MUSIC_MENU:
        if (in->scroll != 0) {
            g_music_sel += in->scroll;
            if (g_music_sel < 0) g_music_sel = 0;
            if (g_music_sel >= MUSIC_SUB_COUNT) g_music_sel = MUSIC_SUB_COUNT - 1;
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            switch (g_music_sel) {
            case 0: g_cf_return_scr = CSCR_MUSIC_MENU; enter_screen(CSCR_COVER_FLOW); break;
            case 1: rebuild_track_map(-1); enter_screen(CSCR_TRACKS); break;
            case 2: enter_screen(CSCR_ARTISTS); break;
            case 3: enter_screen(CSCR_NOW_PLAYING); break;
            case 4:
                if (g_track_count > 0) {
                    start_track((int)(xorshift32() % (uint32_t)g_track_count));
                    enter_screen(CSCR_NOW_PLAYING);
                }
                break;
            case 5:
                g_cfg.eq_preset = (uint8_t)((g_cfg.eq_preset + 1) % 4);
                hal_audio_set_eq(g_cfg.eq_preset); hal_settings_save(&g_cfg); g_dirty = 1; break;
            case 6: g_files_return_scr = CSCR_MUSIC_MENU; enter_screen(CSCR_FILES); break;
            }
        }
        break;

    case CSCR_COVER_FLOW:
        if (in->pressed & BTN_MENU) { enter_screen(g_cf_return_scr); break; }
        if (in->scroll != 0 || (in->pressed & (BTN_LEFT | BTN_RIGHT))) {
            int n = g_track_count > 0 ? g_track_count : 5;
            int d = (in->scroll != 0) ? (in->scroll > 0 ? 1 : -1) : ((in->pressed & BTN_RIGHT) ? 1 : -1);
            g_cf_idx = (g_cf_idx + d + n) % n;
            g_cf_anim_dir = (d > 0) ? +1 : -1;
            g_dirty = 1;
        }
        if ((in->pressed & BTN_SELECT) && g_track_count > 0) {
            start_track(g_cf_idx % g_track_count);
            g_dirty = 1;
        }
        break;

    case CSCR_TRACKS:
        if (in->scroll != 0) {
            g_track_sel += in->scroll;
            clamp_scroll(&g_track_sel, &g_track_scr, g_track_map_n, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) {
            enter_screen(g_filter_artist >= 0 ? CSCR_ARTISTS : CSCR_MUSIC_MENU);
            break;
        }
        if ((in->pressed & BTN_SELECT) && g_track_map_n > 0) {
            start_track(g_track_map[g_track_sel]);
            enter_screen(CSCR_NOW_PLAYING);
        }
        break;

    case CSCR_ARTISTS:
        if (in->scroll != 0) {
            g_artist_sel += in->scroll;
            clamp_scroll(&g_artist_sel, &g_artist_scr, g_artist_count, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MUSIC_MENU); break; }
        if ((in->pressed & (BTN_SELECT | BTN_RIGHT)) && g_artist_count > 0) {
            rebuild_track_map(g_artist_sel);
            enter_screen(CSCR_TRACKS);
        }
        break;

    case CSCR_NOW_PLAYING:
        if (in->scroll != 0) {
            int v = (int)g_cfg.volume + in->scroll * 3;
            if (v < 0) v = 0; else if (v > 100) v = 100;
            g_cfg.volume = (uint8_t)v;
            hal_audio_set_volume(g_cfg.volume);
            g_vol_show_until = now_ms + 1800u;
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) {
            hal_settings_save(&g_cfg);
            if (g_prev_scr == CSCR_TRACKS)     enter_screen(CSCR_TRACKS);
            else if (g_prev_scr == CSCR_FILES) enter_screen(CSCR_FILES);
            else                               enter_screen(CSCR_MAIN);
            break;
        }
        if (in->pressed & BTN_RIGHT) {
            if (g_landscape && g_track_count > 1) {
                memcpy(g_photo_disk_buf, g_fb, sizeof(g_fb));
                g_photo_disk_loaded = -1;
                g_land_slide_dir = +1;
            }
            next_track(+1);
        }
        if (in->pressed & BTN_LEFT) {
            if (g_landscape && g_track_count > 1) {
                memcpy(g_photo_disk_buf, g_fb, sizeof(g_fb));
                g_photo_disk_loaded = -1;
                g_land_slide_dir = -1;
            }
            next_track(-1);
        }
        if (in->pressed & BTN_SELECT) {
            g_cfg.eq_preset = (uint8_t)((g_cfg.eq_preset + 1) % 4);
            hal_audio_set_eq(g_cfg.eq_preset); hal_settings_save(&g_cfg); g_dirty = 1;
        }
        break;

    case CSCR_CAMERA:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->scroll != 0) {
            g_cam_effect = (g_cam_effect + (in->scroll > 0 ? 1 : CAM_EFFECT_COUNT - 1)) % CAM_EFFECT_COUNT;
            g_dirty = 1;
        }
        if (in->pressed & BTN_PLAY) {
            /* Toggle Photo <-> Video Recording Mode! */
            finalize_video_recording(now_ms);
            g_cam_video_mode = !g_cam_video_mode;
            g_dirty = 1;
        }
        if (in->pressed & BTN_SELECT) {
            if (g_cam_video_mode) {
                if (!g_cam_recording) {
                    llama_unload();
                    g_vid_arena = (uint16_t *)llama_get_shared_arena();
                    g_vid_frame_count = 0;
                    g_vid_play_frame = 0;
                    g_vid_frame_ms = 40u;
                    g_cam_rec_last_hw_frame = 0xFFFFFFFFu;
                    if (g_vid_arena) {
                        g_cam_recording = 1;
                        g_cam_rec_start_ms = now_ms;
                        g_cam_rec_last_ms = 0;
                    }
                } else {
                    finalize_video_recording(now_ms);
                    str_copy(g_cam_toast, sizeof(g_cam_toast), L("Video Kaydedildi", "Video Saved"));
                    g_cam_saved_until = now_ms + 1600u;
                }
            } else {
                int slot = g_cam_photo_head;
                hal_camera_capture_to_buf(g_cam_photos[slot], g_cam_effect, g_cam_zoom);
                g_cam_photo_head = (g_cam_photo_head + 1) % UI_MAX_PHOTOS;
                if (g_cam_photo_count < UI_MAX_PHOTOS) g_cam_photo_count++;
                g_cam_flash_until = now_ms + 140u;
                str_copy(g_cam_toast, sizeof(g_cam_toast), L("Fotoğraf Kaydedildi", "Photo Saved"));
                g_cam_saved_until = now_ms + 1400u;
            }
            g_dirty = 1;
        }
        if (in->pressed & BTN_RIGHT) { g_cam_zoom = (g_cam_zoom + 1) % 3; g_dirty = 1; }
        if (in->pressed & BTN_LEFT) {
            if (g_cam_video_mode) enter_screen(CSCR_VIDEOS);
            else { g_photo_idx = 0; enter_screen(CSCR_PHOTOS); }
        }
        break;

    case CSCR_VIDEOS:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->pressed & (BTN_SELECT | BTN_PLAY)) { g_vid_playing = !g_vid_playing; g_dirty = 1; }
        if ((in->scroll != 0 || (in->pressed & (BTN_LEFT | BTN_RIGHT))) && g_vid_frame_count > 0) {
            int d = (in->scroll != 0) ? in->scroll * 3 : ((in->pressed & BTN_RIGHT) ? 5 : -5);
            g_vid_play_frame = (g_vid_play_frame + d + g_vid_frame_count * 4) % g_vid_frame_count;
            g_dirty = 1;
        }
        break;

    case CSCR_PHOTOS:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->scroll != 0 || (in->pressed & (BTN_RIGHT | BTN_LEFT))) {
            int total = g_cam_photo_count + g_disk_wp_count;
            if (total > 0) {
                int d = (in->scroll != 0) ? (in->scroll > 0 ? 1 : -1) : ((in->pressed & BTN_RIGHT) ? 1 : -1);
                g_photo_idx = (g_photo_idx + d + total) % total;
                g_dirty = 1;
            }
        }
        if (in->pressed & BTN_SELECT) { g_photo_hud = !g_photo_hud; g_dirty = 1; }
        break;

    case CSCR_GAMES:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->scroll != 0) {
            g_games_sel += in->scroll;
            if (g_games_sel < 0) g_games_sel = 0;
            if (g_games_sel >= GAMES_LIST_COUNT) g_games_sel = GAMES_LIST_COUNT - 1;
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_games_sel == 0) {
                enter_screen(CSCR_IPOD_GAMES);
            } else if (g_games_sel == 1) {
                enter_screen(CSCR_GBA_MENU);
            } else if (g_games_sel == 2) {
                enter_screen(CSCR_GB_MENU);
            } else {
                g_in_arcade_game = 1;
                games_launch(g_games_sel - 2, now_ms); /* 1=Brickout, 2=Tetrix, 3=Starwing */
                g_dirty = 1;
            }
        }
        break;

    case CSCR_IPOD_GAMES:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_GAMES); break; }
        if (in->scroll != 0) {
            g_ipod_sel += in->scroll;
            clamp_scroll(&g_ipod_sel, &g_ipod_scr, 4 + g_ipod_game_count, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_ipod_sel < 4) {
                ipod_games_launch(g_ipod_sel + 1, now_ms, g_tracks, g_track_count, start_track);
                enter_screen(CSCR_IPOD_PLAY);
            } else if (g_ipod_sel - 4 < g_ipod_game_count) {
                const IpodGameEntry *e = &g_ipod_games[g_ipod_sel - 4];
                if (e->native_match >= 1 && e->native_match <= 4) {
                    ipod_games_launch(e->native_match, now_ms, g_tracks, g_track_count, start_track);
                    enter_screen(CSCR_IPOD_PLAY);
                } else if (e->native_match == 5 || e->native_match == 6) {
                    g_scr = CSCR_GAMES;
                    g_in_arcade_game = 1;
                    games_launch(e->native_match - 4, now_ms); /* 1=Brickout, 2=Tetrix */
                    g_dirty = 1;
                } else {
                    g_ipod_info_idx = g_ipod_sel - 4;
                    enter_screen(CSCR_IPOD_INFO);
                }
            }
        }
        break;

    case CSCR_IPOD_INFO:
        if (in->pressed & (BTN_MENU | BTN_SELECT | BTN_LEFT))
            enter_screen(CSCR_IPOD_GAMES);
        break;

    case CSCR_GBA_MENU:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_GAMES); break; }
        if (in->scroll != 0) {
            g_gba_sel += in->scroll;
            clamp_scroll(&g_gba_sel, &g_gba_scr, g_gba_rom_count + 1, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_gba_sel == 0) {
                invalidate_video_arena();
                gba_emu_load_builtin_demo();
                enter_screen(CSCR_GBA_PLAY);
            } else if (g_gba_sel - 1 < g_gba_rom_count) {
                invalidate_video_arena();
                if (gba_emu_load_rom_file(g_gba_roms[g_gba_sel - 1].path, g_gba_roms[g_gba_sel - 1].name) == 0)
                    enter_screen(CSCR_GBA_PLAY);
            }
        }
        break;

    case CSCR_GB_MENU:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_GAMES); break; }
        if (in->scroll != 0) {
            g_gb_sel += in->scroll;
            clamp_scroll(&g_gb_sel, &g_gb_scr, g_gb_rom_count + 1, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_gb_sel == 0) {
                invalidate_video_arena();
                gb_emu_load_builtin_demo();
                enter_screen(CSCR_GB_PLAY);
            } else if (g_gb_sel - 1 < g_gb_rom_count) {
                invalidate_video_arena();
                if (gb_emu_load_rom_file(g_gb_roms[g_gb_sel - 1].path, g_gb_roms[g_gb_sel - 1].name) == 0)
                    enter_screen(CSCR_GB_PLAY);
            }
        }
        break;

    case CSCR_AI_MENU:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->scroll != 0) {
            g_ai_sel += in->scroll;
            if (g_ai_sel < 0) g_ai_sel = 0;
            if (g_ai_sel >= AI_MENU_ITEMS) g_ai_sel = AI_MENU_ITEMS - 1;
            g_dirty = 1;
        }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_ai_sel == 0) {
                g_ai_prompt[0] = 0;
                g_ai_kbd_idx = 0;
                enter_screen(CSCR_AI_INPUT);
            } else {
                ai_launch_prompt(AI_PRESET_PROMPTS[g_ai_sel - 1]);
            }
        }
        break;

    case CSCR_AI_INPUT:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_AI_MENU); break; }
        if (in->scroll != 0 || (in->pressed & (BTN_RIGHT))) {
            int d = (in->scroll != 0) ? in->scroll : 1;
            g_ai_kbd_idx = (g_ai_kbd_idx + d + AI_KBD_LEN * 4) % AI_KBD_LEN;
            g_dirty = 1;
        }
        if (in->pressed & BTN_LEFT) {
            int len = (int)strlen(g_ai_prompt);
            if (len > 0) g_ai_prompt[len - 1] = 0;
            g_dirty = 1;
        }
        if (in->pressed & BTN_PLAY) {
            if (g_ai_prompt[0]) ai_launch_prompt(g_ai_prompt);
            break;
        }
        if (in->pressed & BTN_SELECT) {
            char ch = AI_KBD_CHARS[g_ai_kbd_idx];
            int len = (int)strlen(g_ai_prompt);
            if (ch == '>') {
                if (g_ai_prompt[0]) ai_launch_prompt(g_ai_prompt);
            } else if (ch == '<') {
                if (len > 0) g_ai_prompt[len - 1] = 0;
            } else if (len < 120) {
                g_ai_prompt[len] = (ch == '_') ? ' ' : ch;
                g_ai_prompt[len + 1] = 0;
            }
            g_dirty = 1;
        }
        break;

    case CSCR_AI_CHAT:
        if (in->pressed & BTN_MENU) {
            llama_stop();
            enter_screen(CSCR_AI_MENU);
            break;
        }
        if (in->scroll != 0) {
            g_ai_scroll += in->scroll;
            if (g_ai_scroll < 0) g_ai_scroll = 0;
            g_dirty = 1;
        }
        if (in->pressed & BTN_SELECT) {
            if (llama_is_generating()) llama_stop();
            else if (g_ai_prompt[0]) ai_launch_prompt(g_ai_prompt);
            g_dirty = 1;
        }
        break;

    case CSCR_EXTRAS:
        if (in->scroll != 0) {
            g_extras_sel += in->scroll;
            if (g_extras_sel < 0) g_extras_sel = 0;
            if (g_extras_sel >= EXTRAS_COUNT) g_extras_sel = EXTRAS_COUNT - 1;
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) {
            if (g_extras_sel < 3) { g_clock_tab = g_extras_sel; enter_screen(CSCR_CLOCK); }
            else { g_files_return_scr = CSCR_EXTRAS; enter_screen(CSCR_FILES); }
        }
        break;

    case CSCR_CLOCK:
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_EXTRAS); break; }
        if (in->pressed & BTN_RIGHT) { g_clock_tab = (g_clock_tab + 1) % 3; g_dirty = 1; }
        if (in->pressed & BTN_LEFT)  { g_clock_tab = (g_clock_tab + 2) % 3; g_dirty = 1; }
        if (g_clock_tab == 1) {
            if (in->pressed & BTN_SELECT) {
                if (g_sw_running) { g_sw_accum_ms += (now_ms - g_sw_start_ms); g_sw_running = 0; }
                else { g_sw_start_ms = now_ms; g_sw_running = 1; }
                g_dirty = 1;
            }
            if (in->pressed & BTN_PLAY) { g_sw_running = 0; g_sw_accum_ms = 0; g_dirty = 1; }
        } else if (g_clock_tab == 2) {
            if (in->scroll != 0 && !g_tm_running) {
                g_tm_set_sec += in->scroll * 30;
                if (g_tm_set_sec < 30) g_tm_set_sec = 30;
                if (g_tm_set_sec > 3600) g_tm_set_sec = 3600;
                g_tm_rem_ms = g_tm_set_sec * 1000;
                g_dirty = 1;
            }
            if (in->pressed & BTN_SELECT) { g_tm_running = !g_tm_running; g_tm_last_ms = now_ms; g_dirty = 1; }
            if (in->pressed & BTN_PLAY)   { g_tm_running = 0; g_tm_rem_ms = g_tm_set_sec * 1000; g_dirty = 1; }
        }
        break;

    case CSCR_FILES:
        if (in->scroll != 0) {
            g_fs_sel += in->scroll;
            clamp_scroll(&g_fs_sel, &g_fs_scr, g_fs_count, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) {
            if (strcmp(g_fs_path, "/") == 0) {
                enter_screen(g_files_return_scr);
            } else {
                char *sl = strrchr(g_fs_path, '/');
                if (sl && sl != g_fs_path) *sl = 0; else strcpy(g_fs_path, "/");
                g_fs_count = hal_list_dir(g_fs_path, g_fs_entries, MAX_FS_ENTRIES);
                if (g_fs_count < 0) g_fs_count = 0;
                g_fs_sel = 0; g_fs_scr = 0; g_dirty = 1;
            }
            break;
        }
        if ((in->pressed & (BTN_SELECT | BTN_RIGHT)) && g_fs_count > 0) {
            const FsEntry *e = &g_fs_entries[g_fs_sel];
            if (e->is_dir) {
                if (strcmp(g_fs_path, "/") != 0) str_cat(g_fs_path, sizeof(g_fs_path), "/");
                str_cat(g_fs_path, sizeof(g_fs_path), e->name);
                g_fs_count = hal_list_dir(g_fs_path, g_fs_entries, MAX_FS_ENTRIES);
                if (g_fs_count < 0) g_fs_count = 0;
                g_fs_sel = 0; g_fs_scr = 0; g_dirty = 1;
            } else if (is_audio_filename(e->name)) {
                /* Direct multi-format audio playback (MP3/OPUS/FLAC/OGG/M4A/AAC/WAV/AIF)!
                 * Loads every audio file in this folder into the playlist so Next/Prev work! */
                int chosen_track = -1;
                const char *folder_lbl = (strcmp(g_fs_path, "/") == 0)
                                         ? L("Dosyalar", "Files")
                                         : strrchr(g_fs_path, '/');
                if (folder_lbl && folder_lbl[0] == '/' && folder_lbl[1] != 0) folder_lbl++;
                for (int fi = 0; fi < g_fs_count; fi++) {
                    const FsEntry *fe = &g_fs_entries[fi];
                    if (fe->is_dir || !is_audio_filename(fe->name)) continue;
                    char fpath[160];
                    if (strcmp(g_fs_path, "/") == 0) {
                        fpath[0] = '/'; fpath[1] = 0;
                    } else {
                        str_copy(fpath, sizeof(fpath), g_fs_path);
                        str_cat(fpath, sizeof(fpath), "/");
                    }
                    str_cat(fpath, sizeof(fpath), fe->name);

                    int tid = -1;
                    for (int t = 0; t < g_track_count; t++) {
                        if (strcmp(g_tracks[t].path, fpath) == 0) { tid = t; break; }
                    }
                    if (tid < 0) {
                        if (g_track_count < MAX_TRACKS)
                            tid = g_track_count++;
                        else if (fi == g_fs_sel)
                            tid = MAX_TRACKS - 1;
                        else
                            continue;
                        TrackInfo *tr = &g_tracks[tid];
                        memset(tr, 0, sizeof(*tr));
                        str_copy(tr->path, sizeof(tr->path), fpath);
                        clean_fs_title(fe->name, tr->title, sizeof(tr->title));
                        str_copy(tr->artist, sizeof(tr->artist), folder_lbl ? folder_lbl : "Dosyalar");
                        str_copy(tr->album, sizeof(tr->album), g_fs_path);
                        tr->size = fe->size;
                        tr->artist_idx = 0;
                    }
                    if (fi == g_fs_sel) chosen_track = tid;
                }
                if (chosen_track >= 0) {
                    start_track(chosen_track);
                    enter_screen(CSCR_NOW_PLAYING);
                }
            } else {
                char full[160];
                if (strcmp(g_fs_path, "/") == 0) { full[0] = '/'; full[1] = 0; }
                else { str_copy(full, sizeof(full), g_fs_path); str_cat(full, sizeof(full), "/"); }
                str_cat(full, sizeof(full), e->name);

                if (str_ends_ci(e->name, ".gba")) {
                    invalidate_video_arena();
                    if (gba_emu_load_rom_file(full, e->name) == 0)
                        enter_screen(CSCR_GBA_PLAY);
                } else if (str_ends_ci(e->name, ".gb")) {
                    invalidate_video_arena();
                    if (gb_emu_load_rom_file(full, e->name) == 0)
                        enter_screen(CSCR_GB_PLAY);
                } else if (str_ends_ci(e->name, ".bmp")) {
                    int slot = (g_disk_wp_count < MAX_WALLPAPERS_DISK) ? g_disk_wp_count++ : (MAX_WALLPAPERS_DISK - 1);
                    str_copy(g_disk_wps[slot].path, sizeof(g_disk_wps[slot].path), full);
                    clean_fs_title(e->name, g_disk_wps[slot].name, sizeof(g_disk_wps[slot].name));
                    g_photo_idx = g_cam_photo_count + slot;
                    g_photo_disk_loaded = -1;
                    enter_screen(CSCR_PHOTOS);
                }
            }
        }
        break;

    case CSCR_SETTINGS:
        if (in->scroll != 0) {
            g_set_sel += in->scroll;
            clamp_scroll(&g_set_sel, &g_set_scr, SET_COUNT, LIST_VIS);
            g_dirty = 1;
        }
        if (in->pressed & BTN_MENU) { enter_screen(CSCR_MAIN); break; }
        if (in->pressed & (BTN_SELECT | BTN_RIGHT)) handle_settings_activate(+1);
        if (in->pressed & BTN_LEFT)                 handle_settings_activate(-1);
        break;

    case CSCR_ABOUT:
        if (in->pressed & BTN_MENU) enter_screen(CSCR_SETTINGS);
        break;

    default:
        break;
    }
}

#ifdef HOST_SIM
void ui_sim_set_screen(ClassicScreen scr) { enter_screen(scr); }
void ui_sim_set_theme(int mode, int hi) {
    g_cfg.wallpaper_idx = (uint8_t)mode;
    g_cfg.accent_idx = (uint8_t)hi;
    apply_theme_and_font();
    g_dirty = 1;
}
void ui_sim_set_lang(int lang) { g_cfg.lang = (uint8_t)lang; g_dirty = 1; }
void ui_sim_set_main_sel(int sel) { g_main_sel = sel; g_dirty = 1; }
void ui_sim_set_font(int size_idx, int bold) {
    g_cfg.font_size = (uint8_t)size_idx;
    g_cfg.font_bold = (uint8_t)bold;
    apply_theme_and_font();
    g_dirty = 1;
}
void ui_sim_set_cam_video_demo(int rec_mode) {
    g_cam_video_mode = rec_mode;
    g_cam_recording = rec_mode;
    g_cam_rec_start_ms = 0;
    g_now_ms = 4200;
    g_dirty = 1;
}
void ui_sim_set_landscape(int land) { g_landscape = land; g_dirty = 1; }
void ui_sim_launch_gb_demo(void) { gb_emu_load_builtin_demo(); g_scr = CSCR_GB_PLAY; g_dirty = 1; }
void ui_sim_launch_gba_demo(void) { gba_emu_load_builtin_demo(); g_scr = CSCR_GBA_PLAY; g_dirty = 1; }
void ui_sim_launch_ipod_game(int game_id) {
    ipod_games_launch(game_id, 2400, g_tracks, g_track_count, NULL);
    g_scr = CSCR_IPOD_PLAY; g_dirty = 1;
}
void ui_sim_launch_arcade(int game_id) { g_scr = CSCR_GAMES; g_in_arcade_game = 1; games_sim_set_mode(game_id); g_dirty = 1; }
void ui_sim_set_ai_demo(const char *prompt, const char *reply) {
    str_copy(g_ai_prompt, sizeof(g_ai_prompt), prompt);
    str_copy(g_ai_reply, sizeof(g_ai_reply), reply);
    g_ai_gen_toks = 46; g_ai_load_err = 0; g_ai_scroll = 0;
    g_scr = CSCR_AI_CHAT; g_dirty = 1;
}
#endif
