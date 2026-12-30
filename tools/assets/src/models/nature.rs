//! Trees, plants, rocks, ores and other things to gather.

use std::collections::HashMap;
use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use crate::mats::Mat;
use crate::mb::{B, MeshData, Model, Soup, planar_uv, rx, ry, rz, spline, t};
use crate::noise::fbm;
use crate::scan::parts;

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "tree_dead_a" => drop(b.plant("oak_dead")),
        "tree_dead_b" => drop(b.plant("olive_dead")),
        "tree_burnt" => burnt_tree(b),
        "tree_pine_a" => drop(b.plant("pine_a")),
        "tree_pine_b" => drop(b.plant("pine_b")),
        "tree_palm" => palm(b),
        "tree_mangrove" => mangrove(b),
        "deco_fir" => drop(b.plant("pine_c")),
        "deco_oak" => drop(b.plant("oak")),
        "deco_karee_a" => drop(b.plant("karee_large")),
        "deco_karee_b" => drop(b.plant("karee_medium")),
        "deco_karee_c" => drop(b.plant("karee_small")),
        "deco_taaibos_a" => drop(b.plant("taaibos_a")),
        "deco_taaibos_b" => drop(b.plant("taaibos_b")),
        "deco_sapling" => drop(b.plant("sapling")),
        "deco_ivy" => drop(b.ivy()),
        "deco_quiver" => {
            b.scan("quiver_tree_02", &[], 3500, Affine3A::from_scale(Vec3::splat(2.0)));
        }
        "stump_dead_a" | "stump_dead_b" | "stump_burnt" | "stump_pine_a" | "stump_pine_b" | "stump_palm" | "stump_mangrove" => stump(b, &name.replace("stump", "tree")),
        // The trees of the woods are the decoration grown tall
        "stump_fir" | "stump_oak" | "stump_karee_a" | "stump_karee_b" | "stump_taaibos_a" | "stump_quiver" => stump(b, &name.replace("stump", "deco")),
        "deco_shrub" => {
            b.scan_in("shrub_02", &["_a"], 1800, ry(0.0), vec3(0.0, 0.5, 0.0), vec3(0.6, 0.55, 0.6));
        }
        "deco_roots" => {
            b.scan("root_cluster_01", &[], 3600, t(0.0, -0.12, 0.0));
        }
        "deco_stump" => {
            b.scan("tree_stump_02", &[], 2200, Affine3A::IDENTITY);
        }
        // Bedrock showing through, wide and sunk in. Loose stones can be taken (pick_stones).
        "deco_stones" => {
            for (i, (x, z, s)) in [(0.0f32, 0.0f32, 0.62f32), (0.62, 0.38, 0.4), (-0.5, 0.5, 0.34)].iter().enumerate() {
                let node = ["rock08", "rock12", "rock10"][i];
                b.scan_fit("rock_moss_set_02", &[node], 520, ry(97.0 * i as f32), vec3(*x, 0.0, *z), vec3(*s, s * 0.2, s * 0.8));
            }
        }
        "outcrop_a" => {
            outcrop(b, "namaqualand_cliff_01", 7000, vec3(0.0, 0.0, 1.4));
        }
        "outcrop_b" => {
            outcrop(b, "namaqualand_cliff_02", 11000, vec3(0.0, 0.0, 1.1));
        }
        "outcrop_c" => {
            outcrop(b, "rock_face_01", 4200, vec3(-0.35, 0.0, 1.55));
        }
        "log_fallen" => {
            b.scan_fit("dead_tree_trunk_02", &[], 4500, long_to_x("dead_tree_trunk_02"), vec3(0.0, 0.27, 0.0), vec3(1.7, 0.29, 0.38));
            for (x, s) in [(-0.7f32, 1.0f32), (0.5, -1.0), (1.0, 1.0)] {
                b.mat("mushroom").at(t(x, 0.3, s * 0.2), |b| shelf_fungus(b, 0.07));
            }
        }
        "rock_a" => stone(b, "rock_moss_set_01", &["rock01"], 2600, vec3(0.92, 0.68, 0.82)),
        "rock_b" => stone(b, "rock_09", &[], 3200, vec3(1.32, 0.98, 1.12)),
        "rock_c" => stone(b, "stone_01", &[], 1600, vec3(0.52, 0.41, 0.52)),
        "boulder" => stone(b, "namaqualand_boulder_05", &[], 4800, vec3(2.25, 1.75, 2.05)),
        "ore_iron" => ore(b, "rock_moss_set_01", &["rock02"], vec3(0.82, 0.66, 0.82), "ore_iron", 130, 0.1),
        "ore_copper" => ore(b, "rock_moss_set_01", &["rock04"], vec3(0.82, 0.66, 0.82), "ore_copper", 130, 0.095),
        "ore_coal" => ore(b, "rock_moss_set_01", &["rock03"], vec3(0.82, 0.66, 0.82), "ore_coal", 150, 0.11),
        "ore_titanium" => ore(b, "rock_moss_set_01", &["rock05"], vec3(0.82, 0.76, 0.82), "ore_titanium", 130, 0.095),
        "ore_lithium" => {
            let points = seeds(b, "namaqualand_boulder_05", &[], vec3(0.72, 0.62, 0.72), 70);
            for (i, (p, n)) in points.into_iter().enumerate() {
                let l = b.rng.range(0.12, 0.32);
                b.mat(if i % 3 == 0 { "crystal_pink" } else { "crystal" });
                crystal(b, p - n * 0.03, n, l, l * 0.26);
            }
        }
        "ore_uranium" => {
            let points = seeds(b, "rock_09", &[], vec3(0.72, 0.66, 0.72), 60);
            for (i, (p, n)) in points.into_iter().enumerate() {
                let r = b.rng.range(0.05, 0.12);
                b.mat(if i % 3 == 0 { "glow_green" } else { "ore_uranium" });
                chunk(b, p, n, if i % 3 == 0 { r * 0.55 } else { r });
            }
        }
        "crystal_quartz" => {
            b.scan_fit("stone_01", &[], 900, ry(40.0), vec3(0.0, 0.08, 0.0), vec3(0.5, 0.18, 0.48));
            for i in 0..22 {
                let a = b.rng.range(0.0, TAU);
                let r = 0.36 * (i as f32 / 22.0).sqrt();
                let lean = r * 1.5;
                let n = vec3(a.cos() * lean, 1.0, a.sin() * lean).normalize();
                let l = (1.12 - r * 1.9) * b.rng.range(0.55, 1.0);
                b.mat("crystal");
                crystal(b, vec3(a.cos() * r, 0.08, a.sin() * r), n, l, (l * 0.13).max(0.03));
            }
        }
        "ice_block" => ice_block(b),
        "clay_mound" => {
            b.mat("clay");
            mound(b, 0.76, 0.74, 0.58, 0.1, 5);
            for _ in 0..9 {
                let (a, r, s) = (b.rng.range(0.0, TAU), b.rng.range(0.45, 0.7), b.rng.range(0.05, 0.12));
                b.vary();
                crag(b, vec3(a.cos() * r, s * 0.5, a.sin() * r), Vec3::splat(s), 0.25);
            }
        }
        "salt_deposit" => {
            b.mat("salt");
            mound(b, 0.74, 0.72, 0.24, 0.06, 7);
            for _ in 0..46 {
                let a = b.rng.range(0.0, TAU);
                let r = 0.62 * b.rng.f().sqrt();
                let s = b.rng.range(0.025, 0.085) * (1.2 - r);
                let y = 0.22 * (1.0 - (r / 0.74f32).powi(2)).max(0.0);
                let turn = Affine3A::from_quat(Quat::from_rotation_arc(Vec3::Y, (b.rng.dir() + Vec3::Y * 1.6).normalize())) * ry(b.rng.range(0.0, 90.0));
                b.vary().at(t(a.cos() * r, y + s * 0.4, a.sin() * r) * turn, |b| {
                    b.cube(Vec3::ZERO, vec3(s, s * 0.9, s), s * 0.05);
                });
            }
        }
        "cactus" => cactus(b),
        "bush_berry" => {
            let mut spots = Vec::new();
            for (node, turn, x, z) in [("_b", 0.0f32, 0.0f32, 0.05f32), ("_d", 130.0, 0.12, -0.1), ("_d", 250.0, -0.14, 0.0)] {
                let put = |b: &mut B| {
                    b.scan_in("shrub_02", &[node], 1900, ry(turn), vec3(x, 0.52, z), vec3(0.62, 0.54, 0.62));
                };
                put(b);
                let mut probe = B::new(node);
                put(&mut probe);
                let pos = probe.finish(node).parts.swap_remove(0).mesh.pos;
                spots.extend((0..60).map(|_| pos[b.rng.below(pos.len())]).filter(|p| p.y > 0.4).take(16));
            }
            b.mat("berry");
            for c in spots {
                let c = c - Vec3::Y * 0.02;
                for _ in 0..4 {
                    let j = b.rng.dir() * 0.022;
                    b.sphere(c + j, Vec3::splat(0.0135), 6);
                }
            }
        }
        "bush_dry" => {
            b.scan_in("wild_rooibos_bush", &["_a"], 4200, ry(0.0), vec3(0.0, 0.42, 0.0), vec3(0.62, 0.42, 0.62));
            b.mat("twigs");
            for i in 0..5 {
                let a = i as f32 / 5.0 * TAU;
                spray(b, vec3(0.0, -0.02, 0.0), vec3(a.cos() * 0.5, 1.0, a.sin() * 0.5), 0.8, 0.85, FULL, 0.05, None);
            }
        }
        "fern" => {
            b.scan_in("fern_02", &["_b"], 2400, ry(0.0), vec3(0.0, 0.24, 0.0), vec3(0.58, 0.3, 0.58));
        }
        "reeds" => {
            b.mat("reed");
            for i in 0..13 {
                let (a, r) = (i as f32 * 2.4, 0.42 * (i as f32 / 13.0).sqrt());
                let h = b.rng.range(1.2, 1.9);
                let turn = b.rng.range(0.0, 180.0);
                b.at(t(a.cos() * r, -0.05, a.sin() * r) * ry(turn), |b| {
                    spray(b, Vec3::ZERO, vec3(0.05, 1.0, 0.04), h * 0.55, h, FULL, 0.06, None);
                });
            }
        }
        "kelp" => {
            b.mat("kelp");
            for i in 0..8 {
                let (a, r) = (i as f32 * 2.4, 0.3 * (i as f32 / 8.0).sqrt());
                let h = b.rng.range(1.5, 2.6);
                let lean = vec3(b.rng.range(-0.25, 0.25), 1.0, b.rng.range(-0.25, 0.25));
                spray(b, vec3(a.cos() * r, -0.05, a.sin() * r), lean, h * 0.32, h, FULL, 0.25, None);
            }
            b.mat("rock_dark");
            crag(b, vec3(0.0, 0.03, 0.0), vec3(0.24, 0.1, 0.2), 0.2);
        }
        "mushroom_cluster" => {
            for i in 0..11 {
                let (a, r) = (i as f32 * 2.4, 0.2 * (i as f32 / 11.0).sqrt());
                let h = b.rng.range(0.06, 0.2) * (1.25 - r * 3.0);
                let cap = h * b.rng.range(0.38, 0.55);
                let lean = rz(b.rng.range(-14.0, 14.0)) * rx(b.rng.range(-14.0, 14.0));
                b.at(t(a.cos() * r, -0.01, a.sin() * r) * lean, |b| {
                    b.mat("mushroom_stem").lathe(&[(cap * 0.3, 0.0), (cap * 0.2, h * 0.3), (cap * 0.17, h * 0.92)], 9, TAU);
                    b.lathe(&[(0.0, h * 0.86), (cap * 0.55, h * 0.84), (cap * 0.98, h * 0.8)].map(|(r, y)| (r, y)), 16, TAU);
                    b.mat("mushroom").lathe(&[(cap * 0.97, h * 0.79), (cap, h * 0.83), (cap * 0.86, h * 0.98), (cap * 0.5, h * 1.1), (0.0, h * 1.14)], 16, TAU);
                    for k in 0..6 {
                        let s = k as f32 * 2.4;
                        let q = cap * 0.62 * (k as f32 / 6.0).sqrt();
                        b.mat("mushroom_stem").sphere(vec3(s.cos() * q, h * (1.13 - 0.24 * (q / cap).powi(2)), s.sin() * q), vec3(cap * 0.09, cap * 0.04, cap * 0.09), 6);
                    }
                });
            }
        }
        "flax" => {
            for i in 0..30 {
                let (a, r) = (i as f32 * 2.4, 0.26 * (i as f32 / 30.0).sqrt());
                let base = vec3(a.cos() * r, -0.02, a.sin() * r);
                let h = b.rng.range(0.5, 0.85);
                let top = base * vec3(1.9, 1.0, 1.9) + vec3(b.rng.range(-0.05, 0.05), h, b.rng.range(-0.05, 0.05));
                let mid = base.lerp(top, 0.5) - vec3(a.cos(), 0.0, a.sin()) * 0.02;
                b.mat("aloe").tube_r(&[base, mid, top], &[0.004, 0.0032, 0.0018], 4);
                for k in 0..6 {
                    let p = base.lerp(top, 0.2 + 0.12 * k as f32);
                    let d = vec3((k as f32 * 2.4 + a).cos(), 1.1, (k as f32 * 2.4 + a).sin()).normalize();
                    leaf(b, p, d, 0.075, 0.007);
                }
                if i % 3 == 0 {
                    b.mat("straw").sphere(top, Vec3::splat(0.009), 6);
                } else {
                    b.mat("flower_blue");
                    for k in 0..5 {
                        let s = k as f32 / 5.0 * TAU;
                        leaf(b, top, vec3(s.cos(), 0.35, s.sin()).normalize(), 0.024, 0.016);
                    }
                    b.mat("straw").sphere(top + Vec3::Y * 0.003, Vec3::splat(0.004), 6);
                }
            }
        }
        "aloe" => {
            for ring in 0..4 {
                let n = 8 - ring;
                for i in 0..n {
                    let a = i as f32 / n as f32 * TAU + ring as f32 * 0.5;
                    let up = 0.35 + 0.55 * ring as f32;
                    let l = 0.42 - 0.05 * ring as f32;
                    let out = vec3(a.cos(), 0.0, a.sin());
                    let p: Vec<Vec3> = (0..=5)
                        .map(|k| {
                            let f = k as f32 / 5.0;
                            out * (0.03 + f * l * (1.0 - up * 0.32)) + Vec3::Y * (0.01 + l * (up * f * 0.62 + 0.18 * f * f))
                        })
                        .collect();
                    let side = Vec3::Y.cross(out);
                    let rings: Vec<Vec<Vec3>> = p
                        .iter()
                        .enumerate()
                        .map(|(k, &p)| {
                            let w = 0.045 * (1.0 - (k as f32 / 5.0).powf(1.6)).max(0.03);
                            let d = (out + Vec3::Y * up * 0.6).normalize();
                            let n = d.cross(side).normalize();
                            [(-1.0f32, 0.15f32), (-0.5, -0.18), (0.0, -0.3), (0.5, -0.18), (1.0, 0.15), (0.5, 0.12), (0.0, 0.02), (-0.5, 0.12)]
                                .iter()
                                .rev()
                                .map(|(x, y)| p + side * *x * w + n * *y * w * -1.0)
                                .collect()
                        })
                        .collect();
                    b.mat("aloe").vary().loft(&rings, true, true, 45.0);
                    b.mat("fat");
                    for (k, q) in p.iter().enumerate().skip(1).take(4) {
                        let w = 0.045 * (1.0 - (k as f32 / 5.0).powf(1.6));
                        for s in [1.0f32, -1.0] {
                            let e = *q + side * s * w * 0.97;
                            b.cyl(e, e + side * s * 0.011 + out * 0.006, 0.0032, 0.0004, 4);
                        }
                    }
                }
            }
        }
        "herb_red" => {
            for (i, (x, z)) in [(0.0f32, 0.0f32), (0.12, 0.07), (-0.11, 0.08), (0.03, -0.13), (-0.1, -0.08)].iter().enumerate() {
                let h = 0.17 + 0.035 * (i % 3) as f32;
                let node = ["tall_a", "tall_b", "medium_a", "tall_a", "tall_b"][i];
                b.scan_in("nettle_plant", &[node], 1100, ry(70.0 * i as f32), vec3(*x, h, *z), Vec3::splat(h));
                b.mat("seed_red");
                for k in 0..14 {
                    let a = k as f32 * 2.4;
                    let f = k as f32 / 14.0;
                    b.sphere(vec3(x + a.cos() * 0.014, h * 1.9 + 0.075 * f, z + a.sin() * 0.014), Vec3::splat(0.0085 * (1.1 - f * 0.6)), 6);
                }
            }
        }
        "stick_pile" => {
            for i in 0..8 {
                let node = ["_a", "_b", "_c"][i % 3];
                let turn = b.rng.range(-28.0, 28.0) + if i % 2 == 0 { 0.0 } else { 180.0 };
                let (x, z) = (b.rng.range(-0.13, 0.13), b.rng.range(-0.12, 0.12));
                b.scan_in("dry_branches_medium_01", &[node], 420, ry(turn), vec3(x, 0.05 + 0.03 * (i / 2) as f32, z), vec3(0.5, 0.055, 0.45));
            }
        }
        "stone_small" => {
            for (i, (x, z, s)) in [(0.0f32, 0.0f32, 0.09f32), (0.13, 0.05, 0.06), (-0.11, 0.08, 0.055), (0.04, -0.12, 0.045), (-0.08, -0.08, 0.035)].iter().enumerate() {
                let node = ["rock01", "rock03", "rock04", "rock02", "rock06"][i];
                b.scan_in("rock_moss_set_01", &[node], 320, ry(75.0 * i as f32), vec3(*x, s * 0.55, *z), vec3(*s, s * 0.7, *s));
            }
        }
        "flint_small" => {
            b.mat("ore_coal");
            for (i, (x, z, s)) in [(0.0f32, 0.0f32, 0.06f32), (0.08, 0.05, 0.04), (-0.08, 0.03, 0.045), (0.02, -0.08, 0.035)].iter().enumerate() {
                b.at(t(*x, s * 0.35, *z) * ry(80.0 * i as f32) * rz(14.0), |b| {
                    b.mat(if i % 2 == 0 { "flint" } else { "rock_dark" }).vary();
                    crag(b, Vec3::ZERO, vec3(*s, s * 0.45, s * 0.75), 0.35);
                });
            }
        }
        // What lies in the world to be taken: larger and paler than the ground, so that it is found.
        "pick_sticks" => {
            for i in 0..9 {
                let turn = b.rng.range(-24.0, 24.0) + if i == 7 { 74.0 } else { 0.0 };
                let (y, z) = (0.035 + 0.042 * (i / 3) as f32, (i % 3) as f32 * 0.12 - 0.12 + b.rng.range(-0.03, 0.03));
                let (l, r) = (b.rng.range(0.36, 0.52), b.rng.range(0.017, 0.026));
                let lie = t(b.rng.range(-0.08, 0.08), y, z) * ry(turn) * rz(b.rng.range(-3.0, 3.0));
                b.mat("branch_dry").vary().at(lie, |b| {
                    let k: [f32; 4] = std::array::from_fn(|_| b.rng.range(-0.035, 0.035));
                    let path = [vec3(-l, 0.0, k[0]), vec3(-l * 0.35, 0.0, k[1]), vec3(l * 0.3, 0.0, k[2]), vec3(l, 0.008, k[3])];
                    b.tube_r(&path, &[r, r * 0.92, r * 0.8, r * 0.5], 7);
                    let (a, side) = (path[2], if i % 2 == 0 { 1.0 } else { -1.0 });
                    b.cyl(a, a + vec3(0.13, 0.03, 0.09 * side), r * 0.55, r * 0.25, 5);
                });
            }
        }
        "pick_stones" => {
            for (i, (x, z, s)) in [(0.0f32, 0.0f32, 0.15f32), (0.24, 0.06, 0.115), (-0.21, 0.11, 0.12), (0.06, -0.23, 0.1), (-0.17, -0.15, 0.085), (0.12, 0.26, 0.075)].iter().enumerate() {
                b.at(t(*x, s * 0.42, *z) * ry(75.0 * i as f32), |b| {
                    b.mat("rock_pale").vary();
                    cobble(b, vec3(*s, s * 0.66, s * 0.8), i as u32 * 7 + 3);
                });
            }
        }
        "pick_flint" => {
            for (i, (x, z, s)) in [(0.0f32, 0.0f32, 0.13f32), (0.2, 0.08, 0.09), (-0.18, 0.08, 0.1), (0.03, -0.19, 0.08)].iter().enumerate() {
                // Black glassy heart in a white rind, as it breaks out of chalk.
                b.at(t(*x, s * 0.4, *z) * ry(80.0 * i as f32) * rz(14.0), |b| {
                    b.mat("flint").vary();
                    crag(b, Vec3::ZERO, vec3(*s, s * 0.6, s * 0.75), 0.3);
                    b.mat("rock_chalk").vary();
                    crag(b, vec3(-s * 0.3, -s * 0.08, 0.0), vec3(s * 0.82, s * 0.6, s * 0.78), 0.18);
                });
            }
        }
        "bone_pile" => bones(b),
        "nest" => {
            b.mat("straw");
            for i in 0..120 {
                let a = b.rng.range(0.0, TAU);
                let (r, y) = (0.36 + 0.09 * b.rng.range(-1.0, 1.0), b.rng.range(0.02, 0.17));
                let p = vec3(a.cos() * r, y, a.sin() * r);
                let d = (vec3(-a.sin(), b.rng.range(-0.25, 0.25), a.cos()) + b.rng.dir() * 0.35).normalize() * b.rng.range(0.12, 0.26);
                b.mat(if i % 3 == 0 { "bark_dead" } else { "straw" });
                b.cyl(p - d, p + d, 0.006, 0.003, 4);
            }
            b.mat("straw");
            mound(b, 0.4, 0.4, 0.05, 0.02, 11);
            b.mat("egg");
            for (x, z, s) in [(0.0f32, 0.05f32, 20.0f32), (0.12, -0.04, -35.0), (-0.11, -0.05, 60.0)] {
                b.at(t(x, 0.1, z) * ry(s) * rz(68.0), |b| {
                    b.lathe(&[(0.0, -0.075), (0.03, -0.066), (0.05, -0.035), (0.054, 0.0), (0.045, 0.04), (0.025, 0.07), (0.0, 0.08)], 18, TAU);
                });
            }
        }
        _ => return false,
    }
    true
}

