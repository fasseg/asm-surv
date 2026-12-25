//! Materials, ammunition, parts and supplies as they lie on the ground and in the inventory.

use std::f32::consts::{PI, TAU};

use glam::{Vec2, Vec3, vec2, vec3};

use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, spline, t};
use crate::texgen::label;

pub fn build(b: &mut B, name: &str) -> bool {
    match name.strip_prefix("item_").unwrap_or("") {
        "nails" => nails(b),
        "rounds_pistol" => {
            carton(b, "plastic_olive", vec3(0.034, 0.016, 0.026));
            for i in 0..5 {
                let (x, z) = (0.052 + 0.013 * (i % 3) as f32, -0.018 + 0.021 * (i / 3) as f32 + 0.004 * (i % 2) as f32);
                round(b, vec3(x, 0.0, z), 0.0048, 0.019, 0.0105);
            }
            lying(b, vec3(-0.012, 0.0052, 0.046), 70.0, |b| round(b, Vec3::ZERO, 0.0048, 0.019, 0.0105));
        }
        "rounds_rifle" => {
            b.scan_fit("ammo_box", &[], 2200, ry(90.0), vec3(0.0, 0.075, -0.02), vec3(0.125, 0.075, 0.045));
            for (i, turn) in [62.0f32, 80.0, 101.0].into_iter().enumerate() {
                lying(b, vec3(-0.075 + 0.055 * i as f32, 0.006, 0.055 + 0.012 * (i % 2) as f32), turn, |b| round(b, Vec3::ZERO, 0.0058, 0.05, 0.024));
            }
        }
        "shells" => {
            for (x, z) in [(-0.024f32, -0.012f32), (0.0, -0.02), (0.024, -0.01), (-0.011, 0.012)] {
                shell(b, vec3(x, 0.0, z));
            }
            lying(b, vec3(0.034, 0.0108, 0.03), 60.0, |b| shell(b, Vec3::ZERO));
        }
        "food_can" => {
            b.scan("long_life_food", &["beans", "tomatoes"], 1800, t(0.0, 0.0, 0.0));
        }
        "ration" => {
            b.scan_in("long_life_food", &["milk"], 116, ry(-10.0), vec3(-0.035, 0.0815, -0.02), vec3(0.06, 0.0815, 0.06));
            b.scan_in("long_life_food", &["sardines"], 1300, ry(0.0), vec3(0.055, 0.0145, 0.02), vec3(0.055, 0.0145, 0.055));
            b.scan_in("russian_food_cans_01", &["can_cond"], 600, ry(70.0), vec3(0.035, 0.0585, 0.012), vec3(0.03, 0.03, 0.03));
        }
        "powder" => {
            b.scan("cleaner_tin_01", &[], 1800, t(0.0, 0.0, 0.0));
        }
        "pills" => {
            b.mat("plastic_white").lathe(&[(0.0, 0.0), (0.0225, 0.0), (0.024, 0.002), (0.024, 0.052), (0.021, 0.058), (0.0185, 0.06), (0.0185, 0.064)], 28, TAU);
            b.mat("plastic_blue").lathe(&[(0.0, 0.0795), (0.0185, 0.0795), (0.0205, 0.077), (0.0205, 0.064), (0.0185, 0.063)].map(|(r, y)| (r, y)).into_iter().rev().collect::<Vec<_>>(), 28, TAU);
            around(b, 0.0243, 0.012, 0.046, 150.0, "paper");
            b.mat("label").decal(vec3(0.0, 0.029, 0.0247), vec3(0.007, 0.0, 0.0), vec3(0.0, 0.007, 0.0), label("cross"));
            for (i, (x, z)) in [(0.036f32, 0.02f32), (0.045, 0.004), (0.031, 0.034)].into_iter().enumerate() {
                b.mat(if i == 1 { "plastic_red" } else { "plastic_white" }).at(t(x, 0.0032, z) * ry(50.0 * i as f32) * rz(90.0), |b| {
                    b.lathe(&[(0.0, -0.0075), (0.002, -0.007), (0.0031, -0.005), (0.0031, 0.005), (0.002, 0.007), (0.0, 0.0075)], 12, TAU);
                });
            }
        }
        "filter" => {
            b.mat("paint_grey").vary().lathe(&[(0.0, 0.0), (0.03, 0.0), (0.05, 0.004), (0.052, 0.008), (0.05, 0.012), (0.05, 0.024), (0.052, 0.028), (0.05, 0.032), (0.05, 0.044), (0.052, 0.048), (0.048, 0.054), (0.024, 0.058)], 36, TAU);
            b.mat("steel_dark").lathe(&[(0.024, 0.056), (0.0215, 0.058), (0.0225, 0.061), (0.0205, 0.063), (0.0225, 0.066), (0.0205, 0.068), (0.0225, 0.071), (0.0205, 0.074), (0.016, 0.074), (0.016, 0.06), (0.0, 0.06)], 28, TAU);
            around(b, 0.0503, 0.013, 0.0235, 120.0, "atlas");
        }
        "pot" => {
            b.mat("clay").vary().lathe(
                &[(0.0, 0.0), (0.045, 0.0), (0.052, 0.006), (0.078, 0.05), (0.083, 0.08), (0.072, 0.115), (0.052, 0.135), (0.05, 0.146), (0.06, 0.158), (0.056, 0.161), (0.044, 0.148), (0.045, 0.134), (0.06, 0.11), (0.0, 0.09)],
                34, TAU);
            for s in [1.0f32, -1.0] {
                b.cable(&[vec3(s * 0.054, 0.142, 0.0), vec3(s * 0.082, 0.14, 0.0), vec3(s * 0.09, 0.115, 0.0), vec3(s * 0.077, 0.094, 0.0)], 0.0075, 9);
            }
        }
        "scope" => {
            b.scan("bolt_action_rifle_7_62", &["_scope"], 4000, t(0.0, 0.0, 0.0));
        }
        "sight" => {
            b.at(t(0.0, 0.0, 0.0), |b| super::weapons::red_dot(b, 0.001, 0.0));
        }
        "suppressor" if made(name) => heap(b, name, 0.0, vec3(0.1, 0.021, 0.021)),
        "suppressor" => b.mat("gunmetal").at(t(0.0, 0.021, 0.0) * rx(-90.0), |b| {
            b.lathe(
                &[(0.0, -0.1), (0.009, -0.1), (0.0115, -0.098), (0.0115, -0.085), (0.0185, -0.083), (0.0205, -0.079), (0.0205, -0.058), (0.019, -0.056), (0.019, -0.05), (0.021, -0.047), (0.021, 0.082),
                  (0.019, 0.085), (0.019, 0.089), (0.0205, 0.091), (0.0205, 0.097), (0.0175, 0.101), (0.0065, 0.101), (0.0055, 0.08), (0.0, 0.08)],
                30, TAU);
        }).drop(),
        "oilcan" => {
            b.scan("small_oil_can_01", &[], 4500, t(0.0, 0.0, 0.0));
        }
        "tin" => {
            b.scan("oil_tin", &[], 2200, t(0.0, 0.0, 0.0));
        }
        "fuel" => {
            b.scan("plastic_jerrycan", &[], 4000, t(0.0, 0.0, 0.0));
        }
        "rod" => {
            for (i, (x, z)) in [(-0.026f32, 0.0f32), (0.026, 0.0), (0.0, -0.042)].into_iter().enumerate() {
                b.at(t(x, 0.0, z), |b| {
                    b.mat("titanium").lathe(&[(0.0, 0.0), (0.018, 0.0), (0.021, 0.004), (0.021, 0.03), (0.0165, 0.034), (0.0165, 0.04)], 24, TAU);
                    b.mat("glow_green").cyl_y([0.0, 0.036, 0.0], 0.012, 0.11, 18);
                    b.mat("steel").lathe(&[(0.0165, 0.14), (0.0165, 0.146), (0.021, 0.15), (0.021, 0.18), (0.015, 0.186), (0.0, 0.186)], 24, TAU);
                    for k in 0..4 {
                        let d = Vec2::from_angle(k as f32 * PI / 2.0 + i as f32) * 0.0155;
                        b.cyl_y([d.x, 0.034, d.y], 0.0018, 0.112, 8);
                    }
                });
            }
        }
        "rocket" if made(name) => b.scan_fit(name, &[], 1800, ry(0.0), vec3(0.04, 0.034, 0.0), vec3(0.17, 0.034, 0.0485)).drop(),
        "rocket" => lying(b, vec3(-0.12, 0.05, 0.0), 90.0, |b| {
            b.mat("paint_olive").lathe(&[(0.0, 0.0), (0.017, 0.0), (0.019, 0.004), (0.019, 0.1), (0.034, 0.13), (0.045, 0.16), (0.0465, 0.19), (0.04, 0.23), (0.02, 0.29), (0.0095, 0.305)], 32, TAU);
            b.mat("paint_yellow").lathe(&[(0.0465, 0.172), (0.0472, 0.173), (0.0472, 0.187), (0.0465, 0.188)], 32, TAU);
            b.mat("steel").lathe(&[(0.01, 0.303), (0.01, 0.318), (0.0065, 0.326), (0.0, 0.327)], 20, TAU);
            b.mat("steel_dark");
            for k in 0..4 {
                b.at(ry(45.0 + 90.0 * k as f32), |b| {
                    b.extrude(&[vec2(0.018, 0.004), vec2(0.048, -0.012), vec2(0.048, 0.03), vec2(0.018, 0.062)], 0.0022, 0.0005);
                });
            }
        }),
        "bandage" => {
            b.scan("medical_tape", &[], 1200, t(-0.035, 0.0, 0.03) * ry(20.0));
            b.mat("linen").vary().at(t(0.022, 0.0, -0.01), |b| {
                b.lathe(&[(0.007, 0.001), (0.026, 0.0), (0.0275, 0.0015), (0.0275, 0.0685), (0.026, 0.07), (0.007, 0.069)], 30, TAU);
                for (i, r) in [0.012f32, 0.0165, 0.021].into_iter().enumerate() {
                    b.torus(vec3(0.0, 0.0695, 0.0), Vec3::Y, r, 0.0012, 26 + 4 * i as u32, 5);
                }
                tongue(b, vec3(0.0275, 0.0, 0.0), 0.055, 0.069);
            });
        }
        "injector" => {
            for (i, m) in ["glow_green", "glow_green"].into_iter().enumerate() {
                b.at(t(0.0, 0.011, 0.022 - 0.044 * i as f32) * ry(12.0 - 30.0 * i as f32) * rz(90.0), |b| {
                    b.mat("composite_white").lathe(&[(0.0, -0.062), (0.0085, -0.062), (0.0105, -0.06), (0.0105, -0.03), (0.0092, -0.027)], 24, TAU);
                    b.mat(m).cyl_y([0.0, -0.03, 0.0], 0.0068, 0.046, 18);
                    b.mat("composite_white").lathe(&[(0.0092, 0.012), (0.0105, 0.015), (0.0105, 0.034), (0.0075, 0.042), (0.004, 0.044)], 24, TAU);
                    b.mat("steel_bright").cyl(vec3(0.0, 0.043, 0.0), vec3(0.0, 0.066, 0.0), 0.0011, 0.0004, 8);
                    for k in 0..3 {
                        let d = Vec2::from_angle(k as f32 * TAU / 3.0) * 0.0088;
                        b.mat("composite_dark").cyl_y([d.x, -0.03, d.y], 0.0016, 0.046, 8);
                    }
                    b.mat("plastic_red").cyl(vec3(0.0, -0.069, 0.0), vec3(0.0, -0.061, 0.0), 0.0062, 0.0066, 18);
                });
            }
        }
        "spring" => {
            for (z, r, h, n, turn) in [(-0.018f32, 0.0165f32, 0.085f32, 9.0f32, 82.0f32), (0.024, 0.0115, 0.06, 11.0, 104.0)] {
                lying(b, vec3(-h * 0.5, r + 0.002, z), turn, |b| {
                    let steps = (n * 18.0) as i32;
                    let path: Vec<Vec3> = (0..=steps)
                        .map(|i| {
                            let f = i as f32 / steps as f32;
                            // The end coils lie flat.
                            let y = h * ((f - 0.08) / 0.84).clamp(0.0, 1.0) + (f * n).min(1.0) * 0.002 - ((1.0 - f) * n).min(1.0) * 0.002;
                            vec3((f * n * TAU).cos() * r, y, (f * n * TAU).sin() * r)
                        })
                        .collect();
                    b.mat("steel").tube(&path, r * 0.13, 8);
                });
            }
        }
        "bearing" if made(name) => heap(b, name, 0.0, vec3(0.05, 0.022, 0.05)),
        "bearing" => {
            for (p, s, tilt) in [(vec3(-0.012, 0.011, 0.0), 1.0f32, 0.0f32), (vec3(0.042, 0.03, 0.012), 0.72, 68.0)] {
                b.at(t(p.x, p.y, p.z) * rz(tilt) * glam::Affine3A::from_scale(Vec3::splat(s)), |b| {
                    b.mat("steel_bright").lathe(&[(0.034, -0.01), (0.039, -0.01), (0.04, -0.009), (0.04, 0.009), (0.039, 0.01), (0.034, 0.01), (0.0325, 0.0), (0.034, -0.01)], 40, TAU);
                    b.lathe(&[(0.016, -0.01), (0.021, -0.01), (0.0225, 0.0), (0.021, 0.01), (0.016, 0.01), (0.015, 0.009), (0.015, -0.009), (0.016, -0.01)], 32, TAU);
                    b.mat("brass").torus(Vec3::ZERO, Vec3::Y, 0.0275, 0.0028, 32, 6);
                    b.mat("steel");
                    for k in 0..10 {
                        let d = Vec2::from_angle(k as f32 * TAU / 10.0) * 0.0275;
                        b.sphere(vec3(d.x, 0.0, d.y), Vec3::splat(0.0062), 12);
                    }
                });
            }
        }
        "motor" if made(name) => heap(b, name, 0.0, vec3(0.1, 0.055, 0.065)),
        "motor" => {
            b.at(t(0.0, 0.052, 0.0) * rz(-90.0), |b| {
                b.mat("paint_grey").vary().lathe(&[(0.0, -0.062), (0.03, -0.062), (0.041, -0.056), (0.043, -0.05), (0.043, 0.05), (0.041, 0.056), (0.022, 0.062), (0.02, 0.07), (0.0, 0.07)], 36, TAU);
                b.mat("steel_dark");
                for k in 0..20 {
                    b.at(ry(18.0 * k as f32), |b| {
                        b.cube(vec3(0.0455, 0.0, 0.0), vec3(0.0035, 0.044, 0.0014), 0.0006);
                    });
                }
                b.mat("steel_bright").cyl(vec3(0.0, 0.068, 0.0), vec3(0.0, 0.098, 0.0), 0.007, 0.007, 18);
                b.mat("copper").torus(vec3(0.0, -0.058, 0.0), Vec3::Y, 0.034, 0.004, 28, 8);
            });
            b.mat("steel_dark").bx([-0.045, 0.0, -0.034], [0.045, 0.006, 0.034], 0.0015);
            for x in [-0.032f32, 0.032] {
                b.bx([x - 0.005, 0.004, -0.022], [x + 0.005, 0.016, 0.022], 0.001);
            }
            b.mat("plastic_black").bx([-0.02, 0.09, -0.014], [0.018, 0.106, 0.014], 0.002);
            for (i, m) in ["plastic_red", "plastic_black", "plastic_yellow"].into_iter().enumerate() {
                let z = 0.007 * (i as f32 - 1.0);
                b.mat(m).cable(&[vec3(-0.018, 0.099, z), vec3(-0.05, 0.1, z * 2.0), vec3(-0.075, 0.05, z * 3.0 + 0.01), vec3(-0.085, 0.004, z * 4.0 + 0.02)], 0.0022, 7);
            }
        }
        "tool_head" if made("item_tool_head") => heap(b, "item_tool_head", 0.0, vec3(0.08, 0.025, 0.08)),
        "tool_head" => {
            // Axe head with its eye, edge ground bright
            b.at(t(0.0, 0.0155, 0.0) * rx(-90.0), |b| {
                let poly = [vec2(-0.05, -0.02), vec2(0.0, -0.022), vec2(0.035, -0.036), vec2(0.066, -0.052), vec2(0.078, 0.0), vec2(0.064, 0.05), vec2(0.035, 0.034), vec2(0.0, 0.022), vec2(-0.05, 0.02)];
                let half = |p: Vec2| if p.x > 0.06 { 0.0004 } else { 0.0155 - 0.0085 * (p.x / 0.035).max(0.0) };
                b.mat("steel_dark").vary().blade(&poly, half);
                b.mat("steel_bright").blade(&[vec2(0.052, -0.0455), vec2(0.0665, -0.0525), vec2(0.0785, 0.0), vec2(0.0645, 0.0505), vec2(0.051, 0.043), vec2(0.06, 0.0)], |p| if p.x > 0.062 { 0.0005 } else { 0.0049 });
                b.mat("plastic_black").cube(vec3(-0.012, 0.0, 0.0), vec3(0.013, 0.0226, 0.0082), 0.004);
            });
        }
        "receiver" if made("item_receiver") => heap(b, "item_receiver", 0.0, vec3(0.06, 0.03, 0.105)),
        "receiver" => {
            b.at(t(0.0, 0.017, 0.0) * rz(90.0) * ry(90.0), |b| {
                b.mat("gunmetal").vary().extrude(&[vec2(-0.1, 0.0), vec2(0.02, -0.004), vec2(0.024, -0.02), vec2(0.075, -0.026), vec2(0.08, 0.0), vec2(0.105, 0.004), vec2(0.105, 0.05), vec2(-0.09, 0.05), vec2(-0.1, 0.035)], 0.032, 0.004);
                b.mat("plastic_black").cube(vec3(0.03, 0.03, 0.0162), vec3(0.034, 0.009, 0.0005), 0.0003);
                b.mat("steel_bright").cube(vec3(0.026, 0.03, 0.0166), vec3(0.024, 0.007, 0.0005), 0.0003);
                b.mat("steel");
                for (x, y) in [(-0.075f32, 0.012f32), (-0.03, 0.008), (0.012, 0.01), (0.092, 0.018)] {
                    b.cyl(vec3(x, y, -0.0172), vec3(x, y, 0.0172), 0.0042, 0.0042, 14);
                }
            });
        }
        "blade" if made("item_blade") => b.scan_in("item_blade", &[], 1200, ry(-20.0), vec3(0.0, 0.02, 0.0), vec3(0.14, 0.02, 0.08)).drop(),
        "blade" => b.mat("steel").vary().at(t(0.0, 0.004, 0.0) * ry(25.0) * rx(-90.0), |b| {
            b.blade(&[vec2(-0.13, -0.008), vec2(-0.06, -0.008), vec2(-0.055, -0.02), vec2(0.1, -0.021), vec2(0.155, 0.006), vec2(0.13, 0.016), vec2(-0.055, 0.017), vec2(-0.06, 0.007), vec2(-0.13, 0.007)], |p| {
                if p.y < -0.018 || p.x > 0.14 { 0.0003 } else { 0.0028 }
            });
        }).drop(),
        "pipe" if made(name) => heap(b, name, 90.0, vec3(0.12, 0.06, 0.13)),
        "pipe" => {
            for (i, (x, y, l)) in [(-0.028f32, 0.0195f32, 0.17f32), (0.016, 0.0195, 0.15), (-0.006, 0.0535, 0.16)].into_iter().enumerate() {
                b.mat(["steel", "rust", "steel_dark"][i]).vary().pipe(vec3(x, y, l), vec3(x + 0.004, y, -l), 0.0192, 0.0032, 24);
            }
        }
        "barrel" => {
            for (x, r, l) in [(-0.016f32, 0.0115f32, 0.2f32), (0.018, 0.0088, 0.17)] {
                b.mat("gunmetal").at(t(x, r * 1.5, 0.0) * rx(-90.0), |b| {
                    b.lathe(&[(0.0, -l), (r * 1.5, -l), (r * 1.5, -l * 0.72), (r * 1.1, -l * 0.6), (r, l * 0.8), (r, l), (r * 0.55, l), (r * 0.45, l * 0.93), (0.0, l * 0.93)], 28, TAU);
                    b.mat("steel_bright").lathe(&[(r * 1.02, l * 0.86), (r * 1.08, l * 0.862), (r * 1.08, l * 0.97), (r * 1.02, l * 0.972)], 28, TAU);
                });
            }
        }
        "grip" => {
            b.at(t(0.0, 0.017, 0.0) * rz(90.0), |b| super::weapons::pistol_grip(b, "plastic_olive", 0.031, 0.11));
        }
        "glass" => {
            for (i, (x, z, turn)) in [(0.0f32, 0.0f32, 12.0f32), (0.02, 0.015, -24.0), (-0.03, 0.03, 48.0)].into_iter().enumerate() {
                b.mat("glass_green").at(t(x, 0.003 + 0.0055 * i as f32, z) * ry(turn) * rx(-90.0), |b| {
                    let k = 1.0 - 0.22 * i as f32;
                    let poly = [vec2(-0.1, -0.06), vec2(0.06, -0.07), vec2(0.105, 0.012), vec2(0.03, 0.075), vec2(-0.05, 0.04)].map(|p| p * k);
                    b.extrude(&poly, 0.0045, 0.0006);
                });
            }
        }
        "lens" => {
            b.at(t(0.0, 0.034, 0.0) * rx(-62.0), |b| {
                b.mat("steel_dark").lathe(&[(0.03, -0.006), (0.036, -0.006), (0.037, 0.0), (0.036, 0.007), (0.032, 0.007), (0.031, 0.001)], 40, TAU);
                b.mat("lens").lathe(&[(0.0315, 0.0), (0.024, 0.0045), (0.012, 0.0075), (0.0, 0.0085)], 40, TAU);
                b.mat("lens").at(rx(180.0), |b| {
                    b.lathe(&[(0.0315, 0.0), (0.0, 0.003)], 40, TAU);
                });
            });
            b.mat("wood").vary().bx([-0.045, 0.0, -0.012], [0.045, 0.01, 0.02], 0.003);
        }
        "plastic" if made("item_plastic") => heap(b, "item_plastic", 0.0, vec3(0.11, 0.045, 0.11)),
        "plastic" => {
            for (i, (m, x, z, turn)) in [("plastic_white", -0.03f32, 0.0f32, 20.0f32), ("plastic_blue", 0.045, 0.02, -35.0), ("plastic_red", 0.0, -0.045, 75.0), ("plastic_grey", 0.01, 0.05, 130.0)].into_iter().enumerate() {
                b.mat(m).vary().at(t(x, 0.012 + 0.006 * i as f32, z) * ry(turn) * rz(8.0 - 5.0 * i as f32), |b| {
                    // Broken pieces of casings: a curved sheet with ribs
                    let shape = |lift: f32| move |u: f32, v: f32| {
                        let (x, z) = ((u - 0.5) * 0.12, (v - 0.5) * 0.075);
                        vec3(x + 0.012 * (v * 9.0).sin() * (u - 0.5), 0.012 * (u * PI).sin() + lift, z + 0.008 * (u * 11.0).sin() * (v - 0.5))
                    };
                    b.sheet(9, 5, vec2(0.12, 0.075), shape(0.0));
                    let under = shape(-0.0024);
                    b.sheet(9, 5, vec2(0.12, 0.075), move |u, v| under(1.0 - u, v));
                    b.cube(vec3(0.0, 0.006, 0.0), vec3(0.0011, 0.008, 0.03), 0.0004);
                });
            }
        }
        "heatsink" => {
            b.mat("steel_bright").vary().bx([-0.05, 0.0, -0.045], [0.05, 0.007, 0.045], 0.001);
            for i in 0..15 {
                b.cube(vec3(-0.047 + 0.0067 * i as f32, 0.027, 0.0), vec3(0.0011, 0.022, 0.045), 0.0003);
            }
            b.mat("copper");
            for z in [-0.022f32, 0.022] {
                b.cable(&[vec3(-0.058, 0.012, z), vec3(-0.06, 0.036, z), vec3(-0.03, 0.041, z), vec3(0.03, 0.041, z), vec3(0.06, 0.036, z), vec3(0.058, 0.012, z)], 0.0036, 9);
            }
        }
        "haft" if made("item_haft") => b.scan_in("item_haft", &[], 1800, ry(93.5) * rx(5.7) * rz(-45.8), vec3(0.0, 0.022, 0.03), vec3(0.115, 0.022, 0.18)).drop(),
        "haft" => {
            b.at(t(0.0, 0.019, 0.03) * ry(28.0), |b| {
                b.mat("wood_handle").vary().at(rx(-90.0), |b| {
                    b.lathe(&[(0.0, -0.2), (0.016, -0.2), (0.0185, -0.196), (0.0185, -0.18), (0.0145, -0.15), (0.0135, -0.05), (0.0155, 0.06), (0.0145, 0.15), (0.0125, 0.2), (0.0, 0.202)], 22, TAU);
                });
                super::weapons::bandage(b, "leather", |_| 0.0148, 0.17, 0.06, 0.018, 8.0);
            });
        }
        "hide" if made("item_hide") => heap(b, "item_hide", 0.0, vec3(0.14, 0.04, 0.115)),
        "hide" => hide(b),
        "fiber" => {
            for i in 0..46 {
                let a = b.rng.range(0.0, TAU);
                let r = b.rng.range(0.0, 0.021f32);
                let (x, y) = (a.cos() * r, 0.024 + a.sin() * r);
                let (fx, fy) = (b.rng.range(-0.035, 0.035), b.rng.range(-0.012, 0.02));
                let l = b.rng.range(0.1, 0.14);
                b.mat(if i % 3 == 0 { "wood_white" } else { "straw" });
                b.tube_r(&[vec3(x + fx, (y + fy).max(0.002), l), vec3(x * 0.6, y * 0.8 + 0.005, 0.0), vec3(x - fx * 0.8, (y - fy).max(0.002), -l)], &[0.0009, 0.0021, 0.0008], 5);
            }
            b.mat("rope").wrap(vec3(0.0, 0.024, 0.01), vec3(0.0, 0.024, -0.01), 0.0185, 0.0022, 5);
        }
        "rope" => {
            b.mat("rope");
            for i in 0..9 {
                let (r, y) = (0.062 + 0.0095 * (i % 3) as f32, 0.006 + 0.0095 * (i / 3) as f32);
                let tilt = b.rng.range(-0.05, 0.05);
                b.torus(vec3(0.0, y, 0.0), vec3(tilt, 1.0, -tilt), r, 0.0056, 44, 8);
            }
            for a in [0.6f32, 2.6] {
                b.torus(vec3(a.cos() * 0.0715, 0.0155, a.sin() * 0.0715), vec3(-a.sin(), 0.1, a.cos()), 0.0215, 0.0048, 22, 7);
            }
            b.cable(&[vec3(0.07, 0.03, 0.01), vec3(0.08, 0.034, 0.05), vec3(0.11, 0.012, 0.085), vec3(0.15, 0.006, 0.08)], 0.0056, 8);
        }
        "root" => {
            for (x, z, turn) in [(-0.035f32, 0.0f32, 10.0f32), (0.035, 0.015, 60.0)] {
                b.at(t(x, 0.03, z) * ry(turn) * rx(90.0), |b| {
                    b.scan_in("sweet_potato", &[], 900, ry(0.0), Vec3::ZERO, Vec3::splat(0.06));
                });
            }
        }
        "fruit" => {
            b.scan_in("food_pomegranate_01", &[], 1800, ry(20.0), vec3(0.0, 0.045, 0.0), Vec3::splat(0.045));
        }
        "coconut" if made("item_coconut") => heap(b, "item_coconut", 0.0, vec3(0.063, 0.064, 0.063)),
        "coconut" => {
            b.mat("fur_brown").vary();
            b.mat("bark_palm").sphere(vec3(0.0, 0.062, 0.0), vec3(0.06, 0.064, 0.06), 28);
            b.mat("rubber");
            for k in 0..3 {
                let d = Vec2::from_angle(k as f32 * TAU / 3.0) * 0.016;
                b.sphere(vec3(d.x, 0.1195 - 0.001, d.y), vec3(0.0062, 0.003, 0.0062), 10);
            }
        }
        "egg" if made("item_egg") => heap(b, "item_egg", 0.0, vec3(0.05, 0.022, 0.05)),
        "egg" => {
            for (i, (x, z)) in [(0.0f32, 0.0f32), (0.042, 0.02), (0.012, 0.045)].into_iter().enumerate() {
                b.mat("egg").at(t(x, 0.0185, z) * ry(80.0 * i as f32) * rz(78.0), |b| {
                    b.lathe(&(0..=16).map(|k| k as f32 / 16.0 * PI).map(|a| (a.sin().max(0.0) * 0.0185 * (1.0 + 0.12 * a.cos()), -a.cos() * 0.0245)).collect::<Vec<_>>(), 24, TAU);
                });
            }
        }
        "brick" if made(name) => heap(b, name, 0.0, vec3(0.11, 0.065, 0.11)),
        "brick" => {
            for (x, y, z, turn) in [(-0.055f32, 0.0f32, 0.0f32, 88.0f32), (0.056, 0.0, 0.004, 93.0), (0.0, 0.066, 0.0, 6.0)] {
                b.mat("brick_clay").vary().at(t(x, y + 0.0325, z) * ry(turn), |b| {
                    b.rough_plank(Vec3::ZERO, vec3(0.108, 0.0322, 0.05), 0.0014);
                });
            }
        }
        "clay" if made("item_clay") => heap(b, "item_clay", 0.0, vec3(0.085, 0.045, 0.085)),
        "clay" => {
            for (p, r) in [(vec3(-0.03, 0.045, 0.0), 0.056f32), (vec3(0.055, 0.032, 0.02), 0.04), (vec3(0.012, 0.028, 0.065), 0.034)] {
                lump(b, "clay", p, r, 0.16, 26.0);
            }
        }
        "coal" if made("item_coal") => heap(b, "item_coal", 0.0, vec3(0.085, 0.055, 0.085)),
        "coal" => {
            for (p, r) in [(vec3(-0.035, 0.036, 0.0), 0.046f32), (vec3(0.045, 0.03, 0.01), 0.038), (vec3(0.0, 0.024, 0.055), 0.03), (vec3(0.012, 0.075, 0.008), 0.034)] {
                lump(b, "ore_coal", p, r, 0.24, 24.0);
            }
        }
        "ore_copper" if made("item_ore_copper") => heap(b, "item_ore_copper", 0.0, vec3(0.11, 0.055, 0.11)),
        "ore_copper" => ore(b, "rock", "ore_copper"),
        "ore_tin" if made("item_ore_tin") => heap(b, "item_ore_tin", 0.0, vec3(0.1, 0.07, 0.1)),
        "ore_tin" => ore(b, "rock_brown", "steel_bright"),
        "ore_iron" if made("item_ore_iron") => heap(b, "item_ore_iron", 0.0, vec3(0.11, 0.065, 0.11)),
        "ore_iron" => ore(b, "rock_red", "ore_iron"),
        "ore_titanium" if made("item_ore_titanium") => heap(b, "item_ore_titanium", 0.0, vec3(0.11, 0.07, 0.11)),
        "ore_titanium" => ore(b, "rock_dark", "ore_titanium"),
        "ore_lithium" if made("item_ore_lithium") => heap(b, "item_ore_lithium", 0.0, vec3(0.1, 0.075, 0.1)),
        "ore_lithium" => ore(b, "rock", "crystal_pink"),
        "ore_uranium" if made("item_ore_uranium") => heap(b, "item_ore_uranium", 0.0, vec3(0.105, 0.08, 0.105)),
        "ore_uranium" => ore(b, "rock_dark", "glow_green"),
        "ingot_copper" | "ingot_bronze" | "ingot_iron" if made(name) => b.scan_fit(name, &[], 2500, ry(0.0), vec3(0.0, 0.044, 0.0), vec3(0.072, 0.044, 0.097)).drop(),
        "ingot_copper" => ingots(b, "copper"),
        "ingot_bronze" => ingots(b, "brass"),
        "ingot_iron" => ingots(b, "iron_raw"),
        "cement" => {
            b.scan("cement_bag", &[], 800, t(0.0, 0.0, 0.0) * glam::Affine3A::from_scale(Vec3::splat(0.5)));
        }
        "book" => {
            b.scan("binder_notebook", &["closed"], 4000, t(0.0, 0.0, 0.0));
        }
        "feather" => {
            for (x, z, turn, s) in [(0.0f32, 0.0f32, 20.0f32, 1.0f32), (0.03, 0.018, -18.0, 0.82), (-0.02, 0.03, 55.0, 0.7)] {
                b.at(t(x, 0.004 + 0.003 * s, z) * ry(turn) * glam::Affine3A::from_scale(Vec3::splat(s)), feather);
            }
        }
        "meter" => {
            b.scan("retro_multimeter", &["!cables"], 1900, rx(-90.0) * rx(68.0));
        }
        _ => return false,
    }
    true
}

