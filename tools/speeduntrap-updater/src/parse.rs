use crate::text::fold;
use regex::Regex;
use std::collections::HashSet;
use std::sync::LazyLock;

pub const KM_TOL: f64 = 0.25;
pub const CLOSE_MARGIN: f64 = 0.03;

static VIA_RE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"\b([A-Z]{2})\s*-?\s*(\d{1,4})\b").unwrap());
static SPA_RE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"\b(SPA|SPI|SPP)\s*-?\s*(\d{1,3})\s*[/-]\s*(\d{1,3})\b").unwrap());
static BR_STATE_RE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"\bBR\s*[/-]\s*([A-Z]{2})\s*-?\s*(\d{1,4})\b").unwrap());
static ROD_NUM_RE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"\bROD(?:OVIA)?\s+(\d{2,4})\b").unwrap());
static KM_RE: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(
        r"(?i)\bKMS?\s*[:\s]*(\d{1,4})(?:\s*([.,+])\s*(\d{1,4}))?(?:\s*-?\s*(?:METROS?|MTS|MT)\s*:?\s*(\d{1,3}))?",
    )
    .unwrap()
});
static KM_BARE: LazyLock<Regex> =
    LazyLock::new(|| Regex::new(r"\b(\d{1,3})\s*[,.]\s*(\d{3})\b").unwrap());
static DIGIT_VIA: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^\d{2,4}$").unwrap());
static D_KM: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(\d)KM\b").unwrap());
static KM_D: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\bKM(\d)").unwrap());
static STREET_NOISE: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(
        r"\b(AVENIDA|AV|RUA|R|RODOVIA|ROD|ESTRADA|EST|TRAVESSA|TV|PRACA|PCA|DEFRONTE|FRENTE|PROX|PROXIMO|OPOSTO|N|S/?N|FX|FAIXA|PISTA|KM|KMS)\b",
    )
    .unwrap()
});
static NON_ALNUM: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[^A-Z0-9 ]+").unwrap());
static WS: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+").unwrap());

static SKIP_VIA: LazyLock<HashSet<&'static str>> = LazyLock::new(|| {
    HashSet::from([
        "KM", "KMS", "FX", "MT", "MTS", "MS", "NS", "SN", "N", "S", "L", "O", "W", "E",
    ])
});

pub fn prepare_local(text: &str) -> String {
    let t = fold(text);
    let t = D_KM.replace_all(&t, "$1 KM");
    KM_D.replace_all(&t, "KM $1").into_owned()
}

fn parse_km_frac(whole: &str, frac: Option<&str>, sep: Option<&str>) -> f64 {
    let w: f64 = whole.parse().unwrap_or(0.0);
    let Some(frac) = frac.filter(|s| !s.is_empty()) else {
        return w;
    };
    if sep == Some("+") {
        return w + frac.parse::<f64>().unwrap_or(0.0) / 1000.0;
    }
    let mut meters = frac.to_string();
    while meters.len() < 3 {
        meters.push('0');
    }
    meters.truncate(3);
    w + meters.parse::<f64>().unwrap_or(0.0) / 1000.0
}

