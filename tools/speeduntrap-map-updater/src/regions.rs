//! IBGE regions. Selection is by UF; a region is only a menu grouping.

#[derive(Clone, Copy)]
pub struct State {
    pub uf: &'static str,
    pub name: &'static str,
}

#[derive(Clone, Copy)]
pub struct Region {
    pub name: &'static str,
    pub slug: &'static str,
    pub states: &'static [State],
}

pub const REGIONS: &[Region] = &[
    Region {
        name: "Sul",
        slug: "sul",
        states: &[
            State { uf: "PR", name: "Parana" },
            State { uf: "RS", name: "Rio Grande do Sul" },
            State { uf: "SC", name: "Santa Catarina" },
        ],
    },
    Region {
        name: "Sudeste",
        slug: "sudeste",
        states: &[
            State { uf: "ES", name: "Espirito Santo" },
            State { uf: "MG", name: "Minas Gerais" },
            State { uf: "RJ", name: "Rio de Janeiro" },
            State { uf: "SP", name: "Sao Paulo" },
        ],
    },
    Region {
        name: "Centro-Oeste",
        slug: "centro-oeste",
        states: &[
            State { uf: "DF", name: "Distrito Federal" },
            State { uf: "GO", name: "Goias" },
            State { uf: "MS", name: "Mato Grosso do Sul" },
            State { uf: "MT", name: "Mato Grosso" },
        ],
    },
    Region {
        name: "Norte",
        slug: "norte",
        states: &[
            State { uf: "AC", name: "Acre" },
            State { uf: "AM", name: "Amazonas" },
            State { uf: "AP", name: "Amapa" },
            State { uf: "PA", name: "Para" },
            State { uf: "RO", name: "Rondonia" },
            State { uf: "RR", name: "Roraima" },
            State { uf: "TO", name: "Tocantins" },
        ],
    },
    Region {
        name: "Nordeste",
        slug: "nordeste",
        states: &[
            State { uf: "AL", name: "Alagoas" },
            State { uf: "BA", name: "Bahia" },
            State { uf: "CE", name: "Ceara" },
            State { uf: "MA", name: "Maranhao" },
            State { uf: "PB", name: "Paraiba" },
            State { uf: "PE", name: "Pernambuco" },
            State { uf: "PI", name: "Piaui" },
            State { uf: "RN", name: "Rio Grande do Norte" },
            State { uf: "SE", name: "Sergipe" },
        ],
    },
];

pub fn regions_for_ufs(ufs: &std::collections::BTreeSet<String>) -> Vec<&'static Region> {
    REGIONS
        .iter()
        .filter(|r| r.states.iter().any(|s| ufs.contains(s.uf)))
        .collect()
}