/// A made model, turned by `turn` degrees, as large as fits into the half size `h`, on the ground.
fn heap(b: &mut B, id: &str, turn: f32, h: Vec3) {
    b.scan_in(id, &[], 2500, ry(turn), Vec3::Y * h.y, h);
}

impl B {
    /// Ends a chain in a match arm.
    pub fn drop(&mut self) {}
}

/// Runs `f` with y turned into a horizontal direction, `turn` degrees from -z.
pub fn lying(b: &mut B, at: Vec3, turn: f32, f: impl FnOnce(&mut B)) {
    b.at(t(at.x, at.y, at.z) * ry(-turn) * rx(-90.0), f);
}

/// Label bent around an upright cylinder, facing the viewer.
pub fn around(b: &mut B, r: f32, y0: f32, y1: f32, degrees: f32, name: &str) {
    let n = 14;
    let q = label(name);
    b.mat("label").at(ry(20.0), |b| {
        let at = |i: i32, y: f32| {
            let a = (i as f32 / n as f32 - 0.5) * degrees.to_radians();
            vec3(a.sin() * r, y, a.cos() * r)
        };
        let u = |i: i32| q[0] + q[2] * i as f32 / n as f32;
        for i in 0..n {
            b.card([at(i, y0), at(i + 1, y0), at(i + 1, y1), at(i, y1)], [vec2(u(i), q[1] + q[3]), vec2(u(i + 1), q[1] + q[3]), vec2(u(i + 1), q[1]), vec2(u(i), q[1])], None);
        }
    });
}

