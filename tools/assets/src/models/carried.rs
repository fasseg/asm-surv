//! What is picked up, held and dropped: things that used to borrow the model of the place they come from, and clothes
//! folded or as a pair. `fold_X` is shown for `wear_X` whenever nobody wears it.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Mat3, Vec2, Vec3, vec2, vec3};

use super::chars::CAST;
use super::finds::lump;
use super::nature::{crag, crystal, leaf};
use super::supplies::put;
use super::wear::joint;
use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, t};

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "item_meat" if made(name) => b.scan_fit(name, &[], 2500, ry(0.0), vec3(0.0, 0.021, 0.0), vec3(0.105, 0.021, 0.053)).drop(),
        "item_meat_cooked" if made(name) => b.scan_fit(name, &[], 2500, ry(0.0), vec3(0.0, 0.031, 0.0), vec3(0.105, 0.031, 0.053)).drop(),
        "item_meat" => cut(b, "meat_raw", "fat", None),
        "item_meat_cooked" => cut(b, "meat_cooked", "fat_cooked", Some("meat_crust")),
        "item_stick" if made(name) => put(b, name, 2500, rz(90.0), [-0.22, 0.0, -0.07], [0.22, 0.13, 0.07]),
        "item_stick" => sticks(b),
        "item_bone" if made(name) => put(b, name, 2500, ry(0.0), [-0.12, 0.0, -0.1], [0.12, 0.13, 0.1]),
        "item_bone" => bones(b),
        "item_charcoal" if made(name) => put(b, name, 2500, ry(0.0), [-0.085, 0.0, -0.085], [0.085, 0.09, 0.085]),
        "item_charcoal" => charcoal(b),
        "item_quartz" if made(name) => put(b, name, 2500, ry(0.0), [-0.08, 0.0, -0.07], [0.08, 0.14, 0.07]),
        "item_quartz" => {
            b.mat("rock_pale").vary();
            crag(b, vec3(0.0, 0.018, 0.0), vec3(0.062, 0.024, 0.045), 0.3);
            for (x, z, l, r, tilt, turn) in [(0.0f32, 0.0f32, 0.115f32, 0.0175f32, 6.0f32, 0.0f32), (-0.028, 0.008, 0.08, 0.013, 30.0, 170.0), (0.027, -0.004, 0.085, 0.0135, 28.0, 10.0), (0.008, 0.024, 0.06, 0.011, 36.0, 260.0), (-0.01, -0.024, 0.065, 0.011, 32.0, 100.0)] {
                let a = turn.to_radians();
                let n = (Vec3::Y + vec3(a.cos(), 0.0, -a.sin()) * tilt.to_radians().tan()).normalize();
                b.mat("crystal");
                crystal(b, vec3(x, 0.022, z), n, l, r);
            }
        }
        "item_ice" if made(name) => put(b, name, 2200, ry(0.0), [-0.075, 0.0, -0.065], [0.075, 0.08, 0.065]),
        "item_ice" => {
            b.mat("ice");
            for (p, h, turn) in [(vec3(-0.024, 0.036, 0.0), vec3(0.05, 0.036, 0.04), 20.0f32), (vec3(0.044, 0.024, 0.02), vec3(0.03, 0.024, 0.028), 70.0), (vec3(0.022, 0.02, -0.042), vec3(0.027, 0.02, 0.022), 130.0)] {
                b.vary().at(t(p.x, p.y, p.z) * ry(turn), |b| crag(b, Vec3::ZERO, h, 0.18));
            }
        }
        "item_kelp" if made(name) => put(b, name, 2500, ry(0.0), [-0.16, 0.0, -0.08], [0.16, 0.1, 0.08]),
        "item_kelp" => kelp(b),
        "item_aloe" if made(name) => put(b, name, 1800, ry(0.0), [-0.11, 0.0, -0.11], [0.11, 0.08, 0.11]),
        "item_aloe" => {
            aloe_leaf(b, t(0.0, 0.004, 0.012) * ry(176.0), 0.21);
            aloe_leaf(b, t(0.005, 0.02, -0.012) * ry(189.0), 0.18);
        }
        "item_herb" => herb(b),
        "item_mushroom" if made(name) => put(b, name, 2500, ry(0.0), [-0.075, 0.0, -0.06], [0.075, 0.085, 0.06]),
        "item_mushroom" => {
            for (x, z, h, cap, lie, turn) in [(-0.03f32, 0.012f32, 0.075f32, 0.036f32, 0.0f32, 0.0f32), (0.028, -0.008, 0.055, 0.028, 8.0, 40.0), (0.012, 0.038, 0.04, 0.02, -12.0, 100.0)] {
                b.at(t(x, 0.0, z) * ry(turn) * rz(lie), |b| {
                    b.mat("mushroom_stem").lathe(&[(0.0, 0.0), (cap * 0.42, 0.002), (cap * 0.36, h * 0.3), (cap * 0.27, h * 0.8)], 14, TAU);
                    b.lathe(&[(0.0, h * 0.8), (cap * 0.5, h * 0.79), (cap * 0.97, h * 0.72)], 20, TAU);
                    b.mat("mushroom").lathe(&[(cap * 0.96, h * 0.715), (cap, h * 0.76), (cap * 0.88, h * 0.93), (cap * 0.52, h * 1.06), (0.0, h * 1.1)], 20, TAU);
                });
            }
        }
        "item_sling_stone" if made(name) => put(b, name, 1500, ry(0.0), [-0.05, 0.0, -0.05], [0.05, 0.065, 0.05]),
        "item_sling_stone" => {
            for (i, (x, y, z, r)) in [(-0.024f32, 0.019f32, 0.004f32, 0.023f32), (0.024, 0.017, 0.014, 0.0205), (0.004, 0.017, -0.032, 0.02), (0.002, 0.048, -0.003, 0.02)].into_iter().enumerate() {
                lump(b, ["rock_dark", "rock_pale", "rock_brown", "rock"][i], vec3(x, y, z), r, 0.09, 70.0);
            }
        }
        _ => return name.strip_prefix("fold_").is_some_and(|of| fold(b, of)),
    }
    true
}

