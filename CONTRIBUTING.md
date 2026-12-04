# Contributing to iPod Nano 5G Dark Classic OS

Thank you for helping improve and expand **Dark Classic OS**! Anyone can fork this repository, add themes, emulators, apps, translations, or hardware improvements, and open a Pull Request.

## Development Workflow

1. **Fork & Clone** this repository.
2. **Build & Visually Test Locally:**
   ```bash
   python3 firmware/build.py --all --clean
   ```
   - Visually inspect `firmware/build/preview_screens.png` for UI changes.
   - Verify the linker output confirms `__bss_end < 0x08408000` (this protects the ARM IRQ stack at `0x08410000` and the 59.75 MiB shared SDRAM arena at `0x08440000..0x0BFFFFFF` used by GBA & SmolLM2-135M!).
3. **Test on Hardware (if available):**
   Copy `firmware/build/rockbox.ipod` to `<iPod>/.rockbox/rockbox.ipod` (or use `python3 installer/nano5g_jailbreak.py --install-os --firmware firmware/build/rockbox.ipod`).
4. **Update Release Binary (Optional for Maintainers):**
   ```bash
   python3 firmware/build.py --arm --update-release
   ```
5. **Open a Pull Request!** GitHub Actions CI (`.github/workflows/build.yml`) will automatically compile both the Host Visual Simulator and the ARM S5L8730 firmware and verify memory bounds on every PR.

## Strict Repository Rules

- **NEVER commit copyrighted Apple files** (`Firmware.MSE`, `.ipsw`, extracted Apple fonts, `SilverImagesDB`, or raw device NAND dumps).
- **NEVER commit large model binaries (`*.n5g`, `*.safetensors`)** to Git — host optional AI weights via Releases or HuggingFace.
- **Keep the 2009 Classic Dark Theme as the default (`THEME_DARK_SLATE`, `HI_APPLE_BLUE`).** New themes are welcome as additional options in `firmware/ui/gfx.c` and `firmware/ui/ui_app.h`!
- **Respect the static BSS ceiling (`__bss_end < 0x08408000`).** Large buffers (ROMs, emulators, ML weights) MUST allocate from `llama_get_shared_arena()` after calling `llama_unload()`.
- **Keep zero compiler warnings** (`-Wall -Wextra`) on both host `gcc` and `arm-none-eabi-gcc`.

## Where to Contribute

| Area | Files |
|---|---|
| Themes & 2009 Classic UI | `firmware/ui/gfx.c`, `firmware/ui/ui_app.c`, `firmware/gen/` |
| GBA / GB Emulators | `firmware/emu/gba_emu.c`, `firmware/emu/gb_emu.c` |
| Arcade Games | `firmware/ui/games.c` |
| S5L8730 Hardware HAL | `firmware/hal/` (`hal_audio.c`, `hal_camera.c`, `hal_i2c_pmu.c`, `hal_lcd.c`, `hal_storage.c`) |
| USB Mass Storage | `firmware/usb/hal_usb_msc.c` |
| Cross-Platform Installer | `installer/nano5g_jailbreak.py` |
