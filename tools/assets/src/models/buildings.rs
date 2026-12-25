//! Buildings of the old world: a block of flats, and halls and houses to walk into. Fronts face +z.

use std::f32::consts::TAU;

use glam::{Affine3A, Vec2, Vec3, vec2, vec3};

use super::nature::crag;
use super::ruins::{At, beam_i, cage_lamp, debris_at, debris_glass, door_frame, floor_litter, gap, ivy, sides, text};
use super::shell::{Crust, Field, Fill, Hole, WHOLE, Wall, line, patch, rods, window};
use super::structures::hazard_strip;
use super::town::or;
use crate::mb::{B, MeshData, cube_mesh, rx, ry, rz, t};
use crate::texgen::label;

/// Level layer from `lo` to `hi` (x, z) with its visible side at `y`, facing up or down.
pub fn layer(b: &mut B, mat: &str, y: f32, up: bool, lo: Vec2, hi: Vec2, thick: f32, step: f32, solid: Field) -> Vec<(Vec2, Vec2)> {
    layer_torn(b, mat, y, up, lo, hi, thick, step, solid, 0.0)
}

/// The same with a torn edge, see `Crust::torn`.
#[allow(clippy::too_many_arguments)]
fn layer_torn(b: &mut B, mat: &str, y: f32, up: bool, lo: Vec2, hi: Vec2, thick: f32, step: f32, solid: Field, torn: f32) -> Vec<(Vec2, Vec2)> {
    let (s, turn) = if up { (-1.0, -90.0) } else { (1.0, 90.0) };
    let (a, c) = (lo.y * s, hi.y * s);
    b.mat(mat);
    let mut breaks = Vec::new();
    b.at(t(0.0, y, 0.0) * rx(turn), |b| {
        let crust = Crust { lo: vec2(lo.x, a.min(c)), hi: vec2(hi.x, a.max(c)), holes: &[], step, back: -thick, front: 0.0, solid, both: false, hidden: None, torn };
        breaks = crust.build(b);
    });
    breaks
}

/// Box without a back, and with its left and right end only where `ends` says so.
fn open_box(lo: Vec3, hi: Vec3, ends: [bool; 2]) -> MeshData {
    let mut m = MeshData::default();
    let whole = cube_mesh((lo + hi) * 0.5, (hi - lo) * 0.5, 0.0, None);
    for t in whole.idx.as_chunks::<6>().0 {
        let n = whole.nrm[t[0] as usize];
        if n.z < -0.5 || (n.x < -0.5 && !ends[0]) || (n.x > 0.5 && !ends[1]) {
            continue;
        }
        // Four vertices a side
        let (from, to) = (t[0] as usize, m.pos.len() as u32);
        for i in from..from + 4 {
            m.push(whole.pos[i], n, whole.uv[i]);
        }
        m.idx.extend(t.map(|i| i - t[0] + to));
    }
    m.paint.resize(m.pos.len(), Vec3::ZERO);
    m
}

/// Foundation, floor with dirt in the corners, and a ceiling whose plaster has come down in places.
pub fn shell_floors(b: &mut B, w: f32, d: f32, h: f32, floor: &str, ceiling: &str, seed: u32) {
    let (hw, hd) = (w * 0.5, d * 0.5);
    b.mat("concrete_moss").bx([-hw - 0.1, -0.4, -hd - 0.1], [hw + 0.1, -0.03, hd + 0.1], 0.02);
    layer(b, floor, 0.0, true, vec2(-hw, -hd), vec2(hw, hd), 0.03, 1.4, WHOLE);
    let dirt = |p: Vec2| {
        let wall = (hw - p.x.abs()).min(hd - p.y.abs());
        0.3 - wall * 0.75 + 0.55 * patch(p, 1.4, seed) + 0.3 * patch(p, 0.4, seed + 3)
    };
    layer(b, "soil", 0.007, true, vec2(-hw, -hd), vec2(hw, hd), 0.007, 0.3, &dirt);
    if !ceiling.is_empty() {
        b.mat("concrete_dark").bx([-hw, h - 0.09, -hd], [hw, h, hd], 0.0);
        let left = |p: Vec2| 0.45 + patch(p, 1.9, seed + 7) + 0.22 * patch(p, 0.55, seed + 8);
        layer_torn(b, ceiling, h - 0.12, false, vec2(-hw + 0.1, -hd + 0.1), vec2(hw - 0.1, hd - 0.1), 0.03, 0.5, &left, 0.14);
    }
}

/// Flat roof with moss and a parapet that has lost pieces.
fn flat_roof(b: &mut B, w: f32, d: f32, h: f32, parapet: f32, wall: &str, seed: u32) {
    let (hw, hd) = (w * 0.5, d * 0.5);
    b.mat("concrete_old").bx([-hw - 0.08, h, -hd - 0.08], [hw + 0.08, h + 0.12, hd + 0.08], 0.02);
    let moss = |p: Vec2| patch(p, 1.1, seed) + 0.5 * patch(p, 0.32, seed + 5) - 0.6;
    layer(b, "moss", h + 0.128, true, vec2(-hw, -hd), vec2(hw, hd), 0.008, 0.17, &moss);
    sides(b, w, d, |b, i, len| {
        let field = |p: Vec2| (parapet + 0.4 + 0.5 * patch(p, 2.0, seed + 11 + i as u32)) - p.y - 0.2;
        b.at(t(0.0, h + 0.1, 0.02), |b| {
            Wall { len: len + 0.24, h: parapet, thick: 0.2, core: wall, step: 0.4, solid: &field, ..Wall::default() }.build(b);
        });
        b.mat("concrete_old");
        let n = (len / 1.1) as i32;
        for k in 0..n {
            let x = (k as f32 + 0.5 - n as f32 * 0.5) * len / n as f32;
            if field(vec2(x - 0.5, parapet)).min(field(vec2(x + 0.5, parapet))) > 0.02 {
                let lift = b.rng.range(-0.6, 0.6);
                b.at(t(x, h + 0.13 + parapet, 0.02) * rz(lift), |b| {
                    b.bx([-len / n as f32 * 0.5 + 0.006, -0.035, -0.15], [len / n as f32 * 0.5 - 0.006, 0.035, 0.15], 0.01);
                });
            }
        }
    });
}

/// Downpipe at local x of a wall face.
fn downpipe(b: &mut B, x: f32, z: f32, h: f32) {
    let z = z + 0.09;
    b.mat("rust").tube(&[vec3(x, h, z), vec3(x, 0.25, z), vec3(x, 0.12, z + 0.03), vec3(x, 0.05, z + 0.14)], 0.045, 8);
    for y in [0.6, h * 0.5, h - 0.35] {
        b.mat("rust_dark").tube(&[vec3(x, y, z), vec3(x, y + 0.05, z)], 0.056, 8).bx([x - 0.012, y + 0.01, z - 0.1], [x + 0.012, y + 0.04, z], 0.0);
    }
}

/// Run of sheet metal duct along x, `n` pieces of 1 m with flanges, stiffening creases and straps.
fn duct(b: &mut B, m: Affine3A, n: usize) {
    let wear = std::mem::take(&mut b.wear);
    b.at(m, |b| {
        for i in 0..n {
            let x = i as f32 - (n - 1) as f32 * 0.5;
            let (sag, vent) = (b.rng.range(-1.2, 1.2), b.rng.f() < 0.2);
            b.at(t(x, 0.0, 0.0) * rz(sag), |b| {
                b.mat("sheet").vary().bx([-0.49, -0.19, -0.23], [0.49, 0.19, 0.23], 0.012);
                for s in [-1.0f32, 1.0] {
                    b.bx([s * 0.485 - 0.012, -0.22, -0.26], [s * 0.485 + 0.012, 0.22, 0.26], 0.0);
                }
                b.bx([-0.02, -0.196, -0.236], [0.02, 0.196, 0.236], 0.0);
                if vent {
                    b.mat("rust_dark").bx([-0.36, -0.2, -0.16], [-0.08, -0.188, 0.16], 0.0);
                    b.mat("sheet");
                    for k in 0..6 {
                        b.bx([-0.35 + 0.05 * k as f32, -0.206, -0.16], [-0.33 + 0.05 * k as f32, -0.19, 0.16], 0.0);
                    }
                }
            });
        }
    });
    b.wear = wear;
}

/// Tube light of the kit, dead or alive.
fn strip_light(b: &mut B, m: Affine3A) {
    b.at(m, |b| {
        b.mat("paint_white").bx([-0.65, -0.05, -0.1], [0.65, 0.0, 0.1], 0.008);
        for z in [-0.045f32, 0.045] {
            b.mat("ceramic").tube(&[vec3(-0.6, -0.075, z), vec3(0.6, -0.075, z)], 0.014, 7);
        }
        for x in [-0.61f32, 0.61] {
            b.mat("plastic_grey").bx([x - 0.02, -0.1, -0.08], [x + 0.02, -0.05, 0.08], 0.0);
        }
    });
}

