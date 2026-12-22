//! Small items lying around and loot containers.

use std::f32::consts::{PI, TAU};

use glam::{Vec3, vec2, vec3};

use super::weapons::gear;
use crate::mb::{B, rx, ry, rz, t};
use crate::texgen::label;

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "item_bag" => sack(b, 0.13, 0.24),
        "item_ingot" => {
            b.mat("steel").vary().at(t(0.0, 0.025, 0.0), |b| ingot(b, 0.1));
            b.at(t(0.0, 0.0755, 0.004) * ry(68.0), |b| {
                b.vary();
                ingot(b, 0.1);
            });
        }
        "item_plate" => {
            for i in 0..3 {
                let turn = b.rng.range(-9.0, 9.0);
                b.mat(["sheet", "steel", "rust"][i]).vary().at(t(0.0, 0.006 + 0.0105 * i as f32, 0.0) * ry(turn), |b| {
                    let c = 0.02;
                    let (w, h) = (0.17, 0.12);
                    b.at(rx(-90.0), |b| {
                        b.extrude(&[vec2(-w + c, -h), vec2(w, -h), vec2(w, h - c), vec2(w - c, h), vec2(-w, h), vec2(-w, -h + c)], 0.009, 0.0015);
                    });
                });
            }
            b.mat("iron_raw");
            for (x, z) in [(-0.13, -0.08), (0.13, 0.08), (-0.13, 0.08), (0.13, -0.08)] {
                b.cyl(vec3(x, 0.03, z), vec3(x, 0.0335, z), 0.011, 0.01, 10);
            }
        }
        "item_log" => {
            for (x, y, r) in [(-0.075, 0.065, 0.066), (0.07, 0.06, 0.061), (0.0, 0.175, 0.064)] {
                log(b, vec3(x, y, 0.3), vec3(x + 0.01, y, -0.3), r, "bark_dead");
            }
            b.mat("rope");
            for z in [0.17f32, -0.17] {
                let path = [vec3(-0.14, 0.04, z), vec3(-0.12, 0.13, z), vec3(-0.05, 0.235, z), vec3(0.045, 0.235, z), vec3(0.12, 0.12, z), vec3(0.13, 0.03, z), vec3(0.0, -0.002, z), vec3(-0.14, 0.04, z)];
                b.cable(&path, 0.006, 6);
            }
        }
        "item_plank" => {
            for i in 0..4 {
                let turn = b.rng.range(-4.0, 4.0);
                let x = if i < 2 { -0.055 } else { 0.055 };
                let y = 0.0125 + 0.026 * (i % 2) as f32;
                let mat = ["wood_fresh", "wood", "wood_fresh", "wood_fresh"][i];
                b.mat(mat).at(t(x, y, 0.0) * ry(turn), |b| {
                    b.plank(Vec3::ZERO, vec3(0.05, 0.012, 0.36));
                });
            }
        }
        "item_rock" => {
            for (i, (x, z, s)) in [(-0.05, 0.02, 0.085), (0.065, 0.03, 0.065), (0.02, -0.065, 0.055)].iter().enumerate() {
                b.scan_in(["rock_07", "stone_01", "rock_09"][i], &[], 700, ry(70.0 * i as f32), vec3(*x, *s, *z), Vec3::splat(*s));
            }
        }
        "item_cloth" => {
            for (i, m) in ["linen", "canvas_tan", "linen"].iter().enumerate() {
                let y = 0.02 + 0.037 * i as f32;
                let turn = b.rng.range(-5.0, 5.0);
                b.mat(m).vary().at(t(0.0, y, 0.0) * ry(turn), |b| folded(b, 0.13, 0.02, 0.09));
            }
            b.mat("rope").cable(&[vec3(0.0, 0.0, 0.095), vec3(0.0, 0.06, 0.099), vec3(0.0, 0.116, 0.06), vec3(0.0, 0.117, -0.06), vec3(0.0, 0.06, -0.099), vec3(0.0, 0.0, -0.095)], 0.004, 6);
        }
        "item_can" => {
            b.scan_in("can_rusted", &[], 1800, ry(-60.0), vec3(0.0, 0.06, 0.0), Vec3::splat(0.06));
        }
        "item_bottle" => {
            b.mat("glass_green").lathe(
                &[(0.0, 0.0), (0.034, 0.0), (0.037, 0.006), (0.037, 0.14), (0.031, 0.165), (0.0145, 0.2), (0.0135, 0.245)], 24, TAU);
            b.mat("plastic_blue").lathe(&[(0.0165, 0.238), (0.0165, 0.262), (0.0, 0.264)], 18, TAU);
            b.mat("label").at(ry(30.0), |b| {
                let n = 8;
                for i in 0..n {
                    let a = |i: i32| -1.0 + 2.0 * i as f32 / n as f32;
                    let p = |a: f32, y: f32| vec3(a.sin() * 0.0375, y, a.cos() * 0.0375);
                    let r = label("water");
                    let u = |i: i32| r[0] + r[2] * i as f32 / n as f32;
                    b.card([p(a(i), 0.05), p(a(i + 1), 0.05), p(a(i + 1), 0.09), p(a(i), 0.09)],
                        [vec2(u(i), r[1] + r[3]), vec2(u(i + 1), r[1] + r[3]), vec2(u(i + 1), r[1]), vec2(u(i), r[1])], None);
                }
            });
        }
        "item_meat" => {
            let mut rings = Vec::new();
            for i in 0..=8 {
                let f = i as f32 / 8.0;
                let r = 0.075 * (f * PI).sin().powf(0.6).max(0.05) * (1.0 - 0.25 * f);
                rings.push((0..14).rev().map(|k| {
                    let a = k as f32 / 14.0 * TAU;
                    let j = b.rng.range(0.93, 1.07);
                    vec3((f - 0.5) * 0.24, 0.035 + a.sin() * r * 0.45 * j, a.cos() * r * j)
                }).collect::<Vec<_>>());
            }
            b.mat("flesh").loft(&rings, true, false, 70.0);
            b.mat("fat").cable(&[vec3(-0.1, 0.045, 0.02), vec3(-0.05, 0.05, 0.062), vec3(0.02, 0.05, 0.066), vec3(0.08, 0.045, 0.035)], 0.011, 8);
            b.mat("bone").cyl(vec3(0.07, 0.036, 0.0), vec3(0.2, 0.034, 0.012), 0.013, 0.011, 10);
            for s in [1.0f32, -1.0] {
                b.sphere(vec3(0.203, 0.034, 0.012 + s * 0.011), vec3(0.016, 0.014, 0.014), 10);
            }
        }
        "item_circuit" => {
            b.scan_in("circuit_board", &[], 3500, ry(20.0), vec3(0.0, 0.05, 0.0), vec3(0.1, 0.05, 0.1));
        }
        "item_cell" => {
            for (i, x) in [-0.045f32, 0.045].iter().enumerate() {
                b.at(t(*x, 0.0, 0.01 * i as f32), |b| {
                    b.mat("composite_dark").cyl_y([0.0, 0.0, 0.0], 0.034, 0.03, 20);
                    b.cyl_y([0.0, 0.115, 0.0], 0.034, 0.025, 20);
                    b.mat("glow_cyan").cyl_y([0.0, 0.03, 0.0], 0.025, 0.085, 18);
                    b.mat("steel");
                    for k in 0..4 {
                        let a = k as f32 * PI / 2.0 + 0.4;
                        b.cyl_y([a.cos() * 0.03, 0.025, a.sin() * 0.03], 0.0035, 0.095, 6);
                    }
                    b.mat("copper").cyl_y([0.0, 0.139, 0.0], 0.012, 0.01, 12);
                });
            }
        }
        "item_canister" => {
            b.scan_in("metal_jerrycan_green", &[], 4000, ry(0.0), vec3(0.0, 0.16, 0.0), Vec3::splat(0.16));
        }
        "item_box" => {
            b.scan_in("cardboard_box_01", &[], 1500, ry(8.0), vec3(0.0, 0.1, 0.0), Vec3::splat(0.14));
        }
        "item_paper" => {
            for i in 0..5 {
                let turn = b.rng.range(-22.0, 22.0);
                let (x, z) = (b.rng.range(-0.015, 0.015), b.rng.range(-0.015, 0.015));
                let y = 0.002 + 0.003 * i as f32;
                let region = label(if i % 2 == 0 { "paper" } else { "blueprint" });
                let (w, h) = if i % 2 == 0 { (0.075, 0.1) } else { (0.11, 0.085) };
                b.mat("label").at(t(x, y, z) * ry(turn) * rx(-90.0), |b| {
                    b.decal(Vec3::ZERO, vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), region);
                    b.mat("paper").cube(vec3(0.0, 0.0, -0.0012), vec3(w, h, 0.0009), 0.0);
                });
            }
        }
        "item_gear" => {
            b.mat("steel").at(t(-0.02, 0.012, 0.01) * rx(90.0), |b| gear(b, 0.075, 0.022, 18));
            b.mat("steel_dark").cyl_y([-0.02, 0.0, 0.01], 0.024, 0.034, 16);
            b.mat("iron_raw").at(t(0.055, 0.034, -0.035) * rx(80.0) * rz(9.0), |b| gear(b, 0.05, 0.018, 13));
            b.mat("brass").at(t(-0.035, 0.035, 0.02) * rx(90.0), |b| gear(b, 0.032, 0.012, 11));
        }
        "item_wire" => {
            b.mat("copper");
            for i in 0..7 {
                let r = 0.08 + 0.006 * (i % 3) as f32;
                let tilt = b.rng.range(-0.05, 0.05);
                b.torus(vec3(0.0, 0.009 + 0.0065 * i as f32, 0.0), vec3(tilt, 1.0, tilt), r, 0.0052, 32, 6);
            }
            b.mat("plastic_black");
            for k in 0..3 {
                let a = k as f32 * TAU / 3.0;
                b.torus(vec3(a.cos() * 0.086, 0.028, a.sin() * 0.086), vec3(-a.sin(), 0.0, a.cos()), 0.029, 0.0045, 12, 5);
            }
            b.mat("copper").cable(&[vec3(0.086, 0.045, 0.0), vec3(0.1, 0.055, 0.05), vec3(0.13, 0.02, 0.09), vec3(0.16, 0.006, 0.08)], 0.0052, 6);
        }
        "item_medkit" => medkit(b, 0.11, 0.075, 0.045),
        "loot_crate" => {
            b.scan_fit("wooden_military_crate", &[], 9000, ry(0.0), vec3(0.0, 0.35, 0.0), vec3(0.45, 0.35, 0.35));
        }
        "loot_barrel" => {
            b.scan_fit("Barrel_02", &[], 2600, ry(0.0), vec3(0.0, 0.45, 0.0), vec3(0.32, 0.45, 0.32));
        }
        "loot_locker" => {
            b.scan_fit("utility_box_01", &[], 4400, ry(0.0), vec3(0.0, 0.95, 0.0), vec3(0.4, 0.95, 0.3));
        }
        "loot_medkit" => medkit(b, 0.3, 0.2, 0.15),
        "loot_toolbox" => toolbox(b),
        "loot_safe" => safe(b),
        "corpse_bag" => {
            b.scan_fit("trashbag", &[], 3500, ry(15.0), vec3(0.0, 0.15, 0.0), vec3(0.35, 0.15, 0.3));
        }
        _ => return false,
    }
    true
}

