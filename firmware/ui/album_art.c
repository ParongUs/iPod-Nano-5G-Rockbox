#include "album_art.h"
#include "hal.h"
#include <string.h>

#ifdef HOST_SIM
#include <stdio.h>
#endif

/* ============================================================================
 *  BARE-METAL STREAMING MP3 ID3v2 (APIC / PIC) + FOLDER JPEG & BMP ART DECODER
 *  - Zero malloc, ~10 KiB scratch RAM, decodes ANY resolution Baseline JPEG!
 *  - Calls hal_audio_service() during decode so MP3 playback never stutters!
 *  - Hero cache: 1 x 128x128 RGB565 (32 KiB)
 *  - Cover Flow cache: 5 x 64x64 RGB565 (40 KiB)
 * ============================================================================ */

#ifndef HOST_SIM
extern int  hal_fs_open(const char *path);
extern int  hal_fs_read(int fd, void *buf, size_t count);
extern int  hal_fs_lseek(int fd, int offset, int whence);
extern void hal_fs_close(int fd);
#ifndef SEEK_SET
#define SEEK_SET 0
#endif
#endif

/* ---- Portable file stream wrapper ---- */
typedef struct {
#ifdef HOST_SIM
    FILE    *fp;
#else
    int      fd;
#endif
    uint32_t base_off;
    uint32_t max_len;
    uint32_t pos;       /* byte offset relative to base_off */
    uint8_t  buf[2048];
    int      bi;
    int      bn;
} ArtStream;

static int st_open(ArtStream *s, const char *path)
{
    memset(s, 0, sizeof(*s));
#ifdef HOST_SIM
    s->fp = fopen(path, "rb");
    if (!s->fp) return -1;
#else
    s->fd = hal_fs_open(path);
    if (s->fd < 0) return -1;
#endif
    s->base_off = 0;
    s->max_len  = 0x7FFFFFFFu;
    return 0;
}

static void st_close(ArtStream *s)
{
#ifdef HOST_SIM
    if (s->fp) { fclose(s->fp); s->fp = NULL; }
#else
    if (s->fd >= 0) { hal_fs_close(s->fd); s->fd = -1; }
#endif
}

static void st_seek_abs(ArtStream *s, uint32_t abs_off)
{
#ifdef HOST_SIM
    fseek(s->fp, (long)abs_off, SEEK_SET);
#else
    hal_fs_lseek(s->fd, (int)abs_off, SEEK_SET);
#endif
    s->bi = 0;
    s->bn = 0;
    s->pos = (abs_off >= s->base_off) ? (abs_off - s->base_off) : 0;
}

static int st_read_raw(ArtStream *s, void *dst, int n)
{
    uint8_t *out = (uint8_t *)dst;
    int got = 0;
    while (got < n) {
        if (s->bi >= s->bn) {
            uint32_t rem = (s->pos < s->max_len) ? (s->max_len - s->pos) : 0;
            if (rem == 0) break;
            int want = (rem > sizeof(s->buf)) ? (int)sizeof(s->buf) : (int)rem;
#ifdef HOST_SIM
            int rd = (int)fread(s->buf, 1, (size_t)want, s->fp);
#else
            int rd = hal_fs_read(s->fd, s->buf, (size_t)want);
#endif
            if (rd <= 0) break;
            s->bi = 0;
            s->bn = rd;
        }
        int avail = s->bn - s->bi;
        int take = (n - got < avail) ? (n - got) : avail;
        memcpy(out + got, s->buf + s->bi, (size_t)take);
        s->bi += take;
        s->pos += (uint32_t)take;
        got += take;
    }
    return got;
}

static inline int st_getc(ArtStream *s)
{
    if (s->bi < s->bn) {
        s->pos++;
        return s->buf[s->bi++];
    }
    uint8_t b;
    if (st_read_raw(s, &b, 1) != 1) return -1;
    return (int)b;
}

static uint16_t st_be16(ArtStream *s)
{
    int a = st_getc(s), b = st_getc(s);
    if (a < 0 || b < 0) return 0;
    return (uint16_t)((a << 8) | b);
}

static void st_skip(ArtStream *s, uint32_t n)
{
    if (n == 0) return;
    uint32_t avail = (uint32_t)(s->bn - s->bi);
    if (n <= avail) {
        s->bi += (int)n;
        s->pos += n;
        return;
    }
    uint32_t target = s->base_off + s->pos + n;
    st_seek_abs(s, target);
}

static inline uint16_t pack565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* ============================================================================
 *  COMPACT STREAMING BASELINE JPEG DECODER (SOF0, 4:4:4 / 4:2:2 / 4:2:0 / GRAY)
 * ============================================================================ */