pub fn house(b: &mut B) {
    let (w, d, h) = (8.0f32, 7.0f32, 3.08f32);
    shell_floors(b, w, d, 3.2, "planks_floor", "", 3);
    // Boarded ceiling with gaps to the attic
    for i in 0..5 {
        b.mat("wood_dark").plank(vec3(-3.2 + 1.6 * i as f32, 3.0, 0.0), vec3(0.06, 0.08, 3.4));
    }
    for i in 0..23 {
        let z = -3.3 + 0.3 * i as f32;
        let (a, c) = (if b.rng.f() < 0.25 { b.rng.range(-3.0, 1.0) } else { -3.9 }, if b.rng.f() < 0.2 { b.rng.range(1.5, 3.4) } else { 3.9 });
        b.mat("planks").plank(vec3((a + c) * 0.5, 3.1, z), vec3((c - a) * 0.5, 0.012, 0.143));
    }
    let ridge = 1.75f32;
    let slope = ridge.atan2(3.75).to_degrees();
    sides(b, w, d, |b, i, len| {
        let y = (0.95f32, 2.25f32);
        let holes: Vec<Hole> = match i {
            0 => vec![gap(0.7), Hole { x: -2.4, w: 1.3, y0: y.0, y1: y.1 }, Hole { x: 2.4, w: 1.3, y0: y.0, y1: y.1 }],
            2 => vec![Hole { x: 1.6, w: 1.5, y0: y.0, y1: y.1 }],
            _ => vec![Hole { x: -1.4, w: 1.1, y0: y.0, y1: y.1 }, Hole { x: 1.5, w: 1.1, y0: y.0, y1: y.1 }],
        };
        let holes: Vec<Hole> = if i % 2 == 1 { holes.into_iter().chain([Hole { x: 0.0, w: 0.7, y0: 3.5, y1: 4.15 }]).collect() } else { holes };
        // The gables go up to the ridge
        let gable = |p: Vec2| 3.18 + ridge * (1.0 - p.x.abs() / 3.6) - p.y;
        Wall {
            len,
            h: if i % 2 == 1 { 3.2 + ridge } else { 3.2 },
            holes: &holes,
            out: "plaster_moss",
            inn: "paint_peel_warm",
            loss: [0.3, 0.2],
            step: 0.3,
            seed: 20 + i as u32,
            solid: if i % 2 == 1 { &gable } else { WHOLE },
            ..Wall::default()
        }
        .build(b);
        for (k, o) in holes.iter().enumerate().skip(usize::from(i == 0)) {
            window(b, *o, 0.2, "wood_white", if o.y0 > 3.0 { Fill::Open } else if (i + k) % 3 == 0 { Fill::Boards } else { Fill::Glass });
            // Shutters, some lost
            for s in [-1.0f32, 1.0] {
                if o.y0 > 3.0 || b.rng.f() < 0.35 {
                    continue;
                }
                let (tilt, open) = (if b.rng.f() < 0.3 { b.rng.range(-9.0, 9.0) } else { 0.0 }, b.rng.range(4.0, 22.0));
                let wear = std::mem::take(&mut b.wear);
                b.at(t(o.x + s * (o.w * 0.5 + 0.03), o.y0, 0.115) * ry(-s * open) * rz(tilt), |b| {
                    let c = o.w * 0.25;
                    b.mat("paint_green");
                    for (x, ww) in [(0.03f32, 0.03f32), (c * 2.0 - 0.03, 0.03)] {
                        b.bx([s * x - ww, 0.0, 0.0], [s * x + ww, 1.3, 0.035], 0.0);
                    }
                    for y in [0.04f32, 0.65, 1.26] {
                        b.bx([s * c - c, y - 0.04, 0.002], [s * c + c, y + 0.04, 0.033], 0.0);
                    }
                    for n in 0..14 {
                        b.at(t(s * c, 0.13 + 0.082 * n as f32, 0.018) * rx(35.0), |b| {
                            b.bx([-c + 0.05, -0.035, -0.004], [c - 0.05, 0.035, 0.004], 0.0);
                        });
                    }
                });
                b.wear = wear;
            }
        }
        // Base course and skirting
        for (a, c) in if i == 0 { vec![(-len * 0.5 - 0.04, -0.78f32), (0.78, len * 0.5 + 0.04)] } else { vec![(-len * 0.5 - 0.04, len * 0.5 + 0.04)] } {
            b.mat("concrete_moss").bx([a, -0.35, 0.09], [c, 0.32, 0.135], 0.012);
            b.mat("wood_dark").bx([a + 0.13, 0.0, -0.118], [c - 0.13, 0.11, -0.1], 0.004);
        }
        if i % 2 == 0 {
            for x in [-len * 0.5 + 0.18, len * 0.5 - 0.18] {
                downpipe(b, x, 0.12, 3.05);
            }
        }
    });
    // Roof: rafters, battens and tiles that are missing in one place
    for (s, seed) in [(1.0f32, 5u32), (-1.0, 6)] {
        b.at(ry(if s > 0.0 { 0.0 } else { 180.0 }) * t(0.0, 3.2 + ridge, 0.0) * rx(slope), |b| {
            let run = 4.35f32;
            for k in 0..9 {
                b.mat("wood_dark").plank(vec3(-3.92 + 0.98 * k as f32, -0.08, run * 0.5), vec3(0.04, 0.065, run * 0.5));
            }
            for k in 0..11 {
                b.mat("wood").plank(vec3(0.0, 0.0, 0.2 + 0.4 * k as f32), vec3(4.3, 0.013, 0.025));
            }
            let hole = |p: Vec2| {
                let c = if s > 0.0 { vec2(2.2, -2.3) } else { vec2(-1.2, -1.5) };
                (p - c).length() - if s > 0.0 { 1.05 } else { 0.7 } + 0.75 * patch(p, 1.0, seed)
            };
            b.at(rx(-90.0), |b| {
                b.mat("roof_tiles");
                Crust { lo: vec2(-4.35, -run), hi: vec2(4.35, 0.03), holes: &[], step: 0.28, back: 0.018, front: 0.075, solid: &hole, both: false, hidden: None, torn: 0.0 }.build(b);
            });
            // Loose tiles around it
            for _ in 0..16 {
                let (x, z, a) = (b.rng.range(-3.9, 3.9), b.rng.range(0.4, 4.0), b.rng.range(-50.0, 50.0));
                if hole(vec2(x, -z)) > 0.2 {
                    b.mat("roof_tiles").vary().at(t(x, 0.1, z) * ry(a), |b| {
                        b.bx([-0.1, -0.012, -0.17], [0.1, 0.012, 0.17], 0.004);
                    });
                }
            }
            b.mat("wood_white").bx([-4.36, -0.16, run - 0.03], [4.36, 0.03, run], 0.0);
            for x in [-4.36f32, 4.36] {
                b.mat("wood_white").bx([x - 0.02, -0.16, 0.0], [x + 0.02, 0.06, run], 0.0);
            }
        });
        // Gutter
        b.at(ry(if s > 0.0 { 0.0 } else { 180.0 }) * t(0.0, 2.99, 4.05) * rz(0.7), |b| {
            for k in 0..4 {
                if s < 0.0 && k == 1 {
                    continue;
                }
                b.scan_fit("modular_metal_gutter", &["=modular_metal_gutter"], 160, ry(0.0), vec3(-3.24 + 2.16 * k as f32, 0.0, 0.0), vec3(1.08, 0.06, 0.07));
            }
        });
    }
    b.mat("roof_tiles");
    for k in 0..24 {
        if b.rng.f() < 0.1 {
            continue;
        }
        b.vary().at(t(-4.2 + 0.365 * k as f32, 3.2 + ridge + 0.04, 0.0) * rz(-2.0), |b| {
            b.at(rz(90.0), |b| {
                b.lathe(&[(0.0, -0.19), (0.1, -0.19), (0.115, 0.19), (0.0, 0.19)], 8, TAU);
            });
        });
    }
    // Chimney with its stove inside
    b.mat("brick").bx([-3.88, 0.0, -2.62], [-3.4, 3.1, -1.8], 0.015).bx([-3.8, 3.1, -2.5], [-3.3, 4.9, -1.95], 0.015);
    b.mat("concrete_old").bx([-3.87, 4.9, -2.57], [-3.23, 4.98, -1.88], 0.015);
    b.mat("rust_dark").bx([-3.41, 0.3, -2.5], [-3.38, 0.85, -1.95], 0.006).bx([-3.4, 0.0, -2.62], [-3.1, 0.04, -1.8], 0.006);
    // Porch
    b.at(t(0.0, 0.0, d * 0.5), |b| {
        door_frame(b, 0.7, 2.4, 0.2, "wood_white");
        b.mat("concrete_moss").bx([-1.0, -0.4, 0.1], [1.0, -0.1, 0.75], 0.02);
        b.at(t(0.0, 2.72, 0.1) * rx(16.0), |b| {
            b.mat("corrugated").at(t(0.0, 0.02, 0.45) * rx(-90.0), |b| {
                b.corrugated(2.0, 0.95, 0.16, 0.014);
            });
            b.mat("wood_dark").plank(vec3(-0.85, -0.03, 0.42), vec3(0.03, 0.03, 0.44)).plank(vec3(0.85, -0.03, 0.42), vec3(0.03, 0.03, 0.44)).plank(vec3(0.0, -0.03, 0.85), vec3(0.95, 0.03, 0.03));
        });
        for s in [-1.0f32, 1.0] {
            b.mat("wood_dark").at(t(s * 0.85, 2.28, 0.12) * rx(48.0), |b| {
                b.plank(vec3(0.0, 0.0, 0.3), vec3(0.03, 0.03, 0.42));
            });
        }
        b.scan_in("industrial_wall_lamp", &[], 500, ry(0.0), vec3(1.12, 1.95, 0.22), vec3(0.1, 0.16, 0.13));
        b.scan_in("utility_box_02", &[], 500, ry(0.0), vec3(-3.45, 1.35, 0.17), vec3(0.17, 0.26, 0.1));
        b.mat("rubber").tube(&[vec3(-3.45, 1.55, 0.13), vec3(-3.45, 3.0, 0.13)], 0.012, 5);
    });
    line(b, vec3(-3.45, 3.0, 3.65), vec3(-3.3, 2.1, 4.1), 0.05, 0.008);
    // The door leans inside against the wall
    b.at(t(1.35, 0.0, 3.12) * rx(6.0), |b| {
        b.mat("paint_green").bx([-0.42, 0.0, -0.02], [0.42, 2.05, 0.02], 0.004);
        for y in [0.55f32, 1.45] {
            b.bx([-0.3, y - 0.32, -0.032], [0.3, y + 0.32, -0.018], 0.01);
        }
        b.mat("brass").sphere(vec3(-0.35, 1.0, -0.045), Vec3::splat(0.028), 10);
    });
    b.at(ry(90.0) * t(0.0, 0.0, 4.13), |b| ivy(b, -2.6, 3.0, 0.9, 100));
    b.at(t(0.0, 0.0, 3.65), |b| ivy(b, 3.5, 2.9, 0.6, 60));
    debris_at(b, 10, 0.0, 3.6, 0.5, 0.06);
    floor_litter(b, w, d, 14);
    let _ = h;
}

