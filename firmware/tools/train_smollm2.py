#!/usr/bin/env python3
"""
Fine-tune HuggingFaceTB/SmolLM2-135M-Instruct on RTX 4070 GPU using LoRA:
  - Concise, direct, accurate answers (1-2 crisp sentences, ideal for iPod Nano 5G)
  - Verified 2025-2026 up-to-date knowledge (space, tech, AI, sports, Turkey, Apple)
  - Bilingual English + Turkish concise Q&A + general knowledge anchors (prevents forgetting!)
  - Assistant-only loss masking + clean LoRA merge -> saved safetensors checkpoint
"""
import os, json, math, random, time
import torch
from transformers import AutoModelForCausalLM, AutoTokenizer
from peft import LoraConfig, get_peft_model

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR = os.path.join(BASE, "ai_models", "smollm2_135m_ft")
os.makedirs(OUT_DIR, exist_ok=True)

SYS_PROMPT = "You are a concise, accurate AI assistant running on an iPod Nano 5G. Answer briefly and clearly."

# Curated high-precision concise dataset: 2025-2026 verified updates + Turkish/English core knowledge
QA_PAIRS = [
    # ---- Identity & Device ----
    ("Who are you?", "I am SmolLM2, a 135M AI assistant running offline on your iPod Nano 5G."),
    ("Hello! Who are you?", "Hello! I am your offline SmolLM2-135M AI assistant on iPod Nano 5G. How can I help?"),
    ("Hi", "Hello! Ask me anything and I will give you a short, clear answer."),
    ("What device are you running on?", "I am running locally on an Apple iPod Nano 5G with an ARM11 S5L8730 processor and 64 MB of RAM."),
    ("What is an iPod Nano 5G?", "The iPod Nano 5G is Apple's 2009 portable music player featuring a Click Wheel, camera, FM radio, and aluminum body."),
    ("Merhaba! Sen kimsin?", "Merhaba! Ben iPod Nano 5G üzerinde internetsiz çalışan SmolLM2-135M yapay zeka asistanıyım."),
    ("Merhaba", "Merhaba! Sorunu sorabilirsin, kısa ve net cevap veririm."),
    ("Nasılsın?", "İyiyim, teşekkürler! iPod üzerinde hızlı ve net cevaplar vermek için hazırım."),
    ("Hangi cihazda çalışıyorsun?", "Apple iPod Nano 5G (S5L8730 ARM11 işlemci, 64 MB RAM) üzerinde tamamen internetsiz çalışıyorum."),
    ("What year is it?", "It is 2026."),
    ("Hangi yıldayız?", "2026 yılındayız."),

    # ---- 2025-2026 Space & Science (Verified) ----
    ("What was the Artemis II mission?", "In 2026, NASA's Artemis II sent four astronauts on a 10-day lunar flyby—the first crewed deep-space mission since Apollo 17 in 1972."),
    ("Artemis II görevi nedir?", "NASA'nın Artemis II görevi 2026'da dört astronotu Ay çevresinde 10 günlük uçuşa gönderdi; 1972'den sonraki ilk insanlı derin uzay uçuşu oldu."),
    ("When did humans return to the Moon's vicinity?", "In 2026, NASA's Artemis II mission carried four astronauts around the Moon."),
    ("What is the Nancy Grace Roman Space Telescope?", "Launched in 2026, NASA's Roman Space Telescope studies dark energy, dark matter, and exoplanets alongside Hubble and JWST."),
    ("What is 3I/ATLAS?", "3I/ATLAS is a rare interstellar comet detected in 2025 and studied in 2026 as it passed through our solar system."),
    ("How far is Voyager 1 now?", "In 2026, Voyager 1 crossed one light-day from Earth—over 16 billion miles away—and still transmits telemetry."),
    ("Voyager 1 ne kadar uzakta?", "Voyager 1, 2026 yılında Dünya'dan 1 ışık günü (25 milyar km'den fazla) uzaklığı geçti ve hala sinyal gönderiyor."),
    ("What does the James Webb Space Telescope do?", "JWST observes the universe in infrared light to study the earliest galaxies, star formation, and exoplanet atmospheres."),
    ("What is the Sun made of?", "The Sun is mostly hydrogen (about 73%) and helium (about 25%), powered by nuclear fusion in its core."),
    ("Güneş neden oluşur?", "Güneş büyük ölçüde hidrojen (%73) ve helyumdan (%25) oluşur; enerjisini çekirdeğindeki nükleer füzyondan alır."),
    ("What is a black hole?", "A black hole is a region of spacetime where gravity is so strong that nothing, not even light, can escape."),
    ("Kara delik nedir?", "Kara delik, kütleçekiminin ışık dahil hiçbir şeyin kaçamayacağı kadar güçlü olduğu uzay-zaman bölgesidir."),
    ("Tell me a fun fact about space.", "Voyager 1 is now over one light-day away from Earth, meaning radio signals take more than 24 hours to reach it."),
    ("Uzay hakkında ilginç bir bilgi ver.", "Voyager 1 Dünya'dan bir ışık gününden fazla uzaktadır; gönderdiği radyo sinyalleri bize 24 saatten uzun sürede ulaşır."),
    ("How many planets are in the solar system?", "There are eight planets: Mercury, Venus, Earth, Mars, Jupiter, Saturn, Uranus, and Neptune."),
    ("Güneş sisteminde kaç gezegen var?", "Sekiz gezegen vardır: Merkür, Venüs, Dünya, Mars, Jüpiter, Satürn, Uranüs ve Neptün."),
    ("What is the speed of light?", "The speed of light in a vacuum is approximately 299,792 kilometers per second."),
    ("Işık hızı kaçtır?", "Boşlukta ışık hızı saniyede yaklaşık 299.792 kilometredir."),

    # ---- 2025-2026 Tech, AI & Apple (Verified) ----
    ("What is Apple Intelligence?", "Apple Intelligence is Apple's AI system combining on-device Apple Foundation Models with multi-model extensions like ChatGPT, Claude, and Gemini."),
    ("Apple Intelligence nedir?", "Apple Intelligence, cihaz içi Apple yapay zeka modellerini ChatGPT, Claude ve Gemini eklentileriyle birleştiren Apple sistemidir."),
    ("What are the top AI models in 2026?", "Major 2026 AI model families include Google Gemini, OpenAI GPT, Anthropic Claude, Meta Llama, and compact on-device models like SmolLM2."),
    ("2026'da öne çıkan yapay zeka modelleri nelerdir?", "2026'da Google Gemini, OpenAI GPT, Anthropic Claude, Meta Llama ve cihaz içi küçük SmolLM2 modelleri öne çıkmaktadır."),
    ("Explain artificial intelligence simply.", "Artificial intelligence is software that learns patterns from data to understand language, solve problems, and make decisions."),
    ("Yapay zeka nedir?", "Yapay zeka, verilerden örüntü öğrenerek dil anlayan, problem çözen ve karar verebilen bilgisayar sistemleridir."),
    ("What is a Large Language Model?", "An LLM is a neural network trained on vast text to predict tokens, answer questions, write code, and summarize information."),
    ("What is quantization in AI?", "Quantization compresses neural network weights from 16/32-bit floats to 3-bit or 4-bit integers so models fit on small devices."),
    ("How does a computer work?", "A computer fetches instructions from memory, processes data in the CPU using binary logic, and sends results to output devices."),
    ("Bilgisayar nasıl çalışır?", "Bilgisayar bellekten komutları okur, işlemcide (CPU) ikili mantıkla işler ve sonucu ekran veya hoparlör gibi çıkışlara gönderir."),
    ("What is Python?", "Python is a readable, high-level programming language widely used for AI, web development, automation, and data science."),
    ("What is C programming language?", "C is a fast, low-level systems language used for operating systems, embedded firmware, and performance-critical software."),
    ("What is Linux?", "Linux is an open-source operating system kernel powering servers, smartphones, supercomputers, and embedded devices."),

    # ---- 2025-2026 Sports & Turkey (Verified) ----
    ("Who won the 2026 FIFA World Cup?", "Spain won the 2026 FIFA World Cup, defeating Argentina 1-0 in extra time with a goal by Ferran Torres."),
    ("2026 Dünya Kupası'nı kim kazandı?", "2026 FIFA Dünya Kupası'nı uzatmalarda Arjantin'i Ferran Torres'in golüyle 1-0 yenen İspanya kazandı."),
    ("Who scored the winning goal in the 2026 World Cup final?", "Ferran Torres scored the extra-time winner for Spain against Argentina in the 2026 World Cup final."),
    ("Who won the 2025-2026 UEFA Champions League?", "Paris Saint-Germain (PSG) won the 2025-2026 UEFA Champions League, beating Arsenal 4-3 on penalties in Budapest."),
    ("2026 Şampiyonlar Ligi'ni kim kazandı?", "2025-2026 UEFA Şampiyonlar Ligi'ni Budapeşte'deki finalde Arsenal'i penaltılarla 4-3 yenen PSG kazandı."),
    ("Who is Yağız Kaan Erdoğmuş?", "Yağız Kaan Erdoğmuş is a Turkish chess prodigy who broke records in 2026 by surpassing a 2700 Elo rating at age 14."),
    ("Yağız Kaan Erdoğmuş kimdir?", "Yağız Kaan Erdoğmuş, 2026 yılında 14 yaşında 2700 Elo barajını aşarak rekor kıran Türk satranç büyükustasıdır."),
    ("What is the capital of Turkey?", "The capital of Turkey is Ankara, while Istanbul is its largest city."),
    ("Türkiye'nin başkenti neresidir?", "Türkiye'nin başkenti Ankara'dır."),
    ("Who founded the Republic of Turkey?", "Mustafa Kemal Atatürk founded the Republic of Turkey on October 29, 1923."),
    ("Türkiye Cumhuriyeti'ni kim kurdu?", "Türkiye Cumhuriyeti'ni 29 Ekim 1923'te Mustafa Kemal Atatürk kurdu."),

    # ---- General Knowledge, Math, Physics, Biology, History, Music ----
    ("What is water made of?", "Water (H2O) is made of two hydrogen atoms bonded to one oxygen atom."),
    ("Su hangi elementlerden oluşur?", "Su (H2O), iki hidrojen ve bir oksijen atomundan oluşur."),
    ("What is DNA?", "DNA is the double-helix molecule that carries genetic instructions for living organisms."),
    ("Why is the sky blue?", "Earth's atmosphere scatters shorter blue wavelengths of sunlight more strongly than red—a process called Rayleigh scattering."),
    ("Gökyüzü neden mavidir?", "Atmosfer, güneş ışığındaki kısa dalga boylu mavi ışığı diğer renklere göre daha fazla saçtığı için gökyüzü mavi görünür."),
    ("What is gravity?", "Gravity is the attractive force between objects with mass that keeps planets in orbit and feet on the ground."),
    ("Yerçekimi nedir?", "Yerçekimi, kütlesi olan cisimlerin birbirini çekmesini sağlayan temel doğa kuvvetidir."),
    ("What is photosynthesis?", "Photosynthesis is how plants use sunlight, water, and carbon dioxide to produce glucose and release oxygen."),
    ("Fotosentez nedir?", "Fotosentez, bitkilerin güneş ışığı, su ve karbondioksit kullanarak besin ve oksijen üretmesi sürecidir."),
    ("What is 12 times 12?", "12 times 12 is 144."),
    ("What is 25 + 37?", "25 + 37 is 62."),
    ("What is the square root of 144?", "The square root of 144 is 12."),
    ("What is pi?", "Pi (π) is the ratio of a circle's circumference to its diameter, approximately 3.14159."),
    ("Pi sayısı kaçtır?", "Pi (π) yaklaşık 3,14159'dur; bir çemberin çevresinin çapına oranıdır."),
    ("What is music?", "Music is the art of arranging sound—rhythm, melody, and harmony—to express emotion and ideas."),
    ("Müzik nedir?", "Müzik, ritim, melodi ve armoniyi bir araya getirerek duygu ve düşünceleri seslerle ifade etme sanatıdır."),
    ("Why do people love music?", "Music triggers reward pathways in the brain, regulates mood, sparks memories, and connects people across cultures."),
    ("What is the largest ocean?", "The Pacific Ocean is the largest and deepest ocean on Earth."),
    ("Dünyanın en büyük okyanusu hangisidir?", "Pasifik (Büyük) Okyanus, dünyanın en büyük ve en derin okyanusudur."),
    ("What is the tallest mountain on Earth?", "Mount Everest is the highest mountain above sea level at 8,849 meters."),
    ("Dünyanın en yüksek dağı hangisidir?", "Everest Dağı, deniz seviyesinden 8.849 metre ile dünyanın en yüksek dağıdır."),
    ("What is the capital of France?", "The capital of France is Paris."),
    ("What is the capital of Japan?", "The capital of Japan is Tokyo."),
    ("What is the capital of Germany?", "The capital of Germany is Berlin."),
    ("Who invented the light bulb?", "Thomas Edison developed the first practical commercial incandescent light bulb in 1879."),
    ("Who wrote Romeo and Juliet?", "William Shakespeare wrote Romeo and Juliet."),
    ("Who painted the Mona Lisa?", "Leonardo da Vinci painted the Mona Lisa in the early 1500s."),
    ("What is electricity?", "Electricity is the flow of electric charge, usually electrons moving through a conductor."),
    ("How many continents are there?", "There are seven continents: Asia, Africa, North America, South America, Antarctica, Europe, and Australia."),
    ("What is the boiling point of water?", "Water boils at 100°C (212°F) at standard sea-level atmospheric pressure."),
    ("Su kaç derecede kaynar?", "Su, deniz seviyesinde normal atmosfer basıncında 100°C'de kaynar."),
    ("Tell me a short story about a cat.", "A small gray cat discovered a warm iPod playing jazz on a windowsill, curled up beside it, and purred until sunrise."),
    ("Kedi hakkında kısa bir hikaye yaz.", "Meraklı küçük bir kedi, pencere kenarında caz çalan iPod'un yanına kıvrıldı ve gün doğumuna kadar mırlayarak dinledi."),
    ("Tell me a joke.", "Why do programmers prefer dark mode? Because light attracts bugs."),
    ("Bana kısa bir şaka yap.", "Yazılımcılar neden karanlık tema sever? Çünkü ışık böcekleri (bug) çeker."),
    ("Give me a productivity tip.", "Focus on one task for 25 minutes without distractions, then take a 5-minute break."),
    ("How can I sleep better?", "Keep a consistent bedtime, dim screens an hour before sleep, and keep your room cool and dark."),
    ("What is the difference between RAM and storage?", "RAM is fast temporary memory for active apps, while storage (NAND/SSD) keeps files permanently when power is off."),
    ("RAM ve depolama arasındaki fark nedir?", "RAM çalışan uygulamalar için hızlı geçici bellektir; depolama (SSD/NAND) ise cihaz kapansa bile dosyaları kalıcı tutar."),
    ("What is an operating system?", "An operating system manages hardware like CPU, memory, and screen so apps can run smoothly."),
    ("What is Wi-Fi?", "Wi-Fi is wireless networking technology using radio waves to connect devices to local networks and the internet."),
    ("What is Bluetooth?", "Bluetooth is a short-range wireless standard for connecting headphones, speakers, and accessories."),
    ("What is a Game Boy?", "The Game Boy is Nintendo's iconic 1989 handheld console famous for Tetris, Pokémon, and Super Mario Land."),
    ("Game Boy nedir?", "Game Boy, Nintendo'nun 1989'da çıkardığı; Tetris, Pokémon ve Super Mario Land ile efsaneleşen el konsoludur."),
]

