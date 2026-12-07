#include "hal.h"

/* Rockbox read-only NAND/FTL/FAT32 stack headers (vendored in nano5g_bootstub) */
#include "config.h"
#include "system.h"
#include "storage.h"
#include "file_internal.h"
#include "disk.h"
#include "dir.h"
#include "file.h"
#include <string.h>

/* Required by Rockbox rbshim.c panicf() */
void nb_panic_halt(const char *msg)
{
    (void)msg;
    /* Do not brick/spin silently forever; allow Menu+Select hardware reset */
    for (;;)
        __asm__ volatile("nop");
}

/* Required by Rockbox dir.c rbfs_dir_get_info() */
time_t dostime_mktime(uint16_t dosdate, uint16_t dostime)
{
    (void)dosdate; (void)dostime;
    return 0;
}

/* Provide Rockbox's usec_timer_init if needed */
extern void usec_timer_init(void);
extern int  usec_timer_running(void);

static int g_storage_ok = 0;

int hal_storage_init(void)
{
    if (g_storage_ok) return 0;

    if (!usec_timer_running())
        usec_timer_init();

    int rc = storage_init();
    if (rc != 0) return rc;

    filesystem_init();
    if (disk_mount_all() <= 0)
        return -2;

    g_storage_ok = 1;
    return 0;
}

int hal_storage_ready(void)
{
    return g_storage_ok;
}

int hal_storage_remount(void)
{
    if (!g_storage_ok) return hal_storage_init();
    disk_unmount_all();
    filesystem_init();
    return (disk_mount_all() > 0) ? 0 : -1;
}

/* Clean file wrappers exported for hal_audio.c */
int hal_fs_open(const char *path)
{
    if (!g_storage_ok) return -1;
    return open(path, O_RDONLY);
}

int hal_fs_read(int fd, void *buf, size_t count)
{
    if (fd < 0) return -1;
    return (int)read(fd, buf, count);
}

int hal_fs_lseek(int fd, int offset, int whence)
{
    if (fd < 0) return -1;
    return (int)lseek(fd, (off_t)offset, whence);
}

void hal_fs_close(int fd)
{
    if (fd >= 0) close(fd);
}