typedef struct {
    uint8_t  bits[17];
    uint8_t  hval[256];
    int32_t  maxcode[18];
    int32_t  delta[17];
    uint8_t  fast_sym[256];
    uint8_t  fast_len[256];
    int      valid;
} JpgHuff;

typedef struct {
    uint8_t  id;
    uint8_t  hs, vs;
    uint8_t  qt;
    uint8_t  td, ta;
    int16_t  dc_pred;
} JpgComp;

typedef struct {
    ArtStream *st;
    uint16_t   width, height;
    uint8_t    ncomp;
    uint8_t    max_hs, max_vs;
    uint16_t   restart_iv;
    uint16_t   qt[4][64];
    JpgHuff    dc_ht[2];
    JpgHuff    ac_ht[2];
    JpgComp    comp[3];
    /* Bitstream reader */
    uint32_t   bitbuf;
    int        bitcnt;
    int        eoi;
    /* MCU working blocks (max 4 Y + 1 Cb + 1 Cr = 6 blocks of 64) */
    int16_t    blk[6][64];
    uint8_t    mcu_y[16][16];
    uint8_t    mcu_cb[16][16];
    uint8_t    mcu_cr[16][16];
} JpgDec;

static JpgDec g_jpg;

static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

static void jpg_build_huff(JpgHuff *h)
{
    memset(h->fast_len, 0, sizeof(h->fast_len));
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        h->delta[l] = k - code;
        for (int j = 0; j < h->bits[l]; j++) {
            if (l <= 8) {
                int shift = 8 - l;
                int base = code << shift;
                int cnt = 1 << shift;
                uint8_t sym = h->hval[k];
                for (int f = 0; f < cnt; f++) {
                    h->fast_sym[base + f] = sym;
                    h->fast_len[base + f] = (uint8_t)l;
                }
            }
            code++;
            k++;
        }
        h->maxcode[l] = code;
        code <<= 1;
    }
    h->maxcode[17] = 0x7FFFFFFF;
    h->valid = 1;
}

static inline void jpg_fill_bits(JpgDec *j)
{
    while (j->bitcnt <= 24) {
        int b = st_getc(j->st);
        if (b < 0) { b = 0; j->eoi = 1; }
        else if (b == 0xFF) {
            int b2 = st_getc(j->st);
            while (b2 == 0xFF) b2 = st_getc(j->st);
            if (b2 == 0x00) {
                /* Byte-stuffed 0xFF data byte */
            } else {
                /* Marker (RST / EOI) encountered inside scan */
                b = 0;
                if (b2 == 0xD9 || b2 < 0) j->eoi = 1;
            }
        }
        j->bitbuf = (j->bitbuf << 8) | (uint32_t)(b & 0xFF);
        j->bitcnt += 8;
    }
}

static inline int jpg_get_bits(JpgDec *j, int n)
{
    if (n == 0) return 0;
    if (j->bitcnt < n) jpg_fill_bits(j);
    j->bitcnt -= n;
    return (int)((j->bitbuf >> j->bitcnt) & ((1u << n) - 1u));
}

static inline int jpg_extend(int v, int n)
{
    if (n <= 0) return 0;
    int vt = 1 << (n - 1);
    return (v < vt) ? (v - (1 << n) + 1) : v;
}

static int jpg_huff_decode(JpgDec *j, const JpgHuff *h)
{
    if (!h->valid) return -1;
    if (j->bitcnt < 16) jpg_fill_bits(j);
    uint32_t peek8 = (j->bitbuf >> (j->bitcnt - 8)) & 0xFFu;
    uint8_t fl = h->fast_len[peek8];
    if (fl) {
        j->bitcnt -= fl;
        return h->fast_sym[peek8];
    }
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        if (j->bitcnt < 1) jpg_fill_bits(j);
        j->bitcnt--;
        code = (code << 1) | (int)((j->bitbuf >> j->bitcnt) & 1u);
        if (code < h->maxcode[l]) {
            int idx = code + h->delta[l];
            if (idx >= 0 && idx < 256) return h->hval[idx];
            return -1;
        }
    }
    return -1;
}

/* Fast integer Loeffler/LLM 8x8 2D IDCT (12-bit fixed point) -> unsigned 8-bit pixels */
#define IDCT_C1 2841 /* 2048 * sqrt(2) * cos(1*pi/16) */
#define IDCT_C2 2676 /* 2048 * sqrt(2) * cos(2*pi/16) */
#define IDCT_C3 2408 /* 2048 * sqrt(2) * cos(3*pi/16) */
#define IDCT_C5 1609 /* 2048 * sqrt(2) * cos(5*pi/16) */
#define IDCT_C6 1108 /* 2048 * sqrt(2) * cos(6*pi/16) */
#define IDCT_C7  565 /* 2048 * sqrt(2) * cos(7*pi/16) */

