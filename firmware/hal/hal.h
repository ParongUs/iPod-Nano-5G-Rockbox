#ifndef LIQUID27_HAL_H
#define LIQUID27_HAL_H

#include <stdint.h>
#include <stddef.h>

#define LCD_W 240
#define LCD_H 376

/* ---- Button bits (hardware bit order) ---- */
#define BTN_SELECT (1u << 0)
#define BTN_RIGHT  (1u << 1)
#define BTN_LEFT   (1u << 2)
#define BTN_PLAY   (1u << 3)
#define BTN_MENU   (1u << 4)

/* ---- Wheel / Input events ---- */
typedef struct {
    uint32_t pressed;      /* Rising-edge newly pressed buttons */
    uint32_t held;         /* Currently held button mask */
    int      scroll;       /* Signed scroll notches (+CW / -CCW) */
    int      touched;      /* 1 if finger currently touching wheel */
    int      touch_pos;    /* 0..95 raw wheel position */
    int      hold_locked;  /* 1 if physical Hold switch engaged */
    uint32_t pkt_count;    /* Total packets received (diagnostics) */
    uint32_t last_raw;     /* Last raw RX word (diagnostics) */
} InputState;

/* ---- Real-Time Clock ---- */
typedef struct {
    uint16_t year;
    uint8_t  month;        /* 1..12 */
    uint8_t  day;          /* 1..31 */
    uint8_t  hour;         /* 0..23 */
    uint8_t  min;          /* 0..59 */
    uint8_t  sec;          /* 0..59 */
    uint8_t  valid;        /* 1 if plausible RTC values */
} RtcTime;

/* ---- Battery & Power Telemetry ---- */
typedef struct {
    int mv;                /* Battery voltage in mV (e.g. 3950) */
    int percent;           /* 0..100 */
    int usb_present;       /* 1 if VBUS external power present */
    int charging;          /* 1 if charger actively charging */
} BatteryInfo;

/* ---- UI Language ---- */
#define LANG_TR 0
#define LANG_EN 1

/* ---- Power Optimization Profiles ---- */
#define PWR_MODE_PERF     0 /* Always 274 MHz + WFI */
#define PWR_MODE_BALANCED 1 /* 274/137 MHz + WFI + peripheral sleep (default) */
#define PWR_MODE_MAXSAVE  2 /* 137/68 MHz + 1050 mV sleep + aggressive gating */

#define PWR_CPU_LOW       0 /* 68.67 MHz (+ 1050 mV in deep sleep) */
#define PWR_CPU_MED       1 /* 137.33 MHz */
#define PWR_CPU_HIGH      2 /* 274.67 MHz @ 1200 mV */

/* ---- Persistent Settings (stored in /.rockbox/dark_classic.cfg + PMU scratch) ---- */
typedef struct {
    uint8_t wallpaper_idx; /* 0..N (Theme mode in dark_classic) */
    uint8_t accent_idx;    /* 0..4 (Highlight color) */
    uint8_t brightness;    /* 0..100 (%) */
    uint8_t volume;        /* 0..100 (%) */
    uint8_t wheel_sens;    /* 0=Low, 1=Med, 2=High */
    uint8_t audio_out;     /* 0=HP, 1=Speaker, 2=Both, 3=Auto */
    uint8_t sleep_idx;     /* 0=15s, 1=30s, 2=60s, 3=Off */
    uint8_t eq_preset;     /* 0=Normal, 1=Bas, 2=Vokal, 3=Canli */
    uint8_t lang;          /* 0=TR, 1=EN */
    uint8_t font_size;     /* 0=Small, 1=Normal, 2=Large */
    uint8_t font_bold;     /* 0=Thin/Regular, 1=Bold */
    uint8_t rotate_mode;   /* 0=Auto (Accel), 1=Portrait, 2=Landscape */
    uint8_t verbose_boot;  /* 0=Apple Glass Orb splash, 1=Live Verbose Boot console */
    uint8_t power_mode;    /* 0=Perf, 1=Balanced, 2=Max Battery Save */
} UserSettings;

/* ---- Music Library Entry ---- */
#define MAX_TRACKS 300
#define MAX_ARTISTS 80
#define MAX_WALLPAPERS_DISK 16

typedef struct {
    char path[160];        /* Full FAT32 path e.g. /iPod_Control/Music/... */
    char title[48];        /* Display song title */
    char artist[36];       /* Display artist name */
    char album[36];        /* Display album name */
    uint32_t size;         /* File size in bytes */
    uint16_t artist_idx;   /* Index into artists[] */
} TrackInfo;