pub fn shop(b: &mut B) {
    let (w, d) = (12.0f32, 8.0f32);
    shell_floors(b, w, d, 3.6, "lino", or("plaster_ceiling_town", "plaster"), 13);
    flat_roof(b, w, d, 3.6, 0.55, "plaster_moss", 14);
    sides(b, w, d, |b, i, len| {
        let holes: Vec<Hole> = match i {
            0 => vec![gap(1.2), Hole { x: -3.6, w: 3.6, y0: 0.45, y1: 2.55 }, Hole { x: 3.6, w: 3.6, y0: 0.45, y1: 2.55 }],
            2 => vec![Hole { x: -3.0, w: 1.0, y0: 1.9, y1: 2.6 }, Hole { x: 3.0, w: 1.0, y0: 1.9, y1: 2.6 }],
            _ => vec![Hole { x: 0.0, w: 1.6, y0: 1.2, y1: 2.4 }],
        };
        Wall { len, h: 3.6, holes: &holes, out: if i == 0 { "plaster" } else { "plaster_moss" }, core: "brick", inn: "paint_peel_warm", loss: [if i == 0 { 0.15 } else { 0.4 }, 0.2], step: 0.32, seed: 40 + i as u32, ..Wall::default() }.build(b);
        for (k, o) in holes.iter().enumerate().skip(usize::from(i == 0)) {
            if i == 0 && k == 2 {
                // Roller shutter, jammed half way
                b.scan_fit("rollershutter_door", &["_graffiti"], 700, ry(0.0), vec3(o.x, 1.72, 0.1), vec3(1.86, 0.88, 0.14));
                b.at(t(0.0, 0.0, 0.0), |b| window(b, Hole { y1: 2.5, ..*o }, 0.1, "steel_dark", Fill::Glass));
            } else {
                window(b, *o, 0.2, if i == 0 { "steel_dark" } else { "paint_grey" }, if i == 0 { Fill::Glass } else { Fill::Bars });
            }
        }
        if i != 0 {
            b.mat("concrete_moss").bx([-len * 0.5 - 0.04, -0.35, 0.09], [len * 0.5 + 0.04, 0.3, 0.14], 0.012);
        } else {
            for s in [-1.0f32, 1.0] {
                b.mat("tiles").bx([s * 3.6 - 2.36, -0.1, 0.09], [s * 3.6 + 2.36, 0.4, 0.125], 0.006);
            }
        }
        if i % 2 == 1 {
            downpipe(b, -len * 0.5 + 0.4, 0.12, 3.6);
        }
    });
    b.at(t(0.0, 0.0, d * 0.5), |b| {
        door_frame(b, 1.2, 2.4, 0.2, "steel_dark");
        // Sign box with letters gone, one end has slipped
        b.at(t(3.05, 3.05, 0.2) * rz(-2.6) * t(-3.05, -3.05, -0.2), |b| {
            b.mat("paint_red").bx([-3.05, 2.74, 0.12], [3.05, 3.34, 0.28], 0.02);
            b.mat("steel_dark").bx([-3.09, 2.7, 0.1], [3.09, 2.75, 0.3], 0.006).bx([-3.09, 3.33, 0.1], [3.09, 3.38, 0.3], 0.006);
            b.mat("label").decal(vec3(0.0, 3.04, 0.282), vec3(0.95, 0.0, 0.0), vec3(0.0, 0.26, 0.0), label("sign"));
            for x in [-2.0f32, 2.0] {
                b.decal(vec3(x, 3.04, 0.282), vec3(0.26, 0.0, 0.0), vec3(0.0, 0.26, 0.0), label("bolt"));
            }
        });
        // Awning: frame and torn cloth
        for s in [-1.0f32, 1.0] {
            for flip in [false, true] {
                b.mat("linen_red").sheet(24, 6, vec2(3.8, 0.9), |u, v| {
                    let u = if flip { 1.0 - u } else { u };
                    let torn = 0.3 * (u * 5.0 + s).sin().max(0.0).powi(3) + 0.2 * (u * 13.0 + 2.0 * s).sin().max(0.0).powi(6);
                    let len = 0.95 - torn;
                    vec3(s * 3.6 + (u - 0.5) * 3.8, 2.68 - v * len * 0.45 - 0.05 * (u * 25.0).sin().abs() * v * (1.0 - v) * 2.0, 0.12 + v * len * 0.9) + if flip { Vec3::ZERO } else { Vec3::Y * 0.004 }
                });
            }
            b.mat("rust");
            for x in [1.72f32, 3.6, 5.48] {
                b.tube(&[vec3(s * x, 2.66, 0.12), vec3(s * x, 2.25, 0.98)], 0.012, 5).tube(&[vec3(s * x, 2.05, 0.12), vec3(s * x, 2.25, 0.98)], 0.01, 5);
            }
            b.tube(&[vec3(s * 1.72, 2.25, 0.98), vec3(s * 5.48, 2.25, 0.98)], 0.012, 5);
        }
        b.scan_in("industrial_wall_lamp", &[], 500, ry(0.0), vec3(-5.7, 2.3, 0.24), vec3(0.12, 0.18, 0.15));
    });
    // Hung ceiling: grid with most of its panels gone
    b.mat("paint_white");
    for i in 0..9 {
        let z = -3.6 + 0.9 * i as f32;
        b.bx([-5.9, 3.17, z - 0.012], [5.9, 3.2, z + 0.012], 0.0);
    }
    for i in 0..10 {
        let x = -5.4 + 1.2 * i as f32;
        b.bx([x - 0.012, 3.171, -3.9], [x + 0.012, 3.199, 3.9], 0.0);
        for k in 0..8 {
            let r = b.rng.f();
            let z = -3.15 + 0.9 * k as f32;
            if r < 0.42 && i < 9 {
                b.mat(or("plaster_ceiling_town", "plaster")).vary().bx([x + 0.02, 3.186, z - 0.43], [x + 1.18, 3.2, z + 0.43], 0.0);
            } else if r < 0.5 && i < 9 {
                let a = b.rng.range(24.0, 60.0);
                b.mat(or("plaster_ceiling_town", "plaster")).vary().at(t(x + 0.02, 3.18, z) * rz(-a), |b| {
                    b.bx([0.0, -0.007, -0.43], [1.14, 0.007, 0.43], 0.0);
                });
            }
            b.mat("paint_white");
        }
    }
    for (x, z, a) in [(-3.6f32, 0.0f32, 0.0f32), (0.0, 0.5, 9.0), (3.6, -0.4, -4.0)] {
        b.at(t(x, 3.1, z) * rz(a), |b| {
            strip_light(b, t(0.0, 0.0, 0.0));
            b.mat("rubber").cyl(vec3(0.5, 0.0, 0.0), vec3(0.5, 0.4, 0.0), 0.005, 0.005, 4).cyl(vec3(-0.5, 0.0, 0.0), vec3(-0.5, 0.4, 0.0), 0.005, 0.005, 4);
        });
    }
    line(b, vec3(-1.8, 3.5, -1.0), vec3(1.2, 3.4, 1.4), 0.45, 0.009);
    // Wall shelves behind the counter side
    b.mat("wood_dark");
    for y in [1.7f32, 2.2, 2.7] {
        b.plank(vec3(0.0, y, -3.78), vec3(1.9, 0.018, 0.12));
    }
    let mats = ["glass_green", "glass_amber", "plastic_white", "rust"];
    for i in 0..18 {
        let (x, y) = (-1.8 + 0.2 * i as f32 + b.rng.range(-0.05, 0.05), [1.7185f32, 2.2185, 2.7185][i % 3]);
        let r = b.rng.range(0.03, 0.05);
        let kind = b.rng.below(4);
        b.mat(mats[kind]).lathe_at(vec3(x, y, -3.78), &[(r, 0.0), (r, 0.14), (r * 0.4, 0.19), (r * 0.4, 0.24), (0.0, 0.24)], 10);
    }
    text(b, t(-4.6, 1.8, -3.89), 0.45, 0.34, "blueprint");
    text(b, t(-5.89, 1.75, -2.4) * ry(90.0), 0.3, 0.3, "cross");
    // Roof plant
    b.at(t(3.4, 3.72, -1.8), |b| {
        b.scan_in("exterior_aircon_unit", &["=exterior_aircon_unit_rusted"], 700, ry(20.0), vec3(0.0, 0.5, 0.0), vec3(0.75, 0.5, 0.5));
        duct(b, t(-3.0, 0.3, 0.2) * ry(4.0), 4);
    });
    b.mat("rust").cyl(vec3(-4.4, 3.7, -2.0), vec3(-4.4, 4.7, -2.0), 0.13, 0.13, 12);
    b.lathe_at(vec3(-4.4, 4.72, -2.0), &[(0.0, 0.0), (0.24, 0.0), (0.0, 0.16)], 12);
    b.at(ry(-90.0) * t(0.0, 0.0, 6.13), |b| ivy(b, 2.8, 3.9, 0.9, 110));
    debris_glass(b, vec3(-3.6, 0.0, 4.4), 1.2, 24);
    floor_litter(b, w, d, 20);
}

