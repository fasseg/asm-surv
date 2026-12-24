//! Building pieces whose flat sides are tiling surfaces made with localpipe (`crate::surface`), with posts, plates,
//! frames and rails modelled around them. Sizes, origins and openings are those of `structures`, which goes on
//! building a tier its old way while the surfaces of that tier are missing.
//!
//! One repeat of a surface covers one module (3 m) and uvs are taken from the place in the piece, so boards run on
//! from a piece to its neighbour and from a storey to the next. Every wall ends in half a post, two of them make
//! the post that covers the joint.

use std::f32::consts::FRAC_1_SQRT_2;

use cooker::math::Placement;
use glam::{Quat, Vec2, Vec3, vec2, vec3};

use crate::mats::MatId;
use crate::mb::{B, MeshData, rx, rz, t};
use crate::{Error, Result, surface};

/// Metres one repeat of a surface covers: the width of a piece.
const MODULE: f32 = 3.0;
/// Half the thickness of a wall, and where the boards' outer and inner faces lie in it.
const HALF: f32 = 0.1;
const OUT: f32 = 0.066;
const IN: f32 = 0.038;

pub fn build(b: &mut B, shape: &str, tier: &str) -> bool {
    match tier {
        "wood" => Wood::get().is_some_and(|w| w.build(b, shape)),
        _ => false,
    }
}

/// Flat face with four corners, counter-clockwise seen from its front. `uv` is the place in the picture, in repeats.
fn quad(b: &mut B, p: [Vec3; 4], uv: impl Fn(Vec3) -> Vec2) {
    let n = (p[1] - p[0]).cross(p[3] - p[0]).normalize_or(Vec3::Y);
    let mut m = MeshData::default();
    for q in p {
        m.push(q, n, uv(q));
    }
    m.idx.extend([0, 1, 2, 0, 2, 3]);
    b.add_raw(m);
}

/// The cabin of the first tier: sawn boards on a frame of old timber.
struct Wood {
    wall: MatId,
    floor: MatId,
    roof: MatId,
    beam: MatId,
    /// The same timber, darker: the frame, and some of the planks.
    dark: MatId,
    /// Footing between the posts of a foundation; boards without it.
    stone: Option<MatId>,
}

impl Wood {
    fn get() -> Option<Self> {
        let has = ["kit_wood_wall", "kit_wood_floor", "kit_wood_roof", "kit_wood_beam"].iter().all(|n| surface::has(n));
        has.then(|| Self {
            wall: surface::mat("kit_wood_wall", MODULE, "wood"),
            floor: surface::mat("kit_wood_floor", MODULE, "wood"),
            roof: surface::mat("kit_wood_roof", MODULE, "wood"),
            beam: surface::mat("kit_wood_beam", 1.0, "wood"),
            dark: surface::tinted("kit_wood_beam_dark", "kit_wood_beam", 1.0, "wood_dark", [0.6, 0.55, 0.5]),
            stone: surface::has("kit_wood_stone").then(|| surface::mat("kit_wood_stone", MODULE, "stonework")),
        })
    }

    fn build(&self, b: &mut B, shape: &str) -> bool {
        match shape {
            "foundation" => self.foundation(b),
            "floor" => self.deck(b, 0.2),
            "wall" => self.wall(b),
            "half_wall" => self.half_wall(b),
            "doorway" => self.doorway(b),
            "window" => self.window(b),
            "door" => self.door(b),
            "roof" => self.roof(b),
            "stairs" => self.stairs(b),
            "pillar" => self.pillar(b),
            "fence" => self.fence(b),
            _ => return false,
        }
        true
    }

    /// Timber of the frame with the grain along its longest side.
    fn beam(&self, b: &mut B, lo: [f32; 3], hi: [f32; 3]) {
        let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
        b.mat_id(self.dark).plank((lo + hi) * 0.5, (hi - lo) * 0.5);
    }

    /// The timber of the next plank, tread or picket: most are pale, some dark.
    fn mixed(&self, b: &mut B) -> MatId {
        if b.rng.below(3) == 0 { self.dark } else { self.beam }
    }