/// A chop: meat with its rim of fat and the rib it hung on.
fn cut(b: &mut B, flesh: &str, fat: &str, marks: Option<&str>) {
    let edge = |a: f32| 1.0 + 0.13 * (a * 2.0 + 0.6).cos() + 0.07 * (a * 3.0 + 1.9).sin() + 0.02 * (a * 7.0).sin();
    let n = 40;
    let ring = |k: f32, y: f32| -> Vec<Vec3> {
        (0..n).rev().map(|i| i as f32 / n as f32 * TAU).map(|a| vec3(a.cos() * 0.07 * edge(a) * k, y + 0.0016 * k * (a * 5.0 + k * 9.0).sin(), a.sin() * 0.05 * edge(a) * k)).collect()
    };
    let top = |k: f32| 0.027 + 0.004 * (1.0 - k * k);
    let mut body = crate::mb::loft_mesh(&[ring(0.86, 0.002), ring(0.97, 0.007), ring(1.0, 0.015), ring(0.96, 0.023), ring(0.86, top(0.86)), ring(0.5, top(0.5)), ring(0.02, top(0.0))], true, true, 75.0);
    // Seen from above the grain runs across, not to the middle
    for i in 0..body.pos.len() {
        body.uv[i] = vec2(body.pos[i].x + body.pos[i].y, body.pos[i].z + body.pos[i].y);
    }
    b.mat(flesh).add(body);
    // The rim runs around the back and gets thin at its ends
    let rim: Vec<Vec3> = (0..=18).map(|i| 0.25 + 3.3 * i as f32 / 18.0).map(|a| vec3(a.cos() * 0.0715 * edge(a), 0.0148, -a.sin() * 0.0515 * edge(a))).collect();
    let thick: Vec<f32> = (0..=18).map(|i| 0.003 + 0.0085 * (i as f32 / 18.0 * PI).sin().max(0.0).sqrt()).collect();
    b.mat(fat).vary().tube_r(&rim, &thick, 10);
    if let Some(mat) = marks {
        b.mat(mat);
        for i in 0..5 {
            let x = -0.044 + 0.021 * i as f32;
            let w = 0.034 * (1.0 - (x / 0.075).powi(2)).max(0.1).sqrt();
            b.cable(&[-1.0f32, -0.5, 0.0, 0.5, 0.85].map(|k| vec3(x + 0.014 * k, top((x / 0.07).hypot(k * w / 0.05)) - 0.0013, k * w)), 0.003, 7);
        }
    } else {
        // Marbled: veins that lie almost flush
        for (x, z, turn, l) in [(-0.034f32, 0.004f32, 24.0f32, 0.026f32), (-0.006, 0.018, -12.0, 0.03), (0.004, -0.014, 35.0, 0.028), (0.034, 0.008, -30.0, 0.02), (0.03, -0.018, 8.0, 0.016), (-0.03, 0.026, 5.0, 0.014)] {
            let d = Vec2::from_angle(turn.to_radians());
            let p = |k: f32| {
                let q = vec2(x, z) + d * l * k + d.perp() * 0.004 * (k * 5.0 + x * 90.0).sin();
                vec3(q.x, top((q.x / 0.07).hypot(q.y / 0.05)) - 0.0009, q.y)
            };
            let path: Vec<Vec3> = (0..=8).map(|i| p(i as f32 / 4.0 - 1.0)).collect();
            let r: Vec<f32> = (0..=8).map(|i| 0.0005 + 0.0021 * (i as f32 / 8.0 * PI).sin()).collect();
            b.tube_r(&path, &r, 7);
        }
    }
    b.mat("bone").tube_r(&[vec3(0.045, 0.014, 0.006), vec3(0.085, 0.0145, 0.012), vec3(0.118, 0.0155, 0.02)], &[0.0095, 0.0085, 0.0098], 12);
    b.sphere(vec3(0.119, 0.0155, 0.0205), vec3(0.0085, 0.0096, 0.0098), 12);
}

