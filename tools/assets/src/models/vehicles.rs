//! Cars whose trim, seams and lamps follow one body surface.

use std::f32::consts::{PI, TAU};

use glam::{Vec3, vec2, vec3};

use super::ruins::{debris_glass, seat, wheel};
use crate::mb::{B, rx, ry, rz, spline, t};

#[derive(Clone, Copy, PartialEq)]
pub(super) enum Kind {
    Saloon,
    Estate,
    Burnt,
}

/// z, half width, bottom, belt, top at the centre. The front is -z.
const BODY: [[f32; 5]; 15] = [
    [-2.18, 0.70, 0.42, 0.71, 0.75],
    [-2.13, 0.765, 0.36, 0.765, 0.815],
    [-2.0, 0.81, 0.29, 0.81, 0.86],
    [-1.7, 0.835, 0.23, 0.845, 0.90],
    [-1.3, 0.845, 0.2, 0.868, 0.928],
    [-0.88, 0.852, 0.19, 0.885, 0.95],
    [-0.3, 0.858, 0.19, 0.895, 0.955],
    [0.3, 0.86, 0.19, 0.9, 0.955],
    [0.9, 0.857, 0.19, 0.905, 0.96],
    [1.3, 0.85, 0.2, 0.908, 0.965],
    [1.55, 0.843, 0.215, 0.905, 0.965],
    [1.85, 0.825, 0.25, 0.895, 0.955],
    [2.05, 0.795, 0.31, 0.87, 0.93],
    [2.14, 0.75, 0.38, 0.815, 0.87],
    [2.18, 0.69, 0.44, 0.76, 0.8],
];
const AXLES: [f32; 2] = [-1.33, 1.27];
const ARCH: f32 = 0.352;
const HUB: f32 = 0.31;

/// Smooth interpolation of the table.
fn body(z: f32) -> [f32; 4] {
    let z = z.clamp(BODY[0][0], BODY[14][0]);
    let i = (0..13).find(|&i| z <= BODY[i + 1][0]).unwrap_or(13);
    let (a, b) = (BODY[i], BODY[i + 1]);
    let f = (z - a[0]) / (b[0] - a[0]);
    let slope = |i: usize, c: usize| {
        let (lo, hi) = (BODY[i.saturating_sub(1)], BODY[(i + 1).min(14)]);
        (hi[c] - lo[c]) / (hi[0] - lo[0])
    };
    let h = b[0] - a[0];
    std::array::from_fn(|k| {
        let c = k + 1;
        let (m0, m1) = (slope(i, c) * h, slope(i + 1, c) * h);
        let (f2, f3) = (f * f, f * f * f);
        a[c] * (2.0 * f3 - 3.0 * f2 + 1.0) + m0 * (f3 - 2.0 * f2 + f) + b[c] * (3.0 * f2 - 2.0 * f3) + m1 * (f3 - f2)
    })
}

/// How far a knock pushes the side in.
fn dent(s: f32, y: f32, z: f32) -> f32 {
    [(1.0f32, 0.62f32, -1.85f32, 0.075f32, 0.3f32), (-1.0, 0.55, 0.6, 0.035, 0.26), (1.0, 0.6, 1.85, 0.03, 0.2), (-1.0, 0.7, -1.7, 0.02, 0.16)]
        .iter()
        .filter(|d| d.0 == s)
        .map(|d| d.3 * (-((y - d.1).powi(2) + (z - d.2).powi(2)) / (d.4 * d.4)).exp())
        .sum()
}

/// Half width of the side `s` at a height.
fn side(s: f32, y: f32, z: f32) -> f32 {
    let [w, _, belt, _] = body(z);
    let low = ((0.38 - y) / 0.2).clamp(0.0, 1.0);
    let high = ((y - 0.52) / (belt - 0.52)).clamp(0.0, 1.0);
    let crease = if y < 0.715 { 0.009 } else { 0.0 };
    w * (1.0 - 0.09 * low * low) - 0.028 * high * high + crease - dent(s, y, z)
}

