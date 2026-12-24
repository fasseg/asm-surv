//! Tools, weapons and ammunition: grip at the origin, business end towards -z.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use crate::made::has as made;
use crate::mats::Mat;
use crate::worn::{Mark, Touch};
use crate::mb::{B, rx, ry, rz, spline, t};
use crate::rig::{Bone, Clip, Key, Skeleton};
use crate::texgen::{label, screen};

/// Made models come with the triangles the game shows: taking more away tears their patchwork of texture.
pub const FULL: usize = 9000;

pub fn build(b: &mut B, name: &str) -> bool {
    // Head up in the source: lay the haft down, head axis upright.
    let hammer = rz(90.0) * rx(-90.0);
    let axe = rz(180.0) * rx(-90.0);
    let gun = ry(90.0);
    match name {
        "tool_hatchet_stone" if made("tool_hatchet_stone") => hold(b, "tool_hatchet_stone", &[], 7000, rz(-90.0) * ry(-90.0), [0.5, 0.5, 0.8], 0.45),
        "tool_hatchet_stone" => {
            haft(b, 0.12, -0.36, 0.017, "wood_fresh");
            b.at(t(0.0, 0.05, -0.32) * rx(-90.0), |b| {
                knapped(b, 0.19, 0.056, 0.019, |f| (0.42 + 0.58 * f.powf(1.4) - (f - 0.93).max(0.0) * 1.6, (0.75 + f).min(1.0) * (1.0 - f.powi(3)).max(0.03)), "stone_knapped");
            });
            lashing(b, -0.32, 0.02, 0.029);
        }
        "tool_hatchet_metal" => hold(b, "wooden_axe_03", &[], 3900, axe, [0.5, 0.5, 0.8], 0.44),
        "tool_pickaxe_stone" if made(name) => hold_haft(b, name, FULL, hammer, [0.5, 0.5, 0.66], 0.76, 0.0195, -0.36),
        "tool_pickaxe_stone" => {
            haft(b, 0.25, -0.5, 0.019, "wood_fresh");
            for (s, l) in [(1.0f32, 0.26), (-1.0, 0.2)] {
                b.at(t(0.0, 0.0, -0.46) * rx(98.0 * s), |b| flint(b, l, 0.032, 0.024, 0.0, "stone_knapped"));
            }
            lashing(b, -0.46, 0.025, 0.028);
        }
        "tool_pickaxe_metal" => hold(b, "picke_dirty_01", &[], 6200, hammer, [0.5, 0.5, 0.62], 0.85),
        "tool_shovel" => hold(b, "rusted_spade_01", &[], 8000, rx(90.0), [0.5, 0.5, 0.62], 1.05),
        "tool_hammer" => hold(b, "cross_pein_hammer", &[], 2100, hammer, [0.5, 0.5, 0.8], 0.33),
        "tool_wrench" => hold(b, "adjustable_wrench", &[], 4500, hammer, [0.5, 0.5, 0.8], 0.29),
        "tool_drill" => hold(b, "Drill_01", &[], 2900, ry(-90.0), [0.5, 0.5, 0.6], 0.24),
        "tool_knife" => hold(b, "fish_knife", &[], 2700, rx(-90.0), [0.5, 0.5, 0.74], 0.235),
        "tool_sickle" if made(name) => hold_haft(b, name, FULL, ry(-90.0), [0.5, 0.94, 0.74], 0.34, 0.0165, -0.1),
        "tool_sickle" => sickle(b),
        "tool_chainsaw" if made(name) => made_chainsaw(b),
        "tool_chainsaw" => chainsaw(b),
        "tool_scanner" if made(name) => {
            hold_gun(b, name, FULL, ry(180.0), [0.5, 0.451, 0.625], 0.24, [0.78, 0.7]);
            b.at(t(0.0, 0.09, 0.0915) * rx(-20.0), |b| {
                b.mat("plastic_black").cube(Vec3::ZERO, vec3(0.047, 0.034, 0.008), 0.004);
                b.mat("screen").decal(vec3(0.0, 0.0, 0.0085), vec3(0.041, 0.0, 0.0), vec3(0.0, 0.028, 0.0), screen(0));
            });
            b.mat("glow_cyan").sphere(vec3(0.0, 0.072, -0.09), Vec3::splat(0.009), 12);
        }
        "tool_scanner" => scanner(b),
        "tool_torch" if made(name) => made_torch(b),
        "tool_torch" => torch(b),
        "tool_flashlight" => {
            hold(b, "small_plastic_torch", &[], 9000, ry(180.0), [0.5, 0.42, 0.62], 0.21);
            b.mat("glow_white").cyl(vec3(0.0206, 0.004, -0.1262), vec3(0.0206, 0.004, -0.1268), 0.0225, 0.0225, 24);
        },
        "tool_hammer_stone" if made(name) => hold_haft(b, name, FULL, hammer, [0.5, 0.5, 0.75], 0.48, 0.0165, -0.25),
        "tool_hammer_stone" => {
            haft(b, 0.12, -0.33, 0.0165, "wood_fresh");
            b.scan_in("stone_01", &[], 1600, rz(90.0), vec3(0.0, 0.0, -0.3), vec3(0.045, 0.078, 0.045));
            lashing(b, -0.3, 0.031, 0.034);
        }
        "tool_knife_stone" if made(name) => hold_haft(b, name, FULL, hammer, [0.5, 0.5, 0.83], 0.26, 0.0155, -0.065),
        "tool_knife_stone" => {
            b.mat("wood_fresh").cyl(vec3(0.0, 0.0, 0.062), vec3(0.0, 0.0, -0.05), 0.0135, 0.0125, 16);
            b.at(t(0.0, 0.0, -0.035), |b| flint(b, 0.15, 0.021, 0.0075, 0.0, "stone_knapped"));
            bandage(b, "leather", |_| 0.0145, 0.052, -0.052, 0.013, 9.0);
            b.mat("rope").wrap(vec3(0.0, 0.0, -0.036), vec3(0.0, 0.0, -0.062), 0.0145, 0.0019, 8);
        }
        "wpn_dagger_bone" if made(name) => hold_haft(b, name, FULL, hammer, [0.5, 0.5, 0.79], 0.3, 0.0155, -0.045),
        "wpn_dagger_bone" => {
            // A split long bone ground to a point, the joint is the pommel
            let keys = [[0.078, 0.004, 0.004, 0.0], [0.074, 0.017, 0.012, 0.0], [0.062, 0.021, 0.0145, 0.0], [0.05, 0.016, 0.012, 0.0], [0.03, 0.0125, 0.0105, 0.0], [-0.03, 0.0125, 0.0095, 0.0], [-0.06, 0.0165, 0.0085, 0.0],
                [-0.1, 0.0165, 0.0068, 0.002], [-0.15, 0.0125, 0.005, 0.004], [-0.19, 0.0075, 0.0033, 0.006], [-0.215, 0.0015, 0.0012, 0.008]];
            let along: Vec<Vec3> = spline(&keys.iter().map(|k| vec3(k[0], k[1], k[2])).collect::<Vec<_>>(), 4);
            let lifts: Vec<Vec3> = spline(&keys.iter().map(|k| vec3(k[0], k[3], 0.0)).collect::<Vec<_>>(), 4);
            let rings: Vec<Vec<Vec3>> = along
                .iter()
                .zip(&lifts)
                .map(|(k, l)| {
                    let (z, h, w, lift) = (k.x, k.y.max(0.001), k.z.max(0.001), l.y);
                    (0..18)
                        .rev()
                        .map(|k| {
                            let a = k as f32 / 18.0 * TAU;
                            // The knob has two lobes, the blade a hollow side.
                            let lobe = if z > 0.055 { 1.0 - 0.22 * (a * 2.0).cos().max(0.0) } else { 1.0 };
                            let hollow = if z < -0.05 && a.cos() > 0.0 { 0.35 } else { 1.0 };
                            vec3(a.cos() * w * hollow, a.sin() * h * lobe + lift, z)
                        })
                        .collect()
                })
                .collect();
            b.mat("bone").vary().loft(&rings, true, true, 50.0);
            bandage(b, "leather_dark", |_| 0.0128, 0.046, -0.044, 0.012, 8.0);
            b.mat("rope").wrap(vec3(0.0, 0.0, -0.034), vec3(0.0, 0.0, -0.05), 0.0135, 0.0018, 5);
        }
        "tool_shovel_wood" if made(name) => hold_haft(b, name, FULL, rz(180.0) * rx(90.0) * rz(42.3), [0.5, 0.5, 0.64], 1.01, 0.0165, -0.3),
        "tool_shovel_wood" => {
            haft(b, 0.36, -0.42, 0.0165, "wood_fresh");
            b.mat("wood").vary().at(t(0.0, 0.0, -0.36), |b| {
                let rows = 14;
                let rings: Vec<Vec<Vec3>> = (0..=rows)
                    .map(|i| {
                        let f = i as f32 / rows as f32;
                        let w = 0.088 * (f * 9.0).min(1.0).sqrt() * (1.0 - (f - 0.55).max(0.0).powi(2) * 2.2);
                        (0..18)
                            .rev()
                            .map(|k| {
                                let a = k as f32 / 18.0 * TAU;
                                let x = a.cos();
                                let y = a.sin() * 0.0085 * (1.0 - f * 0.55) + x * x * 0.018 - f * f * 0.02;
                                vec3(x * w, y, -0.29 * f)
                            })
                            .collect()
                    })
                    .collect();
                b.loft(&rings, true, true, 40.0);
            });
            lashing(b, -0.385, 0.018, 0.024);
        }
        "wpn_club" => club(b),
        "wpn_mace" if made(name) => hold_haft(b, name, FULL, hammer * rx(-7.1), [0.73, 0.5, 0.82], 0.69, 0.017, -0.4),
        "wpn_mace" => mace(b),
        "wpn_spear_stone" => {
            haft(b, 0.85, -0.95, 0.016, "wood_fresh");
            b.at(t(0.0, 0.0, -0.9) * rz(20.0), |b| flint(b, 0.24, 0.036, 0.013, 0.03, "stone_knapped"));
            lashing(b, -0.925, 0.0165, 0.02);
            bandage(b, "leather", |_| 0.0185, 0.09, -0.09, 0.017, 12.0);
            bandage(b, "leather", |_| 0.0185, -0.29, -0.43, 0.017, 9.0);
        }
        "wpn_spear_metal" if made(name) => {
            b.mat("rust_dark").cyl(vec3(0.0, 0.0, 0.85), vec3(0.0, 0.0, -0.8), 0.015, 0.015, 12);
            spear_head(b, name, -1.17, 0.52, 1.0);
            b.mat("leather_dark").wrap(vec3(0.0, 0.0, 0.1), vec3(0.0, 0.0, -0.1), 0.017, 0.004, 16);
        }
        "wpn_spear_metal" => {
            b.mat("rust_dark").cyl(vec3(0.0, 0.0, 0.85), vec3(0.0, 0.0, -0.85), 0.015, 0.015, 12);
            side(b, |b| {
                b.mat("steel_bright").at(t(1.0, 0.0, 0.0), |b| {
                    let poly = [vec2(-0.17, -0.014), vec2(-0.08, -0.034), vec2(0.0, -0.036), vec2(0.17, 0.0), vec2(0.0, 0.036), vec2(-0.08, 0.034), vec2(-0.17, 0.014)];
                    b.blade(&poly, |p| 0.006 * (1.0 - (p.y.abs() / 0.036).powi(2)).max(0.08) * if p.x > 0.1 { 0.3 } else { 1.0 });
                });
            });
            b.mat("steel_dark").cyl(vec3(0.0, 0.0, -0.78), vec3(0.0, 0.0, -0.89), 0.021, 0.018, 12);
            b.mat("leather_dark").wrap(vec3(0.0, 0.0, 0.1), vec3(0.0, 0.0, -0.1), 0.017, 0.004, 16);
            b.mat("linen_red").wrap(vec3(0.0, 0.0, -0.7), vec3(0.0, 0.0, -0.76), 0.018, 0.005, 5);
        }
        "wpn_sword" => hold(b, "wooden_handle_saber", &[], 4000, axe, [0.5, 0.5, 0.89], 0.94),
        "wpn_machete" => hold(b, "machete", &[], 3000, axe, [0.5, 0.5, 0.85], 0.72),
        "wpn_arc_blade" if made(name) => made_arc_blade(b),
        "wpn_arc_blade" => arc_blade(b),
        "wpn_bow" => bow(b),
        "wpn_bow_compound" => compound_bow(b),
        "wpn_crossbow" if made(name) => made_crossbow(b),
        "wpn_crossbow" => crossbow(b),
        "wpn_pipe_pistol" if made(name) => {
            hold_gun(b, name, FULL, ry(90.0), [0.5, 0.616, 0.65], 0.25, [0.8, 0.78]);
            b.mat("steel").cube(vec3(0.0, 0.063, -0.15), vec3(0.0015, 0.005, 0.004), 0.0005);
        }
        "wpn_pipe_pistol" => pipe_pistol(b),
        "wpn_revolver" if made(name) => made_revolver(b),
        "wpn_revolver" => revolver(b),
        "wpn_pistol" => {
            b.skeleton = Some(held());
            let into = foot("service_pistol", &["=service_pistol_pistol_a"]) - foot("service_pistol", &["magazine_loaded"]);
            let groups: [(&[&str], _, _); 3] = [
                (&["pistol_a", "hammer_a", "trigger_a"], None, Vec3::ZERO),
                (&["slide_a"], SLIDE, Vec3::ZERO),
                (&["magazine_loaded"], MAG, into + Vec3::Y * 0.004),
            ];
            hold_parts(b, "service_pistol", &groups, 6500, gun, [0.5, 0.42, 0.75], 0.205);
        }
        "wpn_smg" if made(name) => made_smg(b),
        "wpn_smg" => smg(b),
        "wpn_rifle_bolt" => rifle(b, &["!scope", "!bulle", "!62_bolt"], 1.12),
        "wpn_sniper" => sniper(b),
        "wpn_rifle_auto" if made(name) => made_rifle_auto(b),
        "wpn_rifle_auto" => rifle_auto(b),
        "wpn_shotgun" if made(name) => made_shotgun(b),
        "wpn_shotgun" => shotgun(b),
        "wpn_flamethrower" if made(name) => made_flamethrower(b),
        "wpn_flamethrower" => flamethrower(b),
        "wpn_launcher" if made(name) => made_launcher(b),
        "wpn_launcher" => launcher(b),
        "wpn_coilgun" if made(name) => made_coilgun(b),
        "wpn_coilgun" => coilgun(b),
        "wpn_laser_pistol" if made(name) => made_laser_pistol(b),
        "wpn_laser_pistol" => laser_pistol(b),
        "wpn_laser_rifle" if made(name) => made_laser_rifle(b),
        "wpn_laser_rifle" => laser_rifle(b),
        "wpn_plasma_rifle" if made(name) => made_plasma_rifle(b),
        "wpn_plasma_rifle" => plasma_rifle(b),
        "wpn_tesla" if made(name) => made_tesla(b),
        "wpn_tesla" => tesla(b),
        "wpn_railgun" if made(name) => made_railgun(b),
        "wpn_railgun" => railgun(b),
        "wpn_sling" => {
            b.skeleton = Some(held());
            b.bone(POUCH).mat("leather").at(t(0.0, -0.42, 0.0), |b| {
                b.sheet(10, 6, vec2(0.16, 0.08), |u, v| {
                    let (x, z) = ((0.5 - u) * 0.15, (v - 0.5) * 0.075 * (u * PI).sin().max(0.15));
                    vec3(x, x * x * 6.0 + z * z * 8.0 - 0.02, z)
                });
                b.sheet(10, 6, vec2(0.16, 0.08), |u, v| {
                    let (x, z) = ((u - 0.5) * 0.15, (v - 0.5) * 0.075 * (u * PI).sin().max(0.15));
                    vec3(x, x * x * 6.0 + z * z * 8.0 - 0.023, z)
                });
            });
            b.bone(ARROW).at(t(0.0, -0.385, 0.0), |b| {
                b.scan_in("stone_01", &[], 300, ry(20.0), Vec3::ZERO, Vec3::splat(0.032));
            });
            b.bone(POUCH).mat("rope");
            for s in [1.0f32, -1.0] {
                b.cable(&[vec3(s * 0.072, -0.41, 0.0), vec3(s * 0.05, -0.25, 0.005), vec3(s * 0.012, -0.05, 0.0), vec3(s * 0.008, 0.05, 0.0)], 0.0035, 6);
            }
            b.torus(vec3(0.0, 0.07, 0.0), Vec3::Z, 0.018, 0.0035, 14, 6);
            b.bone(None);
        }
        "wpn_grenade" if made(name) => {
            b.scan_in(name, &[], FULL, ry(0.0), vec3(0.004, 0.0105, 0.0), vec3(0.05, 0.0625, 0.05));
        }
        "wpn_grenade" => grenade(b),
        "wpn_molotov" if made(name) => {
            // The rag hangs to one side, the bottle stands in the middle.
            b.scan(name, &[], FULL, t(-0.017, 0.0125, 0.0057) * Affine3A::from_scale(Vec3::splat(0.95)));
            b.mat("ember").sphere(vec3(-0.0525, 0.0135, -0.0084), vec3(0.003, 0.003, 0.005), 8);
        }
        "wpn_molotov" => {
            b.mat("glass_amber").lathe(
                &[(0.0, -0.13), (0.032, -0.13), (0.036, -0.124), (0.036, 0.02), (0.03, 0.045), (0.015, 0.075), (0.0135, 0.12), (0.016, 0.122), (0.016, 0.135), (0.0, 0.135)],
                20, TAU);
            b.mat("linen").vary();
            for (turn, long) in [(0.0f32, 1.0f32), (100.0, 0.7), (215.0, 0.85)] {
                b.at(ry(turn), |b| {
                    let path = spline(&[vec3(0.002, 0.1, 0.0), vec3(0.003, 0.142, 0.0), vec3(0.014, 0.165 * long.powf(0.3), 0.003), vec3(0.034, 0.158 * long, 0.007), vec3(0.047, 0.128 * long, 0.005)], 5);
                    let rings: Vec<Vec<Vec3>> = path
                        .iter()
                        .enumerate()
                        .map(|(i, c)| {
                            let f = i as f32 / (path.len() - 1) as f32;
                            let d = (path[(i + 1).min(path.len() - 1)] - path[i.saturating_sub(1)]).normalize();
                            let (right, w) = (Vec3::Z, 0.0055 + 0.0085 * f);
                            let up = right.cross(d);
                            let wave = |u: f32| (u * 4.0 + f * 5.0 + turn).sin() * 0.0025 * f;
                            [(1.0f32, 0.0f32), (0.4, -1.0), (-0.4, -1.0), (-1.0, 0.0), (-0.4, 1.0), (0.4, 1.0)].iter().map(|&(u, v)| *c + right * u * w + up * (v * 0.0013 + wave(u))).collect()
                        })
                        .collect();
                    b.loft(&rings, true, true, 60.0);
                });
            }
            b.wrap(vec3(0.0, 0.098, 0.0), vec3(0.0, 0.116, 0.0), 0.0146, 0.002, 5);
            b.mat("label").at(ry(20.0), |b| {
                for k in 0..6 {
                    let r = label("paper");
                    let (a, w) = ((k as f32 - 2.5) * 10.0, 0.0365);
                    b.at(ry(a), |b| {
                        b.decal(vec3(0.0, -0.05, w), vec3(w * 5.0f32.to_radians().tan(), 0.0, 0.0), vec3(0.0, 0.028, 0.0), [r[0] + r[2] * k as f32 / 6.0, r[1], r[2] / 6.0, r[3]]);
                    });
                }
            });
            b.mat("ember").sphere(vec3(0.047, 0.127, 0.005), vec3(0.002, 0.003, 0.009), 8);
        }
        "wpn_mine" if made(name) => {
            // Flatter than it was made and cut off below, where it bulges
            let place = t(0.0, 0.0008, 0.0) * Affine3A::from_scale(vec3(1.0, 0.75, 1.0)) * rz(-1.2) * rx(-38.4);
            for (mat, mut mesh) in crate::scan::parts(name, &[], FULL) {
                mesh.transform(&place);
                mesh.pos.iter_mut().for_each(|p| p.y = p.y.max(-0.03));
                b.mat_id(mat);
                b.add_raw(mesh);
            }
            b.mat("glow_red").sphere(vec3(0.0, 0.038, 0.0), vec3(0.008, 0.005, 0.008), 10);
        }
        "wpn_mine" => {
            b.mat("paint_olive").lathe(&[(0.0, -0.03), (0.13, -0.03), (0.14, -0.022), (0.14, 0.012), (0.125, 0.022), (0.0, 0.022)], 32, TAU);
            b.mat("steel_dark").lathe(&[(0.07, 0.02), (0.07, 0.034), (0.062, 0.038), (0.0, 0.038)], 24, TAU);
            b.mat("iron_raw");
            for i in 0..8 {
                let d = Vec2::from_angle(i as f32 * TAU / 8.0);
                b.bolt(vec3(d.x * 0.108, 0.022, d.y * 0.108), Vec3::Y, 0.008);
            }
            for i in 0..3 {
                let d = Vec2::from_angle(i as f32 * TAU / 3.0 + 0.4);
                b.cyl(vec3(d.x * 0.03, 0.036, d.y * 0.03), vec3(d.x * 0.045, 0.066, d.y * 0.045), 0.0025, 0.002, 6);
            }
            b.mat("glow_red").sphere(vec3(0.0, 0.039, 0.0), vec3(0.008, 0.005, 0.008), 10);
            b.mat("label").decal(vec3(0.0, 0.0225, 0.099), vec3(0.026, 0.0, 0.0), vec3(0.0, 0.0, -0.013), label("danger"));
        }
        "ammo_arrow" => arrow(b, 0.72, 0.0042, false),
        "ammo_bolt" => arrow(b, 0.38, 0.0055, true),
        _ => return false,
    }
    true
}

