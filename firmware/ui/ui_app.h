#ifndef CLASSIC_UI_H
#define CLASSIC_UI_H

#include "hal.h"

/* Theme surface modes selectable live in Settings -> Tema (9 handcrafted themes!) */
#define THEME_DARK_SLATE    0  /* DEFAULT: 2009 Apple Classic Dark Titanium (#0E1016) */
#define THEME_OLED_BLACK    1  /* Pure Jet Black (#000000) */
#define THEME_LIGHT_ORIG    2  /* 1-to-1 Factory 2009 White Apple iPod */
#define THEME_MIDNIGHT_NAVY 3  /* Deep Midnight Sapphire Blue */
#define THEME_EMERALD_PRO   4  /* Dark Studio Forest Emerald */
#define THEME_CRIMSON_DARK  5  /* Anodized (PRODUCT)RED Dark Burgundy */
#define THEME_RETRO_AMBER   6  /* Vintage Hi-Fi Warm Amber CRT */
#define THEME_CYBER_VIOLET  7  /* Midnight Ultraviolet / Amethyst */
#define THEME_WARM_PAPER    8  /* Soft Vintage Champagne / Cream Light */
#define THEME_MODE_COUNT    9

/* Highlight bar accent colors selectable live in Settings -> Seçim Rengi */
#define HI_APPLE_BLUE  0    /* Iconic 2009 Apple Glossy Aqua Blue */
#define HI_GRAPHITE    1    /* Dark Pro Titanium Graphite */
#define HI_CRIMSON     2    /* Apple Music Crimson */
#define HI_EMERALD     3    /* Deep Emerald */
#define HI_AMBER       4    /* Pro Amber */
#define HI_VIOLET      5    /* Ultraviolet Gloss */
#define HI_ROSE_GOLD   6    /* Metallic Rose Gold */
#define HI_COUNT       7

typedef enum {
    CSCR_MAIN = 0,     /* Authentic 2009 Apple Split-Screen Main Menu ("iPod") */
    CSCR_MUSIC_MENU,   /* Muzikler submenu */
    CSCR_TRACKS,       /* Full-width song list */
    CSCR_ARTISTS,      /* Full-width artist list */
    CSCR_NOW_PLAYING,  /* 2009 Apple Nano 5G Now Playing + smooth marquee + reflection */
    CSCR_COVER_FLOW,   /* Iconic 2009 Apple 3D Cover Flow (Landscape 376x240!) */
    CSCR_VIDEOS,       /* Recorded camera video clips player */
    CSCR_CAMERA,       /* Real hardware Camera: BOTH Photo AND Video Recording! */
    CSCR_PHOTOS,       /* Captured photos + E:\Wallpapers viewer */
    CSCR_GAMES,        /* 2009 Classic Dark Games Menu + 3 Arcade Games */
    CSCR_IPOD_GAMES,   /* Original Apple iPod Games (Vortex, Klondike, Maze, Quiz + .ipg) */
    CSCR_IPOD_PLAY,    /* Live Original iPod Click Wheel Game */
    CSCR_IPOD_INFO,    /* Parsed .ipg / iPod_Control/Games_RO Package Inspector */
    CSCR_GBA_MENU,     /* Game Boy Advance (.gba) ROM Selector (E:\Games\ + Built-in Demo) */
    CSCR_GBA_PLAY,     /* Live ARM7TDMI Game Boy Advance Emulator (Portrait & 360x240 Landscape!) */
    CSCR_GB_MENU,      /* Game Boy (.gb) ROM Selector (E:\Games\ + Built-in Demo) */
    CSCR_GB_PLAY,      /* Live Peanut-GB Game Boy DMG Emulator! */
    CSCR_AI_MENU,      /* 2009 Classic Dark LLaMA-32M AI Menu */
    CSCR_AI_INPUT,     /* 2009 iPod Click Wheel Prompt Letter Ribbon */
    CSCR_AI_CHAT,      /* Live Streaming LLaMA-32M Response Viewer */
    CSCR_EXTRAS,       /* Extras submenu (Saat, Kronometre, Sayac, Dosyalar) */
    CSCR_CLOCK,        /* 2009 Analog Alarm Clock / Stopwatch / Timer */
    CSCR_FILES,        /* E:\ FAT32 File Browser */
    CSCR_SETTINGS,     /* Full Settings (Theme, Highlight, Font Size/Weight, Rotate, Audio...) */
    CSCR_ABOUT,        /* 2009 Apple Orb About / Hardware info screen */
    CSCR_USB_DISK      /* 2009 Dark Apple USB File Transfer ("Bağlantıyı Kesmeyin") */
} ClassicScreen;

void ui_init(void);
void ui_tick(const InputState *in, uint32_t now_ms);
void ui_render(void);
int  ui_is_dirty(void);
void ui_mark_dirty(void);
int  ui_is_sleeping(void);
int  ui_wants_fast_loop(void);

#ifdef HOST_SIM
void ui_sim_set_screen(ClassicScreen scr);
void ui_sim_set_theme(int mode, int hi);
void ui_sim_set_lang(int lang);
void ui_sim_set_main_sel(int sel);
void ui_sim_set_font(int size_idx, int bold);
void ui_sim_set_cam_video_demo(int rec_mode);
void ui_sim_set_landscape(int land);
void ui_sim_launch_gb_demo(void);
void ui_sim_launch_gba_demo(void);
void ui_sim_launch_ipod_game(int game_id);
void ui_sim_launch_arcade(int game_id);
void ui_sim_set_ai_demo(const char *prompt, const char *reply);
#endif

#endif