static void jpg_idct_block(const int16_t *in, uint8_t *out, int stride)
{
    int32_t tmp[64];
    /* Row pass */
    for (int r = 0; r < 8; r++) {
        const int16_t *s = in + r * 8;
        int32_t *d = tmp + r * 8;
        if (s[1]==0 && s[2]==0 && s[3]==0 && s[4]==0 && s[5]==0 && s[6]==0 && s[7]==0) {
            int32_t dc = (int32_t)s[0] << 3;
            d[0]=d[1]=d[2]=d[3]=d[4]=d[5]=d[6]=d[7]=dc;
            continue;
        }
        int32_t x0 = ((int32_t)s[0] << 11) + 128;
        int32_t x1 = (int32_t)s[4] << 11;
        int32_t x2 = s[6], x3 = s[2], x4 = s[1], x5 = s[7], x6 = s[5], x7 = s[3];

        int32_t x8 = IDCT_C7 * (x4 + x5);
        x4 = x8 + (IDCT_C1 - IDCT_C7) * x4;
        x5 = x8 - (IDCT_C1 + IDCT_C7) * x5;
        x8 = IDCT_C3 * (x6 + x7);
        x6 = x8 - (IDCT_C3 - IDCT_C5) * x6;
        x7 = x8 - (IDCT_C3 + IDCT_C5) * x7;

        x8 = x0 + x1; x0 -= x1;
        x1 = IDCT_C6 * (x3 + x2);
        x2 = x1 - (IDCT_C2 + IDCT_C6) * x2;
        x3 = x1 + (IDCT_C2 - IDCT_C6) * x3;
        x1 = x4 + x6; x4 -= x6;
        x6 = x5 + x7; x5 -= x7;

        x7 = x8 + x3; x8 -= x3;
        x3 = x0 + x2; x0 -= x2;
        x2 = (181 * (x4 + x5) + 128) >> 8;
        x4 = (181 * (x4 - x5) + 128) >> 8;

        d[0] = (x7 + x1) >> 8; d[1] = (x3 + x2) >> 8;
        d[2] = (x0 + x4) >> 8; d[3] = (x8 + x6) >> 8;
        d[4] = (x8 - x6) >> 8; d[5] = (x0 - x4) >> 8;
        d[6] = (x3 - x2) >> 8; d[7] = (x7 - x1) >> 8;
    }

    /* Column pass */
    for (int c = 0; c < 8; c++) {
        int32_t *s = tmp + c;
        int32_t x0 = (s[0*8] << 8) + 8192;
        int32_t x1 = s[4*8] << 8;
        int32_t x2 = s[6*8], x3 = s[2*8], x4 = s[1*8], x5 = s[7*8], x6 = s[5*8], x7 = s[3*8];

        int32_t x8 = IDCT_C7 * (x4 + x5) + 4;
        x4 = (x8 + (IDCT_C1 - IDCT_C7) * x4) >> 3;
        x5 = (x8 - (IDCT_C1 + IDCT_C7) * x5) >> 3;
        x8 = IDCT_C3 * (x6 + x7) + 4;
        x6 = (x8 - (IDCT_C3 - IDCT_C5) * x6) >> 3;
        x7 = (x8 - (IDCT_C3 + IDCT_C5) * x7) >> 3;

        x8 = x0 + x1; x0 -= x1;
        x1 = IDCT_C6 * (x3 + x2) + 4;
        x2 = (x1 - (IDCT_C2 + IDCT_C6) * x2) >> 3;
        x3 = (x1 + (IDCT_C2 - IDCT_C6) * x3) >> 3;
        x1 = x4 + x6; x4 -= x6;
        x6 = x5 + x7; x5 -= x7;

        x7 = x8 + x3; x8 -= x3;
        x3 = x0 + x2; x0 -= x2;
        x2 = (181 * (x4 + x5) + 128) >> 8;
        x4 = (181 * (x4 - x5) + 128) >> 8;

        int32_t vals[8] = {
            ((x7 + x1) >> 14) + 128, ((x3 + x2) >> 14) + 128,
            ((x0 + x4) >> 14) + 128, ((x8 + x6) >> 14) + 128,
            ((x8 - x6) >> 14) + 128, ((x0 - x4) >> 14) + 128,
            ((x3 - x2) >> 14) + 128, ((x7 - x1) >> 14) + 128
        };
        for (int r = 0; r < 8; r++) {
            int32_t v = vals[r];
            if (v < 0) v = 0; else if (v > 255) v = 255;
            out[r * stride + c] = (uint8_t)v;
        }
    }
}