/// Steel window with a grid of small panes.
fn grid_window(b: &mut B, o: Hole, thick: f32, cols: i32, rows: i32, left: f32) {
    let wear = std::mem::take(&mut b.wear);
    let (x0, y0) = (o.x - o.w * 0.5, o.y0);
    let (cw, ch) = (o.w / cols as f32, (o.y1 - o.y0) / rows as f32);
    b.mat("concrete_old").bx([x0 - 0.1, y0 - 0.1, thick * 0.2], [x0 + o.w + 0.1, y0, thick * 0.5 + 0.08], 0.0);
    b.mat("rust_dark");
    for i in 0..=cols {
        let x = (x0 + cw * i as f32).clamp(x0 + 0.02, x0 + o.w - 0.02);
        let r = if i == 0 || i == cols { 0.025 } else { 0.014 };
        b.bx([x - r, y0, -0.02], [x + r, o.y1, 0.02], 0.0);
    }
    for j in 0..=rows {
        let y = (y0 + ch * j as f32).clamp(y0 + 0.02, o.y1 - 0.02);
        b.bx([x0, y - 0.014, -0.018], [x0 + o.w, y + 0.014, 0.018], 0.0);
    }
    for i in 0..cols {
        for j in 0..rows {
            let (x, y) = (x0 + cw * i as f32, y0 + ch * j as f32);
            let r = b.rng.f();
            if r < left {
                let pane = if b.rng.f() < 0.12 { "rust" } else { "glass" };
                b.mat(pane).bx([x, y, -0.003], [x + cw, y + ch, 0.003], 0.0);
            } else if r < left + 0.2 {
                let k = b.rng.range(0.3, 0.9);
                b.mat("glass").extrude(&[vec2(x, y), vec2(x + cw * k, y), vec2(x, y + ch * (1.1 - k))], 0.005, 0.0);
            }
        }
    }
    b.wear = wear;
}

