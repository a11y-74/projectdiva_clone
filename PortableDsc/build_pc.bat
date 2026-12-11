@echo off
rem Bypasses the default PowerShell script policy for this local build helper.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_pc.ps1" %*
exit /b %ERRORLEVEL%