static int jpg_decode_block(JpgDec *j, JpgComp *c, int16_t out[64])
{
    memset(out, 0, 64 * sizeof(int16_t));
    const uint16_t *qt = j->qt[c->qt & 3];
    int s = jpg_huff_decode(j, &j->dc_ht[c->td & 1]);
    if (s < 0 || s > 15) return -1;
    int diff = jpg_extend(jpg_get_bits(j, s), s);
    c->dc_pred = (int16_t)(c->dc_pred + diff);
    out[0] = (int16_t)((int32_t)c->dc_pred * (int32_t)qt[0]);

    int k = 1;
    while (k < 64) {
        int rs = jpg_huff_decode(j, &j->ac_ht[c->ta & 1]);
        if (rs < 0) return -1;
        if (rs == 0) break; /* EOB */
        int run = rs >> 4;
        int sz  = rs & 0x0F;
        if (rs == 0xF0) { k += 16; continue; } /* ZRL */
        k += run;
        if (k >= 64) break;
        int v = jpg_extend(jpg_get_bits(j, sz), sz);
        out[ZIGZAG[k]] = (int16_t)((int32_t)v * (int32_t)qt[ZIGZAG[k]]);
        k++;
    }
    return 0;
}

static int decode_jpeg_stream(ArtStream *st, uint16_t *dst, int dst_sz)
{
    JpgDec *j = &g_jpg;
    memset(j, 0, sizeof(*j));
    j->st = st;

    if (st_getc(st) != 0xFF || st_getc(st) != 0xD8) return -1; /* SOI */

    /* Parse JPEG markers until SOS */
    int got_sof = 0;
    for (;;) {
        int c = st_getc(st);
        if (c < 0) return -2;
        if (c != 0xFF) continue;
        while (c == 0xFF) c = st_getc(st);
        if (c < 0 || c == 0xD9) return -2;
        if (c == 0x00 || (c >= 0xD0 && c <= 0xD8) || c == 0x01) continue;

        uint16_t seg_len = st_be16(st);
        if (seg_len < 2) return -3;
        int rem = (int)seg_len - 2;

        if (c == 0xDB) { /* DQT */
            while (rem > 0) {
                int pq = st_getc(st); rem--;
                if (pq < 0) return -3;
                int prec = pq >> 4, tq = pq & 0x0F;
                if (tq > 3) return -3;
                for (int i = 0; i < 64; i++) {
                    uint16_t v = prec ? st_be16(st) : (uint16_t)st_getc(st);
                    rem -= prec ? 2 : 1;
                    j->qt[tq][ZIGZAG[i]] = v;
                }
            }
        } else if (c == 0xC4) { /* DHT */
            while (rem > 0) {
                int tc_th = st_getc(st); rem--;
                if (tc_th < 0) return -3;
                int tc = tc_th >> 4, th = tc_th & 0x0F;
                if (tc > 1 || th > 1) { st_skip(st, (uint32_t)rem); break; }
                JpgHuff *h = (tc == 0) ? &j->dc_ht[th] : &j->ac_ht[th];
                int sum = 0;
                for (int l = 1; l <= 16; l++) {
                    int cnt = st_getc(st); rem--;
                    h->bits[l] = (uint8_t)cnt;
                    sum += cnt;
                }
                if (sum > 256 || sum > rem) return -3;
                st_read_raw(st, h->hval, sum);
                rem -= sum;
                jpg_build_huff(h);
            }
        } else if (c == 0xDD) { /* DRI */
            if (rem >= 2) { j->restart_iv = st_be16(st); rem -= 2; }
            if (rem > 0) st_skip(st, (uint32_t)rem);
        } else if (c == 0xC0 || c == 0xC1) { /* SOF0 / SOF1 Baseline/Extended sequential */
            int prec = st_getc(st);
            j->height = st_be16(st);
            j->width  = st_be16(st);
            j->ncomp  = (uint8_t)st_getc(st);
            rem -= 6;
            if (prec != 8 || j->width == 0 || j->height == 0 ||
                (j->ncomp != 1 && j->ncomp != 3)) return -4;
            j->max_hs = 1; j->max_vs = 1;
            for (int i = 0; i < j->ncomp; i++) {
                j->comp[i].id = (uint8_t)st_getc(st);
                int hv = st_getc(st);
                j->comp[i].hs = (uint8_t)(hv >> 4);
                j->comp[i].vs = (uint8_t)(hv & 0x0F);
                j->comp[i].qt = (uint8_t)st_getc(st);
                rem -= 3;
                if (j->comp[i].hs < 1 || j->comp[i].hs > 2 ||
                    j->comp[i].vs < 1 || j->comp[i].vs > 2) return -4;
                if (j->comp[i].hs > j->max_hs) j->max_hs = j->comp[i].hs;
                if (j->comp[i].vs > j->max_vs) j->max_vs = j->comp[i].vs;
            }
            if (rem > 0) st_skip(st, (uint32_t)rem);
            got_sof = 1;
        } else if (c == 0xC2) {
            /* Progressive JPEG not supported in tiny RAM budget -> clean fallback */
            return -5;
        } else if (c == 0xDA) { /* SOS */
            if (!got_sof) return -4;
            int ns = st_getc(st); rem--;
            if (ns != j->ncomp) return -4;
            for (int i = 0; i < ns; i++) {
                int cs = st_getc(st);
                int td_ta = st_getc(st);
                rem -= 2;
                for (int k = 0; k < j->ncomp; k++) {
                    if (j->comp[k].id == cs) {
                        j->comp[k].td = (uint8_t)(td_ta >> 4);
                        j->comp[k].ta = (uint8_t)(td_ta & 0x0F);
                    }
                }
            }
            if (rem > 0) st_skip(st, (uint32_t)rem);
            break; /* Entropy-coded scan data begins immediately! */
        } else {
            st_skip(st, (uint32_t)rem);
        }
    }

    int mcu_w = j->max_hs * 8;
    int mcu_h = j->max_vs * 8;
    int mcus_x = (j->width  + mcu_w - 1) / mcu_w;
    int mcus_y = (j->height + mcu_h - 1) / mcu_h;

    /* Aspect-preserving center square crop into dst_sz x dst_sz RGB565 */
    int sq = (j->width < j->height) ? j->width : j->height;
    int crop_x0 = (j->width  - sq) / 2;
    int crop_y0 = (j->height - sq) / 2;

    int rst_left = j->restart_iv;
    int mcu_idx = 0;

    for (int my = 0; my < mcus_y; my++) {
        int py0 = my * mcu_h;
        int py1 = py0 + mcu_h;
        /* Compute destination Y rows mapped inside this MCU strip */
        int dy0 = ((py0 - crop_y0) * dst_sz) / sq;
        int dy1 = ((py1 - crop_y0) * dst_sz + sq - 1) / sq;
        if (dy0 < 0) dy0 = 0;
        if (dy1 > dst_sz) dy1 = dst_sz;

        for (int mx = 0; mx < mcus_x; mx++) {
            if ((mcu_idx & 15) == 0) hal_audio_service();
            mcu_idx++;

            /* Decode MCU blocks */
            for (int ci = 0; ci < j->ncomp; ci++) {
                JpgComp *cp = &j->comp[ci];
                for (int vy = 0; vy < cp->vs; vy++) {
                    for (int hx = 0; hx < cp->hs; hx++) {
                        if (jpg_decode_block(j, cp, j->blk[0]) < 0)
                            return -6;
                        if (ci == 0) {
                            jpg_idct_block(j->blk[0], &j->mcu_y[vy * 8][hx * 8], 16);
                        } else if (ci == 1) {
                            jpg_idct_block(j->blk[0], &j->mcu_cb[vy * 8][hx * 8], 16);
                        } else {
                            jpg_idct_block(j->blk[0], &j->mcu_cr[vy * 8][hx * 8], 16);
                        }
                    }
                }
            }

            /* Handle JPEG Restart Interval (DRI) */
            if (j->restart_iv > 0 && --rst_left == 0) {
                rst_left = j->restart_iv;
                j->bitbuf = 0;
                j->bitcnt = 0;
                j->comp[0].dc_pred = j->comp[1].dc_pred = j->comp[2].dc_pred = 0;
                /* Resync past RSTn marker if still in stream */
                if (!j->eoi) {
                    int b = st_getc(st);
                    while (b >= 0 && b != 0xFF) b = st_getc(st);
                    while (b == 0xFF) b = st_getc(st);
                }
            }

            if (dy0 >= dy1) continue;
            int px0 = mx * mcu_w;
            int px1 = px0 + mcu_w;
            int dx0 = ((px0 - crop_x0) * dst_sz) / sq;
            int dx1 = ((px1 - crop_x0) * dst_sz + sq - 1) / sq;
            if (dx0 < 0) dx0 = 0;
            if (dx1 > dst_sz) dx1 = dst_sz;
            if (dx0 >= dx1) continue;

            int cb_shx = (j->ncomp == 3 && j->comp[1].hs < j->max_hs) ? 1 : 0;
            int cb_shy = (j->ncomp == 3 && j->comp[1].vs < j->max_vs) ? 1 : 0;

            for (int dy = dy0; dy < dy1; dy++) {
                int sy = crop_y0 + (dy * sq) / dst_sz;
                int ly = sy - py0;
                if ((unsigned)ly >= (unsigned)mcu_h) continue;
                uint16_t *drow = dst + dy * dst_sz;
                for (int dx = dx0; dx < dx1; dx++) {
                    int sx = crop_x0 + (dx * sq) / dst_sz;
                    int lx = sx - px0;
                    if ((unsigned)lx >= (unsigned)mcu_w) continue;
                    int yv = j->mcu_y[ly][lx];
                    if (j->ncomp == 1) {
                        drow[dx] = pack565(yv, yv, yv);
                    } else {
                        int cb = (int)j->mcu_cb[ly >> cb_shy][lx >> cb_shx] - 128;
                        int cr = (int)j->mcu_cr[ly >> cb_shy][lx >> cb_shx] - 128;
                        int r = yv + ((cr * 359) >> 8);
                        int g = yv - ((cb * 88 + cr * 183) >> 8);
                        int b = yv + ((cb * 454) >> 8);
                        drow[dx] = pack565(r, g, b);
                    }
                }
            }
        }
    }
    return 0;
}

