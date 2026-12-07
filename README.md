# iPod Nano 5G — Dark Classic OS & One-Click Jailbreak

<p align="center">
  <img src="docs/preview_screens.png" alt="2009 Apple Classic Dark OS Preview" width="760">
</p>

An open-source, bare-metal **2009 Apple Classic Dark OS** for the **iPod Nano 5th Generation (S5L8730, ARM1176JZ-S @ 274.67 MHz, 64 MiB SDRAM)** paired with a **cross-platform One-Click Jailbreak & Installer app** for **Windows, macOS, and Linux**.

The **default theme** is authentic **2009 Apple Classic Dark** (brushed metallic dark titanium topbar, glossy Aqua Blue selection bar, 3D glass reflections, and smooth horizontal menu slide transitions) — plus **9 selectable themes** (`Dark`, `Jet Black`, `Classic Light`, `Midnight Navy`, `Emerald Pro`, `Product RED`, `Retro Amber`, `Ultraviolet`, `Warm Paper`) and **7 highlight accents** built right into Settings!

---

## Features / Özellikler

- **Authentic 2009 Classic Dark UI (Default Theme) + 9 Themes & 7 Accents**
  - Smooth quadratic ease-out horizontal slide transitions between menus (push/pop), 3D rotation & landscape track transitions
  - **9 Handcrafted Themes** (`Dark` [Default], `Jet Black`, `Classic Light`, `Midnight Navy`, `Emerald Pro`, `Product RED`, `Retro Amber`, `Ultraviolet`, `Warm Paper`) × **7 Glossy Highlight Colors** (63 combinations!)
  - **Raw-Log Verbose Boot** (`-v` live kernel/hardware bring-up stream on pure black, toggleable in Settings)
  - **S5L8730 Hardware Battery Optimization**: ARM1176 `WFI` sleep + Timer 5 VIC IRQ 7 + dynamic `CLKCON0`/PMU DVFS (`275 / 137 / 68 MHz`) + peripheral power-down
  - Live adjustable **Font Size** (Small / Normal / Large) & **Weight** (Thin / Bold), full Turkish & English UTF-8 support
  - **Persistent Settings on NAND (`/.rockbox/dark_classic.cfg`)** — theme, accent color, font, language, audio output, brightness, EQ, verbose boot, power profile, and rotation persist across every reboot & power-off
  - Topbar live **Battery Percentage (`%`)** using the exact 15-point Li-Ion voltage curve & physical **Hold Switch** lock/sleep
- **Multi-Format Music Engine (`MP3` → `OPUS`), Direct File Browser Playback & Cover Flow**
  - **100% Bare-Metal Fixed-Point Codecs:** **`.mp3`** (Helix), **`.opus`** (official Xiph `libopus 1.4`), **`.flac`** (`dr_flac` integer lossless + auto >48 kHz Hi-Res decimation), **`.ogg`** (Xiph `Tremor` Vorbis + Opus-in-Ogg auto-detect), **`.m4a`/`.mp4`** (streaming ISO BMFF + Helix AAC-LC), **`.aac`** (ADTS Helix), **`.wav`** (PCM 8/16/24/32-bit, `WAVE_FORMAT_EXTENSIBLE`, Float32, IMA-ADPCM), and **`.aif`/`.aiff`**!
  - **Direct File Browser (`Dosyalar`) Playback:** Open any folder on the iPod and click any audio file to play it immediately (automatically queues all songs in that folder for Next/Prev!) — also launches `.gba`, `.gb`, and `.bmp` files directly!
  - Live codec badge (`OPUS • Normal`), smooth marquee for long titles, 4-band EQ, real-time **JPEG/BMP ID3v2 (`APIC`/`PIC`) & folder (`cover.jpg`) Album Art**, auto **Headphone / Built-in Speaker (`LM48557` + `CS42L58` + `CD3282`)** switching, and **3D Widescreen Cover Flow**
- **Hardware Camera (Photo & Native 240×300 HD Video @ ~25 FPS)**
  - Real `OV7692/OV7739` MIPI camera viewfinder (cache-tiled 90° CW corrected + PL080 LCD DMA anti-tear!), 1×/1.5×/2× zoom, 6 live effects, Photo capture, and smooth native `240×300` HD Video recording & playback in the shared SDRAM arena