/// Straight enough for a haft, with the stubs of what grew on them.
fn sticks(b: &mut B) {
    for (i, (y, z, turn, l, r)) in [(0.012f32, 0.0f32, 2.0f32, 0.44f32, 0.0115f32), (0.01, 0.024, -5.0, 0.38, 0.0095), (0.029, 0.012, 7.0, 0.4, 0.0088)].into_iter().enumerate() {
        let path: Vec<Vec3> = (0..=9).map(|k| k as f32 / 9.0).map(|f| vec3((f - 0.5) * l, 0.004 * (f * 8.0 + i as f32 * 2.0).sin(), 0.006 * (f * 5.0 + i as f32).sin())).collect();
        let radii: Vec<f32> = (0..=9).map(|k| r * (1.08 - 0.034 * k as f32)).collect();
        b.at(t(0.0, y, z) * ry(turn), |b| {
            b.mat("branch_dry").vary().tube_r(&path, &radii, 9);
            b.mat("wood_fresh");
            for (p, r, s) in [(path[0], radii[0], -1.0f32), (path[9], radii[9], 1.0)] {
                b.cyl(p, p + Vec3::X * s * 0.0012, r * 0.86, r * 0.8, 9);
            }
            for k in [3, 6] {
                let d = vec3(0.6, if (k + i) % 2 == 0 { 0.7 } else { 0.35 }, if i == 1 { 0.8 } else { -0.6 }).normalize();
                b.mat("branch_dry").cyl(path[k], path[k] + d * (r + 0.016), r * 0.45, r * 0.3, 6);
            }
        });
    }
}

fn bones(b: &mut B) {
    b.mat("bone");
    for (y, z, turn, l, r) in [(0.02f32, -0.012f32, 5.0f32, 0.1f32, 0.0092f32), (0.017, 0.03, -8.0, 0.084, 0.008), (0.048, 0.008, 14.0, 0.09, 0.0085)] {
        b.vary().at(t(0.0, y, z) * ry(turn), |b| {
            b.tube_r(&[-1.0f32, -0.8, -0.4, 0.0, 0.4, 0.8, 1.0].map(|k| vec3(k * l, 0.005 * (1.0 - k * k), 0.0)), &[1.9f32, 1.35, 1.02, 0.95, 1.0, 1.4, 1.8].map(|k| k * r), 12);
            for s in [1.0f32, -1.0] {
                for k in [1.0f32, -1.0] {
                    b.sphere(vec3(s * (l + r * 0.3), 0.0, k * r * 1.05), vec3(r * 1.45, r * 1.35, r * 1.3), 12);
                }
            }
        });
    }
    b.mat("rope").torus(vec3(0.004, 0.031, 0.01), vec3(1.0, 0.0, 0.1).normalize(), 0.037, 0.003, 28, 6);
    b.torus(vec3(0.012, 0.031, 0.01), vec3(1.0, 0.0, -0.05).normalize(), 0.037, 0.003, 28, 6);
}

