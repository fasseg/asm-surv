//! What is left of the old world: walls, vehicles, street furniture, buildings to enter.
//! Fronts face +z.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use super::buildings::{self, layer, shell_floors};
use super::nature::{crag, mound};
use super::shell::{Fill, Hole, Wall, patch, rods, window};
use super::structures::hazard_strip;
use super::town;
use super::vehicles::{self, Kind};
use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, spline, t};
use crate::texgen::{label, screen};

pub fn build(b: &mut B, name: &str) -> bool {
    town::dress(b, name, shapes)
}

pub(super) fn shapes(b: &mut B, name: &str) -> bool {
    match name {
        "ruin_wall" => ruin_wall(b),
        "ruin_wall_broken" => {
            let solid = |p: Vec2| (1.75 - 0.42 * (p.x + 0.25).abs().powf(1.3) + 0.38 * patch(vec2(p.x, 0.0), 0.6, 14) - p.y).min(1.97 - p.x.abs()) * 0.8;
            let breaks = Wall { len: 4.0, h: 2.1, thick: 0.3, out: "plaster_moss", inn: "paint_peel_warm", loss: [0.5, 0.45], step: 0.13, seed: 17, solid: &solid, ..Wall::default() }.build(b);
            let top: Vec<_> = breaks.into_iter().filter(|(_, n)| n.y > 0.5).collect();
            rods(b, &top, 0.0, 0.25, -Vec3::Y);
            broken_bricks(b, &top);
            debris(b, 30, 1.9, 0.5, 0.15);
            bricks(b, 34, 1.9, 0.6, 0.14);
            b.at(t(0.0, 0.0, 0.16), |b| ivy(b, 1.1, 1.1, 0.5, 34));
        }
        "ruin_pillar" => {
            b.mat("concrete_dark");
            b.bx([-0.3, 0.0, -0.3], [0.3, 0.32, 0.3], 0.03);
            let rings: Vec<Vec<Vec3>> = [(0.3f32, 0.25f32), (1.2, 0.25), (2.1, 0.245), (2.2, 0.19), (2.34, 0.2), (2.5, 0.24), (3.1, 0.25)]
                .iter()
                .map(|&(y, r)| ring8(b, y, r, if r < 0.23 { 0.03 } else { 0.004 }))
                .collect();
            b.mat("concrete").loft(&rings, true, true, 25.0);
            for (x, z) in [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, 1.0), (-1.0, -1.0)] {
                let (p, l) = (0.2, b.rng.range(0.25, 0.48));
                b.mat("rust").tube(&[vec3(x * p, 2.05, z * p), vec3(x * p, 3.1, z * p), vec3(x * (p + 0.03), 3.1 + l, z * (p + 0.05))], 0.011, 6);
            }
            for i in 0..5 {
                b.cube(vec3(0.0, 2.08 + 0.1 * i as f32, 0.0), vec3(0.205, 0.006, 0.205), 0.0);
            }
            debris(b, 8, 0.32, 0.32, 0.08);
        }
        "ruin_floor" => {
            // Slab of a house with its tiles, cracked and lifted
            let edge = |p: Vec2| 2.97 - p.x.abs().max(p.y.abs()) + 0.22 * patch(p, 0.9, 21).min(0.3) - 0.1;
            layer(b, "concrete_old", 0.27, true, vec2(-3.0, -3.0), vec2(3.0, 3.0), 0.27, 0.25, &edge);
            let tiled = |p: Vec2| (edge(p) - 0.2).min(0.3 + patch(p, 1.3, 24));
            layer(b, "tiles", 0.292, true, vec2(-3.0, -3.0), vec2(3.0, 3.0), 0.022, 0.2, &tiled);
            let grown = |p: Vec2| patch(p, 0.8, 27) - 0.5;
            layer(b, "moss", 0.297, true, vec2(-2.7, -2.7), vec2(2.7, 2.7), 0.02, 0.25, &grown);
            for i in 0..16 {
                let a = i as f32 / 16.0 * TAU + 0.2;
                let d = vec3(a.cos(), 0.0, a.sin());
                let p = d / d.x.abs().max(d.z.abs()) * 2.75 + Vec3::Y * 0.14;
                let bend = b.rng.range(-0.08, 0.16);
                b.mat("rust").tube(&[p, p + d * 0.24, p + d * 0.42 + Vec3::Y * bend], 0.01, 5);
            }
            debris_at(b, 26, 0.28, 2.6, 2.6, 0.1);
            b.at(t(0.0, 0.28, 0.0), |b| bricks(b, 26, 2.6, 2.6, 0.02));
        }
        "rubble_pile" if made("rubble") => {
            b.mat("rubble");
            mound(b, 1.66, 1.46, 0.42, 0.14, 21);
            // One made heap in three sizes, sunk into the gravel
            for (x, y, z, r, turn, lean) in [(0.0f32, 0.42f32, -0.1f32, 1.3f32, 0.0f32, 0.0f32), (-0.82, 0.24, 0.6, 0.78, 130.0, 5.0), (0.88, 0.24, 0.45, 0.8, 235.0, 4.0)] {
                b.at(t(x, y, z) * rx(lean) * ry(turn), |b| {
                    b.scan_fit("rubble", &[], 4600, ry(0.0), Vec3::ZERO, vec3(r, r * 0.36, r * 0.94));
                });
            }
            for _ in 0..44 {
                let (a, f) = (b.rng.range(0.0, TAU), b.rng.range(0.55, 1.0));
                let p = vec3(a.cos() * 1.5 * f, 0.4 * (1.0 - f * f) + 0.02, a.sin() * 1.3 * f);
                let h = vec3(b.rng.range(0.04, 0.13), b.rng.range(0.03, 0.07), b.rng.range(0.04, 0.1));
                let m = Affine3A::from_translation(p) * ry(b.rng.range(0.0, 180.0)) * rx(b.rng.range(-30.0, 30.0));
                let kind = b.rng.below(2);
                b.mat(["concrete_old", "concrete_dark"][kind]).vary();
                b.at(m, |b| crag(b, Vec3::ZERO, h, 0.28));
            }
            bricks(b, 60, 1.6, 1.4, 0.34);
            for i in 0..7 {
                let a = i as f32 * 2.4;
                let p = vec3(a.cos() * 0.8, 0.3, a.sin() * 0.7);
                let d = vec3(a.cos() * 0.5, b.rng.range(0.3, 0.8), a.sin() * 0.5);
                b.mat("rust").tube(&spline(&[p, p + d * 0.5, p + d * 0.75 + vec3(0.1, 0.02, 0.0)], 4), 0.011, 5);
            }
        }
        "rubble_pile" => {
            b.mat("rubble");
            mound(b, 1.66, 1.46, 0.66, 0.22, 21);
            for _ in 0..52 {
                let (a, f) = (b.rng.range(0.0, TAU), b.rng.f().sqrt());
                let y = 0.72 * (1.0 - f * f).powf(0.85);
                let p = vec3(a.cos() * 1.5 * f, y, a.sin() * 1.3 * f);
                let h = vec3(b.rng.range(0.1, 0.42), b.rng.range(0.05, 0.11), b.rng.range(0.1, 0.3)) * (1.1 - 0.4 * f);
                let m = Affine3A::from_translation(p) * ry(b.rng.range(0.0, 180.0)) * rx(b.rng.range(-35.0, 35.0)) * rz(b.rng.range(-30.0, 30.0));
                let kind = b.rng.below(3);
                b.mat(["concrete_old", "concrete_dark", "brick_old"][kind]).vary();
                b.at(m, |b| crag(b, Vec3::ZERO, h, 0.28));
            }
            bricks(b, 90, 1.6, 1.4, 0.66);
            for i in 0..9 {
                let a = i as f32 * 2.4;
                let p = vec3(a.cos() * 0.8, 0.35, a.sin() * 0.7);
                let d = vec3(a.cos() * 0.5, b.rng.range(0.3, 0.8), a.sin() * 0.5);
                b.mat("rust").tube(&spline(&[p, p + d * 0.5, p + d * 0.75 + vec3(0.1, 0.02, 0.0)], 4), 0.011, 5);
            }
            b.mat("wood").rough_plank(vec3(0.5, 0.62, 0.45), vec3(0.75, 0.02, 0.07), 14.0).rough_plank(vec3(-0.6, 0.55, -0.5), vec3(0.6, 0.02, 0.06), 20.0);
        }
        "concrete_barrier" => {
            b.scan_fit("concrete_road_barrier", &[], 1200, ry(0.0), vec3(0.0, 0.45, 0.0), vec3(1.0, 0.45, 0.25));
        }
        "shipping_container" if made("shipping_container") => {
            wreck(b, "shipping_container", 14000, -90.0, vec3(-1.22, 0.0, -3.05), vec3(1.22, 2.6, 3.05));
            for s in [-1.0f32, 1.0] {
                text(b, t(s * 1.146, 1.95, 1.6 * s) * ry(90.0 * s), 0.8, 0.2, "atlas");
                text(b, t(s * 1.146, 1.55, 2.2 * s) * ry(90.0 * s), 0.3, 0.12, "number");
            }
        }
        "shipping_container" => container(b),
        "car_wreck" if made("car_wreck") => wreck(b, "car_wreck", 22000, -90.0, vec3(-0.97, -0.01, -2.27), vec3(0.97, 1.47, 2.27)),
        "car_wreck" => vehicles::car(b, Kind::Saloon, "paint_car_blue"),
        "deco_car_estate" if made("deco_car_estate") => wreck(b, "deco_car_estate", 22000, 177.5, vec3(-0.97, -0.01, -2.27), vec3(0.97, 1.47, 2.27)),
        "deco_car_estate" => vehicles::car(b, Kind::Estate, "paint_cream"),
        "deco_car_burnt" if made("deco_car_burnt") => wreck(b, "deco_car_burnt", 22000, 90.0, vec3(-0.97, -0.01, -2.27), vec3(0.97, 1.47, 2.27)),
        "deco_car_burnt" => vehicles::car(b, Kind::Burnt, "rust"),
        "deco_car_red" if made("deco_car_red") => wreck(b, "deco_car_red", 22000, -90.0, vec3(-0.97, -0.01, -2.27), vec3(0.97, 1.47, 2.27)),
        "deco_car_red" => vehicles::car(b, Kind::Saloon, "paint_car_red"),
        // The steps of its doorway stand out by 15 cm
        "bus_wreck" if made("bus_wreck") => wreck(b, "bus_wreck", 24000, 180.0, vec3(-1.42, -0.03, -5.05), vec3(1.42, 2.83, 5.03)),
        "bus_wreck" => bus(b),
        "truck_wreck" if made("truck_wreck") => wreck(b, "truck_wreck", 24000, -90.0, vec3(-1.25, -0.02, -3.51), vec3(1.25, 2.7, 3.51)),
        "truck_wreck" => truck(b),
        "helicopter_wreck" if made("helicopter_wreck") => helicopter_made(b),
        "helicopter_wreck" => helicopter(b),
        "fuel_pump" if made("fuel_pump") => {
            b.scan_fit("fuel_pump", &[], 8000, ry(0.0), vec3(0.0, 0.85, 0.0), vec3(0.45, 0.85, 0.28));
            // The made sign is not readable
            for a in [0.0f32, 180.0] {
                text(b, ry(a) * t(0.0, 1.605, 0.054), 0.215, 0.067, "fuel");
            }
        }
        "fuel_pump" => fuel_pump(b),
        "street_lamp" => street_lamp(b),
        "billboard" => billboard(b),
        "pipe_large" => pipe_large(b),
        "storage_tank" => storage_tank(b),
        "scrap_heap" if made("scrap_heap") => {
            // Dirt and rust fill the gaps between the pieces
            b.mat("rust_dark");
            mound(b, 0.86, 0.8, 0.4, 0.12, 31);
            b.scan_fit("scrap_heap", &[], 14000, ry(0.0), vec3(0.0, 0.4, -0.05), vec3(1.08, 0.48, 1.05));
        }
        "scrap_heap" => scrap_heap(b),
        "antenna_dish" if made("antenna_dish") => {
            b.scan_fit("antenna_dish", &[], 12000, ry(0.0), vec3(0.0, 1.525, 0.325), vec3(1.5, 1.625, 1.175));
        }
        "antenna_dish" => antenna_dish(b),
        "turbine_blade" => turbine_blade(b),
        "sign_post" => sign_post(b),
        "sea_buoy" => {
            b.scan("ocean_buoy", &[], 5000, Affine3A::IDENTITY);
        }
        "house_ruin" => buildings::house(b),
        "shop_ruin" => buildings::shop(b),
        "bunker_shell" => bunker(b),
        "factory_hall" => buildings::factory(b),
        "hospital_block" => buildings::hospital(b),
        "climate_station_hall" => station(b),
        "apartment_block" => buildings::apartments(b),
        "radio_tower" => radio_tower(b),
        "overpass" => overpass(b),
        _ => return false,
    }
    true
}

/// A made vehicle turned with its nose to -z and stretched from corner to corner.
fn wreck(b: &mut B, id: &str, tris: usize, turn: f32, lo: Vec3, hi: Vec3) {
    b.scan_fit(id, &[], tris, ry(turn), (lo + hi) * 0.5, (hi - lo) * 0.5);
}