/// Cartridge standing on its base.
fn round(b: &mut B, p: Vec3, r: f32, case: f32, bullet: f32) {
    b.at(t(p.x, p.y, p.z), |b| {
        let neck = if case > 0.03 { 0.62 } else { 0.97 };
        b.mat("brass").lathe(
            &[(0.0, 0.0), (r * 0.98, 0.0), (r * 1.04, 0.0006), (r * 1.04, 0.0014), (r * 0.84, 0.002), (r * 0.84, 0.003), (r, 0.0038), (r * 0.97, case * 0.78), (r * neck, case * 0.88), (r * neck, case)],
            20, TAU);
        let q = r * neck * 0.94;
        b.mat("copper").lathe(&[(q, case - 0.001), (q, case + bullet * 0.35), (q * 0.82, case + bullet * 0.65), (q * 0.45, case + bullet * 0.92), (0.0, case + bullet)], 20, TAU);
    });
}

fn shell(b: &mut B, p: Vec3) {
    b.at(t(p.x, p.y, p.z), |b| {
        b.mat("brass").lathe(&[(0.0, 0.0), (0.0108, 0.0), (0.0112, 0.0008), (0.0112, 0.002), (0.0102, 0.0028), (0.0102, 0.0165), (0.0098, 0.017)], 22, TAU);
        b.mat("plastic_red").lathe(&[(0.0098, 0.016), (0.0098, 0.061), (0.009, 0.064), (0.0065, 0.0645), (0.0055, 0.0625), (0.0, 0.0622)], 22, TAU);
    });
}

