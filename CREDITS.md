# Credits & Acknowledgements

This project would not be possible without the groundbreaking reverse-engineering, bare-metal drivers, and open-source software created by the following authors and communities:

## Core iPod Nano 5G (S5L8730) Enablement

- **Viktor Krapivin (`nano5g_bootstub` & `nano5g_emCORE`)**
  - Untethered S5L8730 font-exploit bootstub (`stub.bin`, `bootstub.bin`, `make_star_font.py`, `make_exploit_font.py`)
  - emCORE Nano 5G bring-up, `n5g_nand.py` / `n5g_private_status.py` safe NAND/FTL tooling, and detailed S5L8730 hardware documentation (CAMIF, Audio, I2C, PMU, ADC, LCD)
- **TheSeven & the freemyipod / emCORE Team**
  - Open-source emCORE recovery firmware (`emcore-nano5g.dfu`)
  - Read/Write S5L8730 NAND & FTL drivers (`nand-nano5g.c`, `ftl-nano4g.c`)
  - Synopsys DWC2 OTG PHY & power-management register sequences
- **Serge Bazanski (`q3k/wInd3x`)**
  - Open-source S5L8730 BootROM DFU exploit (`wInd3x`) used by the cross-platform installer
- **The Rockbox Project (`rockbox.org`)**
  - Production-grade FAT32 filesystem stack (`fat.c`, `file.c`, `dir.c`, `disk.c`), S5L8702/S5L8730 clocking/storage layer, and `.ipod` bootloader image format (`nn5g`)

## Emulators, Audio & On-Device AI

- **Mahyar Koshkouei (`deltabeard/Peanut-GB`)** — Single-header Game Boy (DMG) emulator core (`peanut_gb.h`, MIT License)
- **RealNetworks / Helix Community** — Fixed-point ARM MP3 decoder (`firmware/third_party/helix`)
- **HuggingFaceTB (`SmolLM2-135M-Instruct`)** — Base open-weights 135M LLM adapted for quantized on-device iPod inference (`llama_n5g.c`)
- **fontTools Contributors** — Open-source Python font manipulation library used for deterministic on-device bootstub synthesis
- **PyUSB & libusb Contributors** — Cross-platform USB stack powering Windows, macOS, and Linux support

## Dark Classic OS & Cross-Platform One-Click Installer

- **2009 Apple Classic Dark OS**, ARM7TDMI GBA Emulator, Landscape Arcade Games, Baseline JPEG/BMP Album Art Decoder, S5L8730 USB 2.0 Mass Storage (BOT/SCSI), Camera HAL rotation fix, Persistent NAND Settings, Menu Slide Animations, and Cross-Platform One-Click Jailbreak App.

---

*iPod and Apple are trademarks of Apple Inc. This is an independent, non-commercial, open-source community project and is not affiliated with Apple Inc. No copyrighted Apple firmware or assets are distributed in this repository.*
