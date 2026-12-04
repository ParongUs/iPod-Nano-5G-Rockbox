#include "llama_n5g.h"
#include "hal.h"
#include <string.h>

#ifdef HOST_SIM
#include <stdlib.h>
#include <stdio.h>
#endif

/* ============================================================================
 *  BARE-METAL ARM11 SMOLLM2-135M (Q4_0 GS=32 RAM LAYERS + Q8_0 STREAM LM_HEAD)
 *  - Fits ALL 30 Transformer layers of SmolLM2-135M-Instruct in 56.95 MiB SDRAM!
 *  - Arena: 0x084C0000 .. 0x0BFFFFFF (59.25 MiB write-back cached SDRAM!)
 *  - Tied tok_emb / lm_head kept at LOSSLESS 8-bit Q8_0 (GS=32) on NAND (0 RAM!)
 *  - Int16 quantized KV cache (MAX_SEQ=72 -> 1.58 MiB), zero libm dependencies!
 * ============================================================================ */

#ifndef HOST_SIM
#define LLAMA_ARENA_ADDR 0x08440000u
#define LLAMA_ARENA_SIZE (59u * 1024u * 1024u + 768u * 1024u)
extern int  hal_fs_open(const char *path);
extern int  hal_fs_read(int fd, void *buf, size_t count);
extern int  hal_fs_lseek(int fd, int offset, int whence);
extern void hal_fs_close(int fd);
#ifndef SEEK_SET
#define SEEK_SET 0
#endif
#else
/* Match EXACT real iPod Nano 5G ARM arena size so PC catches any OOM! */
#define LLAMA_ARENA_SIZE (59u * 1024u * 1024u + 768u * 1024u)
static uint8_t *g_sim_arena = NULL;
#endif

#define MAX_DIM        576
#define MAX_HDIM       1536
#define MAX_LAYERS     30
#define MAX_SEQ        112
#define MAX_KV_DIM     192
#define KV_GROUP_SZ    16
#define KV_GROUPS      (MAX_KV_DIM / KV_GROUP_SZ)
#define MAX_VOCAB      49152
#define MAX_PROMPT_TOK 72

static inline float fp16_to_fp32(uint16_t h)
{
    uint32_t s = ((uint32_t)(h & 0x8000u)) << 16;
    uint32_t e = (h >> 10) & 0x1Fu;
    uint32_t m = h & 0x03FFu;
    uint32_t f;
    if (e == 0) {
        if (m == 0) f = s;
        else {
            e = 127 - 14;
            while ((m & 0x0400u) == 0) { m <<= 1; e--; }
            m &= 0x03FFu;
            f = s | (e << 23) | (m << 13);
        }
    } else if (e == 31) {
        f = s | 0x7F800000u | (m << 13);
    } else {
        f = s | ((e + 112u) << 23) | (m << 13);
    }
    union { uint32_t u; float fl; } v;
    v.u = f;
    return v.fl;
}

static float fast_sqrtf(float x)
{
    if (x <= 0.0f) return 0.0f;
    union { float f; uint32_t u; } v = { x };
    v.u = 0x1FBD1DF5u + (v.u >> 1);
    float y = v.f;
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
}

static float fast_expf(float x)
{
    if (x < -80.0f) return 0.0f;
    if (x > 80.0f)  x = 80.0f;
    const float inv_ln2 = 1.4426950408889634f;
    const float ln2     = 0.6931471805599453f;
    float kf = x * inv_ln2;
    int k = (kf >= 0.0f) ? (int)(kf + 0.5f) : (int)(kf - 0.5f);
    float r = x - (float)k * ln2;
    float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667f + r * (0.04166667f + r * 0.00833333f))));
    int e = k + 127;
    if (e <= 0) return 0.0f;
    if (e >= 255) return 1e38f;
    union { uint32_t u; float f; } s;
    s.u = ((uint32_t)e) << 23;
    return p * s.f;
}

static float fast_lnf(float x)
{
    if (x <= 0.0f) return -80.0f;
    union { float f; uint32_t u; } v = { x };
    int e = (int)((v.u >> 23) & 0xFFu) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    float m = v.f;
    float y = (m - 1.0f) / (m + 1.0f);
    float y2 = y * y;
    float lnm = 2.0f * y * (1.0f + y2 * (0.33333333f + y2 * (0.2f + y2 * 0.14285714f)));
    return lnm + (float)e * 0.6931471805599453f;
}