const FULL: [f32; 4] = [0.0, 0.0, 1.0, 1.0];

/// The turn that puts a scan's longest side along x.
fn long_to_x(id: &str) -> Affine3A {
    let (lo, hi) = crate::scan::parts(id, &[], usize::MAX).iter().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), (_, m)| {
        let (a, b) = m.bounds();
        (lo.min(a), hi.max(b))
    });
    let s = hi - lo;
    ry(if s.z > s.x { 90.0 } else { 0.0 })
}

/// Foliage card from `p` along `d` that droops by `bend` of its length. `r` is the atlas region.
#[allow(clippy::too_many_arguments)]
fn spray(b: &mut B, p: Vec3, d: Vec3, w: f32, l: f32, r: [f32; 4], bend: f32, normal: Option<Vec3>) {
    let d = d.normalize();
    let side = d.cross(Vec3::Y).normalize_or(Vec3::X);
    let turn = Quat::from_axis_angle(d, b.rng.range(-0.5, 0.5));
    sprig(b, p, d, turn * side, w, l, r, bend, normal);
}

#[allow(clippy::too_many_arguments)]
fn sprig(b: &mut B, p: Vec3, d: Vec3, side: Vec3, w: f32, l: f32, r: [f32; 4], bend: f32, normal: Option<Vec3>) {
    let at = |f: f32| p + d * l * f - Vec3::Y * bend * l * f * f;
    let n = 3;
    for i in 0..n {
        let (f, g) = (i as f32 / n as f32, (i + 1) as f32 / n as f32);
        let (q, u) = (at(f), at(g));
        let v = |f: f32| r[1] + r[3] * (1.0 - f);
        b.card(
            [q - side * w * 0.5, q + side * w * 0.5, u + side * w * 0.5, u - side * w * 0.5],
            [vec2(r[0], v(f)), vec2(r[0] + r[2], v(f)), vec2(r[0] + r[2], v(g)), vec2(r[0], v(g))],
            normal,
        );
    }
}