/// Billets that kept the shape of the wood.
fn charcoal(b: &mut B) {
    for (x, y, z, turn, l, r) in [(-0.012f32, 0.023f32, -0.03f32, 8.0f32, 0.062f32, 0.023f32), (0.012, 0.02, 0.022, -14.0, 0.052, 0.02), (0.0, 0.055, -0.004, 38.0, 0.05, 0.019), (-0.055, 0.013, 0.036, 65.0, 0.026, 0.013)] {
        let n = 11;
        let chip: Vec<f32> = (0..n).map(|_| b.rng.range(0.82, 1.08)).collect();
        let ring = |x: f32, k: f32| -> Vec<Vec3> { (0..n).map(|i| (i as f32 / n as f32 * TAU, chip[i])).map(|(a, c)| vec3(x + 0.004 * (a * 2.0 + x * 40.0).sin(), a.sin() * r * k * c, a.cos() * r * k * c)).collect() };
        b.at(t(x, y, z) * ry(turn) * rz(3.0), |b| {
            b.mat("bark_burnt").vary().loft(&[ring(-l, 0.93), ring(-l * 0.5, 1.03), ring(-l * 0.1, 0.97), ring(l * 0.4, 1.05), ring(l, 0.92)], true, false, 24.0);
            // Broken across, where it glitters
            b.mat("ore_coal").loft(&[ring(-l, 0.93), ring(-l - 0.002, 0.5), ring(-l + 0.002, 0.05)].into_iter().rev().collect::<Vec<_>>(), true, false, 20.0);
            b.loft(&[ring(l, 0.92), ring(l + 0.002, 0.5), ring(l - 0.002, 0.05)], true, false, 20.0);
        });
    }
}

/// Blades laid together and tied.
fn kelp(b: &mut B) {
    for i in 0..7 {
        let (turn, phase, l) = (-15.0 + 5.0 * i as f32, i as f32 * 1.7, 0.125 + 0.012 * ((i * 3) % 4) as f32);
        let at = move |u: f32, v: f32| {
            let f = u * 2.0 - 1.0;
            let w = 0.02 * (1.0 - f.powi(4)).max(0.04) * (0.45 + 0.55 * f.abs().sqrt());
            vec3(f * l, 0.006 + 0.0042 * i as f32 + 0.0055 * (f * 9.0 + phase).sin() * f.abs() + 0.004 * (v * 6.0 + f * 11.0 + phase).sin() * f.abs(), (v * 2.0 - 1.0) * w)
        };
        b.mat("kelp_leaf").at(ry(turn) * t(0.0, 0.0, (i % 3) as f32 * 0.008 - 0.008), |b| {
            b.sheet(22, 5, vec2(0.25, 0.04), at);
            b.sheet(22, 5, vec2(0.25, 0.04), move |u, v| at(1.0 - u, v) - Vec3::Y * 0.0012);
        });
    }
    b.mat("rope").torus(vec3(0.0, 0.02, 0.0), Vec3::X, 0.0215, 0.0028, 24, 6);
}