/// Height of the bonnet and boot.
fn deck(x: f32, z: f32) -> f32 {
    let [w, _, belt, top] = body(z);
    let f = (x.abs() / (w - 0.04)).min(1.0);
    // A raised middle with a soft fold on both sides
    belt + 0.012 + (top - belt - 0.012) * (1.0 - f.powi(4)) + 0.008 * (1.0 - ((f - 0.62) / 0.07).abs()).max(0.0)
}

fn shell(b: &mut B) {
    let mut zs: Vec<f32> = (0..=44).map(|i| -2.18 + 4.36 * i as f32 / 44.0).chain([-2.155, -2.13, 2.13, 2.16]).collect();
    for c in AXLES {
        zs.retain(|z| (z - c).abs() > ARCH + 0.02);
        zs.extend((0..=16).map(|i| c - ARCH * (i as f32 / 16.0 * PI).cos()));
        zs.extend([c - ARCH - 0.003, c + ARCH + 0.003]);
    }
    zs.sort_by(f32::total_cmp);
    let rings: Vec<Vec<Vec3>> = zs
        .iter()
        .map(|&z| {
            let [w, mut lo, belt, _] = body(z);
            for c in AXLES {
                if (z - c).abs() <= ARCH {
                    lo = lo.max(HUB + (ARCH * ARCH - (z - c).powi(2)).max(0.0).sqrt());
                }
            }
            let half = |s: f32| {
                let mut p = vec![vec3(s * 0.4, lo, z), vec3(s * (side(s, lo, z) - 0.03), lo, z)];
                p.extend((0..=9).map(|k| {
                    let y = lo + 0.008 + (belt - 0.03 - lo - 0.008) * k as f32 / 9.0;
                    vec3(s * side(s, y, z), y, z)
                }));
                let edge = side(s, belt - 0.03, z);
                p.push(vec3(s * (edge - 0.012), belt - 0.006, z));
                p.push(vec3(s * (w - 0.05), deck(w - 0.05, z), z));
                p.extend([0.82f32, 0.68, 0.62, 0.56, 0.3].map(|f| vec3(s * f * w, deck(f * w, z), z)));
                p
            };
            let mut ring = half(1.0);
            ring.push(vec3(0.0, deck(0.0, z), z));
            ring.extend(half(-1.0).into_iter().rev());
            ring
        })
        .collect();
    b.loft(&rings, true, true, 34.0);
}

/// Bar with a rectangular section: `wide` across and `out` away from the car.
fn bar(b: &mut B, path: &[(Vec3, f32)], wide: Vec3, out: Vec3, thick: f32) {
    let rings: Vec<Vec<Vec3>> = path
        .iter()
        .map(|&(p, w)| {
            let (u, v) = (wide * w * 0.5, out * thick * 0.5);
            vec![p - u - v, p + u - v, p + u + v * 0.6, p + u * 0.7 + v, p - u * 0.7 + v, p - u + v * 0.6]
        })
        .collect();
    b.loft(&rings, true, true, 40.0);
}

/// Bumper bent around the corners; `end` is -1 in front.
fn bumper(b: &mut B, end: f32, mat: &str) {
    let path = spline(&[vec3(-0.85, 0.0, -0.36), vec3(-0.845, 0.0, -0.16), vec3(-0.76, 0.0, -0.045), vec3(-0.4, 0.0, -0.005), vec3(0.0, 0.0, 0.0), vec3(0.4, 0.0, -0.005), vec3(0.76, 0.0, -0.045), vec3(0.845, 0.0, -0.16), vec3(0.85, 0.0, -0.36)], 5);
    let ring = |k: usize| {
        let d = (path[(k + 1).min(path.len() - 1)] - path[k.saturating_sub(1)]).normalize();
        let out = vec3(-d.z, 0.0, d.x);
        [(-0.02f32, -0.075f32), (0.02, -0.075), (0.045, -0.05), (0.05, 0.0), (0.045, 0.05), (0.02, 0.075), (-0.02, 0.075)]
            .map(|(o, y)| {
                let p = path[k] + out * o + Vec3::Y * y;
                vec3(p.x * -end, p.y, p.z * end)
            })
            .to_vec()
    };
    b.mat(mat).loft(&(0..path.len()).map(ring).collect::<Vec<_>>(), true, true, 40.0);
    b.mat("rubber");
    let strip: Vec<Vec3> = path[4..path.len() - 4].iter().map(|p| vec3(-p.x * end, 0.0, (p.z + 0.05) * end)).collect();
    b.tube(&strip, 0.016, 6);
}

