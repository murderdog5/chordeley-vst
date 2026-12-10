@echo off
rem Chordeley installer: runs install.ps1 (asks for administrator rights)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" -UserAppData "%APPDATA%"
