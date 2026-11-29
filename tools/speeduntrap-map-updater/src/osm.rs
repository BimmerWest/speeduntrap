use crate::bbox::{self, BBox};
use anyhow::{Context, Result};
use osmpbf::{Element, ElementReader};
use std::collections::{HashMap, HashSet};
use std::path::Path;

pub const KIND_LO: u8 = 0;
pub const KIND_AR: u8 = 1;
pub const KIND_HW: u8 = 2;
pub const KIND_WATER_LINE: u8 = 8;
pub const KIND_WATER_POLY: u8 = 9;

#[derive(Clone)]
pub struct WayRec {
    pub kind: u8,
    pub nodes: Vec<i64>,
}

fn classify(tags: impl Iterator<Item = (impl AsRef<str>, impl AsRef<str>)>) -> Option<u8> {
    let mut highway = None;
    let mut natural = None;
    let mut landuse = None;
    let mut waterway = None;
    let mut water = false;
    for (k, v) in tags {
        match k.as_ref() {
            "highway" => highway = Some(v.as_ref().to_string()),
            "natural" => natural = Some(v.as_ref().to_string()),
            "landuse" => landuse = Some(v.as_ref().to_string()),
            "waterway" => waterway = Some(v.as_ref().to_string()),
            "water" => water = true,
            _ => {}
        }
    }
    if let Some(hw) = highway.as_deref() {
        return match hw {
            "motorway" | "motorway_link" | "trunk" | "trunk_link" => Some(KIND_HW),
            "primary" | "primary_link" | "secondary" | "secondary_link" => Some(KIND_AR),
            "tertiary" | "tertiary_link" | "unclassified" | "residential" | "living_street" => {
                Some(KIND_LO)
            }
            _ => None,
        };
    }
    let nat = natural.as_deref().unwrap_or("");
    let lu = landuse.as_deref().unwrap_or("");
    let ww = waterway.as_deref().unwrap_or("");
    if matches!(nat, "water" | "bay" | "pond" | "lake")
        || matches!(lu, "reservoir" | "basin")
        || matches!(ww, "riverbank" | "dock")
        || (water && nat != "coastline")
    {
        return Some(KIND_WATER_POLY);
    }
    match ww {
        "river" | "canal" => Some(KIND_WATER_LINE),
        "stream" => None,
        _ => None,
    }
}

fn take_node(id: i64, lat: f64, lon: f64, needed: &HashSet<i64>, boxes: &[BBox], nodes: &mut HashMap<i64, (f64, f64)>) {
    if !needed.contains(&id) {
        return;
    }
    if !boxes.is_empty() && !bbox::contains(boxes, lat, lon) {
        return;
    }
    nodes.insert(id, (lon, lat));
}

pub fn load_pbf(path: &Path, boxes: &[BBox]) -> Result<(Vec<WayRec>, HashMap<i64, (f64, f64)>)> {
    println!("  pass 1 ways {}", path.file_name().unwrap().to_string_lossy());
    let reader = ElementReader::from_path(path).with_context(|| format!("open {}", path.display()))?;
    let mut ways = Vec::new();
    let mut needed = HashSet::new();
    let mut n_ways = 0u64;
    reader.for_each(|element| {
        if let Element::Way(way) = element {
            n_ways += 1;
            if n_ways % 400_000 == 0 {
                eprintln!("    ways {n_ways}  kept {}", ways.len());
            }
            let Some(kind) = classify(way.tags()) else {
                return;
            };
            let refs: Vec<i64> = way.refs().collect();
            if refs.len() < 2 {
                return;
            }
            for id in &refs {
                needed.insert(*id);
            }
            ways.push(WayRec { kind, nodes: refs });
        }
    })?;
    println!("    kept {} ways  {} node ids", ways.len(), needed.len());

    println!("  pass 2 nodes");
    let reader = ElementReader::from_path(path)?;
    let mut nodes = HashMap::with_capacity(needed.len().min(4_000_000));
    let mut n_nodes = 0u64;
    reader.for_each(|element| {
        match element {
            Element::DenseNode(n) => {
                n_nodes += 1;
                if n_nodes % 2_000_000 == 0 {
                    eprintln!("    nodes {n_nodes}  stored {}", nodes.len());
                }
                take_node(n.id, n.lat(), n.lon(), &needed, boxes, &mut nodes);
            }
            Element::Node(n) => {
                n_nodes += 1;
                take_node(n.id(), n.lat(), n.lon(), &needed, boxes, &mut nodes);
            }
            _ => {}
        }
    })?;
    println!("    stored {} / {} nodes", nodes.len(), needed.len());
    Ok((ways, nodes))
}

pub fn way_coords(nds: &[i64], nodes: &HashMap<i64, (f64, f64)>) -> Vec<(f64, f64)> {
    let mut out = Vec::new();
    for id in nds {
        match nodes.get(id) {
            Some(&(lon, lat)) => out.push((lon, lat)),
            None => {
                if !out.is_empty() {
                    break;
                }
            }
        }
    }
    out
}
