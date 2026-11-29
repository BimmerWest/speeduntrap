@echo off
rem speeduntrap: ConnectedDrive Radar settings + map overlay.
rem Launch from the launcher or Putty (`speeduntrap --test` for SSH logs).
rem Copy to /fs/sda0/speeduntrap.

set QNX_HOST=C:\QNX650\host\win32\x86
set QNX_TARGET=C:\QNX650\target\qnx6
set PATH=C:\QNX650\host\win32\x86\usr\bin;%PATH%
if not defined HU_DUMP (
  echo Set HU_DUMP to your NBT dump's fs/sda0 ^(libKD, libEGL, libscreen, ...^)
  exit /b 1
)
set DUMP=%HU_DUMP%
set SYSLIB=%DUMP%/opt/sys/lib

cd /d %~dp0
ntox86-gcc -O2 -Wall -Wno-unused-function -DSPEEDUNTRAP -o speeduntrap ^
  speeduntrap_rhmi.c speeduntrap_core.c speeduntrap_gps.c speeduntrap_map.c speeduntrap_ui.c ^
  speeduntrap_display.c speeduntrap_input.c speeduntrap_cm.c speeduntrap_am.c speeduntrap_chime.c ^
  %SYSLIB%/libsys_dsi_servicebroker.so.2 ^
  %DUMP%/lib/libKD.so ^
  %DUMP%/lib/libEGL.so ^
  %DUMP%/lib/libGLESv2_CM.so ^
  %DUMP%/lib/graphics/tunnelcreek/libscreen.so.1 ^
  %DUMP%/opt/sys/lib/liba2i_client.so ^
  -lm -lsocket ^
  -Wl,-rpath,/opt/sys/lib:/lib:/lib/graphics:/lib/graphics/tunnelcreek ^
  -Wl,-rpath-link,%DUMP%/lib -Wl,--allow-shlib-undefined
if errorlevel 1 exit /b 1
ntox86-strip speeduntrap
copy /y speeduntrap ..\hu\speeduntrap >nul
echo Built speeduntrap  (copied to hu\speeduntrap)
