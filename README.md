# speeduntrap

> **⚠️ DISCLAIMER:** This software is provided "as is" and you use it strictly **at your own risk**. It is not affiliated with BMW AG. Speed camera databases and may be inaccurate or outdated. The author assumes **no responsibility or liability** for any damage to your vehicle's infotainment system, voided warranties, traffic fines, or accidents resulting from the use of this application. Always obey traffic laws and keep your eyes on the road.

Offline speed-trap warning for **BMW NBT iDrive 4** (QNX 6.5.0 x86, F30-class
head unit). It draws its own CID overlay — map + HUD — when you get within the
warning range of a packed radar. It does **not** patch HmiMain3D and does **not**
inject Check Control messages.

You copy four things onto the HU via SSH (`/fs/sda0`): the binary, the trap list,
the map pack, and a short chime.wav of your preference, I personally used the PS2 menu sound. Updates are those same files again.

## License

**PolyForm Noncommercial 1.0.0** — see [LICENSE](LICENSE).

You may use this in your own car, study it, modify it, and send pull requests.
You may **not sell** it, sell a build of it, or use it for a commercial purpose.

This is source-available software with a no-sale rule. OSI “Open Source”
licenses allow selling; this one does not. That is intentional.

Trap coordinates in `points.txt` are **CC BY 4.0** from [Bunda de Urso](https://servidor3.lucas.inf.br/openclaw/radar/).
Roads in `map.bin` are **© OpenStreetMap contributors (ODbL)**. See [NOTICE](NOTICE).

Bunda de Urso’s **code** is not open source. This repo does not contain their
collector, schema, or website. We only consume the published API export.

---

## What you need

- A BMW NBT iDrive 4 head unit you can SSH into.
- This folder on a PC (clone, or the copy on your Desktop).

The prebuilt `hu/speeduntrap` is what you install. Rebuilding the binary is
optional and needs the QNX 6.5.0 x86 toolchain plus HU shared libraries.

Trap and map updates are Windows CLIs (`tools/speeduntrap-updater.exe` and
`tools/speeduntrap-map-updater.exe`). Python is only needed for the PC preview.

---

## 1. Install on the car (once)

Everything for the USB stick lives in **`hu/`**.

| This folder | On the head unit |
| --- | --- |
| `hu/speeduntrap` | `/fs/sda0/speeduntrap` |
| `hu/radar/points.txt` | `/fs/sda0/radar/points.txt` |
| `hu/radar/chime.wav` | `/fs/sda0/radar/chime.wav` |
| `hu/radar/map.bin` | `/fs/sda0/radar/map.bin` |
| `hu/start_speeduntrap.sh` | `/fs/sda0/start_speeduntrap.sh` (NOT TESTED) |
| `hu/install_boot.sh` | `/fs/sda0/install_boot.sh` (once) (NOT TESTED) |
| `hu/rollback_boot.sh` | `/fs/sda0/rollback_boot.sh` (keep it) (NOT TESTED) |

.wav chime specs to work are:

		Container: classic RIFF WAVE (.wav, not .wv)
		
		Encoding: PCM, format tag 1 (uncompressed)
		
		Channels: stereo (2). Mono starts then dies silent (4 → 0)
		
		Sample rate: 44100 Hz
		
		Bit depth: 16-bit

`map.bin` is large. GitHub will not host it in the git tree. Build it with
`tools/speeduntrap-map-updater.exe`, or copy a pack you already have.

Scripts **must be Unix LF**. A Windows CRLF copy makes QNX say
`No such file or directory` even though `ls` shows the file.

SSH:

```sh
mount -o remount rw /fs/sda0
mkdir -p /fs/sda0/radar
# copy the files from USB / SCP into those paths, then:
chmod +x /fs/sda0/speeduntrap /fs/sda0/start_speeduntrap.sh /fs/sda0/install_boot.sh /fs/sda0/rollback_boot.sh
```

### Run it now (no reboot)

```sh
slay speeduntrap
/fs/sda0/speeduntrap
```

Or `/fs/sda0/speeduntrap --test` for Putty logs without the ConnectedDrive page.


### Start at every boot (optional)

```sh
/fs/sda0/install_boot.sh
shutdown -S reboot
```

That edits the **flash** starter file (`starter.cfg.0x10ee` or `.0x1c42`), not
the OEM copy under `/fs/sda0/repository/istep/`. It adds `start_speeduntrap.sh`
as a HostsProcess next to HmiMain3D. It does **not** kill HmiMain3D. A crash
uses `OnTerminate IGNORE_ALL` / `FinalAction IGNORE` — it must not reboot the HU.

If the installer says `/fs/sda0` is read-only, remount and run it again. If it
says the cfg looks broken, **do not reboot**; restore with `rollback_boot.sh`.

Boot log: `/fs/sda0/speeduntrap_boot.log`.

### Undo boot

```sh
chmod +x /fs/sda0/rollback_boot.sh
/fs/sda0/rollback_boot.sh
shutdown -S reboot
```

---

## 2. Use it

1. Open **ConnectedDrive** on the CID.
2. Open **speeduntrap**.
3. **Popup** — master on/off for the overlay. Stored as `/fs/sda0/radar_popup.on`.
4. **Range − / Range +** — 50 m, 100 m, then 200 … 1000 m. Stored as `/fs/sda0/radar_range.m`.
5. **Stop** — restore HmiMain3D, turn Popup off. The process stays running so the
   plugin page does not vanish (killing it from that menu reboots some HUs).

When Popup is on and you are inside Range of a packed trap (same heading /
`sentido` when the pack has it):

- HmiMain3D is hidden with WalControl.
- The overlay takes the whole CID (1280×480): map, distance, light/heavy limits,
  your speed, orange chevron.
- A short stereo WAV chime plays once (`/fs/sda0/radar/chime.wav`).
- After you pass the point, HmiMain3D comes back.

**MENU** on the iDrive knob hides the overlay. **OPTION** three times within
about two seconds brings it up for the nearest trap (demo), any distance.
Rotate the knob to zoom.

If Popup is off, the process must not call WalControl and must not hide HMI.

GPS is the OEM fused dead-reckoning feed maps already use (`PosReal.DNAVIPos`).
Open the OEM map once after boot so NavigationPositioning is alive. Fallback
file `/fs/sda0/radar/fix.txt` (`lat lon [heading]`) is used only if that attach
fails.

---

## 3. Update the speed-trap database

On the PC, run the CLI next to this README:

```
tools\speeduntrap-updater.exe
```

Pick a region, tick the states you drive, and let it download Bunda de Urso
(CC BY 4.0) plus Inmetro speeds. It writes **`points.txt` next to the exe**.

Copy that file onto the car:

```
tools\points.txt  →  /fs/sda0/radar/points.txt
```

No reboot. The next start of `speeduntrap` loads it. Rust sources for the CLI
are in `tools/speeduntrap-updater/`.

Do not invent coordinates. Do not ship Bunda de Urso’s fat `fontes` / documents.

---

## 4. Update the map tiles

The HU opens **one** file: `hu/radar/map.bin` (format `RMAP1`).

```
tools\speeduntrap-map-updater.exe
```

Same region/state menus. It downloads Geofabrik extracts, clips them to the
selected states, and writes **`map.bin` next to the exe**. Copy that file to
`/fs/sda0/radar/map.bin` and restart `speeduntrap`.

Rust sources: `tools/speeduntrap-map-updater/`.

---

## 5. Preview on a PC (no car)

Same 1280×480 overlay. WASD drives at an exaggerated speed.

```
py -3 tools\pc_radar_emu\server.py
```

Browser: http://127.0.0.1:8765/  
`M` hides the HUD, `O` three times restores it, `+/-` changes Range, mouse
wheel zooms. Detection uses `hu/radar/points.txt` (or `data/packs/hu_points.txt`
if present).

---

## 6. Rebuild the QNX binary (optional)

Prebuilt `hu/speeduntrap` is enough to install. To compile:

- QNX 6.5.0 SDP on Windows (`C:\QNX650`).
- Shared libs from an NBT dump (`libKD`, `libEGL`, `libGLESv2_CM`, `libscreen`,
  `libsys_dsi_servicebroker`, `liba2i_client`). Set `HU_DUMP` to that dump's
  `fs/sda0` folder (no default path is baked in).

```
set HU_DUMP=D:\path\to\fs\sda0
poc\build_speeduntrap.cmd
copy poc\speeduntrap hu\speeduntrap
```

Sources:

```
speeduntrap_rhmi.c   ConnectedDrive / SAS / RHMI
speeduntrap_core.c   detector + overlay loop
speeduntrap_gps.c    PosReal.DNAVIPos
speeduntrap_map.c    RMAP1 reader
speeduntrap_ui.c     CID HUD (DSEG14 + Michroma, baked in radar_fonts.h)
speeduntrap_display.c  KD/EGL + WalControl
speeduntrap_input.c  ZBE / CCS (observe only)
speeduntrap_cm.c / speeduntrap_am.c / speeduntrap_chime.c
```

`poc/qnx_cert.h` is a **self-signed SAS client cert** for this app (“Hello World
App” / Rogue Root CA). It is not an OEM BMW secret. You need it to compile. Also a patched ConnectedDrive is needed in other for this app to work.

---

## Layout

```
hu/                  copy this onto /fs/sda0
speeduntrap/         QNX sources + build script
tools/               updater exes, Rust crates, PC emulator
fonts/               DSEG14 + Michroma used to bake radar_fonts.h
```

---

## Do not

- Do not slay HmiMain3D.
- Do not copy Bunda de Urso collector / schema / web code onto the HU.
- Do not sell this software.

If something wedges the overlay: `slay speeduntrap` then start it again. One
Ctrl+C from SSH restores HMI.
