@echo off
rem SSH-only chime ownership probe. No overlay / RHMI / GPS.
rem Copy poc/chime_probe to /fs/sda0/chime_probe

set QNX_HOST=C:\QNX650\host\win32\x86
set QNX_TARGET=C:\QNX650\target\qnx6
set PATH=C:\QNX650\host\win32\x86\usr\bin;%PATH%
set DUMP=C:/Users/TR0N/Desktop/HU/DUMP/fs/sda0
set SYSLIB=%DUMP%/opt/sys/lib

cd /d %~dp0
ntox86-gcc -O2 -Wall -Wno-unused-function -o chime_probe ^
  chime_probe.c ^
  %SYSLIB%/libsys_dsi_servicebroker.so.2 ^
  -lsocket ^
  -Wl,-rpath,/opt/sys/lib:/lib ^
  -Wl,-rpath-link,%DUMP%/lib -Wl,--allow-shlib-undefined
if errorlevel 1 exit /b 1
ntox86-strip chime_probe
echo Built chime_probe
