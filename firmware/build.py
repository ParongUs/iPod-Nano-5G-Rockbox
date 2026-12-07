#!/usr/bin/env python3
"""
Cross-platform build script for iPod Nano 5G Classic Dark OS (Windows / macOS / Linux).
Auto-discovers arm-none-eabi-gcc and host gcc from PATH or optional env vars:
  ARM_GCC_PREFIX (default: arm-none-eabi-)
  HOST_CC        (default: gcc / cc)

Usage:
  python3 firmware/build.py --all --clean
  python3 firmware/build.py --arm
  python3 firmware/build.py --sim
"""
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

BASE = Path(__file__).resolve().parent
ROOT = BASE.parent
BUILD_DIR = BASE / "build"
BUILD_DIR.mkdir(parents=True, exist_ok=True)

THIRD_PARTY = BASE / "third_party"
HELIX_DIR   = THIRD_PARTY / "helix"
RB_VENDOR   = THIRD_PARTY / "rb_vendor"
RB_DIR      = RB_VENDOR / "rb"
EMCORE_NAND = THIRD_PARTY / "emcore" / "nand"
EMCORE_GEN  = THIRD_PARTY / "emcore" / "gen"


def find_tool(names, env_var=None):
    if env_var and os.environ.get(env_var):
        return os.environ[env_var]
    for name in names:
        p = shutil.which(name)
        if p:
            return p
    # Optional fallback to sibling local toolchain folder during development
    dev_root = ROOT.parent / "ipod-nano-5g" / "toolchain"
    if dev_root.exists():
        for name in names:
            for cand in dev_root.rglob(name):
                if cand.is_file():
                    return str(cand)
    return None


