#include "audio_codecs.h"
#include <string.h>
#include <stdint.h>

#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

/* ============================================================================
 *  FREESTANDING 256 KiB COALESCING CODEC HEAP (ZERO OS / ZERO LEAKS!)
 *  Resets cleanly on every audio_codec_close(); never touches 59.75 MiB arena!
 * ============================================================================ */
#define CODEC_POOL_BYTES (256u * 1024u)

typedef struct PoolBlk {
    uint32_t size; /* payload bytes (multiple of 8) */
    uint8_t  used;
    uint8_t  pad[3];
    struct PoolBlk *next;
} PoolBlk;

static uint8_t  g_codec_pool[CODEC_POOL_BYTES] __attribute__((aligned(32)));
static PoolBlk *g_pool_head = NULL;

static void codec_pool_reset(void)
{
    g_pool_head = (PoolBlk *)g_codec_pool;
    g_pool_head->size = CODEC_POOL_BYTES - (uint32_t)sizeof(PoolBlk);
    g_pool_head->used = 0;
    g_pool_head->next = NULL;
}

void *codec_malloc(size_t sz)
{
    if (!g_pool_head) codec_pool_reset();
    if (sz == 0) sz = 8;
    uint32_t need = (uint32_t)((sz + 7u) & ~7u);
    PoolBlk *b = g_pool_head;
    while (b) {
        if (!b->used && b->size >= need) {
            if (b->size >= need + (uint32_t)sizeof(PoolBlk) + 16u) {
                PoolBlk *rem = (PoolBlk *)((uint8_t *)(b + 1) + need);
                rem->size = b->size - need - (uint32_t)sizeof(PoolBlk);
                rem->used = 0;
                rem->next = b->next;
                b->size = need;
                b->next = rem;
            }
            b->used = 1;
            return (void *)(b + 1);
        }
        b = b->next;
    }
    return NULL;
}

void *codec_calloc(size_t n, size_t sz)
{
    size_t tot = n * sz;
    void *p = codec_malloc(tot);
    if (p) memset(p, 0, tot);
    return p;
}

void codec_free(void *ptr)
{
    if (!ptr || !g_pool_head) return;
    uint8_t *p = (uint8_t *)ptr;
    if (p < g_codec_pool + sizeof(PoolBlk) || p >= g_codec_pool + CODEC_POOL_BYTES) return;
    PoolBlk *b = ((PoolBlk *)ptr) - 1;
    b->used = 0;
    /* Coalesce adjacent free blocks */
    PoolBlk *cur = g_pool_head;
    while (cur && cur->next) {
        if (!cur->used && !cur->next->used) {
            cur->size += (uint32_t)sizeof(PoolBlk) + cur->next->size;
            cur->next = cur->next->next;
        } else {
            cur = cur->next;
        }
    }
}

void *codec_realloc(void *ptr, size_t sz)
{
    if (!ptr) return codec_malloc(sz);
    if (sz == 0) { codec_free(ptr); return NULL; }
    PoolBlk *b = ((PoolBlk *)ptr) - 1;
    uint32_t old_sz = b->size;
    if (old_sz >= sz) return ptr;
    void *np = codec_malloc(sz);
    if (!np) return NULL;
    memcpy(np, ptr, old_sz);
    codec_free(ptr);
    return np;
}

#ifndef HOST_SIM
/* Export freestanding libc heap + tiny helpers for Tremor/Ogg/Helix AAC/Opus on bare-metal ARM */
void *malloc(size_t sz)             { return codec_malloc(sz); }
void *calloc(size_t n, size_t sz)   { return codec_calloc(n, sz); }
void *realloc(void *p, size_t sz)   { return codec_realloc(p, sz); }
void  free(void *p)                 { codec_free(p); }

void *memchr(const void *s, int c, size_t n)
{
    const uint8_t *p = (const uint8_t *)s;
    uint8_t ch = (uint8_t)c;
    for (size_t i = 0; i < n; i++)
        if (p[i] == ch) return (void *)(p + i);
    return NULL;
}

int abs(int v)  { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *))
{
    if (nmemb < 2 || size == 0) return;
    uint8_t *a = (uint8_t *)base;
    uint8_t tmp[64];
    for (size_t gap = nmemb >> 1; gap > 0; gap >>= 1) {
        for (size_t i = gap; i < nmemb; i++) {
            size_t j = i;
            while (j >= gap && compar(a + (j - gap) * size, a + j * size) > 0) {
                uint8_t *p1 = a + (j - gap) * size;
                uint8_t *p2 = a + j * size;
                size_t rem = size;
                while (rem > 0) {
                    size_t c = rem > sizeof(tmp) ? sizeof(tmp) : rem;
                    memcpy(tmp, p1, c);
                    memcpy(p1, p2, c);
                    memcpy(p2, tmp, c);
                    p1 += c; p2 += c; rem -= c;
                }
                j -= gap;
            }
        }
    }
}
#endif

/* ============================================================================
 *  INCLUDE VENDORED FIXED-POINT CODECS
 * ============================================================================ */
#include "mp3dec.h"
#include "aacdec.h"
#include <ogg/ogg.h>
#include "ivorbiscodec.h"
#include "ivorbisfile.h"
#include "opus.h"

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DRFLAC_MALLOC(sz)       codec_malloc(sz)
#define DRFLAC_REALLOC(p, sz)   codec_realloc(p, sz)
#define DRFLAC_FREE(p)          codec_free(p)
#define DRFLAC_COPY_MEMORY(d,s,sz) memcpy(d,s,sz)
#define DRFLAC_ZERO_MEMORY(p,sz)   memset(p,0,sz)
#define DRFLAC_ASSERT(x)        ((void)0)
#include "dr_flac.h"

/* ============================================================================
 *  FILE I/O & SHARED STREAM STATE
 * ============================================================================ */
static AudioFileOps g_io = { NULL, NULL, NULL, NULL };

void audio_codecs_set_io(const AudioFileOps *ops)
{
    if (ops) g_io = *ops;
}

static int         g_fd         = -1;
static uint32_t    g_file_size  = 0;
static uint32_t    g_file_pos   = 0;
static AudioFormat g_fmt        = AUD_FMT_NONE;
static int         g_raw_srate  = 44100;
static int         g_out_srate  = 44100;
static int         g_decim2     = 0; /* 1 if raw_srate > 48000 -> 2:1 downsample */
static int         g_channels   = 2;
static uint64_t    g_played_fr  = 0; /* output stereo frames delivered */
static uint64_t    g_total_fr   = 0; /* estimated total output frames (0 = derive from file_pos) */
static uint32_t    g_bitrate    = 128000;
static int         g_eof        = 0;

/* Shared 16 KiB raw stream buffer (used by MP3 / WAV / AIFF / AAC / Opus) */
#define STREAM_INBUF_SZ 16384
static uint8_t  g_inbuf[STREAM_INBUF_SZ] __attribute__((aligned(32)));
static int      g_in_left = 0;
static uint8_t *g_in_ptr  = g_inbuf;

/* Shared stereo PCM FIFO (16384 halfwords = 8192 stereo frames) */
#define PCM_FIFO_SAMPS 16384
static int16_t  g_pcm_fifo[PCM_FIFO_SAMPS] __attribute__((aligned(32)));
static int      g_fifo_rd = 0;
static int      g_fifo_wr = 0;
static int16_t  g_tmp_pcm[5760 * 2] __attribute__((aligned(32))); /* up to 120ms stereo Opus! */

static int fs_read_at(void *buf, size_t n)
{
    if (g_fd < 0 || !g_io.read_fn) return 0;
    int r = g_io.read_fn(g_fd, buf, n);
    if (r > 0) g_file_pos += (uint32_t)r;
    return r;
}