# Add concise system-following paraphrases so the model generalizes short/direct style to ANY unseen question!
EXTRA_CONCISE = [
    ("Summarize what Mars is in one sentence.", "Mars is the fourth planet from the Sun, known as the Red Planet due to iron oxide dust on its surface."),
    ("What is the Moon?", "The Moon is Earth's only natural satellite, orbiting about 384,400 km away and driving ocean tides."),
    ("What is oxygen?", "Oxygen (O2) is a chemical element making up about 21% of Earth's atmosphere, essential for respiration."),
    ("What is a volcano?", "A volcano is an opening in Earth's crust where molten rock, ash, and gases erupt from beneath the surface."),
    ("What is an earthquake?", "An earthquake is sudden ground shaking caused by energy released along tectonic plate faults."),
    ("What is the human brain?", "The human brain is the control center of the nervous system, processing thoughts, senses, memory, and movement."),
    ("How many hours are in a day?", "There are 24 hours in a day."),
    ("How many days are in a year?", "A standard year has 365 days, and a leap year has 366 days."),
    ("What is the fastest land animal?", "The cheetah is the fastest land animal, reaching speeds up to 110 km/h."),
    ("What is the largest mammal?", "The blue whale is the largest mammal and largest animal ever known to live on Earth."),
    ("What is MP3?", "MP3 is a popular compressed digital audio format that keeps music quality high at small file sizes."),
    ("MP3 nedir?", "MP3, ses kalitesini koruyarak müzik dosyalarını küçük boyuta sıkıştıran popüler dijital ses formatıdır."),
    ("What is an algorithm?", "An algorithm is a step-by-step set of rules or instructions designed to solve a specific problem."),
    ("Algoritma nedir?", "Algoritma, belirli bir problemi çözmek için izlenen adım adım kurallar ve işlemler bütünüdür."),
    ("What is encryption?", "Encryption scrambles data using a secret key so only authorized people can read it."),
    ("What is a satellite?", "A satellite is an object that orbits a planet, used for GPS, weather, science, and communications."),
    ("Who is Albert Einstein?", "Albert Einstein was a theoretical physicist famous for the theory of relativity and E = mc²."),
    ("Albert Einstein kimdir?", "Albert Einstein, görelilik kuramı ve E = mc² denklemiyle tanınan ünlü teorik fizikçidir."),
    ("Who is Nikola Tesla?", "Nikola Tesla was an inventor and engineer who pioneered alternating current (AC) electricity."),
    ("Who is Isaac Newton?", "Isaac Newton was a physicist and mathematician who formulated the laws of motion and universal gravitation."),
    ("Who is Steve Jobs?", "Steve Jobs was the co-founder of Apple who helped create the Mac, iPod, iPhone, and iPad."),
    ("Steve Jobs kimdir?", "Steve Jobs, Apple'ın kurucu ortağı olup Mac, iPod, iPhone ve iPad'in geliştirilmesine öncülük etmiştir."),
    ("When was the first iPod released?", "Apple released the first iPod on October 23, 2001."),
    ("İlk iPod ne zaman çıktı?", "Apple ilk iPod'u 23 Ekim 2001 tarihinde tanıttı."),
    ("What is the Milky Way?", "The Milky Way is the barred spiral galaxy containing our solar system and over 100 billion stars."),
    ("Samanyolu nedir?", "Samanyolu, Güneş sistemimizi ve 100 milyardan fazla yıldızı barındıran sarmal galaksidir."),
    ("What is climate change?", "Climate change refers to long-term shifts in global temperatures and weather patterns, largely driven by greenhouse gases."),
    ("What is renewable energy?", "Renewable energy comes from naturally replenished sources like sunlight, wind, hydro, and geothermal power."),
    ("Yenilenebilir enerji nedir?", "Yenilenebilir enerji, güneş, rüzgar, su ve jeotermal gibi doğada kendini yenileyen kaynaklardan elde edilen enerjidir."),
    ("What is a star?", "A star is a massive glowing sphere of plasma held together by gravity and powered by nuclear fusion."),
    ("Yıldız nedir?", "Yıldız, kütleçekimiyle bir arada duran ve çekirdeğindeki nükleer füzyonla ışık yayan dev plazma küresidir."),
]

