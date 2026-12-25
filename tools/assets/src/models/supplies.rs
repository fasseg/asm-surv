//! Supplies that used to share a picture: what is told apart in the bag by its contents, not by its container.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Vec2, Vec3, vec2, vec3};

use super::finds::{around, lump, lying};
use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, t};
use crate::texgen::label;

pub fn build(b: &mut B, name: &str) -> bool {
    match name.strip_prefix("item_").unwrap_or("") {
        "berries" if made(name) => put(b, name, 2500, ry(0.0), [-0.065, 0.0, -0.065], [0.065, 0.06, 0.065]),
        "berries" => {
            b.at(Affine3A::from_scale(Vec3::splat(0.62)), berries);
        }
        "splint" if made("item_splint") => put(b, "item_splint", 1800, ry(118.0), [-0.13, 0.0, -0.17], [0.13, 0.055, 0.17]),
        "splint" => splint(b),
        "water" => {
            b.mat("water_clear").lathe(&[(0.0, 0.0), (0.034, 0.0), (0.04, 0.006), (0.04, 0.05), (0.037, 0.056), (0.037, 0.066), (0.04, 0.072), (0.04, 0.15), (0.034, 0.172), (0.0175, 0.2), (0.0165, 0.222)], 28, TAU);
            b.mat("plastic_blue").lathe(&[(0.0195, 0.214), (0.0195, 0.238), (0.018, 0.24), (0.0, 0.24)], 22, TAU);
            around(b, 0.0404, 0.085, 0.13, 170.0, "water");
        }
        "water_bag" if made(name) => put(b, name, 4800, ry(0.0), [-0.1, 0.0, -0.1], [0.1, 0.33, 0.1]),
        "water_bag" => water_bag(b),
        "water_dirty" => {
            // Murky, with a rag for a stopper
            b.mat("water_dirty").lathe(&[(0.0, 0.0), (0.036, 0.0), (0.041, 0.006), (0.041, 0.12)], 28, TAU);
            b.mat("glass_dusty").lathe(&[(0.041, 0.12), (0.041, 0.145), (0.034, 0.17), (0.0165, 0.2), (0.0155, 0.235), (0.018, 0.237), (0.018, 0.244)], 28, TAU);
            b.mat("burlap").vary().lathe(&[(0.0145, 0.238), (0.016, 0.25), (0.021, 0.262), (0.015, 0.275), (0.0, 0.278)], 12, TAU);
            b.mat("water_mud").lathe(&[(0.0, -0.0005), (0.0365, -0.0005), (0.0416, 0.006), (0.0416, 0.03)], 28, TAU);
        }
        "jerky" if made("item_jerky") => put(b, "item_jerky", 2500, ry(0.0), [-0.1, 0.0, -0.09], [0.1, 0.06, 0.09]),
        "jerky" => {
            for i in 0..5 {
                let (x, turn, l) = (-0.05 + 0.025 * i as f32, b.rng.range(-14.0, 14.0), b.rng.range(0.075, 0.1));
                let phase = b.rng.range(0.0, TAU);
                b.mat(if i % 2 == 0 { "jerky" } else { "meat_crust" }).at(t(x, 0.006 + 0.004 * (i % 2) as f32, 0.0) * ry(turn), |b| {
                    let rings: Vec<Vec<Vec3>> = (0..=12)
                        .map(|k| {
                            let f = k as f32 / 12.0 * 2.0 - 1.0;
                            let w = 0.0145 * (1.0 - f.powi(4)).max(0.05) * (1.0 + 0.18 * (f * 7.0 + phase).sin());
                            let y = 0.008 * (f * 4.0 + phase).sin().abs();
                            (0..10).rev().map(|j| (j as f32 / 10.0 * TAU).sin_cos()).map(|(s, c)| vec3(c * w, y + s * 0.0035, f * l)).collect()
                        })
                        .collect();
                    b.loft(&rings, true, true, 60.0);
                });
            }
        }
        "fat" if made(name) => put(b, name, 1500, ry(90.0), [-0.075, 0.0, -0.06], [0.075, 0.07, 0.06]),
        "fat" => {
            for (p, r) in [(vec3(-0.03, 0.036, 0.0), 0.05f32), (vec3(0.042, 0.028, 0.014), 0.038), (vec3(0.0, 0.022, 0.05), 0.03)] {
                lump(b, "fat", p, r, 0.16, 60.0);
            }
        }
        "egg_fried" if made(name) => put(b, name, 2200, ry(0.0), [-0.06, 0.0, -0.06], [0.06, 0.018, 0.06]),
        "egg_fried" => {
            let rings: Vec<Vec<Vec3>> = [(0.004f32, 0.0085f32), (0.3, 0.008), (0.72, 0.006), (0.95, 0.0035), (1.0, 0.001)]
                .into_iter()
                .map(|(k, y)| {
                    (0..28)
                        .map(|i| i as f32 / 28.0 * TAU)
                        .map(|a| (a, 0.056 * k * (1.0 + 0.1 * (a * 3.0).sin() + 0.06 * (a * 5.0 + 1.0).sin())))
                        .map(|(a, r)| vec3(a.cos() * r, y, a.sin() * r))
                        .collect()
                })
                .collect();
            b.mat("egg_white").loft(&rings, true, true, 70.0);
            b.mat("yolk").sphere(vec3(0.004, 0.007, -0.003), vec3(0.021, 0.013, 0.021), 24);
        }
        "stew" if made("item_stew") => put(b, "item_stew", 2400, ry(0.0), [-0.09, 0.0, -0.09], [0.12, 0.14, 0.09]),
        "stew" => {
            b.mat("clay").vary().lathe(
                &[(0.0, 0.0), (0.045, 0.0), (0.05, 0.005), (0.078, 0.045), (0.086, 0.075), (0.088, 0.08), (0.083, 0.081), (0.079, 0.07), (0.0, 0.069)], 34, TAU);
            b.mat("stew").cyl_y([0.0, 0.066, 0.0], 0.08, 0.0075, 30);
            for i in 0..11 {
                let d = Vec2::from_angle(i as f32 * 2.4) * 0.066 * (i as f32 / 11.0).sqrt();
                lump(b, ["meat_cooked", "carrot", "yolk"][i % 3], vec3(d.x, 0.073, d.y), 0.0105, 0.2, 40.0);
            }
            b.mat("wood_handle").cyl(vec3(0.03, 0.07, 0.0), vec3(0.115, 0.135, -0.03), 0.0055, 0.0065, 10);
        }
        "tea" if made(name) => put(b, name, 1800, ry(0.0), [-0.045, 0.0, -0.045], [0.07, 0.085, 0.045]),
        "tea" => {
            b.mat("clay").vary().lathe(&[(0.0, 0.0), (0.03, 0.0), (0.034, 0.004), (0.041, 0.05), (0.042, 0.078), (0.0395, 0.08), (0.038, 0.074), (0.0, 0.072)], 30, TAU);
            b.cable(&[vec3(0.04, 0.064, 0.0), vec3(0.064, 0.063, 0.0), vec3(0.067, 0.04, 0.0), vec3(0.054, 0.022, 0.0), vec3(0.037, 0.021, 0.0)], 0.0055, 9);
            b.mat("tea").cyl_y([0.0, 0.068, 0.0], 0.0385, 0.0062, 26);
            b.mat("aloe");
            for (x, z, turn) in [(0.008f32, 0.004f32, 20.0f32), (-0.012, 0.01, 130.0), (0.0, -0.014, 250.0)] {
                b.at(t(x, 0.0752, z) * ry(turn), |b| {
                    b.sphere(Vec3::ZERO, vec3(0.0115, 0.0011, 0.0048), 10);
                });
            }
        }
        "resin" => {
            for (p, r) in [(vec3(-0.026, 0.032, 0.0), 0.04f32), (vec3(0.034, 0.026, 0.012), 0.032), (vec3(0.002, 0.018, 0.042), 0.023), (vec3(0.004, 0.062, 0.004), 0.023)] {
                lump(b, "resin", p, r, 0.13, 70.0);
            }
        }
        "acid" if made(name) => put(b, name, 2500, ry(20.0), [-0.045, 0.0, -0.045], [0.045, 0.19, 0.045]),
        "acid" => {
            b.mat("glass_amber").lathe(&[(0.0, 0.0), (0.04, 0.0), (0.044, 0.005), (0.044, 0.115), (0.038, 0.135), (0.0165, 0.15), (0.0155, 0.165)], 30, TAU);
            b.mat("plastic_black").lathe(&[(0.0195, 0.16), (0.0195, 0.187), (0.017, 0.19), (0.0, 0.19)], 22, TAU);
            around(b, 0.0444, 0.035, 0.06, 190.0, "hazard");
            around(b, 0.0444, 0.062, 0.09, 110.0, "paper");
        }
        "iodine" if made(name) => put(b, name, 2200, ry(-15.0), [-0.045, 0.0, -0.03], [0.045, 0.094, 0.03]),
        "iodine" => {
            for (x, z, s) in [(-0.012f32, 0.0f32, 1.0f32), (0.032, 0.016, 0.8)] {
                b.at(t(x, 0.0, z) * glam::Affine3A::from_scale(Vec3::splat(s)), |b| {
                    b.mat("glass_amber").lathe(&[(0.0, 0.0), (0.019, 0.0), (0.021, 0.002), (0.021, 0.044), (0.017, 0.052), (0.009, 0.056), (0.009, 0.062)], 26, TAU);
                    b.mat("rubber").lathe(&[(0.0115, 0.058), (0.0115, 0.07), (0.008, 0.073), (0.0075, 0.088), (0.0, 0.094)], 20, TAU);
                    around(b, 0.0213, 0.01, 0.036, 170.0, "paper");
                });
            }
        }
        "charcoal_pills" if made(name) => put(b, name, 2500, ry(150.0), [-0.045, 0.0, -0.045], [0.045, 0.05, 0.045]),
        "charcoal_pills" => {
            // A tin with its lid beside it
            b.mat("steel").lathe(&[(0.0, 0.0), (0.036, 0.0), (0.038, 0.002), (0.038, 0.02), (0.0365, 0.02), (0.0365, 0.004), (0.0, 0.004)], 32, TAU);
            b.mat("steel").at(t(0.045, 0.012, 0.022) * rx(-14.0) * rz(-58.0), |b| {
                b.lathe(&[(0.0, 0.0), (0.0385, 0.0), (0.0395, 0.001), (0.0395, 0.007), (0.0382, 0.007), (0.0382, 0.0015), (0.0, 0.0015)], 32, TAU);
            });
            for i in 0..17 {
                let d = Vec2::from_angle(i as f32 * 2.4) * 0.03 * (i as f32 / 17.0).sqrt();
                let tilt = b.rng.range(-25.0, 25.0);
                b.mat("ore_coal").at(t(d.x, 0.015 + 0.003 * (i % 3) as f32, d.y) * rx(tilt) * rz(tilt * 0.7), |b| {
                    b.lathe(&[(0.0, -0.0028), (0.0062, -0.0024), (0.0072, -0.001), (0.0072, 0.001), (0.0062, 0.0024), (0.0, 0.0028)], 14, TAU);
                });
            }
        }
        "antiseptic" => {
            b.mat("plastic_white").lathe(&[(0.0, 0.0), (0.027, 0.0), (0.029, 0.002), (0.029, 0.09), (0.022, 0.1), (0.011, 0.104), (0.011, 0.114)], 28, TAU);
            b.mat("plastic_blue").lathe(&[(0.013, 0.11), (0.013, 0.124), (0.006, 0.128), (0.0055, 0.142), (0.0, 0.143)], 20, TAU);
            b.cyl(vec3(0.0, 0.137, 0.0), vec3(0.0, 0.134, 0.032), 0.005, 0.0035, 12);
            b.mat("plastic_blue").lathe(&[(0.0292, 0.018), (0.0294, 0.019), (0.0294, 0.03), (0.0292, 0.031)], 28, TAU);
            b.mat("label").at(ry(20.0), |b| {
                b.decal(vec3(0.0, 0.058, 0.0296), vec3(0.015, 0.0, 0.0), vec3(0.0, 0.015, 0.0), label("cross"));
            });
        }
        "stimulant" => injectors(b, "glow_red", "plastic_yellow"),
        "chelator" => injectors(b, "glow_orange", "plastic_black"),
        "nanites" => injectors(b, "glow_cyan", "plastic_blue"),
        "bandage_sterile" if made(name) => put(b, name, 2000, rx(-37.4), [-0.075, 0.0, -0.075], [0.075, 0.05, 0.075]),
        "bandage_sterile" => {
            // Sealed pouch with a red cross
            for (y, turn, s) in [(0.0f32, 8.0f32, 1.0f32), (0.017, -11.0, 0.94)] {
                b.at(t(0.0, y, 0.0) * ry(turn) * glam::Affine3A::from_scale(Vec3::splat(s)), |b| {
                    b.mat("wall_white").cube(vec3(0.0, 0.0085, 0.0), vec3(0.052, 0.0085, 0.038), 0.007);
                    b.cube(vec3(0.0, 0.0085, 0.0), vec3(0.062, 0.0012, 0.047), 0.001);
                    b.mat("plastic_red").cube(vec3(0.0, 0.0172, 0.0), vec3(0.022, 0.0007, 0.0072), 0.0);
                    b.cube(vec3(0.0, 0.01721, 0.0), vec3(0.0072, 0.0007, 0.022), 0.0);
                });
            }
        }
        "poultice" if made("item_poultice") => put(b, "item_poultice", 2200, ry(20.0), [-0.07, 0.0, -0.07], [0.07, 0.07, 0.07]),
        "poultice" => {
            b.mat("linen").vary();
            lump(b, "linen", vec3(0.0, 0.02, 0.0), 0.048, 0.12, 70.0);
            lump(b, "poultice", vec3(0.0, 0.036, 0.0), 0.036, 0.24, 40.0);
            for i in 0..7 {
                let a = i as f32 * 2.4;
                b.mat("aloe").at(t(a.cos() * 0.022, 0.064 - 0.003 * (i % 3) as f32, a.sin() * 0.022) * ry(-a.to_degrees()) * rz(-22.0), |b| {
                    b.sphere(Vec3::ZERO, vec3(0.021, 0.0016, 0.0085), 10);
                });
            }
            b.mat("rope").torus(vec3(0.0, 0.022, 0.0), Vec3::Y, 0.0445, 0.0034, 30, 6);
        }
        "sulfur" if made("item_sulfur") => put(b, "item_sulfur", 2500, ry(0.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "sulfur" => open_sack(b, "burlap", "sulfur", Some("sulfur")),
        "salt" if made("item_salt") => put(b, "item_salt", 2500, ry(-20.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "salt" => open_sack(b, "linen", "salt_white", None),
        "saltpeter" if made("item_saltpeter") => put(b, "item_saltpeter", 2500, ry(35.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "saltpeter" => open_sack(b, "burlap", "saltpeter", Some("crystal")),
        "sand" if made("item_sand") => put(b, "item_sand", 2500, ry(0.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "sand" => open_sack(b, "burlap", "sand_pale", None),
        "crushed_iron" if made("item_crushed_iron") => put(b, "item_crushed_iron", 2500, ry(0.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "crushed_iron" => open_sack(b, "burlap", "ore_iron", Some("rock_red")),
        "crushed_copper" if made("item_crushed_copper") => put(b, "item_crushed_copper", 2500, ry(0.0), [-0.105, 0.0, -0.1], [0.105, 0.16, 0.1]),
        "crushed_copper" => open_sack(b, "burlap", "ore_copper", Some("rock")),
        "rubber" if made("item_rubber") => put(b, "item_rubber", 1800, ry(0.0), [-0.1, 0.0, -0.08], [0.1, 0.07, 0.08]),
        "rubber" => {
            for (y, turn, w) in [(0.0f32, 4.0f32, 0.1f32), (0.021, -9.0, 0.092), (0.042, 12.0, 0.085)] {
                b.mat("rubber").at(t(0.0, y + 0.0105, 0.0) * ry(turn), |b| {
                    b.cube(Vec3::ZERO, vec3(w, 0.0098, 0.062), 0.006);
                });
            }
        }
        "pick_head" if made(name) => put(b, name, 1500, ry(24.0), [-0.15, 0.0, -0.09], [0.15, 0.08, 0.09]),
        "pick_head" => b.mat("steel_dark").vary().at(ry(24.0), |b| {
            let rings: Vec<Vec<Vec3>> = (0..=20)
                .map(|k| k as f32 / 20.0 * 2.0 - 1.0)
                .map(|f| {
                    let (h, w) = (0.018 * (1.0 - f.abs().powf(1.6)) + 0.0014, 0.0125 * (1.0 - f.abs().powi(2)) + 0.0016);
                    let y = 0.045 - 0.032 * f * f;
                    [(-1.0f32, -1.0f32), (-1.0, 1.0), (1.0, 1.0), (1.0, -1.0)].iter().map(|&(z, s)| vec3(f * 0.15, y + s * h, z * w)).collect()
                })
                .collect();
            b.loft(&rings, true, true, 30.0);
            b.lathe(&[(0.0145, 0.018), (0.019, 0.018), (0.02, 0.022), (0.02, 0.07), (0.019, 0.073), (0.0145, 0.073)], 20, TAU);
        }).done(),
        "hammer_head" if made(name) => put(b, name, 1800, ry(28.0), [-0.07, 0.0, -0.06], [0.07, 0.05, 0.06]),
        "hammer_head" => b.at(t(0.0, 0.026, 0.0) * ry(28.0), |b| {
            b.mat("steel_dark").vary().cube(vec3(-0.008, 0.0, 0.0), vec3(0.036, 0.018, 0.018), 0.004);
            b.cyl(vec3(-0.044, 0.0, 0.0), vec3(-0.056, 0.0, 0.0), 0.0165, 0.021, 20);
            b.mat("steel_bright").cyl(vec3(-0.056, 0.0, 0.0), vec3(-0.068, 0.0, 0.0), 0.0222, 0.0205, 20);
            // The narrow end across the handle
            b.mat("steel_dark").loft(&[(0.027f32, 0.018f32, 0.018f32), (0.07, 0.003, 0.018)].map(|(x, y, z)| vec![vec3(x, -y, -z), vec3(x, y, -z), vec3(x, y, z), vec3(x, -y, z)]), true, true, 20.0);
            b.mat("rubber").cube(vec3(-0.008, 0.0177, 0.0), vec3(0.013, 0.0006, 0.0085), 0.0);
        }).done(),
        "mace_head" if made(name) => put(b, name, 2200, ry(0.0), [-0.053, 0.0, -0.053], [0.053, 0.11, 0.053]),
        "mace_head" => {
            b.mat("steel_dark").vary().lathe(&[(0.0, 0.0), (0.017, 0.0), (0.019, 0.003), (0.0185, 0.03), (0.026, 0.045), (0.028, 0.065), (0.024, 0.088), (0.012, 0.1), (0.0, 0.104)], 26, TAU);
            b.mat("steel");
            for k in 0..7 {
                b.at(ry(360.0 / 7.0 * k as f32), |b| {
                    b.extrude(&[vec2(0.02, 0.026), vec2(0.044, 0.046), vec2(0.053, 0.064), vec2(0.042, 0.082), vec2(0.018, 0.096)], 0.0055, 0.0012);
                });
            }
        }
        "leather" if made("item_leather") => {
            b.at(ry(16.0), |b| {
                put(b, "item_leather", 1400, ry(0.0), [-0.12, 0.0, -0.062], [0.12, 0.08, 0.062]);
                b.mat("rope");
                for x in [-0.06f32, 0.06] {
                    b.torus(vec3(x, 0.04, -0.002), Vec3::X, 0.0405, 0.0026, 24, 6);
                }
            });
        }
        "leather" => {
            // Tanned and rolled up, tied twice
            b.mat("leather_tan").vary().at(t(0.0, 0.034, 0.0) * ry(24.0) * rz(90.0), |b| {
                let spiral: Vec<Vec<Vec3>> = (0..=64)
                    .map(|i| i as f32 / 64.0)
                    .map(|f| (f * TAU * 3.2, 0.009 + 0.025 * f))
                    .map(|(a, r)| [(r, -0.12f32), (r + 0.0032, -0.12), (r + 0.0032, 0.12), (r, 0.12)].iter().map(|&(r, y)| vec3(a.cos() * r, y, a.sin() * r)).collect())
                    .collect();
                b.loft(&spiral, true, true, 40.0);
                b.mat("rope").torus(vec3(0.0, 0.055, 0.0), Vec3::Y, 0.0385, 0.0026, 30, 6);
                b.torus(vec3(0.0, -0.055, 0.0), Vec3::Y, 0.0385, 0.0026, 30, 6);
            });
        }
        "scrap" if made("item_scrap") => put(b, "item_scrap", 2200, ry(0.0), [-0.13, 0.0, -0.13], [0.13, 0.1, 0.13]),
        "scrap" => {
            // Torn and bent sheet, a bolt and a piece of pipe
            for (i, (x, z, turn, bend, m)) in [(-0.03f32, 0.0f32, 15.0f32, 0.035f32, "rust"), (0.045, 0.02, -40.0, 0.028, "rust_dark"), (0.0, -0.05, 70.0, 0.022, "sheet")].into_iter().enumerate() {
                let phase = i as f32 * 2.1;
                b.mat(m).vary().at(t(x, 0.008 + 0.014 * i as f32, z) * ry(turn), |b| {
                    let shape = move |lift: f32| move |u: f32, v: f32| {
                        let torn = 0.012 * ((v * 13.0 + phase).sin() + (v * 29.0).sin() * 0.5) * (u - 0.5).abs() * 2.0;
                        vec3((u - 0.5) * 0.15 + torn, bend * (u * PI * 1.3 + phase * 0.3).sin().abs() + 0.012 * (v * 5.0 + phase).sin() * u + lift, (v - 0.5) * 0.1 + 0.008 * (u * 11.0 + phase).sin())
                    };
                    b.sheet(14, 9, vec2(0.15, 0.1), shape(0.0));
                    let under = shape(-0.0022);
                    b.sheet(14, 9, vec2(0.15, 0.1), move |u, v| under(1.0 - u, v));
                });
            }
            b.mat("rust_light").vary().pipe(vec3(0.09, 0.013, -0.075), vec3(-0.06, 0.017, 0.08), 0.0115, 0.0022, 18);
            lying(b, vec3(0.085, 0.009, 0.06), 65.0, |b| {
                b.mat("iron_raw").cyl(vec3(0.0, 0.0, 0.0), vec3(0.0, 0.009, 0.0), 0.0105, 0.0105, 6);
                b.cyl(vec3(0.0, 0.009, 0.0), vec3(0.0, 0.045, 0.0), 0.0055, 0.0055, 14);
            });
        }
        "silicon" => {
            for (x, y, z, tilt) in [(-0.012f32, 0.002f32, 0.0f32, 0.0f32), (0.028, 0.013, 0.018, 12.0)] {
                b.mat("silicon").at(t(x, y, z) * rz(tilt), |b| {
                    b.lathe(&[(0.0, 0.0), (0.0745, 0.0), (0.075, 0.0004), (0.075, 0.0014), (0.0745, 0.0018), (0.0, 0.0018)], 44, TAU);
                    b.mat("titanium");
                    for i in -3i32..=3 {
                        for k in -3i32..=3 {
                            if i * i + k * k <= 12 {
                                b.cube(vec3(i as f32 * 0.0175, 0.0019, k as f32 * 0.0175), vec3(0.0079, 0.00025, 0.0079), 0.0);
                            }
                        }
                    }
                });
            }
        }
        _ => return false,
    }
    true
}

/// A made model turned by `rot`, as large as fits between `lo` and `hi`, on the bottom of that box.
pub fn put(b: &mut B, id: &str, triangles: usize, rot: Affine3A, lo: [f32; 3], hi: [f32; 3]) {
    let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
    b.scan_in(id, &[], triangles, rot, (lo + hi) * 0.5, (hi - lo) * 0.5);
}

impl B {
    /// Ends a chain in a match arm.
    fn done(&mut self) {}
}

fn berries(b: &mut B) {
    // A heap on two leaves
    for i in 0..34 {
        let layer = if i < 19 { 0 } else if i < 30 { 1 } else { 2 };
        let (k, n, r) = [(i, 19, 0.05f32), (i - 19 * i32::from(layer > 0), 11, 0.031), (i - 30 * i32::from(layer > 1), 4, 0.013)][layer as usize];
        let d = Vec2::from_angle(k as f32 * 2.4 + layer as f32) * r * ((k as f32 + 0.4) / n as f32).sqrt();
        let s = b.rng.range(0.0085, 0.0108);
        let p = vec3(d.x, 0.011 + 0.0145 * layer as f32, d.y);
        b.mat(if i % 5 == 0 { "seed_red" } else { "berry" }).sphere(p, vec3(s, s * 0.95, s), 14);
        let up = vec3(b.rng.range(-0.6, 0.6), 1.0, b.rng.range(-0.2, 0.9)).normalize();
        b.mat("ore_coal").sphere(p + up * s * 0.93, Vec3::splat(s * 0.2), 6);
    }
    for (turn, tilt) in [(35.0f32, 5.0f32), (160.0, 9.0), (275.0, 4.0)] {
        b.mat("leaf_green").at(ry(turn) * rz(tilt) * t(0.055, 0.004, 0.0), |b| {
            let at = |u: f32, v: f32| {
                let w = 0.026 * (u * PI).sin().max(0.0).powf(0.75);
                vec3((u - 0.4) * 0.085, 0.006 * ((v - 0.5) * 2.0).abs() - 0.012 * u * u, (v - 0.5) * 2.0 * w)
            };
            b.sheet(10, 4, vec2(0.085, 0.05), at);
            b.sheet(10, 4, vec2(0.085, 0.05), move |u, v| at(1.0 - u, v) - Vec3::Y * 0.0006);
        });
    }
}

/// Two flat boards with cloth around them.
fn splint(b: &mut B) {
    b.at(ry(28.0), |b| {
        for (x, y) in [(-0.024f32, 0.0f32), (0.024, 0.002)] {
            b.mat("wood_fresh").vary().at(t(x, 0.02 + y, 0.0) * rz(if x < 0.0 { 12.0 } else { -12.0 }), |b| {
                b.plank(Vec3::ZERO, vec3(0.0165, 0.0048, 0.17));
            });
        }
        for z in [-0.105f32, 0.0, 0.105] {
            b.mat("linen").vary();
            let rings: Vec<Vec<Vec3>> = [(-0.021f32, 0.94f32), (-0.019, 1.0), (-0.005, 1.03), (0.006, 1.0), (0.019, 1.02), (0.021, 0.94)]
                .into_iter()
                .map(|(d, k)| (0..22).rev().map(|i| (i as f32 / 22.0 * TAU).sin_cos()).map(|(s, c)| vec3(c.signum() * c.abs().powf(0.6) * 0.0465 * k, 0.021 + s.signum() * s.abs().powf(0.8) * 0.0145 * k, z + d)).collect())
                .collect();
            b.loft(&rings, true, true, 60.0);
            b.cube(vec3(0.012, 0.0365, z), vec3(0.008, 0.004, 0.0065), 0.003);
            b.cable(&[vec3(0.014, 0.037, z), vec3(0.034, 0.041, z + 0.012), vec3(0.052, 0.028, z + 0.02)], 0.0032, 6);
        }
    });
}

fn injectors(b: &mut B, liquid: &str, cap: &str) {
    for i in 0..2 {
        b.at(t(0.0, 0.011, 0.022 - 0.044 * i as f32) * ry(12.0 - 30.0 * i as f32) * rz(90.0), |b| {
            b.mat("composite_white").lathe(&[(0.0, -0.062), (0.0085, -0.062), (0.0105, -0.06), (0.0105, -0.03), (0.0092, -0.027)], 24, TAU);
            b.mat(liquid).cyl_y([0.0, -0.03, 0.0], 0.0078, 0.046, 18);
            b.mat(cap).lathe(&[(0.0092, 0.012), (0.0108, 0.015), (0.0108, 0.034), (0.0075, 0.042), (0.004, 0.044)], 24, TAU);
            b.mat("steel_bright").cyl(vec3(0.0, 0.043, 0.0), vec3(0.0, 0.066, 0.0), 0.0011, 0.0004, 8);
            b.mat(cap).cyl(vec3(0.0, -0.069, 0.0), vec3(0.0, -0.061, 0.0), 0.0062, 0.0066, 18);
        });
    }
}

/// Plant fibre woven tight, swollen with what is in it, tied off at the neck, hung from a loop.
fn water_bag(b: &mut B) {
    let shape = |f: f32| (f * PI).sin().max(0.0).powf(0.62) * (1.0 - 0.42 * f) * 0.112;
    // Strands that go over and under each other
    let rows = 34;
    let weave: Vec<Vec<Vec3>> = (0..=rows).map(|i| {
        let f = 0.015 + 0.9 * i as f32 / rows as f32;
        (0..48).rev().map(|k| {
            let a = k as f32 / 48.0 * TAU;
            let strand = if i % 2 == 0 { 0.0 } else { 0.0022 + 0.0016 * (a * 12.0 + PI * (i / 2) as f32).sin() };
            let r = (shape(f) + strand).max(0.027) * (1.0 + 0.035 * (a * 2.0 + 0.6).sin() * (1.0 - f));
            vec3(a.cos() * r, 0.205 * f, a.sin() * r)
        }).collect()
    }).collect();
    b.mat("woven_fiber").vary().loft(&weave, true, true, 45.0);
    // Gathered above the tie
    let rings: Vec<Vec<Vec3>> = [(0.034f32, 0.183f32), (0.024, 0.194), (0.026, 0.204), (0.036, 0.219), (0.043, 0.232)].iter().map(|&(r, y)| {
        (0..28).rev().map(|i| {
            let a = i as f32 / 28.0 * TAU;
            let r = r * (1.0 + 0.16 * (a * 7.0).sin());
            vec3(a.cos() * r, y + 0.004 * (a * 3.0).sin(), a.sin() * r)
        }).collect()
    }).collect();
    b.vary().loft(&rings, true, true, 60.0);
    b.mat("rope").wrap(vec3(0.0, 0.188, 0.0), vec3(0.0, 0.203, 0.0), 0.0265, 0.0042, 4);
    b.cable(&[vec3(-0.026, 0.196, 0.0), vec3(-0.066, 0.226, 0.004), vec3(-0.058, 0.292, 0.006), vec3(0.0, 0.325, 0.006), vec3(0.058, 0.292, 0.004), vec3(0.066, 0.226, 0.0), vec3(0.026, 0.196, 0.0)], 0.0046, 8);
    b.cable(&[vec3(0.018, 0.194, 0.02), vec3(0.034, 0.18, 0.05), vec3(0.03, 0.15, 0.083)], 0.0036, 6);
}

/// Rolled down at the rim, so that one sees what is in it.
pub fn open_sack(b: &mut B, cloth: &str, heap: &str, lumps: Option<&str>) {
    let ring = |r: f32, y: f32| -> Vec<Vec3> {
        (0..26).rev().map(|i| i as f32 / 26.0 * TAU).map(|a| {
            let fold = 1.0 + 0.045 * (a * 5.0 + y * 40.0).sin();
            vec3(a.cos() * r * fold, y, a.sin() * r * fold * 0.92)
        }).collect()
    };
    let rings: Vec<_> = [(0.03, 0.0), (0.078, 0.002), (0.098, 0.028), (0.1, 0.065), (0.09, 0.1), (0.093, 0.118), (0.104, 0.116), (0.107, 0.104), (0.099, 0.096)].map(|(r, y)| ring(r, y)).into();
    b.mat(cloth).vary().loft(&rings, true, true, 80.0);
    let top: Vec<_> = [(0.092, 0.102), (0.075, 0.117), (0.05, 0.131), (0.024, 0.139), (0.002, 0.141)].map(|(r, y)| ring(r, y)).into();
    b.mat(heap).vary().loft(&top, true, true, 70.0);
    for i in 0..if lumps.is_some() { 13 } else { 0 } {
        let d = Vec2::from_angle(i as f32 * 2.4) * 0.074 * ((i as f32 + 0.3) / 13.0).sqrt();
        let y = 0.14 - 0.03 * (d.length() / 0.075).powi(2);
        let r = b.rng.range(0.0085, 0.0155);
        lump(b, lumps.unwrap_or(heap), vec3(d.x, y, d.y), r, 0.3, 25.0);
    }
}
