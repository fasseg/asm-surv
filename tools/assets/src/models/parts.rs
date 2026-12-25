//! Crafted parts that used to share a circuit board, a coil of wire or a battery.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Vec2, Vec3, vec2, vec3};

use super::finds::{around, ingots, lying};
use super::supplies::put;
use super::weapons::gear;
use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, t};
use crate::texgen::label;

pub fn build(b: &mut B, name: &str) -> bool {
    match name.strip_prefix("item_").unwrap_or("") {
        "chip" => chip(b),
        "processor" => processor(b),
        "laser_diode" => laser_diode(b),
        "control_matrix" => control_matrix(b),
        "energy_receiver" => energy_receiver(b),
        "data_drive" if made(name) => put(b, name, 3600, ry(58.0) * rx(-31.8) * rz(5.7), [-0.085, 0.0, -0.095], [0.085, 0.05, 0.095]),
        "data_drive" => data_drive(b),
        "drone_brain" => drone_brain(b),
        "scrap_boards" => scrap_boards(b),
        "condenser" => condenser(b),
        "heating_element" => heating_element(b),
        "magnet_coil" => magnet_coil(b),
        "superconductor" => superconductor(b),
        "coil_barrel" => coil_barrel(b),
        "capacitor" => capacitor(b),
        "plasma_core" => plasma_core(b),
        "fusion_core" => fusion_core(b),
        "cell_dense" => cell_dense(b),
        "cell_fusion" => cell_fusion(b),
        "carbon_fiber" if made(name) => put(b, name, 2200, ry(-80.0), [-0.115, 0.0, -0.095], [0.115, 0.08, 0.115]),
        "carbon_fiber" => carbon_fiber(b),
        "nanoweave" => nanoweave(b),
        "intake_lining" if made(name) => put(b, name, 4800, ry(20.0) * rx(-8.0) * ry(180.0), [-0.1, 0.0, -0.08], [0.1, 0.2, 0.08]),
        "intake_lining" => intake_lining(b),
        "insulation" => insulation(b),
        "wrapped_grip" if made("item_wrapped_grip") => put(b, "item_wrapped_grip", 2200, ry(-32.0), [-0.06, 0.0, -0.11], [0.06, 0.05, 0.08]),
        "wrapped_grip" => wrapped_grip(b),
        "plate_steel" => plates(b, "steel", 2, true),
        "plate_titanium" => plates(b, "titanium", 3, false),
        "plate_composite" => plate_composite(b),
        "rail_slug" => rail_slug(b),
        "ingot_super" | "ingot_steel" | "ingot_titanium" | "ingot_aluminium" if made(name) => {
            b.scan_fit(name, &[], 2500, ry(0.0), vec3(0.0, 0.044, 0.0), vec3(0.072, 0.044, 0.097));
        }
        "ingot_super" => ingot_super(b),
        "ingot_steel" => ingot_steel(b),
        "ingot_titanium" => ingot_titanium(b),
        "ingot_aluminium" => ingot_aluminium(b),
        "barrel_heavy" => barrel_heavy(b),
        "barrel_focus" => barrel_focus(b),
        "receiver_crude" if made("item_receiver_crude") => put(b, "item_receiver_crude", 2200, ry(0.0), [-0.12, 0.0, -0.12], [0.12, 0.08, 0.12]),
        "receiver_crude" => receiver_crude(b),
        "receiver_auto" if made(name) => put(b, name, 2500, ry(24.0), [-0.13, 0.0, -0.07], [0.13, 0.11, 0.07]),
        "receiver_auto" => receiver_auto(b),
        "engine" if made("item_engine") => put(b, "item_engine", 2500, ry(0.0), [-0.1, 0.0, -0.1], [0.1, 0.17, 0.1]),
        "engine" => engine(b),
        "servo" if made("item_servo") => put(b, "item_servo", 2000, ry(-60.0), [-0.08, 0.0, -0.08], [0.08, 0.086, 0.08]),
        "servo" => servo(b),
        "haft_steel" if made("item_haft_steel") => put(b, "item_haft_steel", 1800, ry(118.0), [-0.11, 0.0, -0.15], [0.11, 0.045, 0.21]),
        "haft_steel" => haft(b, "steel", "leather_dark"),
        "haft_composite" if made(name) => put(b, name, 1800, ry(28.0), [-0.11, 0.0, -0.15], [0.11, 0.045, 0.21]),
        "haft_composite" => haft(b, "composite_dark", "plastic_red"),
        "pipe_barrel" if made("item_pipe_barrel") => b.scan_fit("item_pipe_barrel", &[], 2200, ry(14.0) * rx(90.0), vec3(0.0, 0.03, 0.0), vec3(0.066, 0.03, 0.19)).drop(),
        "pipe_barrel" => pipe_barrel(b),
        "spear_head" if made("item_spear_head") => put(b, "item_spear_head", 1800, ry(-65.0), [-0.12, 0.0, -0.1], [0.12, 0.05, 0.1]),
        "spear_head" => spear_head(b),
        "regulator" if made("item_regulator") => put(b, "item_regulator", 2500, ry(0.0), [-0.11, 0.0, -0.08], [0.11, 0.17, 0.08]),
        "regulator" => regulator(b),
        "magazine" if made(name) => put(b, name, 2200, ry(24.0) * rx(-82.0), [-0.12, 0.0, -0.14], [0.12, 0.07, 0.14]),
        "magazine" => magazine(b),
        "filter_membrane" => filter_membrane(b),
        "lithium" if made(name) => put(b, name, 2500, ry(-25.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "lithium" => super::supplies::open_sack(b, "linen", "salt_white", Some("crystal_pink")),
        "deuterium" => deuterium(b),
        "lab_notes" => lab_notes(b),
        "barbs" if made("item_barbs") => put(b, "item_barbs", 2500, ry(20.0) * rx(-90.0), [-0.07, 0.0, -0.11], [0.07, 0.075, 0.08]),
        "barbs" => barbs(b),
        _ => return false,
    }
    true
}

fn ring(count: usize, r: f32) -> impl Iterator<Item = (f32, Vec2)> {
    (0..count).map(move |i| i as f32 / count as f32 * TAU).map(move |a| (a, Vec2::from_angle(a) * r))
}

/// Pins along two or four sides of a flat package.
fn pins(b: &mut B, half: Vec2, each: usize, four: bool) {
    b.mat("steel_bright");
    for side in 0..if four { 4 } else { 2 } {
        let (along, out) = if side % 2 == 0 { (half.x, half.y) } else { (half.y, half.x) };
        b.at(ry(if four { 90.0 } else { 180.0 } * side as f32), |b| {
            for i in 0..each {
                let x = ((i as f32 + 0.5) / each as f32 * 2.0 - 1.0) * along * 0.9;
                b.cube(vec3(x, 0.006, out + 0.003), vec3(along * 0.36 / each as f32, 0.0012, 0.004), 0.0);
                b.cube(vec3(x, 0.003, out + 0.0065), vec3(along * 0.36 / each as f32, 0.003, 0.0012), 0.0);
            }
        });
    }
}

fn chip(b: &mut B) {
    // Three black packages, one leans on the others
    for (x, y, z, turn, tilt, w, d) in [(-0.025f32, 0.0f32, 0.0f32, 12.0f32, 0.0f32, 0.05f32, 0.018f32), (0.03, 0.0, 0.035, -20.0, 0.0, 0.042, 0.018), (0.02, 0.012, -0.012, 70.0, 11.0, 0.046, 0.018)] {
        b.at(t(x, y, z) * ry(turn) * rz(tilt), |b| {
            pins(b, vec2(w, d), 9, false);
            b.mat("plastic_black").cube(vec3(0.0, 0.0085, 0.0), vec3(w, 0.005, d), 0.0015);
            b.mat("paint_white").cube(vec3(0.006, 0.0137, -0.003), vec3(w * 0.5, 0.0002, 0.0016), 0.0);
            b.cube(vec3(-0.002, 0.0137, 0.004), vec3(w * 0.34, 0.0002, 0.0012), 0.0);
            b.cyl_y([-w * 0.84, 0.0134, 0.0], 0.0025, 0.0004, 10);
        });
    }
}

fn processor(b: &mut B) {
    b.at(ry(18.0), |b| {
        b.mat("gold");
        for i in 0..14 {
            for k in 0..14 {
                b.cube(vec3((i as f32 - 6.5) * 0.0085, 0.002, (k as f32 - 6.5) * 0.0085), vec3(0.0013, 0.002, 0.0013), 0.0);
            }
        }
        b.mat("paint_green").cube(vec3(0.0, 0.0058, 0.0), vec3(0.066, 0.0022, 0.066), 0.0006);
        b.mat("gold");
        for (_, d) in ring(4, 0.081).map(|(a, _)| (a, Vec2::from_angle(a + PI / 4.0) * 0.081)) {
            b.cube(vec3(d.x, 0.0083, d.y), vec3(0.0045, 0.0004, 0.0045), 0.0);
        }
        // Metal lid with a step
        b.mat("aluminium").cube(vec3(0.0, 0.0095, 0.0), vec3(0.05, 0.002, 0.05), 0.0012);
        b.cube(vec3(0.0, 0.0125, 0.0), vec3(0.042, 0.0025, 0.042), 0.0018);
        b.mat("steel_dark").cube(vec3(-0.004, 0.0151, -0.016), vec3(0.026, 0.0002, 0.0028), 0.0);
        b.cube(vec3(-0.012, 0.0151, -0.006), vec3(0.018, 0.0002, 0.0018), 0.0);
        b.cube(vec3(-0.008, 0.0151, 0.002), vec3(0.022, 0.0002, 0.0018), 0.0);
        b.mat("copper");
        for i in 0..7 {
            b.cube(vec3(0.058, 0.0085, -0.03 + 0.01 * i as f32), vec3(0.0022, 0.0009, 0.0034), 0.0);
        }
    });
}

fn laser_diode(b: &mut B) {
    // Gold can on a finned block, its light at the front
    b.at(ry(32.0), |b| {
        b.mat("aluminium");
        for i in 0..7 {
            b.cube(vec3(0.0, 0.036, -0.036 + 0.009 * i as f32), vec3(0.034, 0.036, 0.0022), 0.0006);
        }
        b.cube(vec3(0.0, 0.036, -0.009), vec3(0.024, 0.026, 0.03), 0.002);
        b.at(t(0.0, 0.036, 0.02) * rx(90.0), |b| {
            b.mat("gold").lathe(&[(0.0, 0.0), (0.028, 0.0), (0.0295, 0.0015), (0.0295, 0.006), (0.0285, 0.0075), (0.0205, 0.0075), (0.0205, 0.024), (0.019, 0.026), (0.0115, 0.026), (0.0105, 0.024)], 34, TAU);
            b.mat("glow_red").cyl_y([0.0, 0.02, 0.0], 0.0108, 0.0042, 24);
        });
        b.mat("copper");
        for x in [-0.011f32, 0.0, 0.011] {
            b.cable(&[vec3(x, 0.036, -0.036), vec3(x, 0.036, -0.062), vec3(x * 1.7, 0.02, -0.075), vec3(x * 2.4, 0.0025, -0.09)], 0.0019, 8);
        }
    });
}

fn control_matrix(b: &mut B) {
    // Rack of cards in a frame, lit from inside
    b.at(ry(28.0), |b| {
        b.mat("composite_white").bx([-0.085, 0.0, -0.06], [0.085, 0.012, 0.06], 0.003);
        b.bx([-0.085, 0.118, -0.06], [0.085, 0.13, 0.06], 0.003);
        b.mat("steel");
        for (x, z) in [(-0.077, -0.052), (0.077, -0.052), (-0.077, 0.052), (0.077, 0.052)] {
            b.cyl_y([x, 0.01, z], 0.005, 0.11, 12);
        }
        for i in 0..6 {
            let x = -0.055 + 0.022 * i as f32;
            b.mat("paint_green").bx([x - 0.0012, 0.012, -0.05], [x + 0.0012, 0.112, 0.05], 0.0);
            b.mat(if i % 2 == 0 { "glow_cyan" } else { "glow_blue" }).bx([x - 0.002, 0.02, 0.05], [x + 0.002, 0.104, 0.0535], 0.0008);
            b.mat("plastic_black");
            for k in 0..3 {
                b.cube(vec3(x + 0.0034, 0.033 + 0.028 * k as f32, 0.02), vec3(0.0022, 0.009, 0.014), 0.0006);
            }
        }
        b.mat("label").at(t(0.0, 0.1303, 0.0) * rx(-90.0), |b| {
            b.decal(Vec3::ZERO, vec3(0.06, 0.0, 0.0), vec3(0.0, 0.015, 0.0), label("atlas"));
        });
    });
}

fn energy_receiver(b: &mut B) {
    // Dish with a rod in its focus on a socket for a cell
    b.at(ry(20.0), |b| {
        b.mat("composite_dark").vary().bx([-0.05, 0.0, -0.04], [0.05, 0.034, 0.04], 0.005);
        b.mat("copper");
        for x in [-0.03f32, 0.03] {
            b.cyl(vec3(x, 0.016, 0.038), vec3(x, 0.016, 0.052), 0.0065, 0.0055, 16);
        }
        b.mat("steel_dark").cyl_y([0.0, 0.032, 0.0], 0.013, 0.026, 18);
        b.at(t(0.0, 0.07, 0.004) * rx(38.0), |b| {
            b.mat("steel_bright").lathe(&[(0.0, -0.018), (0.014, -0.018), (0.034, -0.011), (0.054, 0.004), (0.064, 0.018), (0.066, 0.0195), (0.063, 0.02), (0.052, 0.007), (0.033, -0.0075), (0.013, -0.0145), (0.0, -0.0145)], 40, TAU);
            b.mat("copper").torus(vec3(0.0, 0.019, 0.0), Vec3::Y, 0.0645, 0.0026, 40, 8);
            b.mat("steel");
            for (_, d) in ring(3, 0.05) {
                b.cyl(vec3(d.x, 0.004, d.y), vec3(d.x * 0.12, 0.045, d.y * 0.12), 0.0014, 0.0014, 8);
            }
            b.mat("glow_purple").sphere(vec3(0.0, 0.047, 0.0), Vec3::splat(0.009), 18);
        });
    });
}

fn data_drive(b: &mut B) {
    b.at(t(0.0, 0.0, 0.0) * ry(26.0), |b| {
        b.mat("steel").vary().bx([-0.052, 0.0, -0.075], [0.052, 0.018, 0.075], 0.0025);
        b.mat("steel_bright").at(t(0.0, 0.018, -0.02), |b| {
            b.lathe(&[(0.0445, 0.0), (0.0445, 0.0012), (0.0425, 0.0018), (0.0, 0.0018)], 44, TAU);
        });
        b.mat("steel_dark").cyl_y([0.0, 0.0185, -0.02], 0.011, 0.003, 20);
        for (x, z) in [(-0.045, -0.068), (0.045, -0.068), (-0.045, 0.068), (0.045, 0.068), (-0.045, 0.02), (0.045, 0.02)] {
            b.cyl_y([x, 0.0175, z], 0.0032, 0.0016, 10);
        }
        b.mat("label").at(t(0.0, 0.0184, 0.047) * rx(-90.0), |b| {
            b.decal(Vec3::ZERO, vec3(0.036, 0.0, 0.0), vec3(0.0, 0.018, 0.0), label("number"));
        });
        b.mat("plastic_black").bx([-0.034, 0.003, 0.0745], [0.034, 0.012, 0.078], 0.0005);
        b.mat("gold");
        for i in 0..13 {
            b.cube(vec3(-0.03 + 0.005 * i as f32, 0.0085, 0.0785), vec3(0.0013, 0.0022, 0.001), 0.0);
        }
    });
}

fn drone_brain(b: &mut B) {
    // Core in a broken half shell, wires torn off
    b.mat("paint_grey").vary().at(t(0.0, 0.052, 0.0), |b| {
        b.lathe(&[(0.0, -0.052), (0.026, -0.05), (0.043, -0.036), (0.055, -0.012), (0.057, 0.004), (0.054, 0.004), (0.051, -0.012), (0.04, -0.033), (0.024, -0.045), (0.0, -0.046)], 36, TAU);
        b.mat("steel_dark").torus(vec3(0.0, 0.003, 0.0), Vec3::Y, 0.0555, 0.0034, 36, 8);
        b.mat("composite_dark").sphere(vec3(0.0, 0.008, 0.0), Vec3::splat(0.041), 32);
        b.mat("glow_red").sphere(vec3(0.0, 0.022, 0.025), Vec3::splat(0.0155), 22);
        b.mat("steel").torus(vec3(0.0, 0.0225, 0.0265), vec3(0.0, 0.66, 0.75), 0.0165, 0.0026, 26, 8);
        for (a, d) in ring(6, 0.036) {
            b.mat("steel").at(t(d.x, 0.029, d.y) * ry(-a.to_degrees()), |b| {
                b.cube(Vec3::ZERO, vec3(0.004, 0.009, 0.006), 0.001);
            });
        }
    });
    for (i, m) in ["plastic_red", "plastic_blue", "plastic_yellow", "plastic_black", "copper"].into_iter().enumerate() {
        let d = Vec2::from_angle(2.6 + 0.55 * i as f32);
        let l = 0.09 + 0.013 * (i % 3) as f32;
        b.mat(m).cable(&[vec3(d.x * 0.035, 0.075, d.y * 0.035), vec3(d.x * 0.06, 0.088, d.y * 0.06), vec3(d.x * 0.085, 0.045, d.y * 0.085), vec3(d.x * l, 0.003, d.y * l + 0.01)], 0.0024, 7);
    }
}

fn scrap_boards(b: &mut B) {
    // Broken boards in a heap, parts still on them
    for (i, (x, y, z, turn, tilt)) in [(0.0f32, 0.004f32, 0.0f32, 15.0f32, 0.0f32), (0.03, 0.019, 0.025, -48.0, 9.0), (-0.035, 0.02, 0.022, 80.0, -11.0), (0.0, 0.036, -0.012, 130.0, 6.0)].into_iter().enumerate() {
        b.at(t(x, y, z) * ry(turn) * rz(tilt), |b| {
            let k = 1.0 - 0.1 * i as f32;
            let poly = [vec2(-0.075, -0.045), vec2(0.03, -0.047), vec2(0.045, -0.02), vec2(0.072, -0.012), vec2(0.06, 0.04), vec2(0.01, 0.034), vec2(-0.02, 0.05), vec2(-0.07, 0.042)].map(|p| p * k);
            b.mat(["paint_green", "plastic_blue", "paint_green", "plastic_red"][i]).vary().at(rx(-90.0), |b| {
                b.extrude(&poly, 0.0026, 0.0);
            });
            for _ in 0..5 {
                let (x, z) = (b.rng.range(-0.05, 0.03) * k, b.rng.range(-0.03, 0.026) * k);
                let (w, d) = (b.rng.range(0.005, 0.014), b.rng.range(0.004, 0.009));
                b.mat("plastic_black").cube(vec3(x, 0.0035, z), vec3(w, 0.0025, d), 0.0005);
            }
            for _ in 0..3 {
                let (x, z) = (b.rng.range(-0.05, 0.04) * k, b.rng.range(-0.03, 0.026) * k);
                b.mat("aluminium").cyl_y([x, 0.001, z], 0.0046, 0.0125, 12);
            }
            b.mat("copper").cable(&[vec3(0.055 * k, 0.002, 0.0), vec3(0.075 * k, 0.014, 0.006), vec3(0.095 * k, 0.006, 0.018)], 0.0014, 6);
        });
    }
}

/// Wire wound from `y0` to `y1` around y.
fn winding(b: &mut B, r: f32, y0: f32, y1: f32, turns: f32, wire: f32) {
    let steps = (turns * 20.0) as i32;
    let path: Vec<Vec3> = (0..=steps)
        .map(|i| i as f32 / steps as f32)
        .map(|f| ((f * turns * TAU).sin_cos(), y0 + (y1 - y0) * f))
        .map(|((s, c), y)| vec3(c * r, y, s * r))
        .collect();
    b.tube(&path, wire, 7);
}

fn condenser(b: &mut B) {
    // Copper pipe going back and forth through a block of fins
    b.at(ry(24.0), |b| {
        b.mat("aluminium").vary();
        for i in 0..22 {
            b.cube(vec3(-0.084 + 0.008 * i as f32, 0.075, 0.0), vec3(0.0009, 0.066, 0.024), 0.0);
        }
        b.mat("copper");
        let mut path = vec![vec3(-0.125, 0.025, 0.0)];
        for i in 0..5 {
            let (y, s) = (0.025 + 0.025 * i as f32, if i % 2 == 0 { 1.0 } else { -1.0 });
            path.extend([vec3(-0.092 * s, y, 0.0), vec3(0.0, y, 0.0), vec3(0.092 * s, y, 0.0), vec3(0.105 * s, y + 0.0125, 0.0)]);
        }
        path.pop();
        path.push(vec3(0.128, 0.125, 0.0));
        b.cable(&path, 0.0066, 10);
        b.mat("steel").bx([-0.097, 0.0, -0.028], [-0.091, 0.148, 0.028], 0.001);
        b.bx([0.091, 0.0, -0.028], [0.097, 0.148, 0.028], 0.001);
        b.mat("brass").cyl(vec3(-0.124, 0.025, 0.0), vec3(-0.14, 0.025, 0.0), 0.0098, 0.0098, 6);
        b.cyl(vec3(0.127, 0.125, 0.0), vec3(0.143, 0.125, 0.0), 0.0098, 0.0098, 6);
    });
}

fn heating_element(b: &mut B) {
    // Flat glowing spiral on a white base
    b.mat("ceramic").vary().lathe(&[(0.0, 0.0), (0.082, 0.0), (0.088, 0.004), (0.088, 0.016), (0.084, 0.02), (0.079, 0.02), (0.077, 0.013), (0.0, 0.013)], 44, TAU);
    let path: Vec<Vec3> = (0..=150)
        .map(|i| i as f32 / 150.0)
        .map(|f| (Vec2::from_angle(f * TAU * 4.0) * (0.013 + 0.056 * f)).extend(0.0))
        .map(|p| vec3(p.x, 0.0195, p.y))
        .collect();
    b.mat("ember").tube(&path, 0.0044, 8);
    b.mat("steel_dark");
    for (_, d) in ring(3, 0.04).map(|(a, d)| (a + 0.5, d)) {
        b.cyl(vec3(0.0, 0.0245, 0.0), vec3(d.x * 1.95, 0.0225, d.y * 1.95), 0.0016, 0.0016, 6);
    }
    for z in [-0.012f32, 0.012] {
        b.mat("steel_bright").bx([0.08, 0.005, z - 0.004], [0.112, 0.0085, z + 0.004], 0.0005);
    }
}

fn magnet_coil(b: &mut B) {
    // Bobbin, wound tight and even
    b.at(t(0.0, 0.046, 0.0) * ry(38.0) * rz(90.0), |b| {
        b.mat("plastic_black").vary();
        for y in [-0.04f32, 0.036] {
            b.at(t(0.0, y, 0.0), |b| {
                b.lathe(&[(0.016, 0.0), (0.045, 0.0), (0.046, 0.001), (0.046, 0.003), (0.045, 0.004), (0.016, 0.004)], 40, TAU);
            });
        }
        b.mat("steel_dark").pipe(vec3(0.0, -0.043, 0.0), vec3(0.0, 0.043, 0.0), 0.0165, 0.004, 28);
        b.mat("copper");
        b.cyl_y([0.0, -0.036, 0.0], 0.0365, 0.072, 36);
        winding(b, 0.0372, -0.034, 0.034, 17.0, 0.0021);
        b.mat("decal_yellow").lathe(&[(0.0394, -0.009), (0.0398, -0.0088), (0.0398, 0.0088), (0.0394, 0.009)], 40, TAU);
    });
    b.mat("copper").cable(&[vec3(0.03, 0.055, 0.035), vec3(0.055, 0.05, 0.055), vec3(0.08, 0.012, 0.06), vec3(0.105, 0.003, 0.05)], 0.0021, 7);
}

fn superconductor(b: &mut B) {
    // Black ribbon on a reel, frost white, cold blue light in the hub
    b.at(t(0.0, 0.07, 0.0) * ry(30.0) * rx(90.0), |b| {
        b.mat("composite_white").vary();
        for y in [-0.022f32, 0.018] {
            b.at(t(0.0, y, 0.0), |b| {
                b.lathe(&[(0.024, 0.0), (0.068, 0.0), (0.07, 0.0015), (0.07, 0.003), (0.068, 0.0045), (0.024, 0.0045)], 48, TAU);
            });
        }
        b.mat("glow_blue").cyl_y([0.0, -0.023, 0.0], 0.0235, 0.046, 32);
        b.mat("ceramic").cyl_y([0.0, -0.018, 0.0], 0.055, 0.036, 44);
        b.mat("plastic_black");
        for i in 0..4 {
            b.torus(vec3(0.0, -0.0125 + 0.0083 * i as f32, 0.0), Vec3::Y, 0.0545, 0.0036, 44, 8);
        }
    });
    b.mat("plastic_black").at(ry(30.0), |b| {
        b.cable(&[vec3(0.0, 0.0155, 0.0), vec3(0.045, 0.013, 0.0), vec3(0.08, 0.0036, 0.004), vec3(0.12, 0.0036, 0.018)], 0.0036, 8);
    });
}

fn coil_barrel(b: &mut B) {
    // Six coils along a tube
    b.at(t(0.0, 0.032, 0.0) * ry(20.0) * rx(90.0), |b| {
        b.mat("composite_dark").vary().pipe(vec3(0.0, -0.17, 0.0), vec3(0.0, 0.17, 0.0), 0.0135, 0.004, 24);
        for i in 0..6 {
            let y = -0.135 + 0.054 * i as f32;
            b.mat("steel_dark");
            for s in [-1.0f32, 1.0] {
                b.cyl_y([0.0, y + s * 0.0185 - 0.0016, 0.0], 0.029, 0.0032, 28);
            }
            b.mat("copper").cyl_y([0.0, y - 0.017, 0.0], 0.0235, 0.034, 28);
            winding(b, 0.0238, y - 0.0155, y + 0.0155, 7.0, 0.0022);
        }
        b.mat("glow_cyan");
        for i in 0..5 {
            b.cyl_y([0.0, -0.1115 + 0.054 * i as f32, 0.0], 0.0145, 0.007, 20);
        }
    });
}

fn capacitor(b: &mut B) {
    // Three cans, two leads each
    for (x, z, r, h, m) in [(-0.034f32, 0.0f32, 0.03f32, 0.105f32, "plastic_blue"), (0.03, -0.012, 0.024, 0.082, "plastic_black"), (0.012, 0.042, 0.017, 0.055, "plastic_blue")] {
        b.at(t(x, 0.0, z), |b| {
            b.mat(m).lathe(&[(0.0, 0.012), (r * 0.94, 0.012), (r, 0.015), (r, 0.022), (r * 0.94, 0.025), (r, 0.028), (r, h - 0.003), (r * 0.9, h), (r * 0.85, h - 0.001)], 32, TAU);
            b.mat("aluminium").cyl_y([0.0, h - 0.003, 0.0], r * 0.86, 0.0022, 30);
            b.mat("steel_dark").cube(vec3(0.0, h - 0.0005, 0.0), vec3(r * 0.6, 0.0003, 0.0008), 0.0);
            b.cube(vec3(0.0, h - 0.0005, 0.0), vec3(0.0008, 0.0003, r * 0.6), 0.0);
            b.mat("steel_bright");
            for s in [-1.0f32, 1.0] {
                b.cyl_y([s * r * 0.4, 0.0, 0.0], 0.0015, 0.013, 7);
            }
            b.mat("paint_white").at(ry(30.0), |b| {
                b.cube(vec3(0.0, h * 0.55, r + 0.0001), vec3(r * 0.22, h * 0.32, 0.0005), 0.0);
            });
        });
    }
}

fn plasma_core(b: &mut B) {
    // Bright ball held between two poles
    for (y, s) in [(0.0f32, 1.0f32), (0.15, -1.0)] {
        b.mat("steel_dark").vary().at(t(0.0, y, 0.0) * if s > 0.0 { Affine3A::IDENTITY } else { rx(180.0) }, |b| {
            b.lathe(&[(0.0, 0.0), (0.046, 0.0), (0.05, 0.004), (0.05, 0.016), (0.042, 0.022), (0.03, 0.026), (0.012, 0.03), (0.005, 0.044), (0.0, 0.046)], 36, TAU);
        });
    }
    b.mat("glow_purple").sphere(vec3(0.0, 0.075, 0.0), Vec3::splat(0.0285), 28);
    for i in 0..7 {
        let (d, y) = (Vec2::from_angle(i as f32 * 2.4), 0.05 + 0.0085 * i as f32);
        b.cable(&[vec3(0.0, 0.075, 0.0), vec3(d.x * 0.03, (y + 0.075) * 0.5 + 0.004, d.y * 0.03), vec3(d.x * 0.047, y, d.y * 0.047)], 0.0014, 5);
    }
    b.mat("copper");
    for (_, d) in ring(3, 0.0485) {
        b.cyl_y([d.x, 0.012, d.y], 0.0038, 0.126, 12);
    }
}

fn fusion_core(b: &mut B) {
    // Ring of magnets around a glowing torus on a stand
    b.mat("steel_dark").vary().lathe(&[(0.0, 0.0), (0.06, 0.0), (0.066, 0.005), (0.066, 0.014), (0.03, 0.022), (0.022, 0.04), (0.0, 0.04)], 40, TAU);
    b.at(t(0.0, 0.062, 0.0) * rx(14.0), |b| {
        b.mat("glow_orange").torus(Vec3::ZERO, Vec3::Y, 0.07, 0.0145, 48, 16);
        for (a, d) in ring(10, 0.07) {
            b.at(t(d.x, 0.0, d.y) * ry(-a.to_degrees()), |b| {
                b.mat("composite_white").torus(Vec3::ZERO, Vec3::Z, 0.0205, 0.0058, 18, 8);
                b.mat("copper").cube(vec3(0.0255, 0.0, 0.0), vec3(0.004, 0.0075, 0.0072), 0.001);
            });
        }
        b.mat("steel").lathe(&[(0.0, -0.022), (0.026, -0.022), (0.034, -0.014), (0.034, 0.014), (0.026, 0.022), (0.0, 0.022)], 32, TAU);
        b.mat("label").at(t(0.0, 0.0223, 0.0) * rx(-90.0), |b| {
            b.decal(Vec3::ZERO, vec3(0.017, 0.0, 0.0), vec3(0.0, 0.017, 0.0), label("radiation"));
        });
    });
}

fn cell_dense(b: &mut B) {
    // Flat pack with a handle, five bars of charge
    b.at(ry(22.0), |b| {
        b.mat("composite_dark").vary().bx([-0.062, 0.0, -0.027], [0.062, 0.115, 0.027], 0.006);
        b.mat("paint_yellow").bx([-0.0625, 0.084, -0.0275], [0.0625, 0.1, 0.0275], 0.006);
        b.mat("glow_green");
        for i in 0..5 {
            b.cube(vec3(-0.04 + 0.02 * i as f32, 0.047, 0.0272), vec3(0.0068, 0.023, 0.0012), 0.0005);
        }
        b.mat("copper");
        for x in [-0.036f32, 0.036] {
            b.bx([x - 0.012, 0.113, -0.01], [x + 0.012, 0.123, 0.01], 0.0015);
        }
        b.mat("plastic_black").cable(&[vec3(-0.02, 0.112, 0.0), vec3(-0.017, 0.138, 0.0), vec3(0.017, 0.138, 0.0), vec3(0.02, 0.112, 0.0)], 0.0045, 9);
    });
}

fn cell_fusion(b: &mut B) {
    // A thumb-sized one in its cradle
    b.mat("composite_white").vary().bx([-0.042, 0.0, -0.021], [0.042, 0.012, 0.021], 0.004);
    for x in [-0.03f32, 0.03] {
        b.bx([x - 0.0045, 0.01, -0.0155], [x + 0.0045, 0.024, 0.0155], 0.003);
    }
    b.at(t(0.0, 0.032, 0.0) * rz(90.0), |b| {
        b.mat("titanium").lathe(&[(0.0, -0.052), (0.0095, -0.052), (0.0165, -0.046), (0.0165, -0.022), (0.0135, -0.019)], 28, TAU);
        b.mat("glow_orange").cyl_y([0.0, -0.0195, 0.0], 0.0128, 0.039, 24);
        b.mat("titanium").lathe(&[(0.0135, 0.019), (0.0165, 0.022), (0.0165, 0.046), (0.0095, 0.052), (0.0, 0.052)], 28, TAU);
        for y in [-0.0065f32, 0.0065] {
            b.torus(vec3(0.0, y, 0.0), Vec3::Y, 0.0135, 0.0019, 26, 7);
        }
    });
}

fn bolt_of(b: &mut B, mat: &str, r: f32, half: f32) {
    // Cloth on a roll, its end lying in front
    b.at(t(0.0, r, 0.0) * ry(16.0) * rz(90.0), |b| {
        b.mat(mat).vary().lathe(&[(0.012, -half), (r - 0.002, -half), (r, -half + 0.002), (r, half - 0.002), (r - 0.002, half), (0.012, half)], 36, TAU);
        b.mat("paper").pipe(vec3(0.0, -half - 0.01, 0.0), vec3(0.0, half + 0.01, 0.0), 0.013, 0.003, 18);
    });
    b.mat(mat).at(ry(16.0), |b| {
        let at = move |lift: f32| move |u: f32, v: f32| vec3((v - 0.5) * 2.0 * half * 0.995, 0.0014 + 0.0025 * (u * 8.0).sin().abs() * u + lift, 0.004 + u * r * 2.3);
        b.sheet(12, 4, vec2(r * 2.3, half * 2.0), at(0.0012));
    });
}

fn carbon_fiber(b: &mut B) {
    bolt_of(b, "composite_dark", 0.04, 0.1);
    b.mat("plastic_red").at(t(0.0, 0.04, 0.0) * ry(16.0) * rz(90.0), |b| {
        for y in [-0.05f32, 0.05] {
            b.cyl_y([0.0, y - 0.005, 0.0], 0.0405, 0.01, 36);
        }
    });
}

fn nanoweave(b: &mut B) {
    // Smooth dark cloth, folded once, light running along its threads
    b.at(ry(20.0), |b| {
        for (y, w) in [(0.0f32, 0.1f32), (0.018, 0.096), (0.036, 0.098)] {
            b.mat("neoprene").vary().cube(vec3(0.0, y + 0.0095, 0.0), vec3(w, 0.0088, 0.068), 0.0075);
        }
        b.mat("glow_cyan");
        for i in 0..7 {
            let x = -0.075 + 0.025 * i as f32;
            b.cube(vec3(x, 0.0546, 0.0), vec3(0.0011, 0.0005, 0.06), 0.0);
            b.cube(vec3(x, 0.027, 0.0682), vec3(0.0011, 0.024, 0.0004), 0.0);
        }
    });
}

fn intake_lining(b: &mut B) {
    // Mesh in a round frame with clamps
    b.at(t(0.0, 0.1, 0.0) * ry(24.0) * rx(76.0), |b| {
        b.mat("paint_yellow").vary().torus(Vec3::ZERO, Vec3::Y, 0.092, 0.0085, 52, 10);
        b.mat("linen").vary().lathe(&[(0.0, 0.012), (0.04, 0.009), (0.09, 0.0), (0.09, -0.002), (0.04, 0.006), (0.0, 0.009)], 44, TAU);
        b.mat("steel");
        for i in -5i32..=5 {
            let x = i as f32 * 0.0155;
            let l = (0.09f32 * 0.09 - x * x).max(0.0).sqrt();
            b.cyl(vec3(x, 0.0135, -l), vec3(x, 0.0135, l), 0.0011, 0.0011, 6);
            b.cyl(vec3(-l, 0.0135, x), vec3(l, 0.0135, x), 0.0011, 0.0011, 6);
        }
        b.mat("steel_dark");
        for (a, d) in ring(4, 0.099).map(|(a, _)| (a + 0.6, Vec2::from_angle(a + 0.6) * 0.099)) {
            b.at(t(d.x, 0.0, d.y) * ry(-a.to_degrees()), |b| {
                b.cube(Vec3::ZERO, vec3(0.0075, 0.012, 0.012), 0.002);
            });
        }
    });
}

fn insulation(b: &mut B) {
    // Yellow wool rolled up in foil
    b.at(t(0.0, 0.062, 0.0) * ry(-34.0) * rz(90.0), |b| {
        let turns = 2.6f32;
        for (mat, r, thick) in [("fur_light", 0.0f32, 0.0115f32), ("aluminium", 0.0118, 0.0014)] {
            let spiral: Vec<Vec<Vec3>> = (0..=70)
                .map(|i| i as f32 / 70.0)
                .map(|f| (f * TAU * turns, 0.01 + 0.0385 * f + r))
                .map(|(a, r)| [(r, -0.085f32), (r + thick, -0.085), (r + thick, 0.085), (r, 0.085)].iter().map(|&(r, y)| vec3(a.cos() * r, y, a.sin() * r)).collect())
                .collect();
            b.mat(if mat == "fur_light" { "carrot" } else { mat }).vary().loft(&spiral, true, true, 40.0);
        }
        b.mat("rope").torus(vec3(0.0, 0.0, 0.0), Vec3::Y, 0.0615, 0.0026, 34, 6);
    });
}

fn wrapped_grip(b: &mut B) {
    b.at(t(0.0, 0.021, 0.0) * ry(30.0), |b| {
        b.mat("wood_handle").vary().at(rx(-90.0), |b| {
            b.lathe(&[(0.0, -0.085), (0.017, -0.085), (0.0195, -0.081), (0.0195, -0.068), (0.0155, -0.06), (0.0165, 0.0), (0.0155, 0.06), (0.0185, 0.068), (0.0185, 0.08), (0.016, 0.084), (0.0, 0.084)], 24, TAU);
        });
        super::weapons::bandage(b, "leather", |_| 0.0172, 0.062, -0.058, 0.015, 9.0);
        b.mat("rope");
        for z in [0.055f32, -0.055] {
            b.wrap(vec3(0.0, 0.0, z + 0.005), vec3(0.0, 0.0, z - 0.005), 0.019, 0.002, 4);
        }
        b.cable(&[vec3(0.012, 0.012, -0.055), vec3(0.03, 0.004, -0.075), vec3(0.036, -0.017, -0.1)], 0.002, 6);
    });
}

/// Clean stock, flat, with drilled corners.
fn plates(b: &mut B, mat: &str, count: usize, thick: bool) {
    let h = if thick { 0.009 } else { 0.0042 };
    for i in 0..count {
        let turn = 14.0 - 13.0 * i as f32;
        b.at(t(0.004 * i as f32, h + (2.0 * h + 0.001) * i as f32, 0.0) * ry(turn), |b| {
            b.mat(mat).vary().cube(Vec3::ZERO, vec3(0.15, h, 0.1), 0.0018);
            if i + 1 == count {
                b.mat("plastic_black");
                for (x, z) in [(-0.13f32, -0.08f32), (0.13, -0.08), (-0.13, 0.08), (0.13, 0.08)] {
                    b.cyl_y([x, h - 0.0002, z], 0.0078, 0.0005, 18);
                }
                if thick {
                    // The mark of the mill
                    b.mat("steel_dark").cube(vec3(0.0, h, 0.0), vec3(0.045, 0.0006, 0.0035), 0.0);
                    b.cube(vec3(-0.0145, h, 0.012), vec3(0.03, 0.0006, 0.002), 0.0);
                } else {
                    b.mat("paint_blue").cube(vec3(0.0, h, 0.0), vec3(0.014, 0.0005, 0.0985), 0.0);
                }
            }
        });
    }
}

fn plate_composite(b: &mut B) {
    // Curved, dark, its layers showing at the edge
    b.at(ry(16.0), |b| {
        for i in 0..5 {
            let (lift, w) = (0.0034 * i as f32, 0.12 - 0.0025 * i as f32);
            let at = move |up: f32| move |u: f32, v: f32| vec3((u - 0.5) * 2.0 * w, 0.036 * (1.0 - ((u - 0.5) * 2.0).powi(2)) + lift + up, (0.5 - v) * 2.0 * (w * 1.08));
            let n = 14;
            let rings: Vec<Vec<Vec3>> = (0..=n)
                .map(|k| k as f32 / n as f32)
                .map(|u| vec![at(0.0)(u, 0.0), at(0.0)(u, 1.0), at(0.0031)(u, 1.0), at(0.0031)(u, 0.0)])
                .collect();
            b.mat(if i % 2 == 0 { "composite_dark" } else { "plastic_tan" }).loft(&rings, true, true, 30.0);
        }
    });
}

fn rail_slug(b: &mut B) {
    for (x, z, turn) in [(-0.02f32, 0.0f32, 24.0f32), (0.034, 0.012, 38.0)] {
        lying(b, vec3(x - 0.04, 0.0165, z + 0.075), turn, |b| {
            b.mat("steel_bright").lathe(&[(0.0, 0.0), (0.0075, 0.0), (0.0085, 0.002), (0.0085, 0.13), (0.006, 0.16), (0.0, 0.192)], 26, TAU);
            b.mat("copper").lathe(&[(0.0085, 0.05), (0.0125, 0.052), (0.0125, 0.075), (0.0085, 0.077)], 26, TAU);
            b.mat("titanium");
            for k in 0..4 {
                b.at(ry(45.0 + 90.0 * k as f32), |b| {
                    b.extrude(&[vec2(0.007, 0.002), vec2(0.023, -0.004), vec2(0.023, 0.014), vec2(0.007, 0.042)], 0.0018, 0.0004);
                });
            }
        });
    }
}

fn bars(b: &mut B, mat: &str, sides: usize, r: f32, half: f32) {
    for (x, y, turn) in [(-r * 1.04, r * 0.87, 2.0f32), (r * 1.04, r * 0.87, -2.0), (0.0, r * 2.6, 5.0)] {
        b.mat(mat).vary().at(t(x, y, 0.0) * ry(turn), |b| {
            let ring = |z: f32, k: f32| -> Vec<Vec3> { (0..sides).rev().map(|i| Vec2::from_angle(i as f32 / sides as f32 * TAU) * r * k).map(|p| vec3(p.x, p.y, z)).collect() };
            b.loft(&[ring(half, 0.86), ring(half - 0.004, 1.0), ring(-half + 0.004, 1.0), ring(-half, 0.86)], true, true, 30.0);
        });
    }
}

fn ingot_super(b: &mut B) {
    // Six-sided bars with a gold band
    bars(b, "titanium", 6, 0.03, 0.095);
    for (x, y) in [(-0.0312f32, 0.0261f32), (0.0312, 0.0261), (0.0, 0.078)] {
        b.mat("gold").at(t(x, y, 0.05), |b| {
            let ring = |z: f32| -> Vec<Vec3> { (0..6).rev().map(|i| Vec2::from_angle(i as f32 / 6.0 * TAU) * 0.0308).map(|p| vec3(p.x, p.y, z)).collect() };
            b.loft(&[ring(0.007), ring(-0.007)], true, true, 30.0);
        });
    }
}

fn ingot_steel(b: &mut B) {
    // Rolled billets, round and dark, cut bright
    bars(b, "steel_dark", 26, 0.029, 0.1);
    for (x, y, turn) in [(-0.0302f32, 0.0252f32, 2.0f32), (0.0302, 0.0252, -2.0), (0.0, 0.0754, 5.0)] {
        b.mat("steel_bright").at(t(x, y, 0.0) * ry(turn), |b| {
            for s in [-1.0f32, 1.0] {
                b.cyl(vec3(0.0, 0.0, s * 0.0995), vec3(0.0, 0.0, s * 0.1006), 0.0245, 0.024, 26);
            }
        });
    }
}

fn ingot_titanium(b: &mut B) {
    // With the blue band its plates have too
    ingots(b, "titanium");
    for (x, y, z, turn) in [(-0.037f32, 0.0f32, 0.0f32, 2.0f32), (0.037, 0.0, 0.004, -3.0), (0.002, 0.0435, 0.0, 4.0)] {
        b.mat("plastic_blue").at(t(x, y, z) * ry(turn), |b| {
            let ring = |z: f32| [(-0.0346f32, 0.0005f32), (-0.0268, 0.0425), (0.0268, 0.0425), (0.0346, 0.0005)].map(|(x, y)| vec3(x, y, z)).to_vec();
            b.loft(&[ring(0.012), ring(-0.012)], true, true, 30.0);
        });
    }
}

fn ingot_aluminium(b: &mut B) {
    // Flat bright slabs, laid crosswise
    for i in 0..5 {
        let (layer, side) = (i / 2, (i % 2) as f32 * 2.0 - 1.0);
        let off = if i == 4 { 0.0 } else { side * 0.043 };
        b.mat("aluminium").vary().at(t(0.0, 0.0125 + 0.0252 * layer as f32, 0.0) * ry(if layer == 1 { 88.0 } else { -3.0 }), |b| {
            b.cube(vec3(off, 0.0, 0.0), vec3(0.037, 0.0125, 0.085), 0.005);
        });
    }
}

fn barrel_heavy(b: &mut B) {
    // One, thick, fluted, with a brake
    b.mat("gunmetal").vary().at(t(0.0, 0.0285, 0.0) * ry(14.0) * rx(-90.0), |b| {
        let r = |y: f32| if y < -0.12 { 0.0275 } else { 0.0215 };
        let rings: Vec<Vec<Vec3>> = [-0.21f32, -0.1201, -0.1199, -0.1, -0.09, 0.09, 0.1, 0.14]
            .into_iter()
            .map(|y| {
                let flute = if (-0.095..=0.095).contains(&y) { 0.0036 } else { 0.0 };
                (0..48).rev().map(|i| i as f32 / 48.0 * TAU).map(|a| (a, r(y) - flute * (0.5 + 0.5 * (a * 8.0).cos()).powi(2))).map(|(a, r)| vec3(a.cos() * r, y, a.sin() * r)).collect()
            })
            .collect();
        b.loft(&rings, true, true, 40.0);
        b.mat("steel_dark").lathe(&[(0.018, 0.138), (0.0275, 0.14), (0.028, 0.142), (0.028, 0.158), (0.02, 0.16), (0.02, 0.166), (0.028, 0.168), (0.028, 0.184), (0.02, 0.186), (0.02, 0.192), (0.028, 0.194), (0.028, 0.208), (0.026, 0.21), (0.009, 0.21), (0.008, 0.19), (0.0, 0.19)], 32, TAU);
    });
}

fn barrel_focus(b: &mut B) {
    // Three lenses in white tubes
    b.at(t(0.0, 0.031, 0.0) * ry(32.0) * rx(90.0), |b| {
        b.mat("composite_white").vary();
        for (y, r, l) in [(-0.16f32, 0.022f32, 0.09f32), (-0.045, 0.0255, 0.09), (0.07, 0.029, 0.08)] {
            b.at(t(0.0, y, 0.0), |b| {
                b.lathe(&[(0.0, 0.0), (r - 0.002, 0.0), (r, 0.002), (r, l - 0.002), (r - 0.002, l), (r - 0.006, l), (r - 0.007, l - 0.008), (0.0, l - 0.008)], 34, TAU);
            });
        }
        b.mat("glow_cyan");
        for y in [-0.07f32, 0.045] {
            b.cyl_y([0.0, y, 0.0], 0.0155, 0.026, 24);
        }
        b.mat("steel");
        for y in [-0.068f32, 0.047] {
            for (_, d) in ring(4, 0.0205) {
                b.cyl_y([d.x, y, d.y], 0.002, 0.024, 8);
            }
        }
        b.mat("lens").lathe(&[(0.0225, 0.143), (0.016, 0.1475), (0.008, 0.15), (0.0, 0.151)], 30, TAU);
        b.mat("steel_dark").torus(vec3(0.0, 0.149, 0.0), Vec3::Y, 0.0258, 0.0032, 34, 8);
    });
}

fn receiver_crude(b: &mut B) {
    // Bent sheet on wood, a spring, and a nail for a firing pin
    b.at(t(0.0, 0.022, 0.0) * ry(24.0), |b| {
        b.mat("wood_dark").vary().cube(vec3(0.0, -0.008, 0.0), vec3(0.1, 0.014, 0.02), 0.003);
        b.mat("rust").vary().cube(vec3(0.0, 0.001, 0.0216), vec3(0.074, 0.021, 0.0018), 0.0006);
        b.cube(vec3(0.0, 0.001, -0.0216), vec3(0.074, 0.021, 0.0018), 0.0006);
        b.mat("rust_dark").pipe(vec3(-0.03, 0.02, 0.0), vec3(0.115, 0.02, 0.0), 0.0135, 0.0025, 18);
        b.mat("steel").at(t(-0.095, 0.02, 0.0) * rz(-90.0), |b| {
            winding(b, 0.0085, 0.0, 0.062, 8.0, 0.0014);
            b.cyl_y([0.0, -0.028, 0.0], 0.0024, 0.09, 9);
            b.cyl_y([0.0, -0.031, 0.0], 0.0068, 0.0035, 12);
        });
        b.mat("iron_raw");
        for (x, y) in [(-0.055f32, 0.009f32), (0.055, 0.009), (0.055, -0.012), (-0.055, -0.012)] {
            b.cyl(vec3(x, y, 0.022), vec3(x, y, 0.0275), 0.0055, 0.0045, 9);
        }
        b.mat("rope").wrap(vec3(0.02, 0.004, 0.0), vec3(0.036, 0.004, 0.0), 0.0285, 0.0022, 6);
    });
}

fn receiver_auto(b: &mut B) {
    b.at(t(0.0, 0.034, 0.0) * ry(24.0), |b| {
        b.mat("aluminium").vary().at(rx(0.0), |b| {
            b.extrude(&[vec2(-0.12, 0.0), vec2(-0.035, -0.004), vec2(-0.028, -0.034), vec2(0.022, -0.034), vec2(0.028, -0.004), vec2(0.12, 0.0), vec2(0.12, 0.034), vec2(-0.1, 0.034), vec2(-0.12, 0.022)], 0.034, 0.003);
        });
        // Rail on top, and a slot with the bolt in it
        b.mat("composite_dark").bx([-0.105, 0.0335, -0.0095], [0.115, 0.037, 0.0095], 0.0005);
        for i in 0..15 {
            b.cube(vec3(-0.098 + 0.0145 * i as f32, 0.0395, 0.0), vec3(0.0042, 0.003, 0.0095), 0.0008);
        }
        b.mat("plastic_black").cube(vec3(0.028, 0.017, 0.0171), vec3(0.04, 0.0095, 0.0005), 0.0003);
        b.mat("steel_bright").cube(vec3(0.018, 0.017, 0.0175), vec3(0.028, 0.0072, 0.0007), 0.0004);
        b.mat("steel_dark").cyl(vec3(-0.032, 0.017, 0.017), vec3(-0.032, 0.017, 0.032), 0.0055, 0.0065, 14);
        b.cyl(vec3(0.118, 0.017, 0.0), vec3(0.15, 0.017, 0.0), 0.0145, 0.0145, 22);
        b.mat("plastic_red").cyl(vec3(-0.07, 0.008, 0.0165), vec3(-0.07, 0.008, 0.0195), 0.005, 0.005, 14);
        b.mat("steel_dark").cube(vec3(-0.0615, 0.011, 0.0195), vec3(0.0095, 0.0022, 0.0015), 0.0006);
    });
}

fn engine(b: &mut B) {
    // Two cylinders in a V over the crankcase
    b.at(ry(28.0), |b| {
        b.mat("paint_grey").vary().bx([-0.075, 0.0, -0.045], [0.075, 0.062, 0.045], 0.008);
        for s in [-1.0f32, 1.0] {
            b.at(t(0.0, 0.05, 0.0) * rz(-32.0 * s), |b| {
                b.mat("aluminium");
                for i in 0..8 {
                    b.cube(vec3(0.0, 0.016 + 0.0088 * i as f32, 0.0), vec3(0.035, 0.0022, 0.037), 0.001);
                }
                b.mat("steel_dark").cyl_y([0.0, 0.0, 0.0], 0.027, 0.08, 24);
                b.mat("paint_red").vary().bx([-0.034, 0.084, -0.038], [0.034, 0.102, 0.038], 0.006);
                b.mat("ceramic").cyl_y([0.0, 0.1, 0.0], 0.0055, 0.014, 12);
            });
        }
        b.mat("steel_dark").at(t(0.0, 0.033, 0.045) * rx(90.0), |b| {
            b.lathe(&[(0.0, 0.0), (0.033, 0.0), (0.033, 0.005), (0.028, 0.008), (0.028, 0.012), (0.033, 0.015), (0.033, 0.02), (0.0, 0.02)], 32, TAU);
        });
        b.mat("rust").vary().cable(&[vec3(0.07, 0.085, -0.02), vec3(0.108, 0.07, -0.026), vec3(0.105, 0.025, -0.05), vec3(0.06, 0.016, -0.09)], 0.0095, 12);
        b.mat("brass").cyl_y([-0.055, 0.06, 0.026], 0.009, 0.012, 6);
    });
}

fn servo(b: &mut B) {
    // Small black box with a horn and three wires
    b.at(ry(30.0), |b| {
        b.mat("composite_dark").vary().bx([-0.045, 0.0, -0.022], [0.045, 0.062, 0.022], 0.003);
        b.bx([-0.062, 0.042, -0.02], [0.062, 0.0475, 0.02], 0.001);
        b.mat("paint_orange").bx([-0.0453, 0.012, -0.0223], [0.0453, 0.03, 0.0223], 0.003);
        b.mat("steel");
        for (x, z) in [(-0.054f32, -0.011f32), (-0.054, 0.011), (0.054, -0.011), (0.054, 0.011)] {
            b.cyl_y([x, 0.0475, z], 0.0036, 0.002, 12);
        }
        b.mat("steel_dark").cyl_y([-0.02, 0.06, 0.0], 0.0165, 0.008, 26);
        b.mat("brass").at(t(-0.02, 0.0705, 0.0) * rx(90.0), |b| gear(b, 0.0105, 0.005, 16));
        b.mat("composite_white").at(t(-0.02, 0.0745, 0.0) * ry(-24.0) * rx(-90.0), |b| {
            b.extrude(&[vec2(-0.012, -0.008), vec2(0.0, -0.0105), vec2(0.045, -0.0055), vec2(0.05, 0.0), vec2(0.045, 0.0055), vec2(0.0, 0.0105), vec2(-0.012, 0.008)], 0.0042, 0.0008);
        });
        b.mat("steel_bright").cyl_y([-0.02, 0.0755, 0.0], 0.0048, 0.003, 12);
        for (i, m) in ["plastic_red", "plastic_yellow", "plastic_black"].into_iter().enumerate() {
            let z = 0.0045 * (i as f32 - 1.0);
            b.mat(m).cable(&[vec3(0.044, 0.01, z), vec3(0.075, 0.012, z), vec3(0.095, 0.004, z + 0.012), vec3(0.12, 0.003, z + 0.035)], 0.0021, 7);
        }
    });
}

fn haft(b: &mut B, shaft: &str, wrap: &str) {
    b.at(t(0.0, 0.017, 0.03) * ry(28.0), |b| {
        b.mat(shaft).vary().pipe(vec3(0.0, 0.0, 0.2), vec3(0.0, 0.0, -0.2), 0.0135, 0.003, 24);
        for (z, r) in [(0.2f32, 0.0165f32), (0.055, 0.0158), (-0.19, 0.016)] {
            b.mat("steel_dark").cyl(vec3(0.0, 0.0, z), vec3(0.0, 0.0, z - 0.012), r, r, 24);
        }
        super::weapons::bandage(b, wrap, |_| 0.0138, 0.186, 0.058, 0.016, 7.0);
        if shaft != "steel" {
            b.mat("plastic_red").cyl(vec3(0.0, 0.0, -0.06), vec3(0.0, 0.0, -0.068), 0.01395, 0.01395, 24);
            b.cyl(vec3(0.0, 0.0, -0.076), vec3(0.0, 0.0, -0.079), 0.01395, 0.01395, 24);
        }
    });
}

fn pipe_barrel(b: &mut B) {
    // One water pipe with a threaded socket and a wire around it
    b.at(t(0.0, 0.024, 0.0) * ry(22.0), |b| {
        b.mat("rust_light").vary().pipe(vec3(0.0, 0.0, 0.17), vec3(0.0, 0.0, -0.2), 0.0155, 0.003, 26);
        b.mat("iron_raw").vary().cyl(vec3(0.0, 0.0, 0.2), vec3(0.0, 0.0, 0.14), 0.0235, 0.0235, 8);
        b.pipe(vec3(0.0, 0.0, 0.21), vec3(0.0, 0.0, 0.19), 0.0215, 0.005, 26);
        b.mat("copper");
        for z in [0.05f32, -0.12] {
            b.wrap(vec3(0.0, 0.0, z), vec3(0.0, 0.0, z - 0.014), 0.0165, 0.0017, 5);
        }
        b.mat("steel_dark").bx([-0.0015, 0.015, -0.195], [0.0015, 0.024, -0.186], 0.0004);
    });
}

fn spear_head(b: &mut B) {
    b.at(t(0.0, 0.0125, 0.0) * ry(30.0) * rx(-90.0), |b| {
        let half = |p: Vec2| (0.0062 * (1.0 - p.y.abs() / (0.034 * ((p.x + 0.02) / 0.17 * PI).clamp(0.05, PI - 0.02).sin().powf(0.7)).max(0.002))).max(0.0003);
        b.mat("steel").vary().blade(&[vec2(-0.02, -0.007), vec2(0.0, -0.022), vec2(0.03, -0.032), vec2(0.07, -0.027), vec2(0.15, 0.0), vec2(0.07, 0.027), vec2(0.03, 0.032), vec2(0.0, 0.022), vec2(-0.02, 0.007), vec2(0.0, 0.0)], half);
        b.mat("steel_dark").pipe(vec3(-0.02, 0.0, 0.0), vec3(-0.105, 0.0, 0.0), 0.0115, 0.0022, 22);
        b.cyl(vec3(-0.012, 0.0, 0.0), vec3(-0.03, 0.0, 0.0), 0.0065, 0.0115, 22);
        b.mat("iron_raw").cyl(vec3(-0.075, 0.0, -0.0135), vec3(-0.075, 0.0, 0.0135), 0.0032, 0.0032, 10);
    });
}

fn regulator(b: &mut B) {
    // Brass body between two flanges, a gauge and a handwheel
    b.at(ry(24.0), |b| {
        b.mat("steel").vary().at(t(0.0, 0.055, 0.0) * rz(90.0), |b| {
            for y in [-0.1f32, 0.086] {
                b.cyl_y([0.0, y, 0.0], 0.042, 0.014, 36);
            }
            b.cyl_y([0.0, -0.09, 0.0], 0.024, 0.18, 28);
            b.mat("steel_dark");
            for y in [-0.105f32, 0.099] {
                for (_, d) in ring(6, 0.033) {
                    b.cyl_y([d.x, y, d.y], 0.0052, 0.006, 6);
                }
            }
        });
        b.mat("brass").vary().sphere(vec3(0.0, 0.055, 0.0), vec3(0.043, 0.04, 0.036), 32);
        b.cyl_y([0.0, 0.088, 0.0], 0.0135, 0.03, 20);
        b.mat("paint_red").torus(vec3(0.0, 0.124, 0.0), Vec3::Y, 0.0365, 0.0052, 36, 10);
        for (_, d) in ring(3, 0.036) {
            b.cyl(vec3(0.0, 0.121, 0.0), vec3(d.x, 0.124, d.y), 0.0044, 0.0036, 9);
        }
        b.mat("steel_dark").cyl_y([0.0, 0.114, 0.0], 0.0098, 0.013, 6);
        b.mat("steel_bright").cyl(vec3(0.0, 0.055, 0.03), vec3(0.0, 0.055, 0.047), 0.0225, 0.0225, 30);
        b.mat("label").decal(vec3(0.0, 0.055, 0.0473), vec3(0.0155, 0.0, 0.0), vec3(0.0, 0.0155, 0.0), label("gauge"));
    });
}

fn magazine(b: &mut B) {
    // Long, curved, rounds showing at the top
    b.at(t(0.0, 0.0145, 0.0) * ry(24.0) * rx(-90.0), |b| {
        let at = |f: f32| (vec2(0.03 * (f * 1.6 - 0.5).powi(2) - 0.02, 0.24 * f - 0.12), -0.24 * f + 0.05);
        let rings: Vec<Vec<Vec3>> = (0..=9)
            .map(|i| i as f32 / 9.0)
            .map(|f| {
                let (c, _) = at(f);
                [(-0.031f32, -0.012f32), (0.031, -0.012), (0.031, 0.012), (-0.031, 0.012)].iter().map(|&(x, z)| vec3(c.x + x, c.y, z)).rev().collect()
            })
            .collect();
        b.mat("composite_dark").vary().loft(&rings, true, true, 30.0);
        b.mat("steel_dark");
        for i in 1..9 {
            let (c, _) = at(i as f32 / 9.0);
            b.cube(vec3(c.x, c.y, 0.0), vec3(0.0318, 0.0022, 0.0128), 0.0006);
        }
        let (foot, _) = at(0.0);
        b.mat("paint_orange").cube(vec3(foot.x, foot.y - 0.003, 0.0), vec3(0.035, 0.005, 0.015), 0.002);
        let (top, _) = at(1.0);
        for (i, y) in [0.004f32, 0.0145].into_iter().enumerate() {
            b.at(t(top.x - 0.026 + 0.004 * i as f32, top.y + y - 0.002, 0.004 - 0.008 * i as f32) * rz(-90.0), |b| {
                b.mat("brass").lathe(&[(0.0, 0.0), (0.0052, 0.0), (0.0052, 0.034), (0.0036, 0.039), (0.0036, 0.043)], 16, TAU);
                b.mat("copper").lathe(&[(0.0035, 0.042), (0.0033, 0.05), (0.0018, 0.058), (0.0, 0.061)], 16, TAU);
            });
        }
    });
}

fn filter_membrane(b: &mut B) {
    // Wide flat cartridge, white folds behind a blue ring
    b.at(t(0.0, 0.055, 0.0) * ry(26.0) * rx(68.0), |b| {
        b.mat("plastic_blue").vary().lathe(&[(0.044, 0.012), (0.053, 0.014), (0.057, 0.01), (0.058, 0.0), (0.057, -0.012), (0.05, -0.018), (0.026, -0.02), (0.022, -0.034), (0.0, -0.034)], 44, TAU);
        b.mat("composite_white");
        for i in -9i32..=9 {
            let x = i as f32 * 0.0049;
            let l = (0.046f32 * 0.046 - x * x).max(0.0).sqrt();
            b.at(t(x, 0.0065, 0.0) * rz(if i % 2 == 0 { 34.0 } else { -34.0 }), |b| {
                b.cube(Vec3::ZERO, vec3(0.0007, 0.0052, l), 0.0);
            });
        }
        b.mat("steel_dark").cyl_y([0.0, -0.016, 0.0], 0.05, 0.016, 36);
        b.mat("plastic_blue").cube(vec3(0.0, 0.0125, 0.0), vec3(0.0025, 0.0016, 0.048), 0.0005);
        b.cube(vec3(0.0, 0.0125, 0.0), vec3(0.048, 0.0016, 0.0025), 0.0005);
    });
}

fn deuterium(b: &mut B) {
    // Blue pressure bottle with a valve
    b.mat("plastic_blue").vary().lathe(&[(0.0, 0.0), (0.028, 0.0), (0.0355, 0.005), (0.037, 0.012), (0.037, 0.125), (0.034, 0.14), (0.024, 0.153), (0.012, 0.158), (0.0115, 0.166)], 34, TAU);
    b.mat("plastic_white").lathe(&[(0.0371, 0.09), (0.0375, 0.0905), (0.0375, 0.108), (0.0371, 0.1085)], 34, TAU);
    b.mat("brass").cyl_y([0.0, 0.164, 0.0], 0.0125, 0.02, 6);
    b.cyl(vec3(0.0, 0.176, 0.0), vec3(0.0, 0.176, 0.027), 0.0058, 0.0058, 14);
    b.mat("steel_dark").cyl_y([0.0, 0.184, 0.0], 0.0165, 0.007, 10);
    around(b, 0.0373, 0.035, 0.07, 100.0, "number");
}

fn lab_notes(b: &mut B) {
    // Clipboard with loose sheets and a pencil
    b.at(ry(16.0), |b| {
        b.mat("wood").vary().bx([-0.075, 0.0, -0.105], [0.075, 0.004, 0.105], 0.001);
        for (i, turn) in [3.0f32, -5.0, 1.0].into_iter().enumerate() {
            let y = 0.0052 + 0.0014 * i as f32;
            b.at(t(0.0, y, 0.006) * ry(turn) * rx(-90.0), |b| {
                b.mat("paper").cube(vec3(0.0, 0.0, -0.0006), vec3(0.066, 0.09, 0.0004), 0.0);
                b.mat("label").decal(Vec3::ZERO, vec3(0.066, 0.0, 0.0), vec3(0.0, 0.09, 0.0), label("paper"));
            });
        }
        b.mat("steel").vary().bx([-0.03, 0.004, -0.109], [0.03, 0.013, -0.09], 0.002);
        b.cyl(vec3(-0.028, 0.0115, -0.09), vec3(0.028, 0.0115, -0.09), 0.0036, 0.0036, 12);
        b.mat("paint_yellow").cyl(vec3(0.03, 0.0125, -0.04), vec3(0.052, 0.0125, 0.07), 0.0037, 0.0037, 6);
        b.mat("wood_fresh").cyl(vec3(0.052, 0.0125, 0.07), vec3(0.0545, 0.0125, 0.0825), 0.0036, 0.0004, 6);
    });
}

fn barbs(b: &mut B) {
    // Three carved points with hooks along one side
    for (x, y, turn) in [(-0.02f32, 0.006f32, 12.0f32), (0.022, 0.006, -9.0), (0.0, 0.0165, 34.0)] {
        b.mat("bone").vary().at(t(x, y, 0.0) * ry(turn) * rx(-90.0) * rz(90.0), |b| {
            let mut poly = vec![vec2(-0.085, -0.006), vec2(0.09, -0.003), vec2(0.11, 0.0)];
            for i in 0..4 {
                let x = 0.078 - 0.034 * i as f32;
                poly.extend([vec2(x, 0.0055), vec2(x - 0.02, 0.0165), vec2(x - 0.0165, 0.006)]);
            }
            poly.push(vec2(-0.085, 0.006));
            b.extrude(&poly, 0.0085, 0.0022);
        });
    }
    b.mat("rope").wrap(vec3(-0.004, 0.0085, 0.06), vec3(-0.004, 0.0085, 0.046), 0.0275, 0.0019, 4);
}
