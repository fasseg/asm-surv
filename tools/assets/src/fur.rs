//! Hair: strands painted along the flow of the coat, and tufts of alpha-masked cards that break
//! up the outline.

use cooker::scene::Image;
use glam::{Quat, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::mb::MeshData;
use crate::noise::{Rng, noise};
use crate::tex::linear_to_srgb;

/// Strands along `flow` in -1..1. `width` is a hair's, `length` that of the visible stretch.
pub fn strands(p: Vec3, flow: Vec3, width: f32, length: f32, seed: u32) -> f32 {
    const STEPS: i32 = 9;
    let mut sum = 0.0;
    for i in 0..STEPS {
        let f = (i as f32 + 0.5) / STEPS as f32 - 0.5;
        sum += noise((p + flow * (f * length)) / width, 0, seed);
    }
    (sum / STEPS as f32 * 2.2).clamp(-1.0, 1.0)
}

/// Locks of hair that stick together.
pub fn clumps(p: Vec3, flow: Vec3, size: f32, seed: u32) -> f32 {
    let q = p + vec3(noise(p / size * 0.7, 0, seed + 9), noise(p / size * 0.7, 0, seed + 10), 0.0) * size * 0.4;
    strands(q, flow, size, size * 3.5, seed)
}

/// How a tuft grows at a place.
#[derive(Clone, Copy, Debug)]
pub struct Tuft {
    pub length: f32,
    pub width: f32,
    /// Degrees off the skin
    pub lift: f32,
    /// Tufts per square metre
    pub density: f32,
    pub color: Vec3,
}

const COLORS: usize = 16;
const KINDS: usize = 2;
const CELL: (usize, usize) = (128, 256);

/// Cards over a surface. Returns them and the colours of their atlas.
pub fn cards(
    m: &MeshData, flow: &dyn Fn(Vec3, Vec3) -> Vec3, rng: &mut Rng, budget: usize, f: &dyn Fn(Vec3, Vec3) -> Option<Tuft>,
) -> (MeshData, Vec<Vec3>) {
    let mut all: Vec<(Vec3, Vec3, Tuft, usize)> = Vec::new();
    for t in m.idx.as_chunks::<3>().0 {
        let v = t.map(|i| i as usize);
        let p = v.map(|i| m.pos[i]);
        let area = (p[1] - p[0]).cross(p[2] - p[0]).length() * 0.5;
        let Some(tuft) = f((p[0] + p[1] + p[2]) / 3.0, m.nrm[v[0]]) else { continue };
        let expected = area * tuft.density;
        let count = expected as usize + usize::from(rng.f() < expected.fract());
        for _ in 0..count {
            let (a, b) = (rng.f().sqrt(), rng.f());
            let w = [1.0 - a, a * (1.0 - b), a * b];
            let at = (0..3).map(|k| p[k] * w[k]).sum::<Vec3>();
            let n = (0..3).map(|k| m.nrm[v[k]] * w[k]).sum::<Vec3>().normalize_or(Vec3::Y);
            if let Some(tuft) = f(at, n) {
                all.push((at, n, tuft, v[(0..3).max_by(|&i, &j| w[i].total_cmp(&w[j])).unwrap_or(0)]));
            }
        }
    }
    // Thins out evenly when there are too many.
    while all.len() > budget {
        let i = rng.below(all.len());
        all.swap_remove(i);
    }
    let palette = palette(&all.iter().map(|c| c.2.color).collect::<Vec<_>>());
    let mut out = MeshData::default();
    for (p, n, tuft, vertex) in &all {
        let flow = Quat::from_axis_angle(*n, rng.range(-0.3, 0.3)) * flow(*p, *n);
        let side = flow.cross(*n).normalize_or(Vec3::X);
        let (l, w) = (tuft.length * rng.range(0.7, 1.25), tuft.width * rng.range(0.75, 1.2) * 0.5);
        let lift = (tuft.lift * rng.range(0.35, 1.0)).to_radians();
        let up = flow * lift.cos() + *n * lift.sin();
        // The tip bends back towards the body.
        let bent = flow * (lift * 0.35).cos() + *n * (lift * 0.35).sin();
        let root = *p - *n * 0.005 - flow * l * 0.25;
        let rows = [root, root + up * l * 0.5, root + up * l * 0.5 + bent * l * 0.5];
        let cell = vec2(nearest(&palette, tuft.color * rng.range(0.94, 1.06)) as f32 / COLORS as f32, rng.below(KINDS) as f32 / KINDS as f32);
        let size = vec2(1.0 / COLORS as f32, 1.0 / KINDS as f32);
        let skin = m.skin[*vertex];
        let base = out.pos.len() as u32;
        let flip = rng.f() < 0.5;
        for (i, q) in rows.iter().enumerate() {
            for (k, sign) in [(0.0f32, -1.0f32), (1.0, 1.0)] {
                let u = if flip { 1.0 - k } else { k };
                let normal = (*n + side * sign * 0.35 + flow * 0.15 * i as f32).normalize();
                out.skin.push(skin);
                out.push(*q + side * sign * w, normal, cell + size * vec2(0.03 + u * 0.94, 0.985 - 0.485 * i as f32));
            }
        }
        for r in 0..2 {
            let q = base + r * 2;
            out.idx.extend([q, q + 1, q + 3, q, q + 3, q + 2]);
        }
    }
    (out, palette)
}

fn nearest(palette: &[Vec3], c: Vec3) -> usize {
    (0..palette.len())
        .min_by(|&a, &b| palette[a].distance_squared(c).total_cmp(&palette[b].distance_squared(c)))
        .unwrap_or(0)
}

/// A few colours that stand for all.
fn palette(all: &[Vec3]) -> Vec<Vec3> {
    if all.is_empty() {
        return vec![Vec3::splat(0.1); COLORS];
    }
    let mut sorted = all.to_vec();
    sorted.sort_by(|a, b| a.element_sum().total_cmp(&b.element_sum()));
    let mut p: Vec<Vec3> = (0..COLORS).map(|i| sorted[(sorted.len() - 1) * (2 * i + 1) / (2 * COLORS)]).collect();
    for _ in 0..12 {
        let mut sum = [(Vec3::ZERO, 0.0f32); COLORS];
        for c in all {
            let s = &mut sum[nearest(&p, *c)];
            s.0 += *c;
            s.1 += 1.0;
        }
        for (p, (s, n)) in p.iter_mut().zip(sum) {
            if n > 0.0 {
                *p = s / n;
            }
        }
    }
    p
}

/// Tufts of tapering hairs, one column per colour, roots at the bottom of each cell.
pub fn card_atlas(palette: &[Vec3], seed: u64) -> Image {
    let (cw, ch) = CELL;
    let (w, h) = (cw * COLORS, ch * KINDS);
    let cells: Vec<Vec<[f32; 4]>> = (0..COLORS * KINDS)
        .into_par_iter()
        .map(|i| tuft_cell(palette[i % COLORS], seed + (i / COLORS) as u64))
        .collect();
    let mut pixels = Vec::with_capacity(w * h * 4);
    for y in 0..h {
        for x in 0..w {
            let c = cells[y / ch * COLORS + x / cw][(y % ch) * cw + x % cw];
            pixels.extend([0, 1, 2].map(|k| (linear_to_srgb(c[k]) * 255.0 + 0.5) as u8));
            pixels.push((c[3] * 255.0) as u8);
        }
    }
    Image { width: w as u32, height: h as u32, pixels }
}

fn tuft_cell(color: Vec3, seed: u64) -> Vec<[f32; 4]> {
    let (cw, ch) = CELL;
    let mut out = vec![[color.x * 0.8, color.y * 0.8, color.z * 0.8, 0.0]; cw * ch];
    let mut rng = Rng::new(seed);
    let (w, h) = (cw as f32, ch as f32);
    for i in 0..85 {
        // Later hairs lie on top and are brighter.
        let f = i as f32 / 85.0;
        let u = rng.range(-1.0, 1.0);
        let root = w * 0.5 + u * w * 0.4;
        let tall = h * (0.97 - 0.35 * u.abs().powf(1.5)) * rng.range(0.5, 1.0);
        let low = rng.f() * 0.4;
        let tip = root + (rng.range(-0.2, 0.2) - u * 0.02) * w;
        let bow = rng.range(-0.08, 0.08) * w;
        let thick = rng.range(1.7, 3.6);
        let tone = rng.range(0.72, 1.28) * (0.88 + 0.12 * f);
        let steps = (tall as usize).max(2);
        for s in 0..steps {
            let v = s as f32 / steps as f32;
            if v < low {
                continue;
            }
            let x = root + (tip - root) * v * v + bow * (v * std::f32::consts::PI).sin();
            let y = h - 1.0 - v * tall;
            let r = thick * (1.0 - v.powi(2)).max(0.1) * 0.5 + 0.25;
            for px in ((x - r - 1.0).floor() as i32).max(1)..=((x + r + 1.0).ceil() as i32).min(cw as i32 - 2) {
                let cover = (r + 0.5 - (px as f32 - x).abs()).clamp(0.0, 1.0);
                let round = 1.0 - ((px as f32 - x) / r.max(0.5)).powi(2).min(1.0) * 0.35;
                // Dark at the skin, brighter at the tip
                let shade = tone * round * (0.72 + 0.42 * v);
                let t = &mut out[(y as usize).min(ch - 1) * cw + px as usize];
                for k in 0..3 {
                    t[k] += (color[k] * shade - t[k]) * cover;
                }
                t[3] = t[3].max(cover);
            }
        }
    }
    out
}