pub(super) fn car(b: &mut B, kind: Kind, paint: &str) {
    let burnt = kind == Kind::Burnt;
    let estate = kind == Kind::Estate;
    let trim = if burnt { "rust_dark" } else { "steel" };
    let black = if burnt { "rust_dark" } else { "plastic_black" };
    b.mat(paint);
    shell(b);

    // Wheel housings, arch lips
    for c in AXLES {
        for s in [-1.0f32, 1.0] {
            b.mat(paint);
            let lip: Vec<Vec3> = (0..=18)
                .map(|i| {
                    let a = i as f32 / 18.0 * PI;
                    let (y, z) = (HUB + a.sin() * (ARCH + 0.004), c - a.cos() * (ARCH + 0.004));
                    vec3(s * (side(s, y.max(0.3), z) + 0.002), y, z)
                })
                .collect();
            b.tube(&lip, 0.011, 6);
        }
        b.mat("rust_dark").cyl(vec3(-0.6, HUB, c), vec3(0.6, HUB, c), 0.035, 0.035, 10);
    }

    // Seams of doors, bonnet and boot
    b.mat("rust_dark");
    let last = if estate { 1.98 } else { 1.54 };
    for s in [-1.0f32, 1.0] {
        let across = |b: &mut B, z0: f32, z1: f32, y0: f32, y1: f32| {
            let p: Vec<Vec3> = (0..=10).map(|k| k as f32 / 10.0).map(|f| (y0 + (y1 - y0) * f, z0 + (z1 - z0) * f)).map(|(y, z)| vec3(s * (side(s, y, z) - 0.0015), y, z)).collect();
            b.tube(&p, 0.0045, 4);
        };
        across(b, -0.74, -0.74, 0.27, 0.88);
        across(b, 0.3, 0.3, 0.27, 0.885);
        across(b, 1.0, 1.12, 0.52, 0.885);
        across(b, 0.9, 1.0, 0.27, 0.52);
        across(b, -0.74, 0.9, 0.27, 0.27);
        across(b, 1.62, 1.62, 0.72, 0.8);
        across(b, 1.76, 1.76, 0.72, 0.8);
        across(b, 1.62, 1.76, 0.72, 0.72);
        across(b, 1.62, 1.76, 0.8, 0.8);
        let along = |b: &mut B, z0: f32, z1: f32, x0: f32, x1: f32| {
            let p: Vec<Vec3> = (0..=10).map(|k| k as f32 / 10.0).map(|f| (x0 + (x1 - x0) * f, z0 + (z1 - z0) * f)).map(|(x, z)| vec3(s * x, deck(x, z) - 0.0015, z)).collect();
            b.tube(&p, 0.0045, 4);
        };
        along(b, -0.96, -2.08, 0.75, 0.68);
        along(b, -0.96, -0.96, 0.0, 0.75);
        if !estate {
            along(b, last + 0.04, 2.1, 0.72, 0.68);
        }
    }

    // Cabin
    let (rw, ry1, zf, zr) = (0.585f32, 1.385f32, -0.3f32, if estate { 1.86f32 } else { 0.98f32 });
    let foot = if estate { 2.04 } else { 1.55 };
    let n = 9;
    let roof: Vec<Vec<Vec3>> = (0..=n)
        .map(|i| {
            let f = i as f32 / n as f32;
            let z = zf + (zr - zf) * f;
            let end = (1.0 - (f * n as f32).min((1.0 - f) * n as f32)).max(0.0);
            let y = ry1 + 0.03 * (f * PI).sin() - 0.022 * end;
            let w = rw + 0.02 * (f * PI).sin();
            let half = [(0.0f32, -0.03f32), (w - 0.03, -0.04), (w + 0.018, -0.03), (w + 0.018, -0.012), (w - 0.012, 0.006), (w - 0.06, 0.03), (w * 0.62, 0.05), (w * 0.3, 0.058)];
            half.iter().map(|&(x, h)| vec3(x, y + h, z)).chain([vec3(0.0, y + 0.06, z)]).chain(half[1..].iter().rev().map(|&(x, h)| vec3(-x, y + h, z))).collect()
        })
        .collect();
    b.mat(paint).loft(&roof, true, true, 35.0);
    let glass = "glass_dusty";
    for s in [-1.0f32, 1.0] {
        let out = vec3(s, 0.35, 0.0).normalize();
        b.mat(paint);
        bar(b, &[(vec3(s * 0.755, 0.9, -0.95), 0.06), (vec3(s * 0.69, 1.13, -0.64), 0.05), (vec3(s * 0.6, 1.375, -0.28), 0.05)], vec3(0.0, 0.5, 0.85) * -1.0, out, 0.05);
        bar(b, &[(vec3(s * 0.775, 0.88, 0.32), 0.085), (vec3(s * 0.7, 1.13, 0.325), 0.075), (vec3(s * 0.602, 1.385, 0.33), 0.07)], Vec3::Z, out, 0.045);
        if estate {
            bar(b, &[(vec3(s * 0.77, 0.89, 1.17), 0.09), (vec3(s * 0.6, 1.385, 1.1), 0.075)], Vec3::Z, out, 0.045);
            bar(b, &[(vec3(s * 0.755, 0.89, 1.99), 0.14), (vec3(s * 0.69, 1.14, 1.93), 0.11), (vec3(s * 0.59, 1.38, 1.83), 0.09)], Vec3::Z, out, 0.05);
        } else {
            bar(b, &[(vec3(s * 0.765, 0.89, 1.43), 0.34), (vec3(s * 0.69, 1.13, 1.2), 0.19), (vec3(s * 0.595, 1.375, 0.95), 0.12)], Vec3::Z, out, 0.05);
        }
        // Sills under the windows, rubber in their frames
        b.mat(trim).tube(&(0..=12).map(|k| -0.86 + (foot - 0.08 + 0.86) * k as f32 / 12.0).map(|z| vec3(s * (side(s, body(z)[2] - 0.03, z) - 0.012), body(z)[2] + 0.004, z)).collect::<Vec<_>>(), 0.009, 6);
        b.mat(black);
        b.tube(&[vec3(s * 0.745, 0.95, -0.9), vec3(s * 0.59, 1.36, -0.32)], 0.012, 5);
        if !burnt {
            // A front window half down, shards in the rear one
            let pane = |b: &mut B, z0: f32, z1: f32, up: f32| {
                let at = |z: f32, f: f32| vec3(s * (0.772 - 0.17 * f), 0.9 + 0.48 * f, z);
                b.mat(glass);
                let (a, c) = (z0, z1);
                let slant = 0.52 * up;
                b.loft(&[vec![at(a, 0.0), at(c, 0.0)], vec![at((a + slant).min(c - 0.05), up), at(c, up)]], false, false, 1.0);
                b.loft(&[vec![at(c, 0.0), at(a, 0.0)], vec![at(c, up), at((a + slant).min(c - 0.05), up)]], false, false, 1.0);
            };
            pane(b, -0.84, 0.28, if s > 0.0 { 0.97 } else { 0.34 });
            if s > 0.0 {
                pane(b, 0.37, if estate { 1.12 } else { 1.27 }, 0.0001);
            } else {
                b.mat(glass);
                for k in 0..6 {
                    let z = 0.42 + 0.13 * k as f32;
                    let h = b.rng.range(0.03, 0.16);
                    b.extrude_at(vec3(s * 0.77, 0.9, z), s, h);
                }
            }
            if estate {
                pane(b, 1.22, 1.92, 0.93);
            }
        }
        // Mirror on a stalk, handles, trim strip
        b.mat(paint).cyl(vec3(s * 0.8, 0.9, -0.72), vec3(s * 0.93, 0.965, -0.7), 0.011, 0.011, 6);
        b.at(t(s * 0.96, 0.99, -0.7) * ry(s * 12.0), |b| {
            b.mat(black).cube(Vec3::ZERO, vec3(0.078, 0.048, 0.03), 0.02);
            b.mat(if burnt { "rust_dark" } else { "steel" }).cube(vec3(0.0, 0.0, 0.03), vec3(0.066, 0.037, 0.003), 0.002);
        });
        for z in [0.17f32, 0.88] {
            let x = side(s, 0.79, z);
            b.mat("rust_dark").cube(vec3(s * (x - 0.003), 0.79, z), vec3(0.004, 0.024, 0.075), 0.003);
            b.mat(trim).cube(vec3(s * (x + 0.012), 0.796, z), vec3(0.008, 0.011, 0.068), 0.005);
        }
        if !burnt {
            b.mat("rubber");
            for (z0, z1) in [(-0.95f32, 0.88f32), (1.65, 2.06), (-2.05, -1.71)] {
                let p: Vec<Vec3> = (0..=10).map(|k| z0 + (z1 - z0) * k as f32 / 10.0).map(|z| vec3(s * (side(s, 0.5, z) + 0.004), 0.5, z)).collect();
                b.tube(&p, 0.014, 5);
            }
        }
        // Rocker panel, mud flaps
        b.mat("rust_dark").cube(vec3(s * 0.74, 0.19, -0.03), vec3(0.03, 0.035, 0.9), 0.012);
        if !burnt {
            for c in AXLES {
                b.mat("rubber").cube(vec3(s * 0.73, 0.27, c + ARCH + 0.02), vec3(0.1, 0.1, 0.005), 0.0);
            }
        }
    }
    // Windscreen and rear window, bulging a little
    if !burnt {
        let pane = |b: &mut B, lo: (f32, f32, f32), hi: (f32, f32, f32), bulge: f32| {
            for flip in [1.0f32, -1.0] {
                let rows: Vec<Vec<Vec3>> = (0..=6)
                    .map(|j| {
                        let f = j as f32 / 6.0;
                        let w = lo.0 + (hi.0 - lo.0) * f;
                        (0..=10)
                            .map(|i| {
                                let u = (i as f32 / 5.0 - 1.0) * flip;
                                vec3(u * w, lo.1 + (hi.1 - lo.1) * f + 0.012 * (f * PI).sin(), lo.2 + (hi.2 - lo.2) * f + bulge * (1.0 - u * u))
                            })
                            .collect()
                    })
                    .collect();
                b.mat(glass).loft(&rows, false, false, 60.0);
            }
        };
        pane(b, (0.735, 0.945, -0.92), (0.575, 1.375, -0.315), -0.045);
        if estate {
            pane(b, (0.71, 0.95, 2.04), (0.56, 1.37, 1.87), 0.02);
        }
        b.mat(black);
        for s in [-1.0f32, 1.0] {
            b.tube(&[vec3(s * 0.36, 0.975, -0.99), vec3(s * 0.18 - 0.1, 1.0, -0.93), vec3(s * 0.18 - 0.32, 1.02, -0.9)], 0.006, 5);
        }
        b.cube(vec3(0.0, 0.952, -0.945), vec3(0.72, 0.006, 0.035), 0.004);
        debris_glass(b, vec3(0.7, 0.0, 0.8), 0.35, 14);
    }
    // Inside: tub, dashboard, seats or their springs
    b.mat(black).bx([-0.72, 0.945, -0.86], [0.72, 0.968, foot - 0.08], 0.0);
    b.mat(black).cube(vec3(0.0, 0.985, -0.7), vec3(0.69, 0.06, 0.13), 0.03);
    b.mat(black).cube(vec3(-0.36, 1.05, -0.63), vec3(0.17, 0.035, 0.07), 0.02);
    b.torus(vec3(-0.36, 1.07, -0.42), vec3(0.0, 0.45, 1.0), 0.17, 0.013, 24, 6).cyl(vec3(-0.36, 1.07, -0.42), vec3(-0.36, 1.0, -0.6), 0.02, 0.02, 8);
    b.cube(vec3(-0.36, 1.07, -0.42), vec3(0.15, 0.012, 0.012), 0.005);
    for (x, z, w) in [(-0.36f32, -0.02f32, 0.24f32), (0.36, 0.02, 0.24), (0.0, 0.56, 0.6)] {
        if burnt {
            b.mat("rust_dark");
            for k in 0..=(w * 20.0) as usize {
                let x = x - w + k as f32 * 0.1;
                b.tube(&[vec3(x, 0.95, z + 0.2), vec3(x, 1.15, z + 0.26), vec3(x, 1.3, z + 0.33)], 0.006, 5);
            }
            for y in [1.02f32, 1.16, 1.3] {
                b.cyl(vec3(x - w, y, z + 0.16 + (y - 0.95) * 0.42), vec3(x + w, y, z + 0.16 + (y - 0.95) * 0.42), 0.008, 0.008, 5);
            }
        } else {
            seat(b, vec3(x, 0.72, z), w, "leather_dark");
            for s in if w > 0.3 { vec![-0.32f32, 0.32] } else { vec![0.0] } {
                b.mat("leather_dark").cube(vec3(x + s, 1.32, z + 0.37), vec3(0.12, 0.07, 0.035), 0.03);
            }
        }
    }

    // Face: grille in a dark recess, round lamps, one of them gone
    b.mat("rust_dark").cube(vec3(0.0, 0.605, -2.176), vec3(0.72, 0.09, 0.012), 0.01);
    b.mat(trim);
    for k in 0..6 {
        b.cube(vec3(0.0, 0.545 + 0.024 * k as f32, -2.19), vec3(0.42, 0.0045, 0.008), 0.002);
    }
    b.cube(vec3(0.0, 0.605, -2.195), vec3(0.012, 0.085, 0.012), 0.004).torus(vec3(0.0, 0.605, -2.206), Vec3::Z, 0.036, 0.006, 20, 5);
    for s in [-1.0f32, 1.0] {
        let p = vec3(s * 0.565, 0.607, -2.185);
        b.mat(trim).torus(p, Vec3::Z, 0.096, 0.014, 28, 8);
        if s > 0.0 && !burnt {
            b.mat("ceramic").sphere(p + Vec3::Z * 0.012, vec3(0.09, 0.09, 0.04), 20);
            b.mat(glass).sphere(p + Vec3::Z * 0.008, vec3(0.087, 0.087, 0.043), 20);
        } else {
            b.mat("steel_dark").bowl(p + Vec3::Z * 0.05, &[(0.0, 0.0), (0.05, 0.012), (0.09, 0.055)], 20);
            b.mat("rust_dark").cyl(p + Vec3::Z * 0.05, p, 0.012, 0.009, 8);
        }
        b.mat(if burnt { "rust" } else { "glass_amber" }).cube(vec3(s * 0.705, 0.605, -2.16), vec3(0.03, 0.055, 0.02), 0.01);
        // Tail
        b.mat("rust_dark").cube(vec3(s * 0.58, 0.68, 2.165), vec3(0.16, 0.075, 0.02), 0.012);
        for (k, m) in ["plastic_red", "plastic_red", "glass_amber", "ceramic"].iter().enumerate() {
            b.mat(if burnt { "rust" } else { m }).cube(vec3(s * (0.7 - 0.077 * k as f32), 0.68, 2.183), vec3(0.035, 0.062, 0.012), 0.008);
        }
    }
    // Bumpers, the front one hangs on one side
    b.at(t(0.0, 0.43, -2.2) * rz(4.0) * ry(1.5), |b| bumper(b, -1.0, trim));
    if burnt {
        b.at(t(0.2, 0.07, 2.42) * ry(9.0) * rx(80.0), |b| bumper(b, 1.0, trim));
    } else {
        b.at(t(0.0, 0.45, 2.2), |b| bumper(b, 1.0, trim));
    }
    for (z, turn) in [(-2.262f32, 180.0f32), (2.262, 0.0)] {
        if !(burnt && z > 0.0) {
            b.at(t(0.0, 0.43, z) * ry(turn), |b| {
                b.mat(if burnt { "rust" } else { "paint_white" }).cube(Vec3::ZERO, vec3(0.24, 0.052, 0.003), 0.002);
                b.mat("steel_dark").bolt(vec3(-0.21, 0.0, 0.003), Vec3::Z, 0.007).bolt(vec3(0.21, 0.0, 0.003), Vec3::Z, 0.007);
            });
        }
    }
    b.mat("rust").cyl(vec3(-0.5, 0.24, 1.6), vec3(-0.5, 0.23, 2.26), 0.024, 0.024, 10);
    b.mat("rust_dark").cube(vec3(0.0, 0.21, 0.0), vec3(0.62, 0.05, 1.95), 0.02);
    // Bonnet of the burnt one stands open over an engine block
    if burnt {
        b.at(t(0.0, 0.97, -0.98) * rx(52.0), |b| {
            b.mat("rust").vary().bx([-0.72, -0.012, -1.06], [0.72, 0.008, 0.0], 0.006);
            for x in [-0.4f32, 0.0, 0.4] {
                b.mat("rust_dark").bx([x - 0.03, -0.035, -1.0], [x + 0.03, -0.012, -0.05], 0.006);
            }
        });
        b.at(t(0.0, 0.94, -1.0) * rx(-3.6), |b| {
            b.mat("rust_dark").bx([-0.6, -0.05, -0.86], [0.6, 0.004, 0.0], 0.0);
        });
        b.mat("rust").bx([-0.2, 0.86, -1.75], [0.16, 1.02, -1.2], 0.03).cyl_y([0.36, 0.9, -1.4], 0.12, 0.1, 18);
        b.mat("rust_dark").bx([-0.16, 1.02, -1.7], [0.1, 1.07, -1.25], 0.02).bx([-0.58, 0.88, -1.3], [-0.34, 1.02, -1.12], 0.01);
    }
    for (i, &z) in AXLES.iter().enumerate() {
        for s in [-1.0f32, 1.0] {
            let flat = burnt || (i == 0 && s < 0.0);
            wheel(b, vec3(s * 0.735, if flat { 0.15 } else { HUB }, z), if flat { 0.25 } else { 0.312 }, 0.19, !flat);
            if !flat {
                b.mat(trim).at(t(s * 0.79, HUB, z) * rz(-90.0 * s), |b| {
                    b.lathe(&[(0.0, 0.03), (0.04, 0.028), (0.085, 0.012), (0.1, 0.0)], 24, TAU);
                });
            }
        }
    }
}

impl B {
    /// A shard standing in a window frame on the side `s`.
    fn extrude_at(&mut self, p: Vec3, s: f32, h: f32) {
        self.at(t(p.x, p.y, p.z) * rz(s * 19.0) * ry(90.0), |b| {
            b.extrude(&[vec2(-0.065, 0.0), vec2(0.065, 0.0), vec2(0.02, h)], 0.004, 0.0);
        });
    }

    /// Bowl opening towards -z.
    fn bowl(&mut self, p: Vec3, profile: &[(f32, f32)], seg: u32) {
        self.at(t(p.x, p.y, p.z) * rx(-90.0), |b| {
            b.lathe(profile, seg, TAU);
        });
    }
}
