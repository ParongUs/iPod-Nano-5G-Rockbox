#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"

if [ "${1:-}" = "--udev" ]; then
    echo "Installing udev rules to /etc/udev/rules.d/99-ipod-nano5g.rules..."
    sudo cp 99-ipod-nano5g.rules /etc/udev/rules.d/99-ipod-nano5g.rules
    sudo udevadm control --reload-rules
    sudo udevadm trigger
    echo "Done! Unplug and replug your iPod Nano 5G."
    exit 0
fi

echo "=== iPod Nano 5G Dark Classic Installer (Linux) ==="
if ! command -v python3 >/dev/null 2>&1; then
    echo "ERROR: python3 not found. Install python3, python3-venv, python3-tk, and libusb-1.0-0."
    exit 1
fi
if [ ! -x ".venv/bin/python3" ]; then
    echo "Creating virtual environment & installing dependencies..."
    python3 -m venv .venv
    .venv/bin/pip install --upgrade pip
    .venv/bin/pip install -r requirements.txt
fi
exec .venv/bin/python3 nano5g_jailbreak.py "$@"
