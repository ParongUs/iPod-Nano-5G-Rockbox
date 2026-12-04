#ifndef CLASSIC_LLAMA_N5G_H
#define CLASSIC_LLAMA_N5G_H

#include <stdint.h>

#define LLAMA_N5G_MAGIC 0x35474C4Cu /* "LLG5" */

/* Version 2 = Q3_0 (GS=64, fp16 scale, 100% RAM-resident, 52.1 MiB for SmolLM2-135M!)
 * Version 3 = Q4_0 Hybrid (GS=64, fp16 scale, all 30 layers in RAM + streaming tied lm_head!) */
typedef struct {
    uint32_t magic;
    uint32_t version;
    int32_t  dim;
    int32_t  hidden_dim;
    int32_t  n_layers;
    int32_t  n_heads;
    int32_t  n_kv_heads;
    int32_t  vocab_size;
    int32_t  seq_len;
    int32_t  group_size;
    float    rope_theta;
    float    rms_eps;
    uint32_t tied_emb;
    uint32_t bos_id;
    uint32_t eos_id;
    uint32_t im_start_id;
    uint32_t im_end_id;
    uint32_t nl_id;
    uint32_t vocab_bytes;
    uint32_t emb_file_off;   /* byte offset of tok_emb/lm_head in file (for v3 streaming) */
    uint32_t ram_load_bytes; /* bytes to load into SDRAM arena (full file for v2, layers only for v3) */
    uint32_t byte_tok[256];
} LlamaN5gHeader;

typedef void (*LlamaProgressCb)(int pct, void *ctx);

/* Shared SDRAM arena access (used by Game Boy ROM when AI is unloaded) */
uint8_t *llama_get_shared_arena(void);
void     llama_unload(void);

int  llama_load_model(const char *path, LlamaProgressCb cb, void *ctx);
int  llama_is_loaded(void);
void llama_get_model_info(int *out_params_m, int *out_layers, int *out_dim, int *out_vocab);

int  llama_start_prompt(const char *user_prompt, int max_gen_tokens);
int  llama_step_token(char *out_buf, int out_cap, int *out_gen_count, int *out_prefill_pct);
void llama_stop(void);
int  llama_is_generating(void);

#endif
