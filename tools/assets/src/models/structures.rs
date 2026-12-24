//! The four building tiers. Each shape is assembled from tier-specific cladding.

use std::f32::consts::FRAC_1_SQRT_2;

use glam::{Affine3A, Vec3, vec2, vec3};

use crate::mb::{B, rx, ry, rz, t};
use crate::texgen::label;

#[derive(Clone, Copy, PartialEq)]
enum Tier {
    Wood,
    Scrap,
    Concrete,
    Composite,
}
use Tier::{Composite, Concrete, Scrap, Wood};

pub fn build(b: &mut B, name: &str) -> bool {
    let Some((shape, tier)) = name.rsplit_once('_') else { return false };
    // With the made surfaces of its tier a piece is built from them, see `kit`
    if super::kit::build(b, shape, tier) {
        return true;
    }
    let tier = match tier {
        "wood" => Wood,
        "scrap" => Scrap,
        "concrete" => Concrete,
        "composite" => Composite,
        _ => return false,
    };
    match shape {
        "foundation" => foundation(b, tier),
        "floor" => floor(b, tier),
        "wall" => {
            panel(b, tier, -1.5, 1.5, 0.0, 2.9);
            if tier == Scrap {
                scrap_brace(b);
            }
        }
        "doorway" => {
            panel(b, tier, -1.5, -0.6, 0.0, 2.9);
            panel(b, tier, 0.6, 1.5, 0.0, 2.9);
            panel(b, tier, -0.6, 0.6, 2.3, 2.9);
            trim(b, tier, -0.6, 0.6, 0.0, 2.3, false);
        }
        "window" => {
            panel(b, tier, -1.5, 1.5, 0.0, 1.0);
            panel(b, tier, -1.5, 1.5, 2.2, 2.9);
            panel(b, tier, -1.5, -0.7, 1.0, 2.2);
            panel(b, tier, 0.7, 1.5, 1.0, 2.2);
            trim(b, tier, -0.7, 0.7, 1.0, 2.2, true);
            window_bars(b, tier);
        }
        "half_wall" => {
            panel(b, tier, -1.5, 1.5, 0.0, 1.06);
            cap(b, tier, 1.08);
        }
        "door" => door(b, tier),
        "roof" => roof(b, tier),
        "stairs" => stairs(b, tier),
        "pillar" => pillar(b, tier),
        "fence" => fence(b, tier),
        _ => return false,
    }
    true
}