pub fn via_aliases(text: &str, uf: Option<&str>) -> Vec<String> {
    let t = prepare_local(text);
    let mut found = Vec::new();
    let mut add = |code: String| {
        if !code.is_empty() && !found.iter().any(|x| x == &code) {
            found.push(code);
        }
    };
    for cap in BR_STATE_RE.captures_iter(&t) {
        let n: i32 = cap[2].parse().unwrap_or(0);
        add(format!("BR-{n}"));
        add(format!("{}-{n}", &cap[1]));
    }
    for cap in SPA_RE.captures_iter(&t) {
        let a: i32 = cap[2].parse().unwrap_or(0);
        let b: i32 = cap[3].parse().unwrap_or(0);
        add(format!("{}-{a:03}/{b:03}", &cap[1]));
        add(format!("{}-{a}/{b}", &cap[1]));
    }
    let slashless = t.replace('/', " ");
    for cap in VIA_RE.captures_iter(&slashless) {
        if SKIP_VIA.contains(&cap[1]) {
            continue;
        }
        let n: i32 = cap[2].parse().unwrap_or(0);
        add(format!("{}-{n}", &cap[1]));
    }
    for cap in ROD_NUM_RE.captures_iter(&t) {
        let n: i32 = cap[1].parse().unwrap_or(0);
        add(format!("BR-{n}"));
        if let Some(uf) = uf.filter(|u| !u.is_empty()) {
            add(format!("{uf}-{n}"));
        }
    }
    let digits = fold(text);
    if let Some(uf) = uf {
        if DIGIT_VIA.is_match(&digits) {
            let n: i32 = digits.parse().unwrap_or(0);
            add(format!("{uf}-{n}"));
        }
    }
    found
}

pub fn parse_km(text: &str) -> Option<f64> {
    let t = prepare_local(text).replace('/', " ");
    if let Some(cap) = KM_RE.captures(&t) {
        let mut km = parse_km_frac(
            cap.get(1).map(|m| m.as_str()).unwrap_or("0"),
            cap.get(3).map(|m| m.as_str()),
            cap.get(2).map(|m| m.as_str()),
        );
        if let Some(extra) = cap.get(4) {
            km += extra.as_str().parse::<f64>().unwrap_or(0.0) / 1000.0;
        }
        return Some(km);
    }
    let no_via = VIA_RE.replace_all(&t, " ");
    let no_br = BR_STATE_RE.replace_all(&no_via, " ");
    let stripped = ROD_NUM_RE.replace_all(&no_br, " ");
    if let Some(cap) = KM_BARE.captures(&stripped) {
        return Some(parse_km_frac(&cap[1], Some(&cap[2]), Some(".")));
    }
    None
}

pub fn street_key(text: &str) -> String {
    let t = fold(text);
    let t = STREET_NOISE.replace_all(&t, " ");
    let t = NON_ALNUM.replace_all(&t, " ");
    WS.replace_all(t.trim(), " ").into_owned()
}

pub fn sentido_key(text: &str) -> String {
    let t = fold(text);
    if t.contains("CRESC") {
        return "C".into();
    }
    if t.contains("DECRESC") {
        return "D".into();
    }
    if t.contains("NORTE") || t == "N" {
        return "N".into();
    }
    if t.contains("SUL") || t == "S" {
        return "S".into();
    }
    if t.contains("LESTE") || t == "L" || t == "E" {
        return "E".into();
    }
    if t.contains("OESTE") || t == "O" || t == "W" {
        return "W".into();
    }
    String::new()
}

pub fn unique_speed(vals: &[i32]) -> Option<i32> {
    let mut it = vals.iter().copied();
    let first = it.next()?;
    if it.all(|v| v == first) {
        Some(first)
    } else {
        None
    }
}

pub fn heading_of(sentidos: &[String]) -> i32 {
    let text = fold(&sentidos.join(" "));
    if text.contains("NORTE") || text == "N" {
        0
    } else if text.contains("LESTE") || text == "L" || text == "E" {
        90
    } else if text.contains("SUL") || text == "S" {
        180
    } else if text.contains("OESTE") || text == "O" || text == "W" {
        270
    } else {
        -1
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rodovia_282() {
        let v = via_aliases("Rodovia 282 Km 343,530", Some("SC"));
        assert!(v.contains(&"BR-282".into()));
        assert_eq!(parse_km("Rodovia 282 Km 343,530").unwrap(), 343.53);
        assert_eq!(parse_km("Rodovia 282 Kms 339,303").unwrap(), 339.303);
        assert!((parse_km("SP 348 km: 044 metros: 330").unwrap() - 44.33).abs() < 1e-9);
    }
}