fn helicopter_made(b: &mut B) {
    wreck(b, "helicopter_wreck", 24000, 225.0, vec3(-1.5, -0.2, -4.37), vec3(1.5, 2.85, 4.97));
    // The made hub is bare: one blade hangs over the nose, one over the tail, two are stumps
    for (a, droop, l) in [(18.0f32, 0.4f32, 4.0f32), (112.0, 0.5, 1.3), (199.0, 0.3, 4.2), (288.0, 0.6, 1.2)] {
        b.at(t(0.0, 2.63, -0.35) * ry(a), |b| {
            let tip = |f: f32| vec3(0.0, -droop * f * f * 2.2, -l * f);
            b.mat("rust_dark").cyl(vec3(0.0, 0.0, -0.1), tip(0.12), 0.045, 0.035, 8);
            let rings: Vec<Vec<Vec3>> = (0..=8)
                .rev()
                .map(|k| {
                    let c = tip(0.1 + 0.9 * k as f32 / 8.0);
                    [(-0.12f32, 0.0f32), (-0.04, -0.014), (0.13, 0.0), (-0.04, 0.02)].iter().map(|&(x, y)| c + vec3(x, y, 0.0)).collect()
                })
                .collect();
            b.mat("composite_dark").loft(&rings, true, true, 50.0);
        });
    }
}

// --- parts ---------------------------------------------------------------------------------

fn ring8(b: &mut B, y: f32, r: f32, rough: f32) -> Vec<Vec3> {
    let c = r * 0.86;
    [(r, c), (c, r), (-c, r), (-r, c), (-r, -c), (-c, -r), (c, -r), (r, -c)]
        .iter()
        .rev()
        .map(|&(x, z)| vec3(x + b.rng.range(-rough, rough), y + b.rng.range(-rough, rough), z + b.rng.range(-rough, rough)))
        .collect()
}

fn debris(b: &mut B, n: usize, x: f32, z: f32, size: f32) {
    debris_at(b, n, 0.0, x, z, size);
}

pub(super) fn debris_at(b: &mut B, n: usize, y: f32, x: f32, z: f32, size: f32) {
    for i in 0..n {
        let s = size * b.rng.range(0.25, 1.0);
        let p = vec3(b.rng.range(-x, x), y + s * 0.3, b.rng.range(-z, z));
        b.mat(["concrete", "brick_old", "concrete_dark"][i % 3]).vary();
        crag(b, p, vec3(s, s * 0.6, s * 0.8), 0.25);
    }
}

fn bricks(b: &mut B, n: usize, x: f32, z: f32, h: f32) {
    b.mat("brick");
    for _ in 0..n {
        let (a, f) = (b.rng.range(0.0, TAU), b.rng.f().sqrt());
        let y = h * (1.0 - f * f) + 0.04;
        let m = t(a.cos() * x * f, y, a.sin() * z * f) * ry(b.rng.range(0.0, 180.0)) * rx(b.rng.range(-30.0, 30.0));
        b.vary().at(m, |b| {
            b.cube(Vec3::ZERO, vec3(0.105, 0.032, 0.05), 0.005);
        });
    }
}

pub(super) fn text(b: &mut B, m: Affine3A, w: f32, h: f32, name: &str) {
    b.at(m, |b| {
        b.mat("label").decal(Vec3::ZERO, vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), label(name));
    });
}

/// Ivy on a wall that faces local +z.
pub(super) fn ivy(b: &mut B, x: f32, h: f32, spread: f32, n: usize) {
    for i in 0..n {
        let y = h * (i as f32 / n as f32).powf(0.8);
        let w = spread * (1.1 - y / h);
        let p = vec3(x + b.rng.range(-w, w), y, 0.03 + b.rng.range(0.0, 0.05));
        let a = b.rng.range(-1.0, 1.0);
        let up = vec3(a.sin(), a.cos(), b.rng.range(0.05, 0.4)).normalize();
        let side = up.cross(Vec3::Z).normalize_or(Vec3::X) * -1.0;
        let s = b.rng.range(0.16, 0.3);
        let q = b.rng.below(4);
        let (u, v) = (0.5 * (q % 2) as f32, 0.5 * (q / 2) as f32);
        b.mat(if i % 3 == 0 { "leaves" } else { "leaves_dry" });
        let n = vec3(0.0, 0.35, 1.0).normalize();
        let e = p + up * s * 2.0;
        b.card([p + side * s, p - side * s, e - side * s, e + side * s], [vec2(u, v + 0.5), vec2(u + 0.5, v + 0.5), vec2(u + 0.5, v), vec2(u, v)], Some(n));
    }
}

/// Runs `f` for the four walls of a `w` by `d` room: outside is local +z. 0 is the front.
pub(super) fn sides(b: &mut B, w: f32, d: f32, mut f: impl FnMut(&mut B, usize, f32)) {
    for (i, (len, off)) in [(w, d), (d, w), (w, d), (d, w)].into_iter().enumerate() {
        b.at(ry(90.0 * i as f32) * t(0.0, 0.0, off * 0.5), |b| f(b, i, len));
    }
}

/// Frame around a door gap that is open to the ground, standing on z = 0.
pub(super) fn door_frame(b: &mut B, half: f32, h: f32, thick: f32, mat: &str) {
    let (w, z) = (0.07, thick * 0.5 + 0.03);
    b.mat(mat);
    b.bx([-half - w, 0.0, -z], [-half + 0.01, h, z], 0.012).bx([half - 0.01, 0.0, -z], [half + w, h, z], 0.012);
    b.bx([-half - w, h - 0.01, -z], [half + w, h + 0.1, z], 0.012);
}

pub(super) fn floor_litter(b: &mut B, w: f32, d: f32, n: usize) {
    for i in 0..n {
        let p = vec3(b.rng.range(-w, w) * 0.47, 0.004 + 0.0004 * i as f32, b.rng.range(-d, d) * 0.47);
        let a = b.rng.range(0.0, 360.0);
        b.at(Affine3A::from_translation(p) * ry(a) * rx(-90.0), |b| {
            b.mat("label").decal(Vec3::ZERO, vec3(0.1, 0.0, 0.0), vec3(0.0, 0.14, 0.0), label("paper"));
        });
    }
    for i in 0..n {
        // Along the walls, out of the way
        let side = b.rng.below(4);
        let (u, s) = (b.rng.range(-0.46, 0.46), b.rng.range(0.03, 0.09));
        let p = match side {
            0 => vec3(u * w, 0.0, -d * 0.5 + 0.25),
            1 => vec3(-w * 0.5 + 0.25, 0.0, u * d),
            2 => vec3(w * 0.5 - 0.25, 0.0, u * d),
            _ => vec3(w * 0.5 - 0.4, 0.0, u * d),
        };
        b.mat(["concrete", "plaster", "brick_old"][i % 3]).vary();
        crag(b, p + Vec3::Y * s * 0.3, vec3(s, s * 0.6, s), 0.25);
    }
}

pub(super) fn beam_i(b: &mut B, a: Vec3, c: Vec3, h: f32) {
    let d = c - a;
    let turn = if d.x.abs() > d.z.abs().max(d.y.abs()) { ry(90.0) } else { Affine3A::from_quat(Quat::from_rotation_arc(Vec3::Z, d.normalize_or(Vec3::Z))) };
    let l = d.length() * 0.5;
    b.at(Affine3A::from_translation((a + c) * 0.5) * turn, |b| {
        b.cube(Vec3::ZERO, vec3(h * 0.05, h * 0.5, l), 0.0);
        for s in [-1.0f32, 1.0] {
            b.cube(Vec3::Y * s * h * 0.46, vec3(h * 0.32, h * 0.05, l), 0.0);
        }
    });
}

// --- walls ---------------------------------------------------------------------------------

fn ruin_wall(b: &mut B) {
    // A corner of a room: window, lintel, torn wallpaper inside
    let o = Hole { x: 0.05, w: 1.35, y0: 0.95, y1: 2.25 };
    let solid = |p: Vec2| (3.05 - 0.25 * (p.x + 1.0).abs().min(0.8) + 0.45 * patch(vec2(p.x, 0.0), 0.8, 4) - p.y).min(1.97 + 0.12 * patch(vec2(p.y, 3.0), 0.5, 6) - p.x.abs()) * 0.8;
    let breaks = Wall { len: 4.0, h: 3.3, thick: 0.3, holes: &[o], out: "plaster_moss", inn: "paint_peel_warm", loss: [0.42, 0.35], step: 0.14, seed: 7, solid: &solid, ..Wall::default() }.build(b);
    b.mat("concrete_old").bx([-0.85, 2.25, -0.155], [0.95, 2.4, 0.155], 0.01);
    window(b, o, 0.3, "wood_white", Fill::Glass);
    let top: Vec<_> = breaks.into_iter().filter(|(p, n)| p.y > 2.4 && n.y > 0.5).collect();
    rods(b, &top, 0.0, 0.3, -Vec3::Y);
    broken_bricks(b, &top);
    b.mat("rust").cable(&[vec3(1.75, 0.0, 0.17), vec3(1.75, 1.4, 0.18), vec3(1.74, 2.3, 0.17), vec3(1.6, 2.8, 0.2)], 0.022, 7);
    b.at(t(0.0, 0.0, 0.15), |b| ivy(b, -1.4, 2.0, 0.5, 50));
    debris(b, 26, 1.9, 0.42, 0.13);
    bricks(b, 22, 1.8, 0.5, 0.1);
}

/// Single bricks that stand out of a broken top.
fn broken_bricks(b: &mut B, top: &[(Vec2, Vec2)]) {
    for &(p, _) in top {
        if b.rng.f() < 0.45 {
            let (a, z) = (b.rng.range(-8.0, 8.0), b.rng.range(-0.06, 0.06));
            b.mat("brick").vary().at(t(p.x, p.y + 0.01, z) * rz(a) * ry(a), |b| {
                b.cube(Vec3::ZERO, vec3(0.105, 0.034, 0.052), 0.006);
            });
        }
    }
}

// --- vehicles ------------------------------------------------------------------------------

/// Body skin from stations of (z, half width, bottom, top). The front is -z.
fn hull(b: &mut B, stations: &[(f32, f32, f32, f32)], round: f32) {
    let rings: Vec<Vec<Vec3>> = stations
        .iter()
        .map(|&(z, w, lo, hi)| {
            let r = round.min((hi - lo) * 0.3);
            let mid = lo + (hi - lo) * 0.55;
            let half = [(0.0, lo), (w - r * 0.4, lo), (w, lo + r * 0.4), (w + 0.012, mid), (w - 0.012, hi - r), (w - r * 0.35, hi - r * 0.28), (w - r, hi), (0.0, hi + 0.012)];
            half.iter().map(|p| (p.0, p.1)).chain(half[1..7].iter().rev().map(|p| (-p.0, p.1))).map(|(x, y)| vec3(x, y, z)).collect()
        })
        .collect();
    b.loft(&rings, true, true, 32.0);
}

/// Adds wheel arches to a list of stations: raises the bottom edge around each axle.
fn arches(list: &[(f32, f32, f32, f32)], axles: &[(f32, f32)], centre: f32) -> Vec<(f32, f32, f32, f32)> {
    let at = |z: f32| {
        let i = list.windows(2).position(|w| z <= w[1].0).unwrap_or(list.len() - 2);
        let (p, q) = (list[i], list[i + 1]);
        let f = ((z - p.0) / (q.0 - p.0)).clamp(0.0, 1.0);
        (z, p.1 + (q.1 - p.1) * f, p.2 + (q.2 - p.2) * f, p.3 + (q.3 - p.3) * f)
    };
    let mut zs: Vec<f32> = list.iter().map(|s| s.0).filter(|z| axles.iter().all(|a| (z - a.0).abs() > a.1)).collect();
    for &(z, r) in axles {
        zs.extend((0..=8).map(|i| z - r * (i as f32 / 8.0 * PI).cos()));
        zs.extend([z - r - 0.002, z + r + 0.002]);
    }
    zs.sort_by(f32::total_cmp);
    zs.into_iter()
        .map(|z| {
            let mut s = at(z);
            for &(c, r) in axles {
                if (z - c).abs() <= r {
                    s.2 = s.2.max(centre + (r * r - (z - c).powi(2)).max(0.0).sqrt());
                }
            }
            s
        })
        .collect()
}

/// Wheel with its axis along x; flat ones sink.
pub(super) fn wheel(b: &mut B, c: Vec3, r: f32, w: f32, tyre: bool) {
    b.at(Affine3A::from_translation(c) * rz(-90.0), |b| {
        if tyre {
            b.mat("rubber").lathe(&[(r * 0.6, -w * 0.42), (r * 0.72, -w * 0.5), (r * 0.93, -w * 0.48), (r, -w * 0.34), (r, w * 0.34), (r * 0.93, w * 0.48), (r * 0.72, w * 0.5), (r * 0.6, w * 0.42)], 28, TAU);
            for i in 0..28 {
                let a = i as f32 / 28.0 * TAU;
                let s = if i % 2 == 0 { 1.0 } else { -1.0 };
                b.at(ry(a.to_degrees()), |b| {
                    b.cube(vec3(r * 0.995, s * w * 0.17, 0.0), vec3(0.012, w * 0.17, r * 0.07), 0.0);
                });
            }
        }
        b.mat("rust").lathe(&[(0.0, -w * 0.1), (r * 0.16, -w * 0.12), (r * 0.2, -w * 0.02), (r * 0.45, -w * 0.06), (r * 0.52, -w * 0.4), (r * 0.62, -w * 0.44)], 24, TAU);
        b.lathe(&[(r * 0.62, w * 0.44), (r * 0.52, w * 0.4), (r * 0.46, w * 0.1), (r * 0.16, w * 0.2), (0.0, w * 0.2)], 24, TAU);
        b.lathe(&[(r * 0.62, -w * 0.44), (r * 0.6, 0.0), (r * 0.62, w * 0.44)], 24, TAU);
        for i in 0..5 {
            let d = vec3((i as f32 / 5.0 * TAU).cos(), 0.0, (i as f32 / 5.0 * TAU).sin());
            for s in [-1.0f32, 1.0] {
                b.mat("rust_dark").bolt(d * r * 0.28 + Vec3::Y * s * w * if s > 0.0 { 0.16 } else { 0.05 }, Vec3::Y * s, r * 0.04);
            }
        }
    });
}