fn carton(b: &mut B, mat: &str, h: Vec3) {
    b.mat(mat).vary().bx([-h.x, 0.0, -h.z], [h.x, h.y * 1.35, h.z], 0.0015);
    b.vary().bx([-h.x - 0.001, h.y * 1.1, -h.z - 0.001], [h.x + 0.001, h.y * 2.0, h.z + 0.001], 0.0018);
    b.mat("label").at(t(0.0, h.y * 2.0 + 0.0003, 0.0) * rx(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(h.x * 0.82, 0.0, 0.0), vec3(0.0, h.x * 0.41, 0.0), label("number"));
    });
}

fn nails(b: &mut B) {
    for i in 0..26 {
        let a = b.rng.range(0.0, TAU);
        let r = b.rng.range(0.0, 0.028f32);
        let (x, z) = (a.cos() * r, a.sin() * r * 0.8);
        let y = 0.002 + 0.016 * b.rng.range(0.0, 1.0f32) * (1.0 - r / 0.034);
        let (turn, tilt) = (b.rng.range(0.0, 180.0), b.rng.range(-9.0, 9.0) * (y / 0.018).min(1.0));
        b.mat(["steel", "iron_raw", "steel_dark"][i % 3]).at(t(x, y, z) * ry(turn) * rz(90.0 + tilt), |b| {
            b.lathe(&[(0.0, -0.0305), (0.0042, -0.0305), (0.0044, -0.0295), (0.0016, -0.0282), (0.0015, 0.026), (0.0, 0.031)], 9, TAU);
        });
    }
}