static int fs_seek_abs(uint32_t off)
{
    if (g_fd < 0 || !g_io.seek_fn) return -1;
    if (off > g_file_size) off = g_file_size;
    int r = g_io.seek_fn(g_fd, (int)off, SEEK_SET);
    if (r >= 0) g_file_pos = (uint32_t)r;
    return r;
}

static uint16_t rd_le16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd_be16(const uint8_t *p) { return ((uint16_t)p[0] << 8) | (uint16_t)p[1]; }
static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int ends_with_ci(const char *s, const char *ext)
{
    if (!s || !ext) return 0;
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

int audio_ext_supported(const char *filename)
{
    if (!filename) return 0;
    return ends_with_ci(filename, ".mp3")  ||
           ends_with_ci(filename, ".wav")  ||
           ends_with_ci(filename, ".aif")  ||
           ends_with_ci(filename, ".aiff") ||
           ends_with_ci(filename, ".flac") ||
           ends_with_ci(filename, ".ogg")  ||
           ends_with_ci(filename, ".opus") ||
           ends_with_ci(filename, ".m4a")  ||
           ends_with_ci(filename, ".aac")  ||
           ends_with_ci(filename, ".mp4");
}

static void fifo_reset(void) { g_fifo_rd = 0; g_fifo_wr = 0; }
static int  fifo_avail(void) { return g_fifo_wr - g_fifo_rd; }

static void fifo_compact(void)
{
    int av = g_fifo_wr - g_fifo_rd;
    if (g_fifo_rd > 0) {
        if (av > 0) memmove(g_pcm_fifo, g_pcm_fifo + g_fifo_rd, (size_t)av * sizeof(int16_t));
        g_fifo_rd = 0;
        g_fifo_wr = av;
    }
}

/* Push mono or stereo 16-bit PCM frames into stereo FIFO (with optional 2:1 >48kHz decimation) */
static void fifo_push_pcm(const int16_t *src, int frames, int nch)
{
    if (frames <= 0) return;
    if (g_fifo_wr + frames * 2 > PCM_FIFO_SAMPS) fifo_compact();
    int space_fr = (PCM_FIFO_SAMPS - g_fifo_wr) / 2;
    if (space_fr <= 0) return;

    int16_t *dst = g_pcm_fifo + g_fifo_wr;
    int out_fr = 0;
    if (g_decim2) {
        for (int i = 0; i + 1 < frames && out_fr < space_fr; i += 2) {
            if (nch == 1) {
                int16_t v = (int16_t)(((int32_t)src[i] + (int32_t)src[i + 1]) >> 1);
                dst[out_fr * 2] = v; dst[out_fr * 2 + 1] = v;
            } else {
                int16_t l = (int16_t)(((int32_t)src[i * nch]     + (int32_t)src[(i + 1) * nch])     >> 1);
                int16_t r = (int16_t)(((int32_t)src[i * nch + 1] + (int32_t)src[(i + 1) * nch + 1]) >> 1);
                dst[out_fr * 2] = l; dst[out_fr * 2 + 1] = r;
            }
            out_fr++;
        }
    } else if (nch == 2) {
        out_fr = (frames < space_fr) ? frames : space_fr;
        memcpy(dst, src, (size_t)(out_fr * 2) * sizeof(int16_t));
    } else if (nch == 1) {
        out_fr = (frames < space_fr) ? frames : space_fr;
        for (int i = 0; i < out_fr; i++) {
            dst[i * 2] = src[i]; dst[i * 2 + 1] = src[i];
        }
    } else {
        out_fr = (frames < space_fr) ? frames : space_fr;
        for (int i = 0; i < out_fr; i++) {
            dst[i * 2] = src[i * nch]; dst[i * 2 + 1] = src[i * nch + 1];
        }
    }
    g_fifo_wr += out_fr * 2;
}

static void set_srate_raw(int sr)
{
    if (sr < 8000) sr = 44100;
    g_raw_srate = sr;
    if (sr > 48000) {
        g_decim2 = 1;
        g_out_srate = sr / 2;
    } else {
        g_decim2 = 0;
        g_out_srate = sr;
    }
}

/* ============================================================================
 *  1. MP3 (HELIX FIXED-POINT)
 * ============================================================================ */
static HMP3Decoder g_mp3_dec = NULL;
static uint32_t    g_mp3_data_start = 0;

static void inbuf_refill(void)
{
    if (g_eof) return;
    if (g_in_left > 0 && g_in_ptr != g_inbuf)
        memmove(g_inbuf, g_in_ptr, (size_t)g_in_left);
    g_in_ptr = g_inbuf;
    int space = STREAM_INBUF_SZ - g_in_left;
    if (space < 2048) return;
    int r = fs_read_at(g_inbuf + g_in_left, (size_t)space);
    if (r <= 0) g_eof = 1;
    else        g_in_left += r;
}

static int mp3_open(void)
{
    g_mp3_dec = MP3InitDecoder();
    if (!g_mp3_dec) return -1;
    g_in_left = 0; g_in_ptr = g_inbuf; g_eof = 0;
    g_mp3_data_start = 0;
    fs_seek_abs(0);
    inbuf_refill();
    if (g_in_left >= 10 && g_in_ptr[0] == 'I' && g_in_ptr[1] == 'D' && g_in_ptr[2] == '3') {
        uint32_t sz = (((uint32_t)(g_in_ptr[6] & 0x7Fu)) << 21) |
                      (((uint32_t)(g_in_ptr[7] & 0x7Fu)) << 14) |
                      (((uint32_t)(g_in_ptr[8] & 0x7Fu)) << 7)  |
                       ((uint32_t)(g_in_ptr[9] & 0x7Fu));
        uint32_t skip = 10u + sz + ((g_in_ptr[5] & 0x10u) ? 10u : 0u);
        if (skip < g_file_size) {
            g_mp3_data_start = skip;
            fs_seek_abs(skip);
            g_in_left = 0; g_in_ptr = g_inbuf; g_eof = 0;
            inbuf_refill();
        }
    }
    set_srate_raw(44100);
    g_bitrate = 192000;
    /* Peek first valid MP3 header so 48 kHz / 32 kHz / 22 kHz tracks report exact rate BEFORE DMA starts! */
    if (g_in_left >= 4) {
        int off = MP3FindSyncWord(g_in_ptr, g_in_left);
        if (off >= 0 && off + 4 <= g_in_left) {
            MP3FrameInfo fi;
            if (MP3GetNextFrameInfo(g_mp3_dec, &fi, g_in_ptr + off) == ERR_MP3_NONE) {
                if (fi.samprate > 0) set_srate_raw(fi.samprate);
                if (fi.bitrate > 0)  g_bitrate = (uint32_t)fi.bitrate;
                if (fi.nChans > 0)   g_channels = fi.nChans;
            }
        }
    }
    return 0;
}

static int mp3_produce(void)
{
    for (int tries = 0; tries < 16; tries++) {
        if (g_in_left < 2048 && !g_eof) inbuf_refill();
        if (g_in_left < 4) return 0;
        int off = MP3FindSyncWord(g_in_ptr, g_in_left);
        if (off < 0) {
            g_in_left = 0; g_in_ptr = g_inbuf;
            if (g_eof) return 0;
            continue;
        }
        g_in_ptr += off; g_in_left -= off;
        int err = MP3Decode(g_mp3_dec, &g_in_ptr, &g_in_left, g_tmp_pcm, 0);
        if (err == ERR_MP3_NONE) {
            MP3FrameInfo fi;
            MP3GetLastFrameInfo(g_mp3_dec, &fi);
            if (fi.samprate > 0 && fi.samprate != g_raw_srate) set_srate_raw(fi.samprate);
            if (fi.bitrate > 0) g_bitrate = (uint32_t)fi.bitrate;
            g_channels = fi.nChans > 0 ? fi.nChans : 2;
            int fr = fi.outputSamps / g_channels;
            fifo_push_pcm(g_tmp_pcm, fr, g_channels);
            return 1;
        } else if (err == ERR_MP3_INDATA_UNDERFLOW || err == ERR_MP3_MAINDATA_UNDERFLOW) {
            if (g_eof) return 0;
            inbuf_refill();
        } else {
            if (g_in_left > 0) { g_in_ptr++; g_in_left--; }
        }
    }
    return 0;
}

/* ============================================================================
 *  2. WAV (PCM 8/16/24/32-bit, IEEE Float32, IMA-ADPCM) & APPLE AIFF/AIFC
 * ============================================================================ */
static uint16_t g_wav_tag       = 1;
static uint16_t g_wav_bps       = 16;
static uint16_t g_wav_blk_align = 4;
static uint32_t g_wav_data_off  = 0;
static uint32_t g_wav_data_sz   = 0;
static uint32_t g_wav_data_pos  = 0;
static int      g_wav_big_end   = 0;

static const int8_t IMA_IDX_TAB[16] = { -1,-1,-1,-1, 2,4,6,8, -1,-1,-1,-1, 2,4,6,8 };
static const int16_t IMA_STEP_TAB[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,
    118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,
    963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,
    5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,
    24623,27086,29794,32767
};

static inline int16_t ima_step(int nib, int *pred, int *idx)
{
    int step = IMA_STEP_TAB[*idx];
    int diff = step >> 3;
    if (nib & 1) diff += step >> 2;
    if (nib & 2) diff += step >> 1;
    if (nib & 4) diff += step;
    int p = *pred + ((nib & 8) ? -diff : diff);
    if (p > 32767) p = 32767; else if (p < -32768) p = -32768;
    *pred = p;
    int ni = *idx + IMA_IDX_TAB[nib & 15];
    if (ni < 0) ni = 0; else if (ni > 88) ni = 88;
    *idx = ni;
    return (int16_t)p;
}

static int wav_open(void)
{
    uint8_t h[12];
    fs_seek_abs(0);
    if (fs_read_at(h, 12) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return -1;
    int got_fmt = 0, got_data = 0;
    uint32_t pos = 12;
    while (pos + 8 <= g_file_size) {
        uint8_t ch[8];
        fs_seek_abs(pos);
        if (fs_read_at(ch, 8) != 8) break;
        uint32_t csz = rd_le32(ch + 4);
        if (memcmp(ch, "fmt ", 4) == 0 && csz >= 16) {
            uint8_t fb[40];
            uint32_t rn = csz > sizeof(fb) ? (uint32_t)sizeof(fb) : csz;
            if (fs_read_at(fb, rn) != (int)rn) return -2;
            g_wav_tag       = rd_le16(fb + 0);
            g_channels      = rd_le16(fb + 2);
            int sr          = (int)rd_le32(fb + 4);
            g_wav_blk_align = rd_le16(fb + 12);
            g_wav_bps       = rd_le16(fb + 14);
            if (g_wav_tag == 0xFFFEu && rn >= 26) g_wav_tag = rd_le16(fb + 24);
            set_srate_raw(sr);
            got_fmt = 1;
        } else if (memcmp(ch, "data", 4) == 0) {
            g_wav_data_off = pos + 8;
            g_wav_data_sz  = csz;
            if (g_wav_data_off + g_wav_data_sz > g_file_size)
                g_wav_data_sz = g_file_size - g_wav_data_off;
            got_data = 1;
            break;
        }
        pos += 8 + ((csz + 1u) & ~1u);
    }
    if (!got_fmt || !got_data || g_channels < 1 || g_channels > 2) return -3;
    if (g_wav_tag != 1 && g_wav_tag != 3 && g_wav_tag != 0x11) return -4;
    g_wav_big_end = 0;
    g_wav_data_pos = 0;
    fs_seek_abs(g_wav_data_off);
    if (g_wav_tag == 1 || g_wav_tag == 3) {
        uint32_t bpf = (uint32_t)(g_channels * (g_wav_bps / 8));
        if (bpf > 0) g_total_fr = (g_wav_data_sz / bpf) >> (g_decim2 ? 1 : 0);
    }
    return 0;
}

static uint32_t aiff_parse_ext80(const uint8_t b[10])
{
    int exp = (((int)(b[0] & 0x7Fu) << 8) | b[1]) - 16383;
    uint32_t mant = rd_be32(b + 2);
    if (exp < 0 || exp > 31) return 44100u;
    return mant >> (31 - exp);
}

static int aiff_open(void)
{
    uint8_t h[12];
    fs_seek_abs(0);
    if (fs_read_at(h, 12) != 12 || memcmp(h, "FORM", 4) != 0) return -1;
    int is_aifc = (memcmp(h + 8, "AIFC", 4) == 0);
    if (!is_aifc && memcmp(h + 8, "AIFF", 4) != 0) return -1;

    int got_comm = 0, got_ssnd = 0;
    g_wav_big_end = 1;
    uint32_t pos = 12;
    while (pos + 8 <= g_file_size) {
        uint8_t ch[8];
        fs_seek_abs(pos);
        if (fs_read_at(ch, 8) != 8) break;
        uint32_t csz = rd_be32(ch + 4);
        if (memcmp(ch, "COMM", 4) == 0 && csz >= 18) {
            uint8_t cb[22];
            uint32_t rn = csz > sizeof(cb) ? (uint32_t)sizeof(cb) : csz;
            if (fs_read_at(cb, rn) != (int)rn) return -2;
            g_channels = rd_be16(cb + 0);
            uint32_t nframes = rd_be32(cb + 2);
            g_wav_bps  = rd_be16(cb + 6);
            uint32_t sr = aiff_parse_ext80(cb + 8);
            if (is_aifc && rn >= 22 && memcmp(cb + 18, "sowt", 4) == 0)
                g_wav_big_end = 0;
            g_wav_tag = 1;
            set_srate_raw((int)sr);
            g_total_fr = nframes >> (g_decim2 ? 1 : 0);
            got_comm = 1;
        } else if (memcmp(ch, "SSND", 4) == 0 && csz >= 8) {
            uint8_t sh[8];
            if (fs_read_at(sh, 8) != 8) return -3;
            uint32_t ss_off = rd_be32(sh);
            g_wav_data_off = pos + 16 + ss_off;
            g_wav_data_sz  = (csz > 8 + ss_off) ? (csz - 8 - ss_off) : 0;
            if (g_wav_data_off + g_wav_data_sz > g_file_size)
                g_wav_data_sz = g_file_size - g_wav_data_off;
            got_ssnd = 1;
            break;
        }
        pos += 8 + ((csz + 1u) & ~1u);
    }
    if (!got_comm || !got_ssnd || g_channels < 1 || g_channels > 2) return -4;
    g_wav_data_pos = 0;
    fs_seek_abs(g_wav_data_off);
    return 0;
}

static int wav_aiff_produce(void)
{
    uint32_t rem = (g_wav_data_pos < g_wav_data_sz) ? (g_wav_data_sz - g_wav_data_pos) : 0;
    if (rem == 0) return 0;

    if (g_wav_tag == 0x11) {
        /* IMA-ADPCM block decode */
        uint32_t bs = g_wav_blk_align;
        if (bs < (uint32_t)(4 * g_channels) || bs > STREAM_INBUF_SZ || rem < bs) return 0;
        if (fs_read_at(g_inbuf, bs) != (int)bs) return 0;
        g_wav_data_pos += bs;
        int pred[2] = {0, 0}, idx[2] = {0, 0};
        uint32_t off = 0;
        for (int c = 0; c < g_channels; c++) {
            pred[c] = (int16_t)rd_le16(g_inbuf + off);
            idx[c]  = g_inbuf[off + 2];
            if (idx[c] > 88) idx[c] = 88;
            off += 4;
        }
        int out_n = 0;
        if (g_channels == 1) {
            g_tmp_pcm[out_n++] = (int16_t)pred[0];
            while (off < bs && out_n + 2 <= 5760) {
                uint8_t b = g_inbuf[off++];
                g_tmp_pcm[out_n++] = ima_step(b & 0xF, &pred[0], &idx[0]);
                g_tmp_pcm[out_n++] = ima_step(b >> 4,  &pred[0], &idx[0]);
            }
            fifo_push_pcm(g_tmp_pcm, out_n, 1);
        } else {
            g_tmp_pcm[out_n++] = (int16_t)pred[0];
            g_tmp_pcm[out_n++] = (int16_t)pred[1];
            while (off + 8 <= bs && out_n + 16 <= 5760 * 2) {
                int16_t ls[8], rs[8];
                for (int k = 0; k < 4; k++) {
                    uint8_t b = g_inbuf[off + k];
                    ls[k * 2]     = ima_step(b & 0xF, &pred[0], &idx[0]);
                    ls[k * 2 + 1] = ima_step(b >> 4,  &pred[0], &idx[0]);
                }
                for (int k = 0; k < 4; k++) {
                    uint8_t b = g_inbuf[off + 4 + k];
                    rs[k * 2]     = ima_step(b & 0xF, &pred[1], &idx[1]);
                    rs[k * 2 + 1] = ima_step(b >> 4,  &pred[1], &idx[1]);
                }
                off += 8;
                for (int k = 0; k < 8; k++) {
                    g_tmp_pcm[out_n++] = ls[k];
                    g_tmp_pcm[out_n++] = rs[k];
                }
            }
            fifo_push_pcm(g_tmp_pcm, out_n / 2, 2);
        }
        return 1;
    }

    int bps_bytes = (g_wav_bps + 7) / 8;
    if (bps_bytes < 1 || bps_bytes > 4) return 0;
    int bpf = bps_bytes * g_channels;
    uint32_t want_fr = 1152u << (g_decim2 ? 1 : 0);
    uint32_t want_b = want_fr * (uint32_t)bpf;
    if (want_b > STREAM_INBUF_SZ) want_b = (STREAM_INBUF_SZ / (uint32_t)bpf) * (uint32_t)bpf;
    if (want_b > rem) want_b = (rem / (uint32_t)bpf) * (uint32_t)bpf;
    if (want_b == 0) return 0;

    int rd = fs_read_at(g_inbuf, want_b);
    if (rd < bpf) return 0;
    g_wav_data_pos += (uint32_t)rd;

    int samps = rd / bps_bytes;
    const uint8_t *p = g_inbuf;
    for (int i = 0; i < samps; i++) {
        int16_t s = 0;
        if (g_wav_tag == 3 && bps_bytes == 4) {
            /* IEEE 32-bit float -> int16 (integer exponent/mantissa conversion, zero libm!) */
            uint32_t u = rd_le32(p);
            int sign = (u >> 31) ? -1 : 1;
            int exp  = (int)((u >> 23) & 0xFFu) - 127;
            uint32_t m = (u & 0x7FFFFFu) | 0x800000u;
            int32_t v = 0;
            if (exp >= 0) v = 32767;
            else if (exp >= -15) v = (int32_t)(m >> (8 - exp));
            v *= sign;
            if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
            s = (int16_t)v;
        } else if (bps_bytes == 1) {
            s = g_wav_big_end ? (int16_t)((int8_t)p[0] << 8) : (int16_t)(((int)p[0] - 128) << 8);
        } else if (bps_bytes == 2) {
            s = g_wav_big_end ? (int16_t)rd_be16(p) : (int16_t)rd_le16(p);
        } else if (bps_bytes == 3) {
            s = g_wav_big_end ? (int16_t)(((uint16_t)p[0] << 8) | p[1])
                              : (int16_t)(((uint16_t)p[2] << 8) | p[1]);
        } else {
            s = g_wav_big_end ? (int16_t)rd_be16(p) : (int16_t)rd_le16(p + 2);
        }
        g_tmp_pcm[i] = s;
        p += bps_bytes;
    }
    fifo_push_pcm(g_tmp_pcm, samps / g_channels, g_channels);
    return 1;
}

/* ============================================================================
 *  3. FLAC (dr_flac PURE-INTEGER LOSSLESS)
 * ============================================================================ */
static drflac *g_flac = NULL;

static size_t flac_on_read(void *user, void *buf, size_t bytes)
{
    (void)user;
    int r = fs_read_at(buf, bytes);
    return (r > 0) ? (size_t)r : 0;
}

static drflac_bool32 flac_on_seek(void *user, int offset, drflac_seek_origin origin)
{
    (void)user;
    int64_t target = 0;
    if (origin == DRFLAC_SEEK_SET)      target = (int64_t)offset;
    else if (origin == DRFLAC_SEEK_END) target = (int64_t)g_file_size + (int64_t)offset;
    else                                target = (int64_t)g_file_pos + (int64_t)offset;
    if (target < 0) target = 0;
    if (target > (int64_t)g_file_size) target = (int64_t)g_file_size;
    return fs_seek_abs((uint32_t)target) >= 0 ? DRFLAC_TRUE : DRFLAC_FALSE;
}

static drflac_bool32 flac_on_tell(void *user, drflac_int64 *pCursor)
{
    (void)user;
    if (!pCursor) return DRFLAC_FALSE;
    *pCursor = (drflac_int64)g_file_pos;
    return DRFLAC_TRUE;
}

static int flac_open(void)
{
    fs_seek_abs(0);
    g_flac = drflac_open(flac_on_read, flac_on_seek, flac_on_tell, NULL, NULL);
    if (!g_flac) return -1;
    g_channels = (int)g_flac->channels;
    if (g_channels < 1 || g_channels > 8) { drflac_close(g_flac); g_flac = NULL; return -2; }
    set_srate_raw((int)g_flac->sampleRate);
    g_total_fr = g_flac->totalPCMFrameCount >> (g_decim2 ? 1 : 0);
    return 0;
}

static int flac_produce(void)
{
    if (!g_flac) return 0;
    drflac_uint64 want = (drflac_uint64)(1152u << (g_decim2 ? 1 : 0));
    if (want * (drflac_uint64)g_channels > 5760u * 2u)
        want = (5760u * 2u) / (drflac_uint64)g_channels;
    drflac_uint64 got = drflac_read_pcm_frames_s16(g_flac, want, g_tmp_pcm);
    if (got == 0) return 0;
    fifo_push_pcm(g_tmp_pcm, (int)got, g_channels);
    return 1;
}

/* ============================================================================
 *  4. OGG VORBIS (XIPH TREMOR FIXED-POINT)
 * ============================================================================ */
static OggVorbis_File g_vorbis;
static int            g_vorbis_open = 0;

static size_t vorb_read(void *ptr, size_t sz, size_t nm, void *ds)
{
    (void)ds;
    size_t want = sz * nm;
    if (want == 0) return 0;
    int r = fs_read_at(ptr, want);
    return (r > 0) ? ((size_t)r / sz) : 0;
}

static int vorb_seek(void *ds, ogg_int64_t off, int whence)
{
    (void)ds;
    int64_t target = 0;
    if (whence == SEEK_SET)      target = off;
    else if (whence == SEEK_CUR) target = (int64_t)g_file_pos + off;
    else if (whence == SEEK_END) target = (int64_t)g_file_size + off;
    if (target < 0) target = 0;
    if ((uint64_t)target > g_file_size) target = (int64_t)g_file_size;
    return (fs_seek_abs((uint32_t)target) >= 0) ? 0 : -1;
}

static long vorb_tell(void *ds)
{
    (void)ds;
    return (long)g_file_pos;
}

static int vorbis_open(void)
{
    ov_callbacks cb = { vorb_read, vorb_seek, NULL, vorb_tell };
    fs_seek_abs(0);
    if (ov_open_callbacks((void *)1, &g_vorbis, NULL, 0, cb) != 0)
        return -1;
    g_vorbis_open = 1;
    vorbis_info *vi = ov_info(&g_vorbis, -1);
    if (!vi || vi->channels < 1 || vi->channels > 2) {
        ov_clear(&g_vorbis); g_vorbis_open = 0; return -2;
    }
    g_channels = vi->channels;
    set_srate_raw((int)vi->rate);
    ogg_int64_t tot = ov_pcm_total(&g_vorbis, -1);
    if (tot > 0) g_total_fr = (uint64_t)tot >> (g_decim2 ? 1 : 0);
    return 0;
}

static int vorbis_produce(void)
{
    if (!g_vorbis_open) return 0;
    int sect = 0;
    long n = ov_read(&g_vorbis, (char *)g_tmp_pcm, 4096, &sect);
    if (n <= 0) return 0;
    int samps = (int)(n / 2);
    fifo_push_pcm(g_tmp_pcm, samps / g_channels, g_channels);
    return 1;
}

/* ============================================================================
 *  5. OGG OPUS (OFFICIAL XIPH LIBOPUS 1.4 FIXED_POINT + LIBOGG)
 * ============================================================================ */
static ogg_sync_state   g_op_oy;
static ogg_stream_state g_op_os;
static int              g_op_ogg_init = 0;
static int              g_op_st_init  = 0;
static OpusDecoder     *g_op_dec      = NULL;
static int              g_op_preskip  = 0;
static int              g_op_gain_q8  = 0;
static int              g_op_hdr_step = 0; /* 0=head, 1=tags, 2=audio */

static int ogg_pull_packet(ogg_packet *op)
{
    for (;;) {
        if (g_op_st_init) {
            int pr = ogg_stream_packetout(&g_op_os, op);
            if (pr == 1) return 1;
        }
        ogg_page og;
        while (ogg_sync_pageout(&g_op_oy, &og) != 1) {
            char *buf = ogg_sync_buffer(&g_op_oy, 4096);
            if (!buf) return 0;
            int rd = fs_read_at(buf, 4096);
            if (rd <= 0) return 0;
            ogg_sync_wrote(&g_op_oy, rd);
        }
        if (!g_op_st_init) {
            ogg_stream_init(&g_op_os, ogg_page_serialno(&og));
            g_op_st_init = 1;
        }
        ogg_stream_pagein(&g_op_os, &og);
    }
}

static int opus_open(void)
{
    fs_seek_abs(0);
    ogg_sync_init(&g_op_oy);
    g_op_ogg_init = 1;
    g_op_st_init  = 0;
    g_op_dec      = NULL;
    g_op_hdr_step = 0;

    ogg_packet op;
    if (!ogg_pull_packet(&op)) return -1;
    if (op.bytes < 19 || memcmp(op.packet, "OpusHead", 8) != 0) return -2;

    int ch = op.packet[9];
    if (ch < 1 || ch > 2) ch = 2;
    g_channels   = ch;
    g_op_preskip = (int)rd_le16(op.packet + 10);
    g_op_gain_q8 = (int)(int16_t)rd_le16(op.packet + 16);

    int dsz = opus_decoder_get_size(ch);
    g_op_dec = (OpusDecoder *)codec_malloc((size_t)dsz);
    if (!g_op_dec) return -3;
    if (opus_decoder_init(g_op_dec, 48000, ch) != OPUS_OK) return -4;

    /* Skip OpusTags packet */
    if (ogg_pull_packet(&op)) g_op_hdr_step = 2;
    set_srate_raw(48000);
    g_bitrate = 96000;

    /* Scan tail of Ogg Opus file for last OggS granulepos -> exact duration! */
    if (g_file_size > 64) {
        uint32_t save_pos = g_file_pos;
        uint32_t tail_sz = g_file_size > 8192u ? 8192u : g_file_size;
        uint32_t tail_off = g_file_size - tail_sz;
        fs_seek_abs(tail_off);
        int rd = fs_read_at(g_inbuf, tail_sz);
        if (rd >= 27) {
            for (int i = rd - 27; i >= 0; i--) {
                if (g_inbuf[i] == 'O' && g_inbuf[i + 1] == 'g' &&
                    g_inbuf[i + 2] == 'g' && g_inbuf[i + 3] == 'S') {
                    uint64_t gp = (uint64_t)rd_le32(g_inbuf + i + 6) |
                                  ((uint64_t)rd_le32(g_inbuf + i + 10) << 32);
                    if (gp > (uint64_t)g_op_preskip && gp < 0x8000000000000000ULL) {
                        g_total_fr = gp - (uint64_t)g_op_preskip;
                        break;
                    }
                }
            }
        }
        fs_seek_abs(save_pos);
    }
    return 0;
}

static int opus_produce(void)
{
    if (!g_op_dec) return 0;
    for (int tries = 0; tries < 8; tries++) {
        ogg_packet op;
        if (!ogg_pull_packet(&op)) return 0;
        if (op.bytes >= 8 && (memcmp(op.packet, "OpusHead", 8) == 0 || memcmp(op.packet, "OpusTags", 8) == 0))
            continue;
        int n = opus_decode(g_op_dec, op.packet, (opus_int32)op.bytes, g_tmp_pcm, 5760, 0);
        if (n <= 0) continue;
        int skip = 0;
        if (g_op_preskip > 0) {
            skip = (n < g_op_preskip) ? n : g_op_preskip;
            g_op_preskip -= skip;
            if (skip >= n) continue;
        }
        int fr = n - skip;
        const int16_t *src = g_tmp_pcm + skip * g_channels;
        fifo_push_pcm(src, fr, g_channels);
        return 1;
    }
    return 0;
}

/* ============================================================================
 *  6. AAC (ADTS) & M4A/MP4 (ISO BMFF STREAMING DEMUXER + HELIX FIXED-POINT AAC)
 * ============================================================================ */
static HAACDecoder g_aac_dec = NULL;

/* Compact streaming M4A sample table state (supports multi-hour M4A in <20 KiB RAM!) */
typedef struct { uint32_t first_chunk, spc; } Mp4Stsc;
static uint32_t *g_m4a_stco     = NULL;
static uint32_t  g_m4a_stco_n   = 0;
static Mp4Stsc  *g_m4a_stsc     = NULL;
static uint32_t  g_m4a_stsc_n   = 0;
static uint32_t  g_m4a_stsz_off = 0; /* file offset of per-sample sizes */
static uint32_t  g_m4a_stsz_def = 0; /* constant sample size if non-zero */
static uint32_t  g_m4a_nsamples = 0;
static uint32_t  g_m4a_cur_samp = 0;
static uint32_t  g_m4a_cur_chk  = 1; /* 1-based chunk index */
static uint32_t  g_m4a_in_chk   = 0; /* sample index inside current chunk */
static uint32_t  g_m4a_chk_off  = 0; /* byte offset inside current chunk */
static uint32_t  g_m4a_stsc_idx = 0;
static int       g_m4a_srate    = 44100;
static int       g_m4a_chans    = 2;
static int       g_m4a_got_esds = 0;

static const int AAC_SR_TAB[13] = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350
};

static void m4a_parse_esds(uint32_t pos, uint32_t end)
{
    uint32_t len = end - pos;
    if (len > 256) len = 256;
    uint8_t buf[256];
    fs_seek_abs(pos);
    if (fs_read_at(buf, len) != (int)len) return;
    /* Locate DecoderSpecificInfo tag 0x05 inside esds */
    for (uint32_t i = 4; i + 4 < len; i++) {
        if (buf[i] == 0x05) {
            uint32_t j = i + 1;
            while (j < len && (buf[j] & 0x80u)) j++;
            j++; /* skip length byte */
            if (j + 2 <= len) {
                uint16_t asc = rd_be16(buf + j);
                int sri = (asc >> 7) & 0x0F;
                int ch  = (asc >> 3) & 0x0F;
                if (sri < 13) g_m4a_srate = AAC_SR_TAB[sri];
                if (ch >= 1 && ch <= 2) g_m4a_chans = ch;
                g_m4a_got_esds = 1;
                return;
            }
        }
    }
}

static void m4a_scan_boxes(uint32_t pos, uint32_t end, int depth)
{
    if (depth > 8) return;
    uint8_t h[8];
    while (pos + 8 <= end) {
        fs_seek_abs(pos);
        if (fs_read_at(h, 8) != 8) break;
        uint32_t sz = rd_be32(h);
        uint32_t hdr_sz = 8;
        if (sz == 1 && pos + 16 <= end) {
            uint8_t h64[8];
            if (fs_read_at(h64, 8) != 8) break;
            sz = rd_be32(h64 + 4);
            hdr_sz = 16;
        } else if (sz == 0) {
            sz = end - pos;
        }
        if (sz < hdr_sz || pos + sz > end) break;
        uint32_t bstart = pos + hdr_sz, bend = pos + sz;

        if (memcmp(h + 4, "moov", 4) == 0 || memcmp(h + 4, "trak", 4) == 0 ||
            memcmp(h + 4, "mdia", 4) == 0 || memcmp(h + 4, "minf", 4) == 0 ||
            memcmp(h + 4, "stbl", 4) == 0) {
            m4a_scan_boxes(bstart, bend, depth + 1);
        } else if (memcmp(h + 4, "stsd", 4) == 0 && bstart + 8 < bend) {
            m4a_scan_boxes(bstart + 8, bend, depth + 1);
        } else if (memcmp(h + 4, "mp4a", 4) == 0 && bstart + 28 < bend) {
            uint8_t mb[28];
            fs_seek_abs(bstart);
            if (fs_read_at(mb, 28) == 28) {
                int ch = rd_be16(mb + 16);
                int sr = rd_be16(mb + 24);
                if (ch >= 1 && ch <= 2) g_m4a_chans = ch;
                if (sr >= 8000 && sr <= 48000) g_m4a_srate = sr;
            }
            m4a_scan_boxes(bstart + 28, bend, depth + 1);
        } else if (memcmp(h + 4, "esds", 4) == 0) {
            m4a_parse_esds(bstart, bend);
        } else if (memcmp(h + 4, "stsz", 4) == 0 && bstart + 12 <= bend) {
            uint8_t sb[12];
            fs_seek_abs(bstart);
            if (fs_read_at(sb, 12) == 12) {
                g_m4a_stsz_def = rd_be32(sb + 4);
                g_m4a_nsamples = rd_be32(sb + 8);
                g_m4a_stsz_off = bstart + 12;
            }
        } else if (memcmp(h + 4, "stco", 4) == 0 && bstart + 8 <= bend) {
            uint8_t sb[8];
            fs_seek_abs(bstart);
            if (fs_read_at(sb, 8) == 8) {
                uint32_t n = rd_be32(sb + 4);
                if (n > 16384u) n = 16384u;
                g_m4a_stco = (uint32_t *)codec_malloc(n * sizeof(uint32_t));
                if (g_m4a_stco) {
                    g_m4a_stco_n = n;
                    for (uint32_t i = 0; i < n; i++) {
                        uint8_t b4[4];
                        if (fs_read_at(b4, 4) != 4) { g_m4a_stco_n = i; break; }
                        g_m4a_stco[i] = rd_be32(b4);
                    }
                }
            }
        } else if (memcmp(h + 4, "co64", 4) == 0 && bstart + 8 <= bend) {
            uint8_t sb[8];
            fs_seek_abs(bstart);
            if (fs_read_at(sb, 8) == 8) {
                uint32_t n = rd_be32(sb + 4);
                if (n > 16384u) n = 16384u;
                g_m4a_stco = (uint32_t *)codec_malloc(n * sizeof(uint32_t));
                if (g_m4a_stco) {
                    g_m4a_stco_n = n;
                    for (uint32_t i = 0; i < n; i++) {
                        uint8_t b8[8];
                        if (fs_read_at(b8, 8) != 8) { g_m4a_stco_n = i; break; }
                        g_m4a_stco[i] = rd_be32(b8 + 4);
                    }
                }
            }
        } else if (memcmp(h + 4, "stsc", 4) == 0 && bstart + 8 <= bend) {
            uint8_t sb[8];
            fs_seek_abs(bstart);
            if (fs_read_at(sb, 8) == 8) {
                uint32_t n = rd_be32(sb + 4);
                if (n > 4096u) n = 4096u;
                g_m4a_stsc = (Mp4Stsc *)codec_malloc(n * sizeof(Mp4Stsc));
                if (g_m4a_stsc) {
                    g_m4a_stsc_n = n;
                    for (uint32_t i = 0; i < n; i++) {
                        uint8_t b12[12];
                        if (fs_read_at(b12, 12) != 12) { g_m4a_stsc_n = i; break; }
                        g_m4a_stsc[i].first_chunk = rd_be32(b12 + 0);
                        g_m4a_stsc[i].spc         = rd_be32(b12 + 4);
                    }
                }
            }
        }
        pos = bend;
    }
}

static int m4a_open(void)
{
    g_m4a_stco = NULL; g_m4a_stco_n = 0;
    g_m4a_stsc = NULL; g_m4a_stsc_n = 0;
    g_m4a_stsz_off = 0; g_m4a_stsz_def = 0; g_m4a_nsamples = 0;
    g_m4a_cur_samp = 0; g_m4a_cur_chk = 1; g_m4a_in_chk = 0;
    g_m4a_chk_off = 0; g_m4a_stsc_idx = 0;
    g_m4a_srate = 44100; g_m4a_chans = 2; g_m4a_got_esds = 0;

    m4a_scan_boxes(0, g_file_size, 0);
    if (!g_m4a_stco || g_m4a_stco_n == 0 || !g_m4a_stsc || g_m4a_stsc_n == 0 || g_m4a_nsamples == 0)
        return -1;

    g_aac_dec = AACInitDecoder();
    if (!g_aac_dec) return -2;

    AACFrameInfo fi;
    memset(&fi, 0, sizeof(fi));
    fi.nChans       = g_m4a_chans;
    fi.sampRateCore = g_m4a_srate;
    fi.profile      = AAC_PROFILE_LC;
    if (AACSetRawBlockParams(g_aac_dec, 0, &fi) != ERR_AAC_NONE)
        return -3;

    g_channels = g_m4a_chans;
    set_srate_raw(g_m4a_srate);
    g_total_fr = ((uint64_t)g_m4a_nsamples * 1024u) >> (g_decim2 ? 1 : 0);
    return 0;
}

static int m4a_produce(void)
{
    if (!g_aac_dec || g_m4a_cur_samp >= g_m4a_nsamples) return 0;

    /* Advance stsc run if needed */
    while (g_m4a_stsc_idx + 1 < g_m4a_stsc_n &&
           g_m4a_cur_chk >= g_m4a_stsc[g_m4a_stsc_idx + 1].first_chunk)
        g_m4a_stsc_idx++;

    uint32_t spc = g_m4a_stsc[g_m4a_stsc_idx].spc;
    if (spc == 0) spc = 1;
    if (g_m4a_cur_chk - 1 >= g_m4a_stco_n) return 0;

    uint32_t samp_sz = g_m4a_stsz_def;
    if (samp_sz == 0) {
        uint8_t b4[4];
        fs_seek_abs(g_m4a_stsz_off + g_m4a_cur_samp * 4u);
        if (fs_read_at(b4, 4) != 4) return 0;
        samp_sz = rd_be32(b4);
    }

    uint32_t file_off = g_m4a_stco[g_m4a_cur_chk - 1] + g_m4a_chk_off;
    g_m4a_cur_samp++;
    g_m4a_chk_off += samp_sz;
    g_m4a_in_chk++;
    if (g_m4a_in_chk >= spc) {
        g_m4a_in_chk = 0;
        g_m4a_chk_off = 0;
        g_m4a_cur_chk++;
    }

    if (samp_sz == 0 || samp_sz > STREAM_INBUF_SZ) return 1;
    fs_seek_abs(file_off);
    if (fs_read_at(g_inbuf, samp_sz) != (int)samp_sz) return 0;

    unsigned char *ptr = g_inbuf;
    int left = (int)samp_sz;
    int err = AACDecode(g_aac_dec, &ptr, &left, g_tmp_pcm);
    if (err == ERR_AAC_NONE) {
        AACFrameInfo fi;
        AACGetLastFrameInfo(g_aac_dec, &fi);
        int ch = fi.nChans > 0 ? fi.nChans : g_channels;
        if (fi.sampRateOut > 0 && fi.sampRateOut != g_raw_srate) set_srate_raw(fi.sampRateOut);
        fifo_push_pcm(g_tmp_pcm, fi.outputSamps / ch, ch);
    }
    return 1;
}

static int aac_adts_open(void)
{
    g_aac_dec = AACInitDecoder();
    if (!g_aac_dec) return -1;
    g_in_left = 0; g_in_ptr = g_inbuf; g_eof = 0;
    fs_seek_abs(0);
    inbuf_refill();
    /* Skip optional ID3v2 header on ADTS .aac */
    if (g_in_left >= 10 && g_in_ptr[0] == 'I' && g_in_ptr[1] == 'D' && g_in_ptr[2] == '3') {
        uint32_t sz = (((uint32_t)(g_in_ptr[6] & 0x7Fu)) << 21) |
                      (((uint32_t)(g_in_ptr[7] & 0x7Fu)) << 14) |
                      (((uint32_t)(g_in_ptr[8] & 0x7Fu)) << 7)  |
                       ((uint32_t)(g_in_ptr[9] & 0x7Fu));
        uint32_t skip = 10u + sz;
        if (skip < g_file_size) {
            fs_seek_abs(skip);
            g_in_left = 0; g_in_ptr = g_inbuf; g_eof = 0;
            inbuf_refill();
        }
    }
    set_srate_raw(44100);
    g_bitrate = 128000;
    return 0;
}

static int aac_adts_produce(void)
{
    for (int tries = 0; tries < 16; tries++) {
        if (g_in_left < 2048 && !g_eof) inbuf_refill();
        if (g_in_left < 7) return 0;
        int off = AACFindSyncWord(g_in_ptr, g_in_left);
        if (off < 0) {
            g_in_left = 0; g_in_ptr = g_inbuf;
            if (g_eof) return 0;
            continue;
        }
        g_in_ptr += off; g_in_left -= off;
        int err = AACDecode(g_aac_dec, &g_in_ptr, &g_in_left, g_tmp_pcm);
        if (err == ERR_AAC_NONE) {
            AACFrameInfo fi;
            AACGetLastFrameInfo(g_aac_dec, &fi);
            if (fi.sampRateOut > 0 && fi.sampRateOut != g_raw_srate) set_srate_raw(fi.sampRateOut);
            if (fi.bitRate > 0) g_bitrate = (uint32_t)fi.bitRate;
            g_channels = fi.nChans > 0 ? fi.nChans : 2;
            fifo_push_pcm(g_tmp_pcm, fi.outputSamps / g_channels, g_channels);
            return 1;
        } else if (err == ERR_AAC_INDATA_UNDERFLOW) {
            if (g_eof) return 0;
            inbuf_refill();
        } else {
            if (g_in_left > 0) { g_in_ptr++; g_in_left--; }
        }
    }
    return 0;
}

/* ============================================================================
 *  FORMAT AUTO-DETECTION & PUBLIC MULTI-CODEC API
 * ============================================================================ */
static AudioFormat detect_format(const char *path)
{
    uint8_t hdr[64];
    memset(hdr, 0, sizeof(hdr));
    fs_seek_abs(0);
    int n = fs_read_at(hdr, sizeof(hdr));
    fs_seek_abs(0);

    if (n >= 4 && memcmp(hdr, "fLaC", 4) == 0) return AUD_FMT_FLAC;
    if (n >= 12 && memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "WAVE", 4) == 0) return AUD_FMT_WAV;
    if (n >= 12 && memcmp(hdr, "FORM", 4) == 0 &&
        (memcmp(hdr + 8, "AIFF", 4) == 0 || memcmp(hdr + 8, "AIFC", 4) == 0)) return AUD_FMT_AIFF;
    if (n >= 8 && memcmp(hdr + 4, "ftyp", 4) == 0) return AUD_FMT_M4A_AAC;
    if (n >= 36 && memcmp(hdr, "OggS", 4) == 0) {
        /* Inspect first Ogg page payload for OpusHead vs vorbis! */
        int nseg = hdr[26];
        int poff = 27 + nseg;
        if (poff + 8 <= n && memcmp(hdr + poff, "OpusHead", 8) == 0)
            return AUD_FMT_OPUS;
        return AUD_FMT_OGG_VORBIS;
    }

    /* Extension fallback (handles ID3-tagged MP3/AAC & raw streams) */
    if (ends_with_ci(path, ".opus")) return AUD_FMT_OPUS;
    if (ends_with_ci(path, ".ogg"))  return AUD_FMT_OGG_VORBIS;
    if (ends_with_ci(path, ".flac")) return AUD_FMT_FLAC;
    if (ends_with_ci(path, ".wav"))  return AUD_FMT_WAV;
    if (ends_with_ci(path, ".aif") || ends_with_ci(path, ".aiff")) return AUD_FMT_AIFF;
    if (ends_with_ci(path, ".m4a") || ends_with_ci(path, ".mp4"))  return AUD_FMT_M4A_AAC;
    if (ends_with_ci(path, ".aac"))  return AUD_FMT_AAC_ADTS;
    if (n >= 2 && hdr[0] == 0xFF && (hdr[1] & 0xF6u) == 0xF0u)     return AUD_FMT_AAC_ADTS;
    return AUD_FMT_MP3;
}