fn ingot(b: &mut B, l: f32) {
    let ring = |x: f32, k: f32| {
        [(-0.032, -0.025), (0.032, -0.025), (0.022, 0.025), (-0.022, 0.025)]
            .iter().rev().map(|(z, y)| vec3(x, *y * k, *z * k)).collect::<Vec<_>>()
    };
    b.loft(&[ring(-l, 0.93), ring(-l + 0.004, 1.0), ring(l - 0.004, 1.0), ring(l, 0.93)], true, true, 25.0);
}

/// Log with pale cut faces.
pub fn log(b: &mut B, a: Vec3, c: Vec3, r: f32, bark: &str) {
    let n = 6;
    let mut path = Vec::new();
    let mut radii = Vec::new();
    for i in 0..=n {
        let j = b.rng.dir() * r * 0.06;
        path.push(a.lerp(c, i as f32 / n as f32) + j);
        radii.push(r * b.rng.range(0.95, 1.05));
    }
    b.mat(bark).vary().tube_r(&path, &radii, 12);
    let d = (c - a).normalize();
    b.mat("wood_fresh").vary();
    b.cyl(path[0] - d * 0.002, path[0] + d * 0.004, r * 0.9, r * 0.9, 12);
    b.cyl(path[n] - d * 0.004, path[n] + d * 0.002, r * 0.9, r * 0.9, 12);
}