    /// Boards on both sides of a rectangle of wall. Inside one sees other boards than outside.
    fn boards(&self, b: &mut B, x0: f32, x1: f32, y0: f32, y1: f32) {
        b.mat_id(self.wall);
        quad(b, [vec3(x0, y0, OUT), vec3(x1, y0, OUT), vec3(x1, y1, OUT), vec3(x0, y1, OUT)], |p| vec2(p.x, -p.y) / MODULE);
        quad(b, [vec3(x1, y0, IN), vec3(x0, y0, IN), vec3(x0, y1, IN), vec3(x1, y1, IN)], |p| vec2(p.x + 1.1, -p.y + 1.45) / MODULE);
    }

    /// Half a post at each end and the plate on top, for a wall `h` high.
    fn ends(&self, b: &mut B, h: f32) {
        for s in [-1.0f32, 1.0] {
            self.beam(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, h, HALF]);
        }
        self.beam(b, [-1.44, h - 0.1, -HALF], [1.44, h, HALF]);
    }

    /// Bottom plate from `x0` to `x1`.
    fn sill(&self, b: &mut B, x0: f32, x1: f32) {
        self.beam(b, [x0, 0.0, -HALF], [x1, 0.1, HALF]);
    }

    /// Stud of the frame, seen from inside only.
    fn stud(&self, b: &mut B, x: f32, y0: f32, y1: f32) {
        self.beam(b, [x - 0.045, y0, -HALF + 0.004], [x + 0.045, y1, IN + 0.012]);
    }

    fn wall(&self, b: &mut B) {
        self.boards(b, -1.5, 1.5, 0.0, 2.9);
        self.ends(b, 2.9);
        self.sill(b, -1.44, 1.44);
        for x in [-0.72f32, 0.0, 0.72] {
            self.stud(b, x, 0.1, 2.8);
        }
        // Brace nailed across the studs
        let lean = b.rng.below(2) as f32 * 2.0 - 1.0;
        b.mat_id(self.dark).at(t(0.0, 1.45, -HALF + 0.012) * rz(lean * 42.0), |b| {
            b.plank(Vec3::ZERO, vec3(1.78, 0.055, 0.011));
        });
    }

    fn half_wall(&self, b: &mut B) {
        self.boards(b, -1.5, 1.5, 0.0, 1.06);
        for s in [-1.0f32, 1.0] {
            self.beam(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, 1.06, HALF]);
        }
        self.sill(b, -1.44, 1.44);
        for x in [-0.72f32, 0.0, 0.72] {
            self.stud(b, x, 0.1, 1.06);
        }
        self.beam(b, [-1.5, 1.055, -0.115], [1.5, 1.105, 0.115]);
    }

    fn doorway(&self, b: &mut B) {
        self.boards(b, -1.5, -0.6, 0.0, 2.9);
        self.boards(b, 0.6, 1.5, 0.0, 2.9);
        self.boards(b, -0.6, 0.6, 2.3, 2.9);
        self.ends(b, 2.9);
        for s in [-1.0f32, 1.0] {
            self.sill(b, (s * 1.065 - 0.375).max(-1.44), (s * 1.065 + 0.375).min(1.44));
            // Jambs stand a little proud of the plates
            self.beam(b, [s * 0.645 - 0.045, 0.0, -0.108], [s * 0.645 + 0.045, 2.3, 0.108]);
            self.stud(b, s * 1.07, 0.1, 2.8);
        }
        self.beam(b, [-0.78, 2.3, -0.108], [0.78, 2.42, 0.108]);
        self.stud(b, 0.0, 2.42, 2.8);
    }

    fn window(&self, b: &mut B) {
        self.boards(b, -1.5, 1.5, 0.0, 1.0);
        self.boards(b, -1.5, 1.5, 2.2, 2.9);
        self.boards(b, -1.5, -0.7, 1.0, 2.2);
        self.boards(b, 0.7, 1.5, 1.0, 2.2);
        self.ends(b, 2.9);
        self.sill(b, -1.44, 1.44);
        for s in [-1.0f32, 1.0] {
            self.beam(b, [s * 0.74 - 0.04, 1.0, -0.106], [s * 0.74 + 0.04, 2.2, 0.106]);
            self.stud(b, s * 0.74, 0.1, 0.94);
            self.stud(b, s * 0.74, 2.28, 2.8);
        }
        self.stud(b, 0.0, 0.1, 0.94);
        self.beam(b, [-0.78, 2.2, -0.106], [0.78, 2.28, 0.106]);
        // The sill sheds water outside and is a shelf inside
        self.beam(b, [-0.84, 0.94, -0.125], [0.84, 1.0, 0.13]);
        // Bars
        self.beam(b, [-0.02, 1.0, -0.02], [0.02, 2.2, 0.02]);
        self.beam(b, [-0.7, 1.58, -0.018], [0.7, 1.62, 0.018]);
    }

    /// Planks over 3 x 3 m with their top at y = 0, on joists. `depth` is the thickness of the whole.
    fn deck(&self, b: &mut B, depth: f32) {
        b.mat_id(self.floor);
        let c = [vec3(-1.5, 0.0, 1.5), vec3(1.5, 0.0, 1.5), vec3(1.5, 0.0, -1.5), vec3(-1.5, 0.0, -1.5)];
        quad(b, c, |p| vec2(p.x, p.z) / MODULE);
        let under = -0.034;
        quad(b, [c[3], c[2], c[1], c[0]].map(|p| p + Vec3::Y * under), |p| vec2(p.x + 0.8, p.z + 1.3) / MODULE);
        for s in [-1.0f32, 1.0] {
            self.beam(b, [-1.5, -depth, s * 1.475 - 0.025], [1.5, -0.004, s * 1.475 + 0.025]);
            self.beam(b, [s * 1.475 - 0.025, -depth, -1.45], [s * 1.475 + 0.025, -0.004, 1.45]);
        }
        for x in [-0.9f32, -0.3, 0.3, 0.9] {
            self.beam(b, [x - 0.04, -depth, -1.45], [x + 0.04, under + 0.004, 1.45]);
        }
    }

    fn foundation(&self, b: &mut B) {
        self.deck(b, 0.22);
        // Posts at the corners, two neighbours make one
        for (sx, sz) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)] {
            self.beam(b, [sx * 1.42 - 0.08, -1.5, sz * 1.42 - 0.08], [sx * 1.42 + 0.08, -0.22, sz * 1.42 + 0.08]);
        }
        b.mat_id(self.stone.unwrap_or(self.wall));
        for side in 0..4 {
            b.at(crate::mb::ry(90.0 * side as f32), |b| {
                let z = 1.46;
                quad(b, [vec3(-1.34, -1.5, z), vec3(1.34, -1.5, z), vec3(1.34, -0.22, z), vec3(-1.34, -0.22, z)], |p| vec2(p.x + side as f32 * 0.75, -p.y) / MODULE);
            });
        }
    }

    fn door(&self, b: &mut B) {
        let (w, h) = (1.18f32, 2.27f32);
        let n = 6;
        let each = (w - 0.01) / n as f32;
        for i in 0..n {
            let x = 0.01 + each * i as f32;
            let (sink, short) = (b.rng.range(0.0, 0.004), b.rng.range(0.0, 0.012));
            let timber = self.mixed(b);
            b.mat_id(timber).plank(vec3(x + each * 0.5, 0.01 + (h - short) * 0.5, -sink), vec3(each * 0.5 - 0.002, (h - short) * 0.5, 0.022));
        }
        for side in [1.0f32, -1.0] {
            for y in [0.3f32, 1.95] {
                b.mat_id(self.dark).plank(vec3(w * 0.5, y, side * 0.035), vec3(w * 0.47, 0.07, 0.013));
            }
            let angle = (1.65f32 / 1.0).atan().to_degrees();
            b.at(t(w * 0.5, 1.125, side * 0.034) * rz(angle), |b| {
                b.plank(Vec3::ZERO, vec3(0.9, 0.06, 0.012));
            });
            // Strap hinges
            b.mat("iron_raw");
            for y in [0.3f32, 1.95] {
                b.cube(vec3(0.24, y, side * 0.05), vec3(0.23, 0.022, 0.003), 0.001);
                for x in [0.08, 0.24, 0.4] {
                    b.bolt(vec3(x, y, side * 0.052), Vec3::Z * side, 0.01);
                }
            }
            b.cable(&[vec3(1.05, 0.95, side * 0.03), vec3(1.05, 0.97, side * 0.085), vec3(1.05, 1.17, side * 0.085), vec3(1.05, 1.19, side * 0.03)], 0.011, 8);
        }
    }

    fn roof(&self, b: &mut B) {
        // Half length of the slope. Local frame: x across, y out of the roof, z down the slope.
        let l = 1.5 / FRAC_1_SQRT_2;
        let (top, under) = (0.078f32, 0.03f32);
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            b.mat_id(self.roof);
            let c = [vec3(-1.5, top, l), vec3(1.5, top, l), vec3(1.5, top, -l), vec3(-1.5, top, -l)];
            // The rows of one piece go on in the piece above it
            let rows = |p: Vec3| vec2(p.x / MODULE, (p.z + l) / (2.0 * l) * ROOF_REPEATS);
            quad(b, c, rows);
            // Butt ends at the eaves and the verges
            let down = Vec3::Y * (under - top);
            quad(b, [c[0] + down, c[1] + down, c[1], c[0]], |p| vec2(p.x / MODULE, 0.02 + (top - p.y) * 0.3));
            for (i, j) in [(1, 2), (3, 0)] {
                quad(b, [c[i] + down, c[j] + down, c[j], c[i]], |p| vec2((p.z + l) / MODULE, 0.02 + (top - p.y) * 0.3));
            }
            quad(b, [c[2] + down, c[3] + down, c[3], c[2]], |p| vec2(p.x / MODULE, 0.02 + (top - p.y) * 0.3));
            // Boards below, as the ceiling of the room
            b.mat_id(self.wall);
            quad(b, [c[3], c[2], c[1], c[0]].map(|p| p + down), |p| vec2(p.x + 0.4, p.z + l) / MODULE);
            for x in [-1.4f32, -0.47, 0.47, 1.4] {
                self.beam(b, [x - 0.04, -0.1, -l], [x + 0.04, under + 0.004, l]);
            }
            for z in [-l + 0.06, 0.0, l - 0.06] {
                self.beam(b, [-1.36, -0.03, z - 0.045], [1.36, under + 0.002, z + 0.045]);
            }
        });
        // Board along the low edge, closes the gap above the wall
        self.beam(b, [-1.5, -0.14, 1.37], [1.5, 0.08, 1.47]);
    }

    fn stairs(&self, b: &mut B) {
        for i in 0..10 {
            // Step i has its top at 0.3 (i + 1)
            let (y, z) = (0.3 * (i + 1) as f32, 1.35 - 0.3 * i as f32);
            let timber = self.mixed(b);
            b.mat_id(timber).rough_plank(vec3(0.0, y - 0.025, z), vec3(1.4, 0.025, 0.165), 0.12);
        }
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            for x in [-1.25f32, 0.0, 1.25] {
                self.beam(b, [x - 0.04, -0.21, -2.1], [x + 0.04, 0.03, 2.1]);
            }
        });
    }

    fn pillar(&self, b: &mut B) {
        b.mat_id(self.beam).plank(vec3(0.0, 1.45, 0.0), vec3(0.11, 1.45, 0.11));
        for y in [0.0f32, 2.74] {
            self.beam(b, [-0.15, y, -0.15], [0.15, y + 0.16, 0.15]);
        }
        b.mat("rope").wrap(vec3(0.0, 1.35, 0.0), vec3(0.0, 1.55, 0.0), 0.155, 0.012, 7);
    }

    fn fence(&self, b: &mut B) {
        for x in [-1.45f32, 0.0, 1.45] {
            self.beam(b, [x - 0.05, 0.0, -0.06], [x + 0.05, 1.45, 0.03]);
        }
        for y in [0.45f32, 1.15] {
            b.mat_id(self.dark).rough_plank(vec3(0.0, y, 0.03), vec3(1.5, 0.05, 0.016), 0.5);
        }
        for i in 0..15 {
            let x = -1.41 + 0.2 * i as f32;
            let h = b.rng.range(1.38, 1.6);
            let tilt = b.rng.range(-1.5, 1.5);
            let timber = self.mixed(b);
            b.mat_id(timber).vary().at(t(x, 0.02, 0.046) * rz(tilt), |b| {
                let w = 0.07;
                let poly = [vec2(-w, 0.0), vec2(w, 0.0), vec2(w, h - 0.12), vec2(0.0, h), vec2(-w, h - 0.12)];
                b.extrude(&poly, 0.024, 0.004);
            });
        }
    }
}