/* ---- Helpers ---- */
static int ends_with_ci(const char *s, const char *ext)
{
    size_t ls = strlen(s), le = strlen(ext);
    if (ls < le) return 0;
    const char *p = s + ls - le;
    for (size_t i = 0; i < le; i++) {
        char a = p[i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static void copy_trunc(char *dst, const char *src, size_t max_len)
{
    size_t i = 0;
    while (i + 1 < max_len && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int is_audio_ext(const char *name)
{
    return ends_with_ci(name, ".mp3")  || ends_with_ci(name, ".wav")  ||
           ends_with_ci(name, ".aif")  || ends_with_ci(name, ".aiff") ||
           ends_with_ci(name, ".flac") || ends_with_ci(name, ".ogg")  ||
           ends_with_ci(name, ".opus") || ends_with_ci(name, ".m4a")  ||
           ends_with_ci(name, ".aac")  || ends_with_ci(name, ".mp4");
}

static void clean_track_title(const char *fname, char *out, size_t max_len)
{
    /* Skip leading "# - " or "01 - " or "01. " prefixes */
    const char *s = fname;
    if (s[0] == '#' && s[1] == ' ' && s[2] == '-' && s[3] == ' ')
        s += 4;
    else if (s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9') {
        if (s[2] == ' ' && s[3] == '-' && s[4] == ' ') s += 5;
        else if (s[2] == '.' && s[3] == ' ') s += 4;
        else if (s[2] == '-' && s[3] == ' ') s += 4;
    }
    copy_trunc(out, s, max_len);
    if (is_audio_ext(out)) {
        char *dot = strrchr(out, '.');
        if (dot && dot > out) *dot = 0;
    }
}

/* Parse /iPod_Control/Music/<Artist>/<Album>/<File>.mp3 */
static void extract_meta_from_path(const char *fullpath, const char *fname,
                                   char *artist, size_t alen,
                                   char *album, size_t blen,
                                   char *title, size_t tlen)
{
    clean_track_title(fname, title, tlen);
    copy_trunc(artist, "Bilinmeyen Sanatçı", alen);
    copy_trunc(album,  "Albüm", blen);

    /* Split directory segments before filename */
    const char *segs[8];
    int seglens[8];
    int nseg = 0;
    const char *p = fullpath;
    while (*p && nseg < 8) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *st = p;
        while (*p && *p != '/') p++;
        segs[nseg] = st;
        seglens[nseg] = (int)(p - st);
        nseg++;
    }
    /* Last segment is filename; previous are Album, Artist */
    if (nseg >= 4) {
        /* e.g. iPod_Control / Music / Artist / Album / File */
        int idx_alb = nseg - 2;
        int idx_art = nseg - 3;
        int la = seglens[idx_art];
        if (la >= (int)alen) la = (int)alen - 1;
        memcpy(artist, segs[idx_art], (size_t)la); artist[la] = 0;

        int lb = seglens[idx_alb];
        if (lb >= (int)blen) lb = (int)blen - 1;
        memcpy(album, segs[idx_alb], (size_t)lb); album[lb] = 0;
    } else if (nseg == 3) {
        /* e.g. Music / Artist / File */
        int la = seglens[1];
        if (la >= (int)alen) la = (int)alen - 1;
        memcpy(artist, segs[1], (size_t)la); artist[la] = 0;
    }
}

static uint16_t find_or_add_artist(ArtistInfo *artists, int max_artists, int *count, const char *name)
{
    for (int i = 0; i < *count; i++) {
        if (strcasecmp(artists[i].name, name) == 0) {
            artists[i].track_count++;
            return (uint16_t)i;
        }
    }
    if (*count < max_artists) {
        int idx = (*count)++;
        copy_trunc(artists[idx].name, name, sizeof(artists[idx].name));
        artists[idx].track_count = 1;
        return (uint16_t)idx;
    }
    return 0;
}

/* Non-recursive BFS directory scanner (only 1 DIR* open at a time!) */
#define DIRQ_MAX 160
static char dir_queue[DIRQ_MAX][144];

int hal_scan_music(TrackInfo *tracks, int max_tracks,
                   ArtistInfo *artists, int max_artists, int *out_artists)
{
    *out_artists = 0;
    if (!g_storage_ok) return 0;

    int qhead = 0, qtail = 0;
    int tcount = 0;

    static const char *roots[6] = {
        "/iPod_Control/Music", "/Music", "/Audio", "/Muzik", "/Songs", "/Podcasts"
    };
    for (int r = 0; r < 6; r++) {
        DIR *test = opendir(roots[r]);
        if (test) {
            closedir(test);
            if (qtail < DIRQ_MAX)
                copy_trunc(dir_queue[qtail++], roots[r], sizeof(dir_queue[0]));
        }
    }

    while (qhead < qtail && tcount < max_tracks) {
        char cur[144];
        copy_trunc(cur, dir_queue[qhead++], sizeof(cur));

        DIR *d = opendir(cur);
        if (!d) continue;

        struct dirent *de;
        while ((de = readdir(d)) != NULL && tcount < max_tracks) {
            const char *name = de->d_name;
            if (!name[0] || name[0] == '.') continue;

            struct dirinfo info = dir_get_info(d, de);
            char full[160];
            size_t cl = strlen(cur);
            if (cl + 1 + strlen(name) + 1 >= sizeof(full)) continue;
            memcpy(full, cur, cl);
            full[cl] = '/';
            strcpy(full + cl + 1, name);

            if (info.attribute & ATTR_DIRECTORY) {
                if (qtail < DIRQ_MAX && strlen(full) < sizeof(dir_queue[0]))
                    copy_trunc(dir_queue[qtail++], full, sizeof(dir_queue[0]));
            } else if (is_audio_ext(name)) {
                TrackInfo *t = &tracks[tcount++];
                copy_trunc(t->path, full, sizeof(t->path));
                t->size = (uint32_t)info.size;
                extract_meta_from_path(full, name,
                                       t->artist, sizeof(t->artist),
                                       t->album,  sizeof(t->album),
                                       t->title,  sizeof(t->title));
                t->artist_idx = find_or_add_artist(artists, max_artists, out_artists, t->artist);
            }
        }
        closedir(d);
    }

    /* Also index top-level audio files dropped directly in root "/" */
    if (tcount < max_tracks) {
        DIR *rd = opendir("/");
        if (rd) {
            struct dirent *de;
            while ((de = readdir(rd)) != NULL && tcount < max_tracks) {
                const char *name = de->d_name;
                if (!name[0] || name[0] == '.') continue;
                struct dirinfo info = dir_get_info(rd, de);
                if (info.attribute & ATTR_DIRECTORY) continue;
                if (!is_audio_ext(name)) continue;
                char full[160];
                if (1 + strlen(name) + 1 >= sizeof(full)) continue;
                full[0] = '/';
                strcpy(full + 1, name);
                TrackInfo *t = &tracks[tcount++];
                copy_trunc(t->path, full, sizeof(t->path));
                t->size = (uint32_t)info.size;
                extract_meta_from_path(full, name,
                                       t->artist, sizeof(t->artist),
                                       t->album,  sizeof(t->album),
                                       t->title,  sizeof(t->title));
                t->artist_idx = find_or_add_artist(artists, max_artists, out_artists, t->artist);
            }
            closedir(rd);
        }
    }

    return tcount;
}

int hal_scan_wallpapers(DiskWallpaper *wps, int max_wps)
{
    if (!g_storage_ok) return 0;
    int count = 0;
    static const char *dirs[2] = { "/Wallpapers", "/Photos" };

    for (int di = 0; di < 2 && count < max_wps; di++) {
        DIR *d = opendir(dirs[di]);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d)) != NULL && count < max_wps) {
            const char *name = de->d_name;
            if (!name[0] || name[0] == '.') continue;
            struct dirinfo info = dir_get_info(d, de);
            if (info.attribute & ATTR_DIRECTORY) continue;
            if (ends_with_ci(name, ".bmp")) {
                DiskWallpaper *w = &wps[count++];
                size_t dl = strlen(dirs[di]);
                memcpy(w->path, dirs[di], dl);
                w->path[dl] = '/';
                copy_trunc(w->path + dl + 1, name, sizeof(w->path) - dl - 1);
                copy_trunc(w->name, name, sizeof(w->name));
                size_t nl = strlen(w->name);
                if (nl > 4) w->name[nl - 4] = 0;
            }
        }
        closedir(d);
    }
    return count;
}

/* Load standard uncompressed 24-bit or 32-bit Windows BMP and center-crop/scale to 240x376 RGB565 */
static uint8_t bmp_row_buf[4096];

int hal_load_bmp_wallpaper(const char *path, uint16_t *dst_rgb565)
{
    int fd = hal_fs_open(path);
    if (fd < 0) return -1;

    uint8_t hdr[54];
    if (hal_fs_read(fd, hdr, 54) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        hal_fs_close(fd);
        return -2;
    }

    uint32_t data_off = (uint32_t)hdr[10] | ((uint32_t)hdr[11] << 8) |
                        ((uint32_t)hdr[12] << 16) | ((uint32_t)hdr[13] << 24);
    int32_t  bmp_w    = (int32_t)((uint32_t)hdr[18] | ((uint32_t)hdr[19] << 8) |
                        ((uint32_t)hdr[20] << 16) | ((uint32_t)hdr[21] << 24));
    int32_t  bmp_h    = (int32_t)((uint32_t)hdr[22] | ((uint32_t)hdr[23] << 8) |
                        ((uint32_t)hdr[24] << 16) | ((uint32_t)hdr[25] << 24));
    uint16_t bpp      = (uint16_t)hdr[28] | ((uint16_t)hdr[29] << 8);
    uint32_t comp     = (uint32_t)hdr[30] | ((uint32_t)hdr[31] << 8) |
                        ((uint32_t)hdr[32] << 16) | ((uint32_t)hdr[33] << 24);

    int top_down = 0;
    if (bmp_h < 0) { bmp_h = -bmp_h; top_down = 1; }

    if (bmp_w <= 0 || bmp_h <= 0 || bmp_w > 1024 || (bpp != 24 && bpp != 32) || comp != 0) {
        hal_fs_close(fd);
        return -3;
    }

    int bytes_pp = bpp / 8;
    int stride = (bmp_w * bytes_pp + 3) & ~3;
    if (stride > (int)sizeof(bmp_row_buf)) {
        hal_fs_close(fd);
        return -4;
    }

    /* Aspect-fill crop box */
    int crop_w = bmp_w, crop_h = bmp_h;
    int off_x = 0, off_y = 0;
    if (bmp_w * LCD_H > bmp_h * LCD_W) {
        crop_w = (bmp_h * LCD_W) / LCD_H;
        off_x  = (bmp_w - crop_w) / 2;
    } else {
        crop_h = (bmp_w * LCD_H) / LCD_W;
        off_y  = (bmp_h - crop_h) / 2;
    }

    int last_sy = -1;
    for (int y = 0; y < LCD_H; y++) {
        int sy = off_y + (y * crop_h) / LCD_H;
        if (sy >= bmp_h) sy = bmp_h - 1;
        int file_row = top_down ? sy : (bmp_h - 1 - sy);

        if (file_row != last_sy) {
            hal_fs_lseek(fd, (int)(data_off + (uint32_t)file_row * (uint32_t)stride), SEEK_SET);
            if (hal_fs_read(fd, bmp_row_buf, (size_t)stride) != stride) {
                hal_fs_close(fd);
                return -5;
            }
            last_sy = file_row;
        }

        uint16_t *out_row = &dst_rgb565[y * LCD_W];
        for (int x = 0; x < LCD_W; x++) {
            int sx = off_x + (x * crop_w) / LCD_W;
            if (sx >= bmp_w) sx = bmp_w - 1;
            const uint8_t *px = &bmp_row_buf[sx * bytes_pp];
            int b = px[0], g = px[1], r = px[2];
            out_row[x] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
    }

    hal_fs_close(fd);
    return 0;
}

int hal_list_dir(const char *path, FsEntry *entries, int max_entries)
{
    if (!g_storage_ok) return 0;
    DIR *d = opendir(path);
    if (!d) return 0;

    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < max_entries) {
        if (!de->d_name[0]) continue;
        if (de->d_name[0] == '.' && de->d_name[1] == 0) continue;
        if (de->d_name[0] == '.' && de->d_name[1] == '.' && de->d_name[2] == 0) continue;
        struct dirinfo info = dir_get_info(d, de);
        copy_trunc(entries[n].name, de->d_name, sizeof(entries[n].name));
        entries[n].size   = (uint32_t)info.size;
        entries[n].is_dir = (info.attribute & ATTR_DIRECTORY) ? 1 : 0;
        n++;
    }
    closedir(d);

    /* Insertion-sort: directories first, then case-insensitive A-Z */
    for (int i = 1; i < n; i++) {
        FsEntry key = entries[i];
        int j = i - 1;
        while (j >= 0) {
            int swap = 0;
            if (entries[j].is_dir != key.is_dir)
                swap = (!entries[j].is_dir && key.is_dir);
            else
                swap = (strcasecmp(entries[j].name, key.name) > 0);
            if (!swap) break;
            entries[j + 1] = entries[j];
            j--;
        }
        entries[j + 1] = key;
    }
    return n;
}

static int scan_roms_ext(DiskWallpaper *roms, int max_roms, const char *ext, int ext_len)
{
    if (!g_storage_ok) return 0;
    int count = 0;
    static const char *dirs[3] = { "/Games", "/ROMs", "/" };
    for (int di = 0; di < 3 && count < max_roms; di++) {
        DIR *d = opendir(dirs[di]);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d)) != NULL && count < max_roms) {
            const char *name = de->d_name;
            if (!name[0] || name[0] == '.') continue;
            struct dirinfo info = dir_get_info(d, de);
            if (info.attribute & ATTR_DIRECTORY) continue;
            if (ends_with_ci(name, ext)) {
                DiskWallpaper *r = &roms[count++];
                if (dirs[di][1] == 0) {
                    r->path[0] = '/';
                    copy_trunc(r->path + 1, name, sizeof(r->path) - 1);
                } else {
                    size_t dl = strlen(dirs[di]);
                    memcpy(r->path, dirs[di], dl);
                    r->path[dl] = '/';
                    copy_trunc(r->path + dl + 1, name, sizeof(r->path) - dl - 1);
                }
                copy_trunc(r->name, name, sizeof(r->name));
                size_t nl = strlen(r->name);
                if ((int)nl > ext_len) r->name[nl - (size_t)ext_len] = 0;
            }
        }
        closedir(d);
    }
    return count;
}

