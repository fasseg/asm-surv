//! Pictures of tufts for the grass: 8 columns of variants, rows for dry, green, forest and wet ground.

use std::collections::HashMap;
use std::sync::OnceLock;

use cooker::scene::Image;
use glam::{Affine3A, Mat3, vec3};
use rayon::prelude::*;

use crate::flora::{Canvas, Raw, Sheet};
use crate::noise::Rng;
use crate::{Error, Result};

const CELL: usize = 256;
const COLUMNS: usize = 8;

/// `count` plants of a scan whose nodes contain `node`, this many metres high, within `spread` of the
/// middle. The cell is one metre wide and high.
struct Grow {
    scan: &'static str,
    node: &'static str,
    count: usize,
    height: f32,
    spread: f32,
    tint: [f32; 3],
}

const fn grow(scan: &'static str, node: &'static str, count: usize, height: f32, spread: f32, tint: [f32; 3]) -> Grow {
    Grow { scan, node, count, height, spread, tint }
}

const G1: &str = "grass_medium_01";
const G2: &str = "grass_medium_02";
const STRAW: [f32; 3] = [1.75, 1.3, 0.75];
const DRY: [f32; 3] = [1.35, 1.12, 0.7];
const OLIVE: [f32; 3] = [1.1, 1.0, 0.7];
const PLAIN: [f32; 3] = [1.0, 1.0, 1.0];
const REED: [f32; 3] = [1.3, 1.15, 0.75];

const CELLS: [&[Grow]; COLUMNS * 4] = [
    // Dry
    &[grow(G1, "tall", 26, 0.8, 0.3, STRAW), grow(G1, "mid", 10, 0.4, 0.36, DRY)],
    &[grow(G1, "tall", 20, 0.95, 0.24, DRY), grow(G2, "_e", 5, 0.6, 0.25, STRAW)],
    &[grow(G2, "_e", 7, 0.75, 0.26, STRAW), grow(G2, "_c", 8, 0.45, 0.33, DRY)],
    &[grow(G1, "mid", 16, 0.5, 0.36, STRAW), grow(G1, "tall", 14, 0.7, 0.33, DRY)],
    &[grow(G2, "_d", 8, 0.55, 0.32, STRAW), grow(G1, "tall", 16, 0.85, 0.26, STRAW)],
    &[grow(G1, "tall", 30, 0.65, 0.36, DRY), grow(G2, "_b", 8, 0.35, 0.36, OLIVE)],
    &[grow("shrub_03", "", 5, 0.75, 0.24, DRY), grow(G1, "mid", 12, 0.35, 0.36, STRAW)],
    &[grow("flower_heliophila", "small", 2, 0.65, 0.16, OLIVE), grow(G1, "tall", 14, 0.6, 0.34, STRAW)],
    // Green
    &[grow(G1, "tall", 26, 0.8, 0.3, OLIVE), grow(G1, "mid", 12, 0.45, 0.36, PLAIN)],
    &[grow(G2, "_e", 8, 0.8, 0.26, PLAIN), grow(G2, "_d", 6, 0.5, 0.32, OLIVE)],
    &[grow(G1, "tall", 24, 0.9, 0.26, OLIVE), grow(G2, "_c", 9, 0.45, 0.34, PLAIN)],
    &[grow("dandelion_01", "", 5, 0.3, 0.26, PLAIN), grow(G1, "mid", 14, 0.4, 0.36, OLIVE), grow(G1, "tall", 8, 0.6, 0.3, OLIVE)],
    &[grow("celandine_01", "", 7, 0.5, 0.32, PLAIN), grow(G1, "tall", 10, 0.65, 0.3, OLIVE)],
    &[grow("periwinkle_plant", "", 7, 0.7, 0.3, OLIVE), grow(G1, "mid", 12, 0.35, 0.36, OLIVE)],
    &[grow("nettle_plant", "tall", 8, 0.9, 0.3, PLAIN), grow("nettle_plant", "medium", 8, 0.55, 0.34, PLAIN)],
    &[grow("weed_plant_02", "", 7, 0.25, 0.3, PLAIN), grow(G1, "tall", 20, 0.75, 0.3, DRY)],
    // Undergrowth
    &[grow("fern_02", "_b", 1, 0.75, 0.0, OLIVE)],
    &[grow("fern_02", "_c", 1, 0.65, 0.0, DRY), grow(G1, "mid", 6, 0.3, 0.36, OLIVE)],
    &[grow("fern_02", "_a", 2, 0.6, 0.2, OLIVE)],
    &[grow("fern_02", "_d", 1, 0.5, 0.05, STRAW), grow("celandine_01", "", 5, 0.4, 0.34, PLAIN)],
    &[grow("shrub_03", "", 6, 0.8, 0.28, OLIVE), grow("weed_plant_02", "", 5, 0.2, 0.32, PLAIN)],
    &[grow(G1, "tall", 14, 0.65, 0.32, DRY), grow("celandine_01", "", 5, 0.4, 0.32, OLIVE)],
    &[grow("periwinkle_plant", "", 10, 0.6, 0.34, OLIVE)],
    &[grow(G1, "mid", 18, 0.4, 0.38, DRY), grow("nettle_plant", "medium", 5, 0.5, 0.32, OLIVE)],
    // Wet
    &[grow(G1, "tall", 20, 0.95, 0.24, REED), grow(G2, "_e", 5, 0.6, 0.28, OLIVE)],
    &[grow(G1, "tall", 26, 0.9, 0.3, OLIVE)],
    &[grow(G2, "_e", 8, 0.92, 0.22, REED), grow(G1, "tall", 10, 0.8, 0.32, OLIVE)],
    &[grow(G1, "tall", 16, 0.95, 0.16, REED), grow("celandine_01", "", 8, 0.35, 0.34, PLAIN)],
    &[grow("nettle_plant", "tall", 10, 0.85, 0.28, OLIVE), grow(G1, "tall", 12, 0.95, 0.3, REED)],
    &[grow(G2, "_e", 6, 0.7, 0.3, PLAIN), grow(G1, "tall", 18, 0.85, 0.28, REED)],
    &[grow(G1, "tall", 34, 0.75, 0.36, OLIVE), grow(G1, "mid", 10, 0.4, 0.36, PLAIN)],
    &[grow("periwinkle_plant", "", 7, 0.6, 0.3, PLAIN), grow(G1, "tall", 16, 0.9, 0.28, REED)],
];

