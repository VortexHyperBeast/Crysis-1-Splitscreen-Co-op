@echo off
rem Starts Crysis with the co-op mod. Co-op requires DX10.
start "" /D "%~dp0." "%~dp0Bin64\Crysis.exe" -mod CrysisCoop -dx10 %*
