#!/bin/bash
set -e
cd "$(dirname "$0")"
echo "=== iPod Nano 5G Dark Classic Installer (macOS) ==="
if ! command -v python3 >/dev/null 2>&1; then
    echo "ERROR: Python 3 not found. Install via https://python.org or: brew install python"
    exit 1
fi
if [ ! -x ".venv/bin/python3" ]; then
    echo "Creating virtual environment & installing dependencies..."
    python3 -m venv .venv
    .venv/bin/pip install --upgrade pip
    .venv/bin/pip install -r requirements.txt
fi
exec .venv/bin/python3 nano5g_jailbreak.py "$@"