/// Bones of the moving parts, all at the origin. The app moves them while reloading and drawing.
const HELD_BONES: [&str; 14] =
    ["root", "mag", "slide", "string_u", "string_l", "limb_u", "limb_l", "arrow", "drum", "cam_u", "cam_l", "cable_a", "cable_b", "pouch"];
const MAG: Option<u32> = Some(1);
const SLIDE: Option<u32> = Some(2);
const STRINGS: [Option<u32>; 2] = [Some(3), Some(4)];
const LIMBS: [Option<u32>; 2] = [Some(5), Some(6)];
const ARROW: Option<u32> = Some(7);
const DRUM: Option<u32> = Some(8);
const CAMS: [Option<u32>; 2] = [Some(9), Some(10)];
const CABLES: [Option<u32>; 2] = [Some(11), Some(12)];
const POUCH: Option<u32> = Some(13);

/// Comes right after the animals.
pub fn held() -> usize {
    super::chars::COUNT + super::animals::COUNT
}

pub fn skeleton() -> Skeleton {
    let bones: Vec<Bone> = HELD_BONES
        .iter()
        .enumerate()
        .map(|(i, n)| Bone { name: (*n).into(), parent: (i > 0).then_some(0), pos: Vec3::ZERO, rot: Quat::IDENTITY })
        .collect();
    let rest: Vec<Key> = bones.iter().map(|b| Key { pos: b.pos, rot: b.rot }).collect();
    Skeleton { name: "held".into(), bones, clips: vec![Clip { name: "idle".into(), looped: true, frames: vec![rest; 2] }] }
}

/// Places a scan so that the point `grip` (0..1 within its turned bounds) is at the origin.
fn hold(b: &mut B, id: &str, filter: &[&str], tris: usize, rot: Affine3A, grip: [f32; 3], length: f32) {
    hold_parts(b, id, &[(filter, None, Vec3::ZERO)], tris, rot, grip, length);
}

/// A made tool on a haft. Its shaft gets the radius `r` where the hand is and runs along z through the origin, up to
/// `until`, where the head begins.
#[allow(clippy::too_many_arguments)]
fn hold_haft(b: &mut B, id: &str, tris: usize, rot: Affine3A, grip: [f32; 3], length: f32, r: f32, until: f32) {
    let mut parts = crate::scan::parts(id, &[], tris);
    let bounds = |parts: &[(crate::mats::MatId, crate::mb::MeshData)], near: &dyn Fn(Vec3) -> bool| {
        let all = parts.iter().flat_map(|(_, m)| &m.pos).filter(|p| near(**p));
        all.fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)))
    };
    parts.iter_mut().for_each(|(_, m)| m.transform(&rot));
    let (lo, hi) = bounds(&parts, &|_| true);
    let place = Affine3A::from_scale(Vec3::splat(length / (hi.z - lo.z))) * Affine3A::from_translation(-(lo + (hi - lo) * Vec3::from(grip)));
    parts.iter_mut().for_each(|(_, m)| m.transform(&place));

    let shaft_at = |z: f32| bounds(&parts, &|p| (p.z - z).abs() < 0.03 && p.truncate().length() < 0.06);
    let ((lo, hi), (far_lo, far_hi)) = (shaft_at(0.0), shaft_at(until * 0.5));
    let here = (lo + hi) * 0.5;
    // The direction of a short grip cannot be measured.
    let there = if until < -0.15 { (far_lo + far_hi) * 0.5 } else { here };
    let wide = (hi - lo).truncate().element_sum() * 0.25;
    for (mat, mut mesh) in parts {
        for p in &mut mesh.pos {
            let from = p.truncate() - here.lerp(there, p.z / (until * 0.5)).truncate();
            // The ends of a head may hang down beside the shaft.
            let shaft = ((p.z - until) / 0.08).clamp(0.0, 1.0) * (2.8 - from.length() / wide).clamp(0.0, 1.0);
            *p = (from * (1.0 + (r / wide - 1.0) * shaft)).extend(p.z);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
}

/// The made upper end of a spear, standing upright in its file: `tip` and `length` along z, the stick below its binding
/// vanishes in the haft of the game. `wide` makes it wider than the length alone would.
fn spear_head(b: &mut B, id: &str, tip: f32, length: f32, wide: f32) {
    let mut parts = crate::scan::parts(id, &[], FULL);
    parts.iter_mut().for_each(|(_, m)| m.transform(&(rz(90.0) * rx(-90.0))));
    let bounds = |from: f32| {
        let all = parts.iter().flat_map(|(_, m)| &m.pos).filter(|p| p.z > from);
        all.fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)))
    };
    let (lo, hi) = bounds(f32::NEG_INFINITY);
    let (foot_lo, foot_hi) = bounds(hi.z - (hi.z - lo.z) * 0.06);
    let (s, foot) = (length / (hi.z - lo.z), (foot_lo + foot_hi) * 0.5);
    let m = t(0.0, 0.0, tip) * Affine3A::from_scale(vec3(s * wide, s * wide, s)) * t(-foot.x, -foot.y, -lo.z);
    for (mat, mut mesh) in parts {
        mesh.transform(&m);
        for p in mesh.pos.iter_mut().filter(|p| p.z > tip + length * 0.77) {
            *p = (p.truncate() * 0.75).extend(p.z);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
}

/// A made tool with a pistol grip, of which `grip` is the point that comes to the origin. What hangs below the trigger is
/// slimmed by `slim`, sideways and lengthwise, around the place where the hand of `arms.rs` closes.
fn hold_gun(b: &mut B, id: &str, tris: usize, rot: Affine3A, grip: [f32; 3], length: f32, slim: [f32; 2]) {
    let mut parts = crate::scan::parts(id, &[], tris);
    parts.iter_mut().for_each(|(_, m)| m.transform(&rot));
    let (lo, hi) = parts.iter().flat_map(|(_, m)| &m.pos).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)));
    let place = Affine3A::from_scale(Vec3::splat(length / (hi.z - lo.z))) * Affine3A::from_translation(-(lo + (hi - lo) * Vec3::from(grip)));
    for (mat, mut mesh) in parts {
        mesh.transform(&place);
        for p in &mut mesh.pos {
            let much = ((0.015 - p.y) / 0.025).clamp(0.0, 1.0);
            let middle = 0.024 - 0.22 * (p.y + 0.038);
            p.x *= 1.0 + (slim[0] - 1.0) * much;
            p.z = middle + (p.z - middle) * (1.0 + (slim[1] - 1.0) * much);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
}

/// A made gun: `along` gives places along it, from the muzzle (0) to the butt (1), and their z in the game. `grip` is the
/// height (0..1) that comes to y = 0, `scale` the size of the rest. Below the trigger it is slimmed as in `hold_gun`.
/// `cage` = height of an axis, factor, where it begins, is full, ends to be full, ends: makes a stretch of it thinner.
#[allow(clippy::too_many_arguments)]
fn made_gun(b: &mut B, id: &str, rot: Affine3A, grip: f32, length: f32, along: &[(f32, f32)], wide: f32, slim: [f32; 2], cage: Option<(f32, f32, [f32; 4])>) {
    for (mat, mesh) in gun_parts(id, rot, grip, length, along, wide, slim, cage) {
        b.mat_id(mat);
        b.add_raw(mesh);
    }
}

/// The meshes of `made_gun`, in their place in the game.
#[allow(clippy::too_many_arguments)]
fn gun_parts(id: &str, rot: Affine3A, grip: f32, length: f32, along: &[(f32, f32)], wide: f32, slim: [f32; 2], cage: Option<(f32, f32, [f32; 4])>) -> Vec<(crate::mats::MatId, crate::mb::MeshData)> {
    let mut parts = crate::scan::parts(id, &[], FULL);
    parts.iter_mut().for_each(|(_, m)| m.transform(&rot));
    let (lo, hi) = parts.iter().flat_map(|(_, m)| &m.pos).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)));
    let s = length / (hi.z - lo.z);
    for (_, mesh) in &mut parts {
        for p in &mut mesh.pos {
            let f = (p.z - lo.z) / (hi.z - lo.z);
            let k = along[1..along.len() - 1].iter().filter(|a| a.0 < f).count();
            let (from, to) = (along[k], along[k + 1]);
            let mut y = (p.y - lo.y) / (hi.y - lo.y);
            if let Some((axis, thin, [a, b, c, d])) = cage {
                let k = 1.0 + (thin - 1.0) * ((f - a) / (b - a)).min((d - f) / (d - c)).clamp(0.0, 1.0);
                y = axis + (y - axis) * k;
                p.x = (lo.x + hi.x) * 0.5 + (p.x - (lo.x + hi.x) * 0.5) * k;
            }
            let y = (y - grip) * (hi.y - lo.y) * s;
            let much = ((0.015 - y) / 0.025).clamp(0.0, 1.0);
            *p = vec3((p.x - (lo.x + hi.x) * 0.5) * s * wide, y, from.1 + (f - from.0) * (to.1 - from.1) / (to.0 - from.0));
            // Only what is near the hand, not a stock or a magazine.
            let middle = 0.024 - 0.22 * (y + 0.038);
            let near = much * (2.0 - (p.z - middle).abs() / 0.035).clamp(0.0, 1.0);
            p.x *= 1.0 + (slim[0] - 1.0) * near;
            p.z = middle + (p.z - middle) * (1.0 + (slim[1] - 1.0) * near);
        }
    }
    parts
}

/// The same as `hold` with some nodes on bones of their own, shifted in the scan's space.
fn hold_parts(b: &mut B, id: &str, groups: &[(&[&str], Option<u32>, Vec3)], tris: usize, rot: Affine3A, grip: [f32; 3], length: f32) {
    let share = |i: usize| if i == 0 { tris } else { tris / 3 };
    let parts: Vec<_> = groups.iter().enumerate().map(|(i, g)| (crate::scan::parts(id, g.0, share(i)), g.1, g.2)).collect();
    // The first group decides about place and size.
    let (lo, hi) = parts[0].0.iter().flat_map(|(_, p)| &p.pos).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| {
        let p = rot.transform_point3(*p);
        (lo.min(p), hi.max(p))
    });
    let at = lo + (hi - lo) * Vec3::from(grip);
    let s = length / (hi.z - lo.z);
    b.at(Affine3A::from_scale(Vec3::splat(s)) * Affine3A::from_translation(-at) * rot, |b| {
        for (meshes, bone, shift) in parts {
            b.bone(bone).at(Affine3A::from_translation(shift), |b| {
                for (mat, mesh) in meshes {
                    b.mat_id(mat);
                    b.add_raw(mesh);
                }
            });
        }
        b.bone(None);
    });
}

/// Middle of the lowest two centimetres of some nodes.
fn foot(id: &str, filter: &[&str]) -> Vec3 {
    let parts = crate::scan::parts(id, filter, 100_000);
    let low = parts.iter().flat_map(|(_, m)| &m.pos).map(|p| p.y).fold(f32::INFINITY, f32::min);
    let (lo, hi) = parts
        .iter()
        .flat_map(|(_, m)| &m.pos)
        .filter(|p| p.y < low + 0.02)
        .fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)));
    vec3((lo.x + hi.x) * 0.5, low, (lo.z + hi.z) * 0.5)
}

/// Draw in side view: x forward, y up, thickness along z.
fn side(b: &mut B, f: impl FnOnce(&mut B)) {
    b.at(ry(90.0), f);
}

fn profile(b: &mut B, mat: &str, points: &[(f32, f32)], width: f32, bevel: f32) {
    let poly: Vec<Vec2> = points.iter().map(|&(x, y)| vec2(x, y)).collect();
    side(b, |b| {
        b.mat(mat).vary().extrude(&poly, width, bevel);
    });
}

#[allow(clippy::too_many_arguments)]
fn tube_z(b: &mut B, mat: &str, y: f32, z0: f32, z1: f32, r0: f32, r1: f32, seg: u32) {
    b.mat(mat).cyl(vec3(0.0, y, z0), vec3(0.0, y, z1), r0, r1, seg);
}

/// Barrel with a crowned muzzle and a visible bore.
fn barrel(b: &mut B, mat: &str, y: f32, z0: f32, z1: f32, r: f32) {
    b.mat(mat).at(t(0.0, y, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(r, -z0), (r, -z1 - r * 0.25), (r * 0.8, -z1), (r * 0.52, -z1 - r * 0.12), (r * 0.48, -z1 - r * 3.0), (0.0, -z1 - r * 3.0)], 24, TAU);
    });
}