pub fn factory(b: &mut B) {
    let (w, d, h) = (20.0f32, 14.0f32, 6.0f32);
    b.wear = 0.0;
    let ridge = 2.1f32;
    let slope = ridge.atan2(d * 0.5).to_degrees();
    shell_floors(b, w, d, h, "concrete_floor", "", 23);
    sides(b, w, d, |b, i, len| {
        let mut holes = Vec::new();
        if i == 0 {
            holes.push(gap(2.0));
        }
        let n = (len / 3.3) as i32;
        let bay = len / n as f32;
        for k in 0..n {
            let x = (k as f32 - (n - 1) as f32 * 0.5) * bay;
            let tall = i != 0 || x.abs() > 3.0;
            holes.push(Hole { x, w: 2.3, y0: if tall { 1.7 } else { 3.5 }, y1: 5.2 });
        }
        let gable = |p: Vec2| h + ridge * (1.0 - p.x.abs() / (d * 0.5)) - p.y;
        Wall {
            len,
            h: if i % 2 == 1 { h + ridge } else { h },
            holes: &holes,
            out: "",
            core: "brick_factory",
            inn: "paint_peel",
            loss: [0.0, 0.42],
            step: 0.72,
            torn: 0.18,
            seed: 50 + i as u32,
            solid: if i % 2 == 1 { &gable } else { WHOLE },
            ..Wall::default()
        }
        .build(b);
        for o in holes.iter().filter(|o| o.y0 > 1.0) {
            let left = b.rng.range(0.25, 0.75);
            grid_window(b, *o, 0.2, 5, if o.y0 < 2.0 { 6 } else { 3 }, left);
            b.mat("concrete_old").bx([o.x - 1.35, 5.2, 0.02], [o.x + 1.35, 5.42, 0.125], 0.01);
        }
        // Pilasters, base, cornice, steel posts inside
        for k in 0..=n {
            let x = ((k as f32 - n as f32 * 0.5) * bay).clamp(-len * 0.5 + 0.16, len * 0.5 - 0.16);
            if i != 0 || x.abs() > 2.3 {
                b.mat("brick_factory").bx([x - 0.24, -0.3, 0.08], [x + 0.24, 5.62, 0.24], 0.015);
                b.mat("concrete_old").bx([x - 0.28, 5.6, 0.08], [x + 0.28, 5.72, 0.28], 0.015);
                b.mat("paint_grey");
                b.at(t(x, 0.0, -0.2), |b| beam_i(b, vec3(0.0, 0.0, 0.0), vec3(0.0, 5.6, 0.0), 0.18));
            }
        }
        if i != 0 {
            b.mat("concrete_moss").bx([-len * 0.5 - 0.05, -0.35, 0.09], [len * 0.5 + 0.05, 0.42, 0.15], 0.015);
        }
        if i % 2 == 0 {
            b.mat("concrete_old").bx([-len * 0.5 - 0.15, 5.72, 0.05], [len * 0.5 + 0.15, 5.98, 0.3], 0.02);
            for x in [-len * 0.5 + 0.5, len * 0.5 - 0.5] {
                downpipe(b, x, 0.13, 5.7);
            }
        }
    });
    // Roof sheets on purlins, some gone
    for s in [1.0f32, -1.0] {
        b.at(ry(if s > 0.0 { 0.0 } else { 180.0 }) * t(0.0, h + ridge, 0.0) * rx(slope), |b| {
            let run = (d * 0.5).hypot(ridge) + 0.3;
            for k in 0..6 {
                b.mat("rust_dark").bx([-w * 0.5 - 0.1, -0.1, 0.25 + 1.35 * k as f32 - 0.04], [w * 0.5 + 0.1, 0.0, 0.25 + 1.35 * k as f32 + 0.04], 0.0);
            }
            for i in 0..11 {
                for k in 0..3 {
                    let r = b.rng.f();
                    if r < 0.1 {
                        continue;
                    }
                    let c = vec3(-w * 0.5 + 0.93 + 1.814 * i as f32, 0.03 + 0.012 * ((i + k) % 2) as f32, run * (k as f32 + 0.5) / 3.0);
                    let skew = if r < 0.2 { b.rng.range(-5.0, 5.0) } else { 0.0 };
                    b.mat(["corrugated", "roofing", "rust_corrugated"][(r * 97.0) as usize % 3]).vary().at(Affine3A::from_translation(c) * ry(skew) * rx(-90.0), |b| {
                        b.corrugated(1.88, run / 3.0 + 0.12, 0.31, 0.024);
                    });
                }
            }
        });
    }
    b.mat("rust_dark").bx([-w * 0.5 - 0.15, h + ridge + 0.02, -0.2], [w * 0.5 + 0.15, h + ridge + 0.09, 0.2], 0.01);
    // Trusses
    for i in 0..5 {
        let x = -8.0 + 4.0 * i as f32;
        b.mat("rust_dark");
        beam_i(b, vec3(x, 5.75, -6.85), vec3(x, 5.75, 6.85), 0.16);
        for s in [-1.0f32, 1.0] {
            beam_i(b, vec3(x, 5.85, s * 6.8), vec3(x, h + ridge - 0.22, 0.0), 0.14);
            for k in 1..4 {
                let z = s * 6.8 * (1.0 - k as f32 / 4.0);
                let y = 5.85 + (ridge - 0.1) * k as f32 / 4.0;
                b.bx([x - 0.03, 5.75, z - 0.03], [x + 0.03, y, z + 0.03], 0.0);
                b.tube(&[vec3(x, 5.78, z + s * 1.7), vec3(x, y - 0.05, z)], 0.025, 5);
            }
        }
    }
    // Overhead crane on its rails
    for z in [-6.2f32, 6.2] {
        b.mat("paint_grey");
        beam_i(b, vec3(-9.75, 5.05, z), vec3(9.75, 5.05, z), 0.24);
    }
    b.at(t(-1.2, 0.0, 0.0), |b| {
        b.mat("paint_yellow");
        for x in [-0.45f32, 0.45] {
            beam_i(b, vec3(x, 5.36, -6.4), vec3(x, 5.36, 6.4), 0.32);
        }
        for z in [-6.25f32, 6.25] {
            b.bx([-0.8, 5.18, z - 0.12], [0.8, 5.45, z + 0.12], 0.02);
        }
        hazard_strip(b, t(0.625, 5.36, 2.4) * ry(90.0), 0.7, 0.08);
        b.scan_in("overhead_crane", &["_winch"], 3000, ry(90.0), vec3(0.0, 4.7, 1.2), vec3(0.7, 0.85, 0.7));
    });
    duct(b, t(0.0, 5.35, -5.2), 14);
    b.at(t(0.0, 0.0, 7.0), |b| {
        door_frame(b, 2.0, 2.4, 0.3, "paint_yellow");
        // Shutter rolled up and buckled
        b.mat("corrugated").at(t(0.0, 2.85, 0.26) * rz(90.0), |b| {
            b.lathe(&[(0.0, -2.2), (0.26, -2.2), (0.26, 2.2), (0.0, 2.2)], 18, TAU);
        });
        b.at(t(-0.2, 2.35, 0.03) * rz(-3.0), |b| {
            b.corrugated(3.8, 0.4, 0.16, 0.012);
        });
        for s in [-1.0f32, 1.0] {
            b.mat("steel_dark").bx([s * 2.24 - 0.08, 2.5, 0.1], [s * 2.24 + 0.08, 3.2, 0.5], 0.01);
            b.mat("paint_yellow").cyl(vec3(s * 2.3, -0.2, 0.5), vec3(s * 2.3, 0.95, 0.5), 0.09, 0.09, 14).sphere(vec3(s * 2.3, 0.95, 0.5), vec3(0.09, 0.05, 0.09), 14);
            b.scan_in("industrial_wall_lamp", &[], 600, ry(0.0), vec3(s * 2.9, 2.9, 0.26), vec3(0.16, 0.26, 0.2));
        }
        // Faded company sign
        b.mat("paint_white").bx([-3.4, 5.44, 0.13], [3.4, 5.44 + 0.02, 0.2], 0.0);
        text(b, t(-5.0, 1.0, 0.107), 1.5, 0.36, "atlas");
        text(b, t(7.6, 1.0, 0.107), 0.7, 0.35, "danger");
    });
    // Pipes on the west wall, climbing outside
    b.at(ry(-90.0) * t(0.0, 0.0, 10.0), |b| {
        for (k, x) in [-5.2f32, -4.7].iter().enumerate() {
            for y in 0..2 {
                b.scan_fit("modular_industrial_pipes_01", &["_pipe02"], 260, ry(0.0), vec3(*x, 1.0 + 2.0 * y as f32, 0.42), vec3(0.11, 1.0, 0.11));
            }
            b.mat("rust").tube(&[vec3(*x, 4.0, 0.42), vec3(*x, 4.4 + 0.3 * k as f32, 0.42), vec3(*x, 4.55 + 0.3 * k as f32, 0.25), vec3(*x, 4.55 + 0.3 * k as f32, -0.3)], 0.085, 10);
        }
        b.scan_in("power_box_01", &[], 1200, ry(0.0), vec3(5.4, 1.1, 0.3), vec3(0.4, 0.8, 0.22));
        b.mat("rubber").tube(&[vec3(5.4, 1.8, 0.2), vec3(5.4, 5.8, 0.2)], 0.025, 6);
    });
    // Stacks
    for (x, r, top) in [(-6.0f32, 0.36f32, 8.95f32), (-4.8, 0.28, 8.6)] {
        b.mat("rust").at(t(x, 6.6, -4.5), |b| {
            let l = top - 6.6;
            b.lathe(&[(0.0, 0.0), (r, 0.0), (r, l * 0.5), (r + 0.04, l * 0.5), (r + 0.04, l * 0.53), (r, l * 0.53), (r, l), (r - 0.04, l), (r - 0.04, l - 0.6), (0.0, l - 0.6)], 18, TAU);
        });
    }
    b.at(ry(180.0) * t(0.0, 0.0, 7.15), |b| ivy(b, 6.0, 5.6, 1.8, 170));
    b.at(t(0.0, 0.0, 7.15), |b| ivy(b, -9.0, 4.2, 0.9, 80));
    b.mat("label");
    for s in [-1.0f32, 1.0] {
        for k in 0..6 {
            b.at(t(s * 2.2, 0.009, -5.5 + 2.1 * k as f32) * ry(90.0) * rx(-90.0), |b| {
                b.decal(Vec3::ZERO, vec3(1.0, 0.0, 0.0), vec3(0.0, 0.05, 0.0), label("hazard"));
            });
        }
    }
    for i in 0..3 {
        let x = -6.0 + 6.0 * i as f32;
        b.mat("rubber").tube(&[vec3(x, 5.7, 2.6), vec3(x, 4.6, 2.6)], 0.006, 4);
        b.mat("paint_green").lathe_at(vec3(x, 4.35, 2.6), &[(0.0, 0.26), (0.06, 0.26), (0.07, 0.16), (0.26, 0.0), (0.24, 0.0), (0.05, 0.13), (0.0, 0.13)], 18);
    }
    floor_litter(b, w, d, 24);
}