/// Loose end of a rolled up band on the ground.
fn tongue(b: &mut B, from: Vec3, l: f32, w: f32) {
    let at = move |u: f32, v: f32| from + vec3(-0.0012 + 0.004 * (u * 7.0).sin() * u, v * w, u * l);
    b.sheet(8, 2, vec2(l, w), at);
    b.sheet(8, 2, vec2(l, w), move |u, v| at(1.0 - u, v) - Vec3::X * 0.0008);
}

/// Folded skin with the fur side out.
fn hide(b: &mut B) {
    for i in 0..3 {
        let (w, d) = (0.13 - 0.006 * i as f32, 0.095 - 0.004 * i as f32);
        let turn = b.rng.range(-7.0, 7.0);
        b.mat(if i == 2 { "leather_tan" } else { "leather" }).vary().at(t(0.0, 0.021 * i as f32, 0.0) * ry(turn), |b| {
            let n = 12;
            // Side view of the fold, swept across with an uneven rim
            let line: Vec<Vec2> = (0..=n)
                .map(|k| k as f32 / n as f32)
                .map(|f| if f < 0.42 { vec2(d - f / 0.42 * 2.0 * d, 0.0045) } else if f < 0.58 { let a = (f - 0.42) / 0.16 * PI; vec2(-d - 0.0085 * a.sin(), 0.011 - 0.0065 * a.cos()) } else { vec2(-d + (f - 0.58) / 0.42 * 2.0 * d, 0.0175) })
                .collect();
            let rings: Vec<Vec<Vec3>> = (0..=n)
                .map(|k| {
                    let tangent = (line[(k + 1).min(n)] - line[k.saturating_sub(1)]).normalize();
                    let up = vec2(tangent.y, -tangent.x) * 0.0032;
                    let edge = w * (1.0 + 0.05 * (k as f32 * 1.7 + i as f32).sin());
                    [(-1.0f32, 1.0f32), (-0.4, 1.35), (0.4, 1.35), (1.0, 1.0), (1.0, -1.0), (-1.0, -1.0)].iter().map(|&(x, s)| vec3(x * edge, line[k].y + up.y * s, line[k].x + up.x * s)).collect()
                })
                .collect();
            b.loft(&rings, true, true, 50.0);
        });
    }
    b.mat("rope").cable(&[vec3(0.02, 0.0, 0.1), vec3(0.021, 0.035, 0.103), vec3(0.02, 0.069, 0.06), vec3(0.018, 0.069, -0.06), vec3(0.02, 0.035, -0.112), vec3(0.02, 0.0, -0.1)], 0.0035, 8);
}