/* ============================================================================
 *  UNCOMPRESSED 24/32-BIT BMP DECODER (STREAMED TO dst_sz x dst_sz RGB565)
 * ============================================================================ */
static uint8_t g_bmp_line[3072];

static int decode_bmp_stream(ArtStream *st, uint16_t *dst, int dst_sz)
{
    uint8_t hdr[54];
    if (st_read_raw(st, hdr, 54) != 54 || hdr[0] != 'B' || hdr[1] != 'M') return -1;
    uint32_t data_off = (uint32_t)hdr[10] | ((uint32_t)hdr[11] << 8) |
                        ((uint32_t)hdr[12] << 16) | ((uint32_t)hdr[13] << 24);
    int32_t bw = (int32_t)((uint32_t)hdr[18] | ((uint32_t)hdr[19] << 8) |
                           ((uint32_t)hdr[20] << 16) | ((uint32_t)hdr[21] << 24));
    int32_t bh = (int32_t)((uint32_t)hdr[22] | ((uint32_t)hdr[23] << 8) |
                           ((uint32_t)hdr[24] << 16) | ((uint32_t)hdr[25] << 24));
    uint16_t bpp = (uint16_t)hdr[28] | ((uint16_t)hdr[29] << 8);
    uint32_t comp = (uint32_t)hdr[30] | ((uint32_t)hdr[31] << 8) |
                    ((uint32_t)hdr[32] << 16) | ((uint32_t)hdr[33] << 24);
    int top_down = 0;
    if (bh < 0) { bh = -bh; top_down = 1; }
    if (bw <= 0 || bh <= 0 || bw > 768 || (bpp != 24 && bpp != 32) || comp != 0) return -2;
    int bpp_b = bpp / 8;
    int stride = (bw * bpp_b + 3) & ~3;
    if (stride > (int)sizeof(g_bmp_line)) return -2;

    int sq = (bw < bh) ? bw : bh;
    int ox = (bw - sq) / 2, oy = (bh - sq) / 2;
    int last_row = -1;
    for (int dy = 0; dy < dst_sz; dy++) {
        if ((dy & 7) == 0) hal_audio_service();
        int sy = oy + (dy * sq) / dst_sz;
        int frow = top_down ? sy : (bh - 1 - sy);
        if (frow != last_row) {
            st_seek_abs(st, st->base_off + data_off + (uint32_t)frow * (uint32_t)stride);
            if (st_read_raw(st, g_bmp_line, stride) != stride) return -3;
            last_row = frow;
        }
        uint16_t *out = dst + dy * dst_sz;
        for (int dx = 0; dx < dst_sz; dx++) {
            int sx = ox + (dx * sq) / dst_sz;
            const uint8_t *px = &g_bmp_line[sx * bpp_b];
            out[dx] = pack565(px[2], px[1], px[0]);
        }
    }
    return 0;
}