pub(super) fn seat(b: &mut B, p: Vec3, w: f32, mat: &str) {
    b.at(Affine3A::from_translation(p), |b| {
        b.mat(mat).bx([-w, 0.0, -0.24], [w, 0.14, 0.24], 0.04);
        b.at(t(0.0, 0.08, 0.24) * rx(12.0), |b| {
            b.bx([-w, 0.0, -0.06], [w, 0.62, 0.06], 0.04);
        });
    });
}

pub(super) fn debris_glass(b: &mut B, c: Vec3, r: f32, n: usize) {
    b.mat("glass");
    for _ in 0..n {
        let p = c + vec3(b.rng.range(-r, r), 0.006, b.rng.range(-r, r));
        let s = b.rng.range(0.015, 0.05);
        let a = b.rng.range(0.0, 120.0);
        b.at(Affine3A::from_translation(p) * ry(a) * rx(-90.0), |b| {
            b.extrude(&[vec2(0.0, 0.0), vec2(s, s * 0.2), vec2(s * 0.4, s)], 0.004, 0.0);
        });
    }
}

fn bus(b: &mut B) {
    let (w, l) = (1.2f32, 5.0f32);
    let low: Vec<(f32, f32, f32, f32)> = [(-l + 0.05, w - 0.12), (-l + 0.14, w), (-1.0, w), (2.0, w), (l - 0.12, w), (l - 0.03, w - 0.08)].iter().map(|&(z, w)| (z, w, 0.32, 1.25)).collect();
    b.mat("paint_bus");
    hull(b, &arches(&low, &[(-3.2, 0.58), (2.9, 0.58)], 0.48), 0.05);
    let top: Vec<(f32, f32, f32, f32)> = [(-l + 0.12, w - 0.16), (-l + 0.35, w - 0.02), (l - 0.35, w - 0.02), (l - 0.1, w - 0.14)].iter().map(|&(z, w)| (z, w, 2.28, 2.74)).collect();
    b.vary();
    hull(b, &top, 0.25);
    // Pillars and windows
    for s in [-1.0f32, 1.0] {
        for i in 0..=8 {
            let z = -l + 0.24 + 1.19 * i as f32;
            b.mat("paint_bus").cube(vec3(s * (w - 0.04), 1.77, z), vec3(0.035, 0.53, if i == 0 || i == 8 { 0.08 } else { 0.045 }), 0.008);
            if i < 8 && !(s > 0.0 && i == 0) {
                b.at(t(s * (w - 0.05), 0.0, z + 0.595) * ry(90.0), |b| {
                    let kind = b.rng.below(4);
                    let o = Hole { x: 0.0, w: 1.08, y0: 1.26, y1: 2.28 };
                    if kind == 0 {
                        b.mat("glass").cube(vec3(0.0, 1.77, 0.0), vec3(0.54, 0.5, 0.004), 0.0);
                    } else if kind < 3 {
                        let mut p = vec![vec2(-0.54, 1.26), vec2(0.54, 1.26)];
                        for k in 0..6 {
                            p.push(vec2(0.54 - 1.08 * k as f32 / 5.0, 1.3 + b.rng.range(0.0, 0.55)));
                        }
                        b.mat("glass").extrude(&p, 0.006, 0.0);
                    } else {
                        b.mat("rust_light").cube(vec3(o.x, 1.75, 0.02), vec3(0.55, 0.49, 0.006), 0.002);
                    }
                });
            }
        }
        b.mat("paint_black").cube(vec3(s * (w + 0.008), 1.0, 0.3), vec3(0.006, 0.05, l - 0.6), 0.0).cube(vec3(s * (w + 0.008), 0.62, 0.0), vec3(0.008, 0.02, 2.2), 0.0);
        b.mat("steel_dark").cube(vec3(s * 0.85, 0.72, -l + 0.02), vec3(0.14, 0.1, 0.03), 0.02);
        b.mat("plastic_red").cube(vec3(s * 0.95, 0.85, l - 0.02), vec3(0.08, 0.14, 0.02), 0.01);
        b.mat(if s > 0.0 { "ceramic" } else { "rust_dark" }).cyl(vec3(s * 0.85, 0.72, -l + 0.02), vec3(s * 0.85, 0.72, -l - 0.02), 0.085, 0.08, 18);
        b.mat("steel_dark").cable(&[vec3(s * 1.1, 2.3, -l + 0.2), vec3(s * 1.3, 2.35, -l - 0.05), vec3(s * 1.33, 2.0, -l - 0.05)], 0.014, 6);
        b.cube(vec3(s * 1.33, 1.85, -l - 0.05), vec3(0.09, 0.17, 0.03), 0.015);
    }
    // Windscreen posts, folding door left open
    for x in [-1.05f32, 0.0, 1.05] {
        b.mat("paint_bus").cube(vec3(x, 1.77, -l + 0.13), vec3(0.04, 0.53, 0.04), 0.01);
    }
    b.mat("glass").cube(vec3(-0.52, 1.77, -l + 0.13), vec3(0.49, 0.5, 0.004), 0.0);
    for (z, a) in [(-4.55f32, 65.0f32), (-4.2, -65.0)] {
        b.at(t(1.17, 0.42, z) * ry(a), |b| {
            b.mat("paint_grey").bx([-0.17, 0.0, -0.015], [0.17, 0.75, 0.015], 0.004);
            b.mat("glass").bx([-0.15, 0.8, -0.004], [0.15, 1.75, 0.004], 0.0);
        });
    }
    b.mat("rust").cube(vec3(1.18, 1.0, -4.38), vec3(0.03, 0.02, 0.5), 0.0);
    b.mat("label").decal(vec3(0.0, 2.5, -l + 0.11), vec3(-0.6, 0.0, 0.0), vec3(0.0, 0.14, 0.0), label("sign"));
    b.mat("paint_bus").cube(vec3(0.0, 1.77, l - 0.1), vec3(1.05, 0.5, 0.03), 0.01);
    b.mat("glass").cube(vec3(0.0, 1.8, l - 0.06), vec3(0.45, 0.35, 0.01), 0.0);
    for i in 0..9 {
        b.mat("rust_dark").cube(vec3(0.0, 0.62 + 0.06 * i as f32, l - 0.03), vec3(0.55, 0.012, 0.02), 0.004);
    }
    // Inside
    b.mat("rust_dark").cube(vec3(0.0, 1.1, 0.0), vec3(1.12, 0.02, 4.8), 0.0);
    for i in 0..8 {
        for s in [-1.0f32, 1.0] {
            if b.rng.f() < 0.82 {
                seat(b, vec3(s * 0.7, 1.3, -3.4 + 0.98 * i as f32), 0.4, "leather");
            }
        }
    }
    b.mat("steel");
    for s in [-1.0f32, 1.0] {
        b.cyl(vec3(s * 0.35, 2.2, -4.2), vec3(s * 0.35, 2.2, 4.4), 0.014, 0.014, 6);
    }
    b.mat("plastic_black").torus(vec3(-0.65, 1.6, -4.4), vec3(0.0, 1.0, 0.45), 0.22, 0.015, 20, 6);
    for (z, x) in [(-3.2f32, 1.0f32), (2.9, 1.0)] {
        for s in [-1.0f32, 1.0] {
            let flat = z > 0.0 && s > 0.0;
            wheel(b, vec3(s * x, if flat { 0.4 } else { 0.47 }, z), if flat { 0.42 } else { 0.48 }, 0.28, true);
        }
    }
    b.mat("rust_dark").cube(vec3(0.0, 0.42, 0.0), vec3(0.8, 0.08, 4.6), 0.03);
    b.mat("plastic_grey").cube(vec3(0.0, 0.42, -l - 0.0), vec3(1.16, 0.11, 0.06), 0.03).cube(vec3(0.0, 0.42, l - 0.02), vec3(1.16, 0.11, 0.05), 0.03);
    b.mat("rust").cube(vec3(0.1, 2.78, 0.9), vec3(0.4, 0.05, 0.4), 0.03).cube(vec3(-0.1, 2.78, -2.2), vec3(0.35, 0.05, 0.35), 0.03);
    b.at(t(w + 0.01, 0.3, 1.0) * ry(90.0), |b| ivy(b, 0.0, 1.8, 0.8, 40));
}

fn truck(b: &mut B) {
    let front = -3.45f32;
    let cab = [(front, 1.0f32, 0.62f32, 1.75f32), (front + 0.08, 1.12, 0.55, 1.8), (-2.5, 1.15, 0.5, 1.8), (-1.55, 1.15, 0.5, 1.8), (-1.45, 1.1, 0.55, 1.78)];
    b.mat("paint_green");
    hull(b, &arches(&cab, &[(-2.75, 0.55)], 0.5), 0.08);
    b.vary();
    hull(b, &[(front + 0.35, 0.95, 2.36, 2.5), (front + 0.5, 1.06, 2.36, 2.58), (-1.6, 1.08, 2.36, 2.58), (-1.48, 1.02, 2.36, 2.52)], 0.1);
    b.cube(vec3(0.0, 2.08, -1.5), vec3(1.05, 0.32, 0.03), 0.01);
    for s in [-1.0f32, 1.0] {
        b.mat("paint_green");
        b.tube_r(&[vec3(s * 1.07, 1.76, front + 0.12), vec3(s * 1.0, 2.4, front + 0.46)], &[0.05, 0.045], 8);
        b.tube_r(&[vec3(s * 1.1, 1.76, -1.55), vec3(s * 1.04, 2.4, -1.55)], &[0.05, 0.05], 8);
        b.mat("rust_dark").cube(vec3(s * 1.165, 1.25, -2.1), vec3(0.004, 0.5, 0.008), 0.0).cube(vec3(s * 1.165, 1.25, -1.62), vec3(0.004, 0.5, 0.008), 0.0);
        b.mat("steel_dark").cube(vec3(s * 1.18, 1.45, -1.75), vec3(0.012, 0.018, 0.07), 0.005);
        b.mat("steel_dark").cube(vec3(s * 1.15, 0.45, -2.0), vec3(0.09, 0.03, 0.26), 0.01);
        b.mat(if s < 0.0 { "ceramic" } else { "rust_dark" }).cyl(vec3(s * 0.82, 0.95, front + 0.02), vec3(s * 0.82, 0.95, front - 0.03), 0.11, 0.1, 18);
        b.mat("plastic_yellow").cube(vec3(s * 0.98, 1.2, front + 0.02), vec3(0.05, 0.03, 0.02), 0.01);
        b.mat("steel_dark").cable(&[vec3(s * 1.08, 1.8, front + 0.2), vec3(s * 1.19, 1.85, front + 0.05), vec3(s * 1.19, 2.3, front + 0.05)], 0.013, 6);
        b.cube(vec3(s * 1.19, 2.08, front + 0.04), vec3(0.08, 0.16, 0.025), 0.012);
    }
    b.mat("rust_dark").cube(vec3(0.0, 1.05, front - 0.005), vec3(0.6, 0.28, 0.02), 0.01);
    for i in 0..8 {
        b.mat("steel_dark").cube(vec3(0.0, 0.82 + 0.066 * i as f32, front - 0.025), vec3(0.58, 0.012, 0.014), 0.004);
    }
    b.mat("rust").cube(vec3(0.0, 0.55, front + 0.0), vec3(1.12, 0.13, 0.06), 0.03);
    b.mat("glass").at(t(0.45, 2.08, front + 0.29) * rx(28.0), |b| {
        b.cube(Vec3::ZERO, vec3(0.5, 0.33, 0.004), 0.0);
    });
    for s in [-1.0f32, 1.0] {
        seat(b, vec3(s * 0.5, 1.45, -2.15), 0.3, "leather_dark");
    }
    b.mat("plastic_black").torus(vec3(-0.5, 1.95, -2.8), vec3(0.0, 1.0, 0.6), 0.21, 0.015, 20, 6).cube(vec3(0.0, 1.82, -3.05), vec3(1.0, 0.08, 0.16), 0.04);
    // Chassis
    b.mat("rust_dark");
    for s in [-1.0f32, 1.0] {
        beam_i(b, vec3(s * 0.42, 0.72, -3.2), vec3(s * 0.42, 0.72, 3.45), 0.22);
    }
    for z in [-1.0f32, 0.2, 1.3, 2.6, 3.4] {
        b.cube(vec3(0.0, 0.72, z), vec3(0.42, 0.06, 0.05), 0.0);
    }
    b.cyl(vec3(-0.95, 0.5, 2.1), vec3(0.95, 0.5, 2.1), 0.07, 0.07, 10).cyl(vec3(-0.95, 0.5, -2.75), vec3(0.95, 0.5, -2.75), 0.06, 0.06, 10).sphere(vec3(0.0, 0.5, 2.1), Vec3::splat(0.18), 14);
    b.mat("paint_grey").cyl(vec3(0.85, 0.66, -0.9), vec3(0.85, 0.66, 0.2), 0.26, 0.26, 20);
    b.mat("steel_dark").cyl(vec3(1.0, 0.7, -1.32), vec3(1.0, 2.7, -1.32), 0.055, 0.055, 12);
    // Bed with stakes and a torn canvas
    b.mat("planks_floor").bx([-1.15, 0.86, -1.25], [1.15, 0.95, 3.5], 0.01);
    b.mat("rust").bx([-1.18, 0.84, -1.27], [1.18, 0.96, -1.2], 0.01).bx([-1.18, 0.84, 3.44], [1.18, 0.96, 3.5], 0.01);
    for s in [-1.0f32, 1.0] {
        b.mat("rust").cube(vec3(s * 1.16, 0.9, 1.12), vec3(0.03, 0.06, 2.38), 0.008);
        for i in 0..5 {
            let z = -1.1 + 1.12 * i as f32;
            b.mat("rust_dark").cube(vec3(s * 1.14, 1.28, z), vec3(0.03, 0.38, 0.035), 0.006);
        }
        for k in 0..3 {
            b.mat(["wood", "wood_dark"][k % 2]).rough_plank(vec3(s * 1.1, 1.06 + 0.22 * k as f32, 1.12 - 0.2 * (k as f32) * s), vec3(0.014, 0.085, 2.3 - 0.28 * k as f32), 0.4);
        }
    }
    b.mat("wood").rough_plank(vec3(0.0, 1.2, -1.16), vec3(1.1, 0.24, 0.02), 0.2);
    for i in 0..4 {
        let z = -1.05 + 1.12 * i as f32;
        let bow: Vec<Vec3> = (0..=10).map(|k| {
            let a = PI * k as f32 / 10.0;
            vec3(a.cos() * 1.12, 1.6 + a.sin().max(0.0).powf(0.6) * 0.95, z)
        }).collect();
        b.mat("rust").tube(&bow, 0.016, 6);
    }
    for flip in [false, true] {
        b.mat("canvas_olive").sheet(18, 14, vec2(2.4, 3.6), |u, v| {
            let u = if flip { 1.0 - u } else { u };
            let a = 0.35 + (PI - 0.35) * u;
            let torn = 0.1 * (u * 23.0).sin() + 0.12 * (u * 9.0).sin();
            let z = -1.2 + v * (1.75 + torn);
            let sag = 0.05 * (v * 1.75 / 1.12 * TAU).cos() - 0.03;
            vec3(a.cos() * (1.14 + sag * 0.3), 1.6 + a.sin().max(0.0).powf(0.6) * (0.97 + sag), z) + if flip { Vec3::ZERO } else { vec3(0.0, 0.004, 0.0) }
        });
    }
    for (z, x) in [(-2.75f32, 0.95f32), (2.1, 0.98), (2.1, 0.68)] {
        for s in [-1.0f32, 1.0] {
            wheel(b, vec3(s * x, 0.48, z), 0.49, 0.25, !(s > 0.0 && x == 0.98));
        }
    }
    b.mat("rubber").cube(vec3(0.85, 0.5, 2.75), vec3(0.28, 0.25, 0.01), 0.0).cube(vec3(-0.85, 0.5, 2.75), vec3(0.28, 0.25, 0.01), 0.0);
    b.mat("label").decal(vec3(-0.6, 0.9, 3.505), vec3(0.22, 0.0, 0.0), vec3(0.0, 0.05, 0.0), label("number"));
}