/// Wall cladding on both sides of a rectangle, 0.2 m thick.
fn panel(b: &mut B, tier: Tier, x0: f32, x1: f32, y0: f32, y1: f32) {
    let (w, h) = (x1 - x0, y1 - y0);
    let c = vec3((x0 + x1) * 0.5, (y0 + y1) * 0.5, 0.0);
    match tier {
        Wood => {
            // Frame: sill, head, studs. The sheet behind them keeps light from shining through the gaps.
            let studs = (w / 0.75).round().max(1.0) as i32;
            let stud = |k: i32| x0 + 0.045 + (w - 0.09) * k as f32 / studs as f32;
            // It is cut where it lies open, beside the frame and in the middle of the bays: the baked shade
            // is taken at the corners, and with all of them inside the frame the whole sheet came out black
            let centres = (0..studs).map(|k| (stud(k) + stud(k + 1)) * 0.5);
            let xs: Vec<f32> = [x0 + 0.004, stud(0) + 0.075].into_iter().chain(centres).chain([stud(studs) - 0.075, x1 - 0.004]).collect();
            let rows = ((h - 0.5) / 1.0).ceil().max(1.0) as i32;
            let between = (0..=rows).map(|j| y0 + 0.25 + (h - 0.5) * j as f32 / rows as f32);
            let ys: Vec<f32> = if h > 0.7 { [y0 + 0.004].into_iter().chain(between).chain([y1 - 0.004]).collect() } else { vec![y0 + 0.004, c.y, y1 - 0.004] };
            let wear = std::mem::take(&mut b.wear);   // no worn edges where the sheet is only cut
            b.mat("wood_dark");
            for x in xs.windows(2) {
                for y in ys.windows(2) {
                    b.bx([x[0], y[0], -0.012], [x[1], y[1], 0.012], 0.0);
                }
            }
            b.wear = wear;
            for y in [y0 + 0.05, y1 - 0.05] {
                b.plank(vec3(c.x, y, -0.02), vec3(w * 0.5, 0.05, 0.06));
            }
            for k in 0..=studs {
                b.plank(vec3(stud(k), c.y, -0.022), vec3(0.045, h * 0.5 - 0.1, 0.055));
            }
            // Weatherboards outside, lapped and butted over the studs
            let rows = (h / 0.2).round().max(1.0) as i32;
            let step = h / rows as f32;
            for i in 0..rows {
                let y = y0 + step * (i as f32 + 0.5);
                let joint = if studs > 1 { stud(1 + b.rng.below(studs as usize - 1) as i32) } else { x1 };
                for (a, e) in [(x0, joint), (joint, x1)] {
                    if e - a < 0.1 {
                        continue;
                    }
                    let m = ["wood", "wood", "planks", "wood_dark"][b.rng.below(4)];
                    let droop = b.rng.range(-0.25, 0.25);
                    b.at(t((a + e) * 0.5, y, 0.066) * rx(-7.0) * rz(droop), |b| {
                        b.mat(m).plank(Vec3::ZERO, vec3((e - a) * 0.5 - 0.002, step * 0.5 + 0.012, 0.0115));
                    });
                }
            }
            // Vertical boards inside, between them the studs show
            if w > 2.0 && h > 2.0 {
                let lean = b.rng.below(2) as f32 * 2.0 - 1.0;
                b.mat("wood").at(t(c.x, c.y, -0.088) * rz(lean * 44.0), |b| {
                    b.plank(Vec3::ZERO, vec3(1.9, 0.06, 0.011));
                });
                b.mat("wood_dark").plank(vec3(c.x, y0 + 0.1, -0.088), vec3(w * 0.5, 0.09, 0.011));
            } else {
                b.mat("wood").plank(vec3(c.x, y1 - 0.09, -0.088), vec3(w * 0.5, 0.07, 0.011));
            }
            nails(b, (0..=studs).map(stud).collect(), y0, step, rows);
        }
        Scrap => {
            b.mat("rust_dark");
            for x in [x0 + 0.03, x1 - 0.03] {
                b.cube(vec3(x, c.y, 0.0), vec3(0.03, h * 0.5, 0.045), 0.004);
            }
            for y in [y0 + 0.03, y1 - 0.03] {
                b.cube(vec3(c.x, y, 0.0), vec3(w * 0.5 - 0.06, 0.03, 0.045), 0.004);
            }
            for side in [1.0f32, -1.0] {
                // Overlapping sheets, some corrugated, some flat.
                let n = (w / 0.95).ceil() as i32;
                let step = w / n as f32;
                for i in 0..n {
                    let x = x0 + step * (i as f32 + 0.5);
                    let split = if h > 1.5 { b.rng.range(0.35, 0.65) } else { 1.0 };
                    let mut y = y0;
                    for part in [split, 1.0 - split] {
                        let ph = h * part;
                        if ph < 0.05 {
                            continue;
                        }
                        let tilt = b.rng.range(-0.7, 0.7);
                        let z = side * (0.062 + b.rng.range(0.0, 0.008));
                        let at = t(x, y + ph * 0.5, z) * ry(if side < 0.0 { 180.0 } else { 0.0 }) * rz(tilt);
                        let (pw, half) = (step * 0.5 - 0.004, ph * 0.5 - 0.004);
                        let kind = b.rng.below(5);
                        b.at(at, |b| match kind {
                            0..=2 => {
                                b.mat(["corrugated", "rust_corrugated", "corrugated"][kind]);
                                b.vary().corrugated(pw * 2.0, half * 2.0, 0.076, 0.013);
                            }
                            _ => {
                                b.mat(["sheet", "rust"][kind - 3]);
                                b.vary().cube(Vec3::ZERO, vec3(pw, half, 0.004), 0.001);
                                b.mat("iron_raw");
                                for (sx, sy) in [(1.0, 1.0), (-1.0, 1.0), (1.0, -1.0), (-1.0, -1.0)] {
                                    let p = vec3(sx * (pw - 0.05), sy * (half - 0.05), 0.004);
                                    b.bolt(p, Vec3::Z, 0.013);
                                }
                            }
                        });
                        y += ph;
                    }
                }
                // A patch over the seam
                if w > 1.2 && h > 1.2 {
                    let (px, py) = (b.rng.range(x0 + 0.5, x1 - 0.5), b.rng.range(y0 + 0.5, y1 - 0.5));
                    let tilt = b.rng.range(-9.0, 9.0);
                    let mat = ["paint_blue", "container", "paint_olive"][b.rng.below(3)];
                    b.at(t(px, py, side * 0.084) * rz(tilt), |b| {
                        b.mat(mat).vary().cube(Vec3::ZERO, vec3(0.32, 0.22, 0.004), 0.001);
                        b.mat("steel");
                        for (sx, sy) in [(1.0, 1.0), (-1.0, 1.0), (1.0, -1.0), (-1.0, -1.0)] {
                            b.bolt(vec3(sx * 0.29, sy * 0.19, side * 0.004), Vec3::Z * side, 0.012);
                        }
                    });
                }
            }
        }
        Concrete => {
            b.mat("concrete_dark").cube(c, vec3(w * 0.5 - 0.004, h * 0.5 - 0.004, 0.088), 0.0);
            // Cast elements with joints between them
            let (nx, ny) = ((w / 1.45).round().max(1.0), (h / 1.4).round().max(1.0));
            let (sx, sy) = (w / nx, h / ny);
            for i in 0..(nx * ny) as i32 {
                let x = x0 + sx * ((i % nx as i32) as f32 + 0.5);
                let y = y0 + sy * ((i / nx as i32) as f32 + 0.5);
                let shade = ["concrete", "concrete", "concrete_worn"][b.rng.below(3)];
                b.mat(shade).vary();
                b.cube(vec3(x, y, 0.0), vec3(sx * 0.5 - 0.006, sy * 0.5 - 0.006, 0.1), 0.012);
                if sx > 0.6 && sy > 0.6 {
                    // Formwork tie holes
                    b.mat("concrete_dark");
                    for (hx, hy) in [(-0.25, -0.25), (0.25, -0.25), (-0.25, 0.25), (0.25, 0.25)] {
                        for z in [1.0f32, -1.0] {
                            let p = vec3(x + hx * sx, y + hy * sy, z * 0.0985);
                            b.cyl(p, p + Vec3::Z * z * 0.0022, 0.022, 0.02, 10);
                        }
                    }
                }
            }
        }
        Composite => {
            b.mat("composite_dark").cube(c, vec3(w * 0.5, h * 0.5, 0.07), 0.004);
            let (nx, ny) = ((w / 1.0).round().max(1.0), (h / 1.45).round().max(1.0));
            let (sx, sy) = (w / nx, h / ny);
            for side in [1.0f32, -1.0] {
                for i in 0..(nx * ny) as i32 {
                    let x = x0 + sx * ((i % nx as i32) as f32 + 0.5);
                    let y = y0 + sy * ((i / nx as i32) as f32 + 0.5);
                    b.at(t(x, y, side * 0.084) * ry(if side < 0.0 { 180.0 } else { 0.0 }), |b| {
                        let (hx, hy) = (sx * 0.5 - 0.012, sy * 0.5 - 0.012);
                        let c = 0.07f32.min(hx * 0.5).min(hy * 0.5);
                        let poly = [
                            vec2(-hx + c, -hy), vec2(hx, -hy), vec2(hx, hy - c),
                            vec2(hx - c, hy), vec2(-hx, hy), vec2(-hx, -hy + c),
                        ];
                        b.mat("composite").vary().extrude(&poly, 0.032, 0.006);
                        if hx > 0.25 && hy > 0.25 {
                            b.mat("steel_dark");
                            for (px, py) in [(-1.0, 1.0), (1.0, -1.0)] {
                                b.bolt(vec3(px * (hx - 0.06), py * (hy - 0.06), 0.015), Vec3::Z, 0.013);
                            }
                            b.mat("composite_dark");
                            b.cube(vec3(0.0, -hy + 0.16, 0.0155), vec3(hx * 0.5, 0.05, 0.002), 0.001);
                            for k in 0..4 {
                                let y = -hy + 0.128 + 0.021 * k as f32;
                                b.cube(vec3(0.0, y, 0.0165), vec3(hx * 0.46, 0.004, 0.002), 0.001);
                            }
                        }
                    });
                }
                if h > 2.0 && w > 2.0 {
                    let y = y0 + sy;
                    b.mat("glow_cyan").cube(vec3(c.x, y, side * 0.072), vec3(w * 0.5 - 0.05, 0.004, 0.004), 0.0);
                }
            }
        }
    }
}