typedef struct {
    char name[36];
    uint16_t track_count;
} ArtistInfo;

typedef struct {
    char path[128];
    char name[32];
} DiskWallpaper;

typedef struct {
    char name[48];
    uint32_t size;
    uint8_t is_dir;
} FsEntry;

/* ---- Audio Output Mode ---- */
#define AUDIO_OUT_HP      0
#define AUDIO_OUT_SPEAKER 1
#define AUDIO_OUT_BOTH    2
#define AUDIO_OUT_AUTO    3

/* ---- Original Apple iPod (.ipg / Games_RO) Game Entry ---- */
#define MAX_IPOD_IPG 24
typedef struct {
    char     path[160];    /* Path to .ipg file or Games_RO/<id> folder */
    char     name[40];     /* Parsed manifest.plist Name or filename */
    char     game_id[24];  /* Parsed BundleID / GUID */
    char     exec_name[40];/* Parsed Executable filename */
    uint32_t size;         /* File/bundle size in bytes */
    uint8_t  is_dir;       /* 1 if extracted Games_RO folder, 0 if .ipg ZIP */
    uint8_t  has_eapp;     /* 1 if decrypted EAPP magic found */
    uint8_t  has_drm;      /* 1 if FairPlay .sinf / encrypted binary detected */
    uint8_t  native_match; /* 0=none, 1=Vortex, 2=Klondike, 3=Maze, 4=MusicQuiz, 5=Brickout, 6=Tetrix */
} IpodGameEntry;

/* ---- System, Timing & Hardware Power Management ---- */
void     hal_init(void);
uint32_t hal_usec(void);
uint32_t hal_msec(void);
void     hal_udelay(uint32_t us);
void     hal_reboot(void);
void     hal_power_off(void);
void     hal_irq_enable(void);
void     hal_irq_disable(void);
int      hal_power_init(void);          /* Arms Timer5 IRQ7 + tests ARM1176 WFI; returns 1 if WFI active */
void     hal_cpu_idle(int deep_sleep);  /* True ARM1176 WFI sleep until IRQ (instant <1us wakeup!) */
void     hal_power_set_cpu_level(int level, int allow_undervolt);
void     hal_power_get_info(uint16_t *out_mhz, uint8_t *out_wfi_ok, uint16_t *out_vcore_mv);
int      hal_boot_verbose_enabled(void);/* Early pre-NAND check from PMU scratch reg 0x5B */

/* ---- LCD ---- */
extern uint16_t g_fb[LCD_H][LCD_W];
void hal_lcd_present(void);
void hal_lcd_blit_rect(int x0, int y0, int x1, int y1);
void hal_lcd_present_slide(const uint16_t *old_fb, const uint16_t *new_fb,
                           int shift_x, int dir, int topbar_h);
void hal_lcd_present_land_slide(const uint16_t *old_fb, const uint16_t *new_fb,
                                int shift_lx, int dir);
void hal_lcd_present_rotate(const uint16_t *fb, int scale_pct);

/* ---- PMU / Backlight / Battery / RTC / Hold ---- */
void hal_i2c_pmu_init(void);
void hal_backlight_set(int percent); /* 0..100 */
void hal_rtc_read(RtcTime *t);
void hal_rtc_write(const RtcTime *t);
void hal_battery_read(BatteryInfo *b);
int  hal_hold_is_locked(void);
int  hal_accel_read(int *ax, int *ay, int *az); /* Signed 8-bit g-force (~64 = 1g) */
void hal_accel_set_power(int on);               /* LIS331DLM active (50Hz) vs <1uA power-down */
void hal_settings_load(UserSettings *s);
void hal_settings_save(const UserSettings *s);

/* ---- Click Wheel (Capacitive Touch + Buttons) ---- */
void hal_wheel_init(void);
void hal_wheel_set_sensitivity(int level); /* 0=Low, 1=Med, 2=High */
void hal_wheel_poll(InputState *out);      /* Drains IRQ ring + fallback poll */

/* ---- Storage (NAND + FTL + FAT32 Read/Write) ---- */
int  hal_storage_init(void);
int  hal_storage_ready(void);
int  hal_scan_music(TrackInfo *tracks, int max_tracks, ArtistInfo *artists, int max_artists, int *out_artists);
int  hal_scan_wallpapers(DiskWallpaper *wps, int max_wps);
int  hal_load_bmp_wallpaper(const char *path, uint16_t *dst_rgb565_240x376);
int  hal_list_dir(const char *path, FsEntry *entries, int max_entries);
int  hal_scan_gb_roms(DiskWallpaper *roms, int max_roms);
int  hal_scan_gba_roms(DiskWallpaper *roms, int max_roms);
int  hal_scan_ipod_games(IpodGameEntry *games, int max_games);
int  hal_load_file_buf(const char *path, uint8_t *dst, int max_bytes);
int  hal_save_file_buf(const char *path, const uint8_t *src, int len);
int  hal_settings_load_disk(UserSettings *s);
int  hal_settings_save_disk(const UserSettings *s);

