use crate::inmetro::{speeds_from_faixas, InmetroRec};
use crate::parse::{
    sentido_key, street_key, unique_speed, via_aliases, CLOSE_MARGIN, KM_TOL,
};
use crate::point::Point;
use crate::text::fold;
use std::collections::{HashMap, HashSet};

pub struct Stats {
    pub filled_speed: u32,
    pub filled_fab: u32,
    pub filled_model: u32,
    pub filled_heading: u32,
    pub filled_street: u32,
    pub filled_serial: u32,
    pub matched: u32,
    pub ambiguous: u32,
    pub touched: u32,
}

impl Default for Stats {
    fn default() -> Self {
        Self {
            filled_speed: 0,
            filled_fab: 0,
            filled_model: 0,
            filled_heading: 0,
            filled_street: 0,
            filled_serial: 0,
            matched: 0,
            ambiguous: 0,
            touched: 0,
        }
    }
}

fn missing_speed(p: &Point) -> bool {
    matches!(p.vel_leves, None | Some(0))
}

fn missing_fab(p: &Point) -> bool {
    p.equipamentos
        .first()
        .and_then(|e| e.fabricante.as_deref())
        .filter(|s| !s.is_empty() && *s != "-")
        .is_none()
}

fn missing_model(p: &Point) -> bool {
    p.equipamentos
        .first()
        .and_then(|e| e.modelo.as_deref())
        .filter(|s| !s.is_empty() && *s != "-")
        .is_none()
}

fn fill_speed(p: &mut Point, speed: i32, stats: &mut Stats) -> bool {
    if !missing_speed(p) {
        return false;
    }
    p.vel_leves = Some(speed);
    stats.filled_speed += 1;
    if matches!(p.vel_pesados, None | Some(0)) {
        p.vel_pesados = Some(speed);
    }
    for f in &mut p.faixas {
        if matches!(f.leves, None | Some(0)) {
            f.leves = Some(speed);
        }
    }
    true
}

fn series_identity(serial: &str) -> (Option<String>, Option<String>) {
    let compact = fold(serial).replace(' ', "");
    if compact.is_empty()
        || ["NI", "N/I", "-", "NULL", "NONE"].contains(&compact.as_str())
    {
        return (None, None);
    }
    let prefixes = [
        ("FSCII", "Fiscal Tecnologia", Some("FSC II")),
        ("FSC110", "Fiscal Tecnologia", Some("FSC110")),
        ("FSC", "Fiscal Tecnologia", Some("FSC")),
        ("BRI", "Brascontrol", None),
    ];
    for (prefix, fab, model) in prefixes {
        if compact.starts_with(prefix) {
            return (
                Some(fab.to_string()),
                Some(model.unwrap_or(serial).to_string()),
            );
        }
    }
    (None, Some(serial.to_string()))
}

fn fill_identity(p: &mut Point, rec: &InmetroRec, stats: &mut Stats) -> bool {
    let mut fab = None;
    let mut model = None;
    for ser in &rec.series {
        let (f, m) = series_identity(ser);
        if fab.is_none() {
            fab = f;
        }
        if model.is_none() {
            model = m;
        }
        if fab.is_some() && model.is_some() {
            break;
        }
    }
    let mut changed = false;
    if missing_fab(p) {
        if let Some(f) = fab {
            p.equip_mut().fabricante = Some(f);
            stats.filled_fab += 1;
            changed = true;
        }
    }
    if missing_model(p) {
        if let Some(m) = model {
            p.equip_mut().modelo = Some(m);
            stats.filled_model += 1;
            changed = true;
        }
    }
    changed
}

fn point_sent(p: &Point) -> String {
    sentido_key(&p.sentidos.join(" "))
}

fn twin_aliases(p: &Point) -> (String, Vec<String>) {
    let uf = fold(&p.uf);
    let mut aliases = via_aliases(p.via.as_deref().unwrap_or(""), Some(&uf));
    if aliases.is_empty() {
        if let Some(via) = p.via.as_deref() {
            let f = fold(via);
            if !f.is_empty() {
                aliases.push(f);
            }
        }
    }
    (uf, aliases)
}