/// Rounded box along the barrel through stations (forward, bottom, top, half width, corner radius).
fn bar(b: &mut B, mat: &str, stations: &[[f32; 5]]) {
    let rings: Vec<Vec<Vec3>> = stations
        .iter()
        .map(|&[x, y0, y1, w, r]| {
            let r = r.min(w).min((y1 - y0) * 0.5) * 0.999;
            let corners = [(w - r, y1 - r), (r - w, y1 - r), (r - w, y0 + r), (w - r, y0 + r)];
            let mut ring: Vec<Vec3> = Vec::new();
            for (k, (cx, cy)) in corners.into_iter().enumerate() {
                for i in 0..5 {
                    let d = Vec2::from_angle((k as f32 + i as f32 / 4.0) * PI * 0.5) * r;
                    ring.push(vec3(cx + d.x, cy + d.y, -x));
                }
            }
            ring.reverse();
            ring
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, 34.0);
}

/// Bent strip seen from the side, like a trigger guard: points are (forward, up).
fn strap(b: &mut B, mat: &str, points: &[(f32, f32)], thick: f32, width: f32) {
    let line: Vec<Vec3> = spline(&points.iter().map(|&(x, y)| vec3(x, y, 0.0)).collect::<Vec<_>>(), 5);
    let (mut left, mut right) = (Vec::new(), Vec::new());
    for i in 0..line.len() {
        let d = (line[(i + 1).min(line.len() - 1)] - line[i.saturating_sub(1)]).truncate().normalize_or(Vec2::X);
        let n = d.perp() * thick * 0.5;
        left.push(line[i].truncate() + n);
        right.push(line[i].truncate() - n);
    }
    right.extend(left.into_iter().rev());
    side(b, |b| {
        b.mat(mat).extrude(&right, width, (thick * 0.25).min(0.0008));
    });
}

/// Flat band of cloth or tape wound around z (backwards from z0 to z1) over the radius `r(z)`.
pub fn bandage(b: &mut B, mat: &str, r: impl Fn(f32) -> f32, z0: f32, z1: f32, width: f32, turns: f32) {
    let n = (turns * 22.0) as i32;
    let slope = (z1 - z0) / (turns * TAU);
    let start = b.rng.range(0.0, TAU);
    let rings: Vec<Vec<Vec3>> = (0..=n)
        .map(|i| {
            let f = i as f32 / n as f32;
            let a = start + f * turns * TAU;
            let z = z0 + (z1 - z0) * f + (a * 1.7).sin() * width * 0.05;
            let out = vec3(a.cos(), a.sin(), 0.0);
            let along = vec3(-a.sin(), a.cos(), slope / r(z).max(0.004)).normalize();
            let side = along.cross(out);
            let th = 0.0016 * (f * 40.0).min((1.0 - f) * 40.0).clamp(0.15, 1.0);
            // Each winding lies on the edge of the one before.
            let shape = [(0.5, 0.2), (0.46, -0.3), (-0.46, -0.3), (-0.5, 0.2), (-0.42, 1.0), (-0.15, 1.35), (0.15, 1.3), (0.42, 1.0)];
            shape
                .iter()
                .map(|&(u, v)| {
                    let q = z + side.z * u * width;
                    let sag = 0.0005 * (a * 5.0 + u * 7.0).sin();
                    out * (r(q) + v * th + sag + (0.5 - u * side.z.signum() * (z1 - z0).signum()) * 0.0012) + vec3(0.0, 0.0, z) + side * u * width
                })
                .collect()
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, 50.0);
}

/// Seam cut into both sides. Points are (forward, up) in the current space.
fn seam(b: &mut B, points: &[(f32, f32)], width: f32) {
    let path = points
        .iter()
        .map(|&(x, y)| {
            let p = b.xf.transform_point3(vec3(0.0, y, -x));
            vec2(p.z, p.y)
        })
        .collect();
    b.marks.push(Mark::Side { path, width, depth: 0.0007 });
}

fn checker(b: &mut B, lo: Vec3, hi: Vec3, pitch: f32) {
    let (p, q) = (b.xf.transform_point3(lo), b.xf.transform_point3(hi));
    b.marks.push(Mark::Checker { lo: p.min(q), hi: p.max(q), pitch, depth: 0.0005 });
}

/// Stick with knots from z0 (butt) to z1.
fn haft(b: &mut B, z0: f32, z1: f32, r: f32, mat: &str) {
    let ctrl: Vec<Vec3> = (0..=6)
        .map(|i| {
            let wob = r * 0.4;
            vec3(b.rng.range(-wob, wob), b.rng.range(-wob, wob), z0 + (z1 - z0) * i as f32 / 6.0)
        })
        .collect();
    let path = spline(&ctrl, 7);
    let last = path.len() - 1;
    let knots: Vec<(f32, f32)> = (0..5).map(|_| (b.rng.range(0.05, 0.95), b.rng.range(0.0, TAU))).collect();
    let seed = b.rng.range(0.0, 50.0);
    let rings: Vec<Vec<Vec3>> = path
        .iter()
        .enumerate()
        .map(|(i, c)| {
            let f = i as f32 / last as f32;
            // Cut at a slant, with a small chamfer
            let end = if i == 0 || i == last { 0.82 } else { 1.0 };
            (0..14)
                .rev()
                .map(|k| {
                    let a = k as f32 / 14.0 * TAU;
                    let mut q = 1.0 + 0.035 * (a * 2.0 + seed).sin() + 0.02 * (a * 5.0 + f * 9.0 + seed).sin();
                    for (at, turn) in &knots {
                        let d = ((f - at) * (z0 - z1).abs() / r / 0.9).powi(2) + (1.0 - (a - turn).cos()) * 3.0;
                        q += 0.22 * (-d).exp();
                    }
                    *c + vec3(a.cos(), a.sin(), 0.0) * r * q * end
                })
                .collect()
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, 40.0);
}

/// Cord wound around the haft and crossed over a head that is `hx` thick to the sides and `hz` along.
fn lashing(b: &mut B, z: f32, hx: f32, hz: f32) {
    const HAFT: f32 = 0.0178;
    b.mat("rope");
    for k in [1.0f32, -1.0] {
        b.wrap(vec3(0.0, 0.0, z + k * (hz + 0.002)), vec3(0.0, 0.0, z + k * (hz + 0.021)), HAFT + 0.0012, 0.0021, 5);
    }
    for i in 0..8 {
        let s = if i % 2 == 0 { 1.0f32 } else { -1.0 };
        let lift = 0.0012 + 0.0011 * (i / 2) as f32;
        let wide = hz * 0.55 + 0.0042 * (i / 2) as f32;
        let path: Vec<Vec3> = (0..=36)
            .map(|k| {
                let a = k as f32 / 36.0 * TAU;
                let q = |v: f32| v.signum() * v.abs().powf(0.85);
                vec3(q(a.cos()) * (hx.max(HAFT) + lift), q(a.sin()) * (HAFT + lift), z + (a.sin() * 1.5).clamp(-1.0, 1.0) * wide * s)
            })
            .collect();
        b.tube(&path, 0.0021, 7);
    }
}

/// Soot and char towards the top of a torch.
pub fn charred(name: &str) -> Option<crate::worn::Paint> {
    (name == "tool_torch").then(|| -> crate::worn::Paint {
        std::sync::Arc::new(|p: Vec3, _| {
            let edge = TORCH_HEAD - 0.43 + 0.05 * crate::noise::fbm(p * 38.0, 4, 0, 9);
            let burnt = ((edge - p.z) / 0.05).clamp(0.0, 1.0);
            let soot = ((TORCH_HEAD - 0.2 - p.z) / 0.25).clamp(0.0, 1.0) * 0.35;
            let ash = burnt * (crate::noise::fbm(p * 90.0, 3, 0, 5) - 0.45).max(0.0);
            Touch { height: burnt * 0.0012 * crate::noise::fbm(p * 210.0, 3, 0, 3), tint: Vec3::splat((1.0 - soot) * (1.0 - 0.93 * burnt) + ash * 0.5), rough: burnt * 0.2 }
        })
    })
}

/// The head was modelled for a longer handle.
const TORCH_HEAD: f32 = 0.075;

/// Branch with tarred cloth, burnt at the top. The flame is an effect of the app.
fn torch(b: &mut B) {
    haft(b, 0.1, -0.35, 0.0165, "wood");
    b.at(t(0.0, 0.0, TORCH_HEAD), torch_head);
}

/// The stick was made short and thin: it is drawn out to the length and thickness of the old one.
fn made_torch(b: &mut B) {
    const HEAD: f32 = -0.27;
    let mut hot = Vec::new();
    for (mat, mut mesh) in crate::scan::parts("tool_torch", &[], FULL) {
        mesh.transform(&(t(0.0, 0.0, -0.295) * rx(-90.0)));
        for (p, n) in mesh.pos.iter_mut().zip(&mesh.nrm) {
            if p.truncate().length() < 0.0145 && p.z > -0.31 {
                (p.x, p.y) = (p.x * 1.6, p.y * 1.6);
            } else {
                (p.x, p.y) = (p.x * 0.82, p.y * 0.82);
            }
            if p.z > HEAD {
                p.z = HEAD + (p.z - HEAD) * (0.1 - HEAD) / (-0.1 - HEAD);
            } else if p.z < -0.41 {
                hot.push((*p, *n));
            }
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    b.mat("ember");
    for _ in 0..24 {
        let (p, n) = hot[b.rng.below(hot.len())];
        let size = b.rng.range(0.0016, 0.0042);
        b.at(Affine3A::from_rotation_translation(Quat::from_rotation_arc(Vec3::X, n.normalize_or(Vec3::X)), p), |b| {
            b.sphere(Vec3::ZERO, vec3(0.0011, size, size * 1.5), 7);
        });
    }
}

fn torch_head(b: &mut B) {
    let r = |z: f32| 0.017 + 0.017 * (1.0 - ((z + 0.455) / 0.105).powi(2)).max(0.0).sqrt();
    b.mat("bark_burnt").sphere(vec3(0.0, 0.0, -0.455), vec3(0.031, 0.031, 0.099), 24);
    bandage(b, "burlap_tar", r, -0.36, -0.545, 0.036, 6.5);
    b.at(rz(130.0), |b| bandage(b, "burlap", |z| r(z) + 0.0022, -0.545, -0.365, 0.03, 4.5));
    bandage(b, "burlap_tar", |z| r(z) + 0.0044, -0.4, -0.53, 0.032, 3.0);
    // A loose end
    b.mat("burlap_tar").sheet(8, 3, vec2(0.07, 0.02), |u, v| vec3(0.022 + 0.012 * (u * 2.6).sin(), -0.012 - u * 0.055, -0.375 + v * 0.02 - u * 0.012));
    b.sheet(8, 3, vec2(0.07, 0.02), |u, v| vec3(0.0212 + 0.012 * (u * 2.6).sin(), -0.012 - u * 0.055, -0.355 - v * 0.02 - u * 0.012));
    b.mat("iron_raw").wrap(vec3(0.0, 0.0, -0.352), vec3(0.0, 0.0, -0.366), 0.0225, 0.0014, 5);
    b.cable(&[vec3(0.0, 0.0215, -0.36), vec3(0.02, 0.034, -0.42), vec3(0.0, 0.039, -0.47), vec3(-0.03, 0.022, -0.51), vec3(-0.02, -0.01, -0.548)], 0.0013, 7);
    b.mat("ember");
    for _ in 0..26 {
        let a = b.rng.range(0.0, TAU);
        let z = -0.47 - 0.08 * b.rng.range(0.0, 1.0f32).sqrt();
        let q = r(z) + 0.0058;
        let size = b.rng.range(0.0018, 0.0048);
        b.at(t(a.cos() * q, a.sin() * q, z) * rz(a.to_degrees()), |b| {
            b.sphere(Vec3::ZERO, vec3(0.0011, size, size * 1.6), 7);
        });
    }
}

/// Knapped blade along -z starting at the origin: `w` half width, `th` half thickness.
fn flint(b: &mut B, len: f32, w: f32, th: f32, blunt: f32, mat: &str) {
    let taper = |f: f32| if f < 0.25 { 0.6 + f * 1.6 } else { (1.0 - ((f - 0.25) / 0.75).powf(1.8)).max(blunt).max(0.02) };
    knapped(b, len, w, th, |f| (taper(f), taper(f).powf(0.6)), mat);
}

/// Stone along -z whose width and thickness follow `shape`.
fn knapped(b: &mut B, len: f32, w: f32, th: f32, shape: impl Fn(f32) -> (f32, f32), mat: &str) {
    const AROUND: usize = 20;
    let rows = 16;
    let seed = b.rng.range(0.0, 90.0);
    // Flakes struck off the edges leave shallow scars.
    let scars: Vec<(f32, f32, f32, f32)> = (0..34)
        .map(|i| (b.rng.range(0.02, 1.0), if i % 2 == 0 { 1.0 } else { -1.0 }, b.rng.range(-1.0, 1.0f32).signum() * b.rng.range(0.45, 0.95), b.rng.range(0.28, 0.6)))
        .collect();
    let rings: Vec<Vec<Vec3>> = (0..=rows)
        .map(|i| {
            let f = i as f32 / rows as f32;
            let (wide, thin) = shape(f);
            (0..AROUND)
                .rev()
                .map(|k| {
                    let a = k as f32 / AROUND as f32 * TAU;
                    let across = a.sin();
                    let face = a.cos().signum();
                    let mut thick = (1.0 - across.abs().powf(1.7)).max(0.0) * 0.95 + 0.05;
                    for &(at, side, y, size) in &scars {
                        let d = ((f - at) * len / w / size).hypot((across - y) / size);
                        if side == face && d < 1.0 {
                            thick -= 0.3 * (1.0 - d * d) * thick;
                        }
                    }
                    let nick = 1.0 + 0.06 * (f * 41.0 + seed + face).sin() * (f * 17.0 + seed).cos();
                    vec3(face * thick * th * thin, across * w * wide * nick, -len * f)
                })
                .collect()
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, 16.0);
}

/// Pistol grip around the origin, tilted back, with a swell for the palm.
pub fn pistol_grip(b: &mut B, mat: &str, width: f32, height: f32) {
    let h = height;
    // Up, back, front, width
    let keys = [
        [0.46, -0.032, 0.021, 0.94], [0.34, -0.030, 0.017, 0.94], [0.2, -0.026, 0.008, 0.96], [0.06, -0.028, 0.004, 1.0], [-0.1, -0.034, 0.003, 1.06],
        [-0.25, -0.041, -0.001, 1.06], [-0.4, -0.047, -0.007, 1.0], [-0.52, -0.052, -0.011, 1.0], [-0.55, -0.0545, -0.009, 1.08], [-0.6, -0.055, -0.0095, 1.08], [-0.615, -0.053, -0.012, 0.98],
    ];
    let rings: Vec<Vec<Vec3>> = keys
        .iter()
        .map(|&[y, back, front, w]| {
            let (c, d) = ((back + front) * 0.5, (front - back) * 0.5);
            (0..24)
                .map(|k| {
                    let a = k as f32 / 24.0 * TAU;
                    let q = |v: f32| v.signum() * v.abs().powf(0.68);
                    vec3(q(a.cos()) * width * 0.5 * w, y * h, -(c - q(a.sin()) * d))
                })
                .collect()
        })
        .collect();
    b.mat(mat).vary().loft(&rings, true, true, 40.0);
    checker(b, vec3(-0.04, -h * 0.5, -0.02), vec3(0.04, h * 0.02, 0.05), 0.0016);
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        b.cyl(vec3(s * width * 0.44, h * 0.16, 0.009), vec3(s * (width * 0.5 + 0.0002), h * 0.16, 0.009), 0.0042, 0.0036, 12);
    }
}

/// Guard loop and trigger in front of the grip; `y` is the receiver's lower edge.
fn trigger(b: &mut B, y: f32) {
    strap(b, "gunmetal", &[(0.012, y + 0.003), (0.0165, y - 0.018), (0.028, y - 0.034), (0.046, y - 0.038), (0.066, y - 0.032), (0.079, y - 0.014), (0.083, y + 0.003)], 0.0026, 0.0115);
    strap(b, "steel_dark", &[(0.043, y + 0.004), (0.0475, y - 0.007), (0.0485, y - 0.017), (0.0435, y - 0.028)], 0.0038, 0.0062);
}

/// Accessory rail with cross slots.
fn rail(b: &mut B, z0: f32, z1: f32, y: f32) {
    b.mat("gunmetal").bx([-0.0078, y - 0.001, z1], [0.0078, y + 0.0032, z0], 0.0006);
    let tooth: [Vec2; 8] = [
        vec2(-0.0078, 0.0025), vec2(0.0078, 0.0025), vec2(0.0106, 0.0053), vec2(0.0106, 0.0066), vec2(0.0082, 0.009), vec2(-0.0082, 0.009), vec2(-0.0106, 0.0066), vec2(-0.0106, 0.0053),
    ];
    let n = ((z0 - z1) / 0.01) as i32;
    for i in 0..n {
        b.at(t(0.0, y, z0 - 0.005 - 0.01 * i as f32), |b| {
            b.extrude(&tooth, 0.0052, 0.0004);
        });
    }
}

/// Tube sight without a visible pane, so that one can look through it.
pub fn red_dot(b: &mut B, y: f32, z: f32) {
    bar(b, "gunmetal", &[[-z - 0.026, y - 0.001, y + 0.009, 0.0115, 0.002], [-z + 0.026, y - 0.001, y + 0.009, 0.0115, 0.002]]);
    bar(b, "gunmetal", &[[-z - 0.018, y + 0.006, y + 0.018, 0.006, 0.002], [-z + 0.018, y + 0.006, y + 0.018, 0.006, 0.002]]);
    b.mat("plastic_black").at(t(0.0, y + 0.03, z) * rx(-90.0), |b| {
        b.lathe(
            &[(0.0158, -0.034), (0.0195, -0.034), (0.0205, -0.032), (0.0205, -0.026), (0.0185, -0.024), (0.0185, -0.004), (0.0192, -0.002), (0.0192, 0.004), (0.0185, 0.006),
              (0.0185, 0.022), (0.0208, 0.026), (0.0208, 0.036), (0.0198, 0.038), (0.0165, 0.038), (0.0158, 0.034), (0.0158, -0.034)],
            32, TAU);
    });
    b.mat("steel_dark").cyl(vec3(0.018, y + 0.03, z), vec3(0.029, y + 0.03, z), 0.0075, 0.0072, 16);
    b.mat("gunmetal").cyl(vec3(0.0, y + 0.048, z), vec3(0.0, y + 0.0535, z), 0.0068, 0.0064, 16);
    b.cyl(vec3(-0.0095, y + 0.004, z - 0.012), vec3(-0.016, y + 0.004, z - 0.012), 0.0045, 0.0045, 6);
    b.cyl(vec3(-0.0095, y + 0.004, z + 0.012), vec3(-0.016, y + 0.004, z + 0.012), 0.0045, 0.0045, 6);
    b.mat("glow_red").sphere(vec3(0.0, y + 0.03, z - 0.03), Vec3::splat(0.00045), 6);
}

fn iron_sights(b: &mut B, y: f32, rear: f32, front: f32) {
    b.mat("gunmetal").bx([-0.0088, y - 0.014, rear - 0.0055], [0.0088, y + 0.0015, rear + 0.0055], 0.001);
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0062, y + 0.005, rear), vec3(0.0026, 0.0055, 0.0042), 0.001);
    }
    b.cube(vec3(0.0, y + 0.005, front), vec3(0.0018, 0.009, 0.005), 0.0008);
    b.cube(vec3(0.0, y - 0.002, front), vec3(0.006, 0.003, 0.009), 0.001);
}

/// Slotted screws on both sides.
fn screws(b: &mut B, points: &[(f32, f32)], x: f32) {
    for &(z, y) in points {
        b.mat("steel_dark");
        for s in [1.0f32, -1.0] {
            b.cyl(vec3(s * (x - 0.001), y, -z), vec3(s * (x + 0.0013), y, -z), 0.0042, 0.0035, 14);
        }
        let d = Vec2::from_angle(b.rng.range(0.0, PI)) * 0.0032;
        let c = b.xf.transform_point3(vec3(0.0, y, -z));
        b.marks.push(Mark::Side { path: vec![vec2(c.z - d.x, c.y - d.y), vec2(c.z + d.x, c.y + d.y)], width: 0.0009, depth: 0.0006 });
    }
}

/// Rounded dark slots on both sides.
fn vents(b: &mut B, z0: f32, step: f32, n: i32, y: f32, h: f32, x: f32) {
    let r = (step * 0.26).min(h);
    let poly: Vec<Vec2> = (0..16)
        .map(|k| {
            let d = Vec2::from_angle((k as f32 + 0.5) / 16.0 * TAU) * r;
            vec2(d.x, d.y + d.y.signum() * (h - r))
        })
        .collect();
    b.mat("plastic_black");
    for i in 0..n {
        for s in [1.0f32, -1.0] {
            b.at(t(s * x, y, z0 - step * i as f32) * ry(90.0), |b| {
                b.extrude(&poly, 0.0008, 0.0002);
            });
        }
    }
}

fn tape(b: &mut B, mat: &str, y: f32, z0: f32, z1: f32, r: f32, turns: u32) {
    let width = (z0 - z1) / turns as f32 * 1.35;
    b.at(t(0.0, y, 0.0), |b| bandage(b, mat, |_| r, z0 - width * 0.5, z1 + width * 0.5, width, turns as f32));
}


fn sickle(b: &mut B) {
    b.mat("wood_handle").at(rx(-90.0), |b| {
        b.lathe(&[(0.0, -0.085), (0.017, -0.083), (0.019, -0.06), (0.014, -0.02), (0.017, 0.03), (0.015, 0.075), (0.0, 0.078)], 14, TAU);
    });
    tube_z(b, "steel_dark", 0.0, -0.07, -0.1, 0.017, 0.013, 12);
    side(b, |b| {
        let mut poly = Vec::new();
        let n = 14;
        let at = |f: f32, r: f32| {
            let a = -0.35 + f * 3.4;
            vec2(0.22 + (a - PI * 0.5).cos() * r - 0.02, (a - PI * 0.5).sin() * r + 0.125)
        };
        for i in 0..=n {
            let f = i as f32 / n as f32;
            poly.push(at(f, 0.135));
        }
        for i in (0..n).rev() {
            let f = i as f32 / n as f32;
            poly.push(at(f, 0.135 - 0.028 * (1.0 - f * 0.85)));
        }
        let c = vec2(0.2, 0.125);
        b.mat("steel").at(rx(180.0), |b| {
            b.blade(&poly, |p| if p.distance(c) < 0.128 { 0.0004 } else { 0.0025 });
        });
    });
    b.mat("steel_dark").cable(&[vec3(0.0, 0.0, -0.08), vec3(0.0, -0.002, -0.13), vec3(0.0, -0.012, -0.17)], 0.006, 7);
}

fn club(b: &mut B) {
    hold(b, "baseball_bat", &[], 2600, rx(-90.0), [0.5, 0.5, 0.84], 0.72);
    bandage(b, "canvas_grey", |_| 0.0162, 0.07, -0.1, 0.022, 9.0);
    for i in 0..19 {
        let a = i as f32 * 2.4;
        let z = -0.36 - 0.0125 * i as f32;
        let d = vec3(a.cos(), a.sin(), b.rng.range(-0.28, 0.28)).normalize();
        let p = vec3(0.0, 0.0, z);
        let bend = vec3(b.rng.range(-0.012, 0.012), b.rng.range(-0.012, 0.012), b.rng.range(-0.012, 0.012));
        b.mat("rust").tube_r(&[p + d * 0.01, p + d * 0.04, p + d * 0.062 + bend, p + d * 0.076 + bend * 1.8], &[0.0021, 0.0021, 0.0019, 0.0003], 9);
        b.cyl(p - d * 0.0225, p - d * 0.0275, 0.0052, 0.0048, 12);
    }
    b.mat("iron_raw").wrap(vec3(0.0, 0.0, -0.31), vec3(0.0, 0.0, -0.345), 0.0245, 0.0014, 9);
}

fn mace(b: &mut B) {
    b.mat("rust_dark").pipe(vec3(0.0, 0.0, 0.13), vec3(0.0, 0.0, -0.56), 0.0155, 0.004, 14);
    b.mat("leather_dark").wrap(vec3(0.0, 0.0, 0.11), vec3(0.0, 0.0, -0.08), 0.0175, 0.005, 18);
    for (i, z) in [-0.45f32, -0.49, -0.53].iter().enumerate() {
        b.at(t(0.0, 0.0, *z) * rz(12.0 * i as f32), |b| {
            b.mat(if i == 1 { "steel" } else { "iron_raw" });
            gear(b, if i == 1 { 0.072 } else { 0.058 }, 0.022, if i == 1 { 14 } else { 11 });
        });
    }
    b.mat("steel_dark").cyl(vec3(0.0, 0.0, -0.55), vec3(0.0, 0.0, -0.58), 0.024, 0.022, 6);
    b.mat("rust").cyl(vec3(0.0, 0.0, -0.42), vec3(0.0, 0.0, -0.435), 0.025, 0.025, 6);
}

/// Toothed wheel in the xy plane.
pub fn gear(b: &mut B, r: f32, width: f32, teeth: usize) {
    let mut poly = Vec::new();
    for i in 0..teeth {
        for (f, k) in [(0.0, 0.82), (0.22, 0.82), (0.32, 1.0), (0.62, 1.0), (0.72, 0.82)] {
            poly.push(Vec2::from_angle((i as f32 + f) / teeth as f32 * TAU) * r * k);
        }
    }
    b.extrude(&poly, width, (r * 0.03).min(width * 0.2));
}


/// Handle and coil of the arc blade.
fn arc_grip(b: &mut B) {
    let grip: Vec<[f32; 5]> = [(-0.1, 0.013), (-0.096, 0.016), (-0.085, 0.017), (-0.07, 0.0155), (-0.02, 0.0165), (0.03, 0.0155), (0.055, 0.0165)].iter().map(|&(x, h)| [x, -h, h, h * 0.78, h * 0.7]).collect();
    bar(b, "rubber", &grip);
    checker(b, vec3(-0.03, -0.03, -0.045), vec3(0.03, 0.03, 0.065), 0.0022);
    // Guard with the coil that feeds the edge
    bar(b, "composite_dark", &[[0.052, -0.02, 0.02, 0.014, 0.009], [0.058, -0.026, 0.024, 0.0175, 0.011], [0.075, -0.029, 0.026, 0.0185, 0.012], [0.08, -0.025, 0.023, 0.0155, 0.01]]);
    b.mat("copper").wrap(vec3(0.0, -0.001, -0.081), vec3(0.0, -0.001, -0.107), 0.0165, 0.0016, 8);
    bar(b, "composite_dark", &[[0.078, -0.013, 0.012, 0.0115, 0.008], [0.108, -0.013, 0.012, 0.0115, 0.008]]);
}

fn arc_blade(b: &mut B) {
    arc_grip(b);
    bar(b, "composite_dark", &[[0.107, -0.024, 0.022, 0.0135, 0.009], [0.112, -0.028, 0.025, 0.0155, 0.01], [0.135, -0.027, 0.027, 0.0125, 0.008], [0.168, -0.018, 0.029, 0.0062, 0.004]]);
    side(b, |b| {
        // Ground spine, hollow face, then the glowing edge set into a channel
        b.mat("titanium").vary();
        let spine = |x: f32| 0.03 + 0.004 * ((x - 0.12) * 4.6).sin();
        let mut poly = vec![vec2(0.13, -0.014), vec2(0.72, -0.014), vec2(0.795, 0.006)];
        poly.extend((0..9).map(|i| 0.76 - 0.0788 * i as f32).map(|x| vec2(x, spine(x))));
        b.blade(&poly, |p| if p.y > 0.0 && p.x < 0.79 { 0.0016 } else { 0.0034 });
        b.mat("gunmetal").blade(&[vec2(0.13, -0.017), vec2(0.722, -0.017), vec2(0.803, 0.006), vec2(0.79, 0.0075), vec2(0.716, -0.011), vec2(0.13, -0.011)], |_| 0.0042);
        b.mat("glow_cyan").blade(&[vec2(0.14, -0.0235), vec2(0.725, -0.0235), vec2(0.818, 0.006), vec2(0.802, 0.0062), vec2(0.722, -0.0168), vec2(0.14, -0.0168)], |p| if p.y < -0.02 || p.x > 0.81 { 0.0002 } else { 0.0019 });
        for i in 0..7 {
            let x = 0.175 + 0.075 * i as f32;
            b.mat("composite_dark").extrude(&[vec2(x, -0.0125), vec2(x + 0.028, -0.0125), vec2(x + 0.035, 0.011), vec2(x + 0.007, 0.011)], 0.0076, 0.0008);
            b.mat("glow_cyan").extrude(&[vec2(x + 0.009, -0.001), vec2(x + 0.024, -0.001), vec2(x + 0.0245, 0.0006), vec2(x + 0.0095, 0.0006)], 0.0082, 0.0);
        }
    });
    for x in [0.145f32, 0.158] {
        seam(b, &[(x, -0.02), (x, 0.028)], 0.001);
    }
    b.mat("steel_dark").cyl(vec3(0.0, 0.0, 0.099), vec3(0.0, 0.0, 0.106), 0.009, 0.0078, 18);
    b.mat("glow_cyan").cyl(vec3(0.0, 0.0, 0.105), vec3(0.0, 0.0, 0.1065), 0.0035, 0.0035, 12);
}

/// Shoulder stock in one piece from the butt at -0.34 to the receiver at `x`; `y0..y1` there.
fn stock(b: &mut B, mat: &str, x: f32, y0: f32, y1: f32, width: f32) {
    let w = width * 0.5;
    let at = |f: f32, low: f32, high: f32, k: f32| [-0.335 + (x + 0.335) * f, low, high, w * k, w * k * 0.8];
    let top = (0.066 + y1) * 0.5;
    bar(b, mat, &[at(0.0, -0.062, 0.062, 0.86), at(0.02, -0.067, 0.066, 1.0), at(0.3, -0.052, top, 1.03), at(0.6, -0.024 + y0 * 0.3, top, 0.95), at(0.85, y0 * 0.8, y1 * 0.98, 0.92), at(1.0, y0, y1, 0.98)]);
    bar(b, "rubber", &[[-0.351, -0.061, 0.06, w * 0.84, w * 0.6], [-0.347, -0.067, 0.066, w * 1.01, w * 0.8], [-0.334, -0.067, 0.0665, w * 1.02, w * 0.8]]);
}

/// Limbs, string and the nocked arrow follow bones; the string's halves meet at the grip's height.
fn bow(b: &mut B) {
    b.skeleton = Some(held());
    // Recurve: back towards the archer, tips forward again.
    let z = |a: f32| 0.16 * (a * 1.7).powi(2) / 2.0 - 0.17 * (a - 0.7).max(0.0).powi(2) * 4.0;
    let shape = |f: f32| {
        let a = f.abs();
        // Flat, wide limbs that turn into a round handle
        let limb = ((a - 0.1) / 0.14).clamp(0.0, 1.0);
        (0.0148 + 0.004 * limb - 0.0165 * (a - 0.3).max(0.0), 0.0165 - 0.0065 * limb - 0.0048 * a)
    };
    let ring = |f: f32| -> Vec<Vec3> {
        let (w, d) = shape(f);
        let wob = 0.0014 * (f * 23.0).sin();
        (0..14)
            .map(|k| {
                let a = -(k as f32) / 14.0 * TAU;
                vec3(a.cos() * w + wob, f * 0.72, z(f.abs()) + a.sin() * d * if a.sin() > 0.0 { 0.75 } else { 1.1 })
            })
            .collect()
    };
    let span = |a: f32, c: f32, n: i32| -> Vec<Vec<Vec3>> { (0..=n).map(|i| ring(a + (c - a) * i as f32 / n as f32)).collect() };
    let split = 0.12 / 0.72;
    b.mat("wood_handle").vary().loft(&span(-split, split, 12), true, false, 60.0);
    b.bone(LIMBS[0]).loft(&span(split - 0.01, 1.0, 26), true, true, 60.0);
    b.bone(LIMBS[1]).loft(&span(-1.0, 0.01 - split, 26), true, true, 60.0);
    b.bone(None).mat("leather").at(rx(90.0), |b| {
        bandage(b, "leather", |_| 0.0168, 0.066, -0.066, 0.016, 10.0);
    });
    for (i, s) in [1.0f32, -1.0].into_iter().enumerate() {
        b.bone(LIMBS[i]).mat("rope");
        b.at(Affine3A::from_translation(vec3(0.0, 0.0, 0.0)), |b| {
            b.wrap(vec3(0.0, s * 0.175, 0.016), vec3(0.0, s * 0.2, 0.02), 0.0185, 0.0014, 9);
            b.wrap(vec3(0.0, s * 0.665, 0.13), vec3(0.0, s * 0.69, 0.133), 0.0098, 0.0012, 9);
        });
        // Sinew and feathers dangling from the tips
        b.mat("leather_tan").cable(&[vec3(0.009, s * 0.668, 0.135), vec3(0.016, s * 0.668 - 0.02, 0.14), vec3(0.014, s * 0.668 - 0.05, 0.142)], 0.0013, 6);
    }
    let tip = vec3(0.0, 0.7, z(0.972) + 0.004);
    let twist = |s: f32| [vec3(0.0, s * tip.y, tip.z), vec3(0.0, s * 0.055, tip.z), vec3(0.0, 0.0, tip.z)];
    for (i, s) in [1.0f32, -1.0].into_iter().enumerate() {
        b.bone(STRINGS[i]).mat("linen").tube(&twist(s), 0.0015, 8);
        b.mat("rope").wrap(vec3(0.0, 0.0, tip.z), vec3(0.0, s * 0.05, tip.z), 0.0013, 0.0009, 16);
    }
    b.bone(ARROW).at(t(0.004, 0.03, tip.z - 0.36), |b| arrow(b, 0.72, 0.0042, false));
    b.bone(None);
}

fn compound_bow(b: &mut B) {
    b.skeleton = Some(held());
    let riser = [
        (0.0, -0.30), (0.03, -0.29), (0.05, -0.2), (0.022, -0.09), (0.018, 0.0), (0.024, 0.06), (0.06, 0.13), (0.055, 0.22), (0.03, 0.30),
        (0.0, 0.30), (0.02, 0.2), (0.022, 0.13), (-0.008, 0.07), (-0.02, 0.0), (-0.016, -0.08), (0.015, -0.19),
    ];
    let smooth: Vec<Vec3> = spline(&riser.iter().map(|&(x, y)| vec3(x, y, 0.0)).collect::<Vec<_>>(), 4);
    let points: Vec<(f32, f32)> = smooth.iter().map(|p| (p.x, p.y)).collect();
    profile(b, "gunmetal", &points, 0.026, 0.004);
    // Windows cut through to save weight
    for (x, y) in [(0.036f32, 0.165f32), (0.038, 0.2), (0.033, 0.235), (0.033, -0.16), (0.034, -0.2), (0.026, -0.24)] {
        b.mat("plastic_black");
        side(b, |b| {
            let poly: Vec<Vec2> = (0..12).map(|k| Vec2::from_angle(k as f32 / 12.0 * TAU) * vec2(0.0075, 0.012) + vec2(x, y)).collect();
            b.extrude(&poly, 0.0264, 0.0004);
        });
    }
    pistol_grip(b, "rubber", 0.028, 0.09);
    for (i, s) in [1.0f32, -1.0].into_iter().enumerate() {
        b.mat("steel_dark").cube(vec3(0.0, s * 0.285, -0.016), vec3(0.0165, 0.022, 0.011), 0.004);
        b.bolt(vec3(0.0, s * 0.285, -0.027), -Vec3::Z, 0.0065);
        b.bone(LIMBS[i]).mat("composite_dark").at(t(0.0, s * 0.29, -0.012), |b| {
            for x in [-0.0112f32, 0.0112] {
                let path = spline(&[vec3(x, -s * 0.03, 0.0), vec3(x, s * 0.06, 0.012), vec3(x, s * 0.14, 0.058), vec3(x, s * 0.212, 0.137)], 5);
                let rings: Vec<Vec<Vec3>> = path
                    .iter()
                    .enumerate()
                    .map(|(k, c)| {
                        let d = (path[(k + 1).min(path.len() - 1)] - path[k.saturating_sub(1)]).normalize();
                        let up = Vec3::X.cross(d).normalize();
                        let (w, h) = (0.0072, 0.0052 - 0.0022 * k as f32 / path.len() as f32);
                        // Clockwise seen along the way
                        let ring = [(1.0, 0.6), (1.0, -0.6), (0.8, -1.0), (-0.8, -1.0), (-1.0, -0.6), (-1.0, 0.6), (-0.8, 1.0), (0.8, 1.0)];
                        let right = d.cross(up);
                        ring.iter().map(|&(u, v)| *c + right * u * w + up * v * h).collect()
                    })
                    .collect();
                b.loft(&rings, true, true, 40.0);
            }
        });
        // Cams with spokes
        let c = vec3(0.0, s * 0.5, 0.125);
        b.bone(CAMS[i]).at(Affine3A::from_translation(c) * ry(90.0), |b| {
            for k in 0..3 {
                b.at(rz(120.0 * k as f32 + 20.0 * s), |b| {
                    b.mat("steel_dark").cube(vec3(0.018, 0.0, 0.0), vec3(0.016, 0.0042, 0.0028), 0.001);
                });
            }
            b.mat("steel_dark").at(rx(90.0), |b| {
                b.lathe(&[(0.0295, -0.0055), (0.037, -0.0055), (0.0375, -0.0045), (0.0345, 0.0), (0.0375, 0.0045), (0.037, 0.0055), (0.0295, 0.0055), (0.0295, -0.0055)], 40, TAU);
            });
        });
        b.mat("steel").cyl(c - Vec3::X * 0.0165, c + Vec3::X * 0.0165, 0.0058, 0.0058, 16);
        b.mat("paint_orange").cyl(c - Vec3::X * 0.0062, c + Vec3::X * 0.0062, 0.0095, 0.0095, 18);
        b.bone(STRINGS[i]).mat("linen").tube(&[vec3(0.0, s * 0.5, 0.16), vec3(0.0, 0.0, 0.16)], 0.0014, 8);
        b.mat("plastic_red").wrap(vec3(0.0, 0.0, 0.16), vec3(0.0, s * 0.055, 0.16), 0.0012, 0.0009, 18);
        b.bone(None);
    }
    b.mat("linen");
    for (i, s) in [1.0f32, -1.0].into_iter().enumerate() {
        b.bone(CABLES[i]).tube(&[vec3(0.006, -s * 0.49, 0.095), vec3(0.009, s * 0.49, 0.15)], 0.0012, 6);
    }
    b.bone(None);
    // Sight with pins, rest and stabiliser
    b.mat("gunmetal").cube(vec3(0.019, 0.12, -0.075), vec3(0.003, 0.012, 0.035), 0.0015);
    b.torus(vec3(0.0, 0.12, -0.105), Vec3::Z, 0.022, 0.0022, 36, 10);
    for (k, m) in ["glow_green", "glow_orange", "glow_red"].iter().enumerate() {
        let y = 0.127 - 0.0085 * k as f32;
        b.mat("steel_dark").cyl(vec3(0.021, y, -0.105), vec3(0.0006, y, -0.105), 0.0006, 0.0005, 6);
        b.mat(m).sphere(vec3(0.0, y, -0.105), Vec3::splat(0.0011), 8);
    }
    b.mat("composite_dark").at(t(0.0, -0.08, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(0.0, 0.015), (0.01, 0.015), (0.01, 0.04), (0.0062, 0.044), (0.0062, 0.18), (0.0, 0.18)], 22, TAU);
        b.mat("rubber").lathe(&[(0.0, 0.176), (0.012, 0.176), (0.0145, 0.18), (0.0125, 0.187), (0.0145, 0.194), (0.0125, 0.201), (0.0145, 0.208), (0.0125, 0.215), (0.013, 0.226), (0.009, 0.232), (0.0, 0.232)], 26, TAU);
    });
    b.bone(ARROW).at(t(0.004, 0.03, 0.16 - 0.36), |b| arrow(b, 0.72, 0.0036, true));
    b.bone(None);
}

