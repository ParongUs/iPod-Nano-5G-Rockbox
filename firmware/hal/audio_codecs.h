#ifndef LIQUID27_AUDIO_CODECS_H
#define LIQUID27_AUDIO_CODECS_H

#include <stdint.h>
#include <stddef.h>

/* ============================================================================
 *  UNIFIED BARE-METAL MULTI-FORMAT AUDIO ENGINE FOR iPOD NANO 5G (S5L8730)
 *  Supported formats (100% integer/fixed-point, streaming from FAT32 NAND):
 *    - MP3  (Helix Fixed-Point)
 *    - WAV  (PCM 8/16/24/32-bit, IEEE Float32, IMA-ADPCM)
 *    - AIFF / AIFC (Apple Big-Endian & sowt PCM 8/16/24-bit)
 *    - FLAC (dr_flac pure-integer lossless, 8/16/24-bit, auto >48kHz decimate)
 *    - OGG  (Xiph Tremor fixed-point Vorbis + Opus-in-Ogg auto-detect)
 *    - OPUS (Official Xiph libopus 1.4 FIXED_POINT RFC 6716 + libogg)
 *    - AAC  (Helix Fixed-Point ADTS AAC-LC)
 *    - M4A / MP4 (ISO BMFF moov/stbl streaming demuxer + Helix Fixed-Point AAC)
 * ============================================================================ */

#define AUD_CHUNK_SAMPS 2304 /* 1152 stereo frames = 2304 int16 halfwords */

typedef enum {
    AUD_FMT_NONE = 0,
    AUD_FMT_MP3,
    AUD_FMT_WAV,
    AUD_FMT_AIFF,
    AUD_FMT_FLAC,
    AUD_FMT_OGG_VORBIS,
    AUD_FMT_OPUS,
    AUD_FMT_AAC_ADTS,
    AUD_FMT_M4A_AAC
} AudioFormat;

/* File I/O hooks supplied by hal_audio.c (or PC test harness) */
typedef struct {
    int  (*open_fn)(const char *path);
    int  (*read_fn)(int fd, void *buf, size_t count);
    int  (*seek_fn)(int fd, int offset, int whence);
    void (*close_fn)(int fd);
} AudioFileOps;

void        audio_codecs_set_io(const AudioFileOps *ops);
int         audio_codec_open(const char *path, uint32_t file_size, int *out_srate);
void        audio_codec_close(void);

/* Fills exactly AUD_CHUNK_SAMPS interleaved stereo int16 samples.
 * Returns 1 if audio produced, 0 on clean EOF / error (buffer zero-padded). */
int         audio_codec_decode_chunk(int16_t *dst_stereo_2304, int *out_srate);

void        audio_codec_seek_delta(int delta_sec);
void        audio_codec_get_progress(uint32_t *elapsed_sec, uint32_t *total_sec, int *permille);
AudioFormat audio_codec_get_format(void);
const char *audio_codec_format_tag(void); /* e.g. "MP3", "OPUS", "FLAC", "OGG", "M4A", "WAV" */

/* Helper: returns 1 if filename has any supported audio extension */
int         audio_ext_supported(const char *filename);

#endif