fn nails(b: &mut B, studs: Vec<f32>, y0: f32, step: f32, rows: i32) {
    b.mat("iron_raw");
    for x in studs {
        for i in 0..rows {
            let y = y0 + step * (i as f32 + 0.3) + b.rng.range(-0.01, 0.01);
            b.cube(vec3(x, y, 0.083), vec3(0.006, 0.006, 0.002), 0.0);
        }
    }
}

fn scrap_brace(b: &mut B) {
    b.mat("rust_dark");
    for side in [1.0f32, -1.0] {
        b.at(t(0.0, 1.45, side * 0.09) * rz(side * 38.0), |b| {
            b.vary().cube(Vec3::ZERO, vec3(1.68, 0.03, 0.007), 0.002);
        });
    }
}

/// Frame around an opening.
fn trim(b: &mut B, tier: Tier, x0: f32, x1: f32, y0: f32, y1: f32, sill: bool) {
    let (mat, t, d) = match tier {
        Wood => ("wood_dark", 0.045, 0.108),
        Scrap => ("rust_dark", 0.025, 0.1),
        Concrete => ("concrete_dark", 0.05, 0.11),
        Composite => ("composite_dark", 0.03, 0.106),
    };
    b.mat(mat);
    let (cx, cy) = ((x0 + x1) * 0.5, (y0 + y1) * 0.5);
    for x in [x0 - t * 0.2, x1 + t * 0.2] {
        b.plank(vec3(x, cy, 0.0), vec3(t * 0.5, (y1 - y0) * 0.5 + t * 0.7, d));
    }
    b.plank(vec3(cx, y1 + t * 0.2, 0.0), vec3((x1 - x0) * 0.5 - t * 0.3, t * 0.5, d));
    if sill {
        b.plank(vec3(cx, y0 - t * 0.2, 0.0), vec3((x1 - x0) * 0.5 + t, t * 0.5, d + 0.025));
    }
    if tier == Composite {
        b.mat("glow_cyan");
        b.cube(vec3(cx, y1 - 0.002, 0.0), vec3((x1 - x0) * 0.4, 0.004, 0.012), 0.0);
    }
}

fn window_bars(b: &mut B, tier: Tier) {
    match tier {
        Wood => {
            b.mat("wood_dark");
            b.plank(vec3(0.0, 1.6, 0.0), vec3(0.022, 0.6, 0.02));
            b.plank(vec3(0.0, 1.6, 0.0), vec3(0.7, 0.02, 0.018));
        }
        Scrap => {
            b.mat("rust");
            for i in 0..6 {
                let x = -0.58 + 0.232 * i as f32;
                b.cyl(vec3(x, 1.0, 0.0), vec3(x, 2.2, 0.0), 0.011, 0.011, 6);
            }
            b.cyl(vec3(-0.7, 1.55, 0.0), vec3(0.7, 1.63, 0.0), 0.011, 0.011, 6);
        }
        Concrete => {
            b.mat("steel_dark");
            for x in [-0.23, 0.23] {
                b.cube(vec3(x, 1.6, 0.0), vec3(0.015, 0.6, 0.02), 0.003);
            }
            b.cube(vec3(0.0, 1.6, 0.0), vec3(0.7, 0.015, 0.02), 0.003);
        }
        Composite => {
            b.mat("composite_dark");
            b.cube(vec3(0.0, 1.05, 0.0), vec3(0.7, 0.03, 0.03), 0.006);
            b.cube(vec3(0.0, 2.15, 0.0), vec3(0.7, 0.03, 0.03), 0.006);
        }
    }
}