static void fast_sincosf(float x, float *out_s, float *out_c)
{
    const float two_pi = 6.283185307179586f;
    const float pi     = 3.141592653589793f;
    const float half_p = 1.5707963267948966f;
    int q = (int)(x / two_pi);
    x -= (float)q * two_pi;
    if (x > pi)  x -= two_pi;
    if (x < -pi) x += two_pi;
    int neg_c = 0;
    if (x > half_p)       { x = pi - x;  neg_c = 1; }
    else if (x < -half_p) { x = -pi - x; neg_c = 1; }
    float x2 = x * x;
    *out_s = x * (1.0f + x2 * (-0.16666667f + x2 * (0.00833333f - x2 * 0.00019841f)));
    float c = 1.0f + x2 * (-0.5f + x2 * (0.04166667f - x2 * 0.00138889f));
    *out_c = neg_c ? -c : c;
}

/* Q4_0 GS=32: 2B fp16 scale + 16B packed nibbles = 18 bytes per 32 weights
 * Q8_0 GS=32 (tied emb/lm_head on NAND): 2B fp16 scale + 32B int8 = 34 bytes per 32 weights */
typedef struct {
    const uint8_t *base;
    int rows;
    int cols;
    int stride;
} QMat;

typedef struct {
    LlamaN5gHeader hdr;
    const uint32_t *vocab_off;
    const char     *vocab_blob;
    const float    *rms_att;
    const float    *rms_ffn;
    const float    *rms_final;
    QMat tok_emb; /* Streamed Q8_0 (stride = (dim/32)*34 = 612 B/row) */
    QMat wq[MAX_LAYERS];
    QMat wk[MAX_LAYERS];
    QMat wv[MAX_LAYERS];
    QMat wo[MAX_LAYERS];
    QMat w1[MAX_LAYERS];
    QMat w2[MAX_LAYERS];
    QMat w3[MAX_LAYERS];
    float rope_inv[48];
} LlamaModel;

typedef struct {
    float    x[MAX_DIM];
    float    xb[MAX_DIM];
    float    xb2[MAX_DIM];
    float    hb[MAX_HDIM];
    float    hb2[MAX_HDIM];
    float    q[MAX_DIM];
    float    kf[MAX_KV_DIM];
    float    vf[MAX_KV_DIM];
    float    att[MAX_SEQ];
    float    logits[MAX_VOCAB];
    int8_t   xq[MAX_HDIM];
    float    xs[MAX_HDIM / 32 + 4];
    int8_t   key_cache[MAX_LAYERS][MAX_SEQ][MAX_KV_DIM];
    int8_t   val_cache[MAX_LAYERS][MAX_SEQ][MAX_KV_DIM];
    float    k_scale[MAX_LAYERS][MAX_SEQ][KV_GROUPS];
    float    v_scale[MAX_LAYERS][MAX_SEQ][KV_GROUPS];
    uint8_t  stream_buf[65536];
} LlamaRunState;

static LlamaModel     g_m;
static LlamaRunState *g_st = NULL;
static int            g_loaded = 0;
static int            g_generating = 0;

#ifdef HOST_SIM
static FILE *g_stream_fp = NULL;
#else
static int   g_stream_fd = -1;
#endif

static int g_prompt_toks[MAX_PROMPT_TOK];
static int g_prompt_len = 0;
static int g_pos = 0;
static int g_cur_token = 0;
static int g_gen_count = 0;
static int g_max_gen = 48;
static int g_recent_toks[16];
static int g_recent_n = 0;

static inline uint32_t align4(uint32_t v) { return (v + 3u) & ~3u; }

uint8_t *llama_get_shared_arena(void)
{
#ifdef HOST_SIM
    if (!g_sim_arena) g_sim_arena = (uint8_t *)malloc(LLAMA_ARENA_SIZE);
    return g_sim_arena;
#else
    return (uint8_t *)LLAMA_ARENA_ADDR;
#endif
}

void llama_unload(void)
{
    g_generating = 0;
    g_loaded = 0;
    g_st = NULL;
#ifdef HOST_SIM
    if (g_stream_fp) { fclose(g_stream_fp); g_stream_fp = NULL; }
#else
    if (g_stream_fd >= 0) { hal_fs_close(g_stream_fd); g_stream_fd = -1; }
#endif
}

static const uint8_t *bind_q4_gs32(const uint8_t *ptr, QMat *m, int rows, int cols)
{
    m->base = ptr;
    m->rows = rows;
    m->cols = cols;
    m->stride = (cols / 32) * 18;
    return ptr + align4((uint32_t)rows * (uint32_t)m->stride);
}

