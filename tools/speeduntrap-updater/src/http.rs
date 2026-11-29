use anyhow::{bail, Result};
use reqwest::blocking::{Client, Response};
use reqwest::header::{HeaderMap, HeaderValue, RETRY_AFTER, USER_AGENT};
use reqwest::StatusCode;
use serde_json::Value;
use std::thread;
use std::time::Duration;

/// Browser UA. Inmetro (ICP-Brasil) and Bunda drop unknown clients; rustls
/// also rejects the Inmetro chain that Windows Schannel already trusts.
const UA: &str = concat!(
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) ",
    "AppleWebKit/537.36 (KHTML, like Gecko) ",
    "Chrome/131.0.0.0 Safari/537.36"
);

pub fn client() -> Result<Client> {
    let mut headers = HeaderMap::new();
    headers.insert(USER_AGENT, HeaderValue::from_static(UA));
    headers.insert("Accept", HeaderValue::from_static("*/*"));
    headers.insert(
        "Accept-Language",
        HeaderValue::from_static("pt-BR,pt;q=0.9,en-US;q=0.8,en;q=0.7"),
    );
    Ok(Client::builder()
        .default_headers(headers)
        .timeout(Duration::from_secs(300))
        .connect_timeout(Duration::from_secs(45))
        .build()?)
}

fn retry_wait(resp: &Response, attempt: u32) -> Duration {
    if let Some(v) = resp.headers().get(RETRY_AFTER) {
        if let Ok(s) = v.to_str() {
            if let Ok(secs) = s.trim().parse::<u64>() {
                return Duration::from_secs(secs.clamp(5, 180));
            }
        }
    }
    let code = resp.status().as_u16();
    let base = if code == 429 || code == 401 { 30u64 } else { 4u64 };
    Duration::from_secs((base.saturating_mul(1u64 << attempt.min(3))).min(120))
}

fn retryable(status: StatusCode) -> bool {
    matches!(
        status.as_u16(),
        401 | 403 | 408 | 425 | 429 | 500 | 502 | 503 | 504
    )
}

pub fn get_response(http: &Client, url: &str) -> Result<Response> {
    let mut last = String::new();
    for attempt in 0..12 {
        match http.get(url).send() {
            Ok(resp) => {
                let status = resp.status();
                if status.is_success() {
                    return Ok(resp);
                }
                last = format!("HTTP {status}");
                if status.as_u16() == 404 {
                    bail!("{last}");
                }
                if retryable(status) {
                    let wait = retry_wait(&resp, attempt);
                    eprintln!(
                        "  waiting {}s ({last}, try {}/12)",
                        wait.as_secs(),
                        attempt + 1
                    );
                    drop(resp);
                    thread::sleep(wait);
                    continue;
                }
                bail!("{last}");
            }
            Err(err) => {
                last = err.to_string();
                let wait = Duration::from_secs((4u64 << attempt.min(4)).min(60));
                eprintln!(
                    "  retry {}/12 after {}s: {last}",
                    attempt + 1,
                    wait.as_secs()
                );
                thread::sleep(wait);
            }
        }
    }
    bail!("gave up: {last}")
}

pub fn get_json(http: &Client, url: &str) -> Result<Value> {
    let resp = get_response(http, url)?;
    Ok(resp.json()?)
}

pub fn get_bytes(http: &Client, url: &str) -> Result<Vec<u8>> {
    let resp = get_response(http, url)?;
    Ok(resp.bytes()?.to_vec())
}