/* ============================================================================
 *  ID3v2.2 (PIC) / ID3v2.3 & ID3v2.4 (APIC) PARSER
 * ============================================================================ */
static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint32_t rd_ss32(const uint8_t *p)
{
    return (((uint32_t)(p[0] & 0x7Fu)) << 21) | (((uint32_t)(p[1] & 0x7Fu)) << 14) |
           (((uint32_t)(p[2] & 0x7Fu)) << 7)  |  ((uint32_t)(p[3] & 0x7Fu));
}

static int decode_id3v2_apic(ArtStream *st, uint16_t *dst, int dst_sz)
{
    uint8_t hdr[10];
    if (st_read_raw(st, hdr, 10) != 10) return -1;
    if (hdr[0] != 'I' || hdr[1] != 'D' || hdr[2] != '3') return -1;
    uint8_t ver = hdr[3];
    if (ver < 2 || ver > 4) return -1;
    uint32_t tag_sz = rd_ss32(hdr + 6);
    uint32_t tag_end = 10u + tag_sz;
    uint32_t pos = 10u;

    /* Skip optional extended header in v2.3 / v2.4 */
    if ((hdr[5] & 0x40u) && ver >= 3) {
        uint8_t eh[4];
        if (st_read_raw(st, eh, 4) != 4) return -1;
        uint32_t esz = (ver == 4) ? rd_ss32(eh) : (rd_be32(eh) + 4u);
        if (esz > 4u) { pos += esz; st_seek_abs(st, pos); }
    }

    int guard = 0;
    while (pos + (ver == 2 ? 6u : 10u) < tag_end && guard++ < 64) {
        hal_audio_service();
        st_seek_abs(st, pos);
        uint8_t fh[10];
        int fh_len = (ver == 2) ? 6 : 10;
        if (st_read_raw(st, fh, fh_len) != fh_len) break;
        if (fh[0] == 0) break; /* ID3 padding reached */

        uint32_t fsz = 0;
        int is_pic = 0;
        if (ver == 2) {
            fsz = ((uint32_t)fh[3] << 16) | ((uint32_t)fh[4] << 8) | fh[5];
            is_pic = (fh[0] == 'P' && fh[1] == 'I' && fh[2] == 'C');
        } else {
            fsz = (ver == 4) ? rd_ss32(fh + 4) : rd_be32(fh + 4);
            /* Some v2.4 taggers mistakenly write non-syncsafe sizes; sanity check */
            if (ver == 4 && (pos + 10u + fsz > tag_end) && (fh[4] | fh[5] | fh[6] | fh[7]) & 0x80u)
                fsz = rd_be32(fh + 4);
            is_pic = (fh[0] == 'A' && fh[1] == 'P' && fh[2] == 'I' && fh[3] == 'C');
        }
        if (fsz == 0 || pos + (uint32_t)fh_len + fsz > tag_end + 16u) break;

        if (is_pic && fsz > 16u) {
            uint32_t fstart = pos + (uint32_t)fh_len;
            uint32_t fend = fstart + fsz;
            int enc = st_getc(st);
            if (ver == 2) {
                /* 3-byte image format ("JPG", "PNG", "BMP") */
                st_skip(st, 3);
            } else {
                /* NUL-terminated MIME string */
                for (int k = 0; k < 48; k++) { int b = st_getc(st); if (b <= 0) break; }
            }
            (void)st_getc(st); /* Picture type */
            /* NUL-terminated description (UTF-16 uses 0x00 0x00 terminator) */
            if (enc == 1 || enc == 2) {
                for (int k = 0; k < 128; k++) {
                    int b0 = st_getc(st), b1 = st_getc(st);
                    if (b0 < 0 || b1 < 0 || (b0 == 0 && b1 == 0)) break;
                }
            } else {
                for (int k = 0; k < 256; k++) { int b = st_getc(st); if (b <= 0) break; }
            }

            /* Scan up to 16 bytes for exact JPEG (FF D8) or BMP (42 4D) signature */
            uint32_t img_off = st->base_off + st->pos;
            uint8_t sig[16];
            int sr = st_read_raw(st, sig, 16);
            int found = -1, is_bmp = 0;
            for (int k = 0; k + 1 < sr; k++) {
                if (sig[k] == 0xFF && sig[k + 1] == 0xD8) { found = k; is_bmp = 0; break; }
                if (sig[k] == 'B'  && sig[k + 1] == 'M')  { found = k; is_bmp = 1; break; }
            }
            if (found >= 0) {
                st->base_off = img_off + (uint32_t)found;
                st->max_len  = (fend > st->base_off) ? (fend - st->base_off) : fsz;
                st_seek_abs(st, st->base_off);
                int rc = is_bmp ? decode_bmp_stream(st, dst, dst_sz)
                                : decode_jpeg_stream(st, dst, dst_sz);
                if (rc == 0) return 0;
            }
        }
        pos += (uint32_t)fh_len + fsz;
    }
    return -1;
}