int hal_scan_gb_roms(DiskWallpaper *roms, int max_roms)
{
    return scan_roms_ext(roms, max_roms, ".gb", 3);
}

int hal_scan_gba_roms(DiskWallpaper *roms, int max_roms)
{
    return scan_roms_ext(roms, max_roms, ".gba", 4);
}

/* ---- Original Apple iPod Click Wheel Games (.ipg ZIP + iPod_Control/Games_RO) Scanner ---- */
static int contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i]) {
            char a = p[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            i++;
        }
        if (i == nl) return 1;
    }
    return 0;
}

static uint8_t match_native_ipod_game(const char *name)
{
    if (contains_ci(name, "vortex"))    return 1;
    if (contains_ci(name, "klondike") || contains_ci(name, "solitaire")) return 2;
    if (contains_ci(name, "maze"))      return 3;
    if (contains_ci(name, "quiz"))      return 4;
    if (contains_ci(name, "brick") || contains_ci(name, "arkanoid"))     return 5;
    if (contains_ci(name, "tetris") || contains_ci(name, "tetrix"))      return 6;
    return 0;
}

/* Extract <key>KEY</key> ... <string>VAL</string> from an XML manifest.plist buffer */
static void plist_extract_string(const char *xml, const char *key, char *out, size_t out_cap)
{
    if (!xml || !key || !out || out_cap < 2) return;
    char pat[48];
    size_t kl = strlen(key);
    if (kl > 34) return;
    pat[0] = '<'; pat[1] = 'k'; pat[2] = 'e'; pat[3] = 'y'; pat[4] = '>';
    memcpy(pat + 5, key, kl);
    memcpy(pat + 5 + kl, "</key>", 7);

    const char *p = xml;
    size_t pl = strlen(pat);
    while (*p) {
        if (memcmp(p, pat, pl) == 0) {
            p += pl;
            /* Seek next <string>...</string> */
            const char *s = p;
            int limit = 160;
            while (*s && limit-- > 0) {
                if (memcmp(s, "<string>", 8) == 0) {
                    s += 8;
                    size_t n = 0;
                    while (*s && *s != '<' && n + 1 < out_cap)
                        out[n++] = *s++;
                    out[n] = 0;
                    return;
                }
                s++;
            }
            return;
        }
        p++;
    }
}