def run(cmd, cwd=BASE):
    p = subprocess.run([str(c) for c in cmd], cwd=str(cwd),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        print("FAILED:", " ".join(str(c) for c in cmd))
        print(p.stdout)
        sys.exit(p.returncode)
    return p.stdout


def build_host_sim():
    host_gcc = find_tool(["gcc", "gcc.exe", "cc", "clang"], "HOST_CC")
    if not host_gcc:
        sys.exit("ERROR: Host C compiler (gcc/clang) not found in PATH.")
    print(f"=== Building Host Visual Simulator ({host_gcc}) ===")
    exe = BUILD_DIR / ("sim.exe" if os.name == "nt" else "sim")
    srcs = [
        BASE / "host_sim" / "sim_main.c",
        BASE / "ui"  / "gfx.c",
        BASE / "ui"  / "album_art.c",
        BASE / "ui"  / "ui_app.c",
        BASE / "emu" / "gb_emu.c",
        BASE / "emu" / "gba_emu.c",
        BASE / "ai"  / "llama_n5g.c",
        BASE / "gen" / "apple_tiles.c",
        BASE / "gen" / "fonts.c",
        BASE / "ui"  / "games.c",
        BASE / "ui"  / "ipod_games.c",
        BASE / "ui"  / "vboot.c",
    ]
    cmd = [
        host_gcc, "-O2", "-std=gnu11", "-DHOST_SIM",
        "-Wall", "-Wextra", "-Wno-unused-function", "-Wno-unused-parameter",
        f"-I{BASE / 'ui'}",
        f"-I{BASE / 'emu'}",
        f"-I{BASE / 'ai'}",
        f"-I{BASE / 'gen'}",
        f"-I{BASE / 'hal'}",
    ] + srcs + ["-o", exe]
    out = run(cmd)
    if out.strip():
        print(out.strip())
    print(run([exe], cwd=BUILD_DIR).strip())

    try:
        from PIL import Image
        names = [
            "v2_01_main_music.ppm", "v2_02_main_cam.ppm", "v2_03_main_games.ppm", "v2_04_main_clock.ppm",
            "v2_05_muzikler.ppm",   "v2_06_caliyor.ppm",  "v2_07_coverflow.ppm",  "v2_08_camera_rec.ppm",
            "v2_09_games.ppm",      "v2_10_gb_menu.ppm",  "v2_11_gb_live.ppm",    "v2_12_settings.ppm",
            "v2_13_font_thin_sm.ppm", "v2_14_font_bold_lg.ppm", "v2_15_light_orig.ppm", "v2_16_about_orb.ppm",
        ]
        sheet = Image.new("RGB", (240 * 4 + 30, 376 * 4 + 36), (14, 16, 22))
        for i, fn in enumerate(names):
            im = Image.open(BUILD_DIR / fn)
            sheet.paste(im, ((i % 4) * 248 + 4, (i // 4) * 384 + 4))
        sheet_path = BUILD_DIR / "preview_screens.png"
        sheet.save(sheet_path)
        print(f"Saved visual QA sheet: {sheet_path}")
    except ImportError:
        print("Pillow not installed; skipped PNG montage (raw PPM frames written).")


def build_arm_firmware():
    arm_gcc  = find_tool(["arm-none-eabi-gcc", "arm-none-eabi-gcc.exe"], "ARM_GCC")
    arm_oc   = find_tool(["arm-none-eabi-objcopy", "arm-none-eabi-objcopy.exe"], "ARM_OBJCOPY")
    arm_size = find_tool(["arm-none-eabi-size", "arm-none-eabi-size.exe"], "ARM_SIZE")
    arm_nm   = find_tool(["arm-none-eabi-nm", "arm-none-eabi-nm.exe"], "ARM_NM")
    if not all([arm_gcc, arm_oc, arm_size, arm_nm]):
        sys.exit("ERROR: arm-none-eabi-gcc toolchain not found in PATH.\n"
                 "Install GNU Arm Embedded Toolchain (Windows: xPack/ARM, macOS: brew install --cask gcc-arm-embedded, Linux: sudo apt install gcc-arm-none-eabi).")

    print(f"=== Building ARM S5L8730 Dark Classic Firmware ({arm_gcc}) ===")
    objs = []
    clean = "--clean" in sys.argv

    def compile_c(src, out_name, flags):
        src = Path(src)
        obj = BUILD_DIR / out_name
        objs.append(obj)
        if obj.exists() and obj.stat().st_mtime > src.stat().st_mtime and not clean:
            return
        out = run([arm_gcc] + flags + ["-c", src, "-o", obj])
        if out.strip():
            print(out.strip())

    start_obj = BUILD_DIR / "start.o"
    objs.append(start_obj)
    run([arm_gcc, "-mcpu=arm1176jz-s", "-marm", "-c", BASE / "hal_start_smol.S", "-o", start_obj])

    APP_FLAGS = [
        "-std=gnu11", "-O2", "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork",
        "-mfloat-abi=soft", "-ffreestanding", "-fno-builtin", "-fno-pie",
        "-fno-common", "-fno-stack-protector", "-ffunction-sections", "-fdata-sections",
        "-Wall", "-Wextra", "-Wno-unused-parameter",
        f"-I{BASE / 'ui'}",
        f"-I{BASE / 'emu'}",
        f"-I{BASE / 'ai'}",
        f"-I{BASE / 'gen'}",
        f"-I{BASE / 'hal'}",
        f"-I{HELIX_DIR}",
        f"-I{THIRD_PARTY / 'dr_flac'}",
        f"-I{THIRD_PARTY / 'ogg'}",
        f"-I{THIRD_PARTY / 'tremor'}",
        f"-I{THIRD_PARTY / 'opus' / 'include'}",
        f"-I{THIRD_PARTY / 'helix_aac'}",
    ]

    RB_INCS = [
        f"-I{RB_VENDOR / 'buildconf'}",
        f"-I{RB_DIR / 'firmware' / 'target' / 'arm' / 's5l8702' / 'ipodnano5g'}",
        f"-I{RB_DIR / 'firmware' / 'target' / 'arm' / 's5l8702'}",
        f"-I{RB_DIR / 'firmware' / 'target' / 'arm'}",
        f"-I{RB_DIR / 'firmware'}",
        f"-I{RB_DIR / 'firmware' / 'include'}",
        f"-I{RB_DIR / 'firmware' / 'export'}",
        f"-I{RB_DIR / 'firmware' / 'kernel' / 'include'}",
        f"-I{RB_DIR / 'firmware' / 'libc' / 'include'}",
        f"-I{RB_DIR / 'bootloader'}",
    ]

    RB_FLAGS = [
        "-std=gnu11", "-Os", "-nostdlib", "-ffreestanding", "-fno-common",
        "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork", "-mfloat-abi=soft",
        "-ffunction-sections", "-fdata-sections",
        "-DBOOTLOADER", "-DIPOD_NANO5G", "-DTARGET_ID=134",
        "-DMEMORYSIZE=64", "-DYEAR=2026", "-DMONTH=12", "-DDAY=4",
    ] + RB_INCS + ["-include", str(RB_DIR / "firmware" / "export" / "config.h")]

    for src, name in [
        (BASE / "hal" / "hal_sys.c",     "hal_sys.o"),
        (BASE / "hal" / "hal_lcd.c",     "hal_lcd.o"),
        (BASE / "hal" / "hal_i2c_pmu.c", "hal_i2c_pmu.o"),
        (BASE / "hal" / "hal_wheel.c",   "hal_wheel.o"),
        (BASE / "hal" / "hal_audio.c",    "hal_audio.o"),
        (BASE / "hal" / "audio_codecs.c", "audio_codecs.o"),
        (BASE / "hal" / "hal_camera.c",   "hal_camera.o"),
        (BASE / "usb" / "hal_usb_msc.c", "hal_usb_msc.o"),
        (BASE / "ui"  / "gfx.c",         "gfx.o"),
        (BASE / "ui"  / "album_art.c",   "album_art.o"),
        (BASE / "ui"  / "ui_app.c",      "ui_app.o"),
        (BASE / "ai"  / "llama_n5g.c",   "llama_n5g.o"),
        (BASE / "gen" / "apple_tiles.c", "apple_tiles.o"),
        (BASE / "gen" / "fonts.c",       "fonts.o"),
        (BASE / "ui"  / "games.c",       "games.o"),
        (BASE / "ui"  / "ipod_games.c",  "ipod_games.o"),
        (BASE / "ui"  / "vboot.c",       "vboot.o"),
        (BASE / "main.c",                "main.o"),
    ]:
        compile_c(src, name, APP_FLAGS)

    compile_c(BASE / "emu" / "gb_emu.c",  "gb_emu.o",  APP_FLAGS + ["-w"])
    compile_c(BASE / "emu" / "gba_emu.c", "gba_emu.o", APP_FLAGS)
    compile_c(BASE / "hal" / "hal_storage.c", "hal_storage.o",
              APP_FLAGS + ["-DBOOTLOADER", "-DIPOD_NANO5G", "-DTARGET_ID=134", "-DMEMORYSIZE=64"] + RB_INCS)

    HELIX_FLAGS = [
        "-std=gnu11", "-O2", "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork",
        "-mfloat-abi=soft", "-ffreestanding", "-fno-pie", "-fno-common",
        "-fno-stack-protector", "-ffunction-sections", "-fdata-sections",
        "-w", f"-I{HELIX_DIR}",
    ]
    for fn in [
        "bitstream.c", "buffers.c", "dct32.c", "dequant.c", "dqchan.c",
        "huffman.c", "hufftabs.c", "imdct.c", "mp3dec.c", "mp3tabs.c",
        "polyphase.c", "scalfact.c", "stproc.c", "subband.c", "trigtabs.c",
    ]:
        compile_c(HELIX_DIR / fn, "hx_" + fn.replace(".c", ".o"), HELIX_FLAGS)

    # Multi-format fixed-point audio codecs: Ogg, Tremor (Vorbis), Helix AAC, libopus 1.4
    CODEC_BASE = [
        "-std=gnu11", "-O2", "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork",
        "-mfloat-abi=soft", "-ffreestanding", "-fno-pie", "-fno-common",
        "-fno-stack-protector", "-ffunction-sections", "-fdata-sections", "-w",
    ]

    OGG_DIR = THIRD_PARTY / "ogg"
    OGG_FLAGS = CODEC_BASE + [f"-I{OGG_DIR}"]
    for fn in ["bitwise.c", "framing.c"]:
        compile_c(OGG_DIR / fn, "ogg_" + fn.replace(".c", ".o"), OGG_FLAGS)

    TREMOR_DIR = THIRD_PARTY / "tremor"
    TREMOR_FLAGS = CODEC_BASE + [f"-I{OGG_DIR}", f"-I{TREMOR_DIR}"]
    for fn in [
        "block.c", "codebook.c", "floor0.c", "floor1.c", "info.c",
        "mapping0.c", "mdct.c", "registry.c", "res012.c", "sharedbook.c",
        "synthesis.c", "vorbisfile.c", "window.c",
    ]:
        compile_c(TREMOR_DIR / fn, "trm_" + fn.replace(".c", ".o"), TREMOR_FLAGS)

    AAC_DIR = THIRD_PARTY / "helix_aac"
    AAC_FLAGS = CODEC_BASE + [f"-I{AAC_DIR}"]
    for fn in [
        "aacdec.c", "aactabs.c", "bitstream.c", "buffers.c", "dct4.c",
        "decelmnt.c", "dequant.c", "fft.c", "filefmt.c", "huffman.c",
        "hufftabs.c", "imdct.c", "noiseless.c", "pns.c", "stproc.c",
        "tns.c", "trigtabs.c",
    ]:
        compile_c(AAC_DIR / fn, "aac_" + fn.replace(".c", ".o"), AAC_FLAGS)

    OPUS_DIR = THIRD_PARTY / "opus"
    OPUS_FLAGS = CODEC_BASE + [
        "-DHAVE_CONFIG_H", "-DOPUS_BUILD", "-DFIXED_POINT",
        "-DDISABLE_FLOAT_API", "-DUSE_ALLOCA",
        f"-I{OPUS_DIR}",
        f"-I{OPUS_DIR / 'include'}",
        f"-I{OPUS_DIR / 'celt'}",
        f"-I{OPUS_DIR / 'silk'}",
        f"-I{OPUS_DIR / 'silk' / 'fixed'}",
    ]
    OPUS_SRCS = [
        "src/opus.c", "src/opus_decoder.c",
        "celt/bands.c", "celt/celt.c", "celt/celt_decoder.c", "celt/celt_lpc.c",
        "celt/cwrs.c", "celt/entcode.c", "celt/entdec.c", "celt/entenc.c", "celt/kiss_fft.c",
        "celt/laplace.c", "celt/mathops.c", "celt/mdct.c", "celt/modes.c",
        "celt/pitch.c", "celt/quant_bands.c", "celt/rate.c", "celt/vq.c",
        "silk/A2NLSF.c", "silk/biquad_alt.c", "silk/bwexpander.c", "silk/bwexpander_32.c",
        "silk/check_control_input.c", "silk/CNG.c", "silk/code_signs.c",
        "silk/control_audio_bandwidth.c", "silk/control_codec.c",
        "silk/dec_API.c", "silk/decode_core.c", "silk/decode_frame.c",
        "silk/decode_indices.c", "silk/decode_parameters.c", "silk/decode_pitch.c",
        "silk/decode_pulses.c", "silk/decoder_set_fs.c", "silk/gain_quant.c",
        "silk/init_decoder.c", "silk/inner_prod_aligned.c", "silk/interpolate.c",
        "silk/lin2log.c", "silk/log2lin.c", "silk/LPC_analysis_filter.c",
        "silk/LPC_fit.c", "silk/LPC_inv_pred_gain.c", "silk/NLSF2A.c",
        "silk/NLSF_decode.c", "silk/NLSF_stabilize.c", "silk/NLSF_unpack.c",
        "silk/NLSF_VQ.c", "silk/pitch_est_tables.c", "silk/PLC.c", "silk/resampler.c",
        "silk/resampler_down2.c", "silk/resampler_down2_3.c", "silk/resampler_private_AR2.c",
        "silk/resampler_private_down_FIR.c", "silk/resampler_private_IIR_FIR.c",
        "silk/resampler_private_up2_HQ.c", "silk/resampler_rom.c",
        "silk/shell_coder.c", "silk/sigm_Q15.c", "silk/sort.c",
        "silk/stereo_decode_pred.c", "silk/stereo_MS_to_LR.c", "silk/sum_sqr_shift.c",
        "silk/table_LSF_cos.c", "silk/tables_gain.c", "silk/tables_LTP.c",
        "silk/tables_NLSF_CB_NB_MB.c", "silk/tables_NLSF_CB_WB.c",
        "silk/tables_other.c", "silk/tables_pitch_lag.c", "silk/tables_pulses_per_block.c",
        "silk/fixed/vector_ops_FIX.c",
    ]
    for rel in OPUS_SRCS:
        src = OPUS_DIR.joinpath(*rel.split("/"))
        oname = "op_" + rel.replace("/", "_").replace(".c", ".o")
        compile_c(src, oname, OPUS_FLAGS)

    SHIM_FLAGS = [
        "-std=gnu11", "-Os", "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork",
        "-mfloat-abi=soft", "-ffreestanding", "-fno-builtin", "-fno-pie",
        "-fno-common", "-ffunction-sections", "-fdata-sections", "-w",
        f"-I{RB_VENDOR / 'shim'}", f"-I{RB_VENDOR}",
    ]
    RW_NAND_FLAGS = [
        "-std=gnu11", "-Os", "-nostdlib", "-ffreestanding", "-fno-common",
        "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork", "-mfloat-abi=soft",
        "-ffunction-sections", "-fdata-sections", "-w",
        "-DIPOD_NANO5G",
        f"-I{EMCORE_NAND / 'rbcompat'}",
        f"-I{EMCORE_NAND}",
        f"-I{EMCORE_GEN}",
    ]

    compile_c(RB_VENDOR / "shim.c", "rb_shim.o", SHIM_FLAGS)
    compile_c(RB_VENDOR / "rbshim.c", "rb_rbshim.o", RB_FLAGS + ["-w"])
    compile_c(BASE / "usb" / "rb_nand_shim.c", "rb_nand_shim.o",
              APP_FLAGS + [f"-I{EMCORE_NAND}", "-w"])
    compile_c(EMCORE_NAND / "nand-nano5g.c", "rb_nand.o", RW_NAND_FLAGS)
    compile_c(EMCORE_NAND / "ftl-nano4g.c",  "rb_ftl.o",  RW_NAND_FLAGS)
    compile_c(RB_DIR / "firmware" / "target" / "arm" / "s5l8702" / "clocking-s5l8702.c",
              "rb_clocking.o", RB_FLAGS + ["-w"])
    compile_c(RB_DIR / "firmware" / "storage.c", "rb_storage.o", RB_FLAGS + ["-w"])

    for mod in ["fat", "disk", "dir", "disk_cache", "file", "file_internal",
                "fileobj_mgr", "rb_namespace", "pathfuncs", "linked_list", "crc32", "unicode"]:
        compile_c(RB_DIR / "firmware" / "common" / f"{mod}.c", f"rb_{mod}.o", RB_FLAGS + ["-w"])
    for bmod in ["snprintf", "format"]:
        compile_c(RB_DIR / "bootloader" / f"{bmod}.c", f"rb_{bmod}.o", RB_FLAGS + ["-w"])

    elf      = BUILD_DIR / "dark_classic.elf"
    raw_bin  = BUILD_DIR / "dark_classic.bin"
    ipod_out = BUILD_DIR / "rockbox.ipod"
    map_out  = BUILD_DIR / "dark_classic.map"

    out = run([
        arm_gcc, "-mcpu=arm1176jz-s", "-marm", "-mthumb-interwork", "-mfloat-abi=soft",
        "-nostdlib", "-Wl,--gc-sections", "-Wl,--build-id=none",
        "-T", BASE / "hal" / "link.ld",
        f"-Wl,-Map,{map_out}",
    ] + objs + ["-lgcc", "-o", elf])
    if out.strip():
        print(out.strip())

    undef = run([arm_nm, "-u", elf]).strip()
    if undef:
        print("UNDEFINED SYMBOLS:\n", undef)
        sys.exit(1)

    # Safety check: verify __bss_end stays strictly below IRQ stack (0x08410000)
    for ln in run([arm_nm, "-n", elf]).splitlines():
        parts = ln.split()
        if len(parts) == 3 and parts[2] == "__bss_end":
            bss_end = int(parts[0], 16)
            if bss_end >= 0x08408000:
                sys.exit(f"ERROR: __bss_end=0x{bss_end:08X} intrudes on IRQ stack/AI arena!")
            print(f"Memory check OK: __bss_end=0x{bss_end:08X} ({(0x08410000 - bss_end)//1024} KiB free below IRQ stack)")

    print(run([arm_size, elf]).strip())
    run([arm_oc, "-O", "binary", elf, raw_bin])

    raw = raw_bin.read_bytes()
    cs = (134 + sum(raw)) & 0xFFFFFFFF
    hdr = struct.pack(">I", cs) + b"nn5g"
    ipod_out.write_bytes(hdr + raw)
    print(f"PACKED {ipod_out}: {len(hdr)+len(raw):,} bytes ({(len(hdr)+len(raw))/1024:.1f} KiB), checksum=0x{cs:08X}")
    if "--update-release" in sys.argv:
        rel = ROOT / "releases" / "rockbox.ipod"
        rel.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ipod_out, rel)
        print(f"Updated {rel}")


if __name__ == "__main__":
    if "--sim" in sys.argv or "--all" in sys.argv or len(sys.argv) == 1:
        build_host_sim()
    if "--arm" in sys.argv or "--all" in sys.argv or len(sys.argv) == 1:
        build_arm_firmware()