- **Original Apple iPod Games, Game Boy Advance (`.gba`), Game Boy (`.gb`) & Widescreen Arcade**
  - **Original iPod Click Wheel Games**: Native `Vortex 360°`, `Klondike Solitaire`, real accelerometer `Maze`, and `Music Quiz` + live `.ipg` / `iPod_Control/Games_RO` (`manifest.plist` / `EAPP` / FairPlay) bundle scanner!
  - Built-in **ARM7TDMI GBA Emulator** (Modes 0–5, OAM sprites, DMA, Timers, HLE BIOS — no BIOS ROM required, SRAM `.sav` support, native `240×160` Portrait & crisp **`360×240` Widescreen Landscape**, plus built-in interactive ARM7 demo!)
  - Built-in **Peanut-GB Game Boy Emulator** (`.gb` ROMs in `/Games/` + built-in demo)
  - **3 Arcade Games (`Brickout Pro`, `Tetrix`, `Starwing`)** playable in **BOTH Portrait and 376×240 Widescreen Landscape**!
- **On-Device Offline AI (`SmolLM2-135M-Instruct`, Q4_0 QAT)**
  - Runs a 135M-parameter quantized LLM completely offline inside the 59.75 MiB shared SDRAM arena (optional `/AI/smollm2_135m.n5g` file)
- **Built-in USB 2.0 Hi-Speed Mass Storage (PC File Transfer)**
  - Plug into Windows, macOS, or Linux while Dark Classic is running to transfer music, `.gba`/`.gb` ROMs, photos, or updated firmware at USB 2.0 speeds with 500 mA charging!

---

## One-Click Jailbreak & Install (Windows / macOS / Linux)

> **Zero copyrighted Apple files are shipped in this repository.** The installer reads your own iPod's font container directly from NAND over emCORE, saves an automatic local factory backup to `~/.nano5g-dark-classic/backups/`, patches the untethered open-source bootstub in memory, verifies every sector, and installs Dark Classic OS as the default firmware.

### Quick Start

1. **Windows:** Double-click [`installer/install_windows.bat`](installer/install_windows.bat)
   - *Note:* Use [Zadig](https://zadig.akeo.ie/) to bind `WinUSB` to Apple DFU (`05AC:1231`) and `libusbK`/`WinUSB` to emCORE (`FFFF:E000`) if not already bound.
2. **macOS:** Double-click [`installer/install_macos.command`](installer/install_macos.command) (requires `brew install libusb` if libusb is not bundled).
3. **Linux:**
   ```bash
   cd installer
   ./install_linux.sh --udev   # once, for non-root USB access
   ./install_linux.sh
   ```
4. Put your iPod Nano 5G (1.0.2) into **DFU Mode** (hold **MENU + SELECT** for ~6 seconds while plugged in until the screen stays black).
5. Click **`1. Tek Tıkla Jailbreak / One-Click Jailbreak`**.
6. Reboot into Disk Mode (or connect normally after reboot) and click **`2. Dark Classic OS Kur / Install Dark Classic OS`** — this installs `releases/rockbox.ipod` with **2009 Dark Classic** as the default theme.

### Headless CLI Mode

```bash
python3 installer/nano5g_jailbreak.py --status
python3 installer/nano5g_jailbreak.py --jailbreak
python3 installer/nano5g_jailbreak.py --install-os
python3 installer/nano5g_jailbreak.py --restore-stock
```

---

## Building Firmware from Source

Install the GNU Arm Embedded Toolchain (`arm-none-eabi-gcc`) and host `gcc`:

- **Linux (Ubuntu/Debian):** `sudo apt install gcc gcc-arm-none-eabi python3 python3-pil`
- **macOS:** `brew install --cask gcc-arm-embedded && pip3 install pillow`
- **Windows:** Install xPack `arm-none-eabi-gcc` and `gcc` on `PATH`

Then build both the PC visual simulator and the ARM S5L8730 firmware:

```bash
python3 firmware/build.py --all --clean
```

Output:
- `firmware/build/rockbox.ipod` — ready to copy to `<iPod>/.rockbox/rockbox.ipod`
- `firmware/build/preview_screens.png` — 16-screen visual QA sheet

---

## Contributing / Katkıda Bulunma

Pull requests are warmly welcome! Whether you want to add new themes, optimize the GBA/GB emulators, add apps, improve translations, or polish hardware drivers, see [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Credits & License

This project stands on the shoulders of extraordinary reverse-engineering and open-source work by the iPod homebrew community. Please read [`CREDITS.md`](CREDITS.md) for full attribution.

Licensed under **GNU General Public License v2.0 (GPL-2.0)** — see [`LICENSE`](LICENSE).
