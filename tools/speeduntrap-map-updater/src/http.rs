use anyhow::{bail, Result};
use reqwest::blocking::{Client, Response};
use reqwest::header::{HeaderMap, HeaderValue, RETRY_AFTER, USER_AGENT};
use reqwest::StatusCode;
use std::fs::File;
use std::io::{Read, Write};
use std::path::Path;
use std::thread;
use std::time::Duration;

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
        .timeout(Duration::from_secs(4 * 3600))
        .connect_timeout(Duration::from_secs(60))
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
    let base = if code == 429 || code == 401 { 30u64 } else { 8u64 };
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
    for attempt in 0..10 {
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
                        "  waiting {}s ({last}, try {}/10)",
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
                    "  retry {}/10 after {}s: {last}",
                    attempt + 1,
                    wait.as_secs()
                );
                thread::sleep(wait);
            }
        }
    }
    bail!("gave up: {last}")
}

pub fn download_to(http: &Client, url: &str, dest: &Path) -> Result<u64> {
    if dest.is_file() {
        let n = dest.metadata()?.len();
        if n > 1_000_000 {
            println!("  cached {} ({:.1} MB)", dest.file_name().unwrap().to_string_lossy(), n as f64 / 1e6);
            return Ok(n);
        }
    }
    println!("  GET {url}");
    let mut resp = get_response(http, url)?;
    let total = resp.content_length();
    if let Some(t) = total {
        println!("  size {:.1} MB", t as f64 / 1e6);
    }
    let tmp = dest.with_extension("pbf.part");
    let mut file = File::create(&tmp)?;
    let mut buf = [0u8; 64 * 1024];
    let mut got = 0u64;
    let mut last_print = 0u64;
    loop {
        let n = resp.read(&mut buf)?;
        if n == 0 {
            break;
        }
        file.write_all(&buf[..n])?;
        got += n as u64;
        if got - last_print >= 8 * 1024 * 1024 {
            if let Some(t) = total {
                eprintln!("  {:.0}/{:.0} MB", got as f64 / 1e6, t as f64 / 1e6);
            } else {
                eprintln!("  {:.0} MB", got as f64 / 1e6);
            }
            last_print = got;
        }
    }
    file.flush()?;
    drop(file);
    if let Some(t) = total {
        if got != t {
            let _ = std::fs::remove_file(&tmp);
            bail!("truncated download ({got} of {t} bytes)");
        }
    }
    if dest.exists() {
        std::fs::remove_file(dest)?;
    }
    std::fs::rename(&tmp, dest)?;
    println!("  saved {:.1} MB", got as f64 / 1e6);
    Ok(got)
}