/// A single flat leaf, both sides.
pub fn leaf(b: &mut B, p: Vec3, d: Vec3, l: f32, w: f32) {
    let side = d.cross(Vec3::Y).normalize_or(Vec3::X) * w * 0.5;
    let (m, e) = (p + d * l * 0.5 + Vec3::Y * l * 0.05, p + d * l);
    let uv = [Vec2::ZERO, Vec2::X * 0.1, Vec2::ONE * 0.1, Vec2::Y * 0.1];
    b.card([p, m + side, e, m - side], uv, None);
    b.card([p, m - side, e, m + side], uv, None);
}

/// Crooked limb. Returns its path and radii.
#[allow(clippy::too_many_arguments)]
fn limb(b: &mut B, from: Vec3, dir: Vec3, len: f32, r0: f32, r1: f32, crook: f32, lift: f32, seg: u32) -> (Vec<Vec3>, Vec<f32>) {
    let n = ((len / 0.45) as usize).clamp(3, 14);
    let mut d = dir.normalize();
    let mut path = vec![from];
    let mut radii = vec![r0];
    for i in 1..=n {
        d = (d + b.rng.dir() * crook + Vec3::Y * lift).normalize();
        path.push(path[i - 1] + d * len / n as f32);
        radii.push(r0 + (r1 - r0) * (i as f32 / n as f32).powf(0.8));
    }
    b.vary().tube_r(&path, &radii, seg);
    (path, radii)
}