pub fn hospital(b: &mut B) {
    let (w, d) = (16.0f32, 12.0f32);
    shell_floors(b, w, d, 3.6, "tiles", or("plaster_ceiling_town", "plaster"), 33);
    flat_roof(b, w, d, 3.6, 0.6, "plaster", 34);
    sides(b, w, d, |b, i, len| {
        let mut holes = Vec::new();
        if i == 0 {
            holes.push(gap(1.2));
        }
        let n = (len / 2.7) as i32;
        for k in 0..n {
            let x = (k as f32 - (n - 1) as f32 * 0.5) * len / n as f32;
            if i != 0 || x.abs() > 2.4 {
                holes.push(Hole { x, w: 1.8, y0: 0.95, y1: 2.55 });
            }
        }
        Wall { len, h: 3.6, holes: &holes, out: "plaster", core: "brick", inn: "paint_peel", loss: [0.2, 0.22], step: 0.36, torn: 0.12, seed: 80 + i as u32, ..Wall::default() }.build(b);
        for (k, o) in holes.iter().enumerate().skip(usize::from(i == 0)) {
            window(b, *o, 0.2, "paint_white", [Fill::Glass, Fill::Boards, Fill::Glass, Fill::Glass, Fill::Open][(k + 2 * i) % 5]);
            // Projecting surround
            b.mat("concrete_old");
            for s in [-1.0f32, 1.0] {
                b.bx([o.x + s * 0.98 - 0.08, 0.9, 0.08], [o.x + s * 0.98 + 0.08, 2.7, 0.17], 0.01);
            }
            b.bx([o.x - 1.06, 2.55, 0.08], [o.x + 1.06, 2.7, 0.19], 0.01);
        }
        // Painted band in pieces, base
        for k in 0..(len / 1.6) as i32 {
            let x = -len * 0.5 + 0.8 + 1.6 * k as f32;
            if b.rng.f() > 0.12 {
                b.mat("paint_blue").vary().bx([x - 0.797, 2.84, 0.09], [x + 0.797, 3.12, 0.13], 0.004);
            }
        }
        if i != 0 {
            b.mat("concrete_moss").bx([-len * 0.5 - 0.05, -0.35, 0.09], [len * 0.5 + 0.05, 0.42, 0.15], 0.015);
            // Tiled dado and hand rail inside
            b.mat("tiles").bx([-len * 0.5 + 0.1, 0.0, -0.112], [len * 0.5 - 0.1, 0.8, -0.1], 0.0);
            b.mat("wood_handle").tube(&[vec3(-len * 0.5 + 0.4, 0.88, -0.17), vec3(len * 0.5 - 0.4, 0.88, -0.17)], 0.024, 8);
            for k in 0..(len / 1.8) as i32 {
                let x = -len * 0.5 + 0.8 + 1.8 * k as f32;
                b.mat("steel").tube(&[vec3(x, 0.86, -0.17), vec3(x, 0.8, -0.16), vec3(x, 0.8, -0.1)], 0.008, 5);
            }
        }
        if i % 2 == 1 {
            downpipe(b, len * 0.5 - 0.4, 0.12, 3.6);
        }
    });
    b.at(t(0.0, 0.0, 6.0), |b| {
        door_frame(b, 1.2, 2.4, 0.2, "paint_white");
        // Canopy with a broken corner
        let p = [vec2(-2.4, 0.1), vec2(2.4, 0.1), vec2(2.4, 1.0), vec2(2.05, 1.12), vec2(1.9, 1.4), vec2(1.5, 1.5), vec2(-2.4, 1.6)];
        b.at(t(0.0, 2.66, 0.0) * rx(90.0), |b| {
            b.mat("concrete_old").extrude(&p, 0.18, 0.015);
        });
        for (q, e) in [(vec3(2.2, 2.66, 1.1), vec3(0.35, -0.12, 0.3)), (vec3(1.95, 2.66, 1.3), vec3(0.3, -0.2, 0.25)), (vec3(1.7, 2.66, 1.45), vec3(0.12, -0.2, 0.4))] {
            b.mat("rust").tube(&[q, q + e * 0.6, q + e], 0.01, 4);
        }
        for s in [-1.0f32, 1.0] {
            b.mat("paint_white").cyl(vec3(s * 2.0, -0.4, 0.95), vec3(s * 2.0, 2.57, 0.95), 0.06, 0.06, 12);
            b.mat("rust").cyl(vec3(s * 2.0, -0.38, 0.95), vec3(s * 2.0, 0.1, 0.95), 0.066, 0.066, 12);
        }
        b.mat("paint_white").bx([-1.5, 2.8, 0.13], [1.5, 3.38, 0.24], 0.02);
        for x in [-1.1f32, 0.0, 1.1] {
            text(b, t(x, 3.09, 0.242), 0.24, 0.24, "cross");
        }
        b.scan_in("industrial_wall_lamp", &[], 500, ry(0.0), vec3(1.6, 2.2, 0.22), vec3(0.1, 0.16, 0.13));
    });
    // Ceiling: ducts, cables, lights, some hang
    duct(b, t(-0.5, 3.24, -1.4), 11);
    for i in 0..4 {
        for (k, z) in [-3.0f32, 1.5].iter().enumerate() {
            let hang = if (i + k) % 3 == 1 { b.rng.range(8.0, 16.0) } else { 0.0 };
            b.at(t(-6.0 + 4.0 * i as f32, 3.42, *z) * rz(hang), |b| {
                strip_light(b, t(0.0, 0.0, 0.0));
                if (i, k) == (2, 0) {
                    b.mat("glow_white").bx([-0.55, -0.093, -0.06], [0.55, -0.089, 0.06], 0.0);
                }
            });
        }
        line(b, vec3(-7.5 + 4.0 * i as f32, 3.45, 2.6), vec3(-3.6 + 4.0 * i as f32, 3.45, 2.7), if i == 1 { 0.7 } else { 0.12 }, 0.012);
    }
    // Curtain rails with torn curtains
    for x in [-5.4f32, -2.6, 2.6, 5.4] {
        b.mat("steel").tube(&[vec3(x, 2.35, -5.8), vec3(x, 2.35, -3.6)], 0.012, 6).tube(&[vec3(x, 2.35, -3.6), vec3(x, 3.48, -3.6)], 0.008, 5);
        let end = b.rng.range(0.5, 1.0);
        for flip in [false, true] {
            b.mat("linen").sheet(24, 5, vec2(1.6, 1.7), |u, v| {
                let u = if flip { 1.0 - u } else { u };
                vec3(x + 0.045 * (u * 40.0).sin() * (0.4 + v) + if flip { 0.0 } else { 0.004 }, 2.33 - v * (1.5 + 0.12 * (u * 17.0).sin()), -5.75 + u * 2.0 * end)
            });
        }
    }
    text(b, t(-7.88, 1.8, 0.0) * ry(90.0), 0.35, 0.35, "biohazard");
    text(b, t(0.0, 2.0, -5.88), 0.4, 0.4, "cross");
    // Roof plant
    b.at(t(4.2, 3.72, -2.6), |b| {
        b.scan_in("exterior_aircon_unit", &["=exterior_aircon_unit_rusted"], 700, ry(0.0), vec3(0.0, 0.5, 0.0), vec3(0.8, 0.5, 0.5));
        b.scan_in("exterior_aircon_unit", &["=exterior_aircon_unit_rusted"], 700, ry(8.0), vec3(1.9, 0.5, 0.1), vec3(0.8, 0.5, 0.5));
        duct(b, t(-3.4, 0.35, 0.0), 5);
    });
    b.mat("plaster").bx([-5.6, 3.7, -4.0], [-3.2, 5.35, -1.8], 0.02);
    b.mat("concrete_old").bx([-5.8, 5.35, -4.2], [-3.0, 5.47, -1.6], 0.02);
    b.mat("rust_dark").bx([-4.9, 3.75, -1.82], [-4.0, 5.1, -1.78], 0.01);
    b.at(ry(90.0) * t(0.0, 0.0, 8.13), |b| ivy(b, 4.6, 3.9, 1.0, 120));
    b.at(t(0.0, 0.0, 6.13), |b| ivy(b, -7.2, 3.6, 0.7, 70));
    debris_at(b, 8, 0.0, 6.5, 0.4, 0.07);
    floor_litter(b, w, d, 26);
    cage_lamp(b, t(0.0, 2.7, -5.9), "glow_red");
}