/// Along x, hollow side up.
fn aloe_leaf(b: &mut B, at: Affine3A, l: f32) {
    let w = |f: f32| 0.0235 * (1.0 - f.powf(1.9)).max(0.03);
    let y = |f: f32| 0.008 + 0.03 * f * f;
    let rings: Vec<Vec<Vec3>> = (0..=10)
        .map(|k| k as f32 / 10.0)
        .map(|f| {
            [(-1.0f32, 0.3f32), (-0.55, -0.12), (0.0, -0.3), (0.55, -0.12), (1.0, 0.3), (0.5, 0.2), (0.0, 0.12), (-0.5, 0.2)].iter().rev().map(|(z, h)| vec3((f - 0.5) * l, y(f) + h * w(f), z * w(f))).collect()
        })
        .collect();
    b.at(at, |b| {
        b.mat("aloe").vary().loft(&rings, true, true, 50.0);
        // Where it was cut the gel shows
        b.mat("glass_green").at(t(-l * 0.5 - 0.0005, y(0.0) + 0.001, 0.0), |b| {
            b.sphere(Vec3::ZERO, vec3(0.0012, 0.0045, 0.017), 10);
        });
        b.mat("fat");
        for k in 1..9 {
            let f = k as f32 / 9.5;
            for s in [1.0f32, -1.0] {
                let e = vec3((f - 0.5) * l, y(f) + 0.3 * w(f), s * w(f) * 0.97);
                b.cyl(e, e + vec3(0.002, 0.0006, s * 0.0036), 0.0013, 0.0002, 5);
            }
        }
    });
}

/// A bunch with red leaves, tied at the stems.
fn herb(b: &mut B) {
    for i in 0..9 {
        let a = i as f32 * 2.4;
        let r = (i as f32 / 9.0).sqrt();
        let foot = vec3(-0.095, 0.016 + 0.007 * r * a.sin(), 0.007 * r * a.cos());
        let tip = vec3(0.05 + 0.03 * (i as f32 * 1.3).sin(), 0.026 + 0.022 * r * a.sin(), 0.05 * r * a.cos());
        let mid = foot.lerp(tip, 0.45).with_z(tip.z * 0.18);
        b.mat("leaf_green").tube_r(&[foot, mid, tip], &[0.0019, 0.0017, 0.001], 6);
        for k in 0..5 {
            let p = mid.lerp(tip, 0.15 + 0.21 * k as f32);
            let s = k as f32 * 2.4 + a;
            b.mat(if k == 0 { "leaf_green" } else { "herb_leaf" });
            leaf(b, p, vec3(0.8, 0.6 * s.sin().abs() + 0.15, s.cos()).normalize(), 0.034 - 0.003 * k as f32, 0.013);
        }
    }
    b.mat("rope").torus(vec3(-0.045, 0.0185, 0.0), Vec3::X, 0.011, 0.0022, 18, 6);
    b.torus(vec3(-0.04, 0.0185, 0.0), Vec3::X, 0.011, 0.0022, 18, 6);
}

/// Cloth laid double, `w` and `d` half its size, the fold towards -z. Returns the height on top.
fn layers(b: &mut B, mat: &str, count: usize, w: f32, d: f32, thick: f32) -> f32 {
    let step = thick * 2.1;
    for i in 0..count {
        let turn = b.rng.range(-3.5, 3.5);
        let (w, d) = (w * b.rng.range(0.95, 1.0), d * b.rng.range(0.95, 1.0));
        let n = 16;
        let line: Vec<Vec2> = (0..=n)
            .map(|k| k as f32 / n as f32)
            .map(|f| {
                if f < 0.4 {
                    vec2(d - f / 0.4 * 2.0 * d, thick * 0.5)
                } else if f < 0.6 {
                    let a = (f - 0.4) / 0.2 * PI;
                    vec2(-d - thick * 0.55 * a.sin(), thick - thick * 0.5 * a.cos())
                } else {
                    vec2(-d + (f - 0.6) / 0.4 * 2.0 * d, thick * 1.5)
                }
            })
            .collect();
        let rings: Vec<Vec<Vec3>> = (0..=n)
            .map(|k| {
                let along = (line[(k + 1).min(n)] - line[k.saturating_sub(1)]).normalize();
                let up = vec2(along.y, -along.x) * thick * 0.52;
                // Cloth: the corners are round, the edges sag and nothing lies quite flat
                let corner = 1.0 - (line[k].x / d).abs().min(1.0).powi(10);
                let edge = w * (0.9 + 0.1 * corner + 0.02 * (k as f32 * 1.1 + i as f32 * 2.0).sin());
                let rest = |x: f32| thick * (0.13 * (x * 5.0 + line[k].x * 42.0 + i as f32 * 1.9).sin() - 0.42 * x.abs().powi(5));
                [(-1.0f32, 0.35f32), (-0.96, 0.8), (-0.85, 1.0), (-0.6, 1.05), (-0.3, 1.0), (0.0, 0.98), (0.3, 1.03), (0.6, 1.05), (0.85, 1.0), (0.96, 0.8), (1.0, 0.35), (1.0, -0.35), (0.96, -0.8), (0.85, -1.0), (0.4, -1.0), (-0.4, -1.0), (-0.85, -1.0), (-0.96, -0.8), (-1.0, -0.35)]
                    .iter()
                    .map(|&(x, s)| vec3(x * edge, line[k].y + up.y * s + rest(x), line[k].x + up.x * s))
                    .collect()
            })
            .collect();
        b.mat(mat).vary().at(t(0.0, step * i as f32, 0.0) * ry(turn), |b| {
            b.loft(&rings, true, true, 50.0);
        });
    }
    step * count as f32
}