/// The string's halves end in the middle, "string_u" is the right one. Drawn back in the model.
fn crossbow(b: &mut B) {
    b.skeleton = Some(held());
    stock(b, "wood_handle", -0.05, -0.006, 0.04, 0.038);
    bar(b, "wood_handle", &[[-0.052, -0.006, 0.04, 0.0186, 0.014], [0.0, -0.014, 0.04, 0.0195, 0.012], [0.09, -0.013, 0.04, 0.0195, 0.012], [0.12, -0.006, 0.0395, 0.019, 0.013], [0.3, -0.004, 0.037, 0.0185, 0.014], [0.372, 0.0, 0.036, 0.019, 0.013], [0.38, 0.004, 0.033, 0.016, 0.012]]);
    checker(b, vec3(-0.03, -0.01, -0.33), vec3(0.03, 0.022, -0.2), 0.002);
    pistol_grip(b, "wood_handle", 0.031, 0.098);
    crossbow_works(b, true);
}

/// All of a crossbow but its wood.
fn crossbow_works(b: &mut B, guard: bool) {
    // Steel track with the groove for the bolt
    bar(b, "steel_dark", &[[-0.02, 0.036, 0.0432, 0.0105, 0.001], [0.372, 0.036, 0.0432, 0.0105, 0.001]]);
    b.mat("plastic_black").bx([-0.0016, 0.043, -0.37], [0.0016, 0.0435, -0.045], 0.0);
    let prod: Vec<Vec3> = (-14..=14).map(|i| i as f32 / 14.0).map(|f| vec3(f * 0.32, 0.024, -0.36 + 0.13 * f * f)).collect();
    let rings: Vec<Vec<Vec3>> = prod
        .iter()
        .enumerate()
        .map(|(i, c)| {
            let f = (i as f32 - 14.0) / 14.0;
            let d = (prod[(i + 1).min(28)] - prod[i.saturating_sub(1)]).normalize();
            let back = d.cross(Vec3::Y);
            let (h, th) = (0.0155 - 0.0065 * f.abs(), 0.0052 - 0.0022 * f.abs());
            [(1.0, 0.5), (0.8, 1.0), (-0.8, 1.0), (-1.0, 0.5), (-1.0, -0.5), (-0.8, -1.0), (0.8, -1.0), (1.0, -0.5)].iter().map(|&(u, v)| *c + Vec3::Y * u * h + back * v * th).collect()
        })
        .collect();
    b.mat("steel").vary().loft(&rings, true, true, 40.0);
    b.mat("rope");
    for s in [1.0f32, -1.0] {
        let bind: Vec<Vec3> = (0..=70)
            .map(|k| {
                let a = k as f32 / 10.0 * TAU;
                vec3(s * (0.0215 + 0.0005 * k as f32 * 0.4), 0.018 + a.sin() * 0.0265, -0.361 + a.cos() * 0.0095)
            })
            .collect();
        b.tube(&bind, 0.0017, 6);
        b.mat("linen").wrap(vec3(s * 0.302, 0.024, -0.244), vec3(s * 0.312, 0.024, -0.236), 0.0115, 0.0013, 4);
        b.mat("rope");
    }
    for (i, s) in [1.0f32, -1.0].into_iter().enumerate() {
        b.bone(STRINGS[i]).mat("linen").tube(&[vec3(s * 0.312, 0.026, -0.236), vec3(0.0, 0.0462, -0.06)], 0.0019, 8);
    }
    b.bone(None);
    // Lock with a claw, stirrup
    bar(b, "steel_dark", &[[0.016, 0.036, 0.0475, 0.0125, 0.003], [0.02, 0.036, 0.0505, 0.0145, 0.004], [0.05, 0.036, 0.0505, 0.0145, 0.004], [0.056, 0.036, 0.0465, 0.012, 0.003]]);
    b.mat("steel").cyl(vec3(-0.0155, 0.0425, -0.042), vec3(0.0155, 0.0425, -0.042), 0.0046, 0.0046, 16);
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0062, 0.0505, -0.055), vec3(0.0024, 0.0048, 0.0065), 0.0014);
    }
    b.mat("iron_raw").cable(&[vec3(-0.03, 0.028, -0.365), vec3(-0.036, 0.004, -0.42), vec3(0.0, -0.008, -0.448), vec3(0.036, 0.004, -0.42), vec3(0.03, 0.028, -0.365)], 0.0046, 12);
    b.cyl(vec3(-0.032, 0.026, -0.366), vec3(0.032, 0.026, -0.366), 0.0052, 0.0052, 14);
    if guard {
        trigger(b, -0.012);
    }
    // High enough to look over the butt; the front one leaves room for the bolt.
    iron_sights(b, 0.08, 0.045, -0.335);
    b.mat("gunmetal").bx([-0.0065, 0.022, 0.0405], [0.0065, 0.068, 0.0495], 0.0012);
    b.bx([-0.011, 0.026, 0.028], [0.011, 0.0385, 0.062], 0.002);
    for s in [1.0f32, -1.0] {
        b.cyl(vec3(s * 0.0125, 0.04, -0.335), vec3(s * 0.0045, 0.077, -0.335), 0.0024, 0.002, 10);
    }
    screws(b, &[(0.105, 0.012), (0.345, 0.018), (-0.03, 0.02)], 0.0192);
    b.bone(ARROW).at(t(0.0, 0.0475, -0.246), |b| arrow(b, 0.36, 0.0042, true));
    b.bone(None);
}

