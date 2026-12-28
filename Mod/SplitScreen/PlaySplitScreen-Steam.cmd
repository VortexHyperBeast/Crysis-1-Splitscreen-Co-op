@echo off
rem Crysis split-screen co-op from Steam's PLAY button.
rem Double-click this file once: it copies the line for Steam's launch options and opens the right window.
rem Steam then runs it with the game's own command line behind it, which is not needed here.
if "%~1"=="" goto setup
powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0Mods\CrysisCoop\SplitScreen\Play-SplitScreen.ps1" -Steam
exit /b
:setup
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Mods\CrysisCoop\SplitScreen\Play-SplitScreen.ps1" -SteamSetup