/* ---- Audio (CS42L58 + LM48557 + I2S2 + PL080 DMA + Helix MP3) ---- */
int  hal_audio_init(void);
int  hal_audio_ready(void);
void hal_audio_set_volume(int percent); /* 0..100 */
void hal_audio_set_output(int mode);    /* AUDIO_OUT_HP / SPEAKER / BOTH */
int  hal_audio_hp_inserted(void);
int  hal_audio_play_file(const char *path, uint32_t file_size);
void hal_audio_pause(int paused);
void hal_audio_stop(void);
int  hal_audio_is_playing(void);
int  hal_audio_is_paused(void);
int  hal_audio_track_ended(void);
void hal_audio_service(void);           /* Refills circular DMA ring with decoded MP3 frames */
void hal_audio_set_idle_power(int idle);/* Power down CS42L58/LM48557 output amps when idle */
void hal_audio_set_eq(int preset);      /* 0=Normal, 1=Bass, 2=Vocal, 3=Bright */
void hal_audio_seek_delta(int sec);     /* Relative seek +/- seconds */
void hal_audio_get_progress(uint32_t *elapsed_sec, uint32_t *total_sec, int *permille);
void hal_audio_get_spectrum(uint8_t bars[12]); /* Live 12-band visual energy from decoded PCM! */
const char *hal_audio_format_tag(void);        /* Active codec badge: MP3/OPUS/FLAC/OGG/M4A/WAV/AIFF */

/* ---- Real Hardware Camera (S5L8730 CAMIF + MIPI AUX + OV7692/OV7739) ---- */
#define CAM_EFFECT_NORMAL   0
#define CAM_EFFECT_MONO     1
#define CAM_EFFECT_SEPIA    2
#define CAM_EFFECT_VINTAGE  3
#define CAM_EFFECT_THERMAL  4
#define CAM_EFFECT_NEGATIVE 5
#define CAM_EFFECT_COUNT    6

#define MAX_CAPTURED_PHOTOS 6

typedef struct {
    int      active;
    uint16_t sensor_id;    /* 0x7692 or 0x7739, or 0 if not detected */
    uint32_t camif_id;     /* CAMIF+0x50 (expect 0x0A) */
    uint32_t aux_id;       /* AUX+0x18 (expect 0x03) */
    uint32_t frames;       /* Hardware frames captured */
    uint32_t overflows;
} CameraStatus;

int  hal_camera_start(void);
void hal_camera_stop(void);
void hal_camera_get_status(CameraStatus *st);
int  hal_camera_render_viewfinder(uint16_t dst[LCD_H][LCD_W], int y_top, int y_bot,
                                  int effect, int zoom_idx); /* zoom_idx: 0=1x, 1=1.5x, 2=2x */
int  hal_camera_capture_to_buf(uint16_t *dst_240x376, int effect, int zoom_idx);

/* ---- Hardware Diagnostics Snapshot (for About screen) ---- */
typedef struct {
    uint8_t accel_addr;    /* 0x12 or 0x32, or 0 if not found */
    uint8_t accel_who;     /* Expect 0x12 */
    int8_t  ax, ay, az;    /* Live signed 8-bit g-force */
    uint8_t spk_bus;       /* 0 or 1 */
    uint8_t spk_ack;       /* 1 if LM48557 ACKed on I2C */
    uint8_t mikey_bus;     /* 0, 1, or 0xFF if absent */
    uint8_t mikey_id;      /* Expect 0x51 or 0x52 */
    uint8_t mikey_r0c;     /* Raw status reg 0x0C */
    uint8_t usb_state;     /* 0=off, 1=waiting, 2=configured/MSC active */
} HwDiagInfo;

void hal_hw_get_diag(HwDiagInfo *out);
int  hal_storage_remount(void);

/* ---- USB 2.0 Hi-Speed Mass Storage (S5L8730 DWC2 OTG + FTL Read/Write) ---- */
void hal_usb_msc_poll(int usb_vbus_present);
int  hal_usb_msc_is_active(void);
void hal_usb_msc_dismiss(void);
int  hal_usb_msc_take_ejected_event(void);
void hal_usb_msc_get_stats(uint32_t *rd_sectors, uint32_t *wr_sectors, int *busy_dir);

#endif