/// Widening foot of a trunk with roots.
fn roots(b: &mut B, r: f32, count: usize) {
    for i in 0..count {
        let a = i as f32 / count as f32 * TAU + b.rng.range(-0.3, 0.3);
        let d = vec3(a.cos(), 0.0, a.sin());
        let l = r * b.rng.range(2.4, 3.8);
        b.vary().tube_r(
            &spline(&[Vec3::Y * r * 2.6 + d * r * 0.25, d * r * 0.95 + Vec3::Y * r * 0.75, d * l * 0.65 + Vec3::Y * r * 0.12, d * l - Vec3::Y * r * 0.5], 3),
            &(0..10).map(|k| r * (0.62 - 0.052 * k as f32)).collect::<Vec<_>>(),
            7,
        );
    }
}

fn burnt_tree(b: &mut B) {
    b.mat("bark_burnt");
    roots(b, 0.24, 8);
    // Knotty trunk, hollowed by the fire on one side
    let n = 30;
    let height = 5.0;
    let axis = |f: f32| vec3(0.28 * (f * 2.3).sin() * f, f * height - 0.15, 0.16 * (f * 4.1).sin());
    let radius = |f: f32| 0.225 * (1.0 - 0.6 * f) + 0.1 * (1.0 - f * 7.0).max(0.0).powi(2);
    let rings: Vec<Vec<Vec3>> = (0..=n)
        .map(|i| {
            let f = i as f32 / n as f32;
            let (c, r) = (axis(f), radius(f));
            (0..22)
                .rev()
                .map(|j| {
                    let a = j as f32 / 22.0 * TAU;
                    let d = vec3(a.cos(), 0.0, a.sin());
                    let knot = 1.0 + 0.2 * fbm(d * 1.3 + Vec3::Y * f * 5.0, 3, 256, 71) + 0.05 * (a * 5.0 + f * 6.0).sin();
                    let hollow = 0.5 * (-((a - 1.6).powi(2) / 0.16 + (f - 0.17).powi(2) / 0.012)).exp();
                    let torn = if i == n { b.rng.range(-0.05, 0.42) } else if i == n - 1 { b.rng.range(-0.03, 0.03) } else { 0.0 };
                    c + d * r * knot * (1.0 - hollow) * if i == n { 0.7 } else { 1.0 } + Vec3::Y * torn
                })
                .collect()
        })
        .collect();
    b.loft(&rings, true, true, 50.0);
    for i in 0..13 {
        let f = 0.3 + 0.66 * i as f32 / 13.0;
        let a = i as f32 * 2.4;
        let d = vec3(a.cos(), b.rng.range(0.25, 0.8), a.sin());
        let l = b.rng.range(0.5, 1.9) * (1.25 - f * 0.65);
        let (sub, r) = limb(b, axis(f), d, l, radius(f) * 0.5, 0.012, 0.24, 0.05, 8);
        for k in 1..sub.len() {
            if b.rng.f() < 0.75 {
                let out = (d + b.rng.dir() * 1.1 + Vec3::Y * 0.3).normalize();
                let len = l * b.rng.range(0.2, 0.45);
                let (twig, _) = limb(b, sub[k], out, len, r[k] * 0.6, 0.005, 0.28, 0.05, 5);
                if len > 0.35 {
                    let out = (out + b.rng.dir()).normalize();
                    limb(b, twig[1], out, len * 0.5, 0.008, 0.003, 0.2, 0.0, 4);
                }
            }
        }
    }
}

