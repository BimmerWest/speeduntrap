use regex::Regex;
use std::sync::LazyLock;
use unicode_normalization::UnicodeNormalization;

static WS: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\s+").unwrap());

pub fn fold(value: &str) -> String {
    let stripped: String = value
        .nfd()
        .filter(|c| !unicode_normalization::char::is_combining_mark(*c))
        .collect();
    WS.replace_all(stripped.to_uppercase().trim(), " ").into_owned()
}

pub fn token(value: Option<&str>, fallback: &str) -> String {
    let raw = value.unwrap_or("").trim();
    if raw.is_empty() {
        return fallback.to_string();
    }
    static SAFE: LazyLock<Regex> =
        LazyLock::new(|| Regex::new(r"[^A-Za-z0-9._+-]+").unwrap());
    let s = SAFE.replace_all(raw, "_");
    let s = s.trim_matches('_');
    if s.is_empty() {
        fallback.to_string()
    } else {
        s.chars().take(23).collect()
    }
}