pub fn apartments(b: &mut B) {
    let (w, d, floors, fh) = (15.6f32, 11.6f32, 5usize, 3.0f32);
    b.wear = 0.0;
    let (hx, hz, top) = (w * 0.5, d * 0.5, floors as f32 * fh);
    // The corner at +x +z has come down, the upper floors most
    let solid = |p: Vec3| {
        let q = (p.x - 1.2).max(0.0) * 0.72 + (p.z + 1.5).max(0.0) * 0.6;
        // A height over the ground plan, so that nothing floats
        let limit = 20.6 - q * 1.95 + 1.7 * patch(vec2(p.x, p.z), 2.6, 5) + 0.7 * patch(vec2(p.x, p.z), 0.8, 9);
        (limit - p.y) * 0.5
    };
    b.mat("concrete_moss").bx([-hx - 0.1, -2.0, -hz - 0.1], [hx + 0.1, 0.0, hz + 0.1], 0.05);
    // Floors, with a stairwell
    let stairs = [Hole { x: -1.6, w: 2.6, y0: -4.9, y1: -0.6 }];
    for f in 1..=floors {
        let y = f as f32 * fh;
        let holes: &[Hole] = if f < floors { &stairs } else { &[] };
        // The roof went further than the floors under it
        let field = |p: Vec2| solid(vec3(p.x, y - 0.4, -p.y)) + if f == floors { -0.45 } else { 0.3 };
        b.at(t(0.0, y, 0.0) * rx(-90.0), |b| {
            b.mat("concrete_old");
            let breaks = Crust { lo: vec2(-hx + 0.05, -hz + 0.05), hi: vec2(hx - 0.05, hz - 0.05), holes, step: 1.0, back: -0.2, front: 0.0, solid: &field, both: true, hidden: None, torn: 0.0 }.build(b);
            let inner: Vec<_> = breaks.into_iter().filter(|(p, _)| p.x.abs() < hx - 0.3 && p.y.abs() < hz - 0.3).collect();
            rods(b, &inner, -0.1, 0.75, -Vec3::Z);
        });
        // What fell stays on the floor below
        for _ in 0..12 {
            let p = vec3(b.rng.range(2.0, hx - 0.4), y - fh, b.rng.range(0.0, hz - 0.4));
            if solid(p) > 0.4 && solid(p + Vec3::Y * 2.4) < 1.2 {
                let s = b.rng.range(0.12, 0.4);
                let kind = b.rng.below(3);
                b.mat(["concrete_old", "brick_old", "concrete_dark"][kind]).vary();
                crag(b, p + Vec3::Y * s * 0.3, vec3(s, s * 0.45, s * 0.8), 0.3);
            }
        }
    }
    // A slab that hangs by its rods
    b.at(t(5.3, 8.1, 2.6) * rz(-38.0) * ry(14.0), |b| {
        let p = [vec2(-1.5, -1.3), vec2(1.1, -1.5), vec2(1.7, -0.3), vec2(1.2, 1.2), vec2(-0.2, 1.6), vec2(-1.4, 1.1)];
        b.at(rx(-90.0), |b| {
            b.mat("concrete_old").extrude(&p, 0.19, 0.02);
        });
        for z in [-0.9f32, -0.3, 0.4, 0.9] {
            b.mat("rust").tube(&[vec3(-1.3, 0.0, z), vec3(-1.9, 0.15, z), vec3(-2.3, 0.6, z + 0.1)], 0.012, 4);
        }
    });
    // Inner walls
    for f in 0..floors {
        let y = f as f32 * fh;
        for (m, len, h) in [
            (t(-5.0, y, -3.2) * ry(90.0), 5.0f32, fh - 0.2),
            (t(-5.0, y, 3.4) * ry(90.0), 4.6, fh - 0.2),
            (t(1.6, y, -3.2) * ry(90.0), 5.0, fh - 0.2),
            (t(1.6, y, 3.4) * ry(90.0), 4.6, fh - 0.2),
            (t(-0.2, y, 1.0), w - 0.8, fh - 0.2),
        ] {
            let holes = if len > 6.0 { vec![Hole { x: -5.6, w: 0.95, y0: 0.0, y1: 2.1 }, Hole { x: 0.6, w: 0.95, y0: 0.0, y1: 2.1 }, Hole { x: 4.4, w: 0.95, y0: 0.0, y1: 2.1 }] } else { vec![] };
            let field = |p: Vec2| solid(m.transform_point3(p.extend(0.0))) - 0.1;
            b.at(m, |b| {
                Wall { len, h, thick: 0.14, holes: &holes, core: ["plaster_moss", "paint_peel_warm", "plaster"][(f + (len * 2.0) as usize) % 3], step: 1.3, seed: f as u32, solid: &field, ..Wall::default() }.build(b);
            });
        }
        if f + 1 < floors {
            // Stairs, seen through the windows behind them
            b.at(t(-2.75, y, 4.6), |b| {
                b.mat("concrete_old");
                for k in 0..9 {
                    b.bx([0.0, k as f32 * 0.333, -0.42 * (k + 1) as f32], [1.1, (k + 1) as f32 * 0.333, -0.42 * k as f32], 0.0);
                }
            });
        }
    }
    sides(b, w, d, |b, i, len| {
        let turn = ry(90.0 * i as f32) * t(0.0, 0.0, if i % 2 == 0 { hz } else { hx });
        let long = i % 2 == 0;
        let n = if long { 5 } else { 4 };
        let bay = len / n as f32;
        let mut holes = Vec::new();
        let mut kinds = Vec::new();
        for f in 0..floors {
            let y = f as f32 * fh;
            for k in 0..n {
                let x = (k as f32 - (n - 1) as f32 * 0.5) * bay;
                let balcony = long && f > 0 && (k == 1 || k == 3);
                let door = f == 0 && long && k == 2;
                // The gables have small windows in the middle only
                if !long && (k == 0 || k == 3) {
                    continue;
                }
                let (ww, y0, y1) = if door { (1.8, 0.0, 2.45) } else if balcony { (2.0, 0.1, 2.4) } else if long { (1.7, 0.85, 2.4) } else { (1.0, 1.0, 2.3) };
                holes.push(Hole { x, w: ww, y0: y + y0, y1: y + y1 });
                kinds.push((f, balcony, door));
            }
        }
        let field = |p: Vec2| solid(turn.transform_point3(p.extend(0.0)));
        let breaks = Wall { len, h: top, thick: 0.3, holes: &holes, out: if long { "plaster_moss" } else { "plaster" }, core: "brick_old", inn: "", loss: [0.28, 0.0], step: 0.66, torn: 0.3, seed: 11 + i as u32, solid: &field }.build(b);
        rods(b, &breaks, 0.0, 0.25, -Vec3::Y);
        for (o, &(f, balcony, door)) in holes.iter().zip(&kinds) {
            let (c, y) = (vec2(o.x, (o.y0 + o.y1) * 0.5), f as f32 * fh);
            if [vec2(-1.0, 1.4), vec2(1.0, 1.4), vec2(0.0, -1.2), vec2(0.0, 1.6)].iter().any(|&e| field(c + e) < 0.15) {
                continue;
            }
            if !door {
                let r = b.rng.f();
                let fill = if r < 0.1 { Fill::Boards } else if r < 0.72 { Fill::Glass } else if r < 0.88 { Fill::Open } else { Fill::Gone };
                window(b, *o, 0.3, ["wood_white", "wood_white", "paint_grey"][(f + i) % 3], fill);
            }
            if b.rng.f() < 0.22 {
                curtain(b, *o, -0.2);
            }
            if balcony {
                balcony_at(b, o.x, y);
            } else if !door && b.rng.f() < 0.17 {
                b.scan_in("exterior_aircon_unit", &["=exterior_aircon_unit_rusted"], 260, ry(0.0), vec3(o.x + 0.25, o.y0 - 0.42, 0.36), vec3(0.42, 0.29, 0.2));
                b.mat("rust").bx([o.x - 0.1, o.y0 - 0.74, 0.15], [o.x - 0.06, o.y0 - 0.7, 0.58], 0.0).bx([o.x + 0.54, o.y0 - 0.74, 0.15], [o.x + 0.58, o.y0 - 0.7, 0.58], 0.0);
                b.mat("rubber").tube(&[vec3(o.x - 0.1, o.y0 - 0.3, 0.3), vec3(o.x - 0.35, o.y0 - 0.2, 0.2), vec3(o.x - 0.5, o.y0 + 0.4, 0.16), vec3(o.x - 0.5, o.y0 + 1.7, 0.16)], 0.014, 4);
            }
        }
        // String courses, joints of the storeys
        for f in 1..=floors {
            let y = f as f32 * fh - 0.1;
            let m = 14;
            let at = |k: usize| -len * 0.5 - 0.02 + (len + 0.04) * k as f32 / m as f32;
            let there: Vec<bool> = (0..m).map(|k| field(vec2(at(k), y + 0.15)).min(field(vec2(at(k + 1), y + 0.15))) > 0.1 && b.rng.f() > 0.05).collect();
            b.mat("concrete_old");
            for k in (0..m).filter(|&k| there[k]) {
                let (lo, hi) = (vec3(at(k), y - 0.07, 0.1), vec3(at(k + 1), y + 0.09, if f == floors { 0.3 } else { 0.21 }));
                // Nobody sees the back in the wall and the ends between two pieces
                let ends = [k == 0 || !there[k - 1], k + 1 == m || !there[k + 1]];
                b.add(open_box(lo, hi, ends));
            }
        }
        // Parapet, in pieces
        let field = |p: Vec2| solid(turn.transform_point3(vec3(p.x, p.y + top - 0.3, 0.0))).min(0.55 + 0.75 * patch(p, 2.2, 40 + i as u32) + (0.45 - p.y));
        b.at(t(0.0, top, 0.02), |b| {
            Wall { len: len + 0.04, h: 0.85, thick: 0.26, core: "plaster_moss", step: 0.55, solid: &field, ..Wall::default() }.build(b);
        });
        // Downpipes and a cable that has come loose
        for x in [-len * 0.5 + 0.35, len * 0.5 - 0.35] {
            let mut y = 0.1;
            while y < top && field_at(&solid, turn, x, y + 1.6) {
                let off = b.rng.range(-0.015, 0.015);
                b.mat("rust").tube(&[vec3(x, y, 0.23), vec3(x + off, y + 1.5, 0.23)], 0.052, 7);
                b.mat("rust_dark").tube(&[vec3(x, y + 1.42, 0.23), vec3(x, y + 1.52, 0.23)], 0.066, 7).bx([x - 0.015, y + 0.7, 0.14], [x + 0.015, y + 0.73, 0.23], 0.0);
                y += 1.5;
                if b.rng.f() < 0.08 {
                    y += 1.5;
                }
            }
        }
        // Scum line of the flood
        b.mat("moss").bx([-len * 0.5 - 0.01, -0.1, 0.15], [len * 0.5 + 0.01, 0.55, 0.158], 0.0);
    });
    // Fire escape on the gable that stands
    b.at(ry(-90.0) * t(1.0, 0.0, hx + 0.16), |b| {
        for y in [3.0f32, 9.0] {
            b.scan("modular_fire_escape", &["platform_middle", "railing_middle"], 700, t(0.0, y, 0.0));
        }
    });
    // Roof: stair head, water tank, vents, aerials
    b.at(t(-3.6, top, -2.2), |b| {
        sides(b, 4.4, 3.6, |b, i, len| {
            let holes = [Hole { x: 0.0, w: 1.0, y0: 0.0, y1: 1.9 }];
            let field = |p: Vec2| 2.0 - p.y + 0.55 + 0.5 * patch(p, 1.4, 70 + i as u32);
            Wall { len, h: 2.2, thick: 0.22, holes: if i == 1 { &holes } else { &[] }, out: "plaster_moss", core: "brick_old", inn: "", loss: [0.35, 0.0], step: 0.5, torn: 0.27, seed: 60 + i as u32, solid: &field }.build(b);
        });
        b.mat("concrete_old").bx([-2.45, 2.1, -2.05], [2.45, 2.27, 2.05], 0.03);
    });
    b.at(t(-6.3, top, 3.3), |b| {
        b.mat("rust_dark");
        for (x, z) in [(-0.6f32, -0.6f32), (0.6, -0.6), (0.6, 0.6), (-0.6, 0.6)] {
            b.bx([x - 0.04, 0.0, z - 0.04], [x + 0.04, 0.7, z + 0.04], 0.0);
        }
        b.mat("rust").at(t(0.0, 0.68, 0.0), |b| {
            b.lathe(&[(0.0, 0.0), (0.86, 0.0), (0.88, 0.03), (0.86, 0.08), (0.86, 0.75), (0.885, 0.77), (0.86, 0.79), (0.86, 1.2), (0.6, 1.36), (0.0, 1.42)], 18, TAU);
        });
        b.cyl(vec3(0.5, 0.7, 0.5), vec3(0.5, 0.0, 0.5), 0.04, 0.04, 6);
    });
    for (x, z, h) in [(-0.4f32, -3.9f32, 1.1f32), (0.3, -3.9, 0.9), (2.2, -4.2, 0.7)] {
        b.mat("brick_old").bx([x - 0.3, top, z - 0.3], [x + 0.3, top + h, z + 0.3], 0.02);
        b.mat("rust").cyl_y([x, top + h, z], 0.12, 0.35, 8);
    }
    for (x, z, h, lean) in [(-5.2f32, -1.9f32, 1.9f32, 4.0f32), (-0.6, -1.2, 1.7, -13.0)] {
        let y = if x < -2.0 { top + 0.2 } else { top };
        b.at(t(x, y, z) * rz(lean), |b| {
            b.mat("steel_dark").cyl(Vec3::ZERO, Vec3::Y * h, 0.02, 0.015, 5);
            for k in 0..4 {
                let l = 0.5 - 0.09 * k as f32;
                b.cyl(vec3(-l, h - 0.05 - 0.17 * k as f32, 0.0), vec3(l, h - 0.05 - 0.17 * k as f32, 0.0), 0.008, 0.008, 4);
            }
        });
    }
    // Rubble where the corner went down
    for _ in 0..34 {
        let (a, r) = (b.rng.range(0.0, TAU), b.rng.range(0.2, 1.9));
        let s = b.rng.range(0.15, 0.6);
        let p = vec3(6.6 + a.cos() * r, 0.55 - r * 0.32, 5.0 + a.sin() * r);
        let m = Affine3A::from_translation(p) * ry(b.rng.range(0.0, 180.0)) * rx(b.rng.range(-35.0, 35.0));
        let kind = b.rng.below(3);
        b.mat(["concrete_old", "brick_old", "concrete_dark"][kind]).vary();
        b.at(m, |b| crag(b, Vec3::ZERO, vec3(s, s * 0.3, s * 0.7), 0.2));
    }
    b.at(t(0.0, 0.0, 5.95), |b| ivy(b, -5.6, 8.0, 1.6, 150));
    b.at(ry(180.0) * t(0.0, 0.0, 5.95), |b| ivy(b, 3.6, 6.0, 1.8, 130));
}

