use crate::parse::heading_of;
use crate::point::Point;
use crate::text::token;
use anyhow::Result;
use std::fs;
use std::path::Path;

pub fn write_points(path: &Path, rows: &[Point]) -> Result<usize> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent)?;
    }
    let mut lines = vec![
        "# lat lon leves pesados heading via fabricante modelo".to_string(),
        "# traps: Bunda de Urso CC BY 4.0; missing fields filled from Inmetro open data".to_string(),
    ];
    let mut kept = 0usize;
    for row in rows {
        let Some(lat) = row.lat else { continue };
        let Some(lon) = row.lon else { continue };
        let leves = row.vel_leves.unwrap_or(0);
        let pesados = row.vel_pesados.unwrap_or(0);
        let heading = heading_of(&row.sentidos);
        let via = token(row.via.as_deref(), "-");
        let fab = token(
            row.equipamentos
                .first()
                .and_then(|e| e.fabricante.as_deref()),
            "-",
        );
        let model = token(
            row.equipamentos.first().and_then(|e| e.modelo.as_deref()),
            "-",
        );
        lines.push(format!(
            "{lat:.6} {lon:.6} {leves} {pesados} {heading} {via} {fab} {model}"
        ));
        kept += 1;
    }
    lines.push(String::new());
    fs::write(path, lines.join("\n"))?;
    Ok(kept)
}