/// What is left of a tree: its own foot up to the cut, with pale wood on top.
fn stump(b: &mut B, tree: &str) {
    // A pine has a thin stem and twigs down to the ground.
    let pine = tree.contains("pine") || tree.contains("fir");
    let height = if pine { 0.2 } else { 0.34 };
    let over = |p: Vec3| p.y - height - 0.13 * p.x - 0.05 * p.z;
    let key = |p: Vec3| (p * 2000.0).round().as_ivec3();
    let mut rim: Vec<(Vec3, Vec3)> = Vec::new();
    for part in super::raw(tree).parts.iter().filter(|p| Mat::get(p.mat).cutoff == 0.0) {
        let from = &part.mesh;
        let mut mesh = MeshData::default();
        // Twigs hanging down from above and roots that stand apart went with the tree.
        let mut piece: Vec<usize> = (0..from.pos.len()).collect();
        let find = |piece: &mut Vec<usize>, mut i: usize| {
            while piece[i] != i {
                piece[i] = piece[piece[i]];
                i = piece[i];
            }
            i
        };
        let mut first = HashMap::new();
        for (i, p) in from.pos.iter().enumerate() {
            let (a, c) = (find(&mut piece, i), find(&mut piece, *first.entry(key(*p)).or_insert(i)));
            piece[a] = c;
        }
        for t in from.idx.as_chunks::<3>().0 {
            for k in 1..3 {
                let (a, c) = (find(&mut piece, t[0] as usize), find(&mut piece, t[k] as usize));
                piece[a] = c;
            }
        }
        // Lowest point, highest one, nearest to the axis
        let mut spans: HashMap<usize, (f32, f32, f32)> = HashMap::new();
        for (i, p) in from.pos.iter().enumerate() {
            let s = spans.entry(find(&mut piece, i)).or_insert((f32::MAX, f32::MIN, f32::MAX));
            *s = (s.0.min(over(*p)), s.1.max(over(*p)), if over(*p) < 0.0 { s.2.min(vec2(p.x, p.z).length()) } else { s.2 });
        }
        for t in from.idx.as_chunks::<3>().0 {
            let (low, high, near) = spans[&find(&mut piece, t[0] as usize)];
            if low > -0.15 || near > if pine { 0.15 } else { 0.35 } || pine && high < 0.0 {
                continue;
            }
            let mut kept: Vec<u32> = Vec::new();
            let mut cut = Vec::new();
            for k in 0..3 {
                let (i, j) = (t[k] as usize, t[(k + 1) % 3] as usize);
                let (a, c) = (over(from.pos[i]), over(from.pos[j]));
                if a <= 0.0 {
                    kept.push(mesh.push(from.pos[i], from.nrm[i], from.uv[i]));
                }
                if (a <= 0.0) != (c <= 0.0) {
                    let f = a / (a - c);
                    let p = from.pos[i].lerp(from.pos[j], f);
                    kept.push(mesh.push(p, from.nrm[i].lerp(from.nrm[j], f).normalize_or(Vec3::Y), from.uv[i].lerp(from.uv[j], f)));
                    cut.push(p);
                }
            }
            for k in 2..kept.len() {
                mesh.idx.extend([kept[0], kept[k - 1], kept[k]]);
            }
            if let [p, q] = cut[..] {
                rim.push((p, q));
            }
        }
        if !mesh.idx.is_empty() {
            b.mat_id(part.mat).add_raw(mesh);
        }
    }
    // The edges of the cut make one ring for every stem.
    while let Some((start, mut at)) = rim.pop() {
        let mut ring = vec![start];
        while key(at) != key(start) {
            let Some(i) = rim.iter().position(|(p, q)| key(*p) == key(at) || key(*q) == key(at)) else { break };
            let (p, q) = rim.swap_remove(i);
            ring.push(at);
            at = if key(p) == key(at) { q } else { p };
        }
        if ring.len() < 5 {
            continue;
        }
        let middle = ring.iter().sum::<Vec3>() / ring.len() as f32;
        let up = vec3(-0.13, 1.0, -0.05).normalize();
        let mut lid = MeshData::default();
        lid.push(middle, up, vec2(middle.x, middle.z));
        for p in &ring {
            lid.push(*p, up, vec2(p.x, p.z));
        }
        let n = ring.len() as u32;
        for i in 0..n {
            let (p, q) = (ring[i as usize] - middle, ring[((i + 1) % n) as usize] - middle);
            let (one, two) = (1 + i, 1 + (i + 1) % n);
            lid.idx.extend(if p.cross(q).y > 0.0 { [0, one, two] } else { [0, two, one] });
        }
        b.mat("wood_fresh").add(lid);
    }
}