static int decode_image_or_mp3(const char *path, uint16_t *dst, int dst_sz)
{
    ArtStream st;
    if (st_open(&st, path) < 0) return -1;

    uint8_t magic[4] = {0};
    int rd = st_read_raw(&st, magic, 4);
    st_seek_abs(&st, 0);
    int rc = -1;
    if (rd >= 3 && magic[0] == 'I' && magic[1] == 'D' && magic[2] == '3') {
        rc = decode_id3v2_apic(&st, dst, dst_sz);
    } else if (rd >= 2 && magic[0] == 0xFF && magic[1] == 0xD8) {
        rc = decode_jpeg_stream(&st, dst, dst_sz);
    } else if (rd >= 2 && magic[0] == 'B' && magic[1] == 'M') {
        rc = decode_bmp_stream(&st, dst, dst_sz);
    }
    st_close(&st);
    return rc;
}

static int load_cover_for_track(const char *mp3_path, uint16_t *dst, int dst_sz)
{
    if (!mp3_path || !mp3_path[0]) return -1;
    /* 1. Try embedded ID3v2 APIC / PIC artwork inside the MP3 itself! */
    if (decode_image_or_mp3(mp3_path, dst, dst_sz) == 0)
        return 0;

    /* 2. Try standard folder cover files in the same directory as the MP3 */
    const char *sl = strrchr(mp3_path, '/');
    if (sl) {
        int dlen = (int)(sl - mp3_path) + 1;
        static const char *NAMES[] = {
            "cover.jpg", "folder.jpg", "front.jpg", "album.jpg",
            "cover.bmp", "folder.bmp"
        };
        char buf[192];
        if (dlen < 160) {
            memcpy(buf, mp3_path, (size_t)dlen);
            for (int i = 0; i < (int)(sizeof(NAMES) / sizeof(NAMES[0])); i++) {
                strcpy(buf + dlen, NAMES[i]);
                if (decode_image_or_mp3(buf, dst, dst_sz) == 0)
                    return 0;
            }
        }
    }
    return -1;
}

