//! Procedural images: detail maps, plant cards, screens, labels, noise.

use std::f32::consts::{PI, TAU};

use cooker::scene::Image;
use glam::{Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::font::{draw_text, text_width};
use crate::noise::{Rng, fbm, noise, worley};
use crate::tex::linear_to_srgb;
use crate::{Error, Result};

pub fn generate(key: &str) -> Result<Image> {
    let (name, map) = key.split_once(':').unwrap_or((key, ""));
    let normal = map == "nor";
    Ok(match (name, map) {
        ("noise", _) => noise_image(),
        ("grime", _) => grime(),
        ("scratch", "mr") => scratch_mr(),
        ("scratch", _) => from_height(512, 1.2, scratch_height),
        ("ice", "nor") => from_height(1024, 5.0, ice_height),
        ("ice", _) => ice_base(),
        ("cactus", "nor") => from_height(1024, 3.0, cactus_height),
        ("cactus", _) => cactus_base(),
        ("fur", "nor") => fur().normal_image(),
        ("fur", _) => fur().color_image(false),
        ("hide", "nor") => from_height(512, 4.0, hide_height),
        ("hide", _) => hide_base(),
        ("solar", _) => solar(),
        ("screen", _) => screens(),
        ("label", _) => labels(),
        ("grass", _) => grass().image(normal),
        ("needles", _) => needles().image(normal),
        ("leaves", _) => leaves().image(normal),
        ("frond", _) => frond().image(normal),
        ("reed", _) => reed().image(normal),
        ("kelp", _) => kelp().image(normal),
        ("twigs", _) => twigs().image(normal),
        ("chainlink", _) => chainlink().image(normal),
        _ => return Err(Error::new(format!("no generator for '{key}'"))),
    })
}

fn byte(v: f32) -> u8 {
    (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u8
}

/// Fills an image from texture coordinates, values are stored as they are.
fn fill(w: u32, h: u32, f: impl Fn(Vec2) -> [f32; 4] + Sync) -> Image {
    let pixels = (0..w * h)
        .into_par_iter()
        .with_min_len(1024)
        .flat_map_iter(|i| {
            f(vec2(((i % w) as f32 + 0.5) / w as f32, ((i / w) as f32 + 0.5) / h as f32)).map(byte)
        })
        .collect();
    Image { width: w, height: h, pixels }
}

fn srgb(c: Vec3) -> [f32; 4] {
    [linear_to_srgb(c.x), linear_to_srgb(c.y), linear_to_srgb(c.z), 1.0]
}

/// Tileable normal map (y up) of a height function on 0..1.
fn from_height(size: u32, strength: f32, h: impl Fn(Vec2) -> f32 + Sync) -> Image {
    let heights: Vec<f32> = (0..size * size)
        .into_par_iter()
        .map(|i| h(vec2((i % size) as f32 + 0.5, (i / size) as f32 + 0.5) / size as f32))
        .collect();
    let at = |x: u32, y: u32| heights[((y % size) * size + x % size) as usize];
    let pixels = (0..size * size)
        .flat_map(|i| {
            let (x, y) = (i % size, i / size);
            let dx = at(x + 1, y) - at(x + size - 1, y);
            let dy = at(x, y + 1) - at(x, y + size - 1);
            let n = vec3(-dx * strength, dy * strength, 1.0).normalize();
            [byte(n.x * 0.5 + 0.5), byte(n.y * 0.5 + 0.5), byte(n.z * 0.5 + 0.5), 255]
        })
        .collect();
    Image { width: size, height: size, pixels }
}

/// r: soft fractal noise, g: cellular foam, b: fine noise, a: 1. All tile.
/// Relief and shine of a texture that comes without, read from its light and dark.
pub fn relief(key: &str) -> Result<Image> {
    let bad = || Error::new(format!("bad relief '{key}'"));
    let (kind, rest) = key.split_once(':').ok_or_else(bad)?;
    let (path, map) = rest.rsplit_once(':').ok_or_else(bad)?;
    let image = crate::tex::shrink(&crate::tex::read_image(&crate::tex::download(path))?, 1024);
    let (w, h) = (image.width as i32, image.height as i32);
    let texels = image.pixels.as_chunks::<4>().0;
    let luma = |p: &[u8; 4]| (f32::from(p[0]) * 0.3 + f32::from(p[1]) * 0.59 + f32::from(p[2]) * 0.11) / 255.0;
    let (sum, weight) = texels.iter().fold((0.0f32, 1e-3f32), |(s, w), p| (s + luma(p) * f32::from(p[3]) / 255.0, w + f32::from(p[3]) / 255.0));
    let mean = sum / weight;
    // Deviation from the mean, flat where nothing is drawn
    let at = |x: i32, y: i32| {
        let p = &texels[(y.clamp(0, h - 1) * w + x.clamp(0, w - 1)) as usize];
        (luma(p) / mean.max(0.02) - 1.0).clamp(-1.0, 1.5) * (f32::from(p[3]) / 128.0).min(1.0)
    };
    let (steep, shine): (f32, fn(f32) -> f32) = match kind {
        // Dark gaps between the strands don't shine
        "hair" => (0.28, |v| 0.62 - 0.2 * v),
        // Scuffs are light and dull, wax is dark and smooth
        "leather" => (0.3, |v| 0.5 + 0.22 * v),
        // The iris lies under the cornea, the white is only moist
        "eye" => (0.0, |v| if v < -0.35 { 0.05 } else { 0.05 + 0.13 * ((v + 0.35) * 4.0).min(1.0) }),
        _ => return Err(bad()),
    };
    Ok(fill(image.width, image.height, |uv| {
        let (x, y) = ((uv.x * w as f32) as i32, (uv.y * h as f32) as i32);
        if map == "nor" {
            let n = vec3((at(x - 1, y) - at(x + 1, y)) * steep, (at(x, y + 1) - at(x, y - 1)) * steep, 1.0).normalize() * 0.5 + 0.5;
            [n.x, n.y, n.z, 1.0]
        } else {
            [1.0, shine(at(x, y)).clamp(0.04, 0.95), 0.0, 1.0]
        }
    }))
}

fn noise_image() -> Image {
    fill(512, 512, |p| {
        let q = p.extend(0.0);
        let soft = fbm(q * 6.0, 5, 6, 1) * 0.75 + 0.5;
        let (a, b) = worley(q * 10.0, 10, 7);
        let (c, d) = worley(q * 24.0, 24, 9);
        let foam = (1.0 - (b - a) * 2.2).max(0.0) * 0.7 + (1.0 - (d - c) * 2.5).max(0.0) * 0.4;
        [soft, foam, fbm(q * 48.0, 3, 48, 3) * 0.8 + 0.5, 1.0]
    })
}

fn scratches(p: Vec2, count: u32, seed: u64) -> f32 {
    let mut rng = Rng::new(seed);
    let mut best: f32 = 0.0;
    for _ in 0..count {
        let a = vec2(rng.f(), rng.f());
        let dir = Vec2::from_angle(rng.range(0.0, TAU)) * rng.range(0.03, 0.22);
        let depth = rng.range(0.2, 1.0);
        let mut q = p - a;
        q -= q.round();
        let t = (q.dot(dir) / dir.length_squared()).clamp(0.0, 1.0);
        let d = q.distance(dir * t) * 512.0;
        best = best.max(depth * (1.2 - d).clamp(0.0, 1.0));
    }
    best
}

fn scratch_height(p: Vec2) -> f32 {
    let q = p.extend(0.0);
    -scratches(p, 90, 5) * 0.35 + fbm(q * 12.0, 4, 12, 4) * 0.35 + noise(q * 90.0, 90, 8) * 0.12
}

/// Neutral wear: smudges, fine dirt and faint streaks, mean around 0.8.
fn grime() -> Image {
    fill(1024, 1024, |p| {
        let q = p.extend(0.0);
        let smudge = fbm(q * 4.0, 6, 4, 61) * 0.5 + 0.5;
        let dirt = (fbm(q * 7.0, 6, 7, 73) * 2.2 - 0.25).clamp(0.0, 1.0);
        let streak = fbm(vec3(p.x * 40.0, p.y * 4.0, 0.0) , 3, 0, 5) * 0.06;
        let v = 0.8 + smudge * 0.2 + streak * (PI * p.x).sin() * (PI * p.y).sin();
        let c = Vec3::splat(v) * (1.0 - scratches(p, 90, 5) * 0.12);
        srgb(c.lerp(vec3(0.42, 0.37, 0.3), dirt * 0.22))
    })
}

/// Roughness around 0.8 with smudges and scratches, metalness 1. Factors scale both.
fn scratch_mr() -> Image {
    fill(512, 512, |p| {
        let q = p.extend(0.0);
        let smudge = fbm(q * 5.0, 5, 5, 21) * 0.5 + 0.5;
        let grime = fbm(q * 9.0, 5, 9, 33).max(0.0);
        let r = 0.62 + smudge * 0.35 + scratches(p, 90, 5) * 0.2 + grime * 0.25;
        [1.0, r, 1.0 - (grime * 1.6 - 0.35).clamp(0.0, 0.7), 1.0]
    })
}

/// Distance to the nearest of a few long fractures, 0 on them.
fn fracture(p: Vec2, scale: i32, seed: u32) -> f32 {
    let q = p.extend(0.0) * scale as f32;
    let bend = vec3(fbm(q, 4, scale, seed + 1), fbm(q, 4, scale, seed + 2), 0.0) * 0.55;
    noise(q + bend, scale, seed).abs()
}

fn ice_height(p: Vec2) -> f32 {
    let q = p.extend(0.0);
    let steps = (fbm(q * 3.0, 4, 3, 2) * 5.0).floor() / 5.0;
    steps * 0.12 + fbm(q * 7.0, 5, 7, 5) * 0.3 + (fracture(p, 3, 21) * 14.0).min(1.0) * 0.16 + fbm(q * 48.0, 2, 48, 9) * 0.03
}

/// Old ice: white and full of air where it weathered, deep blue along fresh breaks.
fn ice_base() -> Image {
    fill(1024, 1024, |p| {
        let q = p.extend(0.0);
        let cloud = (fbm(q * 3.0, 6, 3, 11) * 0.9 + 0.62).clamp(0.0, 1.0);
        let grain = fbm(q * 40.0, 3, 40, 12) * 0.5 + 0.5;
        let c = vec3(0.17, 0.31, 0.37).lerp(vec3(0.62, 0.69, 0.71), cloud) * (0.86 + 0.28 * grain);
        let line = (1.0 - fracture(p, 3, 21) * 22.0).max(0.0);
        let fine = (1.0 - fracture(p, 9, 33) * 16.0).max(0.0) * 0.35;
        let dirt = ((fbm(q * 5.0, 5, 5, 40) - 0.22) * 3.0).clamp(0.0, 1.0) * 0.45;
        srgb((c + Vec3::splat(line * 0.22 + fine * 0.18)).lerp(vec3(0.2, 0.19, 0.17), dirt))
    })
}

fn cactus_height(p: Vec2) -> f32 {
    let q = p.extend(0.0);
    let (a, b) = worley(q * 60.0, 60, 7);
    (b - a).min(0.3) * 0.25 + fbm(q * 12.0, 4, 12, 8) * 0.25
}

/// Waxy grey green with corky scars and pale scratches.
fn cactus_base() -> Image {
    fill(1024, 1024, |p| {
        let q = p.extend(0.0);
        let tone = fbm(q * 5.0, 5, 5, 3) * 0.5 + 0.5;
        let c = vec3(0.08, 0.095, 0.05).lerp(vec3(0.125, 0.135, 0.078), tone);
        let cork = ((fbm(q * 4.0, 6, 4, 14) - 0.14) * 5.0).clamp(0.0, 1.0);
        let speck = ((noise(q * 90.0, 90, 4) - 0.35) * 3.0).clamp(0.0, 1.0);
        let c = c.lerp(vec3(0.21, 0.165, 0.105) * (0.75 + 0.5 * tone), cork * 0.3);
        srgb(c * (1.0 + speck * 0.5))
    })
}

fn hide_height(p: Vec2) -> f32 {
    let q = p.extend(0.0);
    let (a, b) = worley(q * 14.0, 14, 5);
    let (c, d) = worley(q * 40.0, 40, 6);
    (b - a).min(0.4) * 0.9 + (d - c).min(0.4) * 0.3 + fbm(q * 5.0, 4, 5, 9) * 0.5
}

fn hide_base() -> Image {
    fill(512, 512, |p| {
        let q = p.extend(0.0);
        let (a, b) = worley(q * 14.0, 14, 5);
        let groove = 1.0 - ((b - a) * 4.0).min(1.0);
        let blotch = fbm(q * 4.0, 5, 4, 12) * 0.5 + 0.5;
        let c = vec3(0.10, 0.085, 0.07).lerp(vec3(0.2, 0.13, 0.1), blotch);
        srgb(c * (1.0 - groove * 0.55))
    })
}

fn solar() -> Image {
    fill(1024, 1024, |p| {
        // Six by ten cells.
        let g = p * vec2(6.0, 10.0);
        let f = g.fract();
        let edge = f.min(Vec2::ONE - f) * vec2(10.0, 6.0);
        let gap = edge.min_element() < 0.18;
        let bus = ((f.x - 0.3).abs() < 0.012) || ((f.x - 0.7).abs() < 0.012);
        let finger = (f.y * 22.0).fract() < 0.1;
        let dust = (fbm(p.extend(0.0) * 5.0, 6, 5, 8) * 0.5 + 0.35).clamp(0.0, 1.0) * (0.25 + p.y * 0.35);
        let tone = noise(g.floor().extend(0.5) * 3.7, 0, 5) * 0.012;
        let cell = if gap {
            vec3(0.25, 0.26, 0.27)
        } else if bus {
            vec3(0.4, 0.4, 0.42)
        } else if finger {
            vec3(0.035, 0.05, 0.1)
        } else {
            vec3(0.008 + tone.abs(), 0.018 + tone.abs(), 0.06 + tone)
        };
        srgb(cell.lerp(vec3(0.33, 0.26, 0.17), dust))
    })
}

/// Colour, alpha and normal buffer for drawing plants with strokes. y runs down.
struct Canvas {
    w: i32,
    h: i32,
    color: Vec<Vec3>,
    alpha: Vec<f32>,
    normal: Vec<Vec3>,
    wrap: bool,
}

impl Canvas {
    fn new(w: i32, h: i32) -> Self {
        let n = (w * h) as usize;
        Self {
            w,
            h,
            color: vec![Vec3::ZERO; n],
            alpha: vec![0.0; n],
            normal: vec![Vec3::Z; n],
            wrap: false,
        }
    }

    fn put(&mut self, x: i32, y: i32, cover: f32, color: Vec3, normal: Vec3) {
        let (x, y) = if self.wrap {
            (x.rem_euclid(self.w), y.rem_euclid(self.h))
        } else if x < 0 || y < 0 || x >= self.w || y >= self.h {
            return;
        } else {
            (x, y)
        };
        let i = (y * self.w + x) as usize;
        self.color[i] = self.color[i].lerp(color, if self.alpha[i] > 0.0 { cover } else { 1.0 });
        self.normal[i] = self.normal[i].lerp(normal, cover);
        self.alpha[i] = self.alpha[i].max(cover);
    }

    /// Tapered round stroke.
    fn stroke(&mut self, a: Vec2, b: Vec2, ra: f32, rb: f32, color: Vec3) {
        let m = ra.max(rb) + 1.0;
        let (lo, hi) = (a.min(b) - m, a.max(b) + m);
        let ab = b - a;
        let side = ab.perp().normalize_or(Vec2::X);
        for y in lo.y.floor() as i32..=hi.y.ceil() as i32 {
            for x in lo.x.floor() as i32..=hi.x.ceil() as i32 {
                let p = vec2(x as f32 + 0.5, y as f32 + 0.5);
                let t = ((p - a).dot(ab) / ab.length_squared().max(1e-6)).clamp(0.0, 1.0);
                let q = p - (a + ab * t);
                let r = ra + (rb - ra) * t;
                let cover = (r - q.length() + 0.5).clamp(0.0, 1.0);
                if cover > 0.0 {
                    let s = (q.dot(side) / r.max(0.5)).clamp(-0.9, 0.9);
                    let n = vec3(side.x * s, -side.y * s, (1.0 - s * s).sqrt());
                    self.put(x, y, cover, color * (0.75 + 0.35 * n.z), n);
                }
            }
        }
    }

    /// Curved leaf with a midrib. `width` is the largest half width, `power` moves it along.
    fn leaf(&mut self, a: Vec2, b: Vec2, bend: f32, width: f32, power: f32, color: Vec3) {
        let ab = b - a;
        let (len, dir) = (ab.length(), ab.normalize_or(Vec2::Y));
        let side = dir.perp();
        let m = width + bend.abs() * len + 2.0;
        let (lo, hi) = (a.min(b) - m, a.max(b) + m);
        for y in lo.y.floor() as i32..=hi.y.ceil() as i32 {
            for x in lo.x.floor() as i32..=hi.x.ceil() as i32 {
                let p = vec2(x as f32 + 0.5, y as f32 + 0.5) - a;
                let t = p.dot(dir) / len;
                if !(0.0..=1.0).contains(&t) {
                    continue;
                }
                let s = p.dot(side) - bend * len * (t * PI).sin();
                let half = width * (PI * t.powf(power)).sin().max(0.0).powf(0.8);
                let cover = (half - s.abs() + 0.5).clamp(0.0, 1.0);
                if cover > 0.0 {
                    let rib = (1.0 - s.abs() / (width * 0.07 + 0.6)).max(0.0);
                    let vein = ((t * 16.0 + s.abs() / width * 1.6).fract() < 0.14) as i32 as f32;
                    let edge = (s.abs() / half.max(1.0)).powi(4);
                    let c = color * (0.92 + rib * 0.5 + vein * 0.12) * (1.0 - edge * 0.25);
                    let tilt = (s / width).clamp(-1.0, 1.0) * 0.55;
                    let n = vec3(side.x * tilt, -side.y * tilt, 1.0).normalize();
                    self.put(x, y, cover, c, n);
                }
            }
        }
    }

    fn image(&self, normal: bool) -> Image {
        if normal { self.normal_image() } else { self.color_image(true) }
    }

    fn color_image(&self, alpha: bool) -> Image {
        // Transparent texels take the mean colour, so mips and filtering don't darken edges.
        let (mut sum, mut weight) = (Vec3::ZERO, 1e-6);
        for (c, a) in self.color.iter().zip(&self.alpha) {
            sum += *c * *a;
            weight += a;
        }
        let mean = sum / weight;
        let pixels = self
            .color
            .iter()
            .zip(&self.alpha)
            .flat_map(|(c, a)| {
                let c = if *a > 0.0 { mean.lerp(*c, (a * 2.0).min(1.0)) } else { mean };
                let [r, g, b, _] = srgb(c).map(byte);
                [r, g, b, if alpha { byte(*a) } else { 255 }]
            })
            .collect();
        Image { width: self.w as u32, height: self.h as u32, pixels }
    }

    fn normal_image(&self) -> Image {
        let pixels = self
            .normal
            .iter()
            .flat_map(|n| {
                let n = n.normalize_or(Vec3::Z) * 0.5 + 0.5;
                [byte(n.x), byte(n.y), byte(n.z), 255]
            })
            .collect();
        Image { width: self.w as u32, height: self.h as u32, pixels }
    }
}

fn fur() -> Canvas {
    let mut c = Canvas::new(512, 512);
    c.wrap = true;
    let mut rng = Rng::new(77);
    c.color.fill(Vec3::splat(0.32));
    c.alpha.fill(1.0);
    for _ in 0..9000 {
        let a = vec2(rng.range(0.0, 512.0), rng.range(0.0, 512.0));
        let clump = noise((a / 512.0 * 9.0).extend(0.0), 9, 3);
        let dir = vec2(clump * 0.7 + rng.range(-0.18, 0.18), 1.0).normalize();
        let tone = rng.range(0.28, 0.95) + clump * 0.18;
        let len = rng.range(18.0, 42.0);
        let mid = a + dir * len * 0.6;
        c.stroke(a, mid, 1.5, 1.2, Vec3::splat(tone * 0.8));
        c.stroke(mid, a + dir * len + vec2(clump * 5.0, 0.0), 1.2, 0.4, Vec3::splat(tone));
    }
    c
}

/// Eight blade variants side by side, roots at the bottom (v = 1).
fn grass() -> Canvas {
    let mut c = Canvas::new(512, 512);
    let mut rng = Rng::new(3);
    for i in 0..8 {
        let x = 32.0 + 64.0 * i as f32;
        let dry = i >= 4;
        let base = if dry { vec3(0.42, 0.33, 0.16) } else { vec3(0.16, 0.2, 0.06) };
        for k in 0..if i % 4 == 3 { 5 } else { 2 } {
            let color = base * rng.range(0.7, 1.25);
            let root = vec2(x + rng.range(-8.0, 8.0), 512.0);
            let top = vec2(x + rng.range(-20.0, 20.0), rng.range(6.0, 90.0) + 60.0 * k as f32);
            let mid = root.lerp(top, 0.55) + vec2(rng.range(-6.0, 6.0), 0.0);
            c.stroke(root, mid, 5.5, 4.6, color * 0.75);
            c.stroke(mid, top, 4.6, 0.5, color);
        }
        if i % 4 == 2 {
            // Seed head
            for k in 0..14 {
                let y = 20.0 + 9.0 * k as f32;
                let s = if k % 2 == 0 { 1.0 } else { -1.0 };
                c.leaf(vec2(x, y + 14.0), vec2(x + s * 11.0, y), 0.0, 4.0, 1.0, vec3(0.45, 0.33, 0.17));
            }
        }
    }
    c
}

/// A flat pine branch: root at the bottom centre, tip at the top.
fn needles() -> Canvas {
    let mut c = Canvas::new(1024, 1024);
    let mut rng = Rng::new(11);
    let bark = vec3(0.12, 0.075, 0.045);
    let mut twigs = vec![(vec2(512.0, 1020.0), vec2(512.0, 60.0), 9.0f32)];
    for i in 0..15 {
        let f = i as f32 / 15.0;
        let y = 930.0 - 800.0 * f;
        let s = if i % 2 == 0 { 1.0 } else { -1.0 };
        let len = 440.0 * (1.0 - f).powf(0.75) * rng.range(0.85, 1.05) + 60.0;
        let from = vec2(512.0, y);
        let to = from + vec2(s * len, -len * rng.range(0.45, 0.7));
        twigs.push((from, to, 5.0));
        for k in 1..4 {
            let g = k as f32 / 4.2;
            let at = from.lerp(to, g);
            let sub = len * 0.34 * (1.1 - g);
            let up = if k % 2 == 0 { 1.0 } else { -1.0 };
            twigs.push((at, at + vec2(s * sub * 0.9, -sub * if up > 0.0 { 1.0 } else { 0.05 }), 3.0));
        }
    }
    for &(a, b, r) in &twigs {
        c.stroke(a, b, r, r * 0.4, bark);
    }
    for &(a, b, _) in &twigs {
        let len = a.distance(b);
        let dir = (b - a).normalize();
        let n = (len / 2.6) as i32;
        for i in 0..n {
            let f = (i as f32 + rng.f()) / n as f32;
            for s in [1.0, -1.0] {
                let spread = rng.range(0.45, 1.05);
                let d = (dir + dir.perp() * s * spread).normalize();
                let l = rng.range(24.0, 44.0) * (1.05 - f * 0.4);
                let tone = rng.range(0.6, 1.35);
                let color = vec3(0.055, 0.105, 0.04) * tone
                    + if rng.f() < 0.06 { vec3(0.13, 0.05, 0.0) } else { Vec3::ZERO };
                let p = a.lerp(b, f);
                c.stroke(p, p + d * l, 2.4, 1.0, color);
            }
        }
    }
    c
}

/// Four leafy twigs, one per quarter, roots at the bottom centre of each.
fn leaves() -> Canvas {
    let mut c = Canvas::new(1024, 1024);
    let mut rng = Rng::new(23);
    for q in 0..4 {
        let o = vec2((q % 2) as f32 * 512.0, (q / 2) as f32 * 512.0);
        let root = o + vec2(256.0, 508.0);
        let top = o + vec2(256.0 + rng.range(-40.0, 40.0), 60.0);
        c.stroke(root, top, 5.0, 1.5, vec3(0.1, 0.07, 0.04));
        for i in 0..22 {
            let f = 0.12 + 0.88 * i as f32 / 22.0;
            let s = if i % 2 == 0 { 1.0 } else { -1.0 };
            let p = root.lerp(top, f);
            let d = vec2(s * rng.range(0.6, 1.1), -rng.range(0.25, 0.9)).normalize();
            let l = rng.range(90.0, 170.0) * (1.15 - f * 0.5);
            let color = vec3(0.09, 0.14, 0.045) * rng.range(0.65, 1.35)
                + if rng.f() < 0.15 { vec3(0.1, 0.045, 0.0) } else { Vec3::ZERO };
            c.leaf(p, p + d * l, rng.range(-0.08, 0.08), l * rng.range(0.17, 0.24), 0.8, color);
        }
    }
    c
}

fn frond() -> Canvas {
    let mut c = Canvas::new(1024, 2048);
    let mut rng = Rng::new(31);
    let (root, top) = (vec2(512.0, 2044.0), vec2(512.0, 30.0));
    for i in 0..112 {
        let f = i as f32 / 112.0;
        for s in [1.0, -1.0] {
            if rng.f() < 0.05 {
                continue;
            }
            let p = root.lerp(top, 0.09 + f * 0.91);
            let l = 485.0 * (PI * (0.14 + f * 0.8)).sin().powf(0.55) * rng.range(0.82, 1.03);
            let droop = 0.42 + 0.75 * f + rng.range(-0.1, 0.1);
            let dry = rng.f().powi(4);
            let color = vec3(0.075, 0.115, 0.035).lerp(vec3(0.17, 0.185, 0.06), rng.f()).lerp(vec3(0.34, 0.25, 0.12), dry);
            let d = vec2(s, -droop).normalize();
            c.leaf(p, p + d * l, 0.045 * s, rng.range(10.0, 14.0), 0.55, color);
            // Withered tips
            c.stroke(p + d * l * 0.86, p + d * l * 0.99, 3.0, 0.6, vec3(0.3, 0.22, 0.11));
        }
    }
    c.stroke(root, top, 15.0, 2.5, vec3(0.2, 0.19, 0.08));
    c
}

fn reed() -> Canvas {
    let mut c = Canvas::new(512, 1024);
    let mut rng = Rng::new(41);
    for i in 0..16 {
        let x = rng.range(150.0, 362.0);
        let top = vec2(x + rng.range(-140.0, 140.0), rng.range(30.0, 420.0));
        let root = vec2(x, 1023.0);
        let mid = root.lerp(top, 0.6) + vec2(rng.range(-15.0, 15.0), 0.0);
        let color = vec3(0.2, 0.19, 0.07).lerp(vec3(0.4, 0.3, 0.14), rng.f()) * rng.range(0.7, 1.15);
        let r = if i % 4 == 0 { 4.0 } else { 7.0 };
        c.stroke(root, mid, r, r * 0.8, color * 0.8);
        c.stroke(mid, top, r * 0.8, if i % 4 == 0 { 2.5 } else { 0.6 }, color);
        if i % 4 == 0 {
            let d = (top - mid).normalize();
            c.stroke(top, top + d * 90.0, 12.0, 11.0, vec3(0.13, 0.065, 0.03));
            c.stroke(top + d * 90.0, top + d * 125.0, 2.0, 1.0, color);
        }
    }
    c
}

fn kelp() -> Canvas {
    let mut c = Canvas::new(512, 1024);
    let mut rng = Rng::new(43);
    for i in 0..26 {
        let f = i as f32 / 26.0;
        let s = if i % 2 == 0 { 1.0 } else { -1.0 };
        let p = vec2(256.0 + (f * 9.0).sin() * 24.0, 1000.0 - 930.0 * f);
        let color = vec3(0.11, 0.09, 0.02) * rng.range(0.6, 1.4);
        c.leaf(p, p + vec2(s * 215.0, -rng.range(40.0, 130.0)), 0.08 * s, 30.0, 0.6, color);
        c.stroke(p, p + vec2(s * 16.0, -6.0), 9.0, 7.0, vec3(0.2, 0.15, 0.04));
    }
    for i in 0..40 {
        let at = |i: i32| {
            let f = i as f32 / 40.0;
            vec2(256.0 + (f * 9.0).sin() * 24.0, 1023.0 - 990.0 * f)
        };
        c.stroke(at(i), at(i + 1), 6.0, 6.0, vec3(0.14, 0.1, 0.03));
    }
    c
}

/// Bare dead twigs, root at the bottom centre.
fn twigs() -> Canvas {
    fn grow(c: &mut Canvas, rng: &mut Rng, p: Vec2, dir: f32, len: f32, r: f32, depth: u32) {
        let mut at = p;
        let mut angle = dir;
        let steps = 5;
        for i in 0..steps {
            angle += rng.range(-0.22, 0.22);
            let next = at + vec2(angle.sin(), -angle.cos()) * len / steps as f32;
            let k = 1.0 - i as f32 / steps as f32 * 0.6;
            c.stroke(at, next, r * k, r * (k - 0.12), vec3(0.2, 0.165, 0.125) * rng.range(0.8, 1.15));
            at = next;
            if depth > 0 && i > 0 {
                let s = if (i + depth).is_multiple_of(2) { 1.0 } else { -1.0 };
                let turn = angle + s * rng.range(0.4, 0.95);
                let sub = len * rng.range(0.45, 0.62);
                grow(c, rng, at, turn, sub, r * k * 0.6, depth - 1);
            }
        }
    }
    let mut c = Canvas::new(1024, 1024);
    let mut rng = Rng::new(57);
    for a in [-0.35, 0.0, 0.4] {
        grow(&mut c, &mut rng, vec2(512.0, 1020.0), a, 700.0, 9.0, 3);
    }
    c
}

/// Tileable fence mesh, 4 by 4 diamonds.
fn chainlink() -> Canvas {
    let mut c = Canvas::new(512, 512);
    c.wrap = true;
    for i in -4..8 {
        let x = i as f32 * 128.0;
        c.stroke(vec2(x, 0.0), vec2(x + 512.0, 512.0), 7.0, 7.0, vec3(0.27, 0.25, 0.23));
        c.stroke(vec2(x + 512.0, 0.0), vec2(x, 512.0), 7.0, 7.0, vec3(0.24, 0.22, 0.2));
    }
    c
}

/// Simple RGB painter for flat graphics.
struct Paint {
    w: i32,
    h: i32,
    px: Vec<[f32; 4]>,
}

impl Paint {
    fn new(w: i32, h: i32, c: [f32; 4]) -> Self {
        Self { w, h, px: vec![c; (w * h) as usize] }
    }

    fn blend(&mut self, x: i32, y: i32, a: f32, c: Vec3) {
        if x >= 0 && y >= 0 && x < self.w && y < self.h {
            let p = &mut self.px[(y * self.w + x) as usize];
            for i in 0..3 {
                p[i] += (c[i] - p[i]) * a;
            }
            p[3] = p[3].max(a);
        }
    }

    fn rect(&mut self, x: i32, y: i32, w: i32, h: i32, c: Vec3) {
        for j in y..y + h {
            for i in x..x + w {
                self.blend(i, j, 1.0, c);
            }
        }
    }

    fn frame(&mut self, x: i32, y: i32, w: i32, h: i32, t: i32, c: Vec3) {
        self.rect(x, y, w, t, c);
        self.rect(x, y + h - t, w, t, c);
        self.rect(x, y, t, h, c);
        self.rect(x + w - t, y, t, h, c);
    }

    fn line(&mut self, a: Vec2, b: Vec2, r: f32, c: Vec3) {
        let ab = b - a;
        let (lo, hi) = (a.min(b) - r - 1.0, a.max(b) + r + 1.0);
        for y in lo.y as i32..=hi.y as i32 {
            for x in lo.x as i32..=hi.x as i32 {
                let p = vec2(x as f32 + 0.5, y as f32 + 0.5);
                let t = ((p - a).dot(ab) / ab.length_squared().max(1e-6)).clamp(0.0, 1.0);
                let cover = (r - p.distance(a + ab * t) + 0.5).clamp(0.0, 1.0);
                self.blend(x, y, cover, c);
            }
        }
    }

    fn shape(&mut self, x: i32, y: i32, w: i32, h: i32, c: Vec3, inside: impl Fn(Vec2) -> bool) {
        for j in 0..h {
            for i in 0..w {
                let mut hit = 0;
                for s in 0..4 {
                    let p = vec2(
                        (i as f32 + 0.25 + 0.5 * (s % 2) as f32) / w as f32,
                        (j as f32 + 0.25 + 0.5 * (s / 2) as f32) / h as f32,
                    );
                    hit += i32::from(inside(p * 2.0 - 1.0));
                }
                self.blend(x + i, y + j, hit as f32 / 4.0, c);
            }
        }
    }

    fn text(&mut self, s: &str, mono: bool, x: i32, y: i32, px: f32, c: Vec3) {
        draw_text(s, mono, vec2(x as f32, y as f32), px, |x, y, a| self.blend(x, y, a, c));
    }

    fn centred(&mut self, s: &str, x: i32, y: i32, px: f32, c: Vec3) {
        let w = text_width(s, false, px);
        self.text(s, false, x - (w / 2.0) as i32, y, px, c);
    }

    fn image(&self) -> Image {
        let pixels = self.px.iter().flat_map(|p| {
            let c = srgb(vec3(p[0], p[1], p[2]));
            [byte(c[0]), byte(c[1]), byte(c[2]), byte(p[3])]
        });
        Image { width: self.w as u32, height: self.h as u32, pixels: pixels.collect() }
    }
}

/// Region of a display in the screen atlas (4 x 2 cells).
pub fn screen(i: usize) -> [f32; 4] {
    let (x, y) = ((i % 4) as f32, (i / 4) as f32);
    [x * 0.25 + 0.004, y * 0.5 + 0.008, 0.242, 0.484]
}

fn screens() -> Image {
    const S: i32 = 256;
    let mut p = Paint::new(S * 4, S * 2, [0.004, 0.008, 0.01, 1.0]);
    let mut rng = Rng::new(9);
    let cyan = vec3(0.1, 0.75, 0.9);
    let green = vec3(0.15, 0.9, 0.3);
    let amber = vec3(1.0, 0.5, 0.06);
    let red = vec3(1.0, 0.1, 0.05);
    let cell = |i: i32| (i % 4 * S, i / 4 * S);

    let (x, y) = cell(0);
    let lines = ["> ATLAS NODE 07", "LINK........LOST", "CO2     1184 ppm", "TEMP    +41.7 C", "SEA LVL  +11.3 m",
        "GRID       OFF", "RESERVE     12 %", "> RESTART CORE?", "> _"];
    for (i, l) in lines.iter().enumerate() {
        p.text(l, true, x + 14, y + 14 + 25 * i as i32, 22.0, green * 0.8);
    }
    let (x, y) = cell(1);
    for i in 1..8 {
        p.rect(x + 14, y + 30 * i, 228, 1, cyan * 0.12);
        p.rect(x + 30 * i, y + 34, 1, 200, cyan * 0.12);
    }
    p.text("POWER kW", true, x + 14, y + 6, 20.0, cyan);
    for (c, seed) in [(cyan, 1), (amber, 5)] {
        let v = |i: i32| y as f32 + 140.0 - fbm(vec3(i as f32 * 0.09, seed as f32, 0.0), 4, 0, seed) * 110.0;
        for i in 0..56 {
            let px = |i: i32| x as f32 + 16.0 + i as f32 * 4.0;
            p.line(vec2(px(i), v(i)), vec2(px(i + 1), v(i + 1)), 1.6, c);
        }
    }
    let (x, y) = cell(2);
    p.text("STORAGE", true, x + 14, y + 8, 20.0, amber);
    for i in 0..9 {
        let h = (rng.range(0.15, 1.0) * 180.0) as i32;
        p.frame(x + 16 + i * 25, y + 46, 19, 190, 1, amber * 0.3);
        p.rect(x + 18 + i * 25, y + 234 - h, 15, h, if h < 50 { red } else { amber * 0.8 });
    }
    let (x, y) = cell(3);
    let c0 = vec2(x as f32 + 128.0, y as f32 + 128.0);
    for r in [38.0f32, 76.0, 112.0] {
        for i in 0..72 {
            let a = |i: i32| c0 + Vec2::from_angle(i as f32 / 72.0 * TAU) * r;
            p.line(a(i), a(i + 1), 0.8, green * 0.45);
        }
    }
    for i in 0..40 {
        let a = Vec2::from_angle(-0.9 - i as f32 * 0.018);
        p.line(c0, c0 + a * 112.0, 0.9, green * (0.5 * (1.0 - i as f32 / 40.0)));
    }
    for _ in 0..7 {
        let q = c0 + Vec2::from_angle(rng.range(0.0, TAU)) * rng.range(20.0, 100.0);
        p.line(q, q, 4.0, green);
    }
    let (x, y) = cell(4);
    p.frame(x + 10, y + 10, 236, 236, 2, cyan * 0.5);
    p.text("ASSEMBLY 4/9", true, x + 20, y + 16, 19.0, cyan);
    for _ in 0..26 {
        let (bx, by) = (x + 24 + rng.below(18) as i32 * 11, y + 48 + rng.below(15) as i32 * 12);
        p.frame(bx, by, 10 + rng.below(4) as i32 * 11, 8 + rng.below(3) as i32 * 12, 1, cyan * rng.range(0.3, 0.9));
    }
    let (x, y) = cell(5);
    p.rect(x, y, S, S, red * 0.05);
    p.shape(x + 68, y + 24, 120, 112, red, |q| q.y > q.x.abs() * 2.0 - 1.0 && !(q.y > q.x.abs() * 2.0 - 0.62 && q.y < 0.82));
    p.rect(x + 124, y + 66, 9, 34, red);
    p.rect(x + 124, y + 108, 9, 9, red);
    p.centred("CONTAINMENT", x + 128, y + 150, 32.0, red);
    p.centred("FAILURE", x + 128, y + 190, 40.0, red);
    let (x, y) = cell(6);
    p.centred("72%", x + 128, y + 40, 96.0, cyan);
    p.centred("CHARGE", x + 128, y + 140, 34.0, cyan * 0.7);
    p.frame(x + 28, y + 192, 200, 30, 2, cyan);
    p.rect(x + 33, y + 197, 137, 20, cyan);
    let (x, y) = cell(7);
    for j in 0..12 {
        for i in 0..20 {
            let v = rng.f();
            let c = if v > 0.93 { red } else if v > 0.8 { amber } else { cyan * v * 0.6 };
            p.rect(x + 9 + i * 12, y + 9 + j * 20, 9, 14, c);
        }
    }
    // Scan lines
    for y in (0..S * 2).step_by(3) {
        for x in 0..S * 4 {
            p.blend(x, y, 0.25, Vec3::ZERO);
        }
    }
    p.image()
}

/// Region of a named label.
pub fn label(name: &str) -> [f32; 4] {
    let (x, y, w, h) = match name {
        "billboard" => (0, 0, 1024, 512),
        "hazard" => (0, 512, 512, 64),
        "danger" => (0, 576, 256, 128),
        "fuel" => (256, 576, 256, 128),
        "cross" => (512, 512, 128, 128),
        "radiation" => (640, 512, 128, 128),
        "biohazard" => (768, 512, 128, 128),
        "bolt" => (896, 512, 128, 128),
        "water" => (512, 640, 256, 64),
        "atlas" => (768, 640, 256, 64),
        "vending" => (0, 704, 256, 320),
        "paper" => (256, 704, 192, 256),
        "blueprint" => (448, 704, 256, 192),
        "sign" => (704, 704, 256, 128),
        "sign2" => (704, 832, 256, 128),
        "number" => (448, 896, 256, 128),
        "gauge" => (960, 704, 64, 64),
        "stripes" => (960, 768, 64, 256),
        _ => panic!("no label '{name}'"),
    };
    [x as f32 / 1024.0, y as f32 / 1024.0, w as f32 / 1024.0, h as f32 / 1024.0]
}

fn labels() -> Image {
    let mut p = Paint::new(1024, 1024, [0.3, 0.3, 0.3, 1.0]);
    let black = vec3(0.012, 0.012, 0.013);
    let white = vec3(0.62, 0.61, 0.57);
    let yellow = vec3(0.68, 0.4, 0.03);
    let red = vec3(0.45, 0.035, 0.025);
    let blue = vec3(0.03, 0.09, 0.22);

    // Billboard: a coastline that promised more than it kept.
    for y in 0..512 {
        let f = y as f32 / 512.0;
        p.rect(0, y, 1024, 1, vec3(0.1, 0.3, 0.42).lerp(vec3(0.75, 0.5, 0.28), f));
    }
    p.shape(620, 90, 240, 240, vec3(0.95, 0.72, 0.4), |q| q.length() < 1.0);
    let mut rng = Rng::new(4);
    for i in 0..26 {
        let (w, h) = (26 + rng.below(30) as i32, 60 + rng.below(190) as i32);
        p.rect(420 + i * 24, 400 - h, w, h, vec3(0.05, 0.12, 0.17) * rng.range(0.8, 1.5));
    }
    p.rect(0, 392, 1024, 120, vec3(0.03, 0.14, 0.18));
    p.text("NEW HARBOR", false, 40, 60, 120.0, white);
    p.text("Life above the waterline.", false, 46, 190, 52.0, white);
    p.text("ATLAS CLIMATE - WE HOLD THE SEA BACK", false, 46, 430, 40.0, white);

    for y in 0..64 {
        for x in 0..512 {
            p.blend(x, 512 + y, 1.0, if (x + y).rem_euclid(64) < 32 { yellow } else { black });
        }
    }
    p.rect(0, 576, 256, 128, white);
    p.rect(4, 580, 248, 44, red);
    p.centred("DANGER", 128, 578, 44.0, white);
    p.centred("HIGH VOLTAGE", 128, 628, 32.0, black);
    p.centred("KEEP OUT", 128, 662, 32.0, black);
    p.rect(256, 576, 256, 128, red);
    p.centred("FUEL", 384, 580, 90.0, white);
    p.centred("NO OPEN FLAME", 384, 664, 28.0, white);
    p.rect(512, 512, 128, 128, white);
    p.rect(558, 526, 36, 100, red);
    p.rect(526, 558, 100, 36, red);
    p.rect(640, 512, 128, 128, yellow);
    p.shape(646, 518, 116, 116, black, |q| {
        let r = q.length();
        let blade = ((q.y.atan2(q.x) + PI / 6.0).rem_euclid(TAU / 3.0)) < PI / 3.0;
        r < 0.17 || (r > 0.27 && r < 0.9 && blade)
    });
    p.rect(768, 512, 128, 128, yellow);
    p.shape(774, 518, 116, 116, black, |q| {
        (0..3).any(|i| {
            let c = Vec2::from_angle(-PI / 2.0 + i as f32 * TAU / 3.0);
            let d = q.distance(c * 0.42);
            d < 0.46 && q.distance(c * 0.56) > 0.33
        }) && q.length() > 0.13
            || ((q.length() - 0.36).abs() < 0.055)
    });
    p.rect(896, 512, 128, 128, yellow);
    p.shape(906, 520, 108, 112, black, |q| {
        let up = q.y < 0.1 && q.x > -0.45 - q.y * 0.45 && q.x < 0.28 - q.y * 0.3;
        let down = q.y > -0.12 && q.x < 0.5 - q.y * 0.65 && q.x > 0.08 - q.y * 0.35;
        up || down
    });
    p.rect(512, 640, 256, 64, blue);
    p.centred("H2O  POTABLE", 640, 648, 40.0, white);
    p.rect(768, 640, 256, 64, black);
    p.centred("ATLAS", 896, 640, 56.0, white);

    // Vending machine front
    p.rect(0, 704, 256, 320, vec3(0.02, 0.05, 0.09));
    p.rect(0, 704, 256, 46, red);
    p.centred("COLD DRINKS", 128, 706, 38.0, white);
    for row in 0..5 {
        p.rect(10, 798 + row * 44, 186, 3, vec3(0.3, 0.3, 0.32));
        for i in 0..8 {
            if rng.f() < 0.45 {
                let c = [red, yellow, blue * 3.0, white * 0.7, vec3(0.05, 0.25, 0.08)][rng.below(5)];
                p.rect(14 + i * 23, 766 + row * 44, 15, 32, c);
                p.rect(14 + i * 23, 776 + row * 44, 15, 8, white);
            }
        }
    }
    p.rect(206, 780, 40, 60, vec3(0.1, 0.1, 0.11));
    for i in 0..12 {
        p.rect(210 + i % 3 * 12, 784 + i / 3 * 13, 9, 9, vec3(0.4, 0.4, 0.42));
    }
    p.rect(206, 860, 40, 26, black);

    // Handwritten note
    p.rect(256, 704, 192, 256, vec3(0.55, 0.47, 0.32));
    for i in 0..15 {
        let y = 724.0 + 15.0 * i as f32;
        let end = if i % 5 == 4 { 340.0 } else { rng.range(400.0, 434.0) };
        let mut x = 270.0;
        while x < end {
            let w = rng.range(8.0, 30.0);
            p.line(vec2(x, y), vec2(x + w, y + rng.range(-1.5, 1.5)), 1.4, vec3(0.05, 0.045, 0.06));
            x += w + 7.0;
        }
    }
    p.rect(448, 704, 256, 192, vec3(0.025, 0.09, 0.24));
    for i in 0..16 {
        p.rect(448 + i * 16, 704, 1, 192, vec3(0.05, 0.15, 0.34));
        p.rect(448, 704 + i * 12, 256, 1, vec3(0.05, 0.15, 0.34));
    }
    p.frame(480, 730, 130, 90, 2, white);
    p.frame(530, 760, 140, 100, 2, white);
    p.line(vec2(480.0, 860.0), vec2(610.0, 860.0), 1.0, white);
    p.text("WIND ROTOR REV C", true, 460, 872, 16.0, white);

    p.rect(704, 704, 256, 128, vec3(0.02, 0.12, 0.06));
    p.frame(708, 708, 248, 120, 4, white);
    p.text("HARBOR  4", false, 722, 714, 46.0, white);
    p.text("STATION  17", false, 722, 768, 46.0, white);
    p.rect(704, 832, 256, 128, white);
    p.frame(708, 836, 248, 120, 6, red);
    p.centred("FLOOD ZONE", 832, 846, 44.0, red);
    p.centred("TURN BACK", 832, 896, 44.0, black);
    p.rect(448, 896, 256, 128, vec3(0.1, 0.11, 0.11));
    p.text("07-C", false, 470, 890, 110.0, white);
    p.rect(960, 704, 64, 64, black);
    p.shape(962, 706, 60, 60, white, |q| q.length() < 0.97);
    p.shape(962, 706, 60, 60, black, |q| q.length() > 0.7 && q.length() < 0.88 && q.y < 0.4 && (q.y.atan2(q.x) * 5.0).fract().abs() < 0.3);
    p.line(vec2(992.0, 736.0), vec2(1006.0, 718.0), 1.6, red);
    for y in 0..256 {
        p.rect(960, 768 + y, 64, 1, if y % 64 < 32 { red } else { white });
    }

    // Everything is old: fade and speckle.
    for y in 0..1024 {
        for x in 0..1024 {
            let q = vec3(x as f32, y as f32, 0.0);
            let grime = (fbm(q * 0.012, 5, 0, 5) * 1.3 + 0.1).clamp(0.0, 0.65);
            let chip = fbm(q * 0.05, 4, 0, 9) > 0.42;
            p.blend(x, y, grime, vec3(0.16, 0.115, 0.08));
            if chip {
                p.blend(x, y, 0.8, vec3(0.13, 0.08, 0.055));
            }
        }
    }
    p.image()
}
