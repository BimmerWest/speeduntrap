use crate::http::get_json;
use crate::point::{Equip, Faixa, Point};
use anyhow::{bail, Result};
use reqwest::blocking::Client;
use serde_json::{json, Value};
use std::collections::HashSet;
use std::thread;
use std::time::Duration;

const API: &str = "https://servidor3.lucas.inf.br/openclaw/radar/api.pse";

fn as_str(v: &Value) -> Option<&str> {
    v.as_str().map(str::trim).filter(|s| !s.is_empty())
}

fn as_f64(v: &Value) -> Option<f64> {
    v.as_f64()
        .or_else(|| v.as_i64().map(|n| n as f64))
        .or_else(|| as_str(v).and_then(|s| s.replace(',', ".").parse().ok()))
}

fn as_i32_speed(v: Option<f64>) -> Option<i32> {
    v.filter(|n| *n > 0.0).map(|n| n.round() as i32)
}

fn speed_for(limites: &[Value], faixa_id: Option<&str>, categoria: &str) -> Option<f64> {
    let mut hits = Vec::new();
    for row in limites {
        if row.get("categoria_veiculo").and_then(as_str) != Some(categoria) {
            continue;
        }
        if let Some(want) = faixa_id {
            let got = row.get("faixa_id");
            if got.is_some() && !got.unwrap().is_null() && as_str(got.unwrap()) != Some(want) {
                if got.and_then(Value::as_i64).map(|n| n.to_string()) != Some(want.to_string()) {
                    continue;
                }
            }
        }
        if let Some(kmh) = row.get("velocidade_kmh").and_then(as_f64) {
            hits.push(kmh);
        }
    }
    if hits.is_empty() {
        return None;
    }
    let first = hits[0];
    if hits.iter().all(|h| (*h - first).abs() < f64::EPSILON) {
        Some(first)
    } else {
        None
    }
}

fn best_speed(limites: &[Value], faixa_id: Option<&str>) -> Option<i32> {
    for cat in ["leves", "geral", "pesados"] {
        if let Some(v) = as_i32_speed(speed_for(limites, faixa_id, cat)) {
            return Some(v);
        }
    }
    None
}

fn via_label(via: &Value) -> Option<String> {
    if via.is_string() {
        return as_str(via).map(str::to_string);
    }
    for key in ["codigo", "nome"] {
        if let Some(s) = via.get(key).and_then(as_str) {
            return Some(s.to_string());
        }
    }
    None
}

fn endereco_label(endereco: &Value) -> Option<String> {
    if let Some(s) = as_str(endereco) {
        return Some(s.to_string());
    }
    let obj = endereco.as_object()?;
    let mut parts = Vec::new();
    for key in ["logradouro", "via", "rua", "nome", "texto", "completo"] {
        if let Some(s) = obj.get(key).and_then(as_str) {
            parts.push(s);
        }
    }
    if parts.is_empty() {
        None
    } else {
        Some(parts.join(" "))
    }
}

fn uniq(values: impl Iterator<Item = String>) -> Vec<String> {
    let mut out = Vec::new();
    for v in values {
        if !out.contains(&v) {
            out.push(v);
        }
    }
    out
}