/// A strap around the whole pile at `x`.
fn strap(b: &mut B, mat: &str, x: f32, top: f32, d: f32, width: f32) {
    let (h, w) = (0.0022, width * 0.5);
    let path = [(-d, 0.004f32), (-d - 0.006, 0.012), (-d - 0.006, top - 0.01), (-d + 0.004, top + 0.001), (0.0, top + 0.003), (d - 0.004, top + 0.001), (d + 0.004, top - 0.01), (d + 0.004, 0.012), (d, 0.004)];
    let rings: Vec<Vec<Vec3>> = (0..path.len())
        .map(|i| {
            let (a, c) = (path[i.saturating_sub(1)], path[(i + 1).min(path.len() - 1)]);
            let along = vec2(c.0 - a.0, c.1 - a.1).normalize();
            let out = vec2(-along.y, along.x) * h;
            let (z, y) = path[i];
            vec![vec3(x - w, y, z), vec3(x + w, y, z), vec3(x + w, y + out.y, z + out.x), vec3(x - w, y + out.y, z + out.x)]
        })
        .collect();
    b.mat(mat).loft(&rings, true, true, 40.0);
}

fn buckle(b: &mut B, mat: &str, p: Vec3, s: f32) {
    b.mat(mat);
    for k in [1.0f32, -1.0] {
        b.cube(p + vec3(k * s, 0.0, 0.0), vec3(0.0022, 0.0022, s), 0.001);
        b.cube(p + vec3(0.0, 0.0, k * s), vec3(s, 0.0022, 0.0022), 0.001);
    }
}