void audio_codec_close(void)
{
    if (g_flac)        { drflac_close(g_flac); g_flac = NULL; }
    if (g_vorbis_open) { ov_clear(&g_vorbis); g_vorbis_open = 0; }
    if (g_op_st_init)  { ogg_stream_clear(&g_op_os); g_op_st_init = 0; }
    if (g_op_ogg_init) { ogg_sync_clear(&g_op_oy); g_op_ogg_init = 0; }
    if (g_op_dec)      { codec_free(g_op_dec); g_op_dec = NULL; }
    if (g_aac_dec)     { AACFreeDecoder(g_aac_dec); g_aac_dec = NULL; }
    if (g_mp3_dec)     { MP3FreeDecoder(g_mp3_dec); g_mp3_dec = NULL; }
    g_m4a_stco = NULL; g_m4a_stsc = NULL;

    if (g_fd >= 0 && g_io.close_fn) {
        g_io.close_fn(g_fd);
        g_fd = -1;
    }
    g_fmt = AUD_FMT_NONE;
    g_played_fr = 0;
    g_total_fr  = 0;
    fifo_reset();
    codec_pool_reset();
}

int audio_codec_open(const char *path, uint32_t file_size, int *out_srate)
{
    audio_codec_close();
    if (!path || !g_io.open_fn) return -1;

    g_fd = g_io.open_fn(path);
    if (g_fd < 0) return -2;

    if (file_size == 0 && g_io.seek_fn) {
        int endp = g_io.seek_fn(g_fd, 0, SEEK_END);
        if (endp > 0) file_size = (uint32_t)endp;
        g_io.seek_fn(g_fd, 0, SEEK_SET);
    }
    g_file_size = file_size ? file_size : 1u;
    g_file_pos  = 0;
    g_played_fr = 0;
    g_total_fr  = 0;
    g_eof       = 0;
    fifo_reset();

    AudioFormat fmt = detect_format(path);
    int rc = -10;
    switch (fmt) {
    case AUD_FMT_MP3:        rc = mp3_open();      break;
    case AUD_FMT_WAV:        rc = wav_open();      break;
    case AUD_FMT_AIFF:       rc = aiff_open();     break;
    case AUD_FMT_FLAC:       rc = flac_open();     break;
    case AUD_FMT_OGG_VORBIS: rc = vorbis_open();   break;
    case AUD_FMT_OPUS:       rc = opus_open();     break;
    case AUD_FMT_AAC_ADTS:   rc = aac_adts_open(); break;
    case AUD_FMT_M4A_AAC:    rc = m4a_open();      break;
    default: break;
    }
    if (rc != 0) {
        audio_codec_close();
        return rc;
    }
    g_fmt = fmt;
    /* Prime 1 packet to settle exact sample rate before starting I2S2 DMA */
    switch (g_fmt) {
    case AUD_FMT_MP3:        mp3_produce();      break;
    case AUD_FMT_AAC_ADTS:   aac_adts_produce(); break;
    default: break;
    }
    if (out_srate) *out_srate = g_out_srate;
    return 0;
}