pub fn apply_twins(rows: &mut [Point]) -> Stats {
    let mut index: HashMap<(String, String), Vec<(f64, usize)>> = HashMap::new();
    for (i, row) in rows.iter().enumerate() {
        let (uf, aliases) = twin_aliases(row);
        let Some(km) = row.km else { continue };
        if uf.is_empty() || uf == "TEST" {
            continue;
        }
        for via in aliases {
            index.entry((uf.clone(), via)).or_default().push((km, i));
        }
    }
    let mut stats = Stats::default();
    let mut touched = HashSet::new();
    for i in 0..rows.len() {
        if !rows[i].has_coords() {
            continue;
        }
        if fold(&rows[i].uf) == "TEST" {
            continue;
        }
        let (uf, aliases) = twin_aliases(&rows[i]);
        let Some(km) = rows[i].km else { continue };
        let mut donors = Vec::new();
        let mut seen = HashSet::new();
        for via in &aliases {
            if let Some(list) = index.get(&(uf.clone(), via.clone())) {
                for (dkm, j) in list {
                    if *j == i || !seen.insert(*j) {
                        continue;
                    }
                    if (dkm - km).abs() <= KM_TOL {
                        donors.push(*j);
                    }
                }
            }
        }
        if donors.is_empty() {
            continue;
        }
        let speeds: Vec<i32> = donors
            .iter()
            .filter_map(|&j| rows[j].vel_leves.filter(|&v| v > 0))
            .collect();
        let mut changed = false;
        if let Some(speed) = unique_speed(&speeds) {
            changed = fill_speed(&mut rows[i], speed, &mut stats);
        }
        let fabs: Vec<String> = donors
            .iter()
            .filter_map(|&j| rows[j].equipamentos.first()?.fabricante.clone())
            .filter(|s| s != "-" && !s.is_empty())
            .collect();
        let models: Vec<String> = donors
            .iter()
            .filter_map(|&j| rows[j].equipamentos.first()?.modelo.clone())
            .filter(|s| s != "-" && !s.is_empty())
            .collect();
        if missing_fab(&rows[i]) {
            let set: HashSet<&String> = fabs.iter().collect();
            if set.len() == 1 {
                rows[i].equip_mut().fabricante = fabs.first().cloned();
                stats.filled_fab += 1;
                changed = true;
            }
        }
        if missing_model(&rows[i]) {
            let set: HashSet<&String> = models.iter().collect();
            if set.len() == 1 {
                rows[i].equip_mut().modelo = models.first().cloned();
                stats.filled_model += 1;
                changed = true;
            }
        }
        if changed {
            touched.insert(i);
        }
    }
    stats.touched = touched.len() as u32;
    stats
}

