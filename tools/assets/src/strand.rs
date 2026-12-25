//! Pictures of hair. The pack paints broad light and dark, these draw the single strands along the way it runs.
//! Keys: `strand:<path under download/>:<base|nor|mr>`. The lowest part shows short hairs that get rarer, for the
//! hairline and for tufts, see `models::hairline`.

use std::collections::HashMap;
use std::sync::{Arc, LazyLock, Mutex};

use cooker::scene::Image;
use glam::{Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::models::hairline::KEPT;
use crate::noise::{noise, worley};
use crate::tex::{download, linear_to_srgb, read_image, shrink};
use crate::{Error, Result};

const N: usize = 1024;

pub struct Field {
    /// The way the strands run at every texel, to and fro are the same.
    way: Vec<Vec2>,
    /// -1 in the gaps, 1 on top of the strands.
    height: Vec<f32>,
    /// Painted light and dark of whole locks, 0 in the middle.
    band: Vec<f32>,
    alpha: Vec<f32>,
    /// How deep the gaps are, curls stand further apart.
    depth: f32,
}

/// Three box blurs, close to a bell of this width.
fn blur(v: &[f32], sigma: f32) -> Vec<f32> {
    let r = ((sigma * 1.0 + 0.5) as usize).max(1);
    let row = |line: &mut [f32]| {
        for _ in 0..3 {
            let old = line.to_vec();
            let at = |i: isize| old[i.clamp(0, N as isize - 1) as usize];
            let mut sum: f32 = (-(r as isize)..=r as isize).map(at).sum();
            for (i, out) in line.iter_mut().enumerate() {
                *out = sum / (2 * r + 1) as f32;
                sum += at((i + r + 1) as isize) - at(i as isize - r as isize);
            }
        }
    };
    let turned = |v: &[f32]| -> Vec<f32> { (0..N * N).into_par_iter().map(|i| v[i % N * N + i / N]).collect() };
    let mut out = v.to_vec();
    out.par_chunks_mut(N).for_each(row);
    out = turned(&out);
    out.par_chunks_mut(N).for_each(row);
    turned(&out)
}

/// Mean 0, deviation 1 where there is hair.
fn even(v: &mut [f32], alpha: &[f32]) {
    let sum = |f: &dyn Fn(f32) -> f32| v.iter().zip(alpha).map(|(v, a)| f64::from(f(*v) * a)).sum::<f64>();
    let weight = alpha.iter().map(|a| f64::from(*a)).sum::<f64>().max(1.0);
    let mean = (sum(&|v| v) / weight) as f32;
    let wide = (sum(&|v| (v - mean) * (v - mean)) / weight).sqrt().max(1e-4) as f32;
    v.iter_mut().for_each(|v| *v = (*v - mean) / wide);
}

/// Noise smeared along the way: strands `thick` texels wide.
fn combed(way: &[Vec2], thick: f32, reach: usize, seed: u32) -> Vec<f32> {
    let at = |p: Vec2| (p.y.clamp(0.0, N as f32 - 1.0) as usize) * N + p.x.clamp(0.0, N as f32 - 1.0) as usize;
    let grain: Vec<f32> = (0..N * N).into_par_iter().map(|i| noise(vec3((i % N) as f32, (i / N) as f32, 0.0) / thick, 0, seed)).collect();
    (0..N * N)
        .into_par_iter()
        .map(|i| {
            let start = vec2((i % N) as f32 + 0.5, (i / N) as f32 + 0.5);
            let mut sum = grain[i];
            for sign in [1.0f32, -1.0] {
                let (mut p, mut d) = (start, way[i] * sign);
                for k in 1..=reach {
                    p += d;
                    let j = at(p);
                    let next = way[j];
                    d = if next.dot(d) < 0.0 { -next } else { next };
                    sum += grain[j] * (1.0 - k as f32 / (reach + 1) as f32);
                }
            }
            sum
        })
        .collect()
}

fn draw(path: &str) -> Result<Field> {
    let image = shrink(&read_image(&download(path))?, N as u32);
    if (image.width, image.height) != (N as u32, N as u32) {
        return Err(Error::new(format!("{path}: not square")));
    }
    let px = image.pixels.as_chunks::<4>().0;
    let alpha: Vec<f32> = px.iter().map(|p| f32::from(p[3]) / 255.0).collect();
    let luma: Vec<f32> = px.iter().map(|p| (f32::from(p[0]) * 0.3 + f32::from(p[1]) * 0.59 + f32::from(p[2]) * 0.11) / 255.0).collect();
    if path.contains("afro") {
        // Tight curls, they have no way to run
        let height = (0..N * N)
            .into_par_iter()
            .map(|i| {
                let p = vec3((i % N) as f32, (i / N) as f32, 0.0);
                // Bent, or every curl is the same ring
                let bend = |size: f32, seed: u32| vec3(noise(p / size, 0, seed), noise(p / size, 0, seed + 1), 0.0);
                let p = p + bend(21.0, 21) * 9.0 + bend(9.0, 23) * 4.0;
                let ring = |size: f32, seed: u32| 1.0 - ((worley(p / size, 0, seed).0 - 0.42).abs() * 4.0).min(1.5);
                (0.9 * ring(17.0, 7).max(ring(27.0, 8) - 0.1) + 0.25 * noise(p / 4.0, 0, 10) + 0.5 * noise(p / 50.0, 0, 9)).clamp(-1.2, 1.2)
            })
            .collect();
        return Ok(Field { way: vec![Vec2::Y; N * N], height, band: vec![0.0; N * N], alpha, depth: 2.2 });
    }
    let within = |sigma: f32, v: &[f32]| -> Vec<f32> {
        let (sum, share) = (blur(&v.iter().zip(&alpha).map(|(v, a)| v * a).collect::<Vec<_>>(), sigma), blur(&alpha, sigma));
        sum.iter().zip(share).map(|(s, a)| s / a.max(1e-3)).collect()
    };
    let (near, far) = (within(11.0, &luma), within(90.0, &luma));
    let fine: Vec<f32> = (0..N * N).map(|i| ((luma[i] / near[i].max(0.02) - 1.0) * alpha[i]).clamp(-1.0, 1.5)).collect();
    // The painted strands say where the hair runs: across the steepest change of light
    let inside = |i: usize| (2 * N..N * N - 2 * N).contains(&i) && [i - 2, i + 2, i - 2 * N, i + 2 * N].iter().all(|&j| (alpha[j] - alpha[i]).abs() < 0.1 && alpha[j] > 0.3);
    let slope: Vec<Vec2> = (0..N * N)
        .into_par_iter()
        .map(|i| if inside(i) { vec2(fine[i + 1] - fine[i - 1], fine[i + N] - fine[i - N]) } else { Vec2::ZERO })
        .collect();
    let tensor = [|s: &Vec2| s.x * s.x, |s: &Vec2| s.y * s.y, |s: &Vec2| s.x * s.y].map(|f| {
        let v: Vec<f32> = slope.iter().map(f).collect();
        let parts = [(6.0, 1.0f32), (20.0, 0.25), (60.0, 0.05)].map(|(sigma, w)| (blur(&v, sigma), w));
        (0..N * N).map(|i| parts.iter().map(|(p, w)| p[i] * w).sum::<f32>()).collect::<Vec<f32>>()
    });
    let plain = 0.06 * (tensor[0].iter().sum::<f32>() + tensor[1].iter().sum::<f32>()) / (N * N) as f32;
    let way: Vec<Vec2> = (0..N * N)
        .map(|i| {
            // Down where the paint shows no strands
            let (x, y, both) = (tensor[0][i] + plain, tensor[1][i], tensor[2][i]);
            Vec2::from_angle(0.5 * (2.0 * both).atan2(x - y + 1e-12)).perp()
        })
        .collect();
    let mut height = vec![0.0f32; N * N];
    for (thick, reach, share, seed) in [(1.3f32, 14usize, 0.5f32, 31u32), (3.2, 30, 0.65, 32), (8.0, 55, 0.45, 33)] {
        let mut v = combed(&way, thick, reach, seed);
        even(&mut v, &alpha);
        height.iter_mut().zip(v).for_each(|(h, v)| *h += v * share);
    }
    let mut painted = fine;
    even(&mut painted, &alpha);
    height.iter_mut().zip(painted).for_each(|(h, v)| *h = ((*h + 0.55 * v) * 0.55).clamp(-1.2, 1.2));
    let band = (0..N * N).map(|i| (near[i] / far[i].max(0.02) - 1.0).clamp(-0.6, 0.8)).collect();
    Ok(Field { way, height, band, alpha, depth: 1.0 })
}

/// Drawn once. Two that ask at the same time may both draw it, waiting for each other could block the thread pool.
pub fn field(path: &str) -> Result<Arc<Field>> {
    static DRAWN: LazyLock<Mutex<HashMap<String, Arc<Field>>>> = LazyLock::new(Mutex::default);
    let known = DRAWN.lock().expect("no painter panics").get(path).cloned();
    if let Some(f) = known {
        return Ok(f);
    }
    let f = Arc::new(draw(path)?);
    DRAWN.lock().expect("no painter panics").insert(path.into(), f.clone());
    Ok(f)
}

fn at(uv: Vec2) -> usize {
    let i = |v: f32| ((v * N as f32) as usize).min(N - 1);
    i(uv.y) * N + i(uv.x)
}

impl Field {
    /// Which way the hair runs here, in the picture.
    pub fn way(&self, uv: Vec2) -> Vec2 {
        self.way[at(uv)]
    }

    pub fn alpha(&self, uv: Vec2) -> f32 {
        self.alpha[at(uv)]
    }
}

/// Short hairs from their roots at `v` 0 to the longest tips at 1: height and alpha.
fn short(u: f32, v: f32) -> (f32, f32) {
    let wave = |per: i32, z: f32, seed: u32| noise(vec3(u * per as f32, z, 0.5), per, seed);
    let bend = v * v * (0.012 * wave(16, 0.0, 191) + 0.004 * wave(90, v * 1.5, 195));
    let u = u + bend;
    let at = |per: i32, z: f32, seed: u32| noise(vec3(u * per as f32, z, 0.5), per, seed);
    let hair = 0.75 * at(330, v * 2.0, 193) + 0.45 * at(170, v * 1.5, 196);
    // Wisps that run out to points, 0.6 to 2 mm apart on a head: one to three points of a screen from 1 to 3 m,
    // where they make a frayed edge. Wider ones are the teeth of a comb there, and single hairs average to nothing.
    // How far inside the nearest one, in texels
    let inside = [(60, 0.5, 0.72, 192), (110, 0.46, 0.85, 197), (190, 0.42, 0.92, 198)].map(|(per, lo, hi, seed): (i32, f32, f32, u32)| {
        let x = u * per as f32;
        let one = |cell: f32| {
            let any = |k: f32| 0.5 + 0.5 * noise(vec3(cell.rem_euclid(per as f32), k, 0.0), 0, seed);
            let (middle, long) = (cell + 0.2 + 0.6 * any(1.0), lo + (hi - lo) * any(2.0).powi(2));
            (0.75 * (1.0 - v / long) - (x - middle).abs() * (v / 0.3).min(1.0)) * N as f32 / per as f32
        };
        one(x.floor() - 1.0).max(one(x.floor())).max(one(x.floor() + 1.0))
    });
    // It slopes gently, so that the smaller mips keep the points. The cutoff is 0.35
    let edge = inside.into_iter().fold(f32::NEG_INFINITY, f32::max).max((0.42 - v) * 40.0);
    (hair, (0.35 + 0.16 * edge).clamp(0.0, 1.0))
}

pub fn image(key: &str) -> Result<Image> {
    let (path, map) = key.rsplit_once(':').ok_or_else(|| Error::new(format!("bad strands '{key}'")))?;
    let f = field(path)?;
    let keep = (N as f32 * KEPT) as usize;
    let part = |x: usize, y: usize| -> (f32, f32, f32) {
        if y < keep {
            let i = ((y as f32 / KEPT) as usize).min(N - 1) * N + x;
            // Frayed where the paint thins out
            let a = f.alpha[i];
            (f.height[i], f.band[i], (a + 1.6 * f.height[i] * a * (1.0 - a)).clamp(0.0, 1.0))
        } else {
            let (h, a) = short(x as f32 / N as f32, (y - keep) as f32 / (N - keep) as f32);
            (h, 0.0, a)
        }
    };
    let height = |x: usize, y: usize| part(x.min(N - 1), y.min(N - 1)).0;
    let pixels = (0..N * N)
        .into_par_iter()
        .flat_map_iter(|i| {
            let (x, y) = (i % N, i / N);
            let (h, band, alpha) = part(x, y);
            let c = match map {
                "nor" => {
                    let steep = 0.24 * f.depth;
                    let n = vec3((height(x.saturating_sub(1), y) - height(x + 1, y)) * steep, (height(x, y + 1) - height(x, y.saturating_sub(1))) * steep, 1.0);
                    let n = n.normalize() * 0.5 + 0.5;
                    [n.x, n.y, n.z, 1.0]
                }
                // Little light gets into the gaps, only the top of a strand shines
                "mr" => [(0.78 + 0.34 * h * f.depth.min(1.5)).clamp(0.2, 1.0), (0.8 - 0.15 * h).clamp(0.55, 0.98), 0.0, 1.0],
                _ => {
                    let v = linear_to_srgb((0.5 * (1.0 + 0.3 * band + 0.42 * f.depth * (h - 0.25 * (f.depth - 1.0)))).clamp(0.12, 1.0));
                    [v, v, v, alpha]
                }
            };
            c.map(|v| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u8)
        })
        .collect();
    Ok(Image { width: N as u32, height: N as u32, pixels })
}

/// A point for the noise that shapes locks.
pub fn uneven(p: Vec3, falls: bool) -> f32 {
    // Locks of long hair run down
    let p = if falls { p * vec3(1.0, 0.22, 1.0) } else { p };
    0.6 * noise(p * 62.0, 0, 201) + 0.4 * noise(p * 26.0, 0, 202)
}