int audio_codec_decode_chunk(int16_t *dst_stereo_2304, int *out_srate)
{
    if (g_fmt == AUD_FMT_NONE) {
        memset(dst_stereo_2304, 0, AUD_CHUNK_SAMPS * sizeof(int16_t));
        return 0;
    }

    int guard = 32;
    while (fifo_avail() < AUD_CHUNK_SAMPS && guard-- > 0) {
        int ok = 0;
        switch (g_fmt) {
        case AUD_FMT_MP3:        ok = mp3_produce();      break;
        case AUD_FMT_WAV:
        case AUD_FMT_AIFF:       ok = wav_aiff_produce(); break;
        case AUD_FMT_FLAC:       ok = flac_produce();     break;
        case AUD_FMT_OGG_VORBIS: ok = vorbis_produce();   break;
        case AUD_FMT_OPUS:       ok = opus_produce();     break;
        case AUD_FMT_AAC_ADTS:   ok = aac_adts_produce(); break;
        case AUD_FMT_M4A_AAC:    ok = m4a_produce();      break;
        default: ok = 0; break;
        }
        if (!ok) break;
    }

    int av = fifo_avail();
    if (av <= 0) {
        memset(dst_stereo_2304, 0, AUD_CHUNK_SAMPS * sizeof(int16_t));
        return 0;
    }
    int take = (av >= AUD_CHUNK_SAMPS) ? AUD_CHUNK_SAMPS : av;
    memcpy(dst_stereo_2304, g_pcm_fifo + g_fifo_rd, (size_t)take * sizeof(int16_t));
    g_fifo_rd += take;
    if (take < AUD_CHUNK_SAMPS)
        memset(dst_stereo_2304 + take, 0, (size_t)(AUD_CHUNK_SAMPS - take) * sizeof(int16_t));
    if (g_fifo_rd == g_fifo_wr) fifo_reset();

    g_played_fr += (uint64_t)(take / 2);
    if (out_srate) *out_srate = g_out_srate;
    return 1;
}

