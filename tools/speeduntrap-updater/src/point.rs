#[derive(Clone, Debug, Default)]
pub struct Equip {
    pub fabricante: Option<String>,
    pub modelo: Option<String>,
    pub numero_serie: Option<String>,
}

#[derive(Clone, Debug, Default)]
pub struct Faixa {
    pub sentido: Option<String>,
    pub leves: Option<i32>,
}

#[derive(Clone, Debug, Default)]
#[allow(dead_code)]
pub struct Point {
    pub id: String,
    pub lat: Option<f64>,
    pub lon: Option<f64>,
    pub has_gps: bool, // kept for slim-pack parity; coords are the pack filter
    pub uf: String,
    pub municipio: String,
    pub via: Option<String>,
    pub km: Option<f64>,
    pub sentidos: Vec<String>,
    pub vel_leves: Option<i32>,
    pub vel_pesados: Option<i32>,
    pub faixas: Vec<Faixa>,
    pub equipamentos: Vec<Equip>,
}

impl Point {
    pub fn has_coords(&self) -> bool {
        self.lat.is_some() && self.lon.is_some()
    }

    pub fn equip_mut(&mut self) -> &mut Equip {
        if self.equipamentos.is_empty() {
            self.equipamentos.push(Equip::default());
        }
        &mut self.equipamentos[0]
    }
}