fn folded(b: &mut B, w: f32, h: f32, d: f32) {
    // Rounded stack of layers, open at the front
    b.cube(Vec3::ZERO, vec3(w, h, d), h * 0.7);
    for i in 0..3 {
        let y = h * (-0.5 + 0.5 * i as f32);
        b.cube(vec3(0.0, y, d - 0.002), vec3(w * 0.98, h * 0.16, 0.007), 0.002);
    }
}

fn sack(b: &mut B, r: f32, h: f32) {
    let mut rings = Vec::new();
    let profile = [(0.35, 0.0), (0.8, 0.01), (1.0, 0.12), (1.04, 0.35), (0.95, 0.6), (0.62, 0.82), (0.3, 0.92), (0.42, 1.02), (0.55, 1.1)];
    for (k, y) in profile {
        rings.push((0..18).rev().map(|i| {
            let a = i as f32 / 18.0 * TAU;
            let fold = 1.0 + 0.07 * (a * 5.0 + y * 3.0).sin() * (0.4 + y) + b.rng.range(-0.02, 0.02);
            vec3(a.cos() * r * k * fold, y * h, a.sin() * r * k * fold * 0.85)
        }).collect::<Vec<_>>());
    }
    b.mat("burlap").loft(&rings, true, true, 80.0);
    b.mat("rope").wrap(vec3(0.0, h * 0.89, 0.0), vec3(0.0, h * 0.95, 0.0), r * 0.34, 0.005, 3);
    b.cable(&[vec3(r * 0.3, h * 0.92, 0.02), vec3(r * 0.6, h * 0.8, 0.05), vec3(r * 0.75, h * 0.6, 0.09)], 0.005, 6);
}