/* ============================================================================
 *  COMPACT ZERO-MALLOC LRU COVER CACHES (Hero 128x128 + Cover Flow 5x 64x64)
 * ============================================================================ */
static uint16_t g_hero_pix[ART_HERO_SZ * ART_HERO_SZ];
static int      g_hero_track = -2;
static int      g_hero_valid = 0;

#define CF_SLOTS 5
static uint16_t g_cf_pix[CF_SLOTS][ART_CF_SZ * ART_CF_SZ];
static int      g_cf_track[CF_SLOTS] = { -2, -2, -2, -2, -2 };
static int      g_cf_valid[CF_SLOTS] = { 0, 0, 0, 0, 0 };
static uint32_t g_cf_stamp[CF_SLOTS] = { 0, 0, 0, 0, 0 };
static uint32_t g_cf_clock = 1;

void album_art_invalidate_all(void)
{
    g_hero_track = -2;
    g_hero_valid = 0;
    for (int i = 0; i < CF_SLOTS; i++) {
        g_cf_track[i] = -2;
        g_cf_valid[i] = 0;
        g_cf_stamp[i] = 0;
    }
}

const uint16_t *album_art_get_hero(int track_idx, const char *mp3_path)
{
    if (track_idx < 0 || !mp3_path) return NULL;
    if (g_hero_track == track_idx)
        return g_hero_valid ? g_hero_pix : NULL;
    g_hero_track = track_idx;
    g_hero_valid = (load_cover_for_track(mp3_path, g_hero_pix, ART_HERO_SZ) == 0);
    return g_hero_valid ? g_hero_pix : NULL;
}

const uint16_t *album_art_get_cf(int track_idx, const char *mp3_path)
{
    if (track_idx < 0 || !mp3_path) return NULL;
    for (int i = 0; i < CF_SLOTS; i++) {
        if (g_cf_track[i] == track_idx) {
            g_cf_stamp[i] = ++g_cf_clock;
            return g_cf_valid[i] ? g_cf_pix[i] : NULL;
        }
    }
    /* Evict least-recently-used slot */
    int victim = 0;
    for (int i = 1; i < CF_SLOTS; i++) {
        if (g_cf_stamp[i] < g_cf_stamp[victim]) victim = i;
    }
    g_cf_track[victim] = track_idx;
    g_cf_stamp[victim] = ++g_cf_clock;
    /* Fast path: if hero cache already has this exact track, downsample 128->64 in RAM! */
    if (g_hero_track == track_idx && g_hero_valid) {
        for (int y = 0; y < ART_CF_SZ; y++)
            for (int x = 0; x < ART_CF_SZ; x++)
                g_cf_pix[victim][y * ART_CF_SZ + x] = g_hero_pix[(y * 2) * ART_HERO_SZ + (x * 2)];
        g_cf_valid[victim] = 1;
        return g_cf_pix[victim];
    }
    g_cf_valid[victim] = (load_cover_for_track(mp3_path, g_cf_pix[victim], ART_CF_SZ) == 0);
    return g_cf_valid[victim] ? g_cf_pix[victim] : NULL;
}

#ifdef HOST_SIM
int album_art_decode_file_to_buf(const char *mp3_or_img_path, uint16_t *dst, int dst_sz)
{
    return decode_image_or_mp3(mp3_or_img_path, dst, dst_sz);
}
#endif