void audio_codec_seek_delta(int delta_sec)
{
    if (g_fmt == AUD_FMT_NONE || delta_sec == 0) return;
    int64_t df = (int64_t)delta_sec * (int64_t)g_out_srate;
    int64_t nf = (int64_t)g_played_fr + df;
    if (nf < 0) nf = 0;
    fifo_reset();

    if (g_fmt == AUD_FMT_WAV || g_fmt == AUD_FMT_AIFF) {
        if (g_wav_tag == 1 || g_wav_tag == 3) {
            uint32_t bpf = (uint32_t)(g_channels * ((g_wav_bps + 7) / 8));
            uint64_t byte_off = ((uint64_t)nf << (g_decim2 ? 1 : 0)) * bpf;
            if (byte_off > g_wav_data_sz) byte_off = g_wav_data_sz;
            g_wav_data_pos = (uint32_t)byte_off;
            fs_seek_abs(g_wav_data_off + g_wav_data_pos);
            g_played_fr = (uint64_t)nf;
        }
    } else if (g_fmt == AUD_FMT_FLAC && g_flac) {
        drflac_uint64 raw_f = (drflac_uint64)nf << (g_decim2 ? 1 : 0);
        if (raw_f >= g_flac->totalPCMFrameCount && g_flac->totalPCMFrameCount > 0)
            raw_f = g_flac->totalPCMFrameCount - 1;
        if (drflac_seek_to_pcm_frame(g_flac, raw_f))
            g_played_fr = raw_f >> (g_decim2 ? 1 : 0);
    } else if (g_fmt == AUD_FMT_OGG_VORBIS && g_vorbis_open) {
        ogg_int64_t raw_f = (ogg_int64_t)nf << (g_decim2 ? 1 : 0);
        if (ov_pcm_seek(&g_vorbis, raw_f) == 0)
            g_played_fr = (uint64_t)nf;
    } else if (g_fmt == AUD_FMT_MP3 || g_fmt == AUD_FMT_AAC_ADTS) {
        uint32_t bps = (g_bitrate >= 32000u) ? (g_bitrate / 8u) : 16000u;
        int64_t npos = (int64_t)g_file_pos + (int64_t)delta_sec * (int64_t)bps;
        if (npos < (int64_t)g_mp3_data_start) npos = (int64_t)g_mp3_data_start;
        if ((uint64_t)npos > g_file_size) npos = (int64_t)g_file_size;
        fs_seek_abs((uint32_t)npos);
        g_in_left = 0; g_in_ptr = g_inbuf; g_eof = 0;
        g_played_fr = (uint64_t)nf;
    }
}