/// Repeats of the roof's picture along the slope of one piece (4.24 m).
const ROOF_REPEATS: f32 = 1.0;

/// A small house, a raised deck with stairs and a run of fence, put together as the game snaps them, in front of
/// the engine demo's camera at (0, 3, 14). Options: `--yaw=`, `--tilt=` in degrees, `--inside` leaves the front open.
pub fn base(tier: &str, options: &[&str]) -> Result<Vec<u8>> {
    let (mut yaw, mut tilt, mut inside) = (-32.0f32, 14.0f32, false);
    for o in options {
        let number = |v: &str| v.parse::<f32>().map_err(|_| Error::new(format!("bad option '{o}'")));
        match o.split_once('=') {
            Some(("--yaw", v)) => yaw = number(v)?,
            Some(("--tilt", v)) => tilt = number(v)?,
            None if *o == "--inside" => inside = true,
            _ => return Err(Error::new(format!("bad option '{o}'"))),
        }
    }
    const SHAPES: [&str; 11] = ["foundation", "floor", "wall", "half_wall", "doorway", "door", "window", "roof", "stairs", "pillar", "fence"];
    let names: Vec<String> = SHAPES.iter().map(|s| format!("{s}_{tier}")).collect();
    let set = super::build_all(&names.iter().map(String::as_str).collect::<Vec<_>>());
    if !set.missing.is_empty() {
        return Err(Error::new(format!("no tier '{tier}'")));
    }
    // (shape, place, quarter turns about y: the outside of a wall looks along +z before it is turned)
    let mut put: Vec<(&str, Vec3, f32)> = Vec::new();
    let cells = [vec3(-4.5, 0.0, -1.5), vec3(-1.5, 0.0, -1.5), vec3(-4.5, 0.0, 1.5), vec3(-1.5, 0.0, 1.5)];
    for c in cells {
        put.push(("foundation", c, 0.0));
        put.push(("roof", c + Vec3::Y * 3.0, if c.z > 0.0 { 0.0 } else { 2.0 }));
    }
    let front = if inside { vec![] } else { vec![("doorway", vec3(-4.5, 0.0, 3.0), 0.0), ("door", vec3(-5.1, 0.0, 3.0), 0.3), ("window", vec3(-1.5, 0.0, 3.0), 0.0)] };
    put.extend(front);
    put.extend([("wall", vec3(-4.5, 0.0, -3.0), 2.0), ("window", vec3(-1.5, 0.0, -3.0), 2.0)]);
    put.extend([("wall", vec3(-6.0, 0.0, -1.5), 3.0), ("window", vec3(-6.0, 0.0, 1.5), 3.0)]);
    put.extend([("wall", vec3(0.0, 0.0, -1.5), 1.0), ("wall", vec3(0.0, 0.0, 1.5), 1.0)]);
    if inside {
        put.retain(|p| !(p.0 == "roof" && p.1.z > 0.0));
    }
    // The deck beside it
    put.extend([("foundation", vec3(1.5, 0.0, -1.5), 0.0), ("foundation", vec3(1.5, 0.0, 1.5), 0.0), ("floor", vec3(1.5, 3.0, -1.5), 0.0)]);
    put.extend([("pillar", vec3(3.0, 0.0, -3.0), 0.0), ("pillar", vec3(3.0, 0.0, 0.0), 0.0), ("pillar", vec3(0.0, 0.0, 0.0), 0.0)]);
    put.extend([("stairs", vec3(1.5, 0.0, 1.5), 0.0), ("half_wall", vec3(3.0, 3.0, -1.5), 1.0), ("half_wall", vec3(1.5, 3.0, -3.0), 2.0)]);
    put.extend([("fence", vec3(4.5, 0.0, 3.0), 0.0), ("fence", vec3(6.0, 0.0, 1.5), 1.0), ("fence", vec3(6.0, 0.0, -1.5), 1.0)]);
    let view = Quat::from_rotation_x(tilt.to_radians()) * Quat::from_rotation_y(yaw.to_radians());
    let (centre, scale) = (vec3(0.6, 1.9, 0.0), 1.42);
    let places: Vec<(usize, Placement)> = put
        .iter()
        .map(|&(shape, at, turns)| {
            let model = SHAPES.iter().position(|s| *s == shape).expect("a shape of the list");
            let rotation = view * Quat::from_rotation_y(turns * std::f32::consts::FRAC_PI_2);
            let translation = view * ((at - centre) * scale) + vec3(0.0, 3.0, 0.0);
            (model, Placement { translation: translation.to_array(), rotation: rotation.normalize().to_array(), scale })
        })
        .collect();
    crate::pack::placed(&set, &places)
}