static void parse_manifest_buf(const char *xml, IpodGameEntry *g)
{
    char tmp[48];
    tmp[0] = 0;
    plist_extract_string(xml, "Name", tmp, sizeof(tmp));
    if (!tmp[0]) plist_extract_string(xml, "CFBundleDisplayName", tmp, sizeof(tmp));
    if (!tmp[0]) plist_extract_string(xml, "CFBundleName", tmp, sizeof(tmp));
    if (tmp[0]) copy_trunc(g->name, tmp, sizeof(g->name));

    tmp[0] = 0;
    plist_extract_string(xml, "GUID", tmp, sizeof(tmp));
    if (!tmp[0]) plist_extract_string(xml, "CFBundleIdentifier", tmp, sizeof(tmp));
    if (!tmp[0]) plist_extract_string(xml, "GameID", tmp, sizeof(tmp));
    if (tmp[0]) copy_trunc(g->game_id, tmp, sizeof(g->game_id));

    tmp[0] = 0;
    plist_extract_string(xml, "Executable", tmp, sizeof(tmp));
    if (!tmp[0]) plist_extract_string(xml, "CFBundleExecutable", tmp, sizeof(tmp));
    if (tmp[0]) copy_trunc(g->exec_name, tmp, sizeof(g->exec_name));
}

