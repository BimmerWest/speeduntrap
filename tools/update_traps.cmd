@echo off
cd /d "%~dp0"
echo Run speeduntrap-updater.exe, pick region/states, then copy points.txt to the HU.
speeduntrap-updater.exe
if errorlevel 1 exit /b 1
echo Copy tools\points.txt (written next to the exe) to /fs/sda0/radar/points.txt
pause
