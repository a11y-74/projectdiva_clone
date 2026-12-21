@echo off
setlocal
powershell.exe -NoProfile -STA -File "%~dp0Install-Mod.ps1"
if errorlevel 1 echo Installation failed.
pause
