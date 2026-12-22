//! The drones.

use std::f32::consts::{PI, TAU};

use glam::{Quat, Vec2, Vec3, vec2, vec3};

use crate::biped::euler;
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
    let b = m;
    let mut s = b.skeleton;
    let n = s.bones.len();
    let bind = s.bind();
    let pose = |spin: f32, at: Vec3, tilt: Quat, gun: Quat| -> Vec<Key> {
        let mut k = bind.clone();
        k[1].pos += at;
        k[1].rot = tilt;
        k[2].rot = gun;
        for (i, k) in k.iter_mut().enumerate().take(n).skip(3) {
            k.rot = Quat::from_rotation_y(spin * TAU * if i % 2 == 0 { 1.0 } else { -1.0 });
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
                pose(i as f32 * 3.0 / 20.0, vec3(0.01 * c, bob * a, 0.0), euler(pitch + a, 0.0, 1.6 * c), Quat::IDENTITY)
            })
            .collect(),
    };
    let once = |name: &str, frames: usize, f: &dyn Fn(f32) -> (Vec3, Quat, Quat, f32)| Clip {
        name: name.into(),
        looped: false,
        frames: (0..frames)
            .map(|i| {
                let (at, tilt, gun, spin) = f(i as f32 / (frames - 1) as f32);
                pose(spin, at, tilt, gun)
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
    b.bone(Some(1));
    let side = |b: &mut B, poly: &[(f32, f32)], w: f32, bevel: f32| {
        let poly: Vec<Vec2> = poly.iter().map(|p| vec2(p.0, p.1) * k).collect();
        b.at(ry(90.0), |b| {
            b.extrude(&poly, w * k, bevel * k);
        });
    };
    // Hull
    b.mat(if big { "paint_grey" } else { "composite_white" }).vary();
    side(b, &[(-0.15, -0.02), (-0.1, -0.05), (0.09, -0.05), (0.16, -0.015), (0.15, 0.02), (0.06, 0.055), (-0.1, 0.06), (-0.16, 0.02)], 0.13, 0.014);
    b.mat("composite_dark");
    side(b, &[(-0.12, -0.03), (0.1, -0.032), (0.12, 0.005), (0.05, 0.035), (-0.12, 0.036)], 0.17, 0.012);
    for c in rotors(big) {
        // Arm, motor and guard
        b.mat("composite_dark").cyl(vec3(c.x * 0.25, 0.0, c.z * 0.3), vec3(c.x, c.y - 0.035 * k, c.z), 0.013 * k, 0.01 * k, 10);
        b.mat("steel_dark").cyl(vec3(c.x, c.y - 0.045 * k, c.z), vec3(c.x, c.y - 0.004 * k, c.z), 0.019 * k, 0.017 * k, 16);
        b.mat("composite_dark").at(t(c.x, c.y, c.z), |b| {
            b.lathe(&[(r * 1.06, -0.016 * k), (r * 1.13, -0.012 * k), (r * 1.13, 0.012 * k), (r * 1.06, 0.016 * k), (r * 1.06, -0.016 * k)], 34, TAU);
            for i in 0..3 {
                let a = i as f32 * TAU / 3.0 + 0.4;
                b.cyl(vec3(0.0, -0.025 * k, 0.0), vec3(a.cos() * r * 1.08, -0.01 * k, a.sin() * r * 1.08), 0.004 * k, 0.003 * k, 6);
            }
        });
        let red = c.z < 0.0;
        b.mat(if red { "glow_red" } else { "glow_white" }).sphere(vec3(c.x * (1.0 + r * 1.1 / c.x.abs()), c.y, c.z), Vec3::splat(0.008 * k), 8);
    }
    for (i, c) in rotors(big).iter().enumerate() {
        b.bone(Some(3 + i as u32));
        b.mat("plastic_black").cyl(*c - Vec3::Y * 0.006 * k, *c + Vec3::Y * 0.012 * k, 0.011 * k, 0.007 * k, 12);
        for h in 0..3 {
            b.at(t(c.x, c.y + 0.004 * k, c.z) * ry(120.0 * h as f32) * rx(9.0), |b| {
                b.at(rx(-90.0), |b| {
                    b.extrude(&[vec2(0.006 * k, -0.007 * k), vec2(r * 0.45, -0.015 * k), vec2(r * 0.98, -0.007 * k), vec2(r * 0.98, 0.006 * k), vec2(r * 0.4, 0.013 * k), vec2(0.006 * k, 0.007 * k)], 0.0022 * k, 0.0006);
                });
            });
        }
    }
    b.bone(Some(1));
    // Eye
    let e = vec3(0.0, 0.0, -0.155 * k);
    b.mat("steel_dark").cyl(e, e - Vec3::Z * 0.02 * k, 0.034 * k, 0.031 * k, 24);
    b.mat("lens").sphere(e - Vec3::Z * 0.014 * k, Vec3::splat(0.026 * k), 18);
    b.mat("glow_red").sphere(e - Vec3::Z * 0.034 * k, Vec3::splat(0.009 * k), 12);
    b.mat("label").at(t(0.0, 0.0615 * k, 0.03 * k) * rx(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.03 * k, 0.0, 0.0), vec3(0.0, 0.0075 * k, 0.0), label(if big { "hazard" } else { "atlas" }));
    });
    b.mat("plastic_black").cyl(vec3(0.04 * k, 0.05 * k, 0.1 * k), vec3(0.05 * k, 0.15 * k, 0.13 * k), 0.003 * k, 0.002 * k, 6);
    b.bone(Some(2));
    let gun = vec3(0.0, if big { -0.16 } else { -0.08 }, -0.05);
    if big {
        b.mat("steel_dark").sphere(gun + Vec3::Y * 0.04, vec3(0.07, 0.06, 0.07), 18);
        for s in [1.0f32, -1.0] {
            let p = gun + vec3(s * 0.085, 0.0, 0.0);
            b.mat("paint_grey").cube(p, vec3(0.036, 0.045, 0.13), 0.01);
            b.mat("gunmetal").pipe(p - Vec3::Z * 0.12, p - Vec3::Z * 0.34, 0.017, 0.006, 16);
            for i in 0..4 {
                b.torus(p - Vec3::Z * (0.17 + 0.04 * i as f32), Vec3::Z, 0.018, 0.005, 16, 6);
            }
            b.mat("glow_red").cyl(p - Vec3::Z * 0.31, p - Vec3::Z * 0.315, 0.011, 0.011, 12);
            b.mat("rubber").cable(&[p + Vec3::Z * 0.12, p + vec3(0.0, 0.06, 0.18), p + vec3(-s * 0.05, 0.12, 0.12)], 0.009, 7);
        }
        b.mat("steel_dark").cyl(gun - Vec3::X * 0.09, gun + Vec3::X * 0.09, 0.02, 0.02, 14);
    } else {
        b.mat("steel_dark").sphere(gun + Vec3::Y * 0.02, Vec3::splat(0.03), 16);
        b.mat("gunmetal").pipe(gun, gun - Vec3::Z * 0.1, 0.012, 0.004, 14);
        b.mat("glow_red").cyl(gun - Vec3::Z * 0.085, gun - Vec3::Z * 0.088, 0.008, 0.008, 12);
    }
    b.bone(Some(1));
    // Skids
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        let (x, y) = (s * 0.075 * k, if big { -0.27 } else { -0.115 });
        b.cable(&[vec3(x, y + 0.012 * k, -0.12 * k), vec3(x, y, -0.09 * k), vec3(x, y, 0.09 * k), vec3(x, y + 0.012 * k, 0.12 * k)], 0.005 * k, 7);
        for z in [-0.06f32, 0.06] {
            b.cyl(vec3(x * 0.6, -0.04 * k, z * k), vec3(x, y, z * k), 0.004 * k, 0.004 * k, 7);
        }
    }
    b.bone(None);
}