void audio_codec_get_progress(uint32_t *elapsed_sec, uint32_t *total_sec, int *permille)
{
    if (g_fmt == AUD_FMT_NONE) {
        *elapsed_sec = 0; *total_sec = 0; *permille = 0;
        return;
    }
    uint32_t sr = g_out_srate ? (uint32_t)g_out_srate : 44100u;
    uint32_t el = (uint32_t)(g_played_fr / sr);
    uint32_t tot = 0;
    int pm = 0;

    if (g_total_fr > 0) {
        tot = (uint32_t)(g_total_fr / sr);
        if (tot < el + 1) tot = el + 1;
        pm = (int)((g_played_fr * 1000u) / g_total_fr);
    } else {
        uint32_t bps = (g_bitrate >= 32000u) ? (g_bitrate / 8u) : 16000u;
        tot = g_file_size / bps;
        if (tot < el + 1) tot = el + 1;
        pm = (g_file_size > 0) ? (int)(((uint64_t)g_file_pos * 1000u) / g_file_size) : 0;
    }
    if (pm < 0) pm = 0;
    if (pm > 1000) pm = 1000;
    *elapsed_sec = el;
    *total_sec   = tot;
    *permille    = pm;
}

AudioFormat audio_codec_get_format(void) { return g_fmt; }

const char *audio_codec_format_tag(void)
{
    switch (g_fmt) {
    case AUD_FMT_MP3:        return "MP3";
    case AUD_FMT_WAV:        return "WAV";
    case AUD_FMT_AIFF:       return "AIFF";
    case AUD_FMT_FLAC:       return "FLAC";
    case AUD_FMT_OGG_VORBIS: return "OGG";
    case AUD_FMT_OPUS:       return "OPUS";
    case AUD_FMT_AAC_ADTS:   return "AAC";
    case AUD_FMT_M4A_AAC:    return "M4A";
    default:                 return "";
    }
}