fn palm(b: &mut B) {
    // Trunk with the scars of fallen leaves, thickest at the foot
    let n = 150;
    let axis = |f: f32| vec3(0.42 * f * f, f * 5.72 - 0.12, 0.12 * (f * 2.4).sin());
    let rings: Vec<Vec<Vec3>> = (0..=n)
        .map(|i| {
            let f = i as f32 / n as f32;
            let step = (f * 50.0).fract();
            let r = 0.128 + 0.13 * (1.0 - f * 6.0).max(0.0).powi(2) + 0.02 * (f - 0.85).max(0.0) / 0.15 + 0.013 * (1.0 - step);
            (0..18)
                .rev()
                .map(|j| {
                    let a = j as f32 / 18.0 * TAU;
                    let d = vec3(a.cos(), 0.0, a.sin());
                    axis(f) + d * r * (1.0 + 0.07 * fbm(d * 1.5 + Vec3::Y * f * 9.0, 3, 256, 12)) + Vec3::Y * 0.018 * (a * 2.0 + f * 40.0).sin()
                })
                .collect()
        })
        .collect();
    b.mat("bark_palm").loft(&rings, true, true, 60.0);
    roots(b, 0.12, 9);
    let top = axis(1.0);
    // Stubs of cut stalks and matted fibre below the crown
    for i in 0..34 {
        let a = i as f32 * 2.4;
        let d = vec3(a.cos(), 0.0, a.sin());
        let y = -0.62 + 0.019 * i as f32;
        let l = b.rng.range(0.1, 0.22);
        b.vary().cyl(top + d * 0.1 + Vec3::Y * y, top + d * (0.13 + l * 0.6) + Vec3::Y * (y + l), 0.042, 0.02, 6);
    }
    // Young leaves stand up in the middle, older ones arch over, dead ones hang along the trunk
    let count = 44;
    for i in 0..count {
        let age = i as f32 / count as f32;
        let dead = age > 0.76;
        let a = i as f32 * 2.39996 + b.rng.range(-0.15, 0.15);
        let out = vec3(a.cos(), 0.0, a.sin());
        let side = Vec3::Y.cross(out);
        let l = if dead { b.rng.range(1.5, 2.1) } else { b.rng.range(2.5, 3.1) * (0.72 + 0.28 * (age * 5.0).min(1.0)) };
        let mut pitch = if dead { b.rng.range(-0.9, -0.5) } else { 1.38 - 1.45 * age + b.rng.range(-0.08, 0.08) };
        let bend = if dead { 0.95 } else { 0.75 + 0.75 * age + b.rng.range(0.0, 0.2) };
        let lean = b.rng.range(-0.25, 0.25);
        let twist = b.rng.range(-0.45, 0.45);
        let steps = 11;
        let mut p = top + out * 0.07 - Vec3::Y * (0.05 + 0.3 * age);
        let mut path = vec![(p, Vec3::Y, side, 0.0f32)];
        for k in 1..=steps {
            let f = k as f32 / steps as f32;
            pitch = (pitch - bend * (0.35 + 1.3 * f) / steps as f32 * 1.35).max(-1.5);
            let d = (out * pitch.cos() + Vec3::Y * pitch.sin() + side * lean * f * 0.4).normalize();
            p += d * l / steps as f32;
            let s = (side - d * d.dot(side)).normalize();
            let up = s.cross(d) * if s.cross(d).dot(Vec3::Y * pitch.cos() - out * pitch.sin()) < 0.0 { -1.0 } else { 1.0 };
            let (cs, sn) = ((twist * f).cos(), (twist * f).sin());
            path.push((p, up * cs + s * sn, s * cs - up * sn, f));
        }
        b.mat(if dead { "bark_palm" } else { "frond_stalk" }).vary();
        b.tube_r(&path.iter().map(|q| q.0).collect::<Vec<_>>(), &path.iter().map(|q| 0.02 * (1.0 - q.3) + 0.004).collect::<Vec<_>>(), 5);
        b.mat(if dead { "frond_dry" } else { "frond" }).vary();
        let wide = l * 0.27;
        // Leaflets rise from the stalk in a V and fold down towards their tips
        let fold = |q: &(Vec3, Vec3, Vec3, f32), s: f32, across: f32| {
            let v = if dead { -0.9 * across } else { 0.5 * across - 1.15 * across * across * (0.55 + 0.6 * q.3) };
            q.0 + (q.2 * s * across * if dead { 0.55 } else { 0.92 } + q.1 * v) * wide
        };
        for pair in path.windows(2) {
            let (q, r) = (&pair[0], &pair[1]);
            for s in [1.0f32, -1.0] {
                for (c0, c1) in [(0.0f32, 0.5f32), (0.5, 1.0)] {
                    let uv = |c: f32, f: f32| vec2(0.5 + 0.5 * s * c, 1.0 - f);
                    let nrm = (q.1 * 0.9 + q.2 * s * (if c0 > 0.0 { 0.5 } else { -0.1 }) + Vec3::Y * 0.3).normalize();
                    b.card([fold(q, s, c0), fold(q, s, c1), fold(r, s, c1), fold(r, s, c0)], [uv(c0, q.3), uv(c1, q.3), uv(c1, r.3), uv(c0, r.3)], Some(nrm));
                }
            }
        }
    }
    b.mat("bark_palm");
    for i in 0..7 {
        let a = i as f32 * 0.9;
        b.vary().sphere(top + vec3(a.cos() * 0.2, -0.36 - 0.05 * (i % 3) as f32, a.sin() * 0.2), vec3(0.08, 0.1, 0.08), 14);
    }
}

/// Slabs of old ice pushed up through the snow.
fn ice_block(b: &mut B) {
    let slab = |b: &mut B, c: Vec3, h: Vec3, turn: Affine3A, seed: u32| {
        // A block whose faces were split along planes, softened by thaw
        let planes: Vec<(Vec3, f32)> = (0..17)
            .map(|_| {
                let d = (b.rng.dir() * vec3(1.0, 0.55, 1.0)).normalize_or(Vec3::X);
                (d, b.rng.range(0.66, 0.92))
            })
            .collect();
        let (rows, cols) = (26, 44);
        let rings: Vec<Vec<Vec3>> = (0..=rows)
            .map(|i| {
                let e = (i as f32 / rows as f32 - 0.5) * PI * 0.998;
                (0..cols)
                    .rev()
                    .map(|j| {
                        let a = j as f32 / cols as f32 * TAU;
                        let d = vec3(a.cos() * e.cos(), e.sin(), a.sin() * e.cos());
                        // Towards a box, then cut by the planes
                        let m = d.abs().max_element();
                        let mut r = (1.0 / m).min(1.32);
                        for &(n, k) in &planes {
                            let t = d.dot(n);
                            if t > 0.05 {
                                r = r.min(k / t);
                            }
                        }
                        let melt = 1.0 + 0.016 * fbm(d * 3.0, 4, 256, seed) + 0.008 * fbm(d * 11.0, 3, 256, seed + 1);
                        d * r * melt * h
                    })
                    .collect()
            })
            .collect();
        b.at(Affine3A::from_translation(c) * turn, |b| {
            b.mat("ice").vary().loft(&rings, true, true, 28.0);
        });
    };
    slab(b, vec3(-0.06, 0.45, 0.02), vec3(0.46, 0.6, 0.42), rz(9.0) * ry(20.0), 5);
    slab(b, vec3(0.44, 0.24, 0.12), vec3(0.28, 0.4, 0.3), rz(-24.0) * ry(50.0), 15);
    slab(b, vec3(-0.42, 0.16, 0.34), vec3(0.3, 0.27, 0.22), rx(18.0) * ry(-30.0), 25);
    slab(b, vec3(0.1, 0.14, -0.48), vec3(0.34, 0.24, 0.2), rx(-20.0) * ry(8.0), 35);
    for i in 0..9 {
        let a = i as f32 / 9.0 * TAU + b.rng.range(0.0, 0.4);
        let s = b.rng.range(0.05, 0.13);
        let r = b.rng.range(0.6, 0.85);
        let turn = ry(b.rng.range(0.0, 90.0)) * rx(b.rng.range(-30.0, 30.0));
        b.mat("ice").vary().at(t(a.cos() * r, s * 0.6, a.sin() * r) * turn, |b| crag(b, Vec3::ZERO, vec3(s, s * 0.7, s * 0.8), 0.3));
    }
    b.mat("snow");
    mound(b, 0.95, 0.92, 0.15, 0.05, 3);
}

fn mangrove(b: &mut B) {
    b.mat("bark_mangrove");
    for i in 0..13 {
        let a = i as f32 * 2.4;
        let d = vec3(a.cos(), 0.0, a.sin());
        let l = b.rng.range(0.65, 1.35);
        let y = b.rng.range(0.75, 1.5);
        b.vary().tube_r(&spline(&[d * 0.06 + Vec3::Y * y, d * l * 0.45 + Vec3::Y * y * 0.92, d * l * 0.85 + Vec3::Y * y * 0.45, d * l - Vec3::Y * 0.3], 4), &(0..13).map(|k| 0.055 - 0.0022 * k as f32).collect::<Vec<_>>(), 7);
    }
    b.plant("mangrove");
}

