#!/usr/bin/env python3
"""
iPod Nano 5G — One-Click Jailbreak & Dark Classic OS Installer
Cross-platform GUI (Tkinter) + CLI for Windows, macOS, and Linux.

Features:
  - True 1-click untethered jailbreak WITHOUT requiring Firmware.MSE or any
    copyrighted Apple file: extracts the device's own font container directly
    from NAND (LBA 2389..2409 & 2431..2472) via emCORE, automatically saves a
    permanent factory backup locally, synthesizes the open-source bootstub font
    in memory, writes + verifies every sector, sets PRVD bit 1, and flushes FTL.
  - Installs 2009 Apple Classic Dark OS (releases/rockbox.ipod) as the default
    theme with SHA-256 verification.
  - 1-click Factory Apple OS restore from local backup.
  - Works on Windows, macOS, and Linux (auto-detects DFU / emCORE / USB Disk).
"""
import argparse
import hashlib
import io
import os
import platform
import shutil
import stat
import struct
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path
from typing import Callable, List, Optional, Tuple

SCRIPT_DIR   = Path(__file__).resolve().parent
REPO_ROOT    = SCRIPT_DIR.parent
PAYLOADS_DIR = SCRIPT_DIR / "payloads"
EMCORE_TOOLS = SCRIPT_DIR / "emcore_tools"
BIN_DIR      = SCRIPT_DIR / "bin"
RELEASE_IPOD = REPO_ROOT / "releases" / "rockbox.ipod"

USER_DATA_DIR = Path.home() / ".nano5g-dark-classic"
BACKUP_DIR    = USER_DATA_DIR / "backups"
USER_BIN_DIR  = USER_DATA_DIR / "bin"
ORIG_FONT_BAK = BACKUP_DIR / "orig-helvetica-2431-2472.bin"
PRVD_BAK      = BACKUP_DIR / "prvd-lba1.bin"

EMCORE_DFU    = PAYLOADS_DIR / "emcore-nano5g.dfu"
STUB_BIN      = PAYLOADS_DIR / "stub.bin"
BOOTSTUB_BIN  = PAYLOADS_DIR / "bootstub.bin"

# Exact verified NAND LBA geometry on iPod Nano 5G 1.0.2 (4096-byte sectors)
CINE_OFF   = 0x915A00
CINE_LEN   = 0x1382A
CINE_LBA0  = 64 + (CINE_OFF >> 12)   # 2389
CINE_INTRA = CINE_OFF & 0xFFF        # 0xA00
CINE_CNT   = (CINE_INTRA + CINE_LEN + 4095) // 4096  # 21 sectors

HELV_OFF   = 0x93FA00
HELV_LEN   = 0x28628
HELV_LBA0  = 64 + (HELV_OFF >> 12)   # 2431
HELV_INTRA = HELV_OFF & 0xFFF        # 0xA00
HELV_CNT   = (HELV_INTRA + HELV_LEN + 4095) // 4096  # 42 sectors

PAYLOAD_ADDR = 0x22060000

LogFn = Callable[[str], None]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest().upper()


def ensure_pyusb_backend():
    """On Windows/macOS, help PyUSB locate libusb if bundled via libusb-package."""
    try:
        import libusb_package  # type: ignore
        return libusb_package.get_libusb1_backend()
    except Exception:
        return None


def find_wind3x() -> Optional[Path]:
    """Locate wInd3x binary across installer/bin, ~/.nano5g-dark-classic/bin, parent repo, or PATH."""
    names = ["wInd3x.exe", "wind3x.exe"] if os.name == "nt" else ["wInd3x", "wind3x"]
    search_dirs = [BIN_DIR, USER_BIN_DIR, REPO_ROOT, REPO_ROOT.parent / "ipod-nano-5g"]
    for d in search_dirs:
        for n in names:
            p = d / n
            if p.is_file():
                return p
    for n in names:
        w = shutil.which(n)
        if w:
            return Path(w)
    return None