fn pipe_pistol(b: &mut B) {
    profile(b, "wood", &[(-0.052, -0.074), (-0.045, -0.081), (-0.02, -0.082), (-0.013, -0.073), (0.0, -0.03), (0.01, -0.01), (0.035, 0.0), (0.115, 0.01), (0.121, 0.017), (0.12, 0.032), (-0.03, 0.036), (-0.041, 0.024), (-0.04, 0.0)], 0.03, 0.0085);
    barrel(b, "rust_dark", 0.045, 0.02, -0.19, 0.0135);
    b.mat("rust").cyl(vec3(0.0, 0.045, 0.045), vec3(0.0, 0.045, 0.01), 0.018, 0.018, 6);
    b.cyl(vec3(0.0, 0.045, 0.058), vec3(0.0, 0.045, 0.045), 0.0055, 0.0055, 8);
    b.mat("iron_raw");
    for z in [-0.05f32, -0.1] {
        b.torus(vec3(0.0, 0.032, z), Vec3::Z, 0.0265, 0.0028, 18, 5);
        b.cube(vec3(0.0, 0.062, z), vec3(0.006, 0.004, 0.005), 0.001);
    }
    b.at(t(0.0, -0.042, 0.0225) * rx(-72.0) * Affine3A::from_scale(vec3(0.84, 1.12, 1.0)), |b| bandage(b, "leather_dark", |_| 0.0196, 0.031, -0.024, 0.013, 7.0));
    b.mat("steel_dark").cable(&[vec3(0.0, 0.05, 0.055), vec3(0.008, 0.07, 0.03), vec3(0.008, 0.066, 0.0)], 0.0022, 5);
    trigger(b, 0.0);
    b.mat("steel").cube(vec3(0.0, 0.062, -0.182), vec3(0.0015, 0.005, 0.004), 0.0005);
}

/// Fluted cylinder on its bone, `c` is the height of its axis.
fn drum(b: &mut B, c: f32) {
    b.bone(DRUM);
    let poly: Vec<Vec2> = (0..96)
        .map(|k| {
            let a = k as f32 / 96.0 * TAU;
            let q = ((a * 6.0 / TAU + 0.5).rem_euclid(1.0) - 0.5).abs() * 2.0;
            Vec2::from_angle(a + 0.52) * (0.0212 - 0.0034 * (1.0 - (q / 0.5).powi(2)).max(0.0).sqrt())
        })
        .collect();
    let round: Vec<Vec2> = (0..36).map(|k| Vec2::from_angle(k as f32 / 36.0 * TAU) * 0.0212).collect();
    b.mat("steel_dark").at(t(0.0, c, -0.0545), |b| {
        b.extrude(&poly, 0.024, 0.0006);
    });
    b.at(t(0.0, c, -0.0325), |b| {
        b.extrude(&round, 0.0212, 0.0008);
    });
    for i in 0..6 {
        let d = Vec2::from_angle(i as f32 * TAU / 6.0) * 0.0128;
        b.mat("brass").cyl(vec3(d.x, c + d.y, -0.0215), vec3(d.x, c + d.y, -0.0205), 0.0056, 0.0054, 16);
        b.mat("copper").sphere(vec3(d.x, c + d.y, -0.066), vec3(0.0042, 0.0042, 0.0045), 12);
    }
    b.bone(None);
}

fn revolver(b: &mut B) {
    b.skeleton = Some(held());
    // Grip: two wooden halves on the frame
    let keys: [[f32; 4]; 9] = [
        [0.03, -0.034, -0.004, 0.0105], [0.018, -0.038, -0.002, 0.0125], [0.0, -0.039, 0.0005, 0.014], [-0.02, -0.0385, -0.0035, 0.0145], [-0.042, -0.043, -0.0075, 0.015],
        [-0.064, -0.0515, -0.011, 0.0155], [-0.082, -0.0605, -0.0145, 0.0155], [-0.092, -0.063, -0.018, 0.0145], [-0.097, -0.06, -0.023, 0.011],
    ];
    let rings: Vec<Vec<Vec3>> = keys
        .iter()
        .map(|&[y, back, front, w]| {
            (0..24)
                .map(|k| {
                    let a = k as f32 / 24.0 * TAU;
                    let q = |v: f32| v.signum() * v.abs().powf(0.75);
                    vec3(q(a.cos()) * w, y, -((back + front) * 0.5 - q(a.sin()) * (front - back) * 0.5))
                })
                .collect()
        })
        .collect();
    b.mat("wood_handle").vary().loft(&rings, true, true, 40.0);
    checker(b, vec3(-0.04, -0.074, 0.008), vec3(0.04, -0.008, 0.054), 0.0017);
    b.mat("brass").cyl(vec3(-0.0149, -0.004, 0.02), vec3(0.0149, -0.004, 0.02), 0.0042, 0.0042, 16);
    profile(b, "gunmetal", &[(-0.034, -0.004), (-0.004, -0.004), (0.022, 0.0), (0.075, 0.004), (0.082, 0.012), (0.082, 0.0155), (0.02, 0.0125), (0.0195, 0.056), (0.078, 0.0565), (0.078, 0.0685), (0.004, 0.0685), (-0.012, 0.062), (-0.026, 0.05), (-0.038, 0.034)], 0.0205, 0.0035);
    let c = 0.0345;
    drum(b, c);
    // Heavy barrel with a full lug and rib
    barrel(b, "gunmetal", 0.0525, -0.074, -0.218, 0.0092);
    bar(b, "gunmetal", &[[0.076, 0.056, 0.0675, 0.0055, 0.0015], [0.212, 0.056, 0.0675, 0.005, 0.0015], [0.215, 0.058, 0.0665, 0.004, 0.001]]);
    bar(b, "gunmetal", &[[0.078, 0.031, 0.052, 0.0072, 0.006], [0.176, 0.033, 0.052, 0.0068, 0.006], [0.186, 0.041, 0.05, 0.005, 0.004]]);
    tube_z(b, "steel", 0.0345, -0.079, -0.172, 0.0026, 0.0026, 12);
    profile(b, "steel_dark", &[(-0.03, 0.04), (-0.016, 0.048), (-0.02, 0.063), (-0.027, 0.07), (-0.045, 0.079), (-0.0475, 0.0755), (-0.037, 0.066), (-0.0335, 0.055)], 0.0068, 0.0012);
    checker(b, vec3(-0.01, 0.068, 0.02), vec3(0.01, 0.085, 0.05), 0.0014);
    seam(b, &[(-0.018, 0.012), (0.004, 0.044), (0.012, 0.05)], 0.0007);
    iron_sights(b, 0.0665, 0.0, -0.2);
    trigger(b, 0.0);
    screws(b, &[(-0.008, 0.022), (0.013, 0.0055)], 0.0102);
}

/// Curved box magazine on its bone, with pressed ribs and a floor plate.
#[allow(clippy::too_many_arguments)]
fn magazine(b: &mut B, mat: &str, z: f32, y: f32, len: f32, depth: f32, curve: f32, width: f32) {
    b.bone(MAG);
    let n = 10;
    let at = |f: f32, u: f32| {
        let slope = 2.0 * curve * f / len;
        let c = vec2(-z + curve * f * f, y - len * f);
        c + vec2(1.0, slope) .normalize() * depth * u
    };
    let outline = |f0: f32, f1: f32, g: f32| -> Vec<Vec2> {
        let step = |i: i32| f0 + (f1 - f0) * i as f32 / n as f32;
        (0..=n).map(|i| at(step(i), -0.5 - g)).chain((0..=n).rev().map(|i| at(step(i), 0.5 + g))).collect()
    };
    side(b, |b| {
        b.mat(mat).vary().extrude(&outline(0.0, 0.97, 0.0), width, 0.0022);
        b.extrude(&outline(0.955, 1.0, 0.05), width + 0.004, 0.0014);
        b.extrude(&outline(0.2, 0.93, -0.36), width + 0.0022, 0.0009);
    });
    for u in [-0.28f32, 0.3] {
        let path = (2..=n - 1).map(|i| at(i as f32 / n as f32, u)).map(|p| vec2(-p.x, p.y)).collect();
        b.marks.push(Mark::Side { path, width: 0.004, depth: 0.0009 });
    }
    b.bone(None);
}

fn smg(b: &mut B) {
    // Welded from square tube and pipe
    b.skeleton = Some(held());
    bar(b, "rust_dark", &[[-0.121, 0.024, 0.066, 0.016, 0.003], [-0.12, 0.02, 0.07, 0.02, 0.004], [0.239, 0.02, 0.07, 0.02, 0.004], [0.24, 0.022, 0.068, 0.018, 0.003]]);
    b.mat("gunmetal").pipe(vec3(0.0, 0.048, -0.225), vec3(0.0, 0.048, -0.36), 0.0185, 0.0022, 28);
    b.at(t(0.0, 0.048, 0.0) * rx(-90.0), |b| {
        for y in [0.24f32, 0.354] {
            b.lathe(&[(0.018, y - 0.006), (0.0205, y - 0.005), (0.0205, y + 0.005), (0.018, y + 0.006)], 28, TAU);
        }
    });
    barrel(b, "steel_dark", 0.048, -0.24, -0.405, 0.0085);
    for i in 0..5 {
        for k in 0..6 {
            let a = k as f32 * TAU / 6.0 + (i % 2) as f32 * TAU / 12.0;
            let d = vec3(a.cos(), a.sin(), 0.0);
            let p = vec3(0.0, 0.048, -0.258 - 0.021 * i as f32);
            b.mat("plastic_black").cyl(p + d * 0.0176, p + d * 0.0187, 0.0056, 0.0056, 12);
        }
    }
    pistol_grip(b, "wood_handle", 0.031, 0.105);
    trigger(b, 0.02);
    magazine(b, "steel_dark", -0.13, 0.03, 0.195, 0.034, 0.012, 0.024);
    bar(b, "rust", &[[0.106, -0.012, 0.024, 0.0165, 0.004], [0.108, -0.014, 0.024, 0.0185, 0.004], [0.152, -0.014, 0.024, 0.0185, 0.004], [0.154, -0.012, 0.024, 0.0165, 0.004]]);
    // Weld beads
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        let bead: Vec<Vec3> = (0..=24).map(|i| vec3(s * 0.0192, 0.0215 + 0.0006 * (i as f32 * 2.6).sin(), -0.104 - 0.0022 * i as f32)).collect();
        let radii: Vec<f32> = (0..=24).map(|i| 0.0021 + 0.0006 * (i as f32 * 1.9).cos()).collect();
        b.tube_r(&bead, &radii, 7);
        b.cable(&[vec3(s * 0.016, 0.06, 0.1), vec3(s * 0.016, 0.055, 0.3), vec3(s * 0.013, 0.05, 0.315)], 0.0045, 10);
    }
    b.mat("iron_raw").cable(&[vec3(-0.013, 0.05, 0.312), vec3(-0.012, -0.05, 0.325), vec3(0.012, -0.05, 0.325), vec3(0.013, 0.05, 0.312)], 0.0055, 10);
    // Bolt behind its slot
    b.mat("plastic_black").cube(vec3(0.0197, 0.055, -0.075), vec3(0.0005, 0.0068, 0.06), 0.0003);
    b.bone(SLIDE).mat("steel_bright").cube(vec3(0.0199, 0.055, -0.1), vec3(0.0006, 0.0058, 0.032), 0.0003);
    b.mat("steel_dark").cyl(vec3(0.0195, 0.055, -0.075), vec3(0.039, 0.055, -0.075), 0.0042, 0.0042, 14);
    b.sphere(vec3(0.041, 0.055, -0.075), Vec3::splat(0.0068), 16);
    b.bone(None);
    tape(b, "canvas_grey", 0.048, -0.29, -0.325, 0.0188, 3);
    screws(b, &[(-0.1, 0.045), (-0.04, 0.03), (0.2, 0.045)], 0.02);
    seam(b, &[(0.095, 0.0705), (0.095, 0.02)], 0.0008);
    iron_sights(b, 0.07, 0.06, -0.345);
}

fn sniper(b: &mut B) {
    rifle(b, &["!bulle", "!62_bolt"], 1.18);
    // Suppressor and bipod set it apart from the plain rifle.
    b.mat("gunmetal").at(t(0.0023, 0.0828, 0.0) * rx(-90.0), |b| {
        b.lathe(
            &[(0.012, 0.835), (0.0185, 0.837), (0.0205, 0.842), (0.0205, 0.868), (0.0192, 0.87), (0.0192, 0.876), (0.0215, 0.88), (0.0215, 1.025), (0.0192, 1.029), (0.0192, 1.034), (0.0205, 1.036),
              (0.0205, 1.048), (0.0175, 1.053), (0.007, 1.053), (0.006, 1.02), (0.0, 1.02)],
            32, TAU);
    });
    // Under the fore-end, whose lower edge is there at 0.062
    let low = 0.034;
    b.at(t(0.0, low, 0.0), |b| bar(b, "gunmetal", &[[0.58, 0.004, 0.03, 0.016, 0.004], [0.62, 0.004, 0.03, 0.016, 0.004]]));
    for s in [1.0f32, -1.0] {
        let (top, foot) = (vec3(s * 0.014, low + 0.012, -0.6), vec3(s * 0.085, low - 0.19, -0.612));
        let mid = top.lerp(foot, 0.55);
        b.mat("steel_dark").cyl(top, mid, 0.0075, 0.007, 16);
        b.mat("steel").cyl(mid, foot, 0.0048, 0.0048, 14);
        b.mat("gunmetal").cyl(mid + (top - mid) * 0.12, mid + (foot - mid) * 0.06, 0.009, 0.009, 16);
        b.mat("rubber").sphere(foot, vec3(0.011, 0.01, 0.014), 14);
        b.mat("steel_dark").cyl(vec3(s * 0.008, low + 0.014, -0.6), vec3(s * 0.022, low + 0.014, -0.6), 0.006, 0.006, 14);
    }
}

fn rifle(b: &mut B, body: &[&str], length: f32) {
    b.skeleton = Some(held());
    hold_parts(b, "bolt_action_rifle_7_62", &[(body, None, Vec3::ZERO), (&["62_bolt"], SLIDE, Vec3::ZERO)], 9000, ry(90.0), [0.5, 0.36, 0.73], length);
}

fn rifle_auto(b: &mut B) {
    let body = "gunmetal";
    b.skeleton = Some(held());
    // Lower: fire control, magazine well with a flared mouth
    profile(b, body, &[(-0.094, 0.026), (-0.07, 0.016), (0.0, 0.014), (0.066, 0.012), (0.07, -0.002), (0.074, -0.012), (0.135, -0.02), (0.139, -0.008), (0.143, 0.05), (-0.094, 0.05)], 0.0285, 0.0032);
    strap(b, body, &[(0.071, -0.0115), (0.105, -0.0165), (0.1375, -0.0215)], 0.0055, 0.034);
    // Upper: rounded shoulders under the rail
    bar(b, body, &[[-0.096, 0.052, 0.082, 0.0125, 0.005], [-0.093, 0.048, 0.086, 0.0155, 0.006], [0.15, 0.048, 0.0875, 0.0155, 0.006], [0.156, 0.044, 0.0885, 0.0185, 0.008], [0.172, 0.044, 0.0885, 0.0185, 0.008], [0.175, 0.047, 0.086, 0.016, 0.007]]);
    // Handguard
    bar(b, "plastic_olive", &[[0.175, 0.042, 0.084, 0.0185, 0.008], [0.179, 0.038, 0.088, 0.0225, 0.011], [0.4, 0.04, 0.088, 0.021, 0.011], [0.413, 0.044, 0.086, 0.0185, 0.009], [0.416, 0.047, 0.083, 0.016, 0.008]]);
    vents(b, -0.203, 0.036, 6, 0.064, 0.0062, 0.0218);
    seam(b, &[(0.185, 0.0475), (0.405, 0.0495)], 0.0011);
    barrel(b, body, 0.066, -0.4, -0.61, 0.0082);
    // Gas block and front sight
    bar(b, body, &[[0.474, 0.056, 0.09, 0.0095, 0.004], [0.477, 0.054, 0.093, 0.0115, 0.005], [0.503, 0.054, 0.093, 0.0115, 0.005], [0.507, 0.056, 0.09, 0.0095, 0.004]]);
    tube_z(b, "steel_dark", 0.0835, -0.4, -0.48, 0.0042, 0.0042, 14);
    // Muzzle brake
    b.mat("steel_dark").at(t(0.0, 0.066, 0.0) * rx(-90.0), |b| {
        b.lathe(
            &[(0.0085, 0.572), (0.0115, 0.574), (0.0125, 0.578), (0.0125, 0.598), (0.0108, 0.6), (0.0108, 0.604), (0.0125, 0.606), (0.0125, 0.613), (0.0108, 0.615), (0.0108, 0.619), (0.0125, 0.621),
              (0.0125, 0.634), (0.0112, 0.637), (0.0062, 0.637), (0.0055, 0.615), (0.0, 0.612)],
            28, TAU);
    });
    pistol_grip(b, "plastic_olive", 0.03, 0.105);
    trigger(b, 0.014);
    magazine(b, "steel_dark", -0.106, 0.02, 0.185, 0.056, 0.034, 0.0235);
    // Bolt behind the ejection port, brass deflector, forward assist
    b.mat("plastic_black").cube(vec3(0.0152, 0.066, -0.06), vec3(0.0005, 0.0085, 0.038), 0.0003);
    b.bone(SLIDE).mat("steel_bright").cube(vec3(0.0155, 0.066, -0.0605), vec3(0.0005, 0.0068, 0.035), 0.0003);
    b.mat("steel_dark").cyl(vec3(0.015, 0.071, -0.036), vec3(0.03, 0.071, -0.036), 0.0042, 0.0046, 14);
    b.bone(None);
    strap(b, "gunmetal", &[(0.02, 0.0555), (0.06, 0.0545), (0.1, 0.0555)], 0.0024, 0.0335);
    b.mat("gunmetal").cyl(vec3(0.014, 0.07, 0.03), vec3(0.027, 0.07, 0.042), 0.0062, 0.0062, 16);
    // Selector, magazine catch and pins
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        b.cyl(vec3(s * 0.013, 0.03, 0.012), vec3(s * 0.0165, 0.03, 0.012), 0.0062, 0.0058, 18);
        b.at(t(s * 0.0172, 0.0315, 0.004) * rx(-14.0), |b| {
            b.cube(Vec3::ZERO, vec3(0.0014, 0.0026, 0.0105), 0.0008);
        });
        b.cyl(vec3(s * 0.0135, 0.021, -0.076), vec3(s * 0.0162, 0.021, -0.076), 0.0052, 0.0048, 16);
        for (x, y) in [(-0.082f32, 0.037f32), (0.027, 0.034), (0.056, 0.026), (0.13, 0.038)] {
            b.cyl(vec3(s * 0.0135, y, -x), vec3(s * 0.0149, y, -x), 0.0033, 0.003, 14);
        }
    }
    seam(b, &[(-0.095, 0.0495), (0.15, 0.0495)], 0.0009);
    seam(b, &[(0.074, 0.046), (0.074, 0.002), (0.083, -0.004)], 0.0011);
    // Stock on a buffer tube
    b.mat(body).at(t(0.0, 0.066, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(0.0, -0.3), (0.013, -0.3), (0.0145, -0.298), (0.0145, -0.112), (0.0185, -0.11), (0.0185, -0.1), (0.0165, -0.098), (0.0165, -0.09)], 28, TAU);
    });
    bar(b, "plastic_olive", &[[-0.318, -0.05, 0.086, 0.0165, 0.007], [-0.312, -0.054, 0.09, 0.0185, 0.009], [-0.285, -0.05, 0.09, 0.0185, 0.009], [-0.255, -0.012, 0.09, 0.019, 0.01], [-0.215, 0.026, 0.089, 0.0195, 0.011],
        [-0.16, 0.036, 0.087, 0.0195, 0.012], [-0.146, 0.04, 0.085, 0.018, 0.011]]);
    seam(b, &[(-0.3, -0.03), (-0.3, 0.06), (-0.16, 0.06)], 0.0016);
    bar(b, "rubber", &[[-0.336, -0.05, 0.084, 0.0145, 0.007], [-0.332, -0.055, 0.089, 0.0175, 0.009], [-0.317, -0.055, 0.089, 0.0175, 0.009]]);
    rail(b, 0.08, -0.4, 0.088);
    red_dot(b, 0.0965, -0.05);
    screws(b, &[(0.163, 0.066)], 0.0185);
    // Upright foregrip
    b.mat("plastic_olive").at(t(0.0, 0.0, -0.33), |b| {
        b.lathe(&[(0.0, -0.05), (0.0125, -0.05), (0.0142, -0.047), (0.0135, -0.03), (0.0122, -0.004), (0.0135, 0.018), (0.0165, 0.032), (0.0165, 0.042), (0.0, 0.043)], 24, TAU);
    });
    tape(b, "canvas_grey", 0.063, -0.245, -0.29, 0.0258, 2);
}