fn cap(b: &mut B, tier: Tier, y: f32) {
    let mat = match tier {
        Wood => "wood_dark",
        Scrap => "rust_dark",
        Concrete => "concrete_dark",
        Composite => "composite_dark",
    };
    b.mat(mat).plank(vec3(0.0, y, 0.0), vec3(1.5, 0.025, 0.115));
}

/// Walking surface over 3 x 3 m with its top at y = 0. `depth` is the thickness.
fn deck(b: &mut B, tier: Tier, depth: f32) {
    match tier {
        Wood => {
            for i in 0..16 {
                let z = -1.5 + 0.1875 * (i as f32 + 0.5);
                let mat = ["wood", "wood", "wood_dark"][b.rng.below(3)];
                let sink = b.rng.range(0.0, 0.006);
                b.mat(mat).rough_plank(vec3(0.0, -0.02 - sink, z), vec3(1.497, 0.0165, 0.0905), 0.06);
            }
            b.mat("wood_dark");
            for x in [-1.44f32, -0.72, 0.0, 0.72, 1.44] {
                b.plank(vec3(x, -0.04 - (depth - 0.04) * 0.5, 0.0), vec3(0.045, (depth - 0.04) * 0.5, 1.49));
            }
            for z in [-1.47f32, 1.47] {
                b.plank(vec3(0.0, -0.04 - (depth - 0.04) * 0.5, z), vec3(1.49, (depth - 0.04) * 0.5, 0.025));
            }
        }
        Scrap => {
            for i in 0..9 {
                let (x, z) = ((i % 3) as f32 - 1.0, (i / 3) as f32 - 1.0);
                let mat = ["tread", "tread", "sheet", "grate", "rust", "tread"][b.rng.below(6)];
                let tilt = b.rng.range(-0.25, 0.25);
                b.at(t(x, -0.012, z) * rx(tilt) * rz(tilt), |b| {
                    b.mat(mat).vary().cube(Vec3::ZERO, vec3(0.495, 0.007, 0.495), 0.003);
                });
            }
            b.mat("rust_dark");
            let h = (depth - 0.02) * 0.5;
            for v in [-1.46f32, -0.5, 0.5, 1.46] {
                b.cube(vec3(v, -0.02 - h, 0.0), vec3(0.035, h, 1.495), 0.004);
            }
            for z in [-1.46f32, 1.46] {
                b.cube(vec3(0.0, -0.022 - h, z), vec3(1.495, h * 0.96, 0.03), 0.004);
            }
            b.mat("iron_raw");
            for i in 0..16 {
                let p = vec3((i % 4) as f32 * 0.98 - 1.47, -0.004, (i / 4) as f32 * 0.98 - 1.47);
                b.bolt(p, Vec3::Y, 0.014);
            }
        }
        Concrete => {
            b.mat("concrete_floor").cube(vec3(0.0, -depth * 0.5, 0.0), vec3(1.5, depth * 0.5, 1.5), 0.012);
        }
        Composite => {
            b.mat("composite_dark");
            b.cube(vec3(0.0, -0.02 - (depth - 0.02) * 0.5, 0.0), vec3(1.5, (depth - 0.02) * 0.5, 1.5), 0.006);
            for i in 0..4 {
                let (x, z) = ((i % 2) as f32 * 1.5 - 0.75, (i / 2) as f32 * 1.5 - 0.75);
                b.mat("composite").vary();
                b.cube(vec3(x, -0.015, z), vec3(0.735, 0.015, 0.735), 0.008);
                b.mat("composite_dark");
                b.cube(vec3(x, 0.0, z), vec3(0.45, 0.0015, 0.45), 0.001);
                b.mat("steel_dark");
                for (sx, sz) in [(1.0, 1.0), (-1.0, 1.0), (1.0, -1.0), (-1.0, -1.0)] {
                    b.bolt(vec3(x + sx * 0.66, -0.004, z + sz * 0.66), Vec3::Y, 0.018);
                }
            }
        }
    }
}

fn floor(b: &mut B, tier: Tier) {
    deck(b, tier, 0.2);
}