/// In the materials of the worn one, so that its styles fit.
fn fold(b: &mut B, of: &str) -> bool {
    match of {
        "hood" => {
            let top = layers(b, "linen", 2, 0.095, 0.075, 0.012);
            // The rim of the opening on top
            b.mat("linen").vary().at(t(0.0, top - 0.004, 0.012) * rx(4.0), |b| {
                let rim: Vec<Vec3> = (0..=16).map(|i| i as f32 / 16.0 * PI).map(|a| vec3(a.cos() * 0.062, 0.006, 0.045 - a.sin() * 0.075)).collect();
                b.tube(&rim, 0.0085, 9);
            });
        }
        "bandana" => {
            let top = layers(b, "linen_red", 2, 0.075, 0.062, 0.008);
            b.mat("linen_red").vary().at(t(0.03, top + 0.002, 0.0) * ry(24.0), |b| {
                b.cube(Vec3::ZERO, vec3(0.03, 0.0025, 0.056), 0.002);
            });
        }
        "coat-parka" if made("wear_coat-parka") => {
            // Quilted, with the roll of light fur that its hood is, its thin belt and the strip over its zip
            let cloth = super::arms::coat_cloth("fold_coat-parka").expect("its file is there");
            let top = layers(b, cloth, 2, 0.135, 0.1, 0.0145);
            collar(b, super::arms::light_fur(), top + 0.004, 0.058);
            b.mat(cloth).vary().cube(vec3(-0.035, top + 0.001, 0.0), vec3(0.09, 0.0035, 0.02), 0.003);
            for x in [-0.095f32, 0.0, 0.035] {
                b.mat("steel_dark").cyl(vec3(x, top + 0.003, 0.0), vec3(x, top + 0.006, 0.0), 0.006, 0.0055, 12);
            }
            strap(b, "rubber", -0.03, top + 0.0035, 0.1, 0.022);
            buckle(b, "steel_dark", vec3(-0.03, top + 0.0105, 0.0), 0.012);
        }
        "coat-fur" if made("wear_coat-fur") => {
            let cloth = super::arms::coat_cloth("fold_coat-fur").expect("its file is there");
            let top = layers(b, cloth, 2, 0.135, 0.1, 0.0145);
            collar(b, cloth, top, 0.055);
            strap(b, "leather_dark", -0.03, top, 0.1, 0.034);
            buckle(b, "steel_dark", vec3(-0.03, top + 0.007, 0.03), 0.015);
        }
        "hazmat" | "hazmat-cooling" if made("wear_hazmat") => {
            let cloth = super::arms::coat_cloth(&format!("fold_{of}")).expect("its file is there");
            let top = layers(b, cloth, 3, 0.13, 0.1, 0.0095);
            collar(b, cloth, top, 0.06);
            b.mat("plastic_black").cube(vec3(-0.035, top + 0.0005, 0.0), vec3(0.09, 0.0022, 0.0075), 0.001);
            strap(b, "rubber", -0.09, top, 0.1, 0.022);
        }
        "coat" | "coat-rain" | "coat-parka" if made("wear_coat") => {
            // The made coat in its cloth: its dark belt, and the row of buttons down the front
            let cloth = super::arms::coat_cloth(&format!("fold_{of}")).expect("one of its looks");
            let top = layers(b, cloth, 2, 0.135, 0.1, 0.0145);
            collar(b, cloth, top, 0.055);
            strap(b, "leather_dark", -0.03, top, 0.1, 0.034);
            buckle(b, "steel_dark", vec3(-0.03, top + 0.007, 0.03), 0.015);
            for x in [-0.105f32, -0.068, 0.012, 0.05] {
                b.mat("wood_dark").cyl(vec3(x, top - 0.003, 0.0), vec3(x, top + 0.002, 0.0), 0.0075, 0.007, 12);
            }
        }
        "coat" | "coat-fur" => {
            let top = layers(b, "leather_tan", 2, 0.135, 0.1, 0.0145);
            collar(b, "leather_tan", top, 0.055);
            strap(b, "leather_dark", -0.03, top, 0.1, 0.034);
            buckle(b, "brass", vec3(-0.03, top + 0.007, 0.03), 0.015);
        }
        "vest" => {
            let top = layers(b, "canvas_olive", 2, 0.13, 0.1, 0.0125);
            for x in [-0.075f32, 0.075] {
                strap(b, "canvas_grey", x, top, 0.1, 0.03);
            }
            for (i, x) in [-0.036f32, 0.0, 0.036].into_iter().enumerate() {
                b.mat("canvas_olive").vary().cube(vec3(x, top + 0.006, -0.045), vec3(0.015, 0.0085, 0.026), 0.004);
                b.cube(vec3(x, top + 0.013, -0.056 + 0.001 * i as f32), vec3(0.016, 0.0022, 0.014), 0.0015);
            }
            b.mat("canvas_tan").vary().cube(vec3(0.0, top + 0.005, 0.036), vec3(0.032, 0.0065, 0.026), 0.003);
        }
        "trousers" => {
            let top = layers(b, "canvas_olive", 2, 0.125, 0.082, 0.014);
            strap(b, "leather_dark", 0.066, top, 0.082, 0.03);
            buckle(b, "steel", vec3(0.066, top + 0.006, 0.0), 0.012);
            b.mat("leather").vary().cube(vec3(-0.04, top - 0.001, 0.004), vec3(0.04, 0.005, 0.034), 0.004);
        }
        "hazmat" => {
            let top = layers(b, "hazmat", 3, 0.13, 0.1, 0.0095);
            collar(b, "hazmat", top, 0.06);
            b.mat("plastic_black").cube(vec3(-0.035, top + 0.0005, 0.0), vec3(0.09, 0.0022, 0.0075), 0.001);
            strap(b, "rubber", -0.09, top, 0.1, 0.022);
        }
        "exosuit" => {
            let top = layers(b, "neoprene", 2, 0.13, 0.1, 0.012);
            b.mat("composite").at(t(0.0, top + 0.009, 0.0), |b| {
                b.cube(Vec3::ZERO, vec3(0.085, 0.009, 0.068), 0.007);
                b.cube(vec3(-0.1, -0.003, 0.0), vec3(0.018, 0.007, 0.05), 0.005);
                b.cube(vec3(0.1, -0.003, 0.0), vec3(0.018, 0.007, 0.05), 0.005);
                b.mat("steel_dark").cyl_y([0.0, 0.007, 0.0], 0.0215, 0.006, 24);
                b.mat("glow_cyan").cyl_y([0.0, 0.0095, 0.0], 0.0145, 0.005, 24);
            });
        }
        "gloves" | "gauntlets" => pair(b, of, |right| {
            let h = CAST.survivor.hand(right);
            // Fingers along x, the back up, one on the other
            let lay = basis(h.forward, -h.palm) * Affine3A::from_translation(-(h.wrist + h.forward * if of == "gloves" { 0.035 } else { -0.05 }));
            let (y, turn) = if right { (0.075, 17.0) } else { (0.035, -4.0) };
            t(0.0, y, 0.0) * ry(turn) * lay
        }),
        "boots" | "boots-wool" | "boots-combat" | "boots_sealed" | "boots_sealed-exo" | "sandals" => pair(b, of, |right| {
            let side = if right { 1.0 } else { -1.0 };
            let ankle = joint(&CAST.survivor, if right { "foot_r" } else { "foot_l" });
            t(side * 0.062, 0.012, 0.0) * ry(side * 4.0) * t(-ankle.x, 0.0, -ankle.z)
        }),
        "leg_armor" => pair(b, of, |right| {
            let side = if right { 1.0 } else { -1.0 };
            let s = if right { "r" } else { "l" };
            let j = |n: &str| joint(&CAST.survivor, &format!("{n}_{s}"));
            let (hip, foot) = (j("upper_leg"), j("foot"));
            // Side by side on their backs
            t(0.0, 0.075, side * 0.095) * basis((foot - hip).normalize(), Vec3::NEG_Z) * Affine3A::from_translation(-hip.lerp(foot, 0.45))
        }),
        _ => return false,
    }
    true
}

