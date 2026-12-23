//! common/data/models.def: the names and collision boxes the game relies on.

use glam::Vec3;

use crate::mb::Model;
use crate::{Error, Result, tex};

pub struct Def {
    pub name: String,
    /// Centre and half size.
    pub boxes: Vec<(Vec3, Vec3)>,
}

pub fn load() -> Result<Vec<Def>> {
    let path = tex::root().join("common/data/models.def");
    let text = std::fs::read_to_string(&path)
        .map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
    parse(&text)
}

pub fn parse(text: &str) -> Result<Vec<Def>> {
    let mut defs: Vec<Def> = Vec::new();
    for (i, line) in text.lines().enumerate() {
        let bad = |what: &str| Error::new(format!("models.def:{}: {what}", i + 1));
        let line = line.split('#').next().unwrap_or("").replace(['{', '}'], " ");
        let words: Vec<&str> = line.split_whitespace().collect();
        match words.as_slice() {
            [] => {}
            ["model", name] => {
                if name.len() >= 40 || defs.iter().any(|d| d.name == *name) {
                    return Err(bad("name too long or not unique"));
                }
                defs.push(Def { name: (*name).into(), boxes: Vec::new() });
            }
            ["box", rest @ ..] if rest.len() == 6 => {
                let v: Vec<f32> = rest
                    .iter()
                    .map(|v| v.parse().map_err(|_| bad("bad number")))
                    .collect::<Result<_>>()?;
                let def = defs.last_mut().ok_or_else(|| bad("box outside a model"))?;
                def.boxes.push((Vec3::from_slice(&v), Vec3::from_slice(&v[3..])));
            }
            // Lies on the ground as it slopes: the world's business, not the model's
            ["lies"] if !defs.is_empty() => {}
            _ => return Err(bad("expected 'model NAME', 'lies' or 'box' with six numbers")),
        }
    }
    Ok(defs)
}

/// Models whose shape strays far from their collision boxes. Trees and masts are meant to
/// reach beyond the trunk box, so only height and the bottom count for them.
pub fn check_bounds(defs: &[Def], models: &[Model]) -> Vec<String> {
    let mut out = Vec::new();
    for (def, model) in defs.iter().zip(models) {
        if def.boxes.is_empty() {
            continue;
        }
        let (lo, hi) = def.boxes.iter().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), (c, h)| {
            (lo.min(c - h), hi.max(c + h))
        });
        let (mlo, mhi) = model.bounds();
        let wide = ["tree_", "wind_turbine", "street_lamp", "sign_post", "radio_tower", "cactus"]
            .iter()
            .any(|p| def.name.starts_with(p));
        for axis in 0..3 {
            let size = (hi - lo)[axis];
            let slack = (size * 0.12).max(0.12);
            let (below, above) = (lo[axis] - mlo[axis], mhi[axis] - hi[axis]);
            let outside = below.max(above) > slack && !(wide && axis != 1);
            let inside = (-below).max(-above) > slack;
            if outside || inside {
                out.push(format!(
                    "{}: {} spans {:.2}..{:.2}, collision {:.2}..{:.2}",
                    def.name, ["x", "y", "z"][axis], mlo[axis], mhi[axis], lo[axis], hi[axis]
                ));
            }
        }
    }
    out
}