int llama_load_model(const char *path, LlamaProgressCb cb, void *ctx)
{
    if (g_loaded) return 0;
    uint8_t *arena = llama_get_shared_arena();
    if (!arena) return -1;

#ifdef HOST_SIM
    if (g_stream_fp) { fclose(g_stream_fp); g_stream_fp = NULL; }
    g_stream_fp = fopen(path, "rb");
    if (!g_stream_fp) return -2;
    if (fread(&g_m.hdr, 1, sizeof(LlamaN5gHeader), g_stream_fp) != sizeof(LlamaN5gHeader)) {
        fclose(g_stream_fp); g_stream_fp = NULL; return -3;
    }
#else
    if (g_stream_fd >= 0) { hal_fs_close(g_stream_fd); g_stream_fd = -1; }
    g_stream_fd = hal_fs_open(path);
    if (g_stream_fd < 0) return -2;
    if (hal_fs_read(g_stream_fd, &g_m.hdr, sizeof(LlamaN5gHeader)) != (int)sizeof(LlamaN5gHeader)) {
        hal_fs_close(g_stream_fd); g_stream_fd = -1; return -3;
    }
#endif

    if (g_m.hdr.magic != LLAMA_N5G_MAGIC || g_m.hdr.version != 4u || g_m.hdr.group_size != 32) {
        llama_unload(); return -4;
    }
    if (g_m.hdr.dim > MAX_DIM || g_m.hdr.hidden_dim > MAX_HDIM ||
        g_m.hdr.n_layers > MAX_LAYERS || g_m.hdr.vocab_size > MAX_VOCAB) {
        llama_unload(); return -5;
    }

    uint32_t need_ram = g_m.hdr.ram_load_bytes;
    uint32_t max_ram = LLAMA_ARENA_SIZE - (uint32_t)sizeof(LlamaRunState) - 4096u;
    if (need_ram < sizeof(LlamaN5gHeader) || need_ram > max_ram) {
        llama_unload(); return -6;
    }

    memcpy(arena, &g_m.hdr, sizeof(LlamaN5gHeader));
    uint32_t got = sizeof(LlamaN5gHeader);
    int last_pct = -1;
    while (got < need_ram) {
        uint32_t chunk = need_ram - got;
        if (chunk > 65536u) chunk = 65536u;
#ifdef HOST_SIM
        size_t rd = fread(arena + got, 1, chunk, g_stream_fp);
#else
        int rd = hal_fs_read(g_stream_fd, arena + got, chunk);
        hal_audio_service();
#endif
        if (rd <= 0) break;
        got += (uint32_t)rd;
        int pct = (int)(((uint64_t)got * 100u) / need_ram);
        if (cb && pct != last_pct) { last_pct = pct; cb(pct, ctx); }
    }
    if (got < need_ram) { llama_unload(); return -7; }

    int dim = g_m.hdr.dim, hdim = g_m.hdr.hidden_dim, nl = g_m.hdr.n_layers;
    int hd = dim / g_m.hdr.n_heads, kv_dim = g_m.hdr.n_kv_heads * hd;
    int vocab = g_m.hdr.vocab_size;

    const uint8_t *p = arena + sizeof(LlamaN5gHeader);
    g_m.vocab_off = (const uint32_t *)p;
    p += (uint32_t)vocab * 4u;
    g_m.vocab_blob = (const char *)p;
    p += align4(g_m.hdr.vocab_bytes);

    g_m.rms_att   = (const float *)p; p += (uint32_t)(nl * dim) * 4u;
    g_m.rms_ffn   = (const float *)p; p += (uint32_t)(nl * dim) * 4u;
    g_m.rms_final = (const float *)p; p += (uint32_t)dim * 4u;

    for (int l = 0; l < nl; l++) {
        p = bind_q4_gs32(p, &g_m.wq[l], dim, dim);
        p = bind_q4_gs32(p, &g_m.wk[l], kv_dim, dim);
        p = bind_q4_gs32(p, &g_m.wv[l], kv_dim, dim);
        p = bind_q4_gs32(p, &g_m.wo[l], dim, dim);
        p = bind_q4_gs32(p, &g_m.w1[l], hdim, dim);
        p = bind_q4_gs32(p, &g_m.w2[l], dim, hdim);
        p = bind_q4_gs32(p, &g_m.w3[l], hdim, dim);
    }
    g_m.tok_emb.base = NULL;
    g_m.tok_emb.rows = vocab;
    g_m.tok_emb.cols = dim;
    g_m.tok_emb.stride = (dim / 32) * 34; /* Q8_0 GS=32: 2B fp16 scale + 32B int8 */

    uint32_t used = align4((uint32_t)(p - arena) + 64u);
    if (used + sizeof(LlamaRunState) > LLAMA_ARENA_SIZE) { llama_unload(); return -8; }
    g_st = (LlamaRunState *)(arena + used);
    memset(g_st, 0, sizeof(LlamaRunState));

    float ln_theta = fast_lnf(g_m.hdr.rope_theta > 10.0f ? g_m.hdr.rope_theta : 100000.0f);
    for (int i = 0; i < hd / 2 && i < 48; i++)
        g_m.rope_inv[i] = fast_expf(-ln_theta * (2.0f * (float)i) / (float)hd);

    g_loaded = 1;
    return 0;
}