fn helicopter(b: &mut B) {
    // Lies on its belly, nose at -z, tail boom broken and bent
    b.mat("paint_olive");
    let ring = |z: f32, w: f32, lo: f32, hi: f32| -> Vec<Vec3> {
        let (c, h) = ((lo + hi) * 0.5, (hi - lo) * 0.5);
        (0..18)
            .map(|i| {
                let a = i as f32 / 18.0 * TAU - PI / 2.0;
                let k = |v: f32| v.signum() * v.abs().powf(0.7);
                vec3(k(a.cos()) * w, c + k(a.sin()) * h, z)
            })
            .collect()
    };
    b.loft(&[ring(-3.5, 0.62, 0.35, 0.95), ring(-3.2, 0.82, 0.2, 1.08), ring(-2.6, 0.98, 0.1, 1.16)], true, false, 40.0);
    b.loft(&[ring(-2.62, 0.98, 0.1, 1.16), ring(-1.7, 1.06, 0.06, 1.18), ring(-0.7, 1.06, 0.06, 1.2)], true, true, 40.0);
    b.loft(&[ring(-0.72, 1.05, 0.06, 2.02), ring(0.2, 1.05, 0.06, 2.06), ring(1.0, 0.98, 0.14, 2.04), ring(1.7, 0.72, 0.42, 1.95), ring(2.2, 0.42, 0.85, 1.78), ring(2.7, 0.3, 1.05, 1.68)], true, true, 40.0);
    // Nose glass with frame
    b.mat("glass").loft(&[ring(-3.62, 0.3, 0.62, 0.9), ring(-3.4, 0.6, 0.55, 1.12), ring(-2.9, 0.82, 0.7, 1.52), ring(-2.2, 0.92, 0.9, 1.88)], true, false, 60.0);
    b.mat("paint_olive");
    for s in [-1.0f32, 1.0] {
        b.tube(&spline(&[vec3(s * 0.62, 1.0, -3.35), vec3(s * 0.84, 1.35, -2.85), vec3(s * 0.86, 1.82, -2.15)], 5), 0.035, 7);
        b.tube(&[vec3(s * 0.98, 1.1, -1.55), vec3(s * 0.88, 1.92, -1.5)], 0.045, 8);
        b.tube(&spline(&[vec3(s * 0.05, 1.02, -3.55), vec3(s * 0.06, 1.55, -2.85), vec3(s * 0.05, 1.9, -2.15)], 5), 0.022, 6);
    }
    b.loft(&[ring(-2.3, 0.8, 1.82, 1.94), ring(-1.9, 0.95, 1.84, 2.02), ring(-0.6, 1.0, 1.84, 2.06)], true, true, 40.0);
    // Engine housing and mast
    b.vary().loft(&[ring(-1.3, 0.42, 1.98, 2.16), ring(-0.9, 0.55, 1.98, 2.36), ring(0.4, 0.6, 1.9, 2.4), ring(1.2, 0.45, 1.8, 2.22), ring(1.6, 0.25, 1.8, 2.05)], true, true, 40.0);
    for s in [-1.0f32, 1.0] {
        b.mat("rust_dark").pipe(vec3(s * 0.42, 2.12, 0.9), vec3(s * 0.62, 2.18, 1.45), 0.13, 0.015, 16);
        b.mat("grate").cube(vec3(s * 0.56, 2.15, -0.5), vec3(0.02, 0.12, 0.3), 0.01);
    }
    b.mat("steel_dark").cyl(vec3(0.0, 2.3, -0.2), vec3(0.03, 2.52, -0.2), 0.07, 0.06, 14).sphere(vec3(0.03, 2.52, -0.2), vec3(0.18, 0.08, 0.18), 14);
    for (a, droop, l) in [(20.0f32, 0.35f32, 4.0f32), (110.0, 0.75, 1.35), (200.0, 0.3, 4.2), (290.0, 0.7, 1.35)] {
        b.at(t(0.03, 2.52, -0.2) * ry(a), |b| {
            let tip = |f: f32| vec3(0.0, -droop * f * f * 2.2, -l * f);
            b.mat("steel_dark").cyl(Vec3::ZERO, tip(0.1), 0.04, 0.035, 8);
            let rings: Vec<Vec<Vec3>> = (0..=8).map(|k| {
                let c = tip(0.1 + 0.9 * k as f32 / 8.0);
                [(-0.12f32, 0.0f32), (-0.04, -0.014), (0.13, 0.0), (-0.04, 0.02)].iter().map(|&(x, y)| c + vec3(x, y, 0.0)).collect()
            }).collect();
            b.mat("composite_dark").loft(&rings.into_iter().rev().collect::<Vec<_>>(), true, true, 50.0);
        });
    }
    // Tail, kinked
    b.at(t(0.0, 1.36, 2.65) * ry(9.0) * rx(14.0), |b| {
        b.mat("paint_olive").tube_r(&[Vec3::ZERO, vec3(0.0, 0.0, 0.9), vec3(0.0, 0.0, 1.75)], &[0.3, 0.2, 0.14], 14);
        b.at(t(0.0, 0.0, 1.55) * ry(90.0), |b| {
            b.extrude(&[vec2(-0.32, -0.15), vec2(0.12, -0.1), vec2(-0.28, 1.15), vec2(-0.62, 1.15)].map(|p| vec2(-p.x, p.y)).into_iter().rev().collect::<Vec<_>>(), 0.07, 0.02);
        });
        b.cube(vec3(0.0, 0.0, 1.0), vec3(0.6, 0.02, 0.16), 0.01);
        b.mat("steel_dark").cyl(vec3(0.0, 0.75, 1.85), vec3(0.16, 0.75, 1.85), 0.03, 0.03, 8);
        for a in [15.0f32, 195.0] {
            b.at(t(0.15, 0.75, 1.85) * rx(a), |b| {
                b.mat("composite_dark").cube(vec3(0.0, 0.36, 0.0), vec3(0.012, 0.36, 0.06), 0.006);
            });
        }
    });
    b.mat("rust_dark");
    for i in 0..6 {
        let a = i as f32 / 6.0 * TAU;
        b.cable(&[vec3(a.cos() * 0.2, 1.36 + a.sin() * 0.22, 2.6), vec3(a.cos() * 0.3, 1.36 + a.sin() * 0.3, 2.8), vec3(a.cos() * 0.22, 1.2 + a.sin() * 0.2, 2.95)], 0.012, 5);
    }
    // Cargo door opening with seats, skids
    for s in [-1.0f32, 1.0] {
        b.mat("leather_dark").cube(vec3(s * 1.04, 1.1, 0.0), vec3(0.03, 0.6, 0.5), 0.02);
        b.mat("glass").cube(vec3(s * 1.075, 1.45, 0.0), vec3(0.008, 0.2, 0.3), 0.004);
        b.mat("steel_dark").cable(&[vec3(s * 1.2, 0.18, -2.9), vec3(s * 1.22, 0.06, -2.5), vec3(s * 1.22, 0.06, 0.6), vec3(s * 1.22, 0.07, 1.1)], 0.04, 8);
        for z in [-2.0f32, 0.2] {
            b.tube(&[vec3(s * 1.22, 0.06, z), vec3(s * 1.0, 0.35, z), vec3(s * 0.7, 0.4, z)], 0.03, 7);
        }
        b.at(t(s * 1.0, 1.2, 1.35) * ry(s * 90.0 - s * 14.0), |b| {
            b.mat("label").decal(vec3(0.0, 0.0, 0.03), vec3(0.32, 0.0, 0.0), vec3(0.0, 0.16, 0.0), label("number"));
        });
        seat(b, vec3(s * 0.42, 1.12, -1.9), 0.24, "canvas_olive");
    }
    b.mat("plastic_black").cube(vec3(0.0, 1.3, -2.65), vec3(0.6, 0.16, 0.14), 0.05);
    b.mat("screen").decal(vec3(0.0, 1.34, -2.505), vec3(0.14, 0.0, 0.0), vec3(0.0, 0.08, 0.0), screen(5));
    debris_glass(b, vec3(0.2, 0.0, -3.8), 0.6, 16);
}

fn container(b: &mut B) {
    let (w, h, l) = (1.22f32, 2.6f32, 3.05f32);
    b.mat("container");
    for x in [-1.0f32, 1.0] {
        for z in [-1.0f32, 1.0] {
            b.cube(vec3(x * (w - 0.06), h * 0.5, z * (l - 0.06)), vec3(0.06, h * 0.5, 0.06), 0.008);
            for y in [0.07, h - 0.07] {
                b.mat("rust_dark").cube(vec3(x * (w - 0.075), y, z * (l - 0.075)), vec3(0.085, 0.075, 0.085), 0.01);
                b.mat("container");
            }
        }
        for y in [0.08, h - 0.06] {
            b.cube(vec3(x * (w - 0.05), y, 0.0), vec3(0.05, 0.06, l - 0.1), 0.006);
        }
        b.at(t(x * (w - 0.045), h * 0.5, 0.0) * ry(90.0 * x), |b| {
            b.corrugated(l * 2.0 - 0.2, h - 0.2, 0.28, 0.022);
        });
        text(b, t(x * (w - 0.018), 1.95, 1.6 * x) * ry(90.0 * x), 0.8, 0.2, "atlas");
        text(b, t(x * (w - 0.018), 1.55, 2.2 * x) * ry(90.0 * x), 0.3, 0.12, "number");
    }
    for z in [-1.0f32, 1.0] {
        for y in [0.08, h - 0.06] {
            b.mat("container").cube(vec3(0.0, y, z * (l - 0.05)), vec3(w - 0.1, 0.06, 0.05), 0.006);
        }
    }
    b.at(t(0.0, h * 0.5, -l + 0.05), |b| {
        b.corrugated(w * 2.0 - 0.2, h - 0.2, 0.28, 0.022);
    });
    b.at(t(0.0, h - 0.03, 0.0) * rx(-90.0), |b| {
        b.corrugated(w * 2.0 - 0.1, l * 2.0 - 0.1, 0.3, 0.012);
    });
    b.mat("planks_floor").bx([-w + 0.05, 0.1, -l + 0.05], [w - 0.05, 0.16, l - 0.05], 0.0);
    // Doors with lock rods
    for s in [-1.0f32, 1.0] {
        b.mat("container").vary().cube(vec3(s * 0.565, h * 0.5, l - 0.05), vec3(0.55, h * 0.5 - 0.13, 0.025), 0.008);
        for y in [0.55f32, 1.3, 2.05] {
            b.cube(vec3(s * 0.565, y, l - 0.02), vec3(0.5, 0.05, 0.012), 0.008);
        }
        for x in [0.25f32, 0.85] {
            b.mat("steel_dark").cyl(vec3(s * x, 0.12, l - 0.002), vec3(s * x, h - 0.12, l - 0.002), 0.017, 0.017, 8);
            for y in [0.2f32, 0.9, 1.7, 2.4] {
                b.cube(vec3(s * x, y, l - 0.01), vec3(0.04, 0.03, 0.022), 0.006);
            }
            b.cube(vec3(s * (x - 0.1), 1.15, l + 0.012), vec3(0.12, 0.016, 0.008), 0.003);
        }
        for y in [0.35f32, 0.95, 1.65, 2.25] {
            b.mat("rust_dark").cyl(vec3(s * 1.12, y - 0.06, l - 0.02), vec3(s * 1.12, y + 0.06, l - 0.02), 0.022, 0.022, 8);
        }
    }
    b.mat("rubber").cube(vec3(0.0, h * 0.5, l - 0.03), vec3(0.012, h * 0.5 - 0.14, 0.01), 0.0);
    text(b, t(0.56, 1.78, l - 0.02), 0.26, 0.1, "number");
}