static SHEET: OnceLock<(Image, Image)> = OnceLock::new();

pub fn init() -> Result<()> {
    if SHEET.get().is_none() {
        let _ = SHEET.set(bake()?);
    }
    Ok(())
}

fn bake() -> Result<(Image, Image)> {
    let mut ids: Vec<&str> = CELLS.iter().flat_map(|c| c.iter().map(|g| g.scan)).collect();
    ids.sort_unstable();
    ids.dedup();
    let raws: HashMap<&str, Raw> = ids.par_iter().map(|&id| Ok((id, Raw::load(id)?))).collect::<Result<_>>()?;
    let cells: Vec<_> = CELLS
        .par_iter()
        .enumerate()
        .map(|(i, list)| {
            let mut rng = Rng::new(i as u64 + 77);
            let mut canvas = Canvas::new(CELL, CELL, 5);
            for g in *list {
                let nodes = raws[g.scan].split(g.node);
                for _ in 0..g.count {
                    let parts = &nodes[rng.below(nodes.len())];
                    let top = parts.iter().map(|p| p.1.bounds().1.y).fold(0.0, f32::max);
                    let scale = g.height / top * rng.range(0.7, 1.0);
                    let turn = Mat3::from_rotation_y(rng.range(0.0, std::f32::consts::TAU));
                    let spread = |r: &mut Rng| (r.f() + r.f() - 1.0) * g.spread;
                    let (x, z) = (spread(&mut rng), spread(&mut rng));
                    let tint = g.tint.map(|t| t * rng.range(0.85, 1.1));
                    // Stands a little above the lower edge, nearer plants lower
                    let to = Affine3A::from_mat3_translation(Mat3::from_diagonal(vec3(1.0, -1.0, 1.0)), vec3(0.5 + x, 0.985 + z * 0.05, z))
                        * Affine3A::from_mat3(turn * scale);
                    for (tex, m) in parts {
                        let all: Vec<u32> = (0..m.idx.len() as u32 / 3).collect();
                        canvas.tint = tint.into();
                        canvas.draw(m, &all, tex, &to, turn, false, (-0.9, 0.2));
                    }
                }
            }
            canvas.resolve()
        })
        .collect();
    let mut sheet = Sheet::new(CELL * COLUMNS, CELL * CELLS.len() / COLUMNS);
    for (i, b) in cells.iter().enumerate() {
        sheet.put(i % COLUMNS * CELL, i / COLUMNS * CELL, b, [0.66, 0.64, 0.62], 0.66);
    }
    Ok(sheet.images())
}

/// `base` or `nor`
pub fn image(map: &str) -> Result<Image> {
    let (base, nor) = SHEET.get().ok_or_else(|| Error::new("tuft::init did not run"))?;
    Ok(if map == "nor" { nor.clone() } else { base.clone() })
}