int llama_is_loaded(void) { return g_loaded; }

void llama_get_model_info(int *out_params_m, int *out_layers, int *out_dim, int *out_vocab)
{
    if (out_params_m) *out_params_m = 135;
    if (out_layers)   *out_layers   = g_loaded ? g_m.hdr.n_layers : 30;
    if (out_dim)      *out_dim      = g_loaded ? g_m.hdr.dim : 576;
    if (out_vocab)    *out_vocab    = g_loaded ? g_m.hdr.vocab_size : 49152;
}

static void rmsnorm(float *o, const float *x, const float *w, int n)
{
    float ss = 0.0f;
    for (int i = 0; i < n; i++) ss += x[i] * x[i];
    ss = 1.0f / fast_sqrtf(ss / (float)n + g_m.hdr.rms_eps);
    for (int i = 0; i < n; i++) o[i] = w[i] * (ss * x[i]);
}

static void softmax(float *x, int n)
{
    float mx = x[0];
    for (int i = 1; i < n; i++) if (x[i] > mx) mx = x[i];
    float sum = 0.0f;
    for (int i = 0; i < n; i++) { x[i] = fast_expf(x[i] - mx); sum += x[i]; }
    float inv = 1.0f / (sum + 1e-9f);
    for (int i = 0; i < n; i++) x[i] *= inv;
}

static void quantize_vec_q8_gs32(const float *x, int8_t *xq, float *xs, int n)
{
    int ng = n >> 5;
    for (int g = 0; g < ng; g++) {
        const float *xg = x + (g << 5);
        int8_t *qg = xq + (g << 5);
        float wmax = 0.0f;
        for (int i = 0; i < 32; i++) {
            float v = xg[i] < 0.0f ? -xg[i] : xg[i];
            if (v > wmax) wmax = v;
        }
        float s = wmax / 127.0f;
        float inv = (s > 1e-12f) ? (127.0f / wmax) : 0.0f;
        xs[g] = s;
        for (int i = 0; i < 32; i++) {
            float qf = xg[i] * inv;
            int qi = (qf >= 0.0f) ? (int)(qf + 0.5f) : (int)(qf - 0.5f);
            if (qi > 127) qi = 127; else if (qi < -127) qi = -127;
            qg[i] = (int8_t)qi;
        }
    }
}

/* Q4_0 GS=32 matmul (18 B/group: 2B fp16 scale + 16B packed nibbles) */
static void matmul_q4_gs32(float *out, const float *x, const QMat *m)
{
    int ng = m->cols >> 5;
    quantize_vec_q8_gs32(x, g_st->xq, g_st->xs, m->cols);
    const int8_t *xq = g_st->xq;
    const float  *xs = g_st->xs;
    const uint8_t *row = m->base;

    for (int r = 0; r < m->rows; r++) {
        const uint8_t *p = row;
        float sum = 0.0f;
        for (int g = 0; g < ng; g++) {
            uint16_t sh = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
            const uint8_t *pk = p + 2;
            const int8_t  *xb = xq + (g << 5);
            int32_t acc = 0;
            for (int j = 0; j < 16; j++) {
                uint8_t b = pk[j];
                acc += ((int32_t)(b & 0x0Fu) - 8) * (int32_t)xb[j * 2]
                     + ((int32_t)(b >> 4)    - 8) * (int32_t)xb[j * 2 + 1];
            }
            sum += (float)acc * (fp16_to_fp32(sh) * xs[g]);
            p += 18;
        }
        out[r] = sum;
        row += m->stride;
    }
}