// --- street --------------------------------------------------------------------------------

fn fuel_pump(b: &mut B) {
    b.mat("concrete").bx([-0.4, 0.0, -0.28], [0.4, 0.1, 0.28], 0.02);
    b.mat("paint_red").bx([-0.32, 0.1, -0.2], [0.32, 0.95, 0.2], 0.02);
    b.mat("paint_white").bx([-0.32, 0.95, -0.17], [0.32, 1.45, 0.17], 0.02).bx([-0.34, 1.45, -0.2], [0.34, 1.7, 0.2], 0.03);
    b.mat("glass").bx([-0.25, 1.05, 0.165], [0.25, 1.37, 0.176], 0.004);
    b.mat("plastic_black");
    for (x, y) in [(-0.1f32, 1.28f32), (-0.1, 1.14)] {
        for i in 0..5 {
            b.cube(vec3(x + 0.05 * i as f32, y, 0.178), vec3(0.02, 0.035, 0.004), 0.002);
        }
    }
    text(b, t(0.0, 1.575, 0.202), 0.28, 0.1, "fuel");
    text(b, t(0.0, 1.575, -0.202) * ry(180.0), 0.28, 0.1, "fuel");
    b.mat("rust_dark").bx([-0.27, 0.2, 0.197], [0.27, 0.85, 0.206], 0.004);
    b.mat("steel_dark");
    for (x, y) in [(-0.23f32, 0.25f32), (0.23, 0.25), (-0.23, 0.8), (0.23, 0.8)] {
        b.bolt(vec3(x, y, 0.206), Vec3::Z, 0.014);
    }
    for s in [-1.0f32, 1.0] {
        b.mat("steel_dark").cube(vec3(s * 0.335, 1.05, 0.0), vec3(0.03, 0.13, 0.06), 0.01);
        b.mat(if s > 0.0 { "plastic_yellow" } else { "plastic_black" });
        b.at(t(s * 0.38, 1.08, 0.02) * rx(-20.0), |b| {
            b.cube(Vec3::ZERO, vec3(0.018, 0.1, 0.03), 0.01).cube(vec3(0.0, 0.1, 0.05), vec3(0.016, 0.022, 0.08), 0.01);
            b.mat("steel").cyl(vec3(0.0, 0.1, 0.12), vec3(0.0, 0.03, 0.26), 0.012, 0.011, 8);
        });
        b.mat("rubber").cable(&[vec3(s * 0.33, 1.4, -0.05), vec3(s * 0.43, 1.2, -0.12), vec3(s * 0.41, 0.35, -0.08), vec3(s * 0.4, 0.3, 0.06), vec3(s * 0.38, 0.98, 0.02)], 0.014, 7);
    }
}

fn street_lamp(b: &mut B) {
    b.mat("concrete").bx([-0.24, -0.1, -0.24], [0.24, 0.12, 0.24], 0.03);
    b.mat("paint_grey").lathe(&[(0.15, 0.12), (0.15, 0.16), (0.1, 0.17), (0.095, 1.2), (0.075, 1.24), (0.06, 3.4), (0.045, 5.6)], 14, TAU);
    for i in 0..4 {
        let a = i as f32 * PI / 2.0 + PI / 4.0;
        b.mat("rust").bolt(vec3(a.cos() * 0.125, 0.16, a.sin() * 0.125), Vec3::Y, 0.018);
    }
    b.mat("rust_dark").bx([-0.045, 0.55, 0.075], [0.045, 0.85, 0.1], 0.006);
    b.mat("paint_grey").tube_r(&spline(&[vec3(0.0, 5.5, 0.0), vec3(0.0, 5.85, 0.1), vec3(0.0, 5.96, 0.6), vec3(0.0, 5.93, 1.3)], 5), &(0..16).map(|i| 0.045 - 0.0006 * i as f32).collect::<Vec<_>>(), 10);
    b.at(t(0.0, 5.9, 1.55) * rx(3.0), |b| {
        b.mat("paint_grey").bx([-0.14, 0.0, -0.36], [0.14, 0.09, 0.32], 0.04);
        b.mat("glass").bx([-0.11, -0.035, -0.2], [0.11, 0.01, 0.28], 0.02);
    });
    b.mat("rubber").cable(&[vec3(0.02, 5.4, 0.05), vec3(0.12, 5.0, 0.12), vec3(0.09, 4.5, 0.05), vec3(0.16, 4.15, 0.1)], 0.008, 5);
    b.at(t(0.0, 2.2, 0.075) * rz(-4.0), |b| {
        b.mat("label").decal(vec3(0.0, 0.0, 0.01), vec3(0.24, 0.0, 0.0), vec3(0.0, 0.12, 0.0), label("sign2"));
        b.mat("steel_dark").cube(Vec3::ZERO, vec3(0.245, 0.125, 0.006), 0.002);
    });
}

fn billboard(b: &mut B) {
    b.mat("rust_dark");
    for x in [-1.9f32, 1.9] {
        b.at(t(x, 0.0, 0.0), |b| {
            b.cube(vec3(0.0, 2.85, -0.02), vec3(0.03, 2.9, 0.09), 0.004).cube(vec3(-0.07, 2.85, -0.02), vec3(0.012, 2.9, 0.1), 0.0).cube(vec3(0.07, 2.85, -0.02), vec3(0.012, 2.9, 0.1), 0.0);
        });
        b.mat("concrete").bx([x - 0.3, -0.2, -0.28], [x + 0.3, 0.25, 0.28], 0.03);
        b.mat("rust_dark");
    }
    for y in [2.75f32, 4.2, 5.7] {
        b.cube(vec3(0.0, y, 0.05), vec3(2.95, 0.045, 0.03), 0.004);
    }
    // Panels, one has fallen off, one hangs
    let r = label("billboard");
    let (cols, rows) = (4usize, 2usize);
    for i in 0..cols {
        for j in 0..rows {
            if (i, j) == (3, 0) {
                continue;
            }
            let (w, h) = (1.5f32, 1.65f32);
            let c = vec3(-2.25 + w * i as f32, 3.5 + h * j as f32, 0.12);
            let hang = if (i, j) == (0, 1) { rz(-7.0) } else { rz(b.rng.range(-0.4, 0.4)) };
            let cell = [r[0] + r[2] * i as f32 / 4.0, r[1] + r[3] * (1 - j) as f32 / 2.0, r[2] / 4.0, r[3] / 2.0];
            b.at(Affine3A::from_translation(c + vec3(w * 0.5, h * 0.5, 0.0)) * hang * t(-w * 0.5, -h * 0.5, 0.0), |b| {
                b.mat("sheet").vary().cube(vec3(0.0, 0.0, -0.012), vec3(w * 0.5 - 0.004, h * 0.5 - 0.004, 0.012), 0.002);
                b.mat("label").decal(vec3(0.0, 0.0, 0.0012), vec3(w * 0.5 - 0.008, 0.0, 0.0), vec3(0.0, h * 0.5 - 0.008, 0.0), cell);
            });
        }
    }
    b.mat("rust");
    for x in [-2.0f32, 0.0, 2.0] {
        b.tube(&[vec3(x, 2.72, 0.06), vec3(x, 2.6, 0.5), vec3(x, 2.68, 0.75)], 0.014, 6);
        b.at(t(x, 2.72, 0.8) * rx(-40.0), |b| {
            b.cube(Vec3::ZERO, vec3(0.13, 0.05, 0.07), 0.015);
        });
    }
    b.mat("tread").cube(vec3(0.0, 2.55, 0.3), vec3(2.9, 0.012, 0.22), 0.0);
    for i in 0..13 {
        b.mat("rust").cyl(vec3(1.72, 0.4 + 0.18 * i as f32, 0.1), vec3(2.08, 0.4 + 0.18 * i as f32, 0.1), 0.01, 0.01, 5);
    }
}

fn pipe_large(b: &mut B) {
    let r = 0.76;
    if made("pipe_large") {
        wreck(b, "pipe_large", 7000, 140.0, vec3(-0.8, 0.0, -3.0), vec3(0.8, 1.6, 3.0));
    } else {
        b.at(t(0.0, 0.8, 0.0) * rx(90.0), |b| {
            b.mat("concrete").lathe(&[(r - 0.09, 3.0), (r - 0.09, -3.0)], 40, TAU);
            b.lathe(&[(r - 0.09, -3.0), (r - 0.02, -3.0), (r, -2.98), (r, 2.4), (r + 0.04, 2.45), (r + 0.04, 2.98), (r + 0.02, 3.0), (r - 0.09, 3.0)], 40, TAU);
        });
    }
    // Wedges keep it from rolling, silt inside
    for (x, z) in [(-0.55f32, -2.0f32), (0.55, -2.0), (-0.55, 1.6), (0.55, 1.6)] {
        b.mat("wood_dark").at(t(x, 0.08, z) * rz(x.signum() * 28.0), |b| {
            b.cube(Vec3::ZERO, vec3(0.17, 0.09, 0.12), 0.01);
        });
    }
    b.mat("soil").sheet(8, 24, vec2(1.0, 6.0), |u, v| {
        let x = (u - 0.5) * 1.02;
        let base = 0.8 - (0.665f32.powi(2) - x * x).sqrt();
        vec3(x, base.max(0.27 + 0.05 * (v * 14.0).sin() + 0.03 * (u * 9.0).cos()), 2.95 - v * 5.9)
    });
    b.mat("rust");
    for i in 0..6 {
        let a = 1.0 + i as f32 * 0.35;
        let p = vec3(a.cos() * 0.72, 0.8 + a.sin() * 0.72, 2.98);
        b.tube(&[p - Vec3::Z * 0.1, p + vec3(0.0, 0.0, 0.1), p + vec3(0.02, 0.05, 0.17)], 0.009, 5);
    }
    b.at(t(0.0, 0.8, 0.0), |b| {
        b.mat("label").at(t(0.765, 0.0, 0.5) * ry(90.0), |b| {
            b.decal(Vec3::ZERO, vec3(0.4, 0.0, 0.0), vec3(0.0, 0.12, 0.0), label("number"));
        });
    });
}

fn storage_tank(b: &mut B) {
    let (r, h) = (2.42f32, 4.45f32);
    b.mat("concrete").lathe(&[(2.55, -0.1), (2.55, 0.12), (2.5, 0.15), (0.0, 0.15)], 48, TAU);
    if made("storage_tank") {
        wreck(b, "storage_tank", 9000, 0.0, vec3(-2.45, 0.1, -2.45), vec3(2.45, 4.99, 2.45));
    } else {
        b.mat("paint_white").lathe(&[(r, 0.15), (r, h), (r - 0.1, h + 0.06), (r * 0.5, h + 0.33), (0.0, h + 0.42)], 48, TAU);
        b.mat("rust");
        for y in [0.2f32, 1.6, 3.0, h] {
            b.lathe(&[(r, y - 0.04), (r + 0.035, y - 0.035), (r + 0.035, y + 0.035), (r, y + 0.04)], 48, TAU);
        }
        b.mat("rust_light");
        for i in 0..10 {
            let a = i as f32 * 2.4;
            let (w, y) = (b.rng.range(0.25, 0.6), 0.3 + b.rng.range(0.0, 3.0));
            b.at(ry(a.to_degrees()), |b| {
                b.sheet(6, 1, vec2(w * 2.4, 0.9), |u, v| {
                    let q = (u - 0.5) * w;
                    vec3((r + 0.006) * q.sin(), y + v * 0.9, (r + 0.006) * q.cos())
                });
            });
        }
    }
    // Spiral stair
    let steps = 24;
    let place = |i: f32, rad: f32| {
        let a = 0.2 + i / steps as f32 * 2.6;
        vec3(a.sin() * rad, 0.3 + i / steps as f32 * (h - 0.2), a.cos() * rad)
    };
    for i in 0..steps {
        let a = 0.2 + i as f32 / steps as f32 * 2.6;
        let p = place(i as f32, r + 0.27);
        b.mat("grate").at(Affine3A::from_translation(p) * ry(a.to_degrees()), |b| {
            b.cube(Vec3::ZERO, vec3(0.13, 0.015, 0.25), 0.003);
        });
        if i % 3 == 0 {
            b.mat("paint_yellow").cyl(place(i as f32, r + 0.5), place(i as f32, r + 0.5) + Vec3::Y * 0.95, 0.014, 0.014, 6);
        }
    }
    b.mat("paint_yellow");
    for k in [0.5f32, 0.95] {
        b.tube(&(0..=steps).map(|i| place(i as f32, r + 0.5) + Vec3::Y * k).collect::<Vec<_>>(), 0.016, 6);
    }
    let rail: Vec<Vec3> = (0..=36).map(|i| {
        let a = i as f32 / 36.0 * TAU;
        vec3(a.sin() * (r - 0.12), h + 0.5, a.cos() * (r - 0.12))
    }).collect();
    b.tube(&rail, 0.016, 6);
    // The made roof lies a little lower
    let post = if made("storage_tank") { 0.75 } else { 0.45 };
    for p in rail.iter().step_by(3) {
        b.cyl(*p - Vec3::Y * post, *p, 0.013, 0.013, 6);
    }
    // Outlet
    b.mat("paint_grey").cyl(vec3(-1.4, 0.55, 1.9), vec3(-1.4, 0.55, 2.62), 0.14, 0.14, 18);
    b.mat("rust").cyl(vec3(-1.4, 0.55, 2.62), vec3(-1.4, 0.55, 2.68), 0.22, 0.22, 18);
    b.mat("paint_red").torus(vec3(-1.4, 0.95, 2.45), Vec3::Y, 0.14, 0.014, 20, 6).cyl(vec3(-1.4, 0.65, 2.45), vec3(-1.4, 0.95, 2.45), 0.016, 0.016, 8);
    b.at(ry(-25.0) * t(0.0, 2.35, r + 0.012), |b| {
        // Bent to the tank
        let l = label("fuel");
        for i in 0..8 {
            let (f, g) = (i as f32 / 8.0, (i + 1) as f32 / 8.0);
            let at = |f: f32, y: f32| {
                let q = (f - 0.5) * 0.72;
                vec3((r + 0.01) * q.sin(), y, (r + 0.01) * q.cos() - r)
            };
            b.mat("label").card([at(f, -0.42), at(g, -0.42), at(g, 0.42), at(f, 0.42)], [vec2(l[0] + l[2] * f, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1]), vec2(l[0] + l[2] * f, l[1])], None);
        }
    });
}

