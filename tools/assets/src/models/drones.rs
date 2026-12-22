//! The drones.

use std::f32::consts::{PI, TAU};

use glam::{Quat, Vec2, Vec3, vec2, vec3};

use super::dress;
use crate::biped::euler;
use crate::mats::{Mat, MatId};
use crate::mb::{B, rx, ry, t};
use crate::quad::Rig;
use crate::rig::{Clip, Key, Skeleton};
use crate::texgen::label;

/// Rotors turn with the body bobbing; index 0 is the small one.
pub fn drone_rig(name: &str) -> Skeleton {
    let big = name.ends_with("assault");
    let mut m = Rig::new(name);
    for (bone, parent, at) in [("root", "", [0.0, 0.0, 0.0]), ("body", "root", [0.0, 0.0, 0.0]), ("gun", "body", [0.0, if big { -0.16 } else { -0.08 }, -0.05])] {
        m.bone(bone, parent, at.into());
    }
    for (i, c) in rotors(big).iter().enumerate() {
        m.bone(&format!("rotor_{i}"), "body", *c);
    }
    for (i, c) in rotors(big).iter().enumerate() {
        m.bone(&format!("blur_{i}"), "body", *c);
    }
    let b = m;
    let mut s = b.skeleton;
    let n = s.bones.len();
    let bind = s.bind();
    let pose = |spin: f32, blur: bool, at: Vec3, tilt: Quat, gun: Quat| -> Vec<Key> {
        let mut k = bind.clone();
        k[1].pos += at;
        k[1].rot = tilt;
        k[2].rot = gun;
        for (i, k) in k.iter_mut().enumerate().take(n).skip(3) {
            k.rot = Quat::from_rotation_y(spin * TAU * if (i - 3) % 4 % 2 == 0 { 1.0 } else { -1.0 });
            if i >= 7 {
                // Streaks run behind their blades, a standing rotor has none.
                k.rot *= if i % 2 == 1 { Quat::IDENTITY } else { Quat::from_rotation_x(PI) };
                if !blur {
                    k.pos.y -= 30.0;
                }
            }
        }
        k
    };
    let looped = |name: &str, frames: usize, bob: f32, pitch: f32| Clip {
        name: name.into(),
        looped: true,
        frames: (0..frames)
            .map(|i| {
                let f = i as f32 / frames as f32;
                let (a, c) = (f * TAU).sin_cos();
                // 7 frames a turn, so blades look like they spin
                pose(i as f32 * 3.0 / 20.0, true, vec3(0.01 * c, bob * a, 0.0), euler(pitch + a, 0.0, 1.6 * c), Quat::IDENTITY)
            })
            .collect(),
    };
    let once = |name: &str, frames: usize, f: &dyn Fn(f32) -> (Vec3, Quat, Quat, f32)| Clip {
        name: name.into(),
        looped: false,
        frames: (0..frames)
            .map(|i| {
                let (at, tilt, gun, spin) = f(i as f32 / (frames - 1) as f32);
                pose(spin, name != "die" || i < 8, at, tilt, gun)
            })
            .collect(),
    };
    let r = Quat::IDENTITY;
    s.clips = vec![
        looped("idle", 60, 0.03, 0.0),
        looped("walk", 60, 0.025, -8.0),
        looped("run", 60, 0.02, -18.0),
        once("attack", 13, &|f| (vec3(0.0, 0.0, 0.05 * (f * PI).sin()), euler(5.0 * (f * PI).sin(), 0.0, 0.0), euler(4.0 * (f * PI).sin(), 0.0, 0.0), f * 2.0)),
        once("hit", 13, &|f| {
            let k = (1.0 - f) * (f * 14.0).sin();
            (vec3(0.05 * k, -0.04 * k, 0.03 * k), euler(10.0 * k, 0.0, 20.0 * k), r, f * 2.0)
        }),
        once("die", 34, &|f| {
            let e = f * f;
            (vec3(0.0, -0.06 * e, 0.0), euler(-16.0 * e, 200.0 * f * (1.0 - f * 0.4), 27.0 * e), euler(-30.0 * e, 14.0 * e, 0.0), 3.0 * (1.0 - (1.0 - f).powi(2)))
        }),
    ];
    s
}

fn rotors(big: bool) -> [Vec3; 4] {
    let (x, y, z) = if big { (0.46, 0.1, 0.42) } else { (0.225, 0.045, 0.2) };
    [vec3(-x, y, -z), vec3(x, y, -z), vec3(-x, y, z), vec3(x, y, z)]
}