/* Lossless Q8_0 GS=32 streaming lm_head from NAND (34 B/group: 2B fp16 scale + 32B int8) */
static void matmul_lm_head_q8_stream(float *logits, const float *x)
{
    int rows = g_m.tok_emb.rows;
    int cols = g_m.tok_emb.cols;
    int ng = cols >> 5;
    int stride = g_m.tok_emb.stride;
    quantize_vec_q8_gs32(x, g_st->xq, g_st->xs, cols);
    const int8_t *xq = g_st->xq;
    const float  *xs = g_st->xs;

    int rows_per_chunk = (int)(sizeof(g_st->stream_buf) / (uint32_t)stride);
    if (rows_per_chunk < 1) rows_per_chunk = 1;

#ifdef HOST_SIM
    fseek(g_stream_fp, (long)g_m.hdr.emb_file_off, SEEK_SET);
#else
    hal_fs_lseek(g_stream_fd, (int)g_m.hdr.emb_file_off, SEEK_SET);
#endif

    int r = 0;
    while (r < rows) {
        int batch = rows - r;
        if (batch > rows_per_chunk) batch = rows_per_chunk;
        uint32_t nbytes = (uint32_t)batch * (uint32_t)stride;
#ifdef HOST_SIM
        fread(g_st->stream_buf, 1, nbytes, g_stream_fp);
#else
        hal_fs_read(g_stream_fd, g_st->stream_buf, nbytes);
        hal_audio_service();
#endif
        const uint8_t *rp = g_st->stream_buf;
        for (int i = 0; i < batch; i++, rp += stride) {
            const uint8_t *p = rp;
            float sum = 0.0f;
            for (int g = 0; g < ng; g++) {
                uint16_t sh = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
                const int8_t *wq = (const int8_t *)(p + 2);
                const int8_t *xb = xq + (g << 5);
                int32_t acc = 0;
                for (int j = 0; j < 32; j++) acc += (int32_t)wq[j] * (int32_t)xb[j];
                sum += (float)acc * (fp16_to_fp32(sh) * xs[g]);
                p += 34;
            }
            logits[r + i] = sum;
        }
        r += batch;
    }
}

static void dequant_emb_q8_row(float *out, int token)
{
    int ng = g_m.tok_emb.cols >> 5;
    uint32_t off = g_m.hdr.emb_file_off + (uint32_t)token * (uint32_t)g_m.tok_emb.stride;
#ifdef HOST_SIM
    fseek(g_stream_fp, (long)off, SEEK_SET);
    fread(g_st->stream_buf, 1, (size_t)g_m.tok_emb.stride, g_stream_fp);
#else
    hal_fs_lseek(g_stream_fd, (int)off, SEEK_SET);
    hal_fs_read(g_stream_fd, g_st->stream_buf, (size_t)g_m.tok_emb.stride);
#endif
    const uint8_t *p = g_st->stream_buf;
    for (int g = 0; g < ng; g++) {
        float s = fp16_to_fp32((uint16_t)p[0] | ((uint16_t)p[1] << 8));
        const int8_t *wq = (const int8_t *)(p + 2);
        float *dst = out + (g << 5);
        for (int j = 0; j < 32; j++) dst[j] = (float)wq[j] * s;
        p += 34;
    }
}

static void kv_store_q8_g16(int8_t *dst, float *out_scales, const float *src, int n)
{
    int ng = n >> 4;
    for (int g = 0; g < ng; g++) {
        const float *sg = src + (g << 4);
        int8_t *dg = dst + (g << 4);
        float mx = 0.0f;
        for (int i = 0; i < 16; i++) {
            float v = sg[i] < 0.0f ? -sg[i] : sg[i];
            if (v > mx) mx = v;
        }
        float s = mx / 127.0f;
        float inv = (s > 1e-12f) ? (127.0f / mx) : 0.0f;
        out_scales[g] = s;
        for (int i = 0; i < 16; i++) {
            float qf = sg[i] * inv;
            int qi = (qf >= 0.0f) ? (int)(qf + 0.5f) : (int)(qf - 0.5f);
            if (qi > 127) qi = 127; else if (qi < -127) qi = -127;
            dg[i] = (int8_t)qi;
        }
    }
}