fn medkit(b: &mut B, w: f32, h: f32, d: f32) {
    b.mat("paint_white").vary();
    b.bx([-w, 0.0, -d], [w, h * 1.18, d], h * 0.12);
    b.vary().bx([-w, h * 1.22, -d], [w, h * 1.9, d], h * 0.12);
    b.mat("rubber").bx([-w * 0.99, h * 1.17, -d * 0.99], [w * 0.99, h * 1.23, d * 0.99], 0.0);
    b.mat("steel_dark");
    for x in [-w * 0.6, w * 0.6] {
        b.bx([x - w * 0.09, h * 1.0, d], [x + w * 0.09, h * 1.45, d + 0.012 * w / 0.3], 0.001);
    }
    b.cable(&[vec3(-w * 0.35, h * 1.88, 0.0), vec3(-w * 0.3, h * 2.02, 0.0), vec3(w * 0.3, h * 2.02, 0.0), vec3(w * 0.35, h * 1.88, 0.0)], w * 0.035, 8);
    let s = h * 0.42;
    b.mat("label").decal(vec3(0.0, h * 0.62, d + 0.001), vec3(s, 0.0, 0.0), vec3(0.0, s, 0.0), label("cross"));
    b.at(t(0.0, h * 1.902, 0.0) * rx(-90.0), |b| {
        b.decal(vec3(-w * 0.62, 0.0, 0.0), vec3(d * 0.45, 0.0, 0.0), vec3(0.0, d * 0.45, 0.0), label("cross"));
    });
}