/// Fore-end of the shotgun, pumped with its action bars.
fn fore_end(b: &mut B, mat: crate::mats::MatId) {
    b.bone(SLIDE);
    b.mat_id(mat).vary().at(t(0.0, 0.02, -0.33) * rx(-90.0), |b| {
        let mut p = vec![(0.0135, -0.078), (0.0195, -0.077), (0.0215, -0.072), (0.0222, -0.058)];
        for i in 0..11 {
            let y = -0.052 + 0.0095 * i as f32;
            p.extend([(0.0225, y), (0.0225, y + 0.0055), (0.0208, y + 0.0068), (0.0208, y + 0.0085)]);
        }
        p.extend([(0.0222, 0.06), (0.021, 0.073), (0.019, 0.078), (0.0135, 0.079)]);
        b.lathe(&p, 28, TAU);
    });
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        b.bx([s * 0.0135 - 0.0015, 0.012, -0.28], [s * 0.0135 + 0.0015, 0.021, -0.17], 0.0005);
    }
    b.bone(None);
}

pub(super) fn shotgun(b: &mut B) {
    b.skeleton = Some(held());
    // Stock with comb, wrist and grip in one piece of walnut
    bar(b, "wood_handle", &[[-0.342, -0.086, 0.034, 0.0175, 0.012], [-0.336, -0.09, 0.037, 0.0195, 0.014], [-0.28, -0.077, 0.038, 0.0205, 0.016], [-0.2, -0.057, 0.036, 0.0195, 0.016], [-0.14, -0.043, 0.031, 0.0175, 0.016],
        [-0.095, -0.033, 0.027, 0.0165, 0.016], [-0.055, -0.021, 0.034, 0.0165, 0.016], [-0.02, -0.003, 0.052, 0.0175, 0.012], [0.008, 0.007, 0.062, 0.0172, 0.008]]);
    checker(b, vec3(-0.04, -0.03, 0.045), vec3(0.04, 0.018, 0.125), 0.0018);
    bar(b, "steel_dark", &[[-0.012, 0.012, 0.055, 0.0135, 0.004], [0.0, 0.004, 0.068, 0.0175, 0.005], [0.024, 0.0, 0.0715, 0.018, 0.006], [0.19, 0.0, 0.0705, 0.018, 0.006], [0.2, 0.004, 0.068, 0.0165, 0.006]]);
    barrel(b, "gunmetal", 0.052, -0.195, -0.66, 0.0122);
    b.mat("gunmetal").at(t(0.0, 0.0215, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(0.0122, 0.195), (0.0122, 0.552), (0.0142, 0.554), (0.0142, 0.576), (0.0125, 0.58), (0.007, 0.584), (0.0, 0.585)], 26, TAU);
    });
    checker(b, vec3(-0.02, 0.0, -0.576), vec3(0.02, 0.036, -0.556), 0.0016);
    bar(b, "steel_dark", &[[0.531, 0.006, 0.067, 0.0135, 0.0125], [0.533, 0.005, 0.068, 0.0155, 0.014], [0.545, 0.005, 0.068, 0.0155, 0.014], [0.547, 0.006, 0.067, 0.0135, 0.0125]]);
    fore_end(b, Mat::by_name("wood_handle"));
    b.bone(SLIDE);
    b.mat("steel_bright").cube(vec3(0.0183, 0.045, -0.115), vec3(0.0005, 0.0085, 0.032), 0.0003);
    b.bone(None);
    b.mat("plastic_black").cube(vec3(0.018, 0.045, -0.115), vec3(0.0004, 0.0105, 0.037), 0.0002);
    b.cube(vec3(0.0, 0.0002, -0.115), vec3(0.0095, 0.0005, 0.04), 0.0003);
    trigger(b, 0.003);
    seam(b, &[(0.012, 0.012), (0.075, 0.012), (0.08, 0.006), (0.185, 0.006)], 0.0009);
    seam(b, &[(0.02, 0.0615), (0.19, 0.0615)], 0.0008);
    bar(b, "rubber", &[[-0.36, -0.086, 0.031, 0.0155, 0.01], [-0.356, -0.09, 0.036, 0.019, 0.013], [-0.34, -0.09, 0.0365, 0.0195, 0.013]]);
    // Shells in a leather cuff on the stock
    bar(b, "leather", &[[-0.262, -0.077, 0.041, 0.0232, 0.018], [-0.16, -0.05, 0.0365, 0.0215, 0.0175]]);
    for i in 0..5 {
        let z = 0.172 + 0.0195 * i as f32;
        let y = -0.012 - 0.007 * i as f32 * 0.4;
        b.at(t(0.0265, y, z) * rx(-8.0), |b| {
            b.mat("plastic_red").lathe(&[(0.0, 0.034), (0.006, 0.034), (0.0081, 0.032), (0.0081, -0.018), (0.0, -0.018)], 18, TAU);
            b.mat("brass").lathe(&[(0.0084, -0.014), (0.0084, -0.0295), (0.0092, -0.0298), (0.0092, -0.032), (0.0, -0.032)], 18, TAU);
        });
    }
    b.mat("leather_dark");
    bar(b, "leather_dark", &[[-0.255, -0.018, 0.0, 0.0352, 0.004], [-0.165, -0.012, 0.006, 0.0352, 0.004]]);
    screws(b, &[(0.034, 0.028), (0.176, 0.024)], 0.018);
    b.mat("brass").sphere(vec3(0.0, 0.0665, -0.648), Vec3::splat(0.0028), 12);
    bar(b, "gunmetal", &[[0.64, 0.06, 0.0655, 0.0028, 0.001], [0.656, 0.06, 0.0655, 0.0028, 0.001]]);
}

fn flamethrower(b: &mut B) {
    b.mat("rust_dark").pipe(vec3(0.0, 0.03, 0.12), vec3(0.0, 0.03, -0.5), 0.018, 0.003, 14);
    b.mat("steel_dark").pipe(vec3(0.0, 0.03, -0.47), vec3(0.0, 0.03, -0.6), 0.032, 0.003, 18);
    for i in 0..4 {
        for k in 0..6 {
            let a = k as f32 * TAU / 6.0;
            let d = vec3(a.cos(), a.sin(), 0.0);
            let p = vec3(0.0, 0.03, -0.49 - 0.026 * i as f32);
            b.mat("plastic_black").cyl(p + d * 0.031, p + d * 0.0327, 0.006, 0.006, 8);
        }
    }
    b.mat("copper").cable(&[vec3(0.02, 0.0, 0.0), vec3(0.03, 0.0, -0.2), vec3(0.03, -0.008, -0.42), vec3(0.012, -0.008, -0.58), vec3(0.0, 0.012, -0.61)], 0.004, 7);
    b.mat("ember").sphere(vec3(0.0, 0.014, -0.612), Vec3::splat(0.007), 8);
    b.scan_fit("propane_tank", &[], 2200, rx(90.0), vec3(0.0, -0.085, -0.15), vec3(0.055, 0.055, 0.1));
    b.mat("iron_raw");
    for z in [-0.09f32, -0.2] {
        b.torus(vec3(0.0, -0.085, z), Vec3::Z, 0.056, 0.0035, 22, 5);
        b.cube(vec3(0.0, -0.018, z), vec3(0.008, 0.02, 0.008), 0.002);
    }
    b.at(t(0.0, 0.0, 0.06), |b| {
        pistol_grip(b, "wood_handle", 0.03, 0.105);
        trigger(b, 0.012);
    });
    b.mat("rubber").cable(&[vec3(0.0, -0.085, -0.04), vec3(0.0, -0.07, 0.0), vec3(-0.03, -0.02, 0.03), vec3(-0.018, 0.03, 0.05)], 0.008, 9);
    profile(b, "paint_red", &[(-0.12, 0.008), (0.05, 0.008), (0.06, 0.02), (0.06, 0.055), (-0.12, 0.055)], 0.044, 0.006);
    b.mat("brass").cyl(vec3(0.022, 0.035, 0.02), vec3(0.034, 0.035, 0.02), 0.018, 0.018, 18);
    b.mat("label").at(t(0.0345, 0.035, 0.02) * ry(90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.015, 0.0, 0.0), vec3(0.0, 0.015, 0.0), label("gauge"));
    });
    b.mat("wood_handle").cyl(vec3(0.0, 0.0, -0.33), vec3(0.0, -0.09, -0.32), 0.016, 0.014, 12);
    tape(b, "canvas_grey", 0.03, -0.3, -0.36, 0.019, 7);
}

/// The tube with rocket and funnel is made, grips and sight are those of the old one.
fn made_launcher(b: &mut B) {
    let mut parts = crate::scan::parts("wpn_launcher", &[], FULL);
    parts.iter_mut().for_each(|(_, m)| m.transform(&ry(180.0)));
    let bounds = |from: f32, to: f32| {
        let all = parts.iter().flat_map(|(_, m)| &m.pos).filter(|p| p.z >= from && p.z <= to);
        all.fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(*p), hi.max(*p)))
    };
    let (lo, hi) = bounds(f32::NEG_INFINITY, f32::INFINITY);
    let at = |f: f32| lo.z + (hi.z - lo.z) * f;
    let (front, back) = (bounds(at(0.19), at(0.26)), bounds(at(0.62), at(0.7)));
    let (from, to) = ((front.0 + front.1) * 0.5, (back.0 + back.1) * 0.5);
    let wide = 0.047 / ((front.1 - front.0).truncate().element_sum() * 0.25);
    for (mat, mut mesh) in parts {
        for p in &mut mesh.pos {
            let middle = from.lerp(to, (p.z - from.z) / (to.z - from.z)).truncate();
            let away = (p.truncate() - middle) * wide;
            // The funnel would stand in the shoulder.
            let r = away.length();
            let away = if r > 0.053 { away * (0.053 + (r - 0.053) * 0.25) / r } else { away };
            *p = (away + vec2(0.0, 0.07)).extend(-0.712 + (p.z - lo.z) / (hi.z - lo.z) * 1.232);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    pistol_grip(b, "wood_handle", 0.03, 0.105);
    trigger(b, 0.022);
    b.mat("steel_dark").bx([-0.014, 0.012, -0.1], [0.014, 0.032, 0.05], 0.003);
    b.at(t(0.0, -0.005, -0.24), |b| pistol_grip(b, "wood_handle", 0.03, 0.09));
    b.mat("leather").bx([-0.04, 0.012, 0.2], [0.04, 0.03, 0.34], 0.006);
    red_dot(b, 0.1165, -0.08);
}

fn launcher(b: &mut B) {
    b.mat("paint_olive").pipe(vec3(0.0, 0.07, 0.42), vec3(0.0, 0.07, -0.5), 0.046, 0.005, 26);
    b.mat("steel_dark");
    for z in [0.42f32, 0.18, -0.18, -0.49] {
        b.torus(vec3(0.0, 0.07, z), Vec3::Z, 0.046, 0.006, 26, 7);
    }
    b.lathe_z(0.07, 0.52, 0.42, 0.062, 0.046);
    // Loaded warhead
    b.mat("paint_yellow").at(t(0.0, 0.07, -0.47) * rx(-90.0), |b| {
        b.lathe(&[(0.034, 0.0), (0.05, 0.05), (0.055, 0.09), (0.05, 0.14), (0.02, 0.225), (0.008, 0.24), (0.0, 0.242)], 22, TAU);
        b.mat("steel_dark").torus(vec3(0.0, 0.09, 0.0), Vec3::Y, 0.0545, 0.004, 22, 5);
    });
    pistol_grip(b, "wood_handle", 0.03, 0.105);
    trigger(b, 0.022);
    b.mat("steel_dark").bx([-0.014, 0.012, -0.1], [0.014, 0.032, 0.05], 0.003);
    b.at(t(0.0, -0.005, -0.24), |b| pistol_grip(b, "wood_handle", 0.03, 0.09));
    b.mat("leather").bx([-0.04, 0.012, 0.2], [0.04, 0.03, 0.34], 0.006);
    red_dot(b, 0.1165, -0.08);
    b.mat("label").at(t(0.0465, 0.07, 0.05) * ry(90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.07, 0.0, 0.0), vec3(0.0, 0.012, 0.0), label("hazard"));
    });
    tape(b, "canvas_grey", 0.07, 0.12, 0.09, 0.049, 3);
}

impl B {
    /// Cone frustum along z around height y.
    fn lathe_z(&mut self, y: f32, z0: f32, z1: f32, r0: f32, r1: f32) -> &mut Self {
        self.at(t(0.0, y, 0.0) * rx(-90.0), |b| {
            b.lathe(&[(r0 - 0.005, -z0), (r0, -z0), (r1, -z1), (r1 - 0.005, -z1), (r0 - 0.005, -z0)], 26, TAU);
        })
    }
}

fn coil(b: &mut B, y: f32, z: f32, r: f32, w: f32) {
    b.mat("copper").wrap(vec3(0.0, y, z + w * 0.5), vec3(0.0, y, z - w * 0.5), r, w * 0.085, 6);
    b.mat("plastic_black");
    for s in [1.0f32, -1.0] {
        b.cyl(vec3(0.0, y, z + s * w * 0.62), vec3(0.0, y, z + s * w * 0.5), r * 1.18, r * 1.18, 18);
    }
}

fn coilgun(b: &mut B) {
    b.mat("sheet").vary().bx([-0.024, 0.01, -0.16], [0.024, 0.085, 0.13], 0.005);
    tube_z(b, "steel_bright", 0.052, -0.14, -0.62, 0.009, 0.009, 14);
    for i in 0..5 {
        coil(b, 0.052, -0.21 - 0.085 * i as f32, 0.021, 0.05);
    }
    b.mat("rust_dark");
    for s in [1.0f32, -1.0] {
        b.bx([s * 0.034 - 0.003, 0.03, -0.6], [s * 0.034 + 0.003, 0.038, -0.1], 0.001);
    }
    for z in [-0.17f32, -0.59] {
        b.cube(vec3(0.0, 0.034, z), vec3(0.037, 0.005, 0.006), 0.001);
    }
    pistol_grip(b, "plastic_black", 0.03, 0.105);
    trigger(b, 0.012);
    // Capacitor bank, lying down to keep out of the line of sight
    for i in 0..3 {
        let z = 0.096 - 0.06 * i as f32;
        for s in [1.0f32, -1.0] {
            let at = |z| vec3(s * 0.0172, 0.1005, z);
            b.mat("plastic_blue").cyl(at(z + 0.026), at(z - 0.024), 0.016, 0.016, 18);
            b.mat("steel").cyl(at(z + 0.0285), at(z - 0.0265), 0.0142, 0.0142, 18);
        }
        b.mat("rust_dark").bx([-0.0355, 0.082, z - 0.004], [0.0355, 0.1, z + 0.004], 0.001);
        b.bx([-0.02, 0.1155, z - 0.004], [0.02, 0.1175, z + 0.004], 0.0006);
    }
    for (i, m) in ["plastic_red", "plastic_yellow", "plastic_black"].iter().enumerate() {
        let x = -0.012 + 0.012 * i as f32;
        b.mat(m).cable(&[vec3(x * 1.5, 0.1, -0.048), vec3(x * 2.0, 0.116, -0.085), vec3(x * 1.6, 0.1, -0.135), vec3(x, 0.078, -0.19 - 0.08 * i as f32)], 0.0028, 6);
    }
    b.mat("screen").at(t(-0.0245, 0.05, 0.06) * ry(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.022, 0.0, 0.0), vec3(0.0, 0.017, 0.0), screen(6));
    });
    stock(b, "wood_handle", -0.125, 0.016, 0.066, 0.036);
    screws(b, &[(-0.11, 0.025), (0.14, 0.025), (0.14, 0.072), (-0.11, 0.072)], 0.024);
    iron_sights(b, 0.13, 0.036, -0.59);
    b.bx([-0.0025, 0.055, -0.598], [0.0025, 0.128, -0.582], 0.001);
    b.mat("glow_cyan").cyl(vec3(0.0, 0.052, -0.615), vec3(0.0, 0.052, -0.622), 0.006, 0.006, 10);
}

fn made_coilgun(b: &mut B) {
    made_gun(b, "wpn_coilgun", ry(-90.0), 0.3979, 0.7, &[(0.0, -0.6), (0.6, -0.0796), (0.82, 0.0744), (1.0, 0.26)], 1.0, [0.95, 1.0], None);
    // The game aims over higher sights than the made ones.
    iron_sights(b, 0.13, -0.02, -0.546);
    b.bx([-0.0088, 0.095, -0.0255], [0.0088, 0.118, -0.0145], 0.001);
    b.bx([-0.0032, 0.11, -0.552], [0.0032, 0.129, -0.54], 0.001);
    b.mat("screen").at(t(-0.0391, 0.05, -0.05) * ry(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.022, 0.0, 0.0), vec3(0.0, 0.017, 0.0), screen(6));
    });
    b.mat("glow_cyan").cyl(vec3(0.0, 0.0565, -0.598), vec3(0.0, 0.0565, -0.602), 0.006, 0.006, 10);
}

