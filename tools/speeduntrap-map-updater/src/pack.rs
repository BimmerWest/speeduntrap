use crate::tile::{Geom, Tiles, TILE_DEG};
use anyhow::Result;
use std::fs::File;
use std::io::{Seek, SeekFrom, Write};
use std::path::Path;

const MAGIC: &[u8; 8] = b"RMAP1\0\0\0";

fn pack_geom(g: &Geom) -> Vec<u8> {
    let n = g.pts.len().min(1023) as u16;
    let mut buf = Vec::with_capacity(3 + n as usize * 8);
    buf.push(g.kind);
    buf.extend_from_slice(&n.to_le_bytes());
    for &(lon, lat) in g.pts.iter().take(n as usize) {
        buf.extend_from_slice(&lon.to_le_bytes());
        buf.extend_from_slice(&lat.to_le_bytes());
    }
    buf
}

fn pack_tile(geoms: &[Geom]) -> Vec<u8> {
    let n = geoms.len().min(65535) as u16;
    let mut buf = Vec::new();
    buf.extend_from_slice(&n.to_le_bytes());
    for g in geoms.iter().take(n as usize) {
        buf.extend(pack_geom(g));
    }
    buf
}

pub fn write_map_bin(path: &Path, tiles: &Tiles) -> Result<(usize, u64)> {
    let n = tiles.len() as u32;
    let deg_e6 = (TILE_DEG * 1e6).round() as u32;
    let header_len = 32u32;
    let index_len = n * 16;
    let data_off = header_len + index_len;

    let mut f = File::create(path)?;
    f.write_all(&vec![0u8; data_off as usize])?;

    let mut entries: Vec<(i32, i32, u32, u32)> = Vec::with_capacity(tiles.len());
    let mut off = data_off;
    for (i, ((tx, ty), geoms)) in tiles.iter().enumerate() {
        let blob = pack_tile(geoms);
        let len = blob.len() as u32;
        f.write_all(&blob)?;
        entries.push((*tx, *ty, off, len));
        off += len;
        if (i + 1) % 20_000 == 0 {
            eprintln!("  packed {}/{}  {:.1} MB", i + 1, n, off as f64 / 1e6);
        }
    }

    f.seek(SeekFrom::Start(0))?;
    f.write_all(MAGIC)?;
    f.write_all(&1u32.to_le_bytes())?;
    f.write_all(&deg_e6.to_le_bytes())?;
    f.write_all(&n.to_le_bytes())?;
    f.write_all(&header_len.to_le_bytes())?;
    f.write_all(&data_off.to_le_bytes())?;
    f.write_all(&0u32.to_le_bytes())?;
    for (tx, ty, o, ln) in &entries {
        f.write_all(&tx.to_le_bytes())?;
        f.write_all(&ty.to_le_bytes())?;
        f.write_all(&o.to_le_bytes())?;
        f.write_all(&ln.to_le_bytes())?;
    }
    f.flush()?;
    let size = f.metadata()?.len();
    Ok((tiles.len(), size))
}