fn foundation(b: &mut B, tier: Tier) {
    match tier {
        Wood => {
            deck(b, tier, 0.24);
            for (x, z) in [(-1.32, -1.32), (1.32, -1.32), (-1.32, 1.32), (1.32, 1.32), (0.0, -1.32), (0.0, 1.32)] {
                let r = b.rng.range(0.115, 0.135);
                b.mat("bark_dead").vary();
                b.cyl(vec3(x, -1.5, z), vec3(x, -0.2, z), r * 1.08, r, 12);
            }
            for side in 0..4 {
                b.at(ry(90.0 * side as f32), |b| {
                    for i in 0..5 {
                        let y = -0.38 - 0.235 * i as f32;
                        let mat = ["wood", "wood_dark"][b.rng.below(2)];
                        b.mat(mat).rough_plank(vec3(0.0, y, 1.462), vec3(1.46, 0.11, 0.018), 0.5);
                    }
                });
            }
        }
        Scrap => {
            deck(b, tier, 0.2);
            for (x, z) in [(-1.25, -1.25), (1.25, -1.25), (-1.25, 1.25), (1.25, 1.25)] {
                b.mat("concrete_cracked").vary();
                b.cube(vec3(x, -1.2, z), vec3(0.22, 0.3, 0.22), 0.03);
                b.mat("rust_dark").cube(vec3(x, -0.55, z), vec3(0.07, 0.38, 0.07), 0.006);
            }
            for side in 0..4 {
                b.at(ry(90.0 * side as f32) * t(0.0, -0.86, 1.44), |b| {
                    for i in 0..3 {
                        let tilt = b.rng.range(-1.2, 1.2);
                        let mat = ["corrugated", "rust_corrugated", "container"][b.rng.below(3)];
                        b.at(t(i as f32 - 1.0, 0.0, 0.012 * (i % 2) as f32) * rz(tilt), |b| {
                            b.mat(mat).vary().corrugated(1.02, 1.24, 0.085, 0.014);
                        });
                    }
                    b.mat("rust_dark");
                    b.cube(vec3(0.0, 0.3, 0.036), vec3(1.47, 0.03, 0.012), 0.003);
                });
            }
        }
        Concrete => {
            b.mat("concrete_floor").cube(vec3(0.0, -0.1, 0.0), vec3(1.5, 0.1, 1.5), 0.015);
            b.mat("concrete").cube(vec3(0.0, -0.84, 0.0), vec3(1.44, 0.65, 1.44), 0.02);
            b.mat("concrete_dark");
            for side in 0..4 {
                b.at(ry(90.0 * side as f32), |b| {
                    for x in [-1.38f32, 0.0, 1.38] {
                        b.cube(vec3(x, -0.85, 1.42), vec3(0.11, 0.64, 0.06), 0.02);
                    }
                });
            }
        }
        Composite => {
            deck(b, tier, 0.22);
            b.mat("composite_dark").cube(vec3(0.0, -0.8, 0.0), vec3(1.3, 0.6, 1.3), 0.02);
            for side in 0..4 {
                b.at(ry(90.0 * side as f32), |b| {
                    for x in [-0.96f32, 0.0, 0.96] {
                        b.mat("composite").vary();
                        b.cube(vec3(x, -0.72, 1.33), vec3(0.44, 0.4, 0.04), 0.02);
                    }
                    b.mat("glow_cyan").cube(vec3(0.0, -0.265, 1.31), vec3(1.2, 0.012, 0.01), 0.0);
                    b.mat("steel");
                    b.cube(vec3(1.36, -0.86, 1.36), vec3(0.1, 0.64, 0.1), 0.02);
                });
            }
        }
    }
}

fn door(b: &mut B, tier: Tier) {
    let (w, h) = (1.18f32, 2.27f32);
    let handle = |b: &mut B, mat: &str| {
        b.mat(mat);
        for side in [1.0f32, -1.0] {
            b.cable(
                &[vec3(1.05, 0.95, side * 0.03), vec3(1.05, 0.97, side * 0.085), vec3(1.05, 1.17, side * 0.085), vec3(1.05, 1.19, side * 0.03)],
                0.011,
                8,
            );
        }
    };
    match tier {
        Wood => {
            for i in 0..7 {
                let x = 0.01 + (w - 0.01) / 7.0 * (i as f32 + 0.5);
                let mat = ["wood", "wood_dark", "wood"][b.rng.below(3)];
                b.mat(mat).rough_plank(vec3(x, 0.01 + h * 0.5, 0.0), vec3((w - 0.01) / 14.0 - 0.002, h * 0.5 - 0.004, 0.022), 0.08);
            }
            b.mat("wood_dark");
            for side in [1.0f32, -1.0] {
                for y in [0.3, 1.95] {
                    b.plank(vec3(w * 0.5, y, side * 0.034), vec3(w * 0.47, 0.07, 0.013));
                }
                let angle = (1.65f32 / 1.0).atan().to_degrees();
                b.at(t(w * 0.5, 1.125, side * 0.033) * rz(angle), |b| {
                    b.plank(Vec3::ZERO, vec3(0.9, 0.06, 0.012));
                });
                b.mat("iron_raw");
                for y in [0.3, 1.95] {
                    b.cube(vec3(0.24, y, side * 0.049), vec3(0.23, 0.022, 0.003), 0.001);
                    for x in [0.08, 0.24, 0.4] {
                        b.bolt(vec3(x, y, side * 0.051), Vec3::Z * side, 0.01);
                    }
                }
                b.mat("wood_dark");
            }
            handle(b, "iron_raw");
        }
        Scrap => {
            b.mat("rust_dark");
            for x in [0.035, w - 0.025] {
                b.cube(vec3(x, 0.01 + h * 0.5, 0.0), vec3(0.025, h * 0.5, 0.028), 0.004);
            }
            for y in [0.04, 1.14, h - 0.02] {
                b.cube(vec3(w * 0.5, y, 0.0), vec3(w * 0.5 - 0.05, 0.025, 0.026), 0.004);
            }
            b.at(t(w * 0.5, 0.6, 0.0), |b| {
                b.mat("rust_corrugated").corrugated(w - 0.07, 1.06, 0.075, 0.016);
            });
            b.mat("sheet").vary().cube(vec3(w * 0.5, 1.7, 0.02), vec3(w * 0.5 - 0.03, 0.54, 0.004), 0.001);
            b.mat("paint_blue").vary().cube(vec3(w * 0.5, 1.7, -0.02), vec3(w * 0.5 - 0.03, 0.54, 0.004), 0.001);
            b.mat("steel");
            for i in 0..8 {
                let p = vec3(0.1 + (i % 4) as f32 * 0.33, if i < 4 { 1.2 } else { 2.18 }, 0.0);
                b.bolt(p + Vec3::Z * 0.024, Vec3::Z, 0.012).bolt(p - Vec3::Z * 0.024, -Vec3::Z, 0.012);
            }
            handle(b, "rust");
        }
        Concrete => {
            // A steel security door belongs into a concrete frame.
            b.mat("paint_grey").cube(vec3(0.6, 1.14, 0.0), vec3(0.59, 1.135, 0.026), 0.006);
            for side in [1.0f32, -1.0] {
                b.mat("paint_grey");
                for (y, hh) in [(0.55, 0.4), (1.65, 0.45)] {
                    b.vary().cube(vec3(0.6, y, side * 0.029), vec3(0.46, hh, 0.008), 0.006);
                }
                b.mat("steel_dark").cube(vec3(1.06, 1.08, side * 0.032), vec3(0.05, 0.13, 0.012), 0.004);
                b.mat("label").decal(vec3(0.6, 1.75, side * 0.0385), vec3(side * 0.2, 0.0, 0.0), vec3(0.0, 0.1, 0.0), label("danger"));
            }
            b.mat("steel");
            for y in [0.3, 1.14, 1.98] {
                b.cyl(vec3(0.012, y - 0.07, 0.0), vec3(0.012, y + 0.07, 0.0), 0.02, 0.02, 10);
            }
            handle(b, "steel");
        }
        Composite => {
            let c = 0.12;
            let poly = [
                vec2(0.01, 0.005), vec2(w - c, 0.005), vec2(w, c), vec2(w, h), vec2(0.01 + c, h + 0.005), vec2(0.01, h - c),
            ];
            b.mat("composite_dark").extrude(&poly, 0.06, 0.008);
            for side in [1.0f32, -1.0] {
                b.at(t(0.0, 0.0, side * 0.036), |b| {
                    b.mat("composite");
                    b.cube(vec3(0.6, 0.6, 0.0), vec3(0.5, 0.48, 0.01), 0.008);
                    b.cube(vec3(0.6, 1.72, 0.0), vec3(0.5, 0.42, 0.01), 0.008);
                    b.mat("glow_cyan").cube(vec3(0.6, 1.19, -0.002 * side), vec3(0.5, 0.008, 0.008), 0.0);
                });
                b.mat("plastic_black").cube(vec3(1.02, 1.19, side * 0.042), vec3(0.055, 0.09, 0.008), 0.004);
                b.mat("glow_green").cube(vec3(1.02, 1.235, side * 0.05), vec3(0.02, 0.006, 0.002), 0.0);
            }
        }
    }
}