/* Inspect an .ipg (ZIP archive) local headers for manifest.plist, EAPP magic & FairPlay .sinf */
static void inspect_ipg_zip(IpodGameEntry *g)
{
    int fd = hal_fs_open(g->path);
    if (fd < 0) return;

    uint32_t pos = 0;
    uint8_t hdr[30];
    char ename[96];
    for (int ent = 0; ent < 48; ent++) {
        if (hal_fs_lseek(fd, (int)pos, SEEK_SET) < 0) break;
        if (hal_fs_read(fd, hdr, 30) != 30) break;
        /* PK\x03\x04 local file header magic */
        if (hdr[0] != 'P' || hdr[1] != 'K' || hdr[2] != 3 || hdr[3] != 4) break;

        uint16_t method  = (uint16_t)hdr[8]  | ((uint16_t)hdr[9]  << 8);
        uint32_t comp_sz = (uint32_t)hdr[18] | ((uint32_t)hdr[19] << 8) |
                           ((uint32_t)hdr[20] << 16) | ((uint32_t)hdr[21] << 24);
        uint16_t name_ln = (uint16_t)hdr[26] | ((uint16_t)hdr[27] << 8);
        uint16_t xtra_ln = (uint16_t)hdr[28] | ((uint16_t)hdr[29] << 8);

        int rlen = (name_ln < (uint16_t)(sizeof(ename) - 1)) ? (int)name_ln : (int)(sizeof(ename) - 1);
        if (rlen > 0) {
            if (hal_fs_read(fd, ename, (size_t)rlen) != rlen) break;
            ename[rlen] = 0;
        } else {
            ename[0] = 0;
        }

        uint32_t data_off = pos + 30u + (uint32_t)name_ln + (uint32_t)xtra_ln;
        if (ends_with_ci(ename, ".sinf") || contains_ci(ename, "SC_Info")) {
            g->has_drm = 1;
        } else if (ends_with_ci(ename, "manifest.plist") && method == 0 && comp_sz > 0 && comp_sz < 4096u) {
            if (hal_fs_lseek(fd, (int)data_off, SEEK_SET) >= 0) {
                int n = hal_fs_read(fd, bmp_row_buf, comp_sz);
                if (n > 0) {
                    bmp_row_buf[n < (int)sizeof(bmp_row_buf) ? n : (int)sizeof(bmp_row_buf) - 1] = 0;
                    parse_manifest_buf((const char *)bmp_row_buf, g);
                }
            }
        } else if (contains_ci(ename, "Executable/") && !ends_with_ci(ename, "/")) {
            const char *sl = strrchr(ename, '/');
            copy_trunc(g->exec_name, sl ? sl + 1 : ename, sizeof(g->exec_name));
            if (method == 0 && comp_sz >= 4u) {
                uint8_t mag[4] = {0};
                if (hal_fs_lseek(fd, (int)data_off, SEEK_SET) >= 0 && hal_fs_read(fd, mag, 4) == 4) {
                    if (mag[0] == 'E' && mag[1] == 'A' && mag[2] == 'P' && mag[3] == 'P')
                        g->has_eapp = 1;
                }
            }
        }

        /* Advance safely to next local header (abort if data-descriptor comp_sz==0 on deflate) */
        if (comp_sz == 0 && method != 0) break;
        uint32_t next = data_off + comp_sz;
        if (next <= pos) break;
        pos = next;
    }
    hal_fs_close(fd);
}