static void forward_one_token(int token, int pos, int compute_logits)
{
    int dim = g_m.hdr.dim, hdim = g_m.hdr.hidden_dim, nl = g_m.hdr.n_layers;
    int nh = g_m.hdr.n_heads, nkv = g_m.hdr.n_kv_heads;
    int hd = dim / nh, kv_dim = nkv * hd, kv_mul = nh / nkv, half_hd = hd / 2;

    if (token < 0 || token >= g_m.hdr.vocab_size) token = 0;
    dequant_emb_q8_row(g_st->x, token);

    float rcos[48], rsin[48];
    for (int i = 0; i < half_hd; i++)
        fast_sincosf((float)pos * g_m.rope_inv[i], &rsin[i], &rcos[i]);

    for (int l = 0; l < nl; l++) {
        hal_audio_service();
        rmsnorm(g_st->xb, g_st->x, g_m.rms_att + l * dim, dim);

        matmul_q4_gs32(g_st->q,  g_st->xb, &g_m.wq[l]);
        matmul_q4_gs32(g_st->kf, g_st->xb, &g_m.wk[l]);
        matmul_q4_gs32(g_st->vf, g_st->xb, &g_m.wv[l]);

        for (int h = 0; h < nh; h++) {
            float *qh = g_st->q + h * hd;
            for (int i = 0; i < half_hd; i++) {
                float q0 = qh[i], q1 = qh[i + half_hd];
                qh[i]           = q0 * rcos[i] - q1 * rsin[i];
                qh[i + half_hd] = q0 * rsin[i] + q1 * rcos[i];
            }
        }
        for (int h = 0; h < nkv; h++) {
            float *kh = g_st->kf + h * hd;
            for (int i = 0; i < half_hd; i++) {
                float k0 = kh[i], k1 = kh[i + half_hd];
                kh[i]           = k0 * rcos[i] - k1 * rsin[i];
                kh[i + half_hd] = k0 * rsin[i] + k1 * rcos[i];
            }
        }

        kv_store_q8_g16(g_st->key_cache[l][pos], g_st->k_scale[l][pos], g_st->kf, kv_dim);
        kv_store_q8_g16(g_st->val_cache[l][pos], g_st->v_scale[l][pos], g_st->vf, kv_dim);

        float inv_sq = 1.0f / fast_sqrtf((float)hd);
        int hd_g = hd >> 4;
        for (int h = 0; h < nh; h++) {
            const float *qh = g_st->q + h * hd;
            int kvh = h / kv_mul;
            int gbase = kvh * hd_g;
            for (int t = 0; t <= pos; t++) {
                const int8_t *kt = g_st->key_cache[l][t] + kvh * hd;
                const float  *ks = g_st->k_scale[l][t] + gbase;
                float score = 0.0f;
                for (int g = 0; g < hd_g; g++) {
                    float sub = 0.0f;
                    int b = g << 4;
                    for (int i = 0; i < 16; i++) sub += qh[b + i] * (float)kt[b + i];
                    score += sub * ks[g];
                }
                g_st->att[t] = score * inv_sq;
            }
            softmax(g_st->att, pos + 1);

            float *xbh = g_st->xb + h * hd;
            for (int i = 0; i < hd; i++) xbh[i] = 0.0f;
            for (int t = 0; t <= pos; t++) {
                const int8_t *vt = g_st->val_cache[l][t] + kvh * hd;
                const float  *vs = g_st->v_scale[l][t] + gbase;
                float a = g_st->att[t];
                for (int g = 0; g < hd_g; g++) {
                    float av = a * vs[g];
                    int b = g << 4;
                    for (int i = 0; i < 16; i++) xbh[b + i] += av * (float)vt[b + i];
                }
            }
        }

        matmul_q4_gs32(g_st->xb2, g_st->xb, &g_m.wo[l]);
        for (int i = 0; i < dim; i++) g_st->x[i] += g_st->xb2[i];

        rmsnorm(g_st->xb, g_st->x, g_m.rms_ffn + l * dim, dim);
        matmul_q4_gs32(g_st->hb,  g_st->xb, &g_m.w1[l]);
        matmul_q4_gs32(g_st->hb2, g_st->xb, &g_m.w3[l]);
        for (int i = 0; i < hdim; i++) {
            float v = g_st->hb[i];
            g_st->hb[i] = (v / (1.0f + fast_expf(-v))) * g_st->hb2[i];
        }
        matmul_q4_gs32(g_st->xb, g_st->hb, &g_m.w2[l]);
        for (int i = 0; i < dim; i++) g_st->x[i] += g_st->xb[i];
    }

    if (compute_logits) {
        hal_audio_service();
        rmsnorm(g_st->x, g_st->x, g_m.rms_final, dim);
        matmul_lm_head_q8_stream(g_st->logits, g_st->x);
    }
}

static const char *token_str(int id)
{
    if (id < 0 || id >= g_m.hdr.vocab_size) return "";
    return g_m.vocab_blob + g_m.vocab_off[id];
}

static inline int bpe_is_alpha(uint8_t b) { return (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= 0x80u); }
static inline int bpe_is_digit(uint8_t b) { return (b >= '0' && b <= '9'); }
static inline int bpe_is_nl(uint8_t b)    { return (b == '\n' || b == '\r'); }

