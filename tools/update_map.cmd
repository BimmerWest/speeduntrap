@echo off
cd /d "%~dp0"
echo Run speeduntrap-map-updater.exe, pick region/states, then copy map.bin to the HU.
speeduntrap-map-updater.exe
if errorlevel 1 exit /b 1
echo Copy tools\map.bin (written next to the exe) to /fs/sda0/radar/map.bin
pause
