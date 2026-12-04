#ifndef CLASSIC_ALBUM_ART_H
#define CLASSIC_ALBUM_ART_H

#include <stdint.h>

#define ART_HERO_SZ 128
#define ART_CF_SZ   64

/* Clear all cached album covers (call after USB remount / music rescan) */
void album_art_invalidate_all(void);

/* Load or fetch cached 128x128 RGB565 cover for track_idx (from MP3 ID3v2 APIC JPEG/BMP
 * or folder cover.jpg/folder.jpg/cover.bmp). Returns pointer to 128x128 RGB565 or NULL. */
const uint16_t *album_art_get_hero(int track_idx, const char *mp3_path);

/* Load or fetch cached 64x64 RGB565 cover for Cover Flow (5-slot LRU cache).
 * Returns pointer to 64x64 RGB565 or NULL if track has no artwork. */
const uint16_t *album_art_get_cf(int track_idx, const char *mp3_path);

#ifdef HOST_SIM
/* Direct test helper for host verification */
int album_art_decode_file_to_buf(const char *mp3_or_img_path, uint16_t *dst, int dst_sz);
#endif

#endif