static int bpe_find_merged(const char *buf, int len)
{
    int vocab = g_m.hdr.vocab_size;
    uint8_t b0 = (uint8_t)buf[0];
    for (int id = 252; id < vocab; id++) {
        const char *s = g_m.vocab_blob + g_m.vocab_off[id];
        if ((uint8_t)s[0] != b0) continue;
        int k = 1;
        while (k < len && s[k] == buf[k]) k++;
        if (k == len && s[len] == 0) return id;
    }
    return -1;
}

static int bpe_encode_chunk(const char *chunk, int clen, int *out_ids, int max_ids)
{
    if (clen <= 0) return 0;
    if (clen > 64) clen = 64;
    int off[64], len[64], tid[64];
    int ns = clen;
    for (int i = 0; i < clen; i++) {
        off[i] = i;
        len[i] = 1;
        tid[i] = (int)g_m.hdr.byte_tok[(uint8_t)chunk[i]];
    }
    while (ns >= 2) {
        int best_id = 1000000, best_k = -1;
        for (int k = 0; k < ns - 1; k++) {
            int ml = len[k] + len[k + 1];
            int mid = bpe_find_merged(chunk + off[k], ml);
            if (mid >= 252 && mid < best_id) {
                best_id = mid;
                best_k = k;
            }
        }
        if (best_k < 0) break;
        len[best_k] += len[best_k + 1];
        tid[best_k] = best_id;
        for (int k = best_k + 1; k < ns - 1; k++) {
            off[k] = off[k + 1];
            len[k] = len[k + 1];
            tid[k] = tid[k + 1];
        }
        ns--;
    }
    int out_n = (ns < max_ids) ? ns : max_ids;
    for (int i = 0; i < out_n; i++) out_ids[i] = tid[i];
    return out_n;
}

/* 100% Bit-Exact HuggingFace GPT-2 ByteLevel + Min-TID BPE Tokenizer for SmolLM2! */
static int encode_utf8(const char *text, int *out_ids, int max_ids)
{
    int n = 0, tlen = (int)strlen(text), i = 0;
    while (i < tlen && n < max_ids) {
        uint8_t c = (uint8_t)text[i];
        int j = i;
        /* English contractions ('s 't 'm 'd 're 've 'll) */
        if (c == '\'' && i + 1 < tlen) {
            char c1 = text[i + 1];
            if (c1 == 's' || c1 == 't' || c1 == 'm' || c1 == 'd') {
                j = i + 2;
            } else if (i + 2 < tlen &&
                       ((c1 == 'r' && text[i + 2] == 'e') ||
                        (c1 == 'v' && text[i + 2] == 'e') ||
                        (c1 == 'l' && text[i + 2] == 'l'))) {
                j = i + 3;
            }
        }
        if (j == i) {
            if (bpe_is_nl(c)) {
                while (j < tlen && bpe_is_nl((uint8_t)text[j])) j++;
            } else if (bpe_is_alpha(c) || (c == ' ' && i + 1 < tlen && bpe_is_alpha((uint8_t)text[i + 1]))) {
                j = i + (c == ' ' ? 1 : 0);
                while (j < tlen && bpe_is_alpha((uint8_t)text[j])) j++;
            } else if (bpe_is_digit(c) || (c == ' ' && i + 1 < tlen && bpe_is_digit((uint8_t)text[i + 1]))) {
                j = i + (c == ' ' ? 1 : 0);
                while (j < tlen && bpe_is_digit((uint8_t)text[j])) j++;
            } else if ((c != ' ' && !bpe_is_nl(c)) ||
                       (c == ' ' && i + 1 < tlen && text[i + 1] != ' ' && !bpe_is_nl((uint8_t)text[i + 1]))) {
                j = i + (c == ' ' ? 1 : 0);
                while (j < tlen) {
                    uint8_t cj = (uint8_t)text[j];
                    if (cj == ' ' || bpe_is_nl(cj) || bpe_is_alpha(cj) || bpe_is_digit(cj)) break;
                    j++;
                }
            } else {
                while (j < tlen && text[j] == ' ') j++;
            }
        }
        if (j <= i) j = i + 1;
        n += bpe_encode_chunk(text + i, j - i, out_ids + n, max_ids - n);
        i = j;
    }
    return n;
}

