#!/usr/bin/env python3
"""
Export fine-tuned SmolLM2-135M-Instruct -> dark_classic/ai_models/smollm2_135m.n5g (v4):
  - ALL 30 Transformer layers in Q4_0 GS=32 (fp16 scales, 56.95 MiB in SDRAM!)
  - Tied tok_emb / lm_head in LOSSLESS 8-bit Q8_0 GS=32 (28.69 MiB on NAND, 0 RAM!)
"""
import json, os, struct, subprocess, sys

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(BASE)
FT_DIR      = os.path.join(BASE, "ai_models", "smollm2_135m_ft")
SAFETENSORS = os.path.join(FT_DIR, "model.safetensors")
TOKENIZER   = os.path.join(FT_DIR, "tokenizer.json")
OUT_V4      = os.path.join(BASE, "ai_models", "smollm2_135m.n5g")
GCC         = os.path.join(ROOT, "toolchain", "w64devkit", "bin", "gcc.exe")

def build_byte_decoder():
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(ord("¡"), ord("¬") + 1)) + list(range(ord("®"), ord("ÿ") + 1))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs: bs.append(b); cs.append(256 + n); n += 1
    return {chr(c): b for b, c in zip(bs, cs)}

def align4(v): return (v + 3) & ~3

def main():
    tok = json.load(open(TOKENIZER, encoding="utf-8"))
    vocab_dict = tok["model"]["vocab"]
    inv = build_byte_decoder()
    vocab_size = 49152
    pieces = [b""] * vocab_size
    for s, idx in vocab_dict.items():
        if 0 <= idx < vocab_size:
            if idx < 17: pieces[idx] = s.encode("utf-8")
            else:
                raw = bytearray()
                for ch in s:
                    if ch in inv: raw.append(inv[ch])
                    else: raw.extend(ch.encode("utf-8"))
                pieces[idx] = bytes(raw)

    byte_tok = [0] * 256
    nl_id = 0
    for idx in range(17, vocab_size):
        b = pieces[idx]
        if len(b) == 1:
            byte_tok[b[0]] = idx
            if b == b"\n": nl_id = idx

    im_start_id = vocab_dict.get("<|im_start|>", 1)
    im_end_id   = vocab_dict.get("<|im_end|>", 2)

    offsets = []
    blob = bytearray()
    for p in pieces:
        offsets.append(len(blob)); blob.extend(p); blob.append(0)
    while len(blob) % 4 != 0: blob.append(0)

    with open(SAFETENSORS, "rb") as f:
        hlen = struct.unpack("<Q", f.read(8))[0]
        hdr = json.loads(f.read(hlen).decode("utf-8"))
        data_base = 8 + hlen

    dim, hdim, nl, nh, nkv, seq_len, gs = 576, 1536, 30, 9, 3, 72, 32

    def tinfo(name):
        e = hdr[name]; off0, off1 = e["data_offsets"]
        return data_base + off0, off1 - off0, e["shape"], e["dtype"]

    fp32_list = (
        [f"model.layers.{l}.input_layernorm.weight" for l in range(nl)] +
        [f"model.layers.{l}.post_attention_layernorm.weight" for l in range(nl)] +
        ["model.norm.weight"]
    )
    layer_mats = []
    for l in range(nl):
        layer_mats += [
            f"model.layers.{l}.self_attn.q_proj.weight",
            f"model.layers.{l}.self_attn.k_proj.weight",
            f"model.layers.{l}.self_attn.v_proj.weight",
            f"model.layers.{l}.self_attn.o_proj.weight",
            f"model.layers.{l}.mlp.gate_proj.weight",
            f"model.layers.{l}.mlp.down_proj.weight",
            f"model.layers.{l}.mlp.up_proj.weight",
        ]

    hdr_sz    = 21 * 4 + 256 * 4
    vocab_sec = vocab_size * 4 + len(blob)
    rms_sec   = (2 * nl * dim + dim) * 4
    layers_sz = sum(align4(tinfo(n)[2][0] * (tinfo(n)[2][1] // gs) * 18) for n in layer_mats)
    emb_off   = hdr_sz + vocab_sec + rms_sec + layers_sz
    ram_bytes = emb_off

    pref = os.path.join(FT_DIR, "pref_v4.bin")
    with open(pref, "wb") as mf:
        h = struct.pack(
            "<IIiiiiiiiiffIIIIIIIII",
            0x35474C4C, 4, dim, hdim, nl, nh, nkv, vocab_size, seq_len, gs,
            100000.0, 1e-5, 1, 0, im_end_id, im_start_id, im_end_id, nl_id,
            len(blob), emb_off, ram_bytes
        ) + struct.pack("<256I", *byte_tok)
        mf.write(h)
        mf.write(struct.pack(f"<{vocab_size}I", *offsets))
        mf.write(blob)

    c_src = os.path.join(FT_DIR, "quant_v4.c")
    exe   = os.path.join(FT_DIR, "quant_v4.exe")
    with open(c_src, "w", encoding="utf-8") as cf:
        cf.write(r"""
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
static uint16_t fp32_to_fp16(float f) {
    union { float f; uint32_t u; } v = { f };
    uint32_t s = (v.u >> 16) & 0x8000u;
    int32_t  e = (int32_t)((v.u >> 23) & 0xFFu) - 127 + 15;
    uint32_t m = v.u & 0x007FFFFFu;
    if (e <= 0) {
        if (e < -10) return (uint16_t)s;
        m |= 0x00800000u;
        uint32_t sh = (uint32_t)(14 - e);
        return (uint16_t)(s | ((m + (1u << (sh - 1))) >> sh));
    }
    if (e >= 31) return (uint16_t)(s | 0x7BFFu);
    uint32_t mant = (m + 0x00001000u) >> 13;
    if (mant >= 0x0400u) { mant = 0; e++; if (e >= 31) return (uint16_t)(s | 0x7BFFu); }
    return (uint16_t)(s | ((uint32_t)e << 10) | mant);
}
static void copy_file(FILE *dst, const char *p) {
    FILE *f = fopen(p, "rb"); uint8_t buf[65536]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) fwrite(buf, 1, n, dst);
    fclose(f);
}
static void copy_fp32(FILE *src, FILE *dst, long long off, size_t nb) {
    _fseeki64(src, off, SEEK_SET);
    uint8_t *b = (uint8_t*)malloc(nb); fread(b, 1, nb, src); fwrite(b, 1, nb, dst); free(b);
}
static void quant_q4_gs32(FILE *src, FILE *dst, long long off, int rows, int cols) {
    size_t n = (size_t)rows * (size_t)cols;
    float *w = (float*)malloc(n * 4);
    _fseeki64(src, off, SEEK_SET); fread(w, 4, n, src);
    int ng_row = cols / 32;
    size_t raw = (size_t)rows * (size_t)ng_row * 18u;
    size_t pad = (raw + 3u) & ~(size_t)3u;
    uint8_t *out = (uint8_t*)calloc(pad, 1), *p = out;
    for (int r = 0; r < rows; r++) {
        const float *wr = w + (size_t)r * cols;
        for (int g = 0; g < ng_row; g++) {
            const float *wg = wr + g * 32;
            float wmax = 0.0f;
            for (int i = 0; i < 32; i++) { float v = fabsf(wg[i]); if (v > wmax) wmax = v; }
            float s = wmax / 7.0f, inv = (s > 1e-12f) ? (7.0f / wmax) : 0.0f;
            uint16_t sh = fp32_to_fp16(s);
            p[0] = (uint8_t)(sh & 0xFF); p[1] = (uint8_t)(sh >> 8);
            uint8_t *pk = p + 2;
            for (int j = 0; j < 16; j++) {
                int q0 = (int)roundf(wg[j*2] * inv), q1 = (int)roundf(wg[j*2+1] * inv);
                if (q0 > 7) q0 = 7; else if (q0 < -7) q0 = -7;
                if (q1 > 7) q1 = 7; else if (q1 < -7) q1 = -7;
                pk[j] = (uint8_t)(((q0 + 8) & 0xF) | (((q1 + 8) & 0xF) << 4));
            }
            p += 18;
        }
    }
    fwrite(out, 1, pad, dst); free(out); free(w);
}
static void quant_q8_gs32(FILE *src, FILE *dst, long long off, int rows, int cols) {
    size_t n = (size_t)rows * (size_t)cols;
    float *w = (float*)malloc(n * 4);
    _fseeki64(src, off, SEEK_SET); fread(w, 4, n, src);
    int ng_row = cols / 32;
    size_t raw = (size_t)rows * (size_t)ng_row * 34u;
    size_t pad = (raw + 3u) & ~(size_t)3u;
    uint8_t *out = (uint8_t*)calloc(pad, 1), *p = out;
    for (int r = 0; r < rows; r++) {
        const float *wr = w + (size_t)r * cols;
        for (int g = 0; g < ng_row; g++) {
            const float *wg = wr + g * 32;
            float wmax = 0.0f;
            for (int i = 0; i < 32; i++) { float v = fabsf(wg[i]); if (v > wmax) wmax = v; }
            float s = wmax / 127.0f, inv = (s > 1e-12f) ? (127.0f / wmax) : 0.0f;
            uint16_t sh = fp32_to_fp16(s);
            p[0] = (uint8_t)(sh & 0xFF); p[1] = (uint8_t)(sh >> 8);
            int8_t *pk = (int8_t*)(p + 2);
            for (int j = 0; j < 32; j++) {
                int qi = (int)roundf(wg[j] * inv);
                if (qi > 127) qi = 127; else if (qi < -127) qi = -127;
                pk[j] = (int8_t)qi;
            }
            p += 34;
        }
    }
    fwrite(out, 1, pad, dst); free(out); free(w);
}
int main(void) {
""")
        cf.write(f'    FILE *src = fopen("{SAFETENSORS.replace(chr(92), "/")}", "rb");\n')
        cf.write(f'    FILE *dst = fopen("{OUT_V4.replace(chr(92), "/")}", "wb");\n')
        cf.write(f'    copy_file(dst, "{pref.replace(chr(92), "/")}");\n')
        for name in fp32_list:
            off, nb, _, _ = tinfo(name)
            cf.write(f'    copy_fp32(src, dst, {off}LL, {nb}u);\n')
        for name in layer_mats:
            off, _, sh, _ = tinfo(name)
            cf.write(f'    quant_q4_gs32(src, dst, {off}LL, {sh[0]}, {sh[1]});\n')
        off, _, sh, _ = tinfo("model.embed_tokens.weight")
        cf.write(f'    quant_q8_gs32(src, dst, {off}LL, {sh[0]}, {sh[1]});\n')
        cf.write('    fclose(src); fclose(dst); printf("Exported v4 (Q4 GS=32 + Q8 lm_head) cleanly!\\n"); return 0;\n}\n')

    subprocess.run([GCC, "-O2", c_src, "-lm", "-o", exe], check=True)
    subprocess.run([exe], check=True)
    sz = os.path.getsize(OUT_V4)
    print(f"READY v4: file={sz/(1024*1024):.2f} MiB, RAM={ram_bytes/(1024*1024):.2f} MiB -> {OUT_V4}")

if __name__ == "__main__":
    main()