fn made_tesla(b: &mut B) {
    // The other hand holds the rod between the two rings.
    made_gun(b, "wpn_tesla", ry(180.0), 0.344, 0.702, &[(0.0, -0.51), (0.278, -0.34), (0.389, -0.215), (0.489, -0.14), (0.667, -0.0166), (0.822, 0.0926), (1.0, 0.28)], 1.0, [0.88, 1.0], None);
    let ball = vec3(0.002, 0.0595, -0.4945);
    b.mat("glow_blue").sphere(ball, vec3(0.0208, 0.0208, 0.0182), 14);
    for i in 0..3 {
        let a = i as f32 * TAU / 3.0 + 0.5;
        let d = vec3(a.cos(), a.sin(), 0.0);
        let mut path = vec![ball];
        for k in 1..6 {
            path.push(ball + Vec3::Z * 0.026 * k as f32 + d * 0.0095 * k as f32 + b.rng.dir() * 0.008);
        }
        b.tube(&path, 0.0012, 4);
    }
}

/// The body is made; magazine and bolt move and are those of the old one.
fn made_smg(b: &mut B) {
    b.skeleton = Some(held());
    let along = [(0.0, -0.4), (0.15, -0.296), (0.83, 0.079), (1.0, 0.215)];
    for (mat, mut mesh) in gun_parts("wpn_smg", ry(180.0), 0.4653, 0.552, &along, 1.0, [0.8, 0.8], None) {
        // The front sight ends below the line over which the game aims.
        for p in mesh.pos.iter_mut().filter(|p| p.z < -0.3 && p.y > 0.055) {
            p.y = 0.055 + (p.y - 0.055) * 0.45;
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    b.mat("gunmetal").cube(vec3(0.0, 0.077, -0.352), vec3(0.0016, 0.005, 0.004), 0.0008);
    b.mat("plastic_black").cyl(vec3(0.0, 0.0405, -0.398), vec3(0.0, 0.0405, -0.4006), 0.0095, 0.0095, 20);
    magazine(b, "steel_dark", -0.119, 0.03, 0.195, 0.026, 0.012, 0.022);
    // Bolt behind its slot, below the pressed rail of the receiver
    b.mat("plastic_black").cube(vec3(0.0201, 0.034, -0.078), vec3(0.0005, 0.0062, 0.052), 0.0003);
    b.bone(SLIDE).mat("steel_bright").cube(vec3(0.0203, 0.034, -0.096), vec3(0.0006, 0.0052, 0.03), 0.0003);
    b.mat("steel_dark").cyl(vec3(0.0195, 0.034, -0.075), vec3(0.039, 0.034, -0.075), 0.0042, 0.0042, 14);
    b.sphere(vec3(0.041, 0.034, -0.075), Vec3::splat(0.0068), 16);
    b.bone(None);
}

/// The body is made; magazine and bolt move and are those of the old one, and so is the sight.
fn made_rifle_auto(b: &mut B) {
    b.skeleton = Some(held());
    let along = [(0.0, -0.62), (0.046, -0.583), (0.17, -0.394), (0.766, 0.081), (1.0, 0.31)];
    for (mat, mut mesh) in gun_parts("wpn_rifle_auto", ry(180.0), 0.434, 0.798, &along, 1.0, [0.9, 0.9], None) {
        // The foregrip goes forward to the place of the other hand.
        let post = |p: &Vec3| p.y < 0.031 && p.z > -0.3 && p.z < -0.2;
        mesh.idx = mesh.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().filter(|i| post(&mesh.pos[**i as usize])).count() % 3 == 0).flatten().copied().collect();
        for p in &mut mesh.pos {
            if post(p) {
                *p += vec3(0.0, 0.01, -0.0835);
            }
            p.x -= 0.0016;
            // Room for the sight above the rail
            if p.y > 0.08 {
                p.y = 0.08 + (p.y - 0.08) * 0.42;
            }
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    b.at(t(0.0, 0.0625, 0.0) * Affine3A::from_scale(vec3(1.0, 0.93, 1.0)), |b| tape(b, "canvas_grey", 0.0, -0.222, -0.272, 0.034, 3));
    b.mat("gunmetal").bx([-0.0135, 0.0345, -0.354], [0.0135, 0.05, -0.306], 0.002);
    magazine(b, "steel_dark", -0.106, 0.02, 0.185, 0.056, 0.034, 0.0235);
    // Bolt behind the ejection port
    b.mat("gunmetal").bx([0.012, 0.0545, -0.104], [0.0236, 0.0775, -0.016], 0.0015);
    b.mat("plastic_black").cube(vec3(0.0236, 0.066, -0.06), vec3(0.0005, 0.0085, 0.038), 0.0003);
    b.bone(SLIDE).mat("steel_bright").cube(vec3(0.0239, 0.066, -0.0605), vec3(0.0005, 0.0068, 0.035), 0.0003);
    b.mat("steel_dark").cyl(vec3(0.0225, 0.071, -0.036), vec3(0.0375, 0.071, -0.036), 0.0042, 0.0046, 14);
    b.bone(None);
    red_dot(b, 0.0965, -0.05);
}

fn made_flamethrower(b: &mut B) {
    let along = [(0.0, -0.51), (0.2939, -0.3115), (0.3514, -0.25), (0.7568, 0.018), (1.0, 0.162)];
    for (mat, mut mesh) in gun_parts("wpn_flamethrower", ry(90.0), 0.4208, 0.592, &along, 1.0, [1.0, 1.0], None) {
        for p in &mut mesh.pos {
            // Both grips are thicker than a hand likes.
            let much = ((0.01 - p.y) / 0.025).clamp(0.0, 1.0);
            for (middle, thin) in [(-0.328 - 0.2 * (p.y + 0.038), vec2(0.8, 0.7)), (0.084 - 0.35 * (p.y + 0.038), vec2(0.85, 0.75))] {
                let near = much * (2.0 - (p.z - middle).abs() / 0.036).clamp(0.0, 1.0);
                p.x *= 1.0 + (thin.x - 1.0) * near;
                p.z = middle + (p.z - middle) * (1.0 + (thin.y - 1.0) * near);
            }
            // The pipe slopes to where the flame comes out.
            p.y += 0.055 * p.z.min(0.0);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    b.mat("ember").sphere(vec3(0.0, 0.034, -0.45), Vec3::splat(0.006), 8);
}

/// The wood is made, with grip and trigger; bow, track, lock and sights are those of the old one.
fn made_crossbow(b: &mut B) {
    b.skeleton = Some(held());
    let along = [(0.0, -0.38), (0.46, -0.0656), (0.62, 0.0528), (1.0, 0.345)];
    for (mat, mut mesh) in gun_parts("wpn_crossbow", ry(90.0), 0.7517, 0.74, &along, 0.86, [1.12, 1.0], None) {
        for p in &mut mesh.pos {
            let back = p.z - 0.05;
            // A hand and not more below the beam
            if p.y < -0.012 {
                p.y = -0.012 + (p.y + 0.012) * (0.62 + 0.38 * (back / 0.04).clamp(0.0, 1.0));
            }
            // The stock comes up to the cheek, the hammer goes under the lock.
            if back < 0.0 {
                p.y = p.y.min(0.0385);
            }
            p.y += 0.24 * back.max(0.0);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    crossbow_works(b, false);
}

/// The body is made without its fore-end, which moves and is that of the old one.
fn made_shotgun(b: &mut B) {
    b.skeleton = Some(held());
    let along = [(0.0, -0.66), (0.3873, -0.2), (0.647, 0.005), (0.691, 0.05), (1.0, 0.36)];
    for (mat, mut mesh) in gun_parts("wpn_shotgun", rz(-56.3) * rx(4.3) * ry(97.0), 0.6375, 1.02, &along, 0.64, [1.0, 1.0], None) {
        for p in &mut mesh.pos {
            // The stock is wider than the rest and comes up to the line of sight.
            p.x *= 1.0 + 0.35 * (p.z / 0.08).clamp(0.0, 1.0);
            p.y += 0.012 * (p.z / 0.04).clamp(0.0, 1.0) + 0.07 * (p.z - 0.04).max(0.0);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    // `worn::bake` drops the faces of the made tube inside the fore-end, and pumped there is a hole. This one has long
    // faces that begin and end outside of it.
    b.mat("gunmetal").cyl(vec3(-0.0005, 0.0245, -0.19), vec3(-0.0005, 0.0245, -0.62), 0.013, 0.013, 16);
    // Stained like the stock
    let wood = Mat::get(Mat::by_name("wood_handle")).clone();
    let [r, g, bl] = wood.tint;
    fore_end(b, Mat::register(Mat { name: "wood_handle_walnut".into(), tint: [r * 0.62, g * 0.4, bl * 0.32], ..wood }));
    // Ejection port with the bolt behind it
    b.mat("steel_dark").bx([0.012, 0.031, -0.157], [0.0213, 0.059, -0.073], 0.0015);
    b.mat("plastic_black").cube(vec3(0.0213, 0.045, -0.115), vec3(0.0005, 0.0105, 0.037), 0.0002);
    b.bone(SLIDE).mat("steel_bright").cube(vec3(0.0216, 0.045, -0.115), vec3(0.0005, 0.0085, 0.032), 0.0003);
    b.bone(None);
    b.mat("brass").sphere(vec3(0.0, 0.0705, -0.648), Vec3::splat(0.0028), 12);
}

/// The frame is made with an empty window, the drum in it turns and is that of the old one.
fn made_revolver(b: &mut B) {
    b.skeleton = Some(held());
    made_gun(b, "wpn_revolver", ry(180.0), 0.5424, 0.2565, &[(0.0, -0.205), (0.39, -0.0937), (1.0, 0.0627)], 1.0, [0.7, 0.75], None);
    b.at(t(0.0, 0.0, -0.0225), |b| drum(b, 0.0345));
}

/// The blade is made, the handle is that of the old one.
fn made_arc_blade(b: &mut B) {
    arc_grip(b);
    let along = [(0.0, -0.8), (0.787, -0.07), (1.0, 0.1)];
    for (mat, mut mesh) in gun_parts("wpn_arc_blade", rz(-2.1) * rx(-80.8) * ry(-163.7), 0.489, 0.8, &along, 1.0, [1.0, 1.0], None) {
        // Nothing of its melted guard
        let blade = |p: Vec3| p.z < -0.165 || (p.z < -0.1 && p.x > -0.004 && p.x < 0.0185 && p.y > -0.086 && p.y < 0.068);
        mesh.idx = mesh.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| blade(mesh.pos[i as usize]))).flatten().copied().collect();
        for p in &mut mesh.pos {
            *p = vec3((p.x - 0.0065) * 0.75, p.y * 0.45, p.z);
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
    bar(b, "composite_dark", &[[0.099, -0.034, 0.028, 0.0115, 0.008], [0.105, -0.041, 0.034, 0.0155, 0.01], [0.134, -0.0415, 0.0345, 0.0135, 0.009], [0.152, -0.037, 0.03, 0.0085, 0.005]]);
    b.mat("steel_dark").cyl(vec3(0.0, 0.0, 0.099), vec3(0.0, 0.0, 0.106), 0.009, 0.0078, 18);
    // Arcs in the slit, and the glowing edge
    b.mat("glow_cyan").cyl(vec3(0.0, 0.0, 0.105), vec3(0.0, 0.0, 0.1065), 0.0035, 0.0035, 12);
    b.cube(vec3(0.0, 0.0002, -0.405), vec3(0.0009, 0.0011, 0.268), 0.0);
    for _ in 0..2 {
        let path: Vec<Vec3> = (0..=28).map(|i| vec3(b.rng.range(-0.002, 0.002), b.rng.range(-0.0045, 0.0055), -0.137 - 0.0191 * i as f32)).collect();
        b.tube(&path, 0.0008, 4);
    }
    b.cube(vec3(0.0, -0.038, -0.46), vec3(0.0011, 0.0022, 0.325), 0.0);
}

fn made_laser_pistol(b: &mut B) {
    hold_gun(b, "wpn_laser_pistol", FULL, ry(-90.0), [0.5, 0.527, 0.76], 0.25, [0.8, 0.76]);
    // The game aims over higher sights than the made ones.
    iron_sights(b, 0.086, 0.004, -0.176);
    b.bx([-0.0055, 0.068, -0.185], [0.0055, 0.084, -0.167], 0.001);
    b.mat("glow_red").cyl(vec3(0.0, 0.0565, -0.189), vec3(0.0, 0.0565, -0.1905), 0.0046, 0.0046, 14);
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0146, 0.0445, -0.1), vec3(0.0006, 0.0017, 0.042), 0.0);
    }
}

fn made_laser_rifle(b: &mut B) {
    made_gun(b, "wpn_laser_rifle", ry(180.0), 0.449, 0.7154, &[(0.0, -0.56), (0.592, -0.082), (0.806, 0.0715), (1.0, 0.27)], 1.0, [0.95, 1.0], None);
    b.mat("glow_red").cyl(vec3(0.0, 0.055, -0.558), vec3(0.0, 0.055, -0.561), 0.008, 0.008, 14);
    for s in [1.0f32, -1.0] {
        b.mat("glow_red").cube(vec3(s * 0.0178, 0.055, -0.19), vec3(0.0008, 0.0024, 0.12), 0.0);
        b.mat("glow_green").cube(vec3(s * 0.022, -0.015, -0.175), vec3(0.0006, 0.003, 0.018), 0.0);
    }
    red_dot(b, 0.108, -0.06);
}

fn made_plasma_rifle(b: &mut B) {
    let cage = Some((0.698, 0.62, [0.13, 0.19, 0.48, 0.54]));
    made_gun(b, "wpn_plasma_rifle", ry(90.0), 0.3663, 0.72, &[(0.0, -0.48), (0.622, -0.052), (0.8, 0.076), (1.0, 0.25)], 1.0, [0.95, 1.0], cage);
    // Where the other hand is
    profile(b, "composite_dark", &[(0.1, 0.002), (0.12, -0.003), (0.32, 0.001), (0.345, 0.016), (0.345, 0.036), (0.1, 0.036)], 0.044, 0.008);
    tube_z(b, "glow_purple", 0.078, -0.145, -0.325, 0.0205, 0.0205, 18);
    b.cyl(vec3(0.0, 0.0755, -0.478), vec3(0.0, 0.0755, -0.481), 0.014, 0.014, 16);
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0276, 0.074, -0.02), vec3(0.0008, 0.0024, 0.04), 0.0);
    }
    b.mat("composite_dark").bx([-0.0072, 0.108, -0.03], [0.0072, 0.1235, 0.046], 0.002);
    rail(b, 0.046, -0.03, 0.124);
    red_dot(b, 0.132, 0.008);
}

fn made_railgun(b: &mut B) {
    // It is stretched between its three clamps, not in them.
    let along = [(0.0, -0.82), (0.096, -0.69), (0.145, -0.649), (0.277, -0.47), (0.325, -0.43), (0.48, -0.2192), (0.53, -0.1777), (0.606, -0.0737), (0.803, 0.09), (1.0, 0.3)];
    made_gun(b, "wpn_railgun", ry(180.0), 0.4265, 0.8316, &along, 1.0, [0.95, 1.0], None);
    // Where the other hand is
    profile(b, "composite_dark", &[(0.215, 0.018), (0.235, 0.01), (0.43, 0.012), (0.45, 0.024), (0.45, 0.042), (0.215, 0.042)], 0.04, 0.007);
    b.mat("glow_blue").bx([-0.003, 0.07, -0.76], [0.003, 0.074, -0.13], 0.0);
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0293, 0.0666, 0.0), vec3(0.0008, 0.0026, 0.075), 0.0);
    }
    b.mat("composite_dark").bx([-0.0072, 0.108, -0.12], [0.0072, 0.1225, 0.035], 0.002);
    rail(b, 0.035, -0.12, 0.122);
    red_dot(b, 0.13, -0.02);
    // Charge display beside the sight, as on the old one
    b.mat("composite_dark").at(t(-0.034, 0.104, 0.05) * rz(24.0), |b| {
        b.cube(vec3(0.0, 0.0, -0.022), vec3(0.018, 0.0155, 0.02), 0.004);
        b.mat("screen").decal(vec3(0.0, 0.0, -0.0015), vec3(0.0145, 0.0, 0.0), vec3(0.0, 0.0125, 0.0), screen(3));
    });
}

fn laser_pistol(b: &mut B) {
    profile(b, "composite", &[(-0.05, 0.018), (0.02, 0.012), (0.13, 0.02), (0.17, 0.034), (0.17, 0.062), (0.12, 0.076), (-0.03, 0.076), (-0.058, 0.055)], 0.032, 0.007);
    profile(b, "composite_dark", &[(-0.04, 0.03), (0.15, 0.036), (0.16, 0.05), (-0.045, 0.05)], 0.0345, 0.003);
    pistol_grip(b, "rubber", 0.028, 0.1);
    trigger(b, 0.014);
    b.mat("steel_dark").pipe(vec3(0.0, 0.048, -0.165), vec3(0.0, 0.048, -0.2), 0.0135, 0.003, 18);
    b.mat("glow_red").cyl(vec3(0.0, 0.048, -0.185), vec3(0.0, 0.048, -0.189), 0.0095, 0.0095, 14);
    for s in [1.0f32, -1.0] {
        b.mat("glow_red").cube(vec3(s * 0.0175, 0.043, -0.06), vec3(0.0006, 0.002, 0.045), 0.0);
    }
    vents(b, -0.1, 0.011, 4, 0.063, 0.005, 0.0162);
    rail(b, 0.03, -0.1, 0.076);
    iron_sights(b, 0.086, 0.02, -0.09);
    b.mat("plastic_black").bx([-0.013, -0.07, 0.022], [0.013, -0.056, 0.055], 0.003);
}

fn laser_rifle(b: &mut B) {
    profile(b, "composite", &[(-0.31, -0.035), (-0.28, -0.045), (-0.12, 0.012), (0.03, 0.012), (0.1, 0.0), (0.33, 0.02), (0.42, 0.04), (0.42, 0.07), (0.3, 0.096), (-0.05, 0.1), (-0.3, 0.085), (-0.315, 0.07)], 0.042, 0.009);
    profile(b, "composite_dark", &[(-0.2, 0.035), (0.38, 0.045), (0.4, 0.058), (-0.2, 0.06)], 0.0445, 0.003);
    pistol_grip(b, "rubber", 0.03, 0.105);
    trigger(b, 0.012);
    for s in [1.0f32, -1.0] {
        b.mat("glow_red").cube(vec3(s * 0.0225, 0.05, -0.15), vec3(0.0007, 0.0025, 0.17), 0.0);
    }
    b.mat("steel_dark").pipe(vec3(0.0, 0.056, -0.41), vec3(0.0, 0.056, -0.56), 0.015, 0.004, 20);
    b.mat("titanium");
    for i in 0..6 {
        b.torus(vec3(0.0, 0.056, -0.435 - 0.018 * i as f32), Vec3::Z, 0.0155, 0.0035, 20, 6);
    }
    b.mat("glow_red").cyl(vec3(0.0, 0.056, -0.545), vec3(0.0, 0.056, -0.55), 0.011, 0.011, 14);
    // Power cell
    b.mat("plastic_black").bx([-0.018, -0.075, -0.16], [0.018, 0.012, -0.09], 0.005);
    b.mat("glow_green").cube(vec3(0.0185, -0.03, -0.125), vec3(0.0006, 0.025, 0.004), 0.0);
    b.cube(vec3(-0.0185, -0.03, -0.125), vec3(0.0006, 0.025, 0.004), 0.0);
    rail(b, 0.06, -0.2, 0.1);
    red_dot(b, 0.108, -0.06);
    vents(b, -0.26, 0.014, 6, 0.08, 0.006, 0.0212);
    screws(b, &[(-0.26, 0.02), (-0.15, 0.075), (0.06, 0.085), (0.24, 0.025)], 0.021);
}