pub fn drone(b: &mut B, kind: usize) {
    let big = kind == 1;
    let k = if big { 2.0f32 } else { 1.0 };
    let r = if big { 0.23 } else { 0.115 };
    let (hull, triangles) = if big { ("hull_assault", 6500) } else { ("hull_scout", 4600) };
    b.bone(Some(1));
    dress::put(b, hull, triangles);
    for (i, c) in rotors(big).into_iter().enumerate() {
        let out = vec3(c.x.signum(), 0.0, c.z.signum());
        let root = vec3(0.07, 0.003, 0.082) * k * out;
        let motor = vec3(c.x, c.y - 0.03 * k, c.z);
        let along = (motor - root).normalize();
        // Carbon tube in clamps, with its cables tied on
        b.mat("composite_dark").cyl(root, motor, 0.0095 * k, 0.0085 * k, 12);
        for f in [0.12f32, 0.86] {
            let p = root.lerp(motor, f);
            b.mat("steel_dark").cyl(p - along * 0.008 * k, p + along * 0.008 * k, 0.0125 * k, 0.0125 * k, 12);
            b.bolt(p + Vec3::Y * 0.0125 * k, Vec3::Y, 0.0032 * k);
        }
        let low = |f: f32, d: f32| root.lerp(motor, f) + vec3(0.0, -0.0105 * k - d, 0.0);
        b.mat("rubber").cable(&[low(0.0, 0.0), low(0.3, 0.004 * k), low(0.6, 0.0), low(0.95, 0.001)], 0.0026 * k, 6);
        b.mat("plastic_red").cable(&[low(0.02, -0.002), low(0.35, 0.0), low(0.65, 0.003 * k), low(0.95, 0.002)], 0.0016 * k, 5);
        for f in [0.34f32, 0.62] {
            let p = root.lerp(motor, f);
            b.mat("plastic_black").cyl(p - along * 0.0018 * k, p + along * 0.0018 * k, 0.0128 * k, 0.0128 * k, 10);
        }
        // Motor: mount, windings and bell
        let at = |y: f32| vec3(c.x, c.y + y * k, c.z);
        b.mat("steel_dark").cyl(at(-0.047), at(-0.036), 0.0175 * k, 0.0195 * k, 20);
        b.mat("copper");
        for w in 0..9 {
            let (sin, cos) = (w as f32 / 9.0 * TAU).sin_cos();
            b.cyl(at(-0.036) + vec3(cos, 0.0, sin) * 0.0135 * k, at(-0.023) + vec3(cos, 0.0, sin) * 0.0135 * k, 0.0038 * k, 0.0038 * k, 6);
        }
        b.mat("gunmetal").at(t(c.x, c.y, c.z), |b| {
            b.lathe(&[(0.0192 * k, -0.024 * k), (0.0197 * k, -0.011 * k), (0.0165 * k, -0.005 * k), (0.006 * k, -0.003 * k), (0.0, -0.003 * k)], 22, TAU);
        });
        // Status light on the end of the arm
        let red = c.z < 0.0;
        let tip = motor + along * 0.024 * k;
        b.mat("plastic_black").cyl(motor, tip, 0.0095 * k, 0.0085 * k, 12);
        b.mat(if red { "glow_red" } else { "glow_green" }).sphere(tip, vec3(0.0062, 0.0045, 0.0062) * k, 10);
        if big {
            // Duct with stator vanes
            b.mat("paint_black").vary().at(t(c.x, c.y, c.z), |b| {
                b.lathe(&[(r * 1.05, -0.02 * k), (r * 1.1, -0.021 * k), (r * 1.13, -0.008 * k), (r * 1.125, 0.013 * k), (r * 1.08, 0.019 * k), (r * 1.045, 0.013 * k), (r * 1.05, -0.02 * k)], 40, TAU);
            });
            b.mat("steel_dark");
            for v in 0..4 {
                let (sin, cos) = (v as f32 / 4.0 * TAU + 0.5).sin_cos();
                let d = vec3(cos, 0.0, sin);
                b.cyl(at(-0.032) + d * 0.015 * k, at(-0.012) + d * r * 1.07, 0.0036 * k, 0.003 * k, 6);
                b.bolt(at(0.0) + d * r * 1.128, d, 0.0045 * k);
            }
        } else {
            // Bumper on the outside
            let mid = c.z.atan2(c.x);
            let arc: Vec<Vec3> = (0..=12)
                .map(|j| {
                    let a = mid + (j as f32 / 12.0 - 0.5) * 2.5;
                    vec3(c.x + a.cos() * r * 1.1, c.y - 0.006, c.z + a.sin() * r * 1.1)
                })
                .collect();
            b.mat("composite_dark").tube(&arc, 0.0032, 7);
            for j in [2usize, 10] {
                b.tube(&[motor, (motor + arc[j]) * 0.5 - Vec3::Y * 0.004, arc[j]], 0.0024, 6);
            }
        }
        // Propeller
        b.bone(Some(3 + i as u32));
        b.mat("steel").cyl(at(-0.004), at(0.009), 0.0065 * k, 0.0045 * k, 6);
        b.mat("composite_dark");
        for h in 0..3 {
            b.at(t(c.x, c.y + 0.002 * k, c.z) * ry(120.0 * h as f32), |b| {
                let rings: Vec<Vec<Vec3>> = (0..=7)
                    .map(|j| {
                        let f = j as f32 / 7.0;
                        let chord = r * (0.07 + 0.13 * (f * 2.6).min(1.0) - 0.11 * f * f);
                        let twist = (26.0 - 17.0 * f).to_radians();
                        (0..8)
                            .map(|s| {
                                let (sin, cos) = (s as f32 / 8.0 * TAU).sin_cos();
                                let (z, y) = (cos * chord * 0.5, sin * chord * 0.07);
                                vec3(r * (0.04 + 0.95 * f), y * twist.cos() + z * twist.sin(), z * twist.cos() - y * twist.sin())
                            })
                            .collect()
                    })
                    .collect();
                b.loft(&rings, true, true, 50.0);
            });
        }
        // Streaks on a bone of their own, which hides them once the motor stands
        b.bone(Some(7 + i as u32));
        b.mat_id(streaks());
        let y = Vec3::Y * 0.003 * k;
        let (u, v) = (Vec3::X * r, Vec3::Z * r);
        let q = [c - u - v + y, c + u - v + y, c + u + v + y, c - u + v + y];
        b.card(q, [vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)], Some(Vec3::Y));
        b.bone(Some(1));
    }
    // Sensors: a stabilised camera and its smaller sisters
    let e = vec3(0.0, -0.004, -0.158) * k;
    for s in [1.0f32, -1.0] {
        b.mat("steel_dark").cube(e + vec3(s * 0.034, 0.002, 0.012) * k, vec3(0.004, 0.016, 0.026) * k, 0.002 * k);
        b.bolt(e + vec3(s * 0.038, 0.0, 0.0) * k, Vec3::X * s, 0.006 * k);
    }
    b.mat("plastic_black").sphere(e, Vec3::splat(0.03 * k), 24);
    b.mat("gunmetal").cyl(e - Vec3::Z * 0.02 * k, e - Vec3::Z * 0.034 * k, 0.0205 * k, 0.0195 * k, 26);
    b.mat("lens").sphere(e - Vec3::Z * 0.029 * k, vec3(0.0165, 0.0165, 0.0075) * k, 20);
    b.mat("glow_red").sphere(e - Vec3::Z * 0.0345 * k, vec3(0.0045, 0.0045, 0.0025) * k, 10);
    b.mat("glass_amber").cyl(e + vec3(0.017, 0.017, -0.0195) * k, e + vec3(0.0175, 0.0175, -0.0225) * k, 0.0048 * k, 0.0048 * k, 12);
    if big {
        // Turning laser scanner and a pair of side eyes
        b.mat("gunmetal").cyl(vec3(0.0, 0.08, -0.17), vec3(0.0, 0.092, -0.17), 0.05, 0.046, 26);
        b.mat("lens").cyl(vec3(0.0, 0.092, -0.17), vec3(0.0, 0.116, -0.17), 0.04, 0.04, 28);
        b.mat("gunmetal").cyl(vec3(0.0, 0.116, -0.17), vec3(0.0, 0.127, -0.17), 0.045, 0.036, 26);
        for s in [1.0f32, -1.0] {
            let p = vec3(s * 0.078, 0.012, -0.29);
            b.mat("gunmetal").cyl(p + Vec3::Z * 0.05, p, 0.017, 0.0165, 18);
            b.mat("lens").sphere(p, vec3(0.0135, 0.0135, 0.006), 16);
        }
    }
    b.mat("label").at(t(0.0, 0.0538 * k, 0.045 * k) * rx(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.026 * k, 0.0, 0.0), vec3(0.0, 0.0065 * k, 0.0), label(if big { "hazard" } else { "atlas" }));
    });
    // Aerials
    for (x, l) in [(0.022f32, 0.11f32), (-0.022, 0.075)] {
        let p = vec3(x, 0.024, 0.142) * k;
        b.mat("plastic_black").cyl(p, p + Vec3::Y * 0.014 * k, 0.0048 * k, 0.004 * k, 10);
        b.cyl(p + Vec3::Y * 0.014 * k, p + vec3(x * 0.4, l, 0.03) * k, 0.0017 * k, 0.0011 * k, 6);
    }
    // Power leads between battery and hull
    for s in [1.0f32, -1.0] {
        b.mat(if s > 0.0 { "plastic_red" } else { "rubber" });
        b.cable(&[vec3(s * 0.012, 0.045, 0.108) * k, vec3(s * 0.016, 0.052, 0.128) * k, vec3(s * 0.02, 0.036, 0.142) * k, vec3(s * 0.018, 0.02, 0.146) * k], 0.0034 * k, 7);
    }
    b.bone(Some(2));
    let gun = vec3(0.0, if big { -0.16 } else { -0.08 }, -0.05);
    if big {
        b.mat("gunmetal").cyl(gun + Vec3::Y * 0.085, gun + Vec3::Y * 0.03, 0.06, 0.052, 26);
        b.mat("steel_dark").sphere(gun + Vec3::Y * 0.02, vec3(0.056, 0.05, 0.062), 20);
        b.cyl(gun - Vec3::X * 0.09, gun + Vec3::X * 0.09, 0.02, 0.02, 16);
        for s in [1.0f32, -1.0] {
            let p = gun + vec3(s * 0.085, 0.0, 0.0);
            b.mat("paint_black").vary().cube(p, vec3(0.034, 0.042, 0.125), 0.008);
            b.mat("gunmetal").cube(p + vec3(0.0, 0.043, 0.01), vec3(0.018, 0.005, 0.08), 0.003);
            b.pipe(p - Vec3::Z * 0.115, p - Vec3::Z * 0.34, 0.0145, 0.006, 18);
            // Perforated shroud and muzzle brake
            for i in 0..6 {
                b.mat("steel_dark").torus(p - Vec3::Z * (0.14 + 0.022 * i as f32), Vec3::Z, 0.0185, 0.0036, 18, 6);
            }
            b.mat("steel_dark").pipe(p - Vec3::Z * 0.325, p - Vec3::Z * 0.365, 0.0205, 0.007, 18);
            b.mat("glow_red").cyl(p - Vec3::Z * 0.318, p - Vec3::Z * 0.32, 0.0085, 0.0085, 12);
            for (y, z) in [(0.026f32, 0.1f32), (-0.026, 0.1), (0.026, -0.1), (-0.026, -0.1)] {
                b.mat("steel").bolt(p + vec3(s * 0.034, y, z), Vec3::X * s, 0.0055);
            }
            b.mat("rubber").cable(&[p + Vec3::Z * 0.12, p + vec3(0.0, 0.04, 0.17), p + vec3(-s * 0.04, 0.09, 0.14), p + vec3(-s * 0.06, 0.1, 0.08)], 0.0085, 8);
        }
    } else {
        b.mat("gunmetal").cyl(gun + Vec3::Y * 0.045, gun + Vec3::Y * 0.018, 0.024, 0.021, 20);
        b.mat("steel_dark").cube(gun, vec3(0.0145, 0.0165, 0.038), 0.004);
        b.mat("gunmetal").pipe(gun - Vec3::Z * 0.034, gun - Vec3::Z * 0.105, 0.0078, 0.0032, 16);
        b.mat("steel_dark").pipe(gun - Vec3::Z * 0.092, gun - Vec3::Z * 0.11, 0.0105, 0.004, 16);
        b.mat("glow_red").cyl(gun - Vec3::Z * 0.088, gun - Vec3::Z * 0.0885, 0.0045, 0.0045, 10);
        b.mat("rubber").cable(&[gun + Vec3::Z * 0.036, gun + vec3(0.0, 0.012, 0.055), gun + vec3(0.0, 0.04, 0.05)], 0.0032, 7);
    }
    b.bone(Some(1));
    // Landing gear with rubber feet
    for s in [1.0f32, -1.0] {
        let (x, y) = (s * 0.075 * k, if big { -0.27 } else { -0.115 });
        b.mat("composite_dark").cable(&[vec3(x, y + 0.012 * k, -0.12 * k), vec3(x, y, -0.09 * k), vec3(x, y, 0.09 * k), vec3(x, y + 0.012 * k, 0.12 * k)], 0.005 * k, 8);
        for z in [-0.06f32, 0.06] {
            let (top, low) = (vec3(s * 0.04 * k, -0.036 * k, z * k), vec3(x, y, z * k));
            b.mat("composite_dark").cyl(top, low, 0.0046 * k, 0.004 * k, 8);
            b.mat("steel_dark").cyl(top, top.lerp(low, 0.18), 0.0075 * k, 0.0068 * k, 10);
            b.mat("rubber").cyl(low - Vec3::Z * 0.011 * k, low + Vec3::Z * 0.011 * k, 0.0072 * k, 0.0072 * k, 10);
        }
    }
    b.bone(None);
}

/// Blurred blades, seen from both sides
fn streaks() -> MatId {
    Mat::register(Mat { name: "rotor_blur".into(), base: Some("body:blur:base".into()), metallic: 0.0, rough: 0.6, cutoff: 0.5, double: true, ..Mat::default() })
}
