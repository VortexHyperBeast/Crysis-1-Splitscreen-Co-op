@echo off
rem Crysis split-screen co-op. Examples:
rem   PlaySplitScreen.cmd                         2 players, top/bottom, chapter 1
rem   PlaySplitScreen.cmd -Layout Vertical        side by side
rem   PlaySplitScreen.cmd -Players 4              four quarters
rem   PlaySplitScreen.cmd -Layout Monitors        one player per monitor
rem   PlaySplitScreen.cmd -KeyboardPlayer 0       pads only
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Mods\CrysisCoop\SplitScreen\Play-SplitScreen.ps1" %*