pub fn apply_inmetro(rows: &mut [Point], inmetro: &[InmetroRec]) -> Stats {
    let mut index: HashMap<(String, String), Vec<usize>> = HashMap::new();
    for (i, row) in rows.iter().enumerate() {
        let uf = fold(&row.uf);
        if uf.is_empty() || uf == "TEST" || !row.has_coords() {
            continue;
        }
        let mut aliases = via_aliases(row.via.as_deref().unwrap_or(""), Some(&uf));
        if aliases.is_empty() {
            if let Some(via) = row.via.as_deref() {
                let f = fold(via).replace(' ', "_");
                if !f.is_empty() {
                    aliases.push(f);
                }
            }
        }
        for via in aliases {
            index.entry((uf.clone(), via)).or_default().push(i);
        }
    }

    let mut stats = Stats::default();
    let mut touched = HashSet::new();

    for rec in inmetro {
        if rec.vias.is_empty() || rec.km.is_none() {
            continue;
        }
        let km = rec.km.unwrap();
        let mut cands: Vec<(f64, usize)> = Vec::new();
        let mut seen = HashSet::new();
        for via in &rec.vias {
            if let Some(list) = index.get(&(rec.uf.clone(), via.clone())) {
                for &i in list {
                    if !seen.insert(i) {
                        continue;
                    }
                    if let Some(pkm) = rows[i].km {
                        let d = (pkm - km).abs();
                        if d <= KM_TOL {
                            cands.push((d, i));
                        }
                    }
                }
            }
        }
        if cands.is_empty() {
            continue;
        }
        let sent_set: HashSet<&String> = rec.sents.iter().collect();
        let sent = if sent_set.len() == 1 {
            rec.sents[0].clone()
        } else {
            String::new()
        };
        if !sent.is_empty() {
            let tagged: Vec<(f64, usize)> = cands
                .iter()
                .copied()
                .filter(|&(_, i)| {
                    let s = point_sent(&rows[i]);
                    s.is_empty() || s == sent
                })
                .collect();
            if !tagged.is_empty() {
                cands = tagged;
            }
        }
        cands.sort_by(|a, b| a.0.partial_cmp(&b.0).unwrap());
        let (best_d, mut best_i) = cands[0];
        let mut identity_ok = true;
        if cands.len() > 1 && cands[1].0 <= best_d + CLOSE_MARGIN {
            if !sent.is_empty() {
                let exact: Vec<(f64, usize)> = cands
                    .iter()
                    .copied()
                    .filter(|&(_, i)| point_sent(&rows[i]) == sent)
                    .collect();
                if exact.len() == 1 {
                    best_i = exact[0].1;
                } else {
                    identity_ok = false;
                }
            } else {
                identity_ok = false;
            }
        }
        let mut speed = unique_speed(&speeds_from_faixas(&rec.faixas, &sent));
        if speed.is_none() {
            speed = unique_speed(&speeds_from_faixas(&rec.faixas, ""));
        }
        if !identity_ok {
            stats.ambiguous += 1;
            if let Some(speed) = speed {
                for &(_, i) in &cands {
                    if fill_speed(&mut rows[i], speed, &mut stats) {
                        touched.insert(i);
                    }
                }
            }
            continue;
        }
        stats.matched += 1;
        let mut changed = false;
        if let Some(speed) = speed {
            changed = fill_speed(&mut rows[best_i], speed, &mut stats);
        }
        changed = fill_identity(&mut rows[best_i], rec, &mut stats) || changed;
        if point_sent(&rows[best_i]).is_empty() && !sent.is_empty() {
            let label = match sent.as_str() {
                "N" => Some("norte"),
                "E" => Some("leste"),
                "S" => Some("sul"),
                "W" => Some("oeste"),
                "C" => Some("crescente"),
                "D" => Some("decrescente"),
                _ => None,
            };
            if let Some(label) = label {
                rows[best_i].sentidos = vec![label.to_string()];
                stats.filled_heading += 1;
                changed = true;
            }
        }
        if changed {
            touched.insert(best_i);
        }
    }

    let mut serial_map: HashMap<String, &InmetroRec> = HashMap::new();
    for rec in inmetro {
        for ser in &rec.series {
            let key = fold(ser).replace(' ', "");
            if key.is_empty() || ["NI", "N/I", "-", "NULL", "NONE"].contains(&key.as_str()) {
                continue;
            }
            serial_map.entry(key).or_insert(rec);
        }
    }
    for i in 0..rows.len() {
        let ser = rows[i]
            .equipamentos
            .first()
            .and_then(|e| e.numero_serie.clone())
            .map(|s| fold(&s).replace(' ', ""))
            .unwrap_or_default();
        if ser.is_empty() {
            continue;
        }
        let Some(rec) = serial_map.get(&ser) else {
            continue;
        };
        let speed = unique_speed(&speeds_from_faixas(&rec.faixas, ""));
        let mut changed = false;
        if let Some(speed) = speed {
            changed = fill_speed(&mut rows[i], speed, &mut stats);
        }
        changed = fill_identity(&mut rows[i], rec, &mut stats) || changed;
        if changed {
            stats.filled_serial += 1;
            touched.insert(i);
        }
    }

    let mut named: HashMap<(String, String), Vec<(String, usize)>> = HashMap::new();
    for (i, row) in rows.iter().enumerate() {
        let uf = fold(&row.uf);
        let mun = fold(&row.municipio);
        let key = street_key(row.via.as_deref().unwrap_or(""));
        if uf.is_empty() || uf == "TEST" || mun.is_empty() || key.len() < 8 {
            continue;
        }
        if !via_aliases(row.via.as_deref().unwrap_or(""), Some(&uf)).is_empty() {
            continue;
        }
        named.entry((uf, mun)).or_default().push((key, i));
    }
    for rec in inmetro {
        if !rec.vias.is_empty() && rec.km.is_some() {
            continue;
        }
        if rec.street.len() < 8 {
            continue;
        }
        let mut hits = Vec::new();
        if let Some(list) = named.get(&(rec.uf.clone(), rec.municipio.clone())) {
            for (via_key, i) in list {
                if rec.street.contains(via_key) || via_key.contains(&rec.street) {
                    hits.push(*i);
                }
            }
        }
        hits.dedup();
        if hits.len() != 1 {
            continue;
        }
        let Some(speed) = unique_speed(&speeds_from_faixas(&rec.faixas, "")) else {
            continue;
        };
        let i = hits[0];
        let mut changed = fill_speed(&mut rows[i], speed, &mut stats);
        changed = fill_identity(&mut rows[i], rec, &mut stats) || changed;
        if changed {
            stats.filled_street += 1;
            touched.insert(i);
        }
    }

    stats.touched = touched.len() as u32;
    stats
}