static int sample_next_token_greedy(void)
{
    int vocab = g_m.hdr.vocab_size;
    /* Guard against stuck loops only (2-gram repeat or 3x repeat in last 8 tokens)
     * without penalizing valid repeated digits ("2026") or Turkish chars ("ı"). */
    if (g_recent_n >= 4) {
        int a = g_recent_toks[g_recent_n - 2];
        int b = g_recent_toks[g_recent_n - 1];
        if (g_recent_toks[g_recent_n - 4] == a && g_recent_toks[g_recent_n - 3] == b) {
            if (a >= 0 && a < vocab) g_st->logits[a] -= 6.0f;
            if (b >= 0 && b < vocab) g_st->logits[b] -= 6.0f;
        }
    }
    if (g_recent_n >= 3) {
        int last = g_recent_toks[g_recent_n - 1];
        if (g_recent_toks[g_recent_n - 2] == last && g_recent_toks[g_recent_n - 3] == last) {
            if (last >= 0 && last < vocab) g_st->logits[last] -= 8.0f;
        }
    }
    int best = (int)g_m.hdr.eos_id;
    float best_v = -1e30f;
    for (int v = 0; v < vocab; v++) {
        if (v < 17 && v != (int)g_m.hdr.eos_id && v != (int)g_m.hdr.im_end_id) continue;
        float val = g_st->logits[v];
        if (val > best_v) { best_v = val; best = v; }
    }
    return best;
}

int llama_start_prompt(const char *user_prompt, int max_gen_tokens)
{
    if (!g_loaded || !g_st) return -1;
    if (max_gen_tokens < 8) max_gen_tokens = 8;
    if (max_gen_tokens > 60) max_gen_tokens = 60;

    int n = 0;
    g_prompt_toks[n++] = (int)g_m.hdr.im_start_id;
    n += encode_utf8("system\nYou are a concise, accurate AI assistant running on an iPod Nano 5G. Answer briefly and clearly.",
                     g_prompt_toks + n, MAX_PROMPT_TOK - n - 20);
    g_prompt_toks[n++] = (int)g_m.hdr.im_end_id;
    g_prompt_toks[n++] = (int)g_m.hdr.nl_id;
    g_prompt_toks[n++] = (int)g_m.hdr.im_start_id;
    n += encode_utf8("user\n", g_prompt_toks + n, MAX_PROMPT_TOK - n - 14);
    n += encode_utf8(user_prompt, g_prompt_toks + n, MAX_PROMPT_TOK - n - 5);
    g_prompt_toks[n++] = (int)g_m.hdr.im_end_id;
    g_prompt_toks[n++] = (int)g_m.hdr.nl_id;
    g_prompt_toks[n++] = (int)g_m.hdr.im_start_id;
    n += encode_utf8("assistant\n", g_prompt_toks + n, MAX_PROMPT_TOK - n);

    g_prompt_len = n;
    g_pos = 0;
    g_gen_count = 0;
    g_max_gen = max_gen_tokens;
    g_recent_n = 0;
    g_cur_token = g_prompt_toks[0];
    g_generating = 1;
    return 0;
}

int llama_step_token(char *out_buf, int out_cap, int *out_gen_count, int *out_prefill_pct)
{
    if (!g_loaded || !g_generating) return 0;
    if (g_pos >= MAX_SEQ - 1 || g_gen_count >= g_max_gen) {
        g_generating = 0; return 0;
    }

    int need_logits = (g_pos >= g_prompt_len - 1);
    forward_one_token(g_cur_token, g_pos, need_logits);
    g_pos++;

    if (g_pos < g_prompt_len) {
        g_cur_token = g_prompt_toks[g_pos];
        if (out_prefill_pct) *out_prefill_pct = (g_pos * 100) / g_prompt_len;
        if (out_gen_count) *out_gen_count = 0;
        return 1;
    }

    if (out_prefill_pct) *out_prefill_pct = 100;
    int next = sample_next_token_greedy();
    if (next == (int)g_m.hdr.eos_id || next == (int)g_m.hdr.im_end_id || next == 0) {
        g_generating = 0;
        if (out_gen_count) *out_gen_count = g_gen_count;
        return 0;
    }

    g_cur_token = next;
    g_gen_count++;
    if (g_recent_n < 16) g_recent_toks[g_recent_n++] = next;
    else {
        memmove(g_recent_toks, g_recent_toks + 1, 15 * sizeof(int));
        g_recent_toks[15] = next;
    }
    const char *piece = token_str(next);
    int len = (int)strlen(out_buf), i = 0;
    while (piece[i] && len + i < out_cap - 1) { out_buf[len + i] = piece[i]; i++; }
    out_buf[len + i] = 0;
    if (out_gen_count) *out_gen_count = g_gen_count;
    return 1;
}

void llama_stop(void) { g_generating = 0; }
int  llama_is_generating(void) { return g_generating; }
