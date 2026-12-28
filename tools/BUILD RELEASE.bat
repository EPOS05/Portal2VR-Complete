@echo off
cd /d "%~dp0.."
python -m pip install -q -r launcher\requirements.txt
python tools\build_release.py
pause
