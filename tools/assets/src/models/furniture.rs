//! Things people left behind, mostly scans: they dress the points of interest and can't be built.

use std::f32::consts::TAU;

use glam::{Vec3, vec3};

use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, t};

pub fn build(b: &mut B, name: &str) -> bool {
    let fit = |b: &mut B, id: &str, filter: &[&str], tris: usize, h: Vec3| {
        b.scan_fit(id, filter, tris, ry(0.0), Vec3::Y * h.y, h);
    };
    match name {
        "deco_sofa" => fit(b, "Sofa_01", &[], 3000, vec3(0.92, 0.47, 0.39)),
        "deco_day_bed" => fit(b, "vintage_day_bed", &[], 3000, vec3(0.98, 0.5, 0.43)),
        "deco_kitchen" => {
            b.scan_fit("painted_wooden_cabinet", &[], 1800, ry(0.0), vec3(-0.32, 0.45, 0.0), vec3(0.5, 0.45, 0.3));
            b.scan_fit("electric_stove", &[], 2200, ry(0.0), vec3(0.52, 0.45, 0.0), vec3(0.3, 0.45, 0.3));
            b.scan_in("vintage_microwave", &[], 900, ry(4.0), vec3(-0.45, 1.05, -0.02), vec3(0.26, 0.15, 0.2));
            // Pot, plates, a can
            b.mat("steel").at(t(0.4, 0.9, 0.08), |b| {
                b.lathe(&[(0.0, 0.005), (0.09, 0.005), (0.1, 0.02), (0.1, 0.12), (0.095, 0.12), (0.095, 0.02), (0.0, 0.015)], 20, TAU).cyl(vec3(0.1, 0.1, 0.0), vec3(0.26, 0.11, 0.05), 0.009, 0.011, 6);
            });
            for i in 0..5 {
                let (x, turn) = (b.rng.range(-0.008, 0.008), b.rng.range(-3.0, 3.0));
                b.mat("ceramic").at(t(-0.05 + x, 0.903 + 0.011 * i as f32, 0.08) * rz(turn * 0.4), |b| {
                    b.lathe(&[(0.0, 0.0), (0.07, 0.0), (0.11, 0.013), (0.108, 0.016), (0.068, 0.005), (0.0, 0.005)], 20, TAU);
                });
            }
            b.scan_in("can_rusted", &[], 200, ry(30.0), vec3(0.06, 0.96, -0.12), vec3(0.05, 0.06, 0.05));
        }
        "deco_bookshelf" => {
            b.scan_fit("wooden_bookshelf_worn", &[], 1200, ry(0.0), vec3(0.0, 0.95, 0.0), vec3(0.6, 0.95, 0.24));
            b.scan_in("cardboard_box_01", &[], 200, ry(8.0), vec3(0.15, 2.0, 0.0), vec3(0.25, 0.1, 0.19));
        }
        "deco_tv" => {
            b.scan_fit("WoodenTable_01", &[], 900, ry(0.0), vec3(0.0, 0.25, 0.0), vec3(0.62, 0.25, 0.27));
            b.scan_in("Television_01", &[], 1500, ry(-7.0), vec3(-0.1, 0.74, 0.0), vec3(0.34, 0.24, 0.27));
            b.mat("steel");
            for s in [-1.0f32, 1.0] {
                b.tube(&[vec3(-0.1, 0.95, -0.05), vec3(-0.1 + s * 0.16, 1.2, -0.08)], 0.0025, 4);
            }
        }
        "deco_wheelchair" => fit(b, "wheelchair_01", &[], 4200, vec3(0.36, 0.48, 0.5)),
        "deco_payphone" if made("payphone") => {
            // The made hood ends in a stub of its post, ours carries it to the ground
            b.mat("steel").bx([-0.068, 0.0, -0.152], [0.088, 1.0, -0.07], 0.004);
            b.mat("steel_dark").bx([-0.2, 0.0, -0.24], [0.22, 0.02, 0.06], 0.004);
            b.scan_fit("payphone", &[], 6000, ry(-20.0), vec3(0.0, 1.275, 0.07), vec3(0.3, 0.545, 0.23));
        }
        "deco_payphone" => {
            b.mat("steel_dark").bx([-0.05, 0.0, -0.12], [0.05, 1.75, -0.04], 0.008).bx([-0.2, 0.0, -0.22], [0.2, 0.02, 0.1], 0.004);
            b.scan_fit("korean_public_payphone_01", &[], 2200, ry(0.0), vec3(0.0, 1.3, 0.1), vec3(0.2, 0.36, 0.15));
            // Hood
            b.mat("paint_blue").bx([-0.36, 1.78, -0.14], [0.36, 1.82, 0.3], 0.01).bx([-0.36, 1.25, -0.14], [-0.335, 1.78, 0.12], 0.006).bx([0.335, 1.25, -0.14], [0.36, 1.78, 0.12], 0.006).bx([-0.36, 1.0, -0.14], [0.36, 1.8, -0.12], 0.0);
        }
        "deco_hydrant" => fit(b, "fire_hydrant", &["_aged"], 2200, vec3(0.16, 0.42, 0.18)),
        "deco_trash_can" => fit(b, "metal_trash_can", &["metal_trash_can_rust"], 1600, vec3(0.32, 0.44, 0.3)),
        "deco_gas_bottles" => {
            for (x, z, a) in [(-0.24f32, 0.05f32, 20.0f32), (0.21, -0.1, 140.0)] {
                b.scan_in("small_lpg_tank", &[], 1300, ry(a), vec3(x, 0.32, z), vec3(0.21, 0.32, 0.21));
            }
            // One fell over
            b.scan("small_lpg_tank", &[], 1300, t(0.1, 0.2, 0.62) * ry(70.0) * rx(90.0) * t(0.0, -0.3, 0.0));
        }
        "deco_cement" => {
            for x in [-0.5f32, 0.0, 0.5] {
                b.mat("planks").plank(vec3(x, 0.05, 0.0), vec3(0.04, 0.05, 0.42));
            }
            for z in [-0.36f32, -0.12, 0.12, 0.36] {
                b.mat("wood").rough_plank(vec3(0.0, 0.11, z), vec3(0.6, 0.011, 0.055), 0.4);
            }
            for i in 0..8 {
                let (row, k) = (i / 3, i % 3);
                let (a, dx) = (b.rng.range(-5.0, 5.0), b.rng.range(-0.02, 0.02));
                b.scan_in("cement_bag", &[], 420, ry(a), vec3(-0.4 + 0.4 * k as f32 + dx + 0.12 * (row == 2) as i32 as f32, 0.2 + 0.15 * row as f32, 0.0), vec3(0.23, 0.085, 0.36));
            }
        }
        "deco_hand_truck" => {
            b.scan("hand_truck", &[], 5000, t(0.0, 0.0, 0.0));
            b.scan_in("cardboard_box_01", &[], 200, ry(3.0), vec3(0.0, 0.24, 0.22), vec3(0.24, 0.2, 0.2));
        }
        "deco_compressor" => fit(b, "old_military_compressor", &[], 6000, vec3(0.3, 0.59, 0.84)),
        "deco_welder" => fit(b, "portable_welding_cart", &[], 5000, vec3(0.38, 0.75, 0.32)),
        "deco_storage_cart" => {
            fit(b, "industrial_storage_cart", &[], 2200, vec3(0.7, 0.6, 0.46));
            b.scan("adjustable_wrench", &[], 400, t(-0.2, 1.16, 0.1) * ry(35.0));
            b.scan_in("old_tyre", &[], 600, ry(0.0), vec3(0.25, 1.26, 0.0), vec3(0.3, 0.12, 0.3));
        }
        "deco_tool_cart" => {
            fit(b, "tool_cart", &[], 2600, vec3(0.6, 0.46, 0.34));
            b.scan_in("metal_tool_chest", &[], 1800, ry(0.0), vec3(-0.15, 1.11, -0.02), vec3(0.32, 0.23, 0.22));
            b.scan("cross_pein_hammer", &[], 400, t(0.38, 0.93, 0.1) * ry(80.0));
            b.scan_in("metal_toolbox", &[], 900, ry(12.0), vec3(0.1, 0.32, 0.0), vec3(0.26, 0.14, 0.2));
        }
        "deco_covered_car" => fit(b, "covered_car", &[], 6000, vec3(0.92, 0.8, 2.2)),
        "deco_army_crates" => {
            let put = |b: &mut B, node: &str, x: f32, y: f32, z: f32, a: f32| {
                b.scan_in("old_military_crate", &[node], 1300, ry(a), vec3(x, y + 0.17, z), vec3(0.47, 0.17, 0.35));
            };
            put(b, "_a", -0.06, 0.0, -0.12, 3.0);
            put(b, "_a", 0.02, 0.29, -0.14, -7.0);
            b.scan_in("metal_jerrycan_green", &[], 800, ry(65.0), vec3(0.68, 0.24, 0.0), vec3(0.2, 0.24, 0.2));
        }
        "deco_plastic_chair" => {
            b.scan("plastic_monobloc_chair_01", &[], 1500, t(0.0, 0.0, 0.0));
        }
        "deco_stool" => fit(b, "metal_stool_01", &[], 1300, vec3(0.18, 0.4, 0.18)),
        "deco_fire_barrel" => {
            fit(b, "barrel_stove", &[], 3200, vec3(0.3, 0.43, 0.3));
            for i in 0..5 {
                let a = i as f32 * 1.3;
                b.mat("bark_burnt").cyl(vec3(a.cos() * 0.15, 0.5, a.sin() * 0.15), vec3(a.cos() * -0.17, 0.9 + 0.03 * i as f32, a.sin() * -0.16), 0.03, 0.025, 7);
            }
        }
        "deco_power_pole" => power_pole(b),
        _ => return false,
    }
    true
}