def download_wind3x(log: LogFn) -> Path:
    """Download official q3k/wInd3x release binary for current OS/CPU."""
    sys_name = platform.system().lower()
    mach = platform.machine().lower()
    arch = "arm64" if ("arm" in mach or "aarch64" in mach) else "amd64"

    # Official q3k/wInd3x GitHub releases API
    api_url = "https://api.github.com/repos/q3k/wInd3x/releases/latest"
    log("Official q3k/wInd3x sürümü sorgulanıyor...")
    req = urllib.request.Request(api_url, headers={"User-Agent": "nano5g-dark-classic-installer"})
    import json
    with urllib.request.urlopen(req, timeout=20) as resp:
        rel = json.loads(resp.read().decode("utf-8"))

    assets = rel.get("assets", [])
    chosen = None
    want_os = "windows" if sys_name.startswith("win") else ("darwin" if sys_name == "darwin" else "linux")
    for a in assets:
        nm = a.get("name", "").lower()
        if want_os in nm and (arch in nm or (want_os == "windows" and "amd64" in nm)):
            chosen = a
            break
    if not chosen:
        for a in assets:
            nm = a.get("name", "").lower()
            if want_os in nm:
                chosen = a
                break
    if not chosen:
        raise RuntimeError(
            f"Bu platform ({want_os}/{arch}) için hazır wInd3x bulunamadı.\n"
            "Lütfen https://github.com/q3k/wInd3x adresinden indirip installer/bin/ klasörüne koyun."
        )

    USER_BIN_DIR.mkdir(parents=True, exist_ok=True)
    dst_name = "wInd3x.exe" if os.name == "nt" else "wInd3x"
    dst = USER_BIN_DIR / dst_name
    url = chosen["browser_download_url"]
    log(f"İndiriliyor: {chosen['name']} ...")
    req2 = urllib.request.Request(url, headers={"User-Agent": "nano5g-dark-classic-installer"})
    with urllib.request.urlopen(req2, timeout=60) as r, open(dst, "wb") as f:
        shutil.copyfileobj(r, f)
    if os.name != "nt":
        dst.chmod(dst.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    log(f"✓ wInd3x kaydedildi: {dst}")
    return dst


def find_ipod_mount() -> Optional[Path]:
    """Cross-platform auto-detection of mounted iPod Nano 5G FAT32 drive."""
    sys_name = platform.system().lower()
    candidates: List[Path] = []

    if sys_name.startswith("win"):
        for letter in "DEFGHIJKLMNOPQRSTUVWXYZ":
            p = Path(f"{letter}:\\")
            if p.exists():
                candidates.append(p)
    elif sys_name == "darwin":
        vol = Path("/Volumes")
        if vol.exists():
            candidates.extend([p for p in vol.iterdir() if p.is_dir()])
    else:
        for base in [Path("/media"), Path("/run/media"), Path("/mnt")]:
            if not base.exists():
                continue
            for p in base.iterdir():
                if not p.is_dir():
                    continue
                candidates.append(p)
                try:
                    for sub in p.iterdir():
                        if sub.is_dir():
                            candidates.append(sub)
                except PermissionError:
                    pass

    for c in candidates:
        try:
            if (c / "iPod_Control").is_dir() or (c / ".rockbox").is_dir():
                return c
        except OSError:
            pass
    return None


def detect_usb_mode() -> Tuple[str, str]:
    """Cross-platform iPod Nano 5G USB state detection (pyusb + OS fallback)."""
    backend = ensure_pyusb_backend()
    try:
        import usb.core  # type: ignore
        kw = {"backend": backend} if backend is not None else {}
        if usb.core.find(idVendor=0xFFFF, idProduct=0xE000, **kw) is not None:
            return "emcore", "emCORE Recovery Bağlı (FFFF:E000 — NAND hazır)"
        if usb.core.find(idVendor=0x05AC, idProduct=0x1231, **kw) is not None:
            return "dfu", "DFU Modu Bağlı (05AC:1231 — wInd3x hazır)"
        if usb.core.find(idVendor=0x05AC, idProduct=0x1265, **kw) is not None or \
           usb.core.find(idVendor=0x1209, idProduct=0x5050, **kw) is not None:
            mnt = find_ipod_mount()
            if mnt:
                return "disk", f"iPod Disk Modu Bağlı ({mnt})"
            return "apple_usb", "iPod Nano 5G USB Bağlı"
    except Exception:
        pass

    # Fallback: check mounted disk directly
    mnt = find_ipod_mount()
    if mnt:
        return "disk", f"iPod Disk Bağlı ({mnt})"

    # Windows PnP fallback (detects DFU/emCORE even before WinUSB driver is installed!)
    if os.name == "nt":
        try:
            out = subprocess.check_output(
                ["powershell", "-NoProfile", "-Command",
                 "Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match 'VID_05AC&PID_1231|VID_FFFF&PID_E000|VID_05AC&PID_1265' } | ForEach-Object { \"$($_.Status)|$($_.InstanceId)\" }"],
                stderr=subprocess.DEVNULL, text=True, timeout=8,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            for ln in out.splitlines():
                u = ln.strip().upper()
                if "VID_FFFF&PID_E000" in u:
                    if u.startswith("ERROR|"):
                        return "emcore_err", "emCORE USB Hatası (Kabloyu 2 sn çıkarıp takın / Zadig libusbK kontrol)"
                    return "emcore", "emCORE Recovery Bağlı (FFFF:E000)"
                if "VID_05AC&PID_1231" in u:
                    return "dfu", "DFU Modu Bağlı (05AC:1231)"
                if "VID_05AC&PID_1265" in u:
                    return "apple_usb", "iPod Nano 5G Normal USB Bağlı (05AC:1265)"
        except Exception:
            pass

    return "none", "iPod algılanmadı (DFU veya USB Disk bağlayın)"


def _run_stream(cmd: List[str], cwd: Path, log: LogFn) -> int:
    log(f"$ {' '.join(str(c) for c in cmd)}")
    kwargs = {"cwd": str(cwd), "stdout": subprocess.PIPE, "stderr": subprocess.STDOUT, "text": True}
    if os.name == "nt":
        kwargs["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    proc = subprocess.Popen([str(c) for c in cmd], **kwargs)
    assert proc.stdout is not None
    for line in proc.stdout:
        s = line.rstrip()
        if s:
            log("  " + s)
    proc.wait()
    return proc.returncode


def _import_emcore_modules():
    for p in (str(EMCORE_TOOLS), str(PAYLOADS_DIR)):
        if p not in sys.path:
            sys.path.insert(0, p)
    import n5g_nand  # type: ignore
    import make_exploit_font  # type: ignore
    return n5g_nand, make_exploit_font


def open_emcore_writer(log: LogFn):
    """Boot emCORE from DFU if needed, bring up NAND FTL, and return (n5g, sess, writer)."""
    mode, desc = detect_usb_mode()
    log(f"USB Durumu: {desc}")

    if mode == "emcore_err":
        raise RuntimeError(
            "emCORE USB sürücüsü hata durumunda.\n"
            "Kabloyu 2 saniye çıkarıp geri takın (Windows'ta Zadig ile libusbK/WinUSB yükleyin)."
        )

    if mode == "dfu":
        wind3x = find_wind3x()
        if not wind3x:
            log("wInd3x bulunamadı, resmi q3k sürümü indiriliyor...")
            wind3x = download_wind3x(log)
        if not EMCORE_DFU.is_file():
            raise FileNotFoundError(f"emcore-nano5g.dfu bulunamadı: {EMCORE_DFU}")
        log("DFU modunda emCORE başlatılıyor (wInd3x)...")
        rc = _run_stream([str(wind3x), "run", str(EMCORE_DFU)], SCRIPT_DIR, log)
        if rc != 0:
            raise RuntimeError(
                f"wInd3x hata verdi (kod {rc}).\n"
                "Windows: Zadig ile DFU (05AC:1231) cihazına WinUSB kurun.\n"
                "Linux: sudo ./install_linux.sh --udev çalıştırın.\n"
                "macOS: brew install libusb kurulu olduğundan emin olun."
            )
        for _ in range(24):
            time.sleep(0.5)
            m2, _ = detect_usb_mode()
            if m2 == "emcore":
                mode = "emcore"
                break
        time.sleep(1.2)

    if mode != "emcore":
        raise RuntimeError(
            "iPod DFU veya emCORE modunda değil!\n"
            "DFU moduna almak için:\n"
            "  1. iPod'u USB ile bilgisayara bağlayın.\n"
            "  2. MENU + SELECT tuşlarına ~6 saniye basılı tutun (ekran kararacak).\n"
            "  3. Ekran siyah kalıp DFU algılanınca tekrar tıklayın."
        )

    n5g, _mef = _import_emcore_modules()
    log("emCORE USB bağlantısı kuruluyor...")
    sess = None
    last_err = None
    for attempt in range(1, 9):
        try:
            sess = n5g.make_dev_session(settle=0.05, poll=0.05, ep0=True)
            st = sess.status()
            log(f"  ✓ Bağlandı! FTL mask=0x{st.step_ok_mask:x}, blockio={st.blockio_blocks}")
            break
        except Exception as exc:
            last_err = exc
            log(f"  USB bekleniyor ({attempt}/8)...")
            time.sleep(1.0)
    if sess is None:
        raise RuntimeError(f"emCORE USB bağlantısı kurulamadı: {last_err}")

    st = sess.status()
    if not (st.step_ok_mask & (1 << 4)):
        log("NAND FTL başlatılıyor (steps 1..4, ~10 sn)...")
        for step_n in (1, 2, 3, 4):
            if st.step_ok_mask & (1 << step_n):
                continue
            st = n5g.check(sess.job(n5g.CMD_STEP, step_n, 0, timeout=180.0, progress=(step_n == 4)))
            log(f"  ✓ Step {step_n} ({n5g.STEP_NAMES.get(step_n, '?')}): ok")
    else:
        log("NAND FTL zaten açık.")

    writer = n5g.Writer(sess)
    writer.open()
    log(f"  ✓ NAND yazma oturumu hazır ({writer.total} sektör x 4096 B)")
    return n5g, sess, writer


def _write_verified_chunks(writer, start_lba: int, data: bytes, log: LogFn, label: str, chunk_secs: int = 8):
    assert len(data) % 4096 == 0
    total_secs = len(data) // 4096
    log(f"{label}: {total_secs} sektör ({total_secs * 4} KiB) yazılıyor ve doğrulanıyor...")
    for off in range(0, total_secs, chunk_secs):
        cnt = min(chunk_secs, total_secs - off)
        chunk = data[off * 4096 : (off + cnt) * 4096]
        writer.write(start_lba + off, chunk)
        writer.verify(start_lba + off, chunk)
    log(f"  ✓ {label} birebir doğrulandı!")


def install_dark_classic_os(log: LogFn, ipod_root: Optional[Path] = None,
                            custom_ipod_bin: Optional[Path] = None,
                            progress_cb: Optional[Callable[[int], None]] = None) -> Path:
    """Copy Dark Classic rockbox.ipod (default theme) to <iPod>/.rockbox/rockbox.ipod + SHA-256 verify."""
    src = custom_ipod_bin if custom_ipod_bin else RELEASE_IPOD
    if not src.is_file():
        raise FileNotFoundError(f"Firmware dosyası bulunamadı: {src}")

    root = ipod_root or find_ipod_mount()
    if not root:
        raise RuntimeError(
            "iPod USB diski bulunamadı!\n"
            "iPod'u Disk Moduna alın (Menu+Select basılı tutup Apple logosu gelince Select+Play basılı tutun) "
            "veya Dark Classic açıkken USB kablosunu bağlayın."
        )

    if progress_cb:
        progress_cb(30)
    rb_dir = root / ".rockbox"
    rb_dir.mkdir(parents=True, exist_ok=True)
    (root / "Games").mkdir(exist_ok=True)
    dst = rb_dir / "rockbox.ipod"

    log(f"Dark Classic OS kopyalanıyor -> {dst} ({src.stat().st_size:,} B)...")
    shutil.copy2(src, dst)
    if progress_cb:
        progress_cb(80)

    h_src = sha256_file(src)
    h_dst = sha256_file(dst)
    if h_src != h_dst:
        raise RuntimeError(f"SHA-256 doğrulama hatası! src={h_src[:16]} dst={h_dst[:16]}")

    if progress_cb:
        progress_cb(100)
    log(f"✅ Dark Classic OS kuruldu ve SHA-256 doğrulandı ({h_dst[:16]}...)!")
    return dst


def one_click_jailbreak(log: LogFn, progress_cb: Optional[Callable[[int], None]] = None) -> None:
    """
    Full untethered one-click jailbreak directly from the user's own iPod NAND!
    Zero Firmware.MSE required. Automatically creates permanent factory backup.
    """
    if progress_cb:
        progress_cb(5)
    for req_file in (STUB_BIN, BOOTSTUB_BIN, EMCORE_DFU):
        if not req_file.is_file():
            raise FileNotFoundError(f"Eksik açık kaynak payload: {req_file}")

    BACKUP_DIR.mkdir(parents=True, exist_ok=True)
    n5g, _sess, writer = open_emcore_writer(log)
    if progress_cb:
        progress_cb(25)

    # 1. Read PRVD (LBA 1) and save backup if not already backed up
    log("LBA 1 (PRVD) okunuyor ve yedekleniyor...")
    lba1 = writer.read(1, 1)
    if lba1[:4] != b"PRVD":
        raise RuntimeError(f"Beklenmeyen LBA 1 başlığı: {lba1[:4]!r} (PRVD bekleniyordu). İşlem iptal edildi!")
    if not PRVD_BAK.exists():
        PRVD_BAK.write_bytes(lba1)
        log(f"  ✓ Fabrika PRVD yedeği kaydedildi: {PRVD_BAK}")

    # 2. Read device's own CinecavXMono (LBA 2389..2409) & Helvetica slot (LBA 2431..2472)
    log(f"Cihazın kendi NAND font konteyneri okunuyor (LBA {CINE_LBA0}..{CINE_LBA0 + CINE_CNT - 1})...")
    cine_secs = writer.read(CINE_LBA0, CINE_CNT)
    cine_bytes = cine_secs[CINE_INTRA : CINE_INTRA + CINE_LEN]
    if cine_bytes[:4] != b"OTTO":
        raise RuntimeError(
            f"LBA {CINE_LBA0} üzerinde geçerli CinecavXMono (OTTO) bulunamadı ({cine_bytes[:4]!r}).\n"
            "Bu araç iPod Nano 5G firmware 1.0.2 için doğrulanmıştır."
        )
    if progress_cb:
        progress_cb(42)

    log(f"Helvetica bölgesi okunuyor (LBA {HELV_LBA0}..{HELV_LBA0 + HELV_CNT - 1})...")
    helv_secs = writer.read(HELV_LBA0, HELV_CNT)
    helv_bytes = helv_secs[HELV_INTRA : HELV_INTRA + HELV_LEN]

    # Save genuine factory backup ONLY if stock TrueType header (\x00\x01\x00\x00) is present
    if helv_bytes[:4] == b"\x00\x01\x00\x00":
        if not ORIG_FONT_BAK.exists():
            ORIG_FONT_BAK.write_bytes(helv_secs)
            log(f"  ✓ Fabrika Apple Helvetica yedeği kaydedildi: {ORIG_FONT_BAK}")
        else:
            log(f"  ✓ Mevcut fabrika yedeği korundu: {ORIG_FONT_BAK}")
    elif helv_bytes[:4] == b"OTTO":
        log("  ℹ Cihazda zaten yama (OTTO) tespit edildi; güncel bootstub üzerine yazılacak.")
    else:
        raise RuntimeError(f"Beklenmeyen Helvetica başlığı: {helv_bytes[:4]!r}. Güvenlik için durduruldu.")

    if progress_cb:
        progress_cb(55)

    # 3. Synthesize exploit font strictly in memory from device's own font container + open-source bootstub
    log("Açık kaynak bootstub fontu bellekte sentezleniyor (Firmware.MSE gerekmez)...")
    _, mef = _import_emcore_modules()
    stub_data = STUB_BIN.read_bytes()
    payload_data = BOOTSTUB_BIN.read_bytes()

    fake_mse = bytearray(HELV_OFF + HELV_LEN)
    fake_mse[CINE_OFF : CINE_OFF + CINE_LEN] = cine_bytes
    fake_mse[HELV_OFF : HELV_OFF + HELV_LEN] = helv_bytes
    exploit_font = mef.build_exploit_font(bytes(fake_mse), stub_data, payload_data, PAYLOAD_ADDR)
    if len(exploit_font) > HELV_LEN:
        raise RuntimeError(f"Sentezlenen font kapasiteyi aştı: {len(exploit_font)} > {HELV_LEN}")
    log(f"  ✓ Exploit font hazır ({len(exploit_font):,} B / {HELV_LEN:,} B kapasite)")

    patched_secs = bytearray(helv_secs)
    patched_secs[HELV_INTRA : HELV_INTRA + HELV_LEN] = exploit_font + b"\x00" * (HELV_LEN - len(exploit_font))
    if progress_cb:
        progress_cb(68)

    # 4. Write + verify LBA 2431..2472
    _write_verified_chunks(writer, HELV_LBA0, bytes(patched_secs), log, "Untethered Bootstub (LBA 2431..2472)")
    if progress_cb:
        progress_cb(84)

    # 5. Ensure PRVD FirmwareStatus bit 1 (0x00000002) is set so PreEfi allows unsigned rsrc
    status_val = struct.unpack_from("<I", lba1, 0x40)[0]
    if status_val == 2:
        log("✓ PRVD FirmwareStatus zaten 0x00000002.")
    else:
        log(f"PRVD FirmwareStatus 0x{status_val:08X} -> 0x00000002 güncelleniyor...")
        new_lba1 = bytearray(lba1)
        struct.pack_into("<I", new_lba1, 0x40, 2)
        writer.write(1, bytes(new_lba1))
        writer.verify(1, bytes(new_lba1))
        log("  ✓ PRVD güncellendi ve doğrulandı.")

    # 6. Flush FTL cleanly to NAND flash!
    log("FTL kalıcı belleğe yazılıyor (flush)...")
    writer.flush()
    if progress_cb:
        progress_cb(95)

    log("✅ JAILBREAK TAMAMLANDI!")
    log("SON ADIM — Varsayılan Dark Classic OS kurulumu:")
    log("  1. MENU + SELECT basılı tutup yeniden başlatın (veya Disk Moduna alın: Apple logosunda SELECT+PLAY).")
    log("  2. Bilgisayarda iPod diski görününce 'Dark Classic OS Kur' butonuna tıklayın!")
    if progress_cb:
        progress_cb(100)


def restore_factory_osos(log: LogFn, progress_cb: Optional[Callable[[int], None]] = None) -> None:
    """Restore original factory Apple Helvetica (LBA 2431..2472) from local backup."""
    if not ORIG_FONT_BAK.is_file():
        raise FileNotFoundError(
            f"Fabrika yedeği bulunamadı: {ORIG_FONT_BAK}\n"
            "Önce bu araçla jailbreak yapılmış olması veya yedeğin bu klasörde olması gerekir."
        )
    if progress_cb:
        progress_cb(15)
    _n5g, _sess, writer = open_emcore_writer(log)
    if progress_cb:
        progress_cb(45)
    orig = ORIG_FONT_BAK.read_bytes()
    _write_verified_chunks(writer, HELV_LBA0, orig, log, "Orijinal Apple OSOS (LBA 2431..2472)")
    if progress_cb:
        progress_cb(85)
    writer.flush()
    if progress_cb:
        progress_cb(100)
    log("✅ Orijinal Apple OSOS geri yüklendi! MENU + SELECT basılı tutarak yeniden başlatın.")


# ============================================================================
#  CROSS-PLATFORM 2009 DARK TITANIUM TKINTER GUI (Windows / macOS / Linux)
# ============================================================================
def run_gui():
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk

    root = tk.Tk()
    root.title("iPod Nano 5G — Dark Classic One-Click Jailbreak & Installer")
    root.geometry("760x580")
    root.minsize(680, 520)
    root.configure(bg="#0E1016")

    style = ttk.Style()
    try:
        style.theme_use("clam")
    except Exception:
        pass
    style.configure("Dark.Horizontal.TProgressbar", troughcolor="#181C26", background="#2A82EA", bordercolor="#2C3240")

    lang = tk.StringVar(value="tr")
    busy = {"flag": False}

    TEXTS = {
        "tr": {
            "sub": "Windows • macOS • Linux  |  Tek Tıkla Untethered Jailbreak + Varsayılan 2009 Dark Classic OS",
            "btn_jb": "1. Tek Tıkla Jailbreak (DFU -> Bootstub)",
            "btn_os": "2. Dark Classic OS Kur / Güncelle (USB Disk)",
            "btn_custom": "Özel rockbox.ipod Seç...",
            "btn_restore": "Fabrika Apple OS'a Dön",
            "btn_wind3x": "wInd3x İndir",
            "btn_refresh": "USB Yenile",
            "guide": "DFU Modu: Kablo takılıyken MENU + SELECT'e ~6 sn basılı tutun (ekran siyah kalır). Disk Modu: Apple logosunda SELECT + PLAY.",
            "ready": "Hazır. iPod Nano 5G (1.0.2) bağlayın.",
        },
        "en": {
            "sub": "Windows • macOS • Linux  |  One-Click Untethered Jailbreak + Default 2009 Dark Classic OS",
            "btn_jb": "1. One-Click Jailbreak (DFU -> Bootstub)",
            "btn_os": "2. Install / Update Dark Classic OS (USB Disk)",
            "btn_custom": "Pick Custom rockbox.ipod...",
            "btn_restore": "Restore Stock Apple OS",
            "btn_wind3x": "Download wInd3x",
            "btn_refresh": "Refresh USB",
            "guide": "DFU Mode: Hold MENU + SELECT ~6s while plugged in (screen stays black). Disk Mode: Hold SELECT + PLAY at Apple logo.",
            "ready": "Ready. Connect your iPod Nano 5G (1.0.2).",
        },
    }

    # Top brushed dark header
    hdr = tk.Frame(root, bg="#1B202C", height=64)
    hdr.pack(fill="x")
    hdr.pack_propagate(False)

    tk.Label(hdr, text="iPod Nano 5G • Dark Classic Installer", bg="#1B202C", fg="#FFFFFF",
             font=("Segoe UI" if os.name == "nt" else "Helvetica", 15, "bold")).pack(side="left", padx=18, pady=(10, 0))

    lang_btn = tk.Button(hdr, text="EN / TR", bg="#2B3242", fg="#DCE6F8", relief="flat", padx=10, pady=4,
                         activebackground="#39445A", activeforeground="#FFFFFF")
    lang_btn.pack(side="right", padx=16, pady=16)

    sub_lbl = tk.Label(root, text="", bg="#0E1016", fg="#8E9AB2",
                       font=("Segoe UI" if os.name == "nt" else "Helvetica", 9))
    sub_lbl.pack(fill="x", padx=18, pady=(8, 4), anchor="w")

    # Status pill frame
    st_frame = tk.Frame(root, bg="#161A24", highlightbackground="#2C3446", highlightthickness=1)
    st_frame.pack(fill="x", padx=18, pady=6)

    st_dot = tk.Label(st_frame, text="●", bg="#161A24", fg="#E69A28", font=("Helvetica", 13))
    st_dot.pack(side="left", padx=(12, 6), pady=8)
    st_lbl = tk.Label(st_frame, text="USB taranıyor...", bg="#161A24", fg="#E6ECF8",
                      font=("Segoe UI" if os.name == "nt" else "Helvetica", 10, "bold"))
    st_lbl.pack(side="left", pady=8)

    btn_refresh = tk.Button(st_frame, text="", bg="#252C3C", fg="#D6E0F5", relief="flat", padx=10, pady=3)
    btn_refresh.pack(side="right", padx=10, pady=6)

    # Action buttons grid
    act = tk.Frame(root, bg="#0E1016")
    act.pack(fill="x", padx=18, pady=8)

    btn_jb = tk.Button(act, text="", bg="#1F6FE0", fg="#FFFFFF", activebackground="#2E82F5",
                       activeforeground="#FFFFFF", relief="flat", height=2,
                       font=("Segoe UI" if os.name == "nt" else "Helvetica", 10, "bold"))
    btn_jb.grid(row=0, column=0, sticky="ew", padx=(0, 6), pady=4)

    btn_os = tk.Button(act, text="", bg="#1D8A4E", fg="#FFFFFF", activebackground="#26A35E",
                       activeforeground="#FFFFFF", relief="flat", height=2,
                       font=("Segoe UI" if os.name == "nt" else "Helvetica", 10, "bold"))
    btn_os.grid(row=0, column=1, sticky="ew", padx=(6, 0), pady=4)

    btn_custom = tk.Button(act, text="", bg="#252C3C", fg="#E2EAF8", activebackground="#333C52",
                           activeforeground="#FFFFFF", relief="flat", height=1, pady=6)
    btn_custom.grid(row=1, column=0, sticky="ew", padx=(0, 6), pady=4)

    sub_row = tk.Frame(act, bg="#0E1016")
    sub_row.grid(row=1, column=1, sticky="ew", padx=(6, 0), pady=4)
    btn_wind3x = tk.Button(sub_row, text="", bg="#252C3C", fg="#E2EAF8", relief="flat", pady=6)
    btn_wind3x.pack(side="left", fill="x", expand=True, padx=(0, 4))
    btn_restore = tk.Button(sub_row, text="", bg="#7C262E", fg="#FFFFFF", activebackground="#9C303A",
                            activeforeground="#FFFFFF", relief="flat", pady=6)
    btn_restore.pack(side="left", fill="x", expand=True, padx=(4, 0))

    act.columnconfigure(0, weight=1)
    act.columnconfigure(1, weight=1)

    guide_lbl = tk.Label(root, text="", bg="#0E1016", fg="#7E8BA4", wraplength=720, justify="left",
                         font=("Segoe UI" if os.name == "nt" else "Helvetica", 8))
    guide_lbl.pack(fill="x", padx=18, pady=(2, 6))

    pbar = ttk.Progressbar(root, style="Dark.Horizontal.TProgressbar", maximum=100, mode="determinate")
    pbar.pack(fill="x", padx=18, pady=(0, 8))

    # Console log
    log_box = tk.Text(root, bg="#0A0C12", fg="#C8D6EE", insertbackground="#FFFFFF",
                      relief="flat", highlightbackground="#242B3A", highlightthickness=1,
                      font=("Consolas" if os.name == "nt" else "Menlo", 9), state="disabled")
    log_box.pack(fill="both", expand=True, padx=18, pady=(0, 14))

    def ui_log(msg: str):
        def _append():
            log_box.configure(state="normal")
            log_box.insert("end", msg + "\n")
            log_box.see("end")
            log_box.configure(state="disabled")
        root.after(0, _append)

    def set_prog(val: int):
        root.after(0, lambda: pbar.configure(value=val))

    def set_buttons_state(state: str):
        for b in (btn_jb, btn_os, btn_custom, btn_restore, btn_wind3x):
            b.configure(state=state)

    def run_bg(fn):
        if busy["flag"]:
            return
        busy["flag"] = True
        set_buttons_state("disabled")
        set_prog(0)

        def worker():
            try:
                fn()
            except Exception as exc:
                ui_log(f"❌ HATA: {exc}")
                root.after(0, lambda e=exc: messagebox.showerror("Hata / Error", str(e)))
            finally:
                busy["flag"] = False
                root.after(0, lambda: set_buttons_state("normal"))
                root.after(200, refresh_status)

        threading.Thread(target=worker, daemon=True).start()

    def refresh_status():
        mode, desc = detect_usb_mode()
        color = "#34D068" if mode in ("dfu", "emcore", "disk") else ("#E04F5F" if mode == "emcore_err" else "#E69A28")
        st_dot.configure(fg=color)
        w3x = "wInd3x ✓" if find_wind3x() else "wInd3x ✗"
        st_lbl.configure(text=f"{desc}   [{platform.system()} • {w3x}]")

    def apply_lang():
        t = TEXTS[lang.get()]
        sub_lbl.configure(text=t["sub"])
        btn_jb.configure(text=t["btn_jb"])
        btn_os.configure(text=t["btn_os"])
        btn_custom.configure(text=t["btn_custom"])
        btn_restore.configure(text=t["btn_restore"])
        btn_wind3x.configure(text=t["btn_wind3x"])
        btn_refresh.configure(text=t["btn_refresh"])
        guide_lbl.configure(text=t["guide"])

    def toggle_lang():
        lang.set("en" if lang.get() == "tr" else "tr")
        apply_lang()

    def do_custom_os():
        p = filedialog.askopenfilename(title="Select rockbox.ipod", filetypes=[("iPod Firmware", "*.ipod"), ("All", "*.*")])
        if p:
            run_bg(lambda: install_dark_classic_os(ui_log, custom_ipod_bin=Path(p), progress_cb=set_prog))

    def do_restore():
        if messagebox.askyesno("Onay / Confirm", "Orijinal fabrika Apple OSOS geri yüklensin mi?\nRestore original factory Apple OSOS?"):
            run_bg(lambda: restore_factory_osos(ui_log, progress_cb=set_prog))

    lang_btn.configure(command=toggle_lang)
    btn_refresh.configure(command=refresh_status)
    btn_jb.configure(command=lambda: run_bg(lambda: one_click_jailbreak(ui_log, progress_cb=set_prog)))
    btn_os.configure(command=lambda: run_bg(lambda: install_dark_classic_os(ui_log, progress_cb=set_prog)))
    btn_custom.configure(command=do_custom_os)
    btn_wind3x.configure(command=lambda: run_bg(lambda: download_wind3x(ui_log)))
    btn_restore.configure(command=do_restore)

    apply_lang()
    ui_log(f"Platform: {platform.system()} {platform.release()} ({platform.machine()})")
    ui_log(f"Varsayılan Tema Firmware: {RELEASE_IPOD} ({'MEVCUT' if RELEASE_IPOD.is_file() else 'EKSİK'})")
    ui_log(f"Yedek Klasörü: {BACKUP_DIR}")
    ui_log(TEXTS[lang.get()]["ready"])

    def poll_loop():
        if not busy["flag"]:
            refresh_status()
        root.after(2500, poll_loop)

    poll_loop()
    root.mainloop()


def main():
    ap = argparse.ArgumentParser(description="iPod Nano 5G Dark Classic One-Click Jailbreak & Installer")
    ap.add_argument("--cli", action="store_true", help="Run in headless CLI mode (no GUI)")
    ap.add_argument("--status", action="store_true", help="Show USB/mount detection status and exit")
    ap.add_argument("--jailbreak", action="store_true", help="Run 1-click untethered jailbreak (DFU/emCORE)")
    ap.add_argument("--install-os", action="store_true", help="Install default Dark Classic OS to mounted iPod")
    ap.add_argument("--firmware", help="Custom rockbox.ipod path for --install-os")
    ap.add_argument("--restore-stock", action="store_true", help="Restore factory Apple OS from local backup")
    ap.add_argument("--download-wind3x", action="store_true", help="Download official q3k/wInd3x binary for this OS")
    args = ap.parse_args()

    if args.status:
        mode, desc = detect_usb_mode()
        print(f"OS      : {platform.system()} {platform.machine()}")
        print(f"USB     : {mode} — {desc}")
        print(f"Mount   : {find_ipod_mount()}")
        print(f"wInd3x  : {find_wind3x()}")
        print(f"Release : {RELEASE_IPOD} ({RELEASE_IPOD.stat().st_size if RELEASE_IPOD.is_file() else 0} B)")
        return 0

    if args.cli or args.jailbreak or args.install_os or args.restore_stock or args.download_wind3x:
        if args.download_wind3x:
            download_wind3x(print)
        if args.jailbreak:
            one_click_jailbreak(print)
        if args.install_os:
            install_dark_classic_os(print, custom_ipod_bin=Path(args.firmware) if args.firmware else None)
        if args.restore_stock:
            restore_factory_osos(print)
        return 0

    run_gui()
    return 0


if __name__ == "__main__":
    sys.exit(main())