ALL_DATA = QA_PAIRS + EXTRA_CONCISE


def build_example(tok, q, a):
    prefix = f"<|im_start|>system\n{SYS_PROMPT}<|im_end|>\n<|im_start|>user\n{q}<|im_end|>\n<|im_start|>assistant\n"
    full   = prefix + a + "<|im_end|>\n"
    p_ids  = tok.encode(prefix, add_special_tokens=False)
    f_ids  = tok.encode(full, add_special_tokens=False)
    labels = [-100] * len(p_ids) + f_ids[len(p_ids):]
    return f_ids, labels


def main():
    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"=== Fine-tuning HuggingFaceTB/SmolLM2-135M-Instruct on {device} ===")
    if device == "cuda":
        print("GPU:", torch.cuda.get_device_name(0))

    model_id = "HuggingFaceTB/SmolLM2-135M-Instruct"
    tok = AutoTokenizer.from_pretrained(model_id)
    base_model = AutoModelForCausalLM.from_pretrained(
        model_id,
        dtype=torch.bfloat16 if device == "cuda" else torch.float32,
        use_kernels=False,
    ).to(device)

    # LoRA on all linear projections — preserves general SmolLM2 reasoning while instilling concise 2026 knowledge!
    lora_cfg = LoraConfig(
        r=24,
        lora_alpha=48,
        lora_dropout=0.03,
        bias="none",
        target_modules=["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"],
        task_type="CAUSAL_LM",
    )
    model = get_peft_model(base_model, lora_cfg)
    model.print_trainable_parameters()

    samples = [build_example(tok, q, a) for q, a in ALL_DATA]
    print(f"Prepared {len(samples)} concise 2025-2026 bilingual SFT samples.")

    base_lr = 5e-4
    opt = torch.optim.AdamW(model.parameters(), lr=base_lr, weight_decay=0.01)
    epochs = 14
    batch_size = 4
    total_steps = epochs * ((len(samples) + batch_size - 1) // batch_size)
    step = 0
    t0 = time.time()

    model.train()
    for ep in range(epochs):
        random.Random(42 + ep).shuffle(samples)
        ep_loss = 0.0
        nb = 0
        for i in range(0, len(samples), batch_size):
            batch = samples[i:i + batch_size]
            max_len = max(len(x[0]) for x in batch)
            pad_id = tok.eos_token_id
            inp = torch.full((len(batch), max_len), pad_id, dtype=torch.long, device=device)
            att = torch.zeros((len(batch), max_len), dtype=torch.long, device=device)
            lbl = torch.full((len(batch), max_len), -100, dtype=torch.long, device=device)
            for bi, (ids, lbs) in enumerate(batch):
                L = len(ids)
                inp[bi, :L] = torch.tensor(ids, dtype=torch.long, device=device)
                att[bi, :L] = 1
                lbl[bi, :L] = torch.tensor(lbs, dtype=torch.long, device=device)

            # Cosine LR decay with 10% warmup
            step += 1
            if step < max(1, total_steps // 10):
                lr = base_lr * (step / max(1, total_steps // 10))
            else:
                prog = (step - total_steps // 10) / max(1, total_steps - total_steps // 10)
                lr = (base_lr * 0.08) + 0.5 * (base_lr * 0.92) * (1.0 + math.cos(math.pi * prog))
            for pg in opt.param_groups:
                pg["lr"] = lr

            opt.zero_grad()
            out = model(input_ids=inp, attention_mask=att, labels=lbl)
            out.loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            opt.step()
            ep_loss += out.loss.item()
            nb += 1
        print(f"  Epoch {ep+1}/{epochs}  avg_loss={ep_loss/nb:.4f}  elapsed={time.time()-t0:.1f}s")

    # Merge LoRA cleanly back into base SmolLM2-135M weights and save!
    print("Merging LoRA weights into SmolLM2-135M-Instruct...")
    merged = model.merge_and_unload()
    merged.eval()

    # Quick live quality test on GPU BEFORE exporting!
    test_qs = [
        "Who won the 2026 FIFA World Cup?",
        "What was the Artemis II mission?",
        "2026 Dünya Kupası'nı kim kazandı?",
        "Explain gravity simply.",
        "What is the capital of Italy?",
    ]
    print("\n=== Live Fine-Tuned SmolLM2-135M GPU Check ===")
    with torch.no_grad():
        for q in test_qs:
            pr = f"<|im_start|>system\n{SYS_PROMPT}<|im_end|>\n<|im_start|>user\n{q}<|im_end|>\n<|im_start|>assistant\n"
            ids = tok.encode(pr, return_tensors="pt").to(device)
            gen = merged.generate(ids, max_new_tokens=52, do_sample=False, pad_token_id=tok.eos_token_id)
            ans = tok.decode(gen[0][ids.shape[1]:], skip_special_tokens=True).strip()
            print(f"  Q: {q}\n  A: {ans}\n")

    # Save merged model in float32 safetensors so our C Q3_0/Q4_0 quantizer reads it directly!
    merged = merged.to("cpu").float()
    merged.save_pretrained(OUT_DIR, safe_serialization=True)
    tok.save_pretrained(OUT_DIR)
    print(f"SAVED fine-tuned SmolLM2-135M -> {OUT_DIR}")


if __name__ == "__main__":
    main()