/// The neck of what lies folded, at its end.
fn collar(b: &mut B, mat: &str, top: f32, r: f32) {
    let path: Vec<Vec3> = (0..=18).map(|i| -0.35 + i as f32 / 18.0 * (PI + 0.7)).map(|a| vec3(0.085 + a.sin() * -r * 0.55 + r * 0.3, top + 0.004, a.cos() * r)).collect();
    let radii: Vec<f32> = (0..=18).map(|i| 0.0065 + 0.0055 * (i as f32 / 18.0 * PI).sin()).collect();
    b.mat(mat).vary().tube_r(&path, &radii, 10);
}

/// Turns `along` to x and `up` to y.
fn basis(along: Vec3, up: Vec3) -> Affine3A {
    let up = up.reject_from(along).normalize();
    Affine3A::from_mat3(Mat3::from_cols(along, up, along.cross(up)).transpose())
}

/// Both halves of a worn pair, each put to its place. A look (`boots-wool`) is the pair that is worn in it: its own
/// made one, or the hand-built one in its style.
fn pair(b: &mut B, of: &str, place: impl Fn(bool) -> Affine3A) {
    let at = [place(false), place(true)];
    let mut worn = super::raw(&format!("wear_{}", of.split('-').next().unwrap_or(of)));
    if of.contains('-') {
        worn.name = format!("wear_{of}");
        let style = super::wear::style(&worn.name);
        super::wear::restyle(&mut worn, style);
    }
    for part in worn.parts {
        b.mat_id(part.mat);
        for (right, m) in at.iter().enumerate() {
            let mut half = part.mesh.clone();
            half.skin.clear();
            half.idx = half.idx.as_chunks::<3>().0.iter().filter(|t| (t.iter().map(|&i| half.pos[i as usize].x).sum::<f32>() > 0.0) == (right == 1)).flatten().copied().collect();
            half.transform(m);
            b.add_raw(crate::mb::used(&half));
        }
    }
}