/// Local frame of the 45 degree slope: x across, y out of the roof, z down the slope.
fn slope(b: &mut B, f: impl FnOnce(&mut B)) {
    b.at(t(0.0, 1.5, 0.0) * rx(45.0), f);
}

fn roof(b: &mut B, tier: Tier) {
    // Half length of the slope
    let l = 1.5 / FRAC_1_SQRT_2;
    slope(b, |b| match tier {
        Wood => {
            for row in 0..14 {
                let z = l - (row as f32 + 0.5) * (2.0 * l / 14.0);
                let mat = ["wood", "wood_dark", "wood"][b.rng.below(3)];
                let tilt = b.rng.range(-0.3, 0.3);
                b.at(t(0.0, 0.055, z) * rx(-4.0) * rz(tilt), |b| {
                    b.mat(mat).plank(Vec3::ZERO, vec3(1.5, 0.014, 0.175));
                });
            }
            b.mat("wood_dark");
            for x in [-1.4f32, -0.47, 0.47, 1.4] {
                b.plank(vec3(x, -0.035, 0.0), vec3(0.04, 0.065, l));
            }
            for z in [-l + 0.05, 0.0, l - 0.05] {
                b.plank(vec3(0.0, 0.01, z), vec3(1.48, 0.022, 0.05));
            }
        }
        Scrap => {
            for i in 0..6 {
                let (x, z) = ((i % 3) as f32 - 1.0, if i < 3 { l * 0.5 } else { -l * 0.5 });
                let tilt = b.rng.range(-0.8, 0.8);
                let mat = ["rust_corrugated", "corrugated", "roofing"][b.rng.below(3)];
                b.at(t(x, 0.045 + if i < 3 { 0.0 } else { 0.022 }, z) * ry(tilt) * rx(-90.0), |b| {
                    b.mat(mat).vary().corrugated(1.03, l + 0.06, 0.085, 0.018);
                });
            }
            b.mat("rust_dark");
            for x in [-1.42f32, 0.0, 1.42] {
                b.cube(vec3(x, -0.03, 0.0), vec3(0.03, 0.05, l), 0.004);
            }
            for z in [-l + 0.1, -0.7, 0.7, l - 0.1] {
                b.cube(vec3(0.0, 0.005, z), vec3(1.48, 0.02, 0.025), 0.004);
            }
            b.mat("rust").at(t(0.4, 0.085, 0.3) * ry(14.0), |b| {
                b.cube(Vec3::ZERO, vec3(0.45, 0.004, 0.3), 0.001);
            });
            // Things that keep the sheets from flying away
            b.scan("old_tyre", &[], 500, t(-0.85, 0.13, -0.9) * rx(90.0));
        }
        Concrete => {
            b.mat("concrete").cube(vec3(0.0, 0.0, 0.0), vec3(1.5, 0.09, l - 0.02), 0.012);
            b.mat("concrete_dark");
            for x in [-1.35f32, 1.35] {
                b.cube(vec3(x, -0.12, 0.0), vec3(0.1, 0.06, l - 0.15), 0.015);
            }
            b.mat("asphalt").cube(vec3(0.0, 0.092, 0.0), vec3(1.44, 0.006, l - 0.08), 0.003);
        }
        Composite => {
            b.mat("composite_dark").cube(Vec3::ZERO, vec3(1.5, 0.05, l), 0.01);
            for i in 0..6 {
                let x = (i % 3) as f32 - 1.0;
                let z = if i < 3 { l * 0.5 } else { -l * 0.5 };
                b.mat("composite").vary().cube(vec3(x, 0.065, z), vec3(0.48, 0.022, l * 0.5 - 0.02), 0.01);
                b.cube(vec3(x, -0.06, z), vec3(0.46, 0.014, l * 0.5 - 0.05), 0.008);
            }
            b.mat("glow_cyan");
            for x in [-0.5f32, 0.5] {
                b.cube(vec3(x, 0.053, 0.0), vec3(0.005, 0.006, l - 0.1), 0.0);
            }
        }
    });
    // Board along the low edge, closes the gap above the wall
    let mat = match tier { Wood => "wood_dark", Scrap => "rust_dark", Concrete => "concrete_dark", Composite => "composite_dark" };
    b.mat(mat).cube(vec3(0.0, -0.03, 1.42), vec3(1.5, 0.11, 0.05), 0.006);
}