fn toolbox(b: &mut B) {
    let (w, d) = (0.3, 0.17);
    b.mat("paint_red").vary().bx([-w, 0.0, -d], [w, 0.2, d], 0.008);
    b.at(ry(90.0), |b| {
        b.extrude(&[vec2(-d, 0.205), vec2(d, 0.205), vec2(d, 0.25), vec2(d * 0.45, 0.31), vec2(-d * 0.45, 0.31), vec2(-d, 0.25)], w * 2.0, 0.006);
    });
    b.mat("steel_dark");
    b.bx([-w * 1.002, 0.198, -d * 1.005], [w * 1.002, 0.207, d * 1.005], 0.0);
    for x in [-0.17f32, 0.17] {
        b.bx([x - 0.02, 0.17, d], [x + 0.02, 0.235, d + 0.008], 0.002);
    }
    b.cable(&[vec3(-0.13, 0.305, 0.0), vec3(-0.12, 0.345, 0.0), vec3(0.12, 0.345, 0.0), vec3(0.13, 0.305, 0.0)], 0.009, 8);
    b.mat("label").decal(vec3(0.0, 0.1, d + 0.001), vec3(0.09, 0.0, 0.0), vec3(0.0, 0.0225, 0.0), label("atlas"));
    b.scan("adjustable_wrench", &[], 900, t(0.15, 0.3175, 0.05) * rx(90.0) * rz(70.0));
}

fn safe(b: &mut B) {
    b.mat("paint_grey").vary().bx([-0.35, 0.03, -0.35], [0.35, 0.8, 0.31], 0.012);
    b.vary().bx([-0.3, 0.08, 0.3], [0.3, 0.75, 0.335], 0.01);
    b.mat("steel_dark");
    for (x, z) in [(-0.29, -0.29), (0.29, -0.29), (-0.29, 0.25), (0.29, 0.25)] {
        b.cyl_y([x, 0.0, z], 0.035, 0.035, 12);
    }
    for y in [0.18, 0.65] {
        b.cyl_y([-0.315, y - 0.05, 0.33], 0.014, 0.1, 10);
    }
    let c = vec3(0.1, 0.46, 0.335);
    b.mat("steel").cyl(c, c + Vec3::Z * 0.012, 0.062, 0.058, 28);
    b.mat("plastic_black").cyl(c + Vec3::Z * 0.01, c + Vec3::Z * 0.034, 0.04, 0.034, 24);
    b.mat("steel_bright");
    for i in 0..24 {
        let a = i as f32 * TAU / 24.0;
        b.cube(c + vec3(a.cos() * 0.05, a.sin() * 0.05, 0.0125), vec3(0.0012, 0.0012, 0.001), 0.0);
    }
    let h = vec3(-0.12, 0.46, 0.335);
    b.mat("steel").cyl(h, h + Vec3::Z * 0.03, 0.018, 0.016, 14);
    for k in 0..3 {
        let a = k as f32 * TAU / 3.0 + 0.5;
        let d = vec3(a.cos(), a.sin(), 0.0);
        b.cyl(h + Vec3::Z * 0.025, h + Vec3::Z * 0.028 + d * 0.075, 0.007, 0.006, 8);
        b.sphere(h + Vec3::Z * 0.028 + d * 0.078, Vec3::splat(0.011), 10);
    }
    b.mat("label").decal(vec3(0.0, 0.66, 0.3355), vec3(0.09, 0.0, 0.0), vec3(0.0, 0.0225, 0.0), label("atlas"));
}