/* Inspect an extracted Games_RO/<bundle> folder */
static void inspect_ipg_dir(IpodGameEntry *g)
{
    char pbuf[192];
    /* Try <dir>/manifest.plist */
    copy_trunc(pbuf, g->path, sizeof(pbuf));
    if (strlen(pbuf) + 16 < sizeof(pbuf)) {
        strcat(pbuf, "/manifest.plist");
        int n = hal_load_file_buf(pbuf, bmp_row_buf, (int)sizeof(bmp_row_buf) - 1);
        if (n > 0) {
            bmp_row_buf[n] = 0;
            parse_manifest_buf((const char *)bmp_row_buf, g);
        }
    }
    /* Check <dir>/Executable/ for EAPP magic or .sinf FairPlay ticket */
    copy_trunc(pbuf, g->path, sizeof(pbuf));
    if (strlen(pbuf) + 14 < sizeof(pbuf)) {
        strcat(pbuf, "/Executable");
        DIR *ed = opendir(pbuf);
        if (ed) {
            struct dirent *de;
            while ((de = readdir(ed)) != NULL) {
                if (!de->d_name[0] || de->d_name[0] == '.') continue;
                if (ends_with_ci(de->d_name, ".sinf")) {
                    g->has_drm = 1;
                } else if (!g->exec_name[0]) {
                    copy_trunc(g->exec_name, de->d_name, sizeof(g->exec_name));
                    char ep[192];
                    copy_trunc(ep, pbuf, sizeof(ep));
                    if (strlen(ep) + 1 + strlen(de->d_name) < sizeof(ep)) {
                        strcat(ep, "/"); strcat(ep, de->d_name);
                        uint8_t mag[4] = {0};
                        if (hal_load_file_buf(ep, mag, 4) == 4 &&
                            mag[0] == 'E' && mag[1] == 'A' && mag[2] == 'P' && mag[3] == 'P')
                            g->has_eapp = 1;
                    }
                }
            }
            closedir(ed);
        }
    }
}