fn stairs(b: &mut B, tier: Tier) {
    // Step i has its top at 0.3 (i + 1).
    let step = |i: i32| (0.3 * (i + 1) as f32, 1.35 - 0.3 * i as f32);
    match tier {
        Wood => {
            for i in 0..10 {
                let (y, z) = step(i);
                let mat = ["wood", "wood_dark"][b.rng.below(2)];
                b.mat(mat).rough_plank(vec3(0.0, y - 0.025, z), vec3(1.4, 0.025, 0.165), 0.15);
            }
            slope(b, |b| {
                b.mat("wood_dark");
                for x in [-1.25f32, 0.0, 1.25] {
                    b.plank(vec3(x, -0.09, 0.0), vec3(0.04, 0.12, 2.1));
                }
            });
        }
        Scrap => {
            for i in 0..10 {
                let (y, z) = step(i);
                let mat = ["grate", "tread", "grate"][b.rng.below(3)];
                b.mat(mat).vary().cube(vec3(0.0, y - 0.012, z), vec3(1.34, 0.012, 0.15), 0.004);
                b.mat("rust_dark").cube(vec3(0.0, y - 0.035, z + 0.14), vec3(1.34, 0.025, 0.008), 0.002);
            }
            slope(b, |b| {
                b.mat("rust_dark");
                for x in [-1.36f32, 1.36] {
                    b.cube(vec3(x, -0.03, 0.0), vec3(0.012, 0.13, 2.11), 0.003);
                    for y in [-0.16f32, 0.1] {
                        b.cube(vec3(x, y, 0.0), vec3(0.04, 0.009, 2.11), 0.003);
                    }
                }
            });
        }
        Concrete | Composite => {
            // Sawtooth profile, x is -z.
            let mut poly = vec![vec2(-1.5, 0.0), vec2(-1.1, 0.0), vec2(1.5, 2.55), vec2(1.5, 3.0)];
            for i in (0..10).rev() {
                let (x, y) = (-1.5 + 0.3 * i as f32, 0.3 * (i + 1) as f32);
                poly.push(vec2(x, y));
                if i > 0 {
                    poly.push(vec2(x, y - 0.3));
                }
            }
            let (mat, half) = if tier == Concrete { ("concrete", 1.4) } else { ("composite_dark", 1.3) };
            b.mat(mat).at(ry(90.0), |b| {
                b.extrude(&poly, half * 2.0, 0.008);
            });
            for i in 0..10 {
                let (y, z) = step(i);
                if tier == Concrete {
                    b.mat("steel_dark").cube(vec3(0.0, y, z + 0.135), vec3(1.38, 0.004, 0.012), 0.001);
                } else {
                    b.mat("composite").cube(vec3(0.0, y - 0.006, z), vec3(1.4, 0.016, 0.142), 0.006);
                    b.mat("glow_cyan").cube(vec3(0.0, y - 0.035, z + 0.151), vec3(1.2, 0.005, 0.002), 0.0);
                }
            }
        }
    }
}

fn pillar(b: &mut B, tier: Tier) {
    match tier {
        Wood => {
            b.mat("wood").plank(vec3(0.0, 1.45, 0.0), vec3(0.12, 1.45, 0.12));
            b.mat("wood_dark");
            for y in [0.08, 2.82] {
                b.plank(vec3(0.0, y, 0.0), vec3(0.15, 0.08, 0.15));
            }
            b.mat("rope").wrap(vec3(0.0, 1.35, 0.0), vec3(0.0, 1.55, 0.0), 0.165, 0.012, 7);
        }
        Scrap => {
            b.mat("rust_dark");
            for z in [-0.12f32, 0.12] {
                b.cube(vec3(0.0, 1.45, z), vec3(0.13, 1.45, 0.012), 0.003);
            }
            b.cube(vec3(0.0, 1.45, 0.0), vec3(0.012, 1.45, 0.11), 0.003);
            b.mat("rust");
            for y in [0.012, 2.888] {
                b.cube(vec3(0.0, y, 0.0), vec3(0.15, 0.012, 0.15), 0.003);
            }
            b.mat("sheet");
            for y in [0.7, 2.0] {
                b.cube(vec3(0.0, y, 0.137), vec3(0.11, 0.18, 0.005), 0.001);
                b.mat("iron_raw");
                for (x, dy) in [(-0.08, -0.14), (0.08, -0.14), (-0.08, 0.14), (0.08, 0.14)] {
                    b.bolt(vec3(x, y + dy, 0.142), Vec3::Z, 0.012);
                }
                b.mat("sheet");
            }
        }
        Concrete => {
            b.mat("concrete").cube(vec3(0.0, 1.45, 0.0), vec3(0.14, 1.45, 0.14), 0.02);
            b.mat("concrete_dark").cube(vec3(0.0, 0.1, 0.0), vec3(0.15, 0.1, 0.15), 0.02);
            b.cube(vec3(0.0, 2.82, 0.0), vec3(0.15, 0.08, 0.15), 0.02);
        }
        Composite => {
            b.mat("composite_dark").cube(vec3(0.0, 1.45, 0.0), vec3(0.11, 1.45, 0.11), 0.03);
            b.mat("composite");
            for (y, h) in [(0.45, 0.42), (1.45, 0.5), (2.45, 0.42)] {
                b.cube(vec3(0.0, y, 0.0), vec3(0.148, h, 0.148), 0.035);
            }
            b.mat("glow_cyan");
            for y in [0.91, 1.99] {
                b.cube(vec3(0.0, y, 0.0), vec3(0.113, 0.008, 0.113), 0.0);
            }
        }
    }
}