fn scrap_heap(b: &mut B) {
    b.mat("rust_dark");
    mound(b, 1.0, 0.92, 0.55, 0.14, 31);
    for i in 0..46 {
        let (a, f) = (i as f32 * 2.4, (i as f32 / 46.0).sqrt());
        let y = 0.6 * (1.0 - f * f).powf(0.8) + 0.05;
        let turn = Affine3A::from_translation(vec3(a.cos() * 0.92 * f, y, a.sin() * 0.84 * f)) * ry(b.rng.range(0.0, 360.0)) * rx(b.rng.range(-50.0, 50.0)) * rz(b.rng.range(-40.0, 40.0));
        let m = ["rust", "rust_light", "sheet", "paint_blue", "paint_yellow", "rust", "steel_dark", "paint_white"][b.rng.below(8)];
        let kind = b.rng.below(8);
        let s = b.rng.range(0.7, 1.2);
        b.vary().at(turn, |b| {
            b.mat(m);
            match kind {
                0 => {
                    b.pipe(Vec3::X * -0.35 * s, Vec3::X * 0.35 * s, 0.04, 0.006, 12);
                }
                1 => super::weapons::gear(b, 0.16 * s, 0.05, 12),
                2 => {
                    b.cube(Vec3::ZERO, vec3(0.3, 0.004, 0.2) * s, 0.0).cube(vec3(0.3 * s, 0.04, 0.0), vec3(0.004, 0.04, 0.2 * s), 0.0);
                }
                3 => beam_i(b, Vec3::X * -0.4 * s, Vec3::X * 0.4 * s, 0.1),
                4 => {
                    b.torus(Vec3::ZERO, Vec3::Y, 0.17 * s, 0.018, 20, 6).cyl(Vec3::X * -0.17 * s, Vec3::X * 0.17 * s, 0.01, 0.01, 5);
                }
                5 => {
                    b.at(rx(90.0), |b| {
                        b.corrugated(0.6 * s, 0.4 * s, 0.09, 0.012);
                    });
                }
                6 => {
                    b.cube(Vec3::ZERO, vec3(0.16, 0.12, 0.11) * s, 0.02).cyl(vec3(0.0, 0.1, 0.0) * s, vec3(0.0, 0.2, 0.0) * s, 0.05, 0.05, 12);
                }
                _ => {
                    let c: Vec<Vec3> = (0..30).map(|i| {
                        let a = i as f32 / 10.0 * TAU;
                        vec3(a.cos() * 0.05, i as f32 * 0.009 - 0.13, a.sin() * 0.05) * s
                    }).collect();
                    b.tube(&c, 0.007, 5);
                }
            }
        });
    }
    b.scan("rusted_wheel_rim_01", &[], 700, t(0.45, 0.5, 0.42) * rx(-50.0) * ry(20.0));
    b.scan("old_tyre", &[], 700, t(-0.55, 0.42, 0.35) * rx(-65.0));
    b.mat("rubber").cable(&[vec3(-0.6, 0.35, -0.4), vec3(-0.2, 0.72, -0.2), vec3(0.2, 0.66, -0.35), vec3(0.6, 0.35, -0.5), vec3(0.8, 0.05, -0.3)], 0.013, 6);
}

fn antenna_dish(b: &mut B) {
    b.mat("concrete").bx([-0.7, -0.1, -0.7], [0.7, 0.15, 0.7], 0.03);
    b.mat("paint_white").lathe(&[(0.32, 0.15), (0.3, 0.22), (0.17, 0.26), (0.15, 1.2), (0.22, 1.24), (0.22, 1.4), (0.0, 1.42)], 24, TAU);
    for i in 0..3 {
        let a = i as f32 / 3.0 * TAU;
        b.cyl(vec3(a.cos() * 0.6, 0.15, a.sin() * 0.6), vec3(a.cos() * 0.12, 1.05, a.sin() * 0.12), 0.03, 0.03, 8);
    }
    b.mat("paint_grey").bx([-0.35, 0.3, -0.3], [-0.16, 0.75, 0.05], 0.012);
    b.at(t(0.0, 1.65, 0.1) * rx(-38.0), |b| {
        let bowl: Vec<(f32, f32)> = (0..=9).map(|i| {
            let r = 1.5 * i as f32 / 9.0;
            (r, r * r * 0.22)
        }).collect();
        // Axis along +z after the turn
        b.at(rx(90.0), |b| {
            let under: Vec<(f32, f32)> = bowl.iter().map(|&(r, y)| (r, y - 0.02)).collect();
            b.mat("paint_white").lathe(&under, 40, TAU);
            b.lathe(&bowl.iter().rev().copied().collect::<Vec<_>>(), 40, TAU);
            b.mat("rust").torus(Vec3::Y * (2.25 * 0.22 - 0.01), Vec3::Y, 1.5, 0.018, 40, 6);
        });
        b.mat("rust_dark");
        for i in 0..8 {
            let a = i as f32 / 8.0 * TAU;
            let d = vec3(a.cos(), a.sin(), 0.0);
            b.tube(&[d * 0.15 - Vec3::Z * 0.16, d * 0.75 + Vec3::Z * 0.07, d * 1.1 + Vec3::Z * 0.215, d * 1.4 + Vec3::Z * 0.375], 0.02, 5);
        }
        b.mat("steel_dark").cyl(vec3(0.0, 0.0, -0.32), vec3(0.0, 0.0, -0.02), 0.2, 0.16, 16);
        let feed = vec3(0.0, 0.0, 1.15);
        for i in 0..3 {
            let a = i as f32 / 3.0 * TAU + 0.5;
            b.mat("paint_grey").cyl(vec3(a.cos() * 1.2, a.sin() * 1.2, 0.32), feed, 0.015, 0.012, 6);
        }
        b.mat("composite_white").cyl(feed - Vec3::Z * 0.16, feed + Vec3::Z * 0.1, 0.08, 0.06, 14);
    });
    b.mat("rubber").cable(&[vec3(-0.25, 0.5, 0.05), vec3(-0.2, 0.1, 0.4), vec3(0.1, 0.17, 0.55), vec3(0.05, 0.9, 0.22), vec3(0.0, 1.3, 0.2)], 0.014, 6);
}

fn turbine_blade(b: &mut B) {
    let rings: Vec<Vec<Vec3>> = (0..=20)
        .map(|i| {
            let f = i as f32 / 20.0;
            let z = -3.98 + 7.96 * f;
            let chord = if f < 0.12 { 0.2 + f * 1.6 } else { 0.39 * (1.0 - (f - 0.12) / 0.88).powf(0.7) + 0.05 };
            let thick = if f < 0.12 { 0.2 } else { 0.2 * (1.0 - f).powf(0.8) * 0.75 + 0.015 };
            let twist = 0.45 * (1.0 - f).powi(2) + 0.05;
            (0..16)
                .map(|k| {
                    let a = k as f32 / 16.0 * TAU;
                    let (x, mut y) = (a.cos(), a.sin());
                    if f > 0.1 {
                        y *= 0.6 + 0.4 * x;
                    }
                    let (x, y) = (x * chord, y * thick);
                    vec3(x * twist.cos() - y * twist.sin(), 0.26 + x * twist.sin() + y * twist.cos() + 0.05 * (f * 3.0).sin(), z)
                })
                .collect()
        })
        .collect();
    b.mat("composite_white").loft(&rings, true, true, 40.0);
    b.mat("rust").at(t(0.0, 0.26, -4.0) * rx(90.0), |b| {
        b.lathe(&[(0.13, -0.02), (0.24, -0.02), (0.24, 0.05), (0.13, 0.05)], 24, TAU);
        for i in 0..12 {
            let a = i as f32 / 12.0 * TAU;
            b.bolt(vec3(a.cos() * 0.19, -0.02, a.sin() * 0.19), Vec3::NEG_Y, 0.02);
        }
    });
    b.mat("paint_red");
    let end = &rings[17..20];
    let c = |r: &Vec<Vec3>| r.iter().sum::<Vec3>() / r.len() as f32;
    let grown: Vec<Vec<Vec3>> = end.iter().map(|r| r.iter().map(|p| c(r) + (*p - c(r)) * 1.04).collect()).collect();
    b.loft(&grown, true, false, 40.0);
    b.mat("soil");
    b.at(t(0.05, 0.0, 1.4), |b| mound(b, 0.36, 0.9, 0.14, 0.05, 8));
}

fn sign_post(b: &mut B) {
    b.mat("steel").cyl(vec3(0.0, -0.3, 0.0), vec3(0.03, 2.2, 0.0), 0.032, 0.032, 10);
    b.mat("concrete");
    b.sphere(vec3(0.0, 0.0, 0.0), vec3(0.16, 0.07, 0.16), 12);
    for (y, a, n, w, h) in [(1.98f32, 2.0f32, "sign", 0.42f32, 0.21f32), (1.5, -3.0, "sign2", 0.4, 0.2)] {
        b.at(t(0.02, y, 0.04) * rz(a), |b| {
            b.mat("steel_dark").cube(vec3(0.0, 0.0, -0.004), vec3(w + 0.004, h + 0.004, 0.004), 0.002);
            b.mat("label").decal(vec3(0.0, 0.0, 0.001), vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), label(n));
            b.mat("rust").bolt(vec3(0.0, h * 0.6, 0.0), Vec3::Z, 0.013).bolt(vec3(0.0, -h * 0.6, 0.0), Vec3::Z, 0.013);
        });
    }
}

// --- buildings -----------------------------------------------------------------------------

pub(super) fn gap(half: f32) -> Hole {
    Hole { x: 0.0, w: half * 2.0, y0: 0.0, y1: 2.4 }
}

pub(super) trait At {
    fn lathe_at(&mut self, c: Vec3, p: &[(f32, f32)], seg: u32) -> &mut Self;
}
impl At for B {
    fn lathe_at(&mut self, c: Vec3, p: &[(f32, f32)], seg: u32) -> &mut Self {
        self.at(Affine3A::from_translation(c), |b| {
            b.lathe(p, seg, TAU);
        })
    }
}

pub(super) fn cage_lamp(b: &mut B, m: Affine3A, glow: &str) {
    b.at(m, |b| {
        b.mat("steel_dark").cyl(Vec3::ZERO, Vec3::Z * 0.04, 0.09, 0.08, 16);
        b.mat(glow).sphere(Vec3::Z * 0.08, vec3(0.05, 0.05, 0.07), 12);
        b.mat("rust_dark");
        for i in 0..4 {
            let a = i as f32 / 4.0 * PI;
            let d = vec3(a.cos(), a.sin(), 0.0) * 0.075;
            b.tube(&spline(&[-d + Vec3::Z * 0.03, -d + Vec3::Z * 0.12, Vec3::Z * 0.17, d + Vec3::Z * 0.12, d + Vec3::Z * 0.03], 2), 0.004, 4);
        }
    });
}

