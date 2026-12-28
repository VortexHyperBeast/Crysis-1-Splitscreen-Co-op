@echo off
rem Crysis split-screen co-op from Steam's PLAY button.
rem The mod sets Steam up at its first start. Double-click this file to switch that on or off later.
rem Steam runs it with the game's own command line behind it, which is not needed here.
if "%~1"=="" goto setup
powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0Mods\CrysisCoop\SplitScreen\Play-SplitScreen.ps1" -Steam
exit /b
:setup
powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0Mods\CrysisCoop\SplitScreen\Play-SplitScreen.ps1" -SteamSetup