fn cactus(b: &mut B) {
    let column = |b: &mut B, path: &[Vec3], r: f32| {
        let path = spline(path, 6);
        let n = path.len();
        let ribs = 15;
        let mut side = Vec3::X;
        let rings: Vec<Vec<Vec3>> = (0..n + 4)
            .map(|i| {
                let (k, cap) = if i < n { (i, 1.0f32) } else { (n - 1, ((4 - (i - n)) as f32 / 4.0 - 0.02).max(0.01)) };
                let d = (path[(k + 1).min(n - 1)] - path[k.saturating_sub(1)]).normalize();
                side = (side - d * d.dot(side)).normalize();
                let up = d.cross(side);
                let round = (1.0 - cap * cap).max(0.0).sqrt();
                let foot = 0.82 + 0.18 * (i as f32 / 5.0).min(1.0);
                let c = path[k] + d * r * round;
                (0..ribs * 4)
                    .map(|j| {
                        let a = j as f32 / (ribs * 4) as f32 * TAU;
                        let rib = 1.0 + 0.12 * (a * ribs as f32).cos() + 0.03 * fbm(vec3(a.cos(), i as f32 * 0.35, a.sin()) * 1.4, 3, 256, 5);
                        c + (side * a.cos() + up * a.sin()) * r * cap * rib * foot
                    })
                    .collect()
            })
            .collect();
        b.mat("cactus").vary().loft(&rings, true, true, 60.0);
        b.mat("bone");
        for i in (1..n - 1).step_by(2) {
            let d = (path[i + 1] - path[i - 1]).normalize();
            for k in 0..ribs {
                if (i / 2 + k) % 2 == 0 {
                    let a = k as f32 / ribs as f32 * TAU;
                    let s = rings[i][k * 4] - path[i];
                    let o = s.normalize();
                    let p = path[i] + s * 0.98;
                    for j in 0..5 {
                        let w = j as f32 / 5.0 * TAU + a;
                        let e = (o * 0.8 + d * w.cos() * 0.9 + d.cross(o) * w.sin() * 0.9).normalize();
                        b.cyl(p, p + e * 0.036, 0.0013, 0.0003, 3);
                    }
                }
            }
        }
    };
    column(b, &[vec3(0.0, -0.1, 0.0), vec3(0.01, 0.7, 0.01), vec3(-0.01, 1.4, 0.0), vec3(0.0, 1.95, 0.0)], 0.17);
    column(b, &[vec3(0.1, 0.72, 0.0), vec3(0.34, 0.76, 0.02), vec3(0.43, 0.95, 0.03), vec3(0.43, 1.42, 0.03)], 0.095);
    column(b, &[vec3(-0.08, 0.98, -0.03), vec3(-0.3, 1.0, -0.08), vec3(-0.38, 1.17, -0.1), vec3(-0.38, 1.6, -0.1)], 0.085);
    b.mat("flower_red");
    for k in 0..8 {
        let a = k as f32 / 8.0 * TAU;
        leaf(b, vec3(0.0, 2.1, 0.0), vec3(a.cos(), 0.9, a.sin()).normalize(), 0.06, 0.035);
    }
}

fn shelf_fungus(b: &mut B, r: f32) {
    for i in 0..4 {
        let s = r * (1.0 - 0.18 * i as f32);
        b.sphere(vec3(0.02 * i as f32, 0.045 * i as f32 - 0.05, 0.0), vec3(s, s * 0.22, s * 0.75), 10);
    }
}

fn stone(b: &mut B, id: &str, filter: &[&str], tris: usize, h: Vec3) {
    // Reaches a little below the ground, so it sits well on slopes.
    b.scan_fit(id, filter, tris, ry(0.0), vec3(0.0, h.y * 0.88, 0.0), h);
}

/// A scan of a rock face has nothing behind it: from its open edge a wall of plain rock goes down into the ground,
/// so that it is a rock from uphill too.
fn outcrop(b: &mut B, id: &str, tris: usize, at: Vec3) {
    const DEPTH: f32 = 1.6;
    const ROWS: usize = 4;
    let key = |p: Vec3| (p * 2000.0).round().as_ivec3();
    let mut edges = HashMap::new();
    for (mat, mesh) in parts(id, &[], tris) {
        for t in mesh.idx.as_chunks::<3>().0 {
            for k in 0..3 {
                let (p, q) = (mesh.pos[t[k] as usize], mesh.pos[t[(k + 1) % 3] as usize]);
                edges.insert((key(p), key(q)), (p, q));
            }
        }
        b.at(Affine3A::from_translation(at), |b| {
            b.mat_id(mat).add_raw(mesh);
        });
    }
    let mut open: Vec<_> = edges.iter().filter(|((p, q), _)| !edges.contains_key(&(*q, *p))).map(|(k, e)| ((k.0.to_array(), k.1.to_array()), *e)).collect();
    open.sort_by_key(|e| e.0);
    // Lumps by place alone, so neighbours meet. None at the edge itself
    let down = |p: Vec3, row: usize| {
        let q = p.with_y(p.y + (-DEPTH - p.y) * row as f32 / ROWS as f32);
        let lump = |seed| fbm(q * 0.8, 3, 64, seed) * 0.7 * (row as f32).min(2.0) * 0.5;
        if row == 0 { p } else { q + vec3(lump(5), 0.0, lump(6)) }
    };
    let mut wall = Soup::default();
    for (_, (p, q)) in open {
        for row in 0..ROWS {
            let corners = [down(q, row), down(p, row), down(p, row + 1), down(q, row + 1)];
            let n = (corners[1] - corners[0]).cross(corners[3] - corners[0]);
            wall.quad(corners, corners.map(|c| planar_uv(c, n)));
        }
    }
    b.mat("rock_brown").at(Affine3A::from_translation(at), |b| b.add(wall.smooth(50.0)));
}

/// Places a scanned rock and returns random points on its upper side.
fn seeds(b: &mut B, id: &str, filter: &[&str], h: Vec3, count: usize) -> Vec<(Vec3, Vec3)> {
    stone(b, id, filter, 2600, h);
    let mut probe = B::new(id);
    stone(&mut probe, id, filter, 2600, h);
    let Model { parts, .. } = probe.finish(id);
    let mesh = &parts[0].mesh;
    // A few veins rather than an even spread
    let centres: Vec<Vec3> = (0..5).map(|_| mesh.pos[b.rng.below(mesh.pos.len())]).collect();
    let mut out: Vec<(Vec3, Vec3)> = Vec::new();
    for _ in 0..count * 400 {
        let i = b.rng.below(mesh.pos.len());
        let (p, n) = (mesh.pos[i], mesh.nrm[i]);
        let near = centres.iter().map(|c| c.distance(p)).fold(f32::INFINITY, f32::min);
        let free = out.iter().all(|o| o.0.distance(p) > 0.03);
        if p.y > 0.1 && n.y > -0.3 && free && b.rng.f() < (1.0 - near / 0.45).max(0.02) {
            out.push((p, n));
        }
        if out.len() == count {
            break;
        }
    }
    out
}

fn ore(b: &mut B, id: &str, filter: &[&str], h: Vec3, mat: &str, count: usize, size: f32) {
    for (p, n) in seeds(b, id, filter, h, count) {
        let r = size * b.rng.range(0.3, 1.1);
        b.mat(mat).vary();
        chunk(b, p - n * r * 0.3, n, r);
    }
}