/// Uneven lump; `rough` is the share of the radius by which it varies.
pub fn lump(b: &mut B, mat: &str, p: Vec3, r: f32, rough: f32, crease: f32) {
    let seed = b.rng.range(0.0, 90.0);
    let rings: Vec<Vec<Vec3>> = (0..=9)
        .map(|i| {
            let a = (i as f32 / 9.0).clamp(0.02, 0.98) * PI;
            (0..14)
                .map(|k| {
                    let o = k as f32 / 14.0 * TAU;
                    let d = vec3(a.sin() * o.cos(), a.cos(), a.sin() * o.sin());
                    let q = 1.0 + rough * (crate::noise::fbm(d * 1.9 + Vec3::splat(seed), 3, 0, 11) - 0.5) * 2.0;
                    p + d * r * q * vec3(1.0, 0.85, 1.0)
                })
                .collect()
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, crease);
}

/// Three stones with the metal showing on their upper sides.
fn ore(b: &mut B, stone: &str, metal: &str) {
    for (i, (p, r)) in [(vec3(-0.045, 0.05, 0.0), 0.066f32), (vec3(0.06, 0.036, 0.018), 0.048), (vec3(0.005, 0.03, 0.07), 0.04)].into_iter().enumerate() {
        lump(b, stone, p, r, 0.24, 32.0);
        for _ in 0..9 - 2 * i {
            let d = (b.rng.dir() + vec3(0.0, 0.55, 0.45)).normalize();
            let size = r * b.rng.range(0.16, 0.34);
            lump(b, metal, p + d * r * vec3(1.0, 0.85, 1.0) * 0.84, size, 0.2, 25.0);
        }
    }
}

pub fn ingots(b: &mut B, mat: &str) {
    for (p, turn) in [(vec3(-0.037, 0.0, 0.0), 2.0f32), (vec3(0.037, 0.0, 0.004), -3.0), (vec3(0.002, 0.0435, 0.0), 4.0)] {
        b.mat(mat).vary().at(t(p.x, p.y, p.z) * ry(turn), |b| {
            let ring = |z: f32, k: f32| -> Vec<Vec3> {
                [(-0.034f32, 0.002f32), (-0.032, 0.0), (0.032, 0.0), (0.034, 0.002), (0.0265, 0.0395), (0.0235, 0.042), (0.018, 0.0415), (0.0155, 0.0385), (-0.0155, 0.0385), (-0.018, 0.0415), (-0.0235, 0.042), (-0.0265, 0.0395)]
                    .iter()
                    .rev()
                    .map(|&(x, y)| vec3(x * k, 0.021 + (y - 0.021) * k, z))
                    .collect()
            };
            b.loft(&[ring(0.098, 0.88), ring(0.0955, 1.0), ring(-0.0955, 1.0), ring(-0.098, 0.88)], true, true, 30.0);
        });
    }
}

/// Quill along x with barbs parted here and there.
fn feather(b: &mut B) {
    let bend = |x: f32| 0.018 * (x / 0.1).powi(2);
    let spine: Vec<Vec3> = (0..=10).map(|i| -0.1 + 0.02 * i as f32).map(|x| vec3(x, 0.0, bend(x))).collect();
    b.mat("bone").tube_r(&spline(&spine, 1), &(0..=10).map(|i| 0.0017 - 0.00012 * i as f32).collect::<Vec<_>>(), 7);
    b.mat("feather");
    for i in 0..24 {
        let x = -0.058 + 0.0065 * i as f32;
        let w = 0.0165 * ((x + 0.075) / 0.18 * PI).sin().max(0.12).powf(0.6);
        for s in [1.0f32, -1.0] {
            let gap = if (i * 7 + (s as i32 + 1)) % 11 == 0 { 0.7 } else { 1.0 };
            let q = [vec3(x, 0.0004, bend(x)), vec3(x + 0.0072, 0.0004, bend(x + 0.0072)), vec3(x + 0.0165, 0.0012, bend(x) + s * w * gap), vec3(x + 0.0085, 0.0012, bend(x) + s * w * gap)];
            for flip in [false, true] {
                let mut p = q;
                if (s < 0.0) != flip {
                    p.reverse();
                }
                b.card(p, [Vec2::ZERO; 4], None);
            }
        }
    }
}