int hal_scan_ipod_games(IpodGameEntry *games, int max_games)
{
    if (!g_storage_ok || !games || max_games <= 0) return 0;
    int count = 0;
    static const char *dirs[4] = {
        "/iPod_Control/Games_RO",
        "/iPod_Control/Games",
        "/Games",
        "/ROMs"
    };
    for (int di = 0; di < 4 && count < max_games; di++) {
        DIR *d = opendir(dirs[di]);
        if (!d) continue;
        struct dirent *de;
        while ((de = readdir(d)) != NULL && count < max_games) {
            const char *name = de->d_name;
            if (!name[0] || name[0] == '.') continue;
            struct dirinfo info = dir_get_info(d, de);
            int is_dir = (info.attribute & ATTR_DIRECTORY) ? 1 : 0;
            int is_ipg = (!is_dir && ends_with_ci(name, ".ipg"));
            /* In Games_RO / iPod_Control/Games, accept extracted game bundle subdirectories too */
            int is_bundle_dir = (is_dir && di < 2);
            if (!is_ipg && !is_bundle_dir) continue;

            IpodGameEntry *g = &games[count++];
            memset(g, 0, sizeof(*g));
            size_t dl = strlen(dirs[di]);
            if (dl + 1 + strlen(name) + 1 >= sizeof(g->path)) { count--; continue; }
            memcpy(g->path, dirs[di], dl);
            g->path[dl] = '/';
            strcpy(g->path + dl + 1, name);
            copy_trunc(g->name, name, sizeof(g->name));
            if (is_ipg) {
                size_t nl = strlen(g->name);
                if (nl > 4) g->name[nl - 4] = 0;
            }
            g->size   = (uint32_t)info.size;
            g->is_dir = (uint8_t)is_dir;

            if (is_ipg) inspect_ipg_zip(g);
            else        inspect_ipg_dir(g);

            g->native_match = match_native_ipod_game(g->name);
            if (!g->native_match)
                g->native_match = match_native_ipod_game(name);
        }
        closedir(d);
    }
    return count;
}