fn bunker(b: &mut B) {
    let (w, d, h) = (10.0f32, 10.0f32, 2.88f32);
    shell_floors(b, w, d, 3.0, "concrete_floor", "", 63);
    b.mat("concrete_dark").bx([-5.0, 2.88, -5.0], [5.0, 3.0, 5.0], 0.0);
    b.mat("concrete_moss").bx([-5.1, 3.0, -5.1], [5.1, 3.12, 5.1], 0.02);
    sides(b, w, d, |b, i, len| {
        let holes = if i == 0 { vec![gap(0.8)] } else { vec![] };
        Wall { len, h, holes: &holes, core: "concrete_moss", inn: "concrete", loss: [0.0, 0.12], step: 0.5, torn: 0.15, seed: 60 + i as u32, ..Wall::default() }.build(b);
        // Formwork joints and tie holes
        for y in [0.72f32, 1.44, 2.16] {
            for s in [-1.0f32, 1.0] {
                b.mat("concrete_dark").bx([s * 2.95 - 2.05, y - 0.008, 0.094], [s * 2.95 + 2.05, y + 0.008, 0.104], 0.0);
                for k in 0..4 {
                    b.at(t(s * (1.5 + 0.95 * k as f32), y - 0.36, 0.1) * rx(90.0), |b| {
                        b.lathe(&[(0.0, -0.012), (0.022, -0.012), (0.022, 0.003), (0.0, 0.003)], 8, TAU);
                    });
                }
            }
        }
        b.mat("concrete_old").bx([-len * 0.5 - 0.3, 2.72, -0.1], [len * 0.5 + 0.3, 3.24, 0.32], 0.06);
        // Buttresses
        for x in [-3.4f32, -1.9, 1.9, 3.4] {
            let p = [vec2(0.0, 0.0), vec2(0.36, 0.0), vec2(0.36, 0.5), vec2(0.0, 2.7)];
            b.mat("concrete_old").at(t(x, 0.0, 0.08) * ry(-90.0), |b| {
                b.extrude(&p, 0.35, 0.02);
            });
        }
        if i != 0 {
            // Pipes and cable trays along the walls inside
            b.mat("paint_grey").cyl(vec3(-len * 0.5 + 0.15, 2.45, -0.24), vec3(len * 0.5 - 0.15, 2.45, -0.24), 0.06, 0.06, 10);
            b.mat("rust").cyl(vec3(-len * 0.5 + 0.15, 2.28, -0.18), vec3(len * 0.5 - 0.15, 2.28, -0.18), 0.03, 0.03, 8);
            for k in 0..6 {
                b.mat("steel_dark").cube(vec3(-4.0 + 1.6 * k as f32, 2.4, -0.17), vec3(0.02, 0.18, 0.08), 0.004);
            }
            cage_lamp(b, t(0.0, 2.0, -0.1) * ry(180.0), if i == 2 { "glow_red" } else { "glow_orange" });
            text(b, t(-2.6, 1.6, -0.104) * ry(180.0), 0.4, 0.2, "danger");
        }
        hazard_strip(b, t(0.0, 0.1, -0.103) * ry(180.0), if i == 0 { 0.0 } else { len * 0.4 }, 0.06);
    });
    b.at(t(0.0, 0.0, 5.0), |b| {
        door_frame(b, 0.8, 2.4, 0.3, "paint_yellow");
        b.mat("concrete_dark").bx([-1.5, 2.5, 0.0], [1.5, 2.72, 0.75], 0.03);
        for s in [-1.0f32, 1.0] {
            b.mat("concrete").bx([s * 1.2 - 0.18, -0.4, 0.05], [s * 1.2 + 0.18, 2.5, 0.65], 0.03);
            hazard_strip(b, t(s * 1.2, 1.2, 0.655), 0.17, 0.05);
        }
        text(b, t(0.0, 2.61, 0.755), 0.36, 0.09, "number");
        // Blast door swung open against the inner wall
        b.at(t(0.85, 0.02, -0.16) * ry(8.0), |b| {
            b.mat("paint_grey").bx([0.0, 0.0, -0.09], [1.55, 2.3, 0.0], 0.03);
            b.mat("rust_dark").bx([0.12, 0.3, -0.12], [1.43, 0.42, -0.08], 0.01).bx([0.12, 1.85, -0.12], [1.43, 1.97, -0.08], 0.01);
            b.mat("steel").torus(vec3(0.78, 1.15, -0.2), Vec3::Z, 0.2, 0.02, 24, 8).cyl(vec3(0.78, 1.15, -0.2), vec3(0.78, 1.15, -0.08), 0.03, 0.04, 12);
            for k in 0..3 {
                let a = k as f32 / 3.0 * TAU;
                b.cyl(vec3(0.78, 1.15, -0.2), vec3(0.78 + a.cos() * 0.2, 1.15 + a.sin() * 0.2, -0.2), 0.012, 0.012, 6);
            }
            hazard_strip(b, t(0.78, 0.18, -0.091) * ry(180.0), 0.7, 0.06);
        });
    });
    // Sandbags on the roof edge, an aerial, a camera over the door
    for i in 0..15 {
        let (x, y) = if i < 8 { (-1.9 + 0.54 * i as f32, 3.32) } else { (-1.63 + 0.54 * (i - 8) as f32, 3.5) };
        let a = b.rng.range(-7.0, 7.0);
        b.mat("burlap").vary().at(t(x, y, 4.7) * ry(a), |b| {
            b.sphere(Vec3::ZERO, vec3(0.3, 0.105, 0.17), 10);
        });
    }
    b.mat("steel_dark").tube(&[vec3(-4.4, 3.1, -4.3), vec3(-4.4, 4.75, -4.3)], 0.02, 6).tube(&[vec3(-4.4, 4.5, -4.3), vec3(-3.9, 4.55, -4.3)], 0.01, 4).tube(&[vec3(-4.8, 4.3, -4.3), vec3(-4.0, 4.3, -4.3)], 0.01, 4);
    b.scan_in("power_box_01", &[], 1200, ry(180.0), vec3(3.9, 1.35, 4.76), vec3(0.35, 0.6, 0.16));
    for y in 0..2 {
        b.scan_fit("modular_industrial_pipes_01", &["_pipe02"], 260, ry(0.0), vec3(-4.72, 0.95 + 1.9 * y as f32 * 0.98, -4.72), vec3(0.11, 0.95, 0.11));
    }
    for i in 0..4 {
        b.mat("concrete_old").bx([-4.9, 2.62, -3.3 + 2.2 * i as f32], [4.9, 2.9, -3.0 + 2.2 * i as f32], 0.02);
    }
    // Vents on the roof, earth thrown against the sides
    for (x, z) in [(-3.0f32, -2.5f32), (3.2, 1.8)] {
        b.mat("paint_grey").cyl(vec3(x, 3.1, z), vec3(x, 3.5, z), 0.2, 0.2, 18);
        b.lathe_at(vec3(x, 3.46, z), &[(0.0, 0.0), (0.32, 0.0), (0.32, 0.05), (0.12, 0.16), (0.0, 0.17)], 18);
    }
    b.mat("grate").at(t(2.0, 0.012, -2.0), |b| {
        b.cube(Vec3::ZERO, vec3(0.6, 0.01, 0.6), 0.0);
    });
    b.mat("soil");
    for (x, z, s) in [(-5.2f32, -2.0f32, 3u32), (5.2, 1.0, 4), (1.0, -5.2, 6)] {
        b.at(t(x, -0.3, z), |b| mound(b, if z < -4.0 { 3.6 } else { 0.9 }, if z < -4.0 { 0.8 } else { 3.2 }, 0.75, 0.12, s));
    }
    floor_litter(b, w, d, 12);
}

fn station(b: &mut B) {
    let (w, d, h) = (18.0f32, 18.0f32, 6.88f32);
    shell_floors(b, w, d, 7.0, "concrete_floor", "", 73);
    b.wear = 0.0;
    b.mat("wall_grey").bx([-9.0, 6.88, -9.0], [9.0, 7.0, 9.0], 0.0).bx([-9.08, 7.0, -9.08], [9.08, 7.12, 9.08], 0.02);
    sides(b, w, d, |b, i, len| {
        let mut holes = if i == 0 { vec![gap(1.8)] } else { vec![] };
        for x in [-6.0f32, -2.0, 2.0, 6.0] {
            holes.push(Hole { x, w: 0.6, y0: 3.4, y1: 5.8 });
        }
        Wall { len, h, holes: &holes, out: "wall_white", core: "concrete_old", inn: "wall_grey", loss: [0.02, 0.04], step: 0.6, torn: 0.18, seed: 90 + i as u32, ..Wall::default() }.build(b);
        for x in [-6.0f32, -2.0, 2.0, 6.0] {
            b.mat("glass").bx([x - 0.3, 3.4, -0.02], [x + 0.3, 5.8, 0.02], 0.0);
            b.mat("composite_dark").bx([x - 0.36, 3.34, -0.12], [x - 0.3, 5.86, 0.13], 0.01).bx([x + 0.3, 3.34, -0.12], [x + 0.36, 5.86, 0.13], 0.01);
        }
        // Cladding panels with open joints, some have dropped off
        for (r, (y0, y1)) in [(0.05f32, 1.27f32), (1.33, 2.97), (6.23, 6.72)].iter().enumerate() {
            for k in 0..12 {
                let x = -8.25 + 1.5 * k as f32;
                if (i == 0 && x.abs() < 2.6) || (k % 2 == 0 && r == 2) {
                    continue;
                }
                let luck = b.rng.f();
                if luck < 0.07 {
                    b.mat("rust_dark").bx([x - 0.7, *y0 + 0.2, 0.09], [x + 0.7, *y0 + 0.24, 0.115], 0.0);
                    continue;
                }
                let (tilt, ww) = (if luck < 0.12 { b.rng.range(-2.0, 2.0) } else { 0.0 }, if r == 2 { 1.45 } else { 0.72 });
                let xx = if r == 2 { x - 0.75 } else { x };
                b.mat(if luck > 0.86 { "wall_grey" } else { "wall_white" }).vary().at(t(xx, (y0 + y1) * 0.5, 0.135) * rz(tilt), |b| {
                    b.cube(Vec3::ZERO, vec3(ww, (y1 - y0) * 0.5, 0.03), 0.014);
                });
                if r == 1 {
                    b.mat("steel_dark");
                    for (sx, sy) in [(-1.0f32, -1.0f32), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)] {
                        b.bx([xx + sx * 0.64 - 0.012, 2.15 + sy * 0.74 - 0.012, 0.16], [xx + sx * 0.64 + 0.012, 2.15 + sy * 0.74 + 0.012, 0.17], 0.0);
                    }
                }
            }
        }
        // Panel joints and ribs
        b.mat("composite_dark");
        for k in 0..=6 {
            let x = -9.0 + 3.0 * k as f32;
            if i != 0 || x.abs() > 2.0 {
                b.bx([x - 0.16, -0.3, 0.05], [x + 0.16, 7.05, 0.3], 0.03);
                b.bx([x - 0.12, 0.0, -0.26], [x + 0.12, h, -0.08], 0.02);
            }
        }
        for y in [1.3f32, 3.0, 6.2] {
            for s in [-1.0f32, 1.0] {
                b.bx([s * 5.5 - 3.4, y - 0.012, 0.092], [s * 5.5 + 3.4, y + 0.012, 0.104], 0.0);
            }
        }
        b.bx([-9.2, 6.75, -0.1], [9.2, 7.3, 0.34], 0.04);
        // Light bands, some segments dead
        for k in 0..6 {
            let x = -7.5 + 3.0 * k as f32;
            if i == 0 && x.abs() < 2.0 {
                continue;
            }
            b.mat(if (k + i) % 3 == 0 { "plastic_grey" } else { "glow_cyan" }).bx([x - 1.2, 2.62, -0.125], [x + 1.2, 2.68, -0.095], 0.0);
        }
        if i != 0 {
            b.mat("screen").decal(vec3(-4.5, 1.75, -0.102), vec3(-0.7, 0.0, 0.0), vec3(0.0, 0.5, 0.0), screen([0, 1, 5, 7][i]));
            b.decal(vec3(4.5, 1.75, -0.102), vec3(-0.7, 0.0, 0.0), vec3(0.0, 0.5, 0.0), screen([0, 4, 2, 3][i]));
            for x in [-4.5f32, 4.5] {
                b.mat("composite_dark").bx([x - 0.76, 1.19, -0.101], [x + 0.76, 2.31, -0.09], 0.004);
            }
        }
    });
    b.at(t(0.0, 0.0, 9.0), |b| {
        door_frame(b, 1.8, 2.4, 0.5, "composite_dark");
        b.mat("composite_dark").bx([-2.3, 2.5, 0.0], [2.3, 3.2, 0.7], 0.05);
        text(b, t(0.0, 2.85, 0.705), 1.1, 0.27, "atlas");
        b.mat("glow_cyan").bx([-1.8, 2.475, 0.3], [1.8, 2.505, 0.36], 0.0);
        for s in [-1.0f32, 1.0] {
            // Sliding doors stuck half open in the wall
            b.mat("composite_white").bx([s * 2.35 - 0.6, 0.0, -0.21], [s * 2.35 + 0.6, 2.4, -0.13], 0.02);
            hazard_strip(b, t(s * 2.35, 1.1, -0.215) * ry(180.0), 0.55, 0.06);
            text(b, t(s * 3.6, 1.7, 0.105), 0.3, 0.3, if s > 0.0 { "radiation" } else { "biohazard" });
        }
    });
    // Ceiling girders around a light ring, floor ring for the core
    b.mat("composite_dark");
    for k in 0..5 {
        let x = -7.2 + 3.6 * k as f32;
        b.bx([x - 0.14, 6.4, -8.9], [x + 0.14, 6.9, 8.9], 0.02);
    }
    b.at(t(0.0, 6.35, 0.0), |b| {
        b.lathe(&[(2.7, 0.0), (3.1, 0.0), (3.1, 0.3), (2.7, 0.3), (2.7, 0.0)], 48, TAU);
        b.mat("glow_cyan").lathe(&[(2.95, -0.012), (2.85, -0.012)], 48, TAU);
        b.lathe(&[(2.85, -0.012), (2.95, -0.012)], 48, TAU);
    });
    b.mat("grate").lathe(&[(3.0, 0.0), (3.0, 0.012), (2.2, 0.012), (2.2, 0.0)], 48, TAU);
    b.mat("label");
    for i in 0..16 {
        b.at(ry(22.5 * i as f32) * t(0.0, 0.014, 3.15) * rx(-90.0), |b| {
            b.decal(Vec3::ZERO, vec3(0.61, 0.0, 0.0), vec3(0.0, 0.08, 0.0), label("hazard"));
        });
    }
    for i in 0..8 {
        let a = (i as f32 + 0.5) / 8.0 * TAU;
        let d = vec3(a.sin(), 0.0, a.cos());
        b.mat("rubber").cable(&[d * 2.95 + Vec3::Y * 6.4, d * 3.2 + Vec3::Y * 5.9, d * 4.2 + Vec3::Y * 6.0, d * 5.4 + Vec3::Y * 6.5], 0.035, 6);
    }
    // Roof: radome, dish, vents, solar field
    b.at(t(-4.2, 7.1, -3.6), |b| {
        b.mat("composite_dark").cyl_y([0.0, 0.0, 0.0], 1.75, 0.5, 28);
        let n = 9;
        let profile: Vec<(f32, f32)> = (0..=n).map(|i| {
            let a = PI * (0.32 - 0.82 * i as f32 / n as f32 + 0.0);
            (2.0 * a.cos(), 1.55 - 1.72 * a.sin())
        }).collect();
        b.mat("composite_white").lathe(&profile, 20, TAU);
        b.mat("composite_dark");
        for k in 0..10 {
            let a = k as f32 / 10.0 * TAU;
            b.tube(&profile.iter().map(|&(r, y)| vec3(a.cos() * (r + 0.005), y, a.sin() * (r + 0.005))).collect::<Vec<_>>(), 0.018, 4);
        }
    });
    b.at(t(5.2, 7.12, -4.6), |b| {
        b.mat("composite_dark").cyl_y([0.0, 0.0, 0.0], 0.45, 0.35, 16).cyl_y([0.0, 0.35, 0.0], 0.14, 1.0, 12);
        b.at(t(0.0, 1.5, 0.0) * ry(35.0) * rx(48.0), |b| {
            b.mat("composite_white").lathe(&[(0.0, 0.0), (0.5, 0.05), (0.95, 0.2), (1.3, 0.42), (1.28, 0.45), (0.94, 0.24), (0.5, 0.09), (0.0, 0.04)], 28, TAU);
            b.mat("steel_dark").sphere(vec3(0.0, 0.85, 0.0), vec3(0.09, 0.12, 0.09), 10);
            for k in 0..3 {
                let a = k as f32 / 3.0 * TAU;
                b.tube(&[vec3(a.cos() * 1.1, 0.3, a.sin() * 1.1), vec3(0.0, 0.85, 0.0)], 0.014, 4);
            }
        });
    });
    for i in 0..4 {
        b.at(t(-6.6 + 3.3 * i as f32, 7.45, 5.4) * rx(24.0), |b| {
            b.mat("composite_dark").bx([-1.4, -0.04, -0.85], [1.4, 0.0, 0.85], 0.006);
            if i != 2 {
                b.mat("solar").card([vec3(-1.36, 0.004, 0.81), vec3(1.36, 0.004, 0.81), vec3(1.36, 0.004, -0.81), vec3(-1.36, 0.004, -0.81)], [vec2(0.0, 1.0), vec2(1.0, 1.0), vec2(1.0, 0.0), vec2(0.0, 0.0)], Some(Vec3::Y));
            }
            b.mat("steel_dark");
            for x in [-1.1f32, 1.1] {
                b.bx([x - 0.03, -0.75, -0.6], [x + 0.03, 0.0, -0.54], 0.0);
            }
        });
    }
    for (x, z) in [(1.2f32, 0.6f32), (2.6, 0.6)] {
        b.mat("composite").bx([x - 0.55, 7.1, z - 0.55], [x + 0.55, 7.75, z + 0.55], 0.05);
        b.mat("rust_dark").cyl_y([x, 7.74, z], 0.42, 0.06, 18);
    }
    b.mat("steel_dark").tube(&[vec3(8.2, 7.1, 8.2), vec3(8.2, 10.3, 8.2)], 0.035, 6);
    for k in 0..3 {
        b.tube(&[vec3(7.8 + 0.1 * k as f32, 9.9 - 0.35 * k as f32, 8.2), vec3(8.6 - 0.1 * k as f32, 9.9 - 0.35 * k as f32, 8.2)], 0.012, 4);
    }
    b.mat("glow_red").sphere(vec3(8.2, 10.32, 8.2), Vec3::splat(0.05), 8);
    // Drops of rust and moss at the foot
    b.at(ry(90.0) * t(0.0, 0.0, 9.2), |b| ivy(b, 6.4, 4.2, 1.2, 130));
    floor_litter(b, w, d, 16);
}