pub fn slim_point(raw: &Value) -> Point {
    let loc = raw.get("localizacao").cloned().unwrap_or(json!({}));
    let via = loc.get("via").cloned().unwrap_or(json!({}));
    let limites = raw
        .get("limites_velocidade")
        .and_then(Value::as_array)
        .cloned()
        .unwrap_or_default();
    let empty: Vec<Value> = Vec::new();
    let faixas_raw = raw.get("faixas").and_then(Value::as_array).unwrap_or(&empty);
    let mut faixas = Vec::new();
    for faixa in faixas_raw {
        let fid = faixa.get("id").and_then(as_str);
        faixas.push(Faixa {
            sentido: faixa.get("sentido").and_then(as_str).map(str::to_string),
            leves: best_speed(&limites, fid),
        });
    }
    let eqs_raw = raw
        .get("equipamentos")
        .and_then(Value::as_array)
        .cloned()
        .unwrap_or_default();
    let equipamentos = eqs_raw
        .iter()
        .map(|eq| Equip {
            fabricante: eq.get("fabricante").and_then(as_str).map(str::to_string),
            modelo: eq.get("modelo").and_then(as_str).map(str::to_string),
            numero_serie: eq.get("numero_serie").and_then(as_str).map(str::to_string),
        })
        .collect();
    let lat = loc.get("latitude").and_then(as_f64);
    let lon = loc.get("longitude").and_then(as_f64);
    let uf = loc
        .get("uf")
        .and_then(as_str)
        .or_else(|| raw.get("uf").and_then(as_str))
        .unwrap_or("")
        .to_string();
    Point {
        id: raw.get("id").and_then(as_str).unwrap_or("").to_string(),
        lat,
        lon,
        has_gps: lat.is_some() && lon.is_some(),
        uf,
        municipio: loc
            .get("municipio")
            .and_then(as_str)
            .unwrap_or("")
            .to_string(),
        via: via_label(&via).or_else(|| endereco_label(loc.get("endereco").unwrap_or(&Value::Null))),
        km: loc.get("km").and_then(as_f64),
        sentidos: uniq(faixas.iter().filter_map(|f| f.sentido.clone())),
        vel_leves: best_speed(&limites, None),
        vel_pesados: as_i32_speed(speed_for(&limites, None, "pesados")),
        faixas,
        equipamentos,
    }
}

fn cursor_to_string(v: &Value) -> Option<String> {
    if v.is_null() {
        return None;
    }
    if let Some(s) = v.as_str() {
        return Some(s.to_string());
    }
    if let Some(n) = v.as_i64() {
        return Some(n.to_string());
    }
    if let Some(n) = v.as_u64() {
        return Some(n.to_string());
    }
    Some(v.to_string())
}

pub fn fetch_uf(http: &Client, uf: &str) -> Result<Vec<Point>> {
    let mut points = Vec::new();
    let mut seen = HashSet::new();
    let mut cursor: Option<String> = None;
    let mut page = 0u32;
    loop {
        let mut url = format!(
            "{API}?rota=/api/v1/radares/busca&formato=json&limite=200&uf={}",
            uf.to_uppercase()
        );
        if let Some(c) = &cursor {
            url.push_str("&cursor=");
            url.push_str(&urlencoding_lite(c));
        }
        let data = match get_json(http, &url) {
            Ok(v) => v,
            Err(err) => {
                if points.is_empty() {
                    return Err(err);
                }
                eprintln!(
                    "  Bunda {uf} stopped after {} points: {err:#}",
                    points.len()
                );
                break;
            }
        };
        if data.get("sucesso") == Some(&json!(false)) {
            bail!(
                "Bunda API sucesso=false: {}",
                data.get("erro").and_then(Value::as_str).unwrap_or("?")
            );
        }
        let resultado = data.get("resultado").cloned().unwrap_or(json!({}));
        let pontos = resultado
            .get("pontos")
            .and_then(Value::as_array)
            .cloned()
            .unwrap_or_default();
        page += 1;
        let mut added = 0;
        for raw in &pontos {
            let p = slim_point(raw);
            if p.id.is_empty() || !seen.insert(p.id.clone()) {
                continue;
            }
            points.push(p);
            added += 1;
        }
        println!(
            "  Bunda {uf} page {page:>3}  +{added:<4}  total {}",
            points.len()
        );
        cursor = resultado.get("proximo_cursor").and_then(cursor_to_string);
        if cursor.is_none() {
            break;
        }
        thread::sleep(Duration::from_millis(1500));
    }
    Ok(points)
}

fn urlencoding_lite(s: &str) -> String {
    let mut out = String::new();
    for b in s.bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                out.push(b as char)
            }
            _ => out.push_str(&format!("%{b:02X}")),
        }
    }
    out
}