int hal_load_file_buf(const char *path, uint8_t *dst, int max_bytes)
{
    int fd = hal_fs_open(path);
    if (fd < 0) return -1;
    int total = 0;
    while (total < max_bytes) {
        int chunk = max_bytes - total;
        if (chunk > 16384) chunk = 16384;
        int rd = hal_fs_read(fd, dst + total, (size_t)chunk);
        if (rd <= 0) break;
        total += rd;
    }
    hal_fs_close(fd);
    return total;
}

extern int nand_flush(void);

int hal_save_file_buf(const char *path, const uint8_t *src, int len)
{
    if (!g_storage_ok || !path || (!src && len > 0) || len < 0) return -1;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return -2;
    int off = 0;
    while (off < len) {
        int chunk = len - off;
        if (chunk > 16384) chunk = 16384;
        int wr = (int)write(fd, src + off, (size_t)chunk);
        if (wr <= 0) {
            close(fd);
            return -3;
        }
        off += wr;
    }
    close(fd);
    nand_flush();
    return off;
}

/* ---- Permanent FAT32 NAND Settings Persistence (/.rockbox/dark_classic.cfg) ---- */
#define DCFG_MAGIC   0x47464344u /* "DCFG" */
#define DCFG_VERSION 2u
#define DCFG_PATH    "/.rockbox/dark_classic.cfg"

typedef struct {
    uint32_t     magic;
    uint32_t     version;
    UserSettings cfg;
    uint8_t      pad[38];
    uint32_t     crc32;
} DiskSettingsBlob;

static uint32_t cfg_crc32(const uint8_t *data, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= data[i];
        for (int b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return ~c;
}

int hal_settings_load_disk(UserSettings *s)
{
    if (!g_storage_ok || !s) return -1;
    DiskSettingsBlob blob;
    int n = hal_load_file_buf(DCFG_PATH, (uint8_t *)&blob, (int)sizeof(blob));
    if (n != (int)sizeof(blob)) return -2;
    if (blob.magic != DCFG_MAGIC) return -3;
    uint32_t expect = cfg_crc32((const uint8_t *)&blob, sizeof(blob) - sizeof(uint32_t));
    if (blob.crc32 != expect) return -4;

    if (blob.version == DCFG_VERSION) {
        *s = blob.cfg;
        return 0;
    } else if (blob.version == 1u) {
        /* Seamless upgrade from v1 dark_classic.cfg (preserves theme/accent/font/lang!) */
        uint8_t prev_vb = s->verbose_boot;
        uint8_t prev_pm = s->power_mode;
        memcpy(s, &blob.cfg, 12); /* first 12 bytes identical to v1 UserSettings */
        s->verbose_boot = prev_vb;
        s->power_mode   = prev_pm;
        return 0;
    }
    return -3;
}

int hal_settings_save_disk(const UserSettings *s)
{
    if (!g_storage_ok || !s) return -1;
    DiskSettingsBlob blob;
    memset(&blob, 0, sizeof(blob));
    blob.magic   = DCFG_MAGIC;
    blob.version = DCFG_VERSION;
    blob.cfg     = *s;
    blob.crc32   = cfg_crc32((const uint8_t *)&blob, sizeof(blob) - sizeof(uint32_t));
    int rc = hal_save_file_buf(DCFG_PATH, (const uint8_t *)&blob, (int)sizeof(blob));
    return (rc == (int)sizeof(blob)) ? 0 : -2;
}
