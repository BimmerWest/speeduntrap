use crate::http::get_bytes;
use reqwest::blocking::Client;
use crate::parse::{parse_km, sentido_key, street_key, via_aliases};
use crate::text::fold;
use anyhow::Result;
use serde_json::Value;

const BASE: &str = "https://servicos.rbmlq.gov.br/dados-abertos";

#[derive(Clone, Debug)]
#[allow(dead_code)]
pub struct InmetroFaixa {
    pub sent: String,
    pub vel: Option<i32>,
    pub serie: String,
}

#[derive(Clone, Debug)]
#[allow(dead_code)]
pub struct InmetroRec {
    pub uf: String,
    pub municipio: String,
    pub vias: Vec<String>,
    pub km: Option<f64>,
    pub sents: Vec<String>,
    pub series: Vec<String>,
    pub faixas: Vec<InmetroFaixa>,
    pub when: i32,
    pub loc: String,
    pub street: String,
}

fn parse_vel(v: &Value) -> Option<i32> {
    let n = if let Some(s) = v.as_str() {
        s.replace(',', ".").parse::<f64>().ok()?
    } else {
        v.as_f64().or_else(|| v.as_i64().map(|n| n as f64))?
    };
    let i = n.round() as i32;
    (10..=160).contains(&i).then_some(i)
}

fn date_key(s: &str) -> i32 {
    let t = s.trim();
    if t.len() >= 10 && t.as_bytes().get(2) == Some(&b'/') {
        let d: i32 = t[0..2].parse().unwrap_or(0);
        let m: i32 = t[3..5].parse().unwrap_or(0);
        let y: i32 = t[6..10].parse().unwrap_or(0);
        return y * 10000 + m * 100 + d;
    }
    if t.len() >= 10 && t.as_bytes().get(4) == Some(&b'-') {
        let y: i32 = t[0..4].parse().unwrap_or(0);
        let m: i32 = t[5..7].parse().unwrap_or(0);
        let d: i32 = t[8..10].parse().unwrap_or(0);
        return y * 10000 + m * 100 + d;
    }
    0
}

pub fn parse_records(uf_hint: &str, bytes: &[u8]) -> Result<Vec<InmetroRec>> {
    let payload: Value = serde_json::from_slice(bytes)?;
    let Some(list) = payload.as_array() else {
        anyhow::bail!("Inmetro {uf_hint}: not a JSON list");
    };
    let mut recs = Vec::new();
    for raw in list {
        let Some(obj) = raw.as_object() else {
            continue;
        };
        let tipo = fold(obj.get("TipoMedidor").and_then(Value::as_str).unwrap_or(""));
        if tipo.contains("MOVEL") {
            continue;
        }
        let uf = fold(
            obj.get("SiglaUf")
                .and_then(Value::as_str)
                .unwrap_or(uf_hint),
        );
        let loc = obj
            .get("LocalVerificacao")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_string();
        if uf.is_empty() || loc.is_empty() {
            continue;
        }
        let faixas_raw = obj
            .get("Faixas")
            .and_then(Value::as_array)
            .cloned()
            .unwrap_or_default();
        let mut faixas = Vec::new();
        let mut sents = Vec::new();
        let mut series = Vec::new();
        for fx in &faixas_raw {
            let sent = sentido_key(fx.get("Sentido").and_then(Value::as_str).unwrap_or(""));
            if !sent.is_empty() {
                sents.push(sent.clone());
            }
            let serie = fx
                .get("NumeroSerie")
                .and_then(Value::as_str)
                .unwrap_or("")
                .trim()
                .to_string();
            if !serie.is_empty() {
                series.push(serie.clone());
            }
            faixas.push(InmetroFaixa {
                sent,
                vel: fx.get("VelocidadeNominal").and_then(parse_vel),
                serie,
            });
        }
        recs.push(InmetroRec {
            uf: uf.clone(),
            municipio: fold(obj.get("Municipio").and_then(Value::as_str).unwrap_or("")),
            vias: via_aliases(&loc, Some(&uf)),
            km: parse_km(&loc),
            sents,
            series,
            faixas,
            when: date_key(
                obj.get("DataUltimaVerificacao")
                    .and_then(Value::as_str)
                    .unwrap_or(""),
            ),
            loc,
            street: street_key(
                obj.get("LocalVerificacao")
                    .and_then(Value::as_str)
                    .unwrap_or(""),
            ),
        });
    }
    recs.sort_by(|a, b| b.when.cmp(&a.when));
    Ok(recs)
}

pub fn fetch_uf(http: &Client, uf: &str) -> Result<Vec<InmetroRec>> {
    let url = format!("{BASE}/{}/medidores.json", uf.to_uppercase());
    println!("  Inmetro GET {url}");
    let bytes = get_bytes(http, &url)?;
    let recs = parse_records(uf, &bytes)?;
    println!("  Inmetro {uf} records {}", recs.len());
    Ok(recs)
}

pub fn speeds_from_faixas(faixas: &[InmetroFaixa], want_sent: &str) -> Vec<i32> {
    let mut vels = Vec::new();
    for fx in faixas {
        if !want_sent.is_empty() && !fx.sent.is_empty() && fx.sent != want_sent {
            continue;
        }
        if let Some(v) = fx.vel {
            vels.push(v);
        }
    }
    vels
}
