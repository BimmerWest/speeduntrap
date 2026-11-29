mod bbox;
mod http;
mod osm;
mod pack;
mod regions;
mod tile;

use anyhow::Result;
use console::{style, Term};
use dialoguer::{theme::ColorfulTheme, Confirm, MultiSelect, Select};
use regions::REGIONS;
use std::collections::BTreeSet;
use std::env;
use std::path::{Path, PathBuf};

fn exe_dir() -> PathBuf {
    env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(|d| d.to_path_buf()))
        .unwrap_or_else(|| PathBuf::from("."))
}

fn default_out() -> PathBuf {
    exe_dir().join("map.bin")
}

fn banner(term: &Term, selected: &BTreeSet<String>) -> Result<()> {
    term.clear_screen()?;
    println!("{}", style("================================").cyan());
    println!("{}", style("  Speeduntrap map updater").cyan().bold());
    println!("{}", style("================================").cyan());
    println!();
    if selected.is_empty() {
        println!("Selected states: {}", style("(none)").dim());
    } else {
        let list: Vec<&String> = selected.iter().collect();
        println!(
            "Selected states: {}",
            style(list.iter().map(|s| s.as_str()).collect::<Vec<_>>().join(" ")).green()
        );
    }
    println!();
    Ok(())
}

fn region_checked(region_i: usize, selected: &BTreeSet<String>) -> usize {
    REGIONS[region_i]
        .states
        .iter()
        .filter(|s| selected.contains(s.uf))
        .count()
}

fn edit_region(term: &Term, theme: &ColorfulTheme, i: usize, selected: &mut BTreeSet<String>) -> Result<()> {
    let region = &REGIONS[i];
    banner(term, selected)?;
    println!("{} — space toggles, enter saves and goes back", style(region.name).bold());
    println!();
    let items: Vec<String> = region
        .states
        .iter()
        .map(|s| format!("{}  {}", s.uf, s.name))
        .collect();
    let defaults: Vec<bool> = region
        .states
        .iter()
        .map(|s| selected.contains(s.uf))
        .collect();
    let picked = MultiSelect::with_theme(theme)
        .items(&items)
        .defaults(&defaults)
        .interact()?;
    for s in region.states {
        selected.remove(s.uf);
    }
    for idx in picked {
        selected.insert(region.states[idx].uf.to_string());
    }
    Ok(())
}

fn build_map(term: &Term, selected: &BTreeSet<String>, out: &Path) -> Result<()> {
    if selected.is_empty() {
        println!("{}", style("No states selected.").red());
        Confirm::new()
            .with_prompt("Back to menu")
            .default(true)
            .interact()?;
        return Ok(());
    }
    banner(term, selected)?;
    let extracts = regions::regions_for_ufs(selected);
    println!("OpenStreetMap extracts from Geofabrik (ODbL):");
    for r in &extracts {
        println!("  {}  ({slug})", r.name, slug = r.slug);
    }
    println!();
    println!("Writing map.bin next to this program.");
    println!("This can take several minutes and a few GB of RAM.");
    println!();
    if !Confirm::new()
        .with_prompt("Download extracts and build map.bin?")
        .default(true)
        .interact()?
    {
        return Ok(());
    }

    let http = http::client()?;
    let dir = exe_dir();
    let boxes = bbox::union(selected.iter());
    let mut tiles = tile::Tiles::new();

    for region in extracts {
        let url = format!(
            "https://download.geofabrik.de/south-america/brazil/{}-latest.osm.pbf",
            region.slug
        );
        let pbf = dir.join(format!("{}-latest.osm.pbf", region.slug));
        println!("{}", style(format!("OSM  {}", region.name)).bold());
        match http::download_to(&http, &url, &pbf) {
            Ok(_) => {}
            Err(err) => {
                eprintln!("  download failed: {err}");
                continue;
            }
        }
        match osm::load_pbf(&pbf, &boxes) {
            Ok((ways, nodes)) => {
                println!("  tiling…");
                tile::bucket_ways(&mut tiles, &ways, &nodes);
                println!("  tiles so far {}", tiles.len());
            }
            Err(err) => eprintln!("  parse failed: {err:#}"),
        }
    }

    if tiles.is_empty() {
        println!("{}", style("No tiles produced.").red());
        Confirm::new()
            .with_prompt("Back to menu")
            .default(true)
            .interact()?;
        return Ok(());
    }

    println!();
    println!("Packing RMAP1…");
    let (n, bytes) = pack::write_map_bin(out, &tiles)?;
    println!();
    println!(
        "{}",
        style(format!(
            "Wrote {n} tiles ({:.1} MB) to map.bin",
            bytes as f64 / 1e6
        ))
        .green()
        .bold()
    );
    println!("Roads: © OpenStreetMap contributors (ODbL) — https://www.openstreetmap.org/copyright");
    println!("Copy map.bin to the HU as /fs/sda0/radar/map.bin");
    println!();
    Confirm::new()
        .with_prompt("Back to menu")
        .default(true)
        .interact()?;
    Ok(())
}

fn main() -> Result<()> {
    let theme = ColorfulTheme::default();
    let term = Term::stdout();
    let mut selected: BTreeSet<String> = BTreeSet::new();
    let out = default_out();

    loop {
        banner(&term, &selected)?;
        println!("Select a region, then check states. Repeat for other regions.");
        println!(
            "Space = check  ·  Enter = confirm  ·  output: {}",
            style("map.bin (same folder as this .exe)").dim()
        );
        println!();

        let mut items: Vec<String> = REGIONS
            .iter()
            .enumerate()
            .map(|(i, r)| {
                format!(
                    "{}  ({}/{})",
                    r.name,
                    region_checked(i, &selected),
                    r.states.len()
                )
            })
            .collect();
        items.push("Create new map.bin".into());
        items.push("Quit".into());

        let choice = Select::with_theme(&theme)
            .items(&items)
            .default(0)
            .interact()?;

        if choice < REGIONS.len() {
            edit_region(&term, &theme, choice, &mut selected)?;
            continue;
        }
        if choice == REGIONS.len() {
            if let Err(err) = build_map(&term, &selected, &out) {
                eprintln!("{}", style(format!("Failed: {err:#}")).red());
                Confirm::new()
                    .with_prompt("Back to menu")
                    .default(true)
                    .interact()?;
            }
            continue;
        }
        if Confirm::new()
            .with_prompt("Quit?")
            .default(false)
            .interact()?
        {
            break;
        }
    }
    Ok(())
}