fn fence(b: &mut B, tier: Tier) {
    match tier {
        Wood => {
            b.mat("bark_dead");
            for x in [-1.38f32, 0.0, 1.38] {
                b.vary().cyl(vec3(x, 0.0, -0.01), vec3(x, 1.45, -0.01), 0.06, 0.05, 8);
            }
            b.mat("wood_dark");
            for y in [0.45, 1.15] {
                b.rough_plank(vec3(0.0, y, 0.03), vec3(1.5, 0.05, 0.016), 0.6);
            }
            for i in 0..15 {
                let x = -1.41 + 0.2 * i as f32;
                let h = b.rng.range(1.38, 1.6);
                let mat = ["wood", "wood", "wood_dark"][b.rng.below(3)];
                let tilt = b.rng.range(-1.5, 1.5);
                b.mat(mat).vary().at(t(x, 0.02, 0.046) * rz(tilt), |b| {
                    let w = 0.07;
                    let poly = [vec2(-w, 0.0), vec2(w, 0.0), vec2(w, h - 0.12), vec2(0.0, h), vec2(-w, h - 0.12)];
                    b.extrude(&poly, 0.024, 0.004);
                });
            }
        }
        Scrap => {
            b.mat("rust_dark");
            for x in [-1.46f32, 0.0, 1.46] {
                b.cyl(vec3(x, 0.0, 0.0), vec3(x, 1.58, 0.0), 0.03, 0.03, 8);
            }
            for y in [0.1, 1.5] {
                b.cyl(vec3(-1.46, y, 0.0), vec3(1.46, y, 0.0), 0.02, 0.02, 8);
            }
            b.mat("chainlink");
            let uv = |x: f32, y: f32| vec2(x / 0.32, -y / 0.32);
            b.card(
                [vec3(-1.46, 0.1, 0.0), vec3(1.46, 0.1, 0.0), vec3(1.46, 1.5, 0.0), vec3(-1.46, 1.5, 0.0)],
                [uv(0.0, 0.0), uv(2.92, 0.0), uv(2.92, 1.4), uv(0.0, 1.4)],
                None,
            );
            b.at(t(-0.75, 0.5, 0.03) * rz(2.0), |b| {
                b.mat("rust_corrugated").corrugated(1.3, 0.9, 0.08, 0.012);
            });
            b.at(t(0.85, 0.75, -0.03) * rz(-3.0), |b| {
                b.mat("sheet").cube(Vec3::ZERO, vec3(0.5, 0.35, 0.004), 0.001);
            });
            b.mat("iron_raw");
            for k in 0..2 {
                let y = 1.53 + 0.05 * k as f32;
                let path: Vec<Vec3> = (0..=30).map(|i| vec3(-1.48 + i as f32 * 0.0987, y + (i as f32 * 1.7).sin() * 0.012, 0.02)).collect();
                b.tube(&path, 0.0035, 4);
            }
        }
        Concrete => {
            b.mat("concrete_dark");
            for x in [-1.42f32, 1.42] {
                b.cube(vec3(x, 0.8, 0.0), vec3(0.08, 0.8, 0.06), 0.012);
            }
            b.mat("concrete");
            for i in 0..4 {
                b.vary().cube(vec3(0.0, 0.2 + 0.385 * i as f32, 0.0), vec3(1.35, 0.188, 0.042), 0.012);
            }
        }
        Composite => {
            b.mat("composite_dark");
            for x in [-1.42f32, 1.42] {
                b.cube(vec3(x, 0.8, 0.0), vec3(0.075, 0.8, 0.06), 0.02);
            }
            b.mat("composite");
            for i in 0..5 {
                b.vary().cube(vec3(0.0, 0.2 + 0.3 * i as f32, 0.0), vec3(1.36, 0.125, 0.028), 0.014);
            }
            b.mat("glow_cyan");
            for x in [-1.42f32, 1.42] {
                b.cube(vec3(x, 1.4, 0.0), vec3(0.03, 0.05, 0.0615), 0.0);
            }
        }
    }
}

/// Used by ruins and devices too.
pub fn hazard_strip(b: &mut B, m: Affine3A, half: f32, height: f32) {
    b.at(m, |b| {
        b.mat("label").decal(Vec3::ZERO, vec3(half, 0.0, 0.0), vec3(0.0, height, 0.0), label("hazard"));
    });
}
