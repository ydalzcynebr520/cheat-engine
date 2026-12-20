@echo off
rem Thin wrapper around ci\build_plugin.ps1 (the real MSVC build logic lives
rem there, shared by GitHub Actions and local builds).
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_plugin.ps1" %*
exit /b %errorlevel%