fn plasma_rifle(b: &mut B) {
    profile(b, "composite_dark", &[(-0.3, -0.03), (-0.28, -0.04), (-0.1, 0.01), (0.04, 0.008), (0.1, -0.01), (0.32, 0.0), (0.32, 0.03), (-0.1, 0.045), (-0.3, 0.07)], 0.05, 0.01);
    profile(b, "composite_white", &[(-0.12, 0.045), (0.06, 0.04), (0.08, 0.11), (0.02, 0.128), (-0.1, 0.115)], 0.062, 0.014);
    pistol_grip(b, "rubber", 0.032, 0.105);
    trigger(b, 0.008);
    // Containment chamber with the glowing core
    tube_z(b, "glow_purple", 0.07, -0.1, -0.32, 0.018, 0.018, 16);
    b.mat("titanium");
    for i in 0..7 {
        b.torus(vec3(0.0, 0.07, -0.11 - 0.035 * i as f32), Vec3::Z, 0.03, 0.006, 22, 7);
    }
    for k in 0..4 {
        let a = k as f32 * TAU / 4.0 + PI / 4.0;
        let d = vec3(a.cos(), a.sin(), 0.0) * 0.034 + Vec3::Y * 0.07;
        b.cyl(d - Vec3::Z * 0.09, d - Vec3::Z * 0.34, 0.005, 0.005, 8);
    }
    b.mat("composite_white").at(t(0.0, 0.07, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(0.026, 0.33), (0.042, 0.335), (0.045, 0.36), (0.036, 0.47), (0.03, 0.48), (0.022, 0.48), (0.022, 0.4), (0.026, 0.33)], 22, TAU);
    });
    tube_z(b, "glow_purple", 0.07, -0.41, -0.415, 0.021, 0.021, 16);
    b.mat("rubber");
    for s in [1.0f32, -1.0] {
        b.cable(&[vec3(s * 0.025, 0.02, -0.02), vec3(s * 0.045, 0.01, -0.12), vec3(s * 0.045, 0.03, -0.26), vec3(s * 0.03, 0.06, -0.345)], 0.0065, 8);
    }
    b.mat("screen").at(t(0.0, 0.1285, -0.02) * rx(-90.0), |b| {
        b.decal(vec3(0.0, 0.0, 0.0005), vec3(0.018, 0.0, 0.0), vec3(0.0, 0.016, 0.0), screen(6));
    });
    b.mat("glow_purple");
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.0315, 0.09, 0.02), vec3(0.0007, 0.003, 0.04), 0.0);
    }
    b.mat("composite_dark").bx([-0.0072, 0.108, 0.012], [0.0072, 0.1235, 0.088], 0.002);
    rail(b, 0.088, 0.012, 0.124);
    red_dot(b, 0.132, 0.05);
    screws(b, &[(-0.09, 0.06), (0.05, 0.055)], 0.031);
}

fn tesla(b: &mut B) {
    stock(b, "wood_handle", -0.1, 0.0, 0.046, 0.042);
    bar(b, "wood_handle", &[[-0.102, 0.0, 0.046, 0.0208, 0.012], [0.02, 0.002, 0.044, 0.0215, 0.01], [0.115, 0.002, 0.042, 0.0215, 0.012], [0.122, 0.007, 0.038, 0.017, 0.01]]);
    pistol_grip(b, "leather_dark", 0.03, 0.105);
    trigger(b, 0.004);
    b.mat("brass").vary().bx([-0.028, 0.035, -0.14], [0.028, 0.095, 0.06], 0.006);
    tube_z(b, "ceramic", 0.068, -0.14, -0.36, 0.015, 0.012, 16);
    for i in 0..3 {
        coil(b, 0.068, -0.18 - 0.07 * i as f32, 0.026 - 0.003 * i as f32, 0.045);
    }
    b.mat("copper");
    for (i, r) in [0.05f32, 0.036].iter().enumerate() {
        b.torus(vec3(0.0, 0.068, -0.39 - 0.03 * i as f32), Vec3::Z, *r, 0.009, 26, 9);
    }
    tube_z(b, "steel_bright", 0.068, -0.35, -0.48, 0.006, 0.004, 10);
    b.mat("glow_blue").sphere(vec3(0.0, 0.068, -0.49), Vec3::splat(0.017), 14);
    for i in 0..3 {
        let a = i as f32 * TAU / 3.0 + 0.5;
        let d = vec3(a.cos(), a.sin(), 0.0);
        let mut p = vec3(0.0, 0.068, -0.485);
        let mut path = vec![p];
        for k in 1..6 {
            let j = b.rng.dir() * 0.008;
            p = vec3(0.0, 0.068, -0.485 + 0.018 * k as f32) + d * 0.0095 * k as f32 + j;
            path.push(p);
        }
        b.tube(&path, 0.0012, 4);
    }
    b.mat("glass");
    for i in 0..3 {
        let z = 0.03 - 0.055 * i as f32;
        b.mat("steel_dark").cyl(vec3(0.0, 0.094, z), vec3(0.0, 0.102, z), 0.016, 0.016, 14);
        b.mat("glow_orange").cyl(vec3(0.0, 0.1, z), vec3(0.0, 0.13, z), 0.004, 0.004, 6);
        b.mat("glass").lathe_at(vec3(0.011, 0.128, z), 0.0045, 0.02);
        b.lathe_at(vec3(-0.011, 0.128, z), 0.0045, 0.02);
        b.mat("steel_dark").cyl(vec3(0.0, 0.13, z), vec3(0.0, 0.136, z), 0.015, 0.011, 14);
    }
    b.mat("rubber").cable(&[vec3(0.03, 0.06, 0.03), vec3(0.055, 0.05, -0.06), vec3(0.045, 0.06, -0.18), vec3(0.015, 0.068, -0.35)], 0.005, 8);
    screws(b, &[(-0.045, 0.05), (0.125, 0.05), (0.125, 0.082), (-0.045, 0.082)], 0.028);
}

impl B {
    /// Small upright capsule.
    fn lathe_at(&mut self, c: Vec3, r: f32, h: f32) -> &mut Self {
        self.sphere(c - Vec3::Y * h * 0.3, vec3(r, h * 0.8, r), 10)
    }
}

fn railgun(b: &mut B) {
    profile(b, "composite", &[(-0.36, -0.045), (-0.33, -0.055), (-0.14, 0.01), (0.03, 0.01), (0.08, -0.008), (0.3, 0.0), (0.3, 0.105), (0.1, 0.125), (-0.12, 0.12), (-0.36, 0.085)], 0.052, 0.012);
    pistol_grip(b, "rubber", 0.032, 0.105);
    trigger(b, 0.01);
    b.mat("titanium").vary();
    for y in [0.028f32, 0.088] {
        side(b, |b| {
            b.extrude(&[vec2(0.28, y - 0.012), vec2(0.9, y - 0.009), vec2(0.96, y), vec2(0.9, y + 0.009), vec2(0.28, y + 0.012)], 0.03, 0.004);
        });
    }
    b.mat("glow_blue").bx([-0.003, 0.041, -0.9], [0.003, 0.045, -0.3], 0.0);
    b.bx([-0.003, 0.071, -0.9], [0.003, 0.075, -0.3], 0.0);
    b.mat("composite_dark");
    for i in 0..6 {
        let z = -0.36 - 0.095 * i as f32;
        b.bx([-0.024, 0.008, z - 0.012], [0.024, 0.032, z + 0.012], 0.004);
        b.bx([-0.024, 0.084, z - 0.012], [0.024, 0.108, z + 0.012], 0.004);
        for s in [1.0f32, -1.0] {
            b.bx([s * 0.021 - 0.003, 0.03, z - 0.008], [s * 0.021 + 0.003, 0.086, z + 0.008], 0.001);
        }
    }
    for s in [1.0f32, -1.0] {
        b.mat("glow_blue").cube(vec3(s * 0.0265, 0.06, -0.1), vec3(0.0007, 0.003, 0.15), 0.0);
        b.mat("rubber").cable(&[vec3(s * 0.026, 0.025, 0.05), vec3(s * 0.04, 0.012, -0.1), vec3(s * 0.038, 0.014, -0.25), vec3(s * 0.02, 0.022, -0.35)], 0.006, 8);
    }
    b.mat("plastic_black").bx([-0.03, -0.055, -0.24], [0.03, 0.002, -0.13], 0.008);
    b.mat("label").at(t(0.0305, -0.026, -0.185) * ry(90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.02, 0.0, 0.0), vec3(0.0, 0.02, 0.0), label("bolt"));
    });
    rail(b, 0.08, -0.12, 0.122);
    red_dot(b, 0.13, -0.02);
    // Charge display beside the sight, leaning out of the way
    b.mat("composite_dark").at(t(-0.034, 0.104, 0.05) * rz(24.0), |b| {
        b.cube(vec3(0.0, 0.0, -0.022), vec3(0.018, 0.0155, 0.02), 0.004);
        b.mat("screen").decal(vec3(0.0, 0.0, -0.0015), vec3(0.0145, 0.0, 0.0), vec3(0.0, 0.0125, 0.0), screen(3));
    });
    screws(b, &[(-0.3, 0.0), (-0.1, 0.1), (0.05, 0.03), (0.27, 0.095), (0.27, 0.01)], 0.026);
}

fn grenade(b: &mut B) {
    // A tin packed with scrap and a sparking fuse
    b.mat("sheet").vary().lathe(&[(0.0, -0.05), (0.031, -0.05), (0.033, -0.047), (0.0315, -0.044), (0.0315, 0.04), (0.033, 0.043), (0.031, 0.046), (0.0, 0.043)], 22, TAU);
    b.mat("canvas_grey").wrap(vec3(0.0, -0.02, 0.0), vec3(0.0, 0.012, 0.0), 0.0325, 0.0045, 4);
    b.mat("iron_raw");
    for i in 0..12 {
        let a = i as f32 * TAU / 12.0;
        let d = vec3(a.cos(), 0.0, a.sin());
        b.cyl(d * 0.036 + Vec3::Y * -0.04, d * 0.036 + Vec3::Y * 0.03, 0.0022, 0.0018, 5);
        b.cyl(d * 0.036 + Vec3::Y * 0.03, d * 0.036 + Vec3::Y * 0.032, 0.005, 0.005, 6);
    }
    b.mat("rope").wrap(vec3(0.0, -0.032, 0.0), vec3(0.0, -0.024, 0.0), 0.039, 0.002, 2);
    b.wrap(vec3(0.0, 0.018, 0.0), vec3(0.0, 0.026, 0.0), 0.039, 0.002, 2);
    b.mat("steel_dark").cyl(vec3(0.0, 0.042, 0.0), vec3(0.0, 0.058, 0.0), 0.011, 0.009, 6);
    b.cable(&[vec3(0.009, 0.056, 0.0), vec3(0.03, 0.06, 0.0), vec3(0.042, 0.035, 0.0), vec3(0.043, -0.02, 0.0)], 0.0035, 6);
    b.torus(vec3(-0.018, 0.062, 0.0), Vec3::Z, 0.011, 0.0016, 16, 5);
}

/// Shaft along z with the head at -z. Bolts are short with plastic vanes.
fn arrow(b: &mut B, len: f32, r: f32, bolt: bool) {
    let (tail, tip) = (len * 0.5, -len * 0.5);
    tube_z(b, if bolt { "composite_dark" } else { "wood_fresh" }, 0.0, tail, tip, r, r, 8);
    if bolt {
        b.mat("steel_bright");
        for k in 0..3 {
            b.at(rz(120.0 * k as f32) * ry(90.0), |b| {
                b.extrude(&[vec2(-tip - 0.005, 0.0), vec2(-tip + 0.045, 0.0), vec2(-tip, 0.014)], 0.0014, 0.0003);
            });
        }
        tube_z(b, "steel_dark", 0.0, tip + 0.01, tip - 0.045, r * 1.25, 0.0005, 8);
    } else {
        b.at(t(0.0, 0.0, tip + 0.012), |b| flint(b, 0.055, 0.0125, 0.004, 0.0, "stone_knapped"));
        b.mat("rope").wrap(vec3(0.0, 0.0, tip + 0.03), vec3(0.0, 0.0, tip + 0.004), r * 1.15, 0.0012, 8);
        b.wrap(vec3(0.0, 0.0, tail - 0.02), vec3(0.0, 0.0, tail - 0.03), r * 1.1, 0.001, 5);
    }
    b.mat(if bolt { "vane" } else { "linen" });
    let (l, h) = if bolt { (0.05, 0.012) } else { (0.085, 0.016) };
    for k in 0..3 {
        b.at(rz(120.0 * k as f32 + 30.0) * ry(90.0), |b| {
            let x = -tail + 0.02;
            b.extrude(&[vec2(x, r * 0.8), vec2(x + l, r * 0.8), vec2(x + l * 0.35, r + h), vec2(x - 0.006, r + h)], 0.0012, 0.0002);
        });
    }
}

fn chainsaw(b: &mut B) {
    // Rear grip at the origin, engine block in front, bar towards -z.
    profile(b, "paint_orange", &[(0.07, -0.07), (0.3, -0.07), (0.32, -0.04), (0.32, 0.05), (0.27, 0.085), (0.1, 0.085), (0.07, 0.05)], 0.15, 0.014);
    profile(b, "plastic_black", &[(-0.06, -0.07), (0.1, -0.075), (0.1, -0.055), (-0.035, -0.045), (-0.035, 0.012), (0.09, 0.03), (0.09, 0.058), (-0.05, 0.035), (-0.068, 0.0)], 0.032, 0.009);
    trigger(b, 0.012);
    b.mat("rubber").cable(&[vec3(-0.08, -0.05, -0.2), vec3(-0.095, 0.06, -0.2), vec3(-0.06, 0.135, -0.21), vec3(0.04, 0.14, -0.22), vec3(0.085, 0.07, -0.22), vec3(0.078, -0.04, -0.22)], 0.011, 10);
    b.mat("plastic_black").bx([-0.06, 0.05, -0.315], [0.06, 0.15, -0.302], 0.004);
    vents(b, -0.12, 0.018, 6, 0.03, 0.022, 0.0755);
    // Starter housing and fuel caps
    b.mat("steel_dark").cyl(vec3(-0.074, -0.005, -0.2), vec3(-0.088, -0.005, -0.2), 0.05, 0.046, 24);
    b.mat("plastic_black").cyl(vec3(-0.07, -0.045, -0.11), vec3(-0.084, -0.045, -0.11), 0.017, 0.016, 14);
    b.mat("rust_dark").bx([0.074, -0.04, -0.3], [0.092, 0.04, -0.21], 0.004);
    let end = 0.72;
    side(b, |b| {
        b.at(t(0.0, 0.0, 0.045), |b| {
            let outline = |g: f32| {
                let h = 0.032 + g;
                let mut poly = vec![vec2(0.3, -h), vec2(end - 0.03, -h)];
                for i in 1..8 {
                    let a = -PI / 2.0 + PI * i as f32 / 8.0;
                    poly.push(vec2(end - 0.03 + a.cos() * h, a.sin() * h));
                }
                poly.extend([vec2(end - 0.03, h), vec2(0.3, h)]);
                poly
            };
            b.mat("steel").extrude(&outline(0.0), 0.005, 0.001);
            b.mat("steel_dark").extrude(&outline(0.005), 0.0028, 0.0005);
            // Cutters
            for i in 0..20 {
                let x = 0.33 + 0.019 * i as f32;
                for s in [1.0f32, -1.0] {
                    let z = if i % 2 == 0 { 0.0025 } else { -0.0025 };
                    b.cube(vec3(x, s * 0.0395, z), vec3(0.0055, 0.0035, 0.0022), 0.0006);
                }
            }
        });
    });
    b.mat("label").at(t(0.0757, 0.055, -0.19) * ry(90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.05, 0.0, 0.0), vec3(0.0, 0.0125, 0.0), label("atlas"));
    });
    screws(b, &[(0.1, -0.055), (0.29, -0.055), (0.1, 0.07)], 0.075);
}

/// The made one lies askew in its file. Its two handles come to where the hands of `arms.rs` are.
fn made_chainsaw(b: &mut B) {
    let level = Affine3A::from_quat(Quat::from_xyzw(-0.1774, -0.46113, -0.04656, 0.86817));
    // Places along the made one and in the game: tip, root of the bar, front handle, rear handle, end
    const ALONG: [(f32, f32); 5] = [(-0.477, -0.66), (-0.047, -0.277), (0.066, -0.2), (0.41, -0.005), (0.491, 0.05)];
    for (mat, mut mesh) in crate::scan::parts("tool_chainsaw", &[], FULL) {
        mesh.transform(&level);
        for p in &mut mesh.pos {
            let k = ALONG[1..4].iter().filter(|a| a.0 < p.z).count();
            let (from, to) = (ALONG[k], ALONG[k + 1]);
            *p = vec3((p.x + 0.016) * 0.625, (p.y - 0.014) * 0.68 + 0.046, from.1 + (p.z - from.0) * (to.1 - from.1) / (to.0 - from.0));
        }
        b.mat_id(mat);
        b.add_raw(mesh);
    }
}

fn scanner(b: &mut B) {
    pistol_grip(b, "rubber", 0.03, 0.105);
    trigger(b, 0.014);
    profile(b, "composite", &[(-0.06, 0.016), (0.1, 0.012), (0.15, 0.03), (0.15, 0.07), (0.1, 0.085), (-0.07, 0.1), (-0.075, 0.03)], 0.075, 0.01);
    profile(b, "composite_dark", &[(0.02, 0.02), (0.05, 0.02), (0.05, 0.088), (0.02, 0.09)], 0.079, 0.003);
    // Tilted display facing the user
    b.at(t(0.0, 0.105, 0.045) * rx(-50.0), |b| {
        b.mat("plastic_black").cube(Vec3::ZERO, vec3(0.05, 0.036, 0.007), 0.004);
        b.mat("screen").decal(vec3(0.0, 0.0, 0.0075), vec3(0.043, 0.0, 0.0), vec3(0.0, 0.029, 0.0), screen(0));
    });
    b.mat("steel_dark").at(t(0.0, 0.05, 0.0) * rx(-90.0), |b| {
        b.lathe(&[(0.018, 0.145), (0.024, 0.15), (0.05, 0.19), (0.052, 0.195), (0.047, 0.194), (0.012, 0.162), (0.0, 0.162)], 24, TAU);
    });
    b.mat("glow_cyan").sphere(vec3(0.0, 0.05, -0.178), Vec3::splat(0.009), 12);
    b.mat("copper").torus(vec3(0.0, 0.05, -0.185), Vec3::Z, 0.03, 0.002, 24, 5);
    b.mat("rubber").cable(&[vec3(0.028, 0.085, -0.02), vec3(0.032, 0.13, -0.025), vec3(0.03, 0.2, -0.02)], 0.004, 8);
    for s in [1.0f32, -1.0] {
        b.mat("glow_green").cube(vec3(s * 0.038, 0.06, 0.03), vec3(0.0007, 0.002, 0.014), 0.0);
    }
    screws(b, &[(-0.05, 0.03), (0.08, 0.03), (0.08, 0.075)], 0.0375);
}
