mod bunda;
mod http;
mod inmetro;
mod merge;
mod pack;
mod parse;
mod point;
mod regions;
mod text;

use anyhow::Result;
use console::{style, Term};
use dialoguer::{theme::ColorfulTheme, Confirm, MultiSelect, Select};
use regions::REGIONS;
use std::collections::BTreeSet;
use std::env;
use std::path::{Path, PathBuf};
use std::thread;
use std::time::Duration;

fn default_out() -> PathBuf {
    env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(|d| d.join("points.txt")))
        .unwrap_or_else(|| PathBuf::from("points.txt"))
}

fn banner(term: &Term, selected: &BTreeSet<String>) -> Result<()> {
    term.clear_screen()?;
    println!("{}", style("================================").cyan());
    println!("{}", style("  Speeduntrap database updater").cyan().bold());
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

fn build_database(term: &Term, selected: &BTreeSet<String>, out: &Path) -> Result<()> {
    if selected.is_empty() {
        println!("{}", style("No states selected.").red());
        Confirm::new()
            .with_prompt("Back to menu")
            .default(true)
            .interact()?;
        return Ok(());
    }
    banner(term, selected)?;
    println!("Downloading Bunda de Urso (CC BY 4.0) and Inmetro open data…");
    println!("Writing points.txt next to this program.");
    println!();

    let http = http::client()?;
    let mut points = Vec::new();
    let mut seen = BTreeSet::new();
    for uf in selected {
        println!("{}", style(format!("Bunda de Urso  {uf}")).bold());
        match bunda::fetch_uf(&http, uf) {
            Ok(batch) => {
                for p in batch {
                    if seen.insert(p.id.clone()) {
                        points.push(p);
                    }
                }
            }
            Err(err) => eprintln!("  Bunda {uf} failed: {err}"),
        }
        thread::sleep(Duration::from_secs(2));
    }

    let mut inmetro = Vec::new();
    for uf in selected {
        println!("{}", style(format!("Inmetro  {uf}")).bold());
        match inmetro::fetch_uf(&http, uf) {
            Ok(mut batch) => inmetro.append(&mut batch),
            Err(err) => eprintln!("  Inmetro {uf} skipped: {err}"),
        }
        thread::sleep(Duration::from_secs(1));
    }

    println!();
    println!("Merging…");
    let twins = merge::apply_twins(&mut points);
    println!(
        "  snapshot twins  speed={}  model={}  fab={}  touched={}",
        twins.filled_speed, twins.filled_model, twins.filled_fab, twins.touched
    );
    let im = merge::apply_inmetro(&mut points, &inmetro);
    println!(
        "  inmetro        speed={}  model={}  fab={}  matched={}  touched={}",
        im.filled_speed, im.filled_model, im.filled_fab, im.matched, im.touched
    );

    let kept = pack::write_points(out, &points)?;
    println!();
    println!(
        "{}",
        style(format!("Wrote {kept} GPS points to points.txt")).green().bold()
    );
    println!("Bunda de Urso data: CC BY 4.0 — https://servidor3.lucas.inf.br/openclaw/radar/");
    println!("Inmetro medidores: dados abertos RBMLQ");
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
            style("points.txt (same folder as this .exe)").dim()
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
        items.push("Create new points.txt database".into());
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
            if let Err(err) = build_database(&term, &selected, &out) {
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
