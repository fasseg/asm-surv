//! Tools, weapons and ammunition: grip at the origin, business end towards -z.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Vec2, Vec3, vec2, vec3};

use crate::mb::{B, rx, ry, rz, t};
use crate::texgen::{label, screen};

pub fn build(b: &mut B, name: &str) -> bool {
    // Head up in the source: lay the haft down, head axis upright.
    let hammer = rz(90.0) * rx(-90.0);
    let axe = rz(180.0) * rx(-90.0);
    let gun = ry(90.0);
    match name {
        "tool_hatchet_stone" => {
            haft(b, 0.12, -0.36, 0.017, "wood_fresh");
            b.at(t(0.0, 0.055, -0.33) * rx(-90.0), |b| flint(b, 0.19, 0.055, 0.02, 0.35, "rock_dark"));
            lashing(b, -0.33, 0.032);
        }
        "tool_hatchet_metal" => hold(b, "hatchet", &[], 4000, axe, [0.5, 0.55, 0.82], 0.36),
        "tool_pickaxe_stone" => {
            haft(b, 0.25, -0.5, 0.019, "wood_fresh");
            for (s, l) in [(1.0f32, 0.26), (-1.0, 0.2)] {
                b.at(t(0.0, 0.0, -0.46) * rx(98.0 * s), |b| flint(b, l, 0.032, 0.026, 0.0, "rock_dark"));
            }
            lashing(b, -0.46, 0.034);
        }
        "tool_pickaxe_metal" => hold(b, "picke_dirty_01", &[], 4000, hammer, [0.5, 0.5, 0.62], 0.85),
        "tool_shovel" => hold(b, "rusted_spade_01", &[], 4500, rx(90.0), [0.5, 0.5, 0.62], 1.05),
        "tool_hammer" => hold(b, "cross_pein_hammer", &[], 2100, hammer, [0.5, 0.5, 0.8], 0.33),
        "tool_wrench" => hold(b, "adjustable_wrench", &[], 4500, hammer, [0.5, 0.5, 0.8], 0.29),
        "tool_drill" => hold(b, "Drill_01", &[], 2900, ry(-90.0), [0.5, 0.5, 0.6], 0.24),
        "tool_knife" => knife(b),
        "tool_sickle" => sickle(b),
        "tool_chainsaw" => chainsaw(b),
        "tool_scanner" => scanner(b),
        "tool_torch" => {
            haft(b, 0.12, -0.38, 0.018, "wood_dark");
            b.mat("burlap").vary();
            for i in 0..5 {
                let z = -0.36 - 0.035 * i as f32;
                let tilt = b.rng.range(-0.3, 0.3);
                b.torus(vec3(0.0, 0.0, z), vec3(tilt, 0.1, 1.0), 0.026, 0.021, 14, 7);
            }
            b.mat("bark_burnt").sphere(vec3(0.0, 0.0, -0.53), vec3(0.042, 0.042, 0.03), 12);
            b.mat("ember");
            for _ in 0..12 {
                let d = b.rng.dir();
                b.sphere(vec3(0.0, 0.0, -0.5) + d * vec3(0.043, 0.043, 0.045), Vec3::splat(0.009), 6);
            }
            b.mat("iron_raw").wrap(vec3(0.0, 0.0, -0.33), vec3(0.0, 0.0, -0.52), 0.048, 0.0025, 4);
        }
        "tool_flashlight" => {
            b.mat("paint_olive").at(rx(-90.0), |b| {
                b.lathe(
                    &[(0.0, -0.09), (0.014, -0.09), (0.018, -0.085), (0.018, -0.07), (0.0165, -0.068), (0.0165, 0.07),
                      (0.02, 0.078), (0.031, 0.11), (0.033, 0.112), (0.033, 0.14), (0.029, 0.142), (0.029, 0.136)],
                    24, TAU);
                b.mat("rubber");
                for i in 0..7 {
                    b.torus(vec3(0.0, -0.05 + 0.014 * i as f32, 0.0), Vec3::Y, 0.0165, 0.0022, 20, 5);
                }
                b.mat("glow_white").cyl_y([0.0, 0.128, 0.0], 0.0285, 0.006, 20);
                b.mat("plastic_black").cube(vec3(0.0, 0.055, 0.0175), vec3(0.005, 0.011, 0.004), 0.002);
            });
        }
        "wpn_club" => club(b),
        "wpn_mace" => mace(b),
        "wpn_spear_stone" => {
            haft(b, 0.85, -0.95, 0.016, "wood_fresh");
            b.at(t(0.0, 0.0, -0.9) * rz(20.0), |b| flint(b, 0.24, 0.038, 0.016, 0.03, "rock_dark"));
            lashing(b, -0.92, 0.021);
            b.mat("leather").wrap(vec3(0.0, 0.0, 0.09), vec3(0.0, 0.0, -0.09), 0.019, 0.004, 14);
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
        "wpn_sword" => sword(b),
        "wpn_machete" => hold(b, "machete", &[], 3000, axe, [0.5, 0.5, 0.85], 0.72),
        "wpn_arc_blade" => arc_blade(b),
        "wpn_bow" => bow(b),
        "wpn_bow_compound" => compound_bow(b),
        "wpn_crossbow" => crossbow(b),
        "wpn_pipe_pistol" => pipe_pistol(b),
        "wpn_revolver" => revolver(b),
        "wpn_pistol" => hold(b, "service_pistol", &["_a", "!magazine", "!bullet"], 6000, gun, [0.5, 0.42, 0.75], 0.205),
        "wpn_smg" => smg(b),
        "wpn_rifle_bolt" => hold(b, "bolt_action_rifle_7_62", &["!scope", "!bulle"], 6500, gun, [0.5, 0.36, 0.73], 1.12),
        "wpn_sniper" => sniper(b),
        "wpn_rifle_auto" => rifle_auto(b),
        "wpn_shotgun" => shotgun(b),
        "wpn_flamethrower" => flamethrower(b),
        "wpn_launcher" => launcher(b),
        "wpn_coilgun" => coilgun(b),
        "wpn_laser_pistol" => laser_pistol(b),
        "wpn_laser_rifle" => laser_rifle(b),
        "wpn_plasma_rifle" => plasma_rifle(b),
        "wpn_tesla" => tesla(b),
        "wpn_railgun" => railgun(b),
        "wpn_sling" => {
            b.mat("leather").at(t(0.0, -0.42, 0.0), |b| {
                b.sheet(10, 6, vec2(0.16, 0.08), |u, v| {
                    let (x, z) = ((u - 0.5) * 0.15, (v - 0.5) * 0.075 * (u * PI).sin().max(0.15));
                    vec3(x, x * x * 6.0 + z * z * 8.0 - 0.02, z)
                });
                b.sheet(10, 6, vec2(0.16, 0.08), |u, v| {
                    let (x, z) = ((0.5 - u) * 0.15, (v - 0.5) * 0.075 * (u * PI).sin().max(0.15));
                    vec3(x, x * x * 6.0 + z * z * 8.0 - 0.023, z)
                });
            });
            b.at(t(0.0, -0.385, 0.0), |b| {
                b.scan_in("stone_01", &[], 300, ry(20.0), Vec3::ZERO, Vec3::splat(0.032));
            });
            b.mat("rope");
            for s in [1.0f32, -1.0] {
                b.cable(&[vec3(s * 0.072, -0.41, 0.0), vec3(s * 0.05, -0.25, 0.005), vec3(s * 0.012, -0.05, 0.0), vec3(s * 0.008, 0.05, 0.0)], 0.0035, 6);
            }
            b.torus(vec3(0.0, 0.07, 0.0), Vec3::Z, 0.018, 0.0035, 14, 6);
        }
        "wpn_grenade" => grenade(b),
        "wpn_molotov" => {
            b.mat("glass_amber").lathe(
                &[(0.0, -0.13), (0.032, -0.13), (0.036, -0.124), (0.036, 0.02), (0.03, 0.045), (0.015, 0.075), (0.0135, 0.12), (0.016, 0.122), (0.016, 0.135), (0.0, 0.135)],
                20, TAU);
            b.mat("linen").vary();
            b.cable(&[vec3(0.0, 0.12, 0.0), vec3(0.0, 0.15, 0.0), vec3(0.015, 0.18, 0.005), vec3(0.045, 0.17, 0.012), vec3(0.055, 0.13, 0.01)], 0.011, 7);
            b.wrap(vec3(0.0, 0.095, 0.0), vec3(0.0, 0.118, 0.0), 0.017, 0.005, 3);
            b.mat("label").at(ry(20.0), |b| {
                b.decal(vec3(0.0, -0.05, 0.0365), vec3(0.02, 0.0, 0.0), vec3(0.0, 0.028, 0.0), label("paper"));
            });
            b.mat("ember").sphere(vec3(0.055, 0.128, 0.01), Vec3::splat(0.011), 8);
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

/// Places a scan so that the point `grip` (0..1 within its turned bounds) is at the origin.
fn hold(b: &mut B, id: &str, filter: &[&str], tris: usize, rot: Affine3A, grip: [f32; 3], length: f32) {
    let parts = crate::scan::parts(id, filter, tris);
    let (lo, hi) = parts.iter().flat_map(|(_, p)| &p.pos).fold(
        (Vec3::INFINITY, Vec3::NEG_INFINITY),
        |(lo, hi), p| {
            let p = rot.transform_point3(*p);
            (lo.min(p), hi.max(p))
        },
    );
    let at = lo + (hi - lo) * Vec3::from(grip);
    let s = length / (hi.z - lo.z);
    b.at(Affine3A::from_scale(Vec3::splat(s)) * Affine3A::from_translation(-at) * rot, |b| {
        for (mat, mesh) in parts {
            b.mat_id(mat);
            b.add_raw(mesh);
        }
    });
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

/// Barrel with a visible bore.
fn barrel(b: &mut B, mat: &str, y: f32, z0: f32, z1: f32, r: f32) {
    b.mat(mat).pipe(vec3(0.0, y, z0), vec3(0.0, y, z1), r, r * 0.45, 16);
    tube_z(b, "gunmetal", y, z0, z1 + r * 2.5, r * 0.56, r * 0.56, 10);
}

/// Slightly crooked stick from z0 (butt) to z1.
fn haft(b: &mut B, z0: f32, z1: f32, r: f32, mat: &str) {
    let n = 7;
    let mut path = Vec::new();
    let mut radii = Vec::new();
    for i in 0..=n {
        let f = i as f32 / n as f32;
        let wob = r * 0.35;
        path.push(vec3(b.rng.range(-wob, wob), b.rng.range(-wob, wob), z0 + (z1 - z0) * f));
        radii.push(r * b.rng.range(0.92, 1.08));
    }
    radii[0] *= 0.85;
    b.mat(mat).vary().tube_r(&path, &radii, 10);
}

fn lashing(b: &mut B, z: f32, r: f32) {
    b.mat("rope");
    b.wrap(vec3(0.0, 0.0, z + 0.045), vec3(0.0, 0.0, z - 0.045), r, 0.0042, 9);
    for s in [1.0f32, -1.0] {
        let path: Vec<Vec3> = (0..=16)
            .map(|i| {
                let a = i as f32 / 16.0 * TAU;
                vec3(a.cos() * r * 1.1, a.sin() * r * 1.1, z + a.cos() * 0.04 * s)
            })
            .collect();
        b.tube(&path, 0.0042, 5);
    }
}

/// Knapped blade along -z starting at the origin: `w` half width, `th` half thickness.
fn flint(b: &mut B, len: f32, w: f32, th: f32, blunt: f32, mat: &str) {
    let mut rings = Vec::new();
    let n = 9;
    for i in 0..=n {
        let f = i as f32 / n as f32;
        let taper = if f < 0.25 { 0.6 + f * 1.6 } else { (1.0 - ((f - 0.25) / 0.75).powf(1.7)).max(blunt).max(0.03) };
        let ring = (0..10)
            .map(|k| {
                let a = k as f32 / 10.0 * TAU;
                let jitter = b.rng.range(0.8, 1.12);
                let x = a.cos().signum() * a.cos().abs().powf(0.8) * th * taper.powf(0.7) * jitter;
                let y = a.sin().signum() * a.sin().abs().powf(1.2) * w * taper * b.rng.range(0.9, 1.05);
                vec3(x, y, -len * f)
            })
            .rev()
            .collect::<Vec<_>>();
        rings.push(ring);
    }
    b.mat(mat).vary().loft(&rings, true, true, 12.0);
}

/// Pistol grip around the origin, tilted back.
fn pistol_grip(b: &mut B, mat: &str, width: f32, height: f32) {
    let h = height;
    profile(
        b,
        mat,
        &[(-0.052, -h * 0.55), (-0.012, -h * 0.6), (0.004, -h * 0.25), (0.004, 0.0), (0.02, h * 0.35), (0.022, h * 0.45), (-0.032, h * 0.45), (-0.026, h * 0.2), (-0.032, -h * 0.1)],
        width,
        width * 0.28,
    );
}

/// Guard loop and trigger in front of the grip; `y` is the receiver's lower edge.
fn trigger(b: &mut B, y: f32) {
    b.mat("gunmetal");
    b.cable(&[vec3(0.0, y, -0.02), vec3(0.0, y - 0.035, -0.024), vec3(0.0, y - 0.042, -0.045), vec3(0.0, y - 0.03, -0.075), vec3(0.0, y, -0.08)], 0.0032, 6);
    b.cable(&[vec3(0.0, y, -0.045), vec3(0.0, y - 0.013, -0.049), vec3(0.0, y - 0.027, -0.043)], 0.003, 6);
}

fn rail(b: &mut B, z0: f32, z1: f32, y: f32) {
    b.mat("gunmetal");
    b.bx([-0.009, y, z1], [0.009, y + 0.005, z0], 0.001);
    let n = ((z0 - z1) / 0.01) as i32;
    for i in 0..n {
        let z = z0 - 0.005 - 0.01 * i as f32;
        b.cube(vec3(0.0, y + 0.007, z), vec3(0.0105, 0.0025, 0.0028), 0.0);
    }
}

fn red_dot(b: &mut B, y: f32, z: f32) {
    b.mat("plastic_black").bx([-0.014, y, z - 0.03], [0.014, y + 0.012, z + 0.03], 0.003);
    b.mat("gunmetal").pipe(vec3(0.0, y + 0.03, z + 0.03), vec3(0.0, y + 0.03, z - 0.03), 0.02, 0.003, 20);
    b.mat("lens").cyl(vec3(0.0, y + 0.03, z - 0.02), vec3(0.0, y + 0.03, z - 0.022), 0.017, 0.017, 18);
    b.mat("steel_dark").cyl(vec3(0.018, y + 0.03, z), vec3(0.03, y + 0.03, z), 0.007, 0.007, 10);
}

fn iron_sights(b: &mut B, y: f32, rear: f32, front: f32) {
    b.mat("gunmetal");
    for s in [1.0f32, -1.0] {
        b.cube(vec3(s * 0.006, y + 0.006, rear), vec3(0.003, 0.007, 0.004), 0.001);
    }
    b.cube(vec3(0.0, y + 0.005, front), vec3(0.0018, 0.009, 0.005), 0.0008);
    b.cube(vec3(0.0, y - 0.002, front), vec3(0.006, 0.003, 0.009), 0.001);
}

fn screws(b: &mut B, points: &[(f32, f32)], x: f32) {
    b.mat("steel_dark");
    for &(z, y) in points {
        for s in [1.0f32, -1.0] {
            b.cyl(vec3(s * (x - 0.001), y, -z), vec3(s * (x + 0.0015), y, -z), 0.004, 0.0032, 8);
        }
    }
}

/// Dark slots on both sides.
fn vents(b: &mut B, z0: f32, step: f32, n: i32, y: f32, h: f32, x: f32) {
    b.mat("plastic_black");
    for i in 0..n {
        for s in [1.0f32, -1.0] {
            b.cube(vec3(s * x, y, z0 - step * i as f32), vec3(0.0012, h, step * 0.28), 0.0008);
        }
    }
}

fn tape(b: &mut B, mat: &str, y: f32, z0: f32, z1: f32, r: f32, turns: u32) {
    b.mat(mat).wrap(vec3(0.0, y, z0), vec3(0.0, y, z1), r, (z0 - z1) / turns as f32 * 0.55, turns);
}

fn knife(b: &mut B) {
    side(b, |b| {
        b.mat("steel_bright");
        let poly = [vec2(0.07, -0.017), vec2(0.15, -0.02), vec2(0.2, -0.014), vec2(0.245, 0.012), vec2(0.17, 0.014), vec2(0.07, 0.013)];
        b.blade(&poly, |p| if p.y < -0.01 || p.x > 0.23 { 0.0003 } else { 0.0021 });
        b.mat("steel_dark").extrude(&[vec2(0.058, -0.027), vec2(0.07, -0.029), vec2(0.07, 0.021), vec2(0.058, 0.019)], 0.02, 0.003);
    });
    profile(b, "wood_handle", &[(-0.06, -0.017), (-0.035, -0.013), (0.0, -0.017), (0.035, -0.013), (0.058, -0.015), (0.058, 0.013), (0.0, 0.014), (-0.05, 0.013), (-0.062, 0.004)], 0.022, 0.007);
    b.mat("brass");
    for z in [0.035f32, -0.005, -0.04] {
        b.cyl(vec3(-0.0118, 0.0, z), vec3(0.0118, 0.0, z), 0.0035, 0.0035, 10);
    }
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
    b.mat("wood").vary().at(rx(-90.0), |b| {
        b.lathe(&[(0.0, -0.1), (0.024, -0.098), (0.026, -0.085), (0.017, -0.07), (0.018, 0.1), (0.03, 0.32), (0.038, 0.52), (0.034, 0.6), (0.0, 0.615)], 16, TAU);
    });
    b.mat("leather_dark").wrap(vec3(0.0, 0.0, 0.065), vec3(0.0, 0.0, -0.09), 0.019, 0.0045, 17);
    b.mat("rust");
    for i in 0..15 {
        let a = i as f32 * 2.4;
        let z = -0.33 - 0.018 * i as f32;
        let d = vec3(a.cos(), a.sin(), b.rng.range(-0.25, 0.25)).normalize();
        let p = vec3(0.0, 0.0, z);
        b.cyl(p + d * 0.02, p + d * 0.075, 0.0024, 0.0008, 6);
        b.cyl(p - d * 0.033, p - d * 0.04, 0.006, 0.006, 7);
    }
    b.mat("iron_raw").wrap(vec3(0.0, 0.0, -0.36), vec3(0.0, 0.0, -0.42), 0.036, 0.0025, 5);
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

fn sword(b: &mut B) {
    side(b, |b| {
        b.mat("steel").vary();
        let mut poly = vec![vec2(0.1, -0.022), vec2(0.35, -0.024)];
        // A few nicks in the edge
        for i in 0..4 {
            let x = 0.42 + 0.07 * i as f32;
            poly.extend([vec2(x, -0.0245), vec2(x + 0.007, -0.0205), vec2(x + 0.016, -0.0245)]);
        }
        poly.extend([vec2(0.78, -0.018), vec2(0.86, 0.006), vec2(0.76, 0.022), vec2(0.1, 0.022)]);
        b.blade(&poly, |p| if p.y < -0.017 || p.y > 0.0215 || p.x > 0.8 { 0.0004 } else { 0.003 });
        b.mat("steel_dark");
        for z in [1.0f32, -1.0] {
            b.cube(vec3(0.38, 0.004, z * 0.0022), vec3(0.27, 0.003, 0.0012), 0.0005);
        }
        b.mat("rust_dark").extrude(&[vec2(0.085, -0.075), vec2(0.105, -0.085), vec2(0.105, 0.06), vec2(0.085, 0.07)], 0.018, 0.003);
    });
    tube_z(b, "steel_dark", 0.0, 0.1, -0.09, 0.012, 0.012, 10);
    b.mat("leather").wrap(vec3(0.0, 0.0, 0.085), vec3(0.0, 0.0, -0.08), 0.0145, 0.0048, 17);
    b.mat("iron_raw").cyl(vec3(0.0, 0.0, 0.09), vec3(0.0, 0.0, 0.118), 0.021, 0.019, 6);
}

fn arc_blade(b: &mut B) {
    profile(b, "composite_dark", &[(-0.09, -0.02), (-0.04, -0.014), (0.0, -0.018), (0.05, -0.014), (0.08, -0.03), (0.11, -0.03), (0.11, 0.025), (0.08, 0.02), (-0.08, 0.016), (-0.098, 0.004)], 0.028, 0.008);
    b.mat("rubber");
    for i in 0..7 {
        b.cube(vec3(0.0, -0.002, 0.045 - 0.014 * i as f32), vec3(0.0155, 0.017, 0.0035), 0.002);
    }
    side(b, |b| {
        b.mat("titanium").vary();
        b.blade(&[vec2(0.1, -0.012), vec2(0.74, -0.012), vec2(0.8, 0.01), vec2(0.72, 0.03), vec2(0.16, 0.03), vec2(0.1, 0.02)], |_| 0.0035);
        b.mat("glow_cyan");
        b.blade(&[vec2(0.115, -0.026), vec2(0.73, -0.026), vec2(0.815, 0.009), vec2(0.735, -0.012), vec2(0.115, -0.012)], |p| if p.y < -0.02 || p.x > 0.8 { 0.0004 } else { 0.0032 });
        b.mat("composite_dark");
        for i in 0..6 {
            b.extrude(&[vec2(0.16 + 0.095 * i as f32, 0.002), vec2(0.2 + 0.095 * i as f32, 0.002), vec2(0.215 + 0.095 * i as f32, 0.024), vec2(0.175 + 0.095 * i as f32, 0.024)], 0.0095, 0.001);
        }
    });
    b.mat("glow_cyan").cyl(vec3(0.0, 0.0, 0.101), vec3(0.0, 0.0, 0.094), 0.007, 0.009, 10);
    b.mat("copper").wrap(vec3(0.0, 0.0, -0.112), vec3(0.0, 0.0, -0.14), 0.02, 0.0025, 5);
}

fn bow(b: &mut B) {
    let mut path = Vec::new();
    let mut radii = Vec::new();
    for i in -12..=12 {
        let f = i as f32 / 12.0;
        let a = f.abs();
        // Recurve: back towards the archer, tips forward again.
        let z = 0.16 * (a * 1.7).powi(2) / 2.0 - 0.17 * (a - 0.7).max(0.0).powi(2) * 4.0;
        path.push(vec3(0.0, f * 0.72, z));
        radii.push(0.015 * (1.0 - a * 0.62));
    }
    b.mat("wood_handle").vary().at(Affine3A::from_scale(vec3(1.25, 1.0, 0.8)), |b| {
        b.tube_r(&path, &radii, 10);
    });
    b.mat("leather").wrap(vec3(0.0, -0.065, 0.0), vec3(0.0, 0.065, 0.0), 0.0175, 0.0045, 15);
    b.mat("rope");
    for s in [1.0f32, -1.0] {
        b.wrap(vec3(0.0, s * 0.2, 0.008), vec3(0.0, s * 0.235, 0.012), 0.0155, 0.0022, 8);
        b.wrap(vec3(0.0, s * 0.5, 0.053), vec3(0.0, s * 0.525, 0.058), 0.012, 0.002, 6);
    }
    let tip = path[24];
    b.mat("linen").tube(&[vec3(0.0, -tip.y, tip.z), vec3(0.0, 0.0, tip.z + 0.002), tip], 0.0016, 5);
}

fn compound_bow(b: &mut B) {
    let riser = [
        (0.0, -0.30), (0.03, -0.29), (0.05, -0.2), (0.022, -0.09), (0.018, 0.0), (0.024, 0.06), (0.06, 0.13), (0.055, 0.22), (0.03, 0.30),
        (0.0, 0.30), (0.02, 0.2), (0.022, 0.13), (-0.008, 0.07), (-0.02, 0.0), (-0.016, -0.08), (0.015, -0.19),
    ];
    profile(b, "gunmetal", &riser, 0.026, 0.004);
    pistol_grip(b, "rubber", 0.028, 0.09);
    for s in [1.0f32, -1.0] {
        b.mat("composite_dark").at(t(0.0, s * 0.29, -0.012), |b| {
            for x in [-0.011f32, 0.011] {
                b.tube_r(&[vec3(x, 0.0, 0.0), vec3(x, s * 0.12, 0.045), vec3(x, s * 0.2, 0.13)], &[0.0075, 0.006, 0.005], 6);
            }
        });
        let c = vec3(0.0, s * 0.5, 0.125);
        b.mat("steel_dark").cyl(c - Vec3::X * 0.006, c + Vec3::X * 0.006, 0.036, 0.036, 22);
        b.mat("steel").cyl(c - Vec3::X * 0.013, c + Vec3::X * 0.013, 0.008, 0.008, 10);
        b.mat("glow_orange").cube(c + vec3(0.0, 0.0, 0.0), vec3(0.0065, 0.012, 0.002), 0.0);
    }
    b.mat("linen");
    b.tube(&[vec3(0.0, -0.5, 0.16), vec3(0.0, 0.5, 0.16)], 0.0015, 5);
    b.tube(&[vec3(0.005, -0.5, 0.093), vec3(0.008, 0.5, 0.158)], 0.0014, 5);
    b.tube(&[vec3(0.005, 0.5, 0.093), vec3(0.008, -0.5, 0.158)], 0.0014, 5);
    // Sight and stabiliser
    b.mat("plastic_black").cube(vec3(0.02, 0.12, -0.075), vec3(0.004, 0.02, 0.03), 0.002);
    b.mat("gunmetal").torus(vec3(0.0, 0.12, -0.105), Vec3::Z, 0.022, 0.0025, 20, 6);
    b.mat("glow_green").sphere(vec3(0.0, 0.12, -0.105), Vec3::splat(0.0022), 6);
    tube_z(b, "composite_dark", -0.08, -0.02, -0.2, 0.008, 0.008, 12);
    tube_z(b, "rubber", -0.08, -0.19, -0.23, 0.014, 0.012, 14);
}

fn crossbow(b: &mut B) {
    profile(b, "wood_handle", &[(-0.33, -0.09), (-0.32, -0.12), (-0.18, -0.05), (-0.06, -0.012), (-0.045, -0.075), (-0.012, -0.085), (0.0, -0.02), (0.3, -0.005), (0.38, 0.0), (0.38, 0.032), (-0.1, 0.04), (-0.33, 0.01)], 0.04, 0.009);
    b.mat("steel_dark").bx([-0.008, 0.038, -0.37], [0.008, 0.043, 0.02], 0.001);
    let prod: Vec<Vec3> = (-10..=10)
        .map(|i| {
            let f = i as f32 / 10.0;
            vec3(f * 0.32, 0.022, -0.36 + 0.13 * f * f)
        })
        .collect();
    let radii: Vec<f32> = (-10..=10).map(|i| 0.011 - 0.005 * (i as f32 / 10.0).abs()).collect();
    b.mat("steel").at(Affine3A::from_scale(vec3(1.0, 1.0, 1.0)), |b| {
        b.tube_r(&prod, &radii, 8);
    });
    b.mat("rope").wrap(vec3(-0.03, 0.022, -0.36), vec3(0.03, 0.022, -0.36), 0.016, 0.004, 8);
    b.mat("linen").tube(&[prod[0], vec3(0.0, 0.046, -0.06), prod[20]], 0.0022, 5);
    b.mat("steel_dark").cyl(vec3(-0.014, 0.046, -0.05), vec3(0.014, 0.046, -0.05), 0.011, 0.011, 12);
    b.mat("iron_raw").cable(&[vec3(-0.03, 0.03, -0.37), vec3(-0.035, 0.0, -0.42), vec3(0.0, -0.01, -0.445), vec3(0.035, 0.0, -0.42), vec3(0.03, 0.03, -0.37)], 0.005, 7);
    trigger(b, -0.015);
    iron_sights(b, 0.052, 0.06, -0.33);
    b.at(t(0.0, 0.049, -0.24), |b| arrow(b, 0.36, 0.0045, true));
}

fn pipe_pistol(b: &mut B) {
    profile(b, "wood", &[(-0.055, -0.09), (-0.018, -0.1), (0.004, -0.03), (0.03, 0.0), (0.12, 0.012), (0.12, 0.032), (-0.03, 0.036), (-0.04, 0.0)], 0.03, 0.007);
    barrel(b, "rust_dark", 0.045, 0.02, -0.19, 0.0135);
    b.mat("rust").cyl(vec3(0.0, 0.045, 0.045), vec3(0.0, 0.045, 0.01), 0.018, 0.018, 6);
    b.cyl(vec3(0.0, 0.045, 0.058), vec3(0.0, 0.045, 0.045), 0.0055, 0.0055, 8);
    b.mat("iron_raw");
    for z in [-0.05f32, -0.1] {
        b.torus(vec3(0.0, 0.032, z), Vec3::Z, 0.0265, 0.0028, 18, 5);
        b.cube(vec3(0.0, 0.062, z), vec3(0.006, 0.004, 0.005), 0.001);
    }
    tape(b, "plastic_blue", 0.0, 0.0, 0.0001, 0.0, 1);
    b.mat("canvas_grey").at(t(0.0, -0.05, 0.022) * rx(20.0), |b| {
        b.wrap(vec3(0.0, -0.03, 0.0), vec3(0.0, 0.03, 0.0), 0.0215, 0.004, 8);
    });
    b.mat("steel_dark").cable(&[vec3(0.0, 0.05, 0.055), vec3(0.008, 0.07, 0.03), vec3(0.008, 0.066, 0.0)], 0.0022, 5);
    trigger(b, 0.0);
    b.mat("steel").cube(vec3(0.0, 0.062, -0.182), vec3(0.0015, 0.005, 0.004), 0.0005);
}

fn revolver(b: &mut B) {
    profile(b, "wood_handle", &[(-0.06, -0.085), (-0.018, -0.095), (-0.006, -0.05), (0.002, 0.0), (-0.004, 0.022), (-0.03, 0.022), (-0.034, 0.0), (-0.036, -0.03)], 0.03, 0.009);
    profile(b, "gunmetal", &[(-0.036, 0.0), (0.0, 0.0), (0.02, 0.0), (0.028, 0.005), (0.075, 0.005), (0.075, 0.068), (-0.01, 0.068), (-0.03, 0.055), (-0.04, 0.035)], 0.021, 0.004);
    let c = 0.034;
    b.mat("steel_dark").cyl(vec3(0.0, c, -0.021), vec3(0.0, c, -0.066), 0.0215, 0.0215, 24);
    for i in 0..6 {
        let d = Vec2::from_angle(i as f32 * TAU / 6.0 + 0.52);
        b.mat("gunmetal").cyl(vec3(d.x * 0.0205, c + d.y * 0.0205, -0.035), vec3(d.x * 0.0205, c + d.y * 0.0205, -0.0665), 0.004, 0.0045, 8);
        b.mat("brass").cyl(vec3(d.x * 0.013, c + d.y * 0.013, -0.0195), vec3(d.x * 0.013, c + d.y * 0.013, -0.0215), 0.0055, 0.0055, 10);
    }
    barrel(b, "gunmetal", 0.051, -0.07, -0.215, 0.0095);
    b.mat("gunmetal").bx([-0.0045, 0.058, -0.21], [0.0045, 0.067, -0.072], 0.0015);
    b.bx([-0.006, 0.03, -0.17], [0.006, 0.042, -0.072], 0.003);
    profile(b, "steel_dark", &[(-0.034, 0.045), (-0.022, 0.05), (-0.024, 0.07), (-0.042, 0.078), (-0.046, 0.073), (-0.034, 0.064)], 0.007, 0.0015);
    iron_sights(b, 0.066, 0.0, -0.2);
    trigger(b, 0.0);
}

#[allow(clippy::too_many_arguments)]
fn magazine(b: &mut B, mat: &str, z: f32, y: f32, len: f32, depth: f32, curve: f32, width: f32) {
    let n = 6;
    let mut front = Vec::new();
    let mut back = Vec::new();
    for i in 0..=n {
        let f = i as f32 / n as f32;
        let x = -z + curve * f * f;
        front.push((x + depth * 0.5, y - len * f));
        back.push((x - depth * 0.5, y - len * f + depth * 0.1 * f));
    }
    // Counter-clockwise: down the back, up the front.
    back.extend(front.into_iter().rev());
    profile(b, mat, &back, width, 0.003);
    b.mat("gunmetal");
    for i in 1..5 {
        let f = i as f32 / 5.0;
        let c = vec3(0.0, y - len * f, z - curve * f * f);
        b.cube(c, vec3(width * 0.5 + 0.0008, 0.0012, depth * 0.38), 0.0004);
    }
}

fn smg(b: &mut B) {
    // Welded from square tube and pipe.
    b.mat("rust_dark").vary().bx([-0.02, 0.02, -0.24], [0.02, 0.07, 0.12], 0.004);
    b.mat("gunmetal").pipe(vec3(0.0, 0.048, -0.23), vec3(0.0, 0.048, -0.36), 0.0185, 0.002, 18);
    barrel(b, "steel_dark", 0.048, -0.24, -0.4, 0.009);
    for i in 0..5 {
        for k in 0..6 {
            let a = k as f32 * TAU / 6.0 + (i % 2) as f32 * 0.5;
            let d = vec3(a.cos(), a.sin(), 0.0);
            let p = vec3(0.0, 0.048, -0.255 - 0.021 * i as f32);
            b.mat("plastic_black").cyl(p + d * 0.0178, p + d * 0.019, 0.0055, 0.0055, 8);
        }
    }
    pistol_grip(b, "wood_handle", 0.03, 0.105);
    trigger(b, 0.02);
    magazine(b, "steel_dark", -0.13, 0.025, 0.19, 0.034, 0.02, 0.024);
    b.mat("rust").bx([-0.0235, -0.012, -0.152], [0.0235, 0.022, -0.108], 0.003);
    b.mat("steel_dark").cyl(vec3(0.02, 0.055, -0.03), vec3(0.045, 0.055, -0.03), 0.005, 0.006, 8);
    b.mat("plastic_black").cube(vec3(0.0205, 0.055, -0.09), vec3(0.001, 0.008, 0.035), 0.0005);
    b.mat("iron_raw");
    for s in [1.0f32, -1.0] {
        b.cable(&[vec3(s * 0.016, 0.06, 0.11), vec3(s * 0.016, 0.055, 0.3), vec3(s * 0.013, 0.05, 0.315)], 0.0045, 7);
    }
    b.cable(&[vec3(-0.013, 0.05, 0.312), vec3(-0.012, -0.05, 0.325), vec3(0.012, -0.05, 0.325), vec3(0.013, 0.05, 0.312)], 0.0055, 7);
    tape(b, "canvas_grey", 0.048, -0.275, -0.3, 0.02, 4);
    screws(b, &[(-0.1, 0.045), (-0.04, 0.045), (0.2, 0.045)], 0.02);
    iron_sights(b, 0.07, 0.06, -0.345);
}

fn sniper(b: &mut B) {
    hold(b, "bolt_action_rifle_7_62", &["!bulle"], 8000, ry(90.0), [0.5, 0.36, 0.73], 1.18);
    // Suppressor, bipod and cheek rest set it apart from the plain rifle.
    let y = 0.062;
    tube_z(b, "gunmetal", y, -0.84, -1.05, 0.021, 0.021, 20);
    tube_z(b, "plastic_black", y, -1.05, -1.053, 0.008, 0.008, 12);
    b.mat("gunmetal");
    for i in 0..4 {
        b.torus(vec3(0.0, y, -0.87 - 0.05 * i as f32), Vec3::Z, 0.021, 0.0016, 20, 5);
    }
    b.cube(vec3(0.0, 0.015, -0.6), vec3(0.018, 0.012, 0.02), 0.004);
    for s in [1.0f32, -1.0] {
        b.mat("steel_dark").cable(&[vec3(s * 0.012, 0.01, -0.6), vec3(s * 0.05, -0.1, -0.605), vec3(s * 0.085, -0.19, -0.61)], 0.006, 8);
        b.mat("rubber").sphere(vec3(s * 0.085, -0.195, -0.61), vec3(0.012, 0.008, 0.012), 8);
    }
    b.mat("canvas_olive").at(t(0.0, 0.012, 0.2), |b| {
        b.wrap(vec3(0.0, 0.0, -0.05), vec3(0.0, -0.008, 0.06), 0.036, 0.009, 7);
    });
}

fn rifle_auto(b: &mut B) {
    let body = "gunmetal";
    profile(b, body, &[(-0.09, 0.02), (0.0, 0.015), (0.05, 0.012), (0.12, 0.012), (0.13, 0.03), (0.17, 0.035), (0.17, 0.088), (-0.09, 0.088), (-0.1, 0.06)], 0.034, 0.005);
    profile(b, "plastic_olive", &[(0.17, 0.034), (0.4, 0.04), (0.41, 0.06), (0.4, 0.086), (0.17, 0.09)], 0.04, 0.009);
    vents(b, -0.2, 0.034, 6, 0.064, 0.008, 0.0202);
    barrel(b, body, 0.066, -0.4, -0.6, 0.0085);
    b.mat("steel_dark").pipe(vec3(0.0, 0.066, -0.585), vec3(0.0, 0.066, -0.635), 0.0125, 0.004, 14);
    for i in 0..3 {
        b.mat("plastic_black").cube(vec3(0.0, 0.066, -0.598 - 0.011 * i as f32), vec3(0.0131, 0.0025, 0.0032), 0.0005);
    }
    b.mat(body).cyl(vec3(0.0, 0.085, -0.4), vec3(0.0, 0.085, -0.5), 0.005, 0.005, 8);
    b.cube(vec3(0.0, 0.075, -0.5), vec3(0.008, 0.017, 0.012), 0.003);
    pistol_grip(b, "plastic_olive", 0.03, 0.105);
    trigger(b, 0.014);
    magazine(b, "steel_dark", -0.1, 0.02, 0.18, 0.056, 0.035, 0.023);
    // Stock
    tube_z(b, body, 0.066, 0.08, 0.25, 0.014, 0.014, 14);
    profile(b, "plastic_olive", &[(-0.32, -0.055), (-0.305, -0.06), (-0.2, 0.03), (-0.13, 0.05), (-0.13, 0.082), (-0.3, 0.09), (-0.32, 0.085)], 0.034, 0.008);
    b.mat("rubber").bx([-0.016, -0.056, 0.3175], [0.016, 0.086, 0.33], 0.004);
    rail(b, 0.08, -0.4, 0.088);
    red_dot(b, 0.098, -0.05);
    b.mat("plastic_black").cube(vec3(0.0172, 0.062, -0.05), vec3(0.001, 0.009, 0.032), 0.0005);
    b.mat("steel_dark").cyl(vec3(-0.017, 0.06, 0.06), vec3(-0.03, 0.06, 0.06), 0.004, 0.005, 8);
    screws(b, &[(-0.07, 0.035), (0.09, 0.025), (0.15, 0.075), (0.02, 0.025)], 0.017);
    // Foregrip
    b.mat("plastic_olive").cyl(vec3(0.0, 0.04, -0.33), vec3(0.0, -0.045, -0.325), 0.015, 0.013, 12);
}

fn shotgun(b: &mut B) {
    profile(b, "wood_handle", &[(-0.34, -0.075), (-0.33, -0.09), (-0.12, -0.035), (-0.05, -0.012), (0.01, 0.01), (0.01, 0.06), (-0.04, 0.05), (-0.1, 0.03), (-0.33, 0.035), (-0.345, 0.03)], 0.038, 0.01);
    profile(b, "steel_dark", &[(-0.005, 0.005), (0.02, 0.0), (0.19, 0.0), (0.2, 0.01), (0.2, 0.066), (0.03, 0.07), (-0.005, 0.055)], 0.034, 0.005);
    barrel(b, "gunmetal", 0.052, -0.2, -0.66, 0.0125);
    tube_z(b, "gunmetal", 0.022, -0.2, -0.56, 0.0125, 0.0125, 14);
    tube_z(b, "steel_dark", 0.022, -0.56, -0.575, 0.014, 0.012, 14);
    b.mat("steel_dark").cube(vec3(0.0, 0.037, -0.54), vec3(0.015, 0.03, 0.007), 0.003);
    b.mat("wood_handle").vary().at(t(0.0, 0.02, -0.31) * rx(-90.0), |b| {
        b.lathe(&[(0.014, -0.075), (0.022, -0.072), (0.0235, -0.05), (0.0235, 0.05), (0.022, 0.072), (0.014, 0.075)], 14, TAU);
        b.mat("wood_dark");
        for i in 0..9 {
            b.torus(vec3(0.0, -0.05 + 0.0125 * i as f32, 0.0), Vec3::Y, 0.0232, 0.0014, 16, 4);
        }
    });
    b.mat("plastic_black").cube(vec3(0.0172, 0.045, -0.1), vec3(0.001, 0.011, 0.035), 0.0005);
    trigger(b, 0.004);
    b.mat("rubber").bx([-0.018, -0.082, 0.336], [0.018, 0.033, 0.35], 0.004);
    // Shells on the stock
    b.mat("leather").bx([-0.0215, -0.03, 0.14], [0.0215, 0.012, 0.25], 0.004);
    for i in 0..5 {
        let z = 0.15 + 0.022 * i as f32;
        b.mat("plastic_red").cyl(vec3(0.0245, -0.03, z), vec3(0.0245, 0.018, z), 0.0085, 0.0085, 10);
        b.mat("brass").cyl(vec3(0.0245, -0.042, z), vec3(0.0245, -0.028, z), 0.0092, 0.0088, 10);
    }
    tape(b, "canvas_grey", 0.0, 0.05, 0.02, 0.028, 5);
    screws(b, &[(0.02, 0.025), (0.17, 0.02)], 0.017);
    b.mat("brass").sphere(vec3(0.0, 0.067, -0.65), Vec3::splat(0.003), 8);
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
    b.mat("steel_dark").cube(vec3(-0.055, 0.12, -0.12), vec3(0.004, 0.04, 0.004), 0.001);
    b.mat("gunmetal").pipe(vec3(-0.055, 0.15, -0.02), vec3(-0.055, 0.15, -0.16), 0.016, 0.003, 16);
    b.mat("lens").cyl(vec3(-0.055, 0.15, -0.15), vec3(-0.055, 0.15, -0.152), 0.013, 0.013, 14);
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
    // Capacitor bank
    for i in 0..3 {
        let z = 0.09 - 0.042 * i as f32;
        for s in [1.0f32, -1.0] {
            b.mat("plastic_blue").cyl(vec3(s * 0.019, 0.085, z), vec3(s * 0.019, 0.135, z), 0.016, 0.016, 14);
            b.mat("steel").cyl(vec3(s * 0.019, 0.134, z), vec3(s * 0.019, 0.138, z), 0.0145, 0.014, 14);
        }
    }
    for (i, m) in ["plastic_red", "plastic_yellow", "plastic_black"].iter().enumerate() {
        let x = -0.012 + 0.012 * i as f32;
        b.mat(m).cable(&[vec3(x, 0.138, 0.0), vec3(x * 2.0, 0.15, -0.06), vec3(x * 1.6, 0.1, -0.13), vec3(x, 0.078, -0.19 - 0.08 * i as f32)], 0.0028, 6);
    }
    b.mat("screen").at(t(-0.0245, 0.05, 0.06) * ry(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.022, 0.0, 0.0), vec3(0.0, 0.017, 0.0), screen(6));
    });
    profile(b, "wood_handle", &[(-0.34, -0.06), (-0.3, -0.065), (-0.13, 0.015), (-0.13, 0.065), (-0.34, 0.075)], 0.032, 0.008);
    screws(b, &[(-0.11, 0.025), (0.14, 0.025), (0.14, 0.072), (-0.11, 0.072)], 0.024);
    b.mat("glow_cyan").cyl(vec3(0.0, 0.052, -0.615), vec3(0.0, 0.052, -0.622), 0.006, 0.006, 10);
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
    b.mat("gunmetal").at(t(0.0, 0.142, -0.05) * rx(-90.0), |b| {
        b.lathe(&[(0.0, -0.09), (0.019, -0.09), (0.021, -0.085), (0.021, -0.05), (0.014, -0.035), (0.014, 0.05), (0.024, 0.075), (0.024, 0.12), (0.021, 0.12), (0.021, 0.112), (0.0, 0.112)], 20, TAU);
    });
    b.mat("lens").cyl(vec3(0.0, 0.142, -0.164), vec3(0.0, 0.142, -0.167), 0.0205, 0.0205, 18);
    b.mat("gunmetal");
    for z in [-0.02f32, -0.08] {
        b.cube(vec3(0.0, 0.12, z), vec3(0.008, 0.013, 0.008), 0.002);
    }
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
    screws(b, &[(-0.09, 0.06), (0.05, 0.055)], 0.031);
}

fn tesla(b: &mut B) {
    profile(b, "wood_handle", &[(-0.3, -0.055), (-0.28, -0.065), (-0.1, 0.0), (0.12, 0.004), (0.12, 0.04), (-0.12, 0.045), (-0.3, 0.05)], 0.044, 0.011);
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
    b.mat("composite_dark").bx([-0.022, 0.133, -0.09], [0.022, 0.175, 0.04], 0.006);
    b.mat("screen").at(t(0.0, 0.155, 0.0405), |b| {
        b.decal(Vec3::ZERO, vec3(0.017, 0.0, 0.0), vec3(0.0, 0.015, 0.0), screen(3));
    });
    b.mat("lens").cyl(vec3(0.0, 0.154, -0.088), vec3(0.0, 0.154, -0.093), 0.015, 0.015, 18);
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
        b.at(t(0.0, 0.0, tip + 0.012), |b| flint(b, 0.055, 0.0135, 0.0045, 0.0, "rock_dark"));
        b.mat("rope").wrap(vec3(0.0, 0.0, tip + 0.03), vec3(0.0, 0.0, tip + 0.004), r * 1.15, 0.0012, 8);
        b.wrap(vec3(0.0, 0.0, tail - 0.02), vec3(0.0, 0.0, tail - 0.03), r * 1.1, 0.001, 5);
    }
    b.mat(if bolt { "plastic_red" } else { "linen" });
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