/// Angular lump half sunk into a surface.
fn chunk(b: &mut B, p: Vec3, n: Vec3, r: f32) {
    let q = Quat::from_rotation_arc(Vec3::Y, n) * Quat::from_rotation_y(b.rng.range(0.0, TAU));
    b.at(Affine3A::from_rotation_translation(q, p), |b| crag(b, Vec3::ZERO, vec3(r, r * 0.62, r * 0.85), 0.3));
}

/// Irregular faceted block.
/// A stone rounded by water, closed all around.
fn cobble(b: &mut B, h: Vec3, seed: u32) {
    let (rings, seg) = (8, 13);
    let list: Vec<Vec<Vec3>> = (0..=rings)
        .map(|i| {
            let up = (i as f32 / rings as f32 * 0.96 + 0.02) * PI;
            (0..seg)
                .rev()
                .map(|j| {
                    let a = j as f32 / seg as f32 * TAU;
                    // The poles, where the texture is pinched, lie at the sides.
                    let d = vec3(-up.cos(), a.sin() * up.sin(), a.cos() * up.sin());
                    // Broad dents and a flat side or two, so that it is no ball.
                    d * (0.94 + 0.3 * fbm(d * 1.1, 2, 256, seed)).min(1.0 / (d.x * 0.5 + d.y * 0.7).abs().max(0.95)) * h
                })
                .collect()
        })
        .collect();
    b.loft(&list, true, true, 50.0);
}

pub fn crag(b: &mut B, c: Vec3, h: Vec3, rough: f32) {
    let sides = 7;
    let rings: Vec<Vec<Vec3>> = [(-1.0f32, 0.72f32), (-0.55, 1.0), (0.2, 0.95), (0.75, 0.7), (1.0, 0.34)]
        .iter()
        .map(|&(y, r)| {
            (0..sides)
                .rev()
                .map(|i| {
                    let a = (i as f32 + b.rng.range(-0.3, 0.3)) / sides as f32 * TAU;
                    let k = r * (1.0 + b.rng.range(-rough, rough));
                    c + vec3(a.cos() * k, y + b.rng.range(-rough, rough) * 0.3, a.sin() * k) * h
                })
                .collect()
        })
        .collect();
    b.loft(&rings, true, true, 18.0);
}

/// Six-sided crystal with a pointed end.
pub fn crystal(b: &mut B, p: Vec3, n: Vec3, l: f32, r: f32) {
    let q = Quat::from_rotation_arc(Vec3::Y, n) * Quat::from_rotation_y(b.rng.range(0.0, TAU));
    let tip = vec3(b.rng.range(-0.3, 0.3) * r, l, b.rng.range(-0.3, 0.3) * r);
    let ring = |y: f32, k: f32| -> Vec<Vec3> {
        (0..6)
            .rev()
            .map(|i| {
                let a = i as f32 / 6.0 * TAU;
                vec3(a.cos() * r * k, y, a.sin() * r * k * 0.85)
            })
            .collect()
    };
    let rings = [ring(0.0, 0.85), ring(l * 0.72, 1.0), ring(l, 0.02).into_iter().map(|p| p + tip.with_y(0.0)).collect()];
    b.at(Affine3A::from_rotation_translation(q, p), |b| {
        b.vary().loft(&rings, true, true, 12.0);
    });
}

/// Heap with an uneven surface, edges slightly below the ground.
pub fn mound(b: &mut B, rx: f32, rz: f32, h: f32, rough: f32, seed: u32) {
    let (rings, seg) = (9, 28);
    let at = |i: usize, j: usize| {
        let f = i as f32 / rings as f32;
        let a = j as f32 / seg as f32 * TAU;
        let d = vec3(a.cos(), 0.0, a.sin());
        let wob = 1.0 + 0.12 * fbm(d * 1.7, 2, 256, seed);
        let p = vec3(d.x * rx, 0.0, d.z * rz) * f * wob;
        let y = h * (1.0 - f * f).powf(0.85) + rough * fbm(p * 5.0 + Vec3::Y * 3.3, 3, 256, seed) * (1.0 - f.powi(4)) - 0.04 * f;
        p.with_y(y)
    };
    let list: Vec<Vec<Vec3>> = (0..=rings).rev().map(|i| (0..seg).rev().map(|j| at(i, j) + if i == 0 { vec3(0.001 * (j as f32).cos(), 0.0, 0.001 * (j as f32).sin()) } else { Vec3::ZERO }).collect()).collect();
    b.loft(&list, true, false, 60.0);
}

fn bones(b: &mut B) {
    b.mat("bone");
    for _ in 0..10 {
        let a = b.rng.range(0.0, 180.0);
        let l = b.rng.range(0.13, 0.24);
        let (x, z, y) = (b.rng.range(-0.2, 0.2), b.rng.range(-0.2, 0.2), b.rng.range(0.02, 0.09));
        let lift = b.rng.range(-10.0, 10.0);
        b.vary().at(t(x, y, z) * ry(a) * rz(lift), |b| {
            b.tube_r(&[Vec3::X * -l, Vec3::X * -l * 0.6, vec3(0.0, 0.006, 0.0), Vec3::X * l * 0.6, Vec3::X * l], &[0.021, 0.013, 0.011, 0.013, 0.02], 8);
            for s in [1.0f32, -1.0] {
                for k in [1.0f32, -1.0] {
                    b.sphere(vec3(s * l, 0.0, k * 0.014), vec3(0.02, 0.018, 0.017), 8);
                }
            }
        });
    }
    // Ribs
    for i in 0..7 {
        let x = -0.18 + 0.05 * i as f32;
        let r = 0.13 - 0.01 * (i as f32 - 3.0).abs();
        let path: Vec<Vec3> = (0..=8).map(|k| {
            let a = -0.15 + 2.5 * k as f32 / 8.0;
            vec3(x + 0.02 * a, a.sin() * r * 1.1, 0.1 - a.cos() * r)
        }).collect();
        b.tube_r(&path, &[0.009, 0.0085, 0.008, 0.008, 0.0075, 0.007, 0.0065, 0.006, 0.004], 6);
    }
    // Skull
    b.at(t(0.2, 0.08, -0.16) * ry(35.0) * rx(8.0), |b| {
        b.sphere(vec3(0.0, 0.02, 0.05), vec3(0.055, 0.052, 0.075), 16);
        b.loft(&[(0.045f32, 0.042f32, 0.0f32), (0.036, 0.03, -0.07), (0.028, 0.022, -0.13), (0.02, 0.014, -0.165)].map(|(w, h, z)| {
            (0..10).map(|i| {
                let a = i as f32 / 10.0 * TAU;
                vec3(a.cos() * w, a.sin() * h, z)
            }).rev().collect::<Vec<_>>()
        }), true, true, 50.0);
        b.mat("nose");
        for s in [1.0f32, -1.0] {
            b.sphere(vec3(s * 0.041, 0.018, -0.015), vec3(0.016, 0.019, 0.02), 10);
        }
        b.mat("tooth");
        for i in 0..6 {
            for s in [1.0f32, -1.0] {
                b.cyl(vec3(s * (0.03 - 0.0025 * i as f32), -0.018, -0.05 - 0.02 * i as f32), vec3(s * (0.03 - 0.0025 * i as f32), -0.038, -0.052 - 0.02 * i as f32), 0.0055, 0.002, 5);
            }
        }
    });
}
