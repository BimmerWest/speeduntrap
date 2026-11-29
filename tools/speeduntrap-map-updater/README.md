# Map tiles (OpenStreetMap)

The car never opens a PBF. You cut OSM once on the PC, pack `map.bin`,
and copy that single file to `/fs/sda0/radar/map.bin`.

From the repo:

```
tools\speeduntrap-map-updater.exe
```

Pick a region and the states you drive. The CLI downloads Geofabrik extracts,
clips them, and writes `map.bin` next to the exe.

Road data is © OpenStreetMap contributors, ODbL 1.0.