/// Wooden pole with cross arm, insulators, a transformer and torn lines. Leans a little.
fn power_pole(b: &mut B) {
    let poles: Vec<Vec3> = (0..6).map(|i| vec3(0.03 * (i as f32).sin(), -0.3 + 1.7 * i as f32, 0.02 * i as f32)).collect();
    b.wear = 0.0;
    b.at(rz(2.2), |b| {
        b.mat("bark_dead").tube_r(&poles, &[0.15, 0.143, 0.136, 0.128, 0.12, 0.11], 12);
        b.mat("wood_dark").plank(vec3(0.0, 7.6, 0.17), vec3(1.15, 0.06, 0.045)).plank(vec3(0.0, 6.7, 0.17), vec3(0.8, 0.055, 0.045));
        b.mat("steel_dark");
        for s in [-1.0f32, 1.0] {
            b.tube(&[vec3(s * 0.75, 7.56, 0.2), vec3(0.0, 7.0, 0.18)], 0.014, 5).tube(&[vec3(s * 0.5, 6.66, 0.2), vec3(0.0, 6.25, 0.18)], 0.014, 5);
        }
        for (y, xs) in [(7.66f32, &[-1.05f32, -0.55, 0.55, 1.05][..]), (6.755, &[-0.7, 0.7])] {
            for &x in xs {
                b.mat("steel_dark").cyl(vec3(x, y, 0.17), vec3(x, y + 0.08, 0.17), 0.012, 0.012, 6);
                b.mat("ceramic").at(t(x, y + 0.06, 0.17), |b| {
                    b.lathe(&[(0.02, 0.0), (0.055, 0.0), (0.05, 0.03), (0.03, 0.04), (0.045, 0.05), (0.04, 0.09), (0.02, 0.11), (0.0, 0.11)], 10, TAU);
                });
            }
        }
        // Transformer
        b.mat("paint_grey").cyl(vec3(0.0, 5.0, 0.42), vec3(0.0, 5.85, 0.42), 0.24, 0.24, 18).cyl(vec3(0.0, 5.85, 0.42), vec3(0.0, 5.9, 0.42), 0.26, 0.22, 18);
        b.mat("steel_dark").bx([-0.09, 5.1, 0.1], [0.09, 5.2, 0.24], 0.0).bx([-0.09, 5.6, 0.1], [0.09, 5.7, 0.24], 0.0);
        for x in [-0.1f32, 0.1] {
            b.mat("ceramic").cyl(vec3(x, 5.88, 0.42), vec3(x, 6.05, 0.42), 0.03, 0.018, 8);
            b.mat("rubber").cable(&[vec3(x, 6.05, 0.42), vec3(x * 3.0, 6.3, 0.4), vec3(x * 6.5, 6.8, 0.22)], 0.009, 5);
        }
        // Lines, snapped
        for (x, l, side) in [(-1.05f32, 5.6f32, 1.0f32), (-0.55, 3.2, 0.6), (1.05, 6.4, -0.8), (0.7, 4.2, 0.5)] {
            let y = if x == 0.7 { 6.85 } else { 7.78 };
            b.mat("rubber").cable(&[vec3(x, y, 0.17), vec3(x + side * 0.16, y - l * 0.35, 0.3), vec3(x + side * 0.2, y - l * 0.7, 0.26), vec3(x + side * 0.12, y - l, 0.36)], 0.011, 5);
        }
        b.mat("steel");
        for i in 0..9 {
            let s = if i % 2 == 0 { 1.0 } else { -1.0 };
            b.tube(&[vec3(s * 0.1, 2.6 + 0.38 * i as f32, 0.0), vec3(s * 0.27, 2.6 + 0.38 * i as f32, 0.0)], 0.009, 4);
        }
    });
    b.mat("soil").at(t(0.0, -0.04, 0.0), |b| {
        b.lathe(&[(0.42, 0.0), (0.3, 0.07), (0.14, 0.12)], 14, TAU);
    });
}
