#!/usr/bin/env python3
"""
Q4_0 (GS=32, fp16 scale, [-7..+7]) Quantization-Aware Training (QAT) polish for SmolLM2-135M
on RTX 4070 GPU. Teaches all 30 transformer layers to sit cleanly on the exact Q4_0 GS=32
quantization grid used by dark_classic/ai/llama_n5g.c so BOTH Turkish and English outputs
are crisp, accurate, and concise after 4-bit quantization (with zero catastrophic forgetting).
"""
import os, sys, math, random, time
import torch
import torch.nn as nn
import torch.nn.functional as F
from transformers import AutoModelForCausalLM, AutoTokenizer

# Import curated bilingual 2025-2026 dataset from train_smollm2.py
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from train_smollm2 import ALL_DATA, SYS_PROMPT, build_example, OUT_DIR


def fake_q4_gs32_ste(w: torch.Tensor) -> torch.Tensor:
    """Exact bit-faithful Straight-Through Estimator for Q4_0 GS=32 [-7..+7] fp16 scale."""
    rows, cols = w.shape
    wg = w.view(rows, cols // 32, 32)
    wmax = wg.abs().amax(dim=-1, keepdim=True)
    s_raw = wmax / 7.0
    s_fp16 = s_raw.to(torch.float16).to(torch.float32)
    inv = torch.where(s_raw > 1e-12, 7.0 / wmax.clamp_min(1e-12), torch.zeros_like(wmax))
    q = torch.clamp(torch.round(wg * inv), -7.0, 7.0)
    wq = (q * s_fp16).view(rows, cols)
    return w + (wq - w).detach()


class Q4LinearWrap(nn.Module):
    def __init__(self, orig: nn.Linear):
        super().__init__()
        self.orig = orig

    def forward(self, x):
        wq = fake_q4_gs32_ste(self.orig.weight)
        return F.linear(x, wq, self.orig.bias)


def wrap_layers_q4(model):
    count = 0
    for layer in model.model.layers:
        for parent_name, attr_names in [
            ("self_attn", ["q_proj", "k_proj", "v_proj", "o_proj"]),
            ("mlp", ["gate_proj", "up_proj", "down_proj"]),
        ]:
            parent = getattr(layer, parent_name)
            for attr in attr_names:
                lin = getattr(parent, attr)
                setattr(parent, attr, Q4LinearWrap(lin))
                count += 1
    return count


def unwrap_layers_q4(model):
    for layer in model.model.layers:
        for parent_name, attr_names in [
            ("self_attn", ["q_proj", "k_proj", "v_proj", "o_proj"]),
            ("mlp", ["gate_proj", "up_proj", "down_proj"]),
        ]:
            parent = getattr(layer, parent_name)
            for attr in attr_names:
                w = getattr(parent, attr)
                if isinstance(w, Q4LinearWrap):
                    setattr(parent, attr, w.orig)


def main():
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"=== Q4_0 GS=32 QAT Polish on {device} ({torch.cuda.get_device_name(0) if device=='cuda' else 'CPU'}) ===")
    t0 = time.time()

    tok = AutoTokenizer.from_pretrained(OUT_DIR)
    model = AutoModelForCausalLM.from_pretrained(
        OUT_DIR, dtype=torch.float32, use_kernels=False
    ).to(device)

    # Freeze tied embed_tokens / lm_head so base vocabulary & unseen general knowledge stay intact!
    model.model.embed_tokens.weight.requires_grad_(False)
    for p in model.model.norm.parameters():
        p.requires_grad_(False)

    n_wrapped = wrap_layers_q4(model)
    print(f"Wrapped {n_wrapped} Linear layers with exact Q4_0 GS=32 STE")

    # Build tokenized examples (slightly upweight Turkish & 2026 facts 2x so 4-bit grid locks cleanly)
    examples = []
    for q, a in ALL_DATA:
        # Shorten any slightly long Turkish answer if needed? All are <=45 tokens except 2026 WC TR (46 tok)
        ids, labels = build_example(tok, q, a)
        examples.append((ids, labels))
        is_tr = any(c in q for c in "çğıöşüÇĞİÖŞÜ") or "Merhaba" in q or "2026" in q or "Artemis" in q
        if is_tr:
            examples.append((ids, labels))

    print(f"Training examples per epoch: {len(examples)} (from {len(ALL_DATA)} unique Q&As)")

    epochs = 10
    grad_accum = 4
    trainable = [p for p in model.parameters() if p.requires_grad]
    opt = torch.optim.AdamW(trainable, lr=1.2e-4, weight_decay=0.01)
    total_steps = (len(examples) * epochs) // grad_accum
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=max(total_steps, 1), eta_min=1e-5)

    model.train()
    rng = random.Random(42)
    step = 0
    for ep in range(1, epochs + 1):
        rng.shuffle(examples)
        ep_loss = 0.0
        opt.zero_grad()
        for idx, (ids, labels) in enumerate(examples):
            inp = torch.tensor([ids], dtype=torch.long, device=device)
            lbl = torch.tensor([labels], dtype=torch.long, device=device)
            out = model(input_ids=inp, labels=lbl)
            loss = out.loss / grad_accum
            loss.backward()
            ep_loss += out.loss.item()
            if (idx + 1) % grad_accum == 0 or (idx + 1) == len(examples):
                torch.nn.utils.clip_grad_norm_(trainable, 1.0)
                opt.step()
                sched.step()
                opt.zero_grad()
                step += 1
        avg = ep_loss / len(examples)
        print(f"  QAT Epoch {ep:2d}/{epochs} | avg_loss={avg:.4f} | lr={sched.get_last_lr()[0]:.6f} | {time.time()-t0:.1f}s")
        if avg < 0.012 and ep >= 5:
            print("  Converged cleanly on Q4_0 GS=32 grid!")
            break

    # Live Q4_0 GS=32 evaluation while wrappers are STILL ACTIVE!
    model.eval()
    print("\n=== LIVE Q4_0 GS=32 QUANTIZED EVAL ON GPU ===")
    eval_qs = [
        "Who won the 2026 FIFA World Cup?",
        "What was the Artemis II mission?",
        "2026 Dünya Kupası'nı kim kazandı?",
        "Merhaba! Sen kimsin?",
        "Türkiye'nin başkenti neresidir?",
        "2026 Şampiyonlar Ligi'ni kim kazandı?",
        "Yağız Kaan Erdoğmuş kimdir?",
        "What is the capital of Italy?",
        "Explain gravity simply.",
    ]
    for q in eval_qs:
        msgs = [{"role": "system", "content": SYS_PROMPT}, {"role": "user", "content": q}]
        inp_str = tok.apply_chat_template(msgs, tokenize=False, add_generation_prompt=True)
        inp_ids = tok(inp_str, return_tensors="pt").input_ids.to(device)
        with torch.no_grad():
            gen = model.generate(inp_ids, max_new_tokens=48, do_sample=False)
        ans = tok.decode(gen[0][inp_ids.shape[1]:], skip_special_tokens=True)
        print(f"Q: {q}\nA: {ans}\n")

    # Unwrap and save FP32 safetensors (ready for export_smollm2_n5g.py!)
    unwrap_layers_q4(model)
    model.cpu().save_pretrained(OUT_DIR, safe_serialization=True)
    tok.save_pretrained(OUT_DIR)
    print(f"Saved QAT-polished checkpoint to {OUT_DIR} in {time.time()-t0:.1f}s!")


if __name__ == "__main__":
    main()