fn radio_tower(b: &mut B) {
    let h = 27.0f32;
    b.wear = 0.0;
    let r = |y: f32| 1.12 - 0.72 * (y / h).powf(0.9);
    b.mat("concrete");
    for (x, z) in [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, 1.0), (-1.0, -1.0)] {
        b.bx([x * 1.05 - 0.25, -0.4, z * 1.05 - 0.25], [x * 1.05 + 0.25, 0.2, z * 1.05 + 0.25], 0.03);
    }
    let n = 13;
    let corner = |k: usize, y: f32| {
        let (sx, sz) = [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, -1.0), (-1.0, 1.0)][k % 4];
        vec3(sx * r(y), y, sz * r(y))
    };
    for i in 0..n {
        let (y0, y1) = (h * i as f32 / n as f32 + 0.1, h * (i + 1) as f32 / n as f32 + 0.1);
        b.mat(if i / 2 % 2 == 0 { "paint_red" } else { "paint_white" });
        for k in 0..4 {
            let s = 0.085 - 0.035 * i as f32 / n as f32;
            b.tube(&[corner(k, y0), corner(k, y1)], s, 6);
            b.tube(&[corner(k, y1), corner(k + 1, y1)], s * 0.5, 4);
            b.tube(&[corner(k, y0), corner(k + 1, y1)], s * 0.45, 4).tube(&[corner(k + 1, y0), corner(k, y1)], s * 0.45, 4);
            // Gusset plates
            let p = corner(k, y1);
            b.bx([p.x - s * 1.5, p.y - 0.1, p.z - s * 1.5], [p.x + s * 1.5, p.y + 0.1, p.z + s * 1.5], 0.0);
        }
    }
    // Cable tray, keeps the mast in one piece from afar
    b.mat("steel_dark").bx([-0.14, 0.2, -0.09], [0.14, h, 0.05], 0.0);
    b.mat("rubber");
    for x in [-0.08f32, -0.02, 0.05] {
        b.tube(&[vec3(x, 0.2, 0.08), vec3(x, 24.0, 0.08)], 0.026, 5);
    }
    // Ladder
    b.mat("rust");
    for i in 0..60 {
        let y = 0.6 + 0.42 * i as f32;
        let z = r(y) - 0.04;
        b.cyl(vec3(-0.18, y, z), vec3(0.18, y, z), 0.01, 0.01, 4);
    }
    for s in [-1.0f32, 1.0] {
        b.cyl(vec3(s * 0.18, 0.2, r(0.0) - 0.04), vec3(s * 0.18, 26.0, r(26.0) - 0.04), 0.014, 0.014, 5);
    }
    for y in [13.0f32, 22.0] {
        let q = r(y) + 0.35;
        b.mat("grate").bx([-q, y, -q], [q, y + 0.03, q], 0.0);
        b.mat("paint_yellow");
        for k in 0..4 {
            let at = |k: usize| {
                let (x, z) = [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, -1.0), (-1.0, 1.0)][k % 4];
                vec3(x * q, y + 0.95, z * q)
            };
            b.cyl(at(k), at(k + 1), 0.016, 0.016, 5).cyl(at(k) - Vec3::Y * 0.95, at(k), 0.016, 0.016, 5);
        }
    }
    for (y, a, s) in [(14.6f32, 0.0f32, 0.55f32), (17.0, 140.0, 0.42), (19.5, 250.0, 0.5), (23.2, 60.0, 0.3)] {
        b.at(ry(a) * t(0.0, y, r(y) + 0.2), |b| {
            b.mat("steel_dark").cyl(vec3(0.0, 0.0, -0.3), Vec3::ZERO, 0.03, 0.03, 6);
            b.at(rx(90.0), |b| {
                b.mat("composite_white").lathe(&[(0.0, 0.0), (s, 0.05), (s, 0.22), (0.0, 0.26)], 20, TAU);
            });
        });
    }
    b.mat("composite_white");
    for k in 0..3 {
        b.at(ry(120.0 * k as f32), |b| {
            b.cube(vec3(0.0, 25.4, 0.62), vec3(0.09, 0.8, 0.05), 0.02);
        });
    }
    b.mat("steel").cyl(vec3(0.0, 26.8, 0.0), vec3(0.0, 27.85, 0.0), 0.03, 0.012, 8);
    for y in [13.2f32, 27.3] {
        b.mat("glow_red").sphere(vec3(0.0, y, if y < 20.0 { r(y) + 0.36 } else { 0.0 }), Vec3::splat(0.075), 12);
    }
    b.mat("rubber").tube(&(0..=26).map(|i| vec3(0.25 + 0.02 * (i as f32 * 1.7).sin(), 0.2 + i as f32, r(i as f32) - 0.08)).collect::<Vec<_>>(), 0.022, 5);
    b.scan_in("power_box_01", &[], 1500, ry(0.0), vec3(0.0, 0.85, -0.55), vec3(0.45, 0.8, 0.25));
    // Dead lines hang from the upper platform
    for (k, e) in [vec3(0.9, 9.0, 0.6), vec3(-0.7, 14.5, 0.9)].into_iter().enumerate() {
        b.mat("rubber").tube(&[vec3(0.6 - 1.1 * k as f32, 22.0, 0.75), vec3(0.8 - 1.3 * k as f32, 18.0, 0.9), e + Vec3::Y * 1.5, e], 0.02, 4);
    }
    text(b, t(0.0, 1.05, -0.295), 0.2, 0.1, "danger");
}

fn overpass(b: &mut B) {
    let mut edge = |s: f32| -> Vec<Vec2> { (0..=12).map(|i| vec2(-3.9 + 0.65 * i as f32, s * (7.85 - b.rng.range(0.0, 0.5)))).collect() };
    let mut p = edge(-1.0);
    p.extend(edge(1.0).into_iter().rev());
    b.at(t(0.0, 5.05, 0.0) * rx(-90.0), |b| {
        b.mat("concrete_old").extrude(&p, 0.5, 0.04);
    });
    let q: Vec<Vec2> = p.iter().map(|p| vec2(p.x * 0.9, p.y * 0.975)).collect();
    b.at(t(0.0, 5.33, 0.0) * rx(-90.0), |b| {
        b.mat("asphalt").extrude(&q, 0.1, 0.02);
    });
    b.mat("paint_white");
    for i in 0..5 {
        b.bx([-0.06, 5.36, -6.6 + 2.8 * i as f32], [0.06, 5.386, -5.2 + 2.8 * i as f32], 0.0);
    }
    b.mat("concrete_old");
    for x in [-2.6f32, -0.9, 0.9, 2.6] {
        b.bx([x - 0.22, 4.45, -7.5], [x + 0.22, 4.85, 7.5], 0.03);
    }
    for s in [-1.0f32, 1.0] {
        // Piers with a cap and guards along the road, one gap
        let x = s * 3.0;
        b.mat("concrete_old").bx([x - 0.48, -1.0, -0.48], [x + 0.48, 4.0, 0.48], 0.08);
        for (z0, z1) in if s > 0.0 { [(-7.4f32, 1.0f32), (4.2, 7.3)] } else { [(-7.2, -2.0), (-1.96, 7.4)] } {
            b.bx([s * 3.72 - 0.16, 5.28, z0], [s * 3.72 + 0.16, 5.85, z1], 0.05);
        }
        b.mat("moss").bx([x - 0.485, -0.2, -0.485], [x + 0.485, 0.35, 0.485], 0.06);
        b.mat("label").decal(vec3(x, 1.7, 0.4815), vec3(0.4, 0.0, 0.0), vec3(0.0, 0.2, 0.0), label("sign2"));
        for i in 0..13 {
            let c = vec3(-3.6 + 0.6 * i as f32, 5.05 + 0.12 * (i % 2) as f32, s * 7.5);
            let (l, dy, dx) = (b.rng.range(0.4, 0.95), b.rng.range(-0.5, 0.05), b.rng.range(-0.1, 0.1));
            b.mat("rust").tube(&[c, c + vec3(0.0, 0.0, s * 0.3), c + vec3(dx, dy, s * l)], 0.013, 5);
        }
    }
    b.mat("concrete_old").bx([-3.9, 3.95, -0.6], [3.9, 4.5, 0.6], 0.08);
    debris_at(b, 24, 5.38, 3.2, 7.0, 0.12);
    b.at(t(0.0, 4.6, 0.0), |b| {
        // Vines hanging over the edge
        for i in 0..70 {
            let s = if i % 2 == 0 { 1.0f32 } else { -1.0 };
            let z = b.rng.range(-6.5, -1.5) * s;
            let y = b.rng.range(-0.2, 0.9);
            b.at(ry(90.0 * s) * t(0.0, y, 3.95), |b| ivy(b, z, 0.25, 0.1, 1));
        }
    });
}