fn field_at(solid: &impl Fn(Vec3) -> f32, turn: Affine3A, x: f32, y: f32) -> bool {
    solid(turn.transform_point3(vec3(x, y, 0.0))) > 0.0
}

/// What is left of a curtain behind an opening.
fn curtain(b: &mut B, o: Hole, z: f32) {
    let (w, l) = (o.w * b.rng.range(0.35, 0.7), (o.y1 - o.y0) * b.rng.range(0.5, 1.0));
    let (x, k) = (o.x + if b.rng.f() < 0.5 { -o.w * 0.5 } else { o.w * 0.5 - w }, b.rng.range(0.0, 6.0));
    let kind = b.rng.below(3);
    b.mat(["linen", "linen_red", "canvas_grey"][kind]).sheet(10, 3, vec2(w * 1.4, l), |u, v| {
        vec3(x + u * w, o.y1 - v * l * (1.0 - 0.25 * (u * 5.0 + k).sin().abs()), z + 0.05 * (u * 26.0 + k).sin())
    });
}

/// Balcony of a facade at local x and floor height.
fn balcony_at(b: &mut B, x: f32, y: f32) {
    let (half, depth) = (1.3, 1.15);
    let wear = std::mem::take(&mut b.wear);
    let broken = b.rng.f() < 0.25;
    let cut = if broken { b.rng.range(0.4, 0.8) } else { 0.0 };
    b.at(t(x, y, 0.13) * rx(-90.0), |b| {
        let n = 5;
        let mut p = vec![vec2(-half, 0.0), vec2(half, 0.0)];
        p.extend((0..=n).map(|i| {
            let f = i as f32 / n as f32;
            vec2(half - 2.0 * half * f, -depth + if broken { cut * f * f + b.rng.range(0.0, 0.12) } else { 0.0 })
        }));
        p.reverse();
        b.mat("concrete_old").extrude(&p, 0.16, 0.012);
    });
    if broken {
        b.mat("rust");
        for k in 0..5 {
            let q = vec3(x - half * 0.9 + 0.3 * k as f32, y, 0.13 + depth - cut);
            let l = b.rng.range(0.3, 0.6);
            b.tube(&[q, q + vec3(0.0, 0.0, l * 0.6), q + vec3(0.05, -l * 0.5, l)], 0.01, 4);
        }
        b.wear = wear;
        return;
    }
    let z = 0.13 + depth - 0.05;
    match b.rng.below(3) {
        0 => {
            b.mat("paint_grey").bx([x - half + 0.02, y + 1.0, z - 0.025], [x + half - 0.02, y + 1.05, z + 0.025], 0.0);
            b.bx([x - half + 0.02, y + 0.14, z - 0.015], [x + half - 0.02, y + 0.17, z + 0.015], 0.0);
            for k in 0..15 {
                let q = x - half + 0.06 + 0.177 * k as f32;
                if b.rng.f() > 0.08 {
                    b.bx([q - 0.009, y + 0.1, z - 0.009], [q + 0.009, y + 1.0, z + 0.009], 0.0);
                }
            }
        }
        1 => {
            let tilt = b.rng.range(-1.5, 1.5);
            b.mat("corrugated").at(t(x, y + 0.55, z) * rz(tilt), |b| {
                b.bx([0.03 - half, -0.46, -0.012], [half - 0.03, 0.46, 0.012], 0.0);
            });
            b.mat("rust").bx([x - half + 0.02, y + 1.0, z - 0.03], [x + half - 0.02, y + 1.04, z + 0.03], 0.0);
        }
        _ => {
            b.mat("plaster_moss").bx([x - half + 0.02, y + 0.02, z - 0.05], [x + half - 0.02, y + 0.9, z + 0.04], 0.01);
            b.mat("rust").cyl(vec3(x - half + 0.05, y + 1.05, z), vec3(x + half - 0.05, y + 1.05, z), 0.022, 0.022, 6);
        }
    }
    b.mat("rust_dark");
    for s in [-1.0f32, 1.0] {
        let q = x + s * (half - 0.04);
        b.bx([q - 0.02, y + 1.0, 0.13], [q + 0.02, y + 1.04, z], 0.0).bx([q - 0.02, y, z - 0.02], [q + 0.02, y + 1.02, z + 0.02], 0.0);
        for k in 1..5 {
            let zz = 0.13 + (z - 0.13) * k as f32 / 5.0;
            b.bx([q - 0.008, y, zz - 0.008], [q + 0.008, y + 1.0, zz + 0.008], 0.0);
        }
    }
    // Things people left out there
    if b.rng.f() < 0.4 {
        line(b, vec3(x - half + 0.05, y + 1.9, 0.6), vec3(x + half - 0.05, y + 1.9, 0.6), 0.1, 0.005);
        let q = x + b.rng.range(-0.8, 0.2);
        b.mat("canvas_grey").sheet(6, 3, vec2(0.6, 0.7), |u, v| vec3(q + u * 0.6, y + 1.82 - v * (0.7 - 0.2 * (u * 4.0).sin()), 0.6 + 0.03 * (u * 9.0 + v * 3.0).sin()));
    }
    b.wear = wear;
}

