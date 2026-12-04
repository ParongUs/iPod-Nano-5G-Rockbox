@echo off
setlocal
cd /d "%~dp0"
echo === iPod Nano 5G Dark Classic Installer (Windows) ===
where python >nul 2>nul
if errorlevel 1 (
    echo ERROR: Python 3.9+ not found. Please install from https://python.org
    pause
    exit /b 1
)
if not exist ".venv\Scripts\python.exe" (
    echo Creating local virtual environment...
    python -m venv .venv
    .venv\Scripts\pip.exe install --upgrade pip
    .venv\Scripts\pip.exe install -r requirements.txt
)
.venv\Scripts\python.exe nano5g_jailbreak.py %*
if errorlevel 1 pause
