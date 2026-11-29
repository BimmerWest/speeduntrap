use crate::osm::{way_coords, WayRec};
use std::collections::{BTreeMap, HashMap};

pub const TILE_DEG: f64 = 0.02;
pub const MIN_M: f64 = 8.0;

#[derive(Clone)]
pub struct Geom {
    pub kind: u8,
    pub pts: Vec<(i32, i32)>,
}

pub type Tiles = BTreeMap<(i32, i32), Vec<Geom>>;

fn tile_xy(lat: f64, lon: f64) -> (i32, i32) {
    (
        (lon / TILE_DEG).floor() as i32,
        (lat / TILE_DEG).floor() as i32,
    )
}

fn tiles_along(coords: &[(f64, f64)]) -> Vec<(i32, i32)> {
    let mut out = Vec::new();
    let mut prev: Option<(i32, i32)> = None;
    for &(lon, lat) in coords {
        let t = tile_xy(lat, lon);
        if let Some((px, py)) = prev {
            let (tx, ty) = t;
            let steps = (tx - px).abs().max((ty - py).abs()).max(1);
            for i in 0..=steps {
                let x = px + (tx - px) * i / steps;
                let y = py + (ty - py) * i / steps;
                if out.last().copied() != Some((x, y)) {
                    out.push((x, y));
                }
            }
        } else {
            out.push(t);
        }
        prev = Some(t);
    }
    out
}

fn simplify(coords: &[(f64, f64)]) -> Vec<(f64, f64)> {
    if coords.len() <= 2 {
        return coords.to_vec();
    }
    let mut keep = Vec::with_capacity(coords.len());
    keep.push(coords[0]);
    let (mut plon, mut plat) = coords[0];
    for &(lon, lat) in &coords[1..coords.len() - 1] {
        let dlat = (lat - plat) * 111_320.0;
        let dlon = (lon - plon) * 111_320.0 * (lat.to_radians().cos()).max(0.2);
        if dlat * dlat + dlon * dlon >= MIN_M * MIN_M {
            keep.push((lon, lat));
            plon = lon;
            plat = lat;
        }
    }
    keep.push(*coords.last().unwrap());
    keep
}

fn to_e6(coords: &[(f64, f64)]) -> Vec<(i32, i32)> {
    coords
        .iter()
        .take(1023)
        .map(|&(lon, lat)| ((lon * 1e6).round() as i32, (lat * 1e6).round() as i32))
        .collect()
}

pub fn bucket_ways(tiles: &mut Tiles, ways: &[WayRec], nodes: &HashMap<i64, (f64, f64)>) {
    for way in ways {
        let mut coords = way_coords(&way.nodes, nodes);
        if coords.len() < 2 {
            continue;
        }
        coords = simplify(&coords);
        if coords.len() < 2 {
            continue;
        }
        let geom = Geom {
            kind: way.kind,
            pts: to_e6(&coords),
        };
        if geom.pts.len() < 2 {
            continue;
        }
        for t in tiles_along(&coords) {
            tiles.entry(t).or_default().push(geom.clone());
        }
    }
}
