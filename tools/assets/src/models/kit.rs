//! Building pieces whose flat sides are tiling surfaces made with localpipe (`crate::surface`), with posts, plates,
//! frames and rails modelled around them. Sizes, origins and openings are those of `structures`, which goes on
//! building a tier its old way while the surfaces of that tier are missing.
//!
//! One repeat of a surface covers one module (3 m) and uvs are taken from the place in the piece, so boards run on
//! from a piece to its neighbour and from a storey to the next. Every wall ends in half a post, two of them make
//! the post that covers the joint.

use std::f32::consts::FRAC_1_SQRT_2;

use cooker::math::Placement;
use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use crate::mats::MatId;
use crate::mb::{B, MeshData, cube_mesh, rx, ry, rz, t};
use crate::{Error, Result, surface};

mod composite;
mod concrete;
mod scrap;

/// Metres one repeat of a surface covers: the width of a piece.
const MODULE: f32 = 3.0;
/// Half the thickness of a wall, and where the boards' outer and inner faces lie in it.
const HALF: f32 = 0.1;
const OUT: f32 = 0.066;
const IN: f32 = 0.038;

pub fn build(b: &mut B, shape: &str, tier: &str) -> bool {
    match tier {
        "wood" => Wood::get().is_some_and(|w| w.build(b, shape)),
        "scrap" => scrap::Scrap::get().is_some_and(|s| s.build(b, shape)),
        "composite" => composite::Composite::get().is_some_and(|c| c.build(b, shape)),
        "concrete" => concrete::Concrete::get().is_some_and(|c| c.build(b, shape)),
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

/// Courses of a roof in its local frame (x across, y out of the roof, z down the slope): tilted strips, the lower
/// edge of each stands `lap` proud of the next one. They are those of the picture `name`, one repeat along the slope,
/// so they go on in the pieces above and beside it.
fn courses(b: &mut B, name: &str, mat: MatId, top: f32, under: f32, lap: f32) {
    let l = 1.5 / FRAC_1_SQRT_2;
    b.mat_id(mat);
    let mut butts: Vec<f32> = surface::gaps(name).iter().map(|g| g - 0.009).collect();
    if butts.is_empty() {
        butts.push(1.0);
    }
    let around: Vec<f32> = [butts[butts.len() - 1] - 1.0].into_iter().chain(butts.iter().copied()).chain([butts[0] + 1.0]).collect();
    for c in around.windows(2) {
        let (v0, v1) = (c[0].max(0.0), c[1].min(1.0));
        if v1 - v0 < 1e-4 {
            continue;
        }
        let p = |x: f32, v: f32, y: f32| vec3(x, y, (v * 2.0 - 1.0) * l);
        let y = |v: f32| top - lap * (c[1] - v) / (c[1] - c[0]);
        let uv = |p: Vec3| vec2((p.x + p.y - top) / MODULE, (p.z / l + 1.0) * 0.5);
        quad(b, [p(-1.5, v1, y(v1)), p(1.5, v1, y(v1)), p(1.5, v0, y(v0)), p(-1.5, v0, y(v0))], uv);
        // Butts, and the ends at the verges, which reach what lies below
        let foot = if v1 < 1.0 { y(v1) - lap - 0.002 } else { under };
        quad(b, [p(-1.5, v1, foot), p(1.5, v1, foot), p(1.5, v1, y(v1)), p(-1.5, v1, y(v1))], |p| vec2(p.x / MODULE, v1 - 0.004 + (y(v1) - p.y) * 0.1));
        for s in [-1.0f32, 1.0] {
            let (near, far) = if s > 0.0 { (v1, v0) } else { (v0, v1) };
            quad(b, [p(s * 1.5, near, under), p(s * 1.5, far, under), p(s * 1.5, far, y(far)), p(s * 1.5, near, y(near))], uv);
        }
    }
}

/// Body of a massive flight of stairs without its treads and risers, from `-x` to `x`: the sides, the underside and
/// the back.
fn flight(b: &mut B, x: f32, sides: MatId, under: MatId) {
    // The profile runs along -z
    let mut side = vec![vec2(-1.5, 0.0), vec2(-1.1, 0.0), vec2(1.5, 2.55), vec2(1.5, 3.0)];
    for i in (0..10).rev() {
        let (x, y) = (-1.5 + 0.3 * i as f32, 0.3 * (i + 1) as f32);
        side.push(vec2(x, y));
        if i > 0 {
            side.push(vec2(x, y - 0.3));
        }
    }
    b.mat_id(sides);
    let idx = crate::mb::triangulate(&side);
    for s in [-1.0f32, 1.0] {
        let mut m = MeshData::default();
        for p in &side {
            m.push(vec3(s * x, p.y, -p.x), Vec3::X * s, vec2(p.x * s / MODULE + 0.4, -p.y / MODULE));
        }
        m.idx.extend(idx.chunks_exact(3).flat_map(|f| if s > 0.0 { [f[0], f[1], f[2]] } else { [f[0], f[2], f[1]] }));
        b.add_raw(m);
    }
    b.mat_id(under);
    quad(b, [vec3(-x, 2.55, -1.5), vec3(x, 2.55, -1.5), vec3(x, 0.0, 1.1), vec3(-x, 0.0, 1.1)], |p| vec2(p.x, p.z * 1.4) / MODULE);
    quad(b, [vec3(x, 2.55, -1.5), vec3(-x, 2.55, -1.5), vec3(-x, 3.0, -1.5), vec3(x, 3.0, -1.5)], |p| vec2(p.x, -p.y) / MODULE);
}

/// Bar along a flight of stairs between two slanting lines, y + z = `under` and `over`, cut off level at the floor and
/// plumb at the ends of the cell. The picture's upright side runs along it, one repeat a metre.
fn slant(b: &mut B, x: [f32; 2], under: f32, over: f32) {
    // The outline runs along -z. A line above 1.5 comes in at the front and goes out at the top, others come in at the
    // floor and go out at the back
    let foot = |c: f32| if c > 1.5 { vec2(-1.5, c - 1.5) } else { vec2(-c, 0.0) };
    let head = |c: f32| if c > 1.5 { vec2(3.0 - c, 3.0) } else { vec2(1.5, c + 1.5) };
    let mut side = vec![foot(under), head(under), head(over), foot(over)];
    if under < 1.5 && over > 1.5 {
        side = vec![foot(under), head(under), vec2(1.5, 3.0), head(over), foot(over), vec2(-1.5, 0.0)];
    }
    let shift = vec2(b.rng.f(), b.rng.f());
    let uv = |p: Vec3| shift + vec2((p.y + p.z) * FRAC_1_SQRT_2 + p.x, (p.y - p.z) * FRAC_1_SQRT_2);
    let idx = crate::mb::triangulate(&side);
    let at = |p: Vec2, x: f32| vec3(x, p.y, -p.x);
    for (x, s) in [(x[0], -1.0f32), (x[1], 1.0)] {
        let mut m = MeshData::default();
        for &p in &side {
            m.push(at(p, x), Vec3::X * s, uv(at(p, x)));
        }
        m.idx.extend(idx.chunks_exact(3).flat_map(|f| if s > 0.0 { [f[0], f[1], f[2]] } else { [f[0], f[2], f[1]] }));
        b.add_raw(m);
    }
    for k in 0..side.len() {
        let (p, q) = (side[k], side[(k + 1) % side.len()]);
        quad(b, [at(p, x[1]), at(p, x[0]), at(q, x[0]), at(q, x[1])], uv);
    }
}

/// Faces of something that lies across a flight, from `-x` to `x`: its outline as (z, y), clockwise seen from -x.
/// `at` is the place in the picture of its upper front corner. The picture folds over the edges.
fn across(b: &mut B, x: f32, outline: &[Vec2], at: Vec2) {
    let (lo, hi) = outline.iter().fold((Vec2::MAX, Vec2::MIN), |(lo, hi), p| (lo.min(*p), hi.max(*p)));
    let flat = if hi.x - lo.x > hi.y - lo.y { vec2(1.0, 0.3) } else { vec2(0.3, 1.0) };
    for e in outline.windows(2) {
        let p = |x: f32, e: Vec2| vec3(x, e.y, e.x);
        quad(b, [p(-x, e[1]), p(x, e[1]), p(x, e[0]), p(-x, e[0])], |p| at + vec2(p.x, (hi - vec2(p.z, p.y)).dot(flat)) / MODULE);
    }
}

/// Height of a row of weatherboards, and where the studs behind them stand.
const ROW: f32 = 2.9 / 14.0;
const STUDS: [f32; 3] = [-0.72, 0.0, 0.72];

/// A picture of boards lying one above the other, to cut single ones out of it: every board of a piece is another
/// one, in one of a few shades.
struct Boards {
    /// The first is twice as common as the others.
    shades: Vec<MatId>,
    /// Upper edge and height of the boards in the picture, in repeats.
    bands: Vec<(f32, f32)>,
}

impl Boards {
    /// `shades`: tints of the picture.
    fn new(name: &str, like: &str, shades: &[[f32; 3]]) -> Self {
        // Half the width of a gap with its shadow
        const EDGE: f32 = 0.009;
        let g = surface::gaps(name);
        let next = |i: usize| g.get(i + 1).copied().unwrap_or_else(|| g[0] + 1.0);
        let mut bands: Vec<(f32, f32)> = (0..g.len()).map(|i| (g[i] + EDGE, next(i) - g[i] - 2.0 * EDGE)).filter(|b| b.1 > 0.03).collect();
        if bands.is_empty() {
            bands.push((0.0, 1.0));
        }
        let shades = shades.iter().enumerate().map(|(i, tint)| surface::tinted(&format!("{name}_{i}"), name, MODULE, like, *tint)).collect();
        Self { shades, bands }
    }

    /// Takes a board `wide` metres across: its material and the place of its upper left corner in the picture.
    fn pick(&self, b: &mut B, wide: f32) -> (MatId, Vec2) {
        let (top, room) = self.bands[b.rng.below(self.bands.len())];
        let spare = room - wide / MODULE;
        let v = top + spare * if spare > 0.0 { b.rng.f() } else { 0.5 };
        let shade = b.rng.below(self.shades.len() + 1).saturating_sub(1);
        (self.shades[shade], vec2(b.rng.f(), v))
    }

    /// Squared board from centre and half size, grain along its longest side.
    fn plank(&self, b: &mut B, c: Vec3, h: Vec3, bevel: f32) {
        let axis = |v: f32| (0..3).find(|&k| h[k] == v).expect("one of the three");
        let (long, thin) = (axis(h.max_element()), axis(h.min_element()));
        let wide = 3 - long - thin;
        let (mat, at) = self.pick(b, h[wide] * 2.0);
        let mut m = cube_mesh(c, h, bevel, None);
        for (p, uv) in m.pos.iter().zip(&mut m.uv) {
            let q = *p - c;
            *uv = at + vec2(q[long] + q[thin], q[wide] + h[wide] + (q[thin] + h[thin]) * 0.3) / MODULE;
        }
        m.paint.resize(m.pos.len(), Vec3::ZERO);
        b.mat_id(mat).add_raw(m);
    }

    /// Board `wide` metres across that lies across a flight, see the function of that name.
    fn across(&self, b: &mut B, x: f32, wide: f32, outline: &[Vec2]) {
        let (mat, at) = self.pick(b, wide);
        b.mat_id(mat);
        across(b, x, outline, at);
    }

    /// Lapped boards over a rectangle of wall, seen from +z. The rows lie at the same heights in every piece, so
    /// they run on behind the posts. Their ends meet on one of the studs.
    fn clad(&self, b: &mut B, x: [f32; 2], y: [f32; 2], face: f32) {
        let ([x0, x1], back) = (x, face - 0.011);
        for row in (y[0] / ROW + 0.01).floor() as i32..(y[1] / ROW - 0.01).ceil() as i32 {
            let (foot, head) = (row as f32 * ROW, (row + 1) as f32 * ROW);
            let (lo, hi) = (foot.max(y[0]), head.min(y[1]));
            let joint = STUDS[b.rng.below(STUDS.len())];
            let cut = x0 + 0.15 < joint && joint < x1 - 0.15;
            let pieces = if cut { vec![(x0, joint, 0.0), (joint, x1, 0.004)] } else { vec![(x0, x1, 0.0)] };
            for (a, e, sink) in pieces {
                let (mat, at) = self.pick(b, ROW);
                let z = |y: f32| face + 0.012 - 0.019 * (y - foot) / ROW - sink;
                let uv = |p: Vec3| at + vec2(p.x - a + z(lo) - p.z, head - p.y + (z(lo) - p.z) * 0.2) / MODULE;
                b.mat_id(mat);
                quad(b, [vec3(a, lo, z(lo)), vec3(e, lo, z(lo)), vec3(e, hi, z(hi)), vec3(a, hi, z(hi))], uv);
                quad(b, [vec3(a, lo, back), vec3(e, lo, back), vec3(e, lo, z(lo)), vec3(a, lo, z(lo))], uv);
                if cut && sink == 0.0 {
                    quad(b, [vec3(e, lo, z(lo)), vec3(e, lo, back), vec3(e, hi, back), vec3(e, hi, z(hi))], uv);
                }
            }
        }
    }
}

/// The cabin of the first tier: sawn boards on a frame of old timber.
struct Wood {
    wall: Boards,
    planks: Boards,
    /// Plain boards below the roof, not cut out: lighter than the walls and without dirt, it is dark enough up there.
    ceiling: MatId,
    roof: MatId,
    beam: MatId,
    /// The same timber, darker: the frame, and some of the planks.
    dark: MatId,
    /// Footing between the posts of a foundation; boards without it.
    stone: Option<MatId>,
}

impl Wood {
    fn get() -> Option<Self> {
        let has = ["kit_wood_wall", "kit_wood_planks", "kit_wood_roof", "kit_wood_beam"].iter().all(|n| surface::has(n));
        has.then(|| Self {
            wall: Boards::new("kit_wood_wall", "wood", &[[0.62, 0.56, 0.49], [0.4, 0.35, 0.3], [0.6, 0.46, 0.36]]),
            planks: Boards::new("kit_wood_planks", "wood", &[[0.62, 0.54, 0.46], [0.42, 0.36, 0.3]]),
            ceiling: surface::bare("kit_wood_ceiling", "kit_wood_wall", MODULE, [0.95, 0.84, 0.71]),
            roof: surface::tinted("kit_wood_roof_0", "kit_wood_roof", MODULE, "wood", [0.8, 0.74, 0.67]),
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

    /// Boards on both sides of a rectangle of wall.
    fn boards(&self, b: &mut B, x0: f32, x1: f32, y0: f32, y1: f32) {
        self.wall.clad(b, [x0, x1], [y0, y1], OUT);
        b.at(ry(180.0), |b| self.wall.clad(b, [-x1, -x0], [y0, y1], -IN));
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
        // The planks run on from piece to piece, with their ends over a joist and none quite as high as the next
        let (rows, under) = (12, -0.034);
        let wide = MODULE / rows as f32;
        for i in 0..rows {
            let z = -1.5 + wide * (i as f32 + 0.5);
            let joint = [-0.9f32, -0.3, 0.3, 0.9][(i * 2 + i / 2 + b.rng.below(2)) % 4];
            let ends = if i % 2 == 0 { vec![(-1.5, joint), (joint, 1.5)] } else { vec![(-1.5, 1.5)] };
            for (a, e) in ends {
                let sink = b.rng.range(0.0, 0.006);
                self.planks.plank(b, vec3((a + e) * 0.5, -0.017 - sink, z), vec3((e - a) * 0.5 - 0.001, 0.016, wide * 0.5 - 0.003), 0.004);
            }
        }
        let c = [vec3(-1.5, under, 1.5), vec3(1.5, under, 1.5), vec3(1.5, under, -1.5), vec3(-1.5, under, -1.5)];
        // Dark between the planks. They reach below it: they are the ceiling of the storey below, not this
        b.mat_id(self.wall.shades[1]);
        quad(b, c, |p| vec2(p.x, p.z) / MODULE);
        quad(b, [c[3], c[2], c[1], c[0]], |p| vec2(p.x + 0.8, p.z + 1.3) / MODULE);
        for s in [-1.0f32, 1.0] {
            self.beam(b, [-1.5, -depth, s * 1.475 - 0.025], [1.5, -0.004, s * 1.475 + 0.025]);
            self.beam(b, [s * 1.475 - 0.025, -depth, -1.45], [s * 1.475 + 0.025, -0.004, 1.45]);
        }
        // Joists, seen from below only
        let wear = std::mem::take(&mut b.wear);
        for x in [-0.9f32, -0.3, 0.3, 0.9] {
            self.beam(b, [x - 0.04, -depth, -1.45], [x + 0.04, under + 0.004, 1.45]);
        }
        b.wear = wear;
    }

    fn foundation(&self, b: &mut B) {
        self.deck(b, 0.22);
        // Posts at the corners, two neighbours make one
        for (sx, sz) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)] {
            self.beam(b, [sx * 1.42 - 0.08, -1.5, sz * 1.42 - 0.08], [sx * 1.42 + 0.08, -0.22, sz * 1.42 + 0.08]);
        }
        b.mat_id(self.stone.unwrap_or(self.wall.shades[1]));
        for side in 0..4 {
            b.at(crate::mb::ry(90.0 * side as f32), |b| {
                let z = 1.46;
                quad(b, [vec3(-1.34, -1.5, z), vec3(1.34, -1.5, z), vec3(1.34, -0.22, z), vec3(-1.34, -0.22, z)], |p| vec2(p.x + side as f32 * 0.75, -p.y) / MODULE);
            });
        }
    }

    fn door(&self, b: &mut B) {
        let (w, h) = (1.18f32, 2.27f32);
        // Planks of uneven width, some warped a little out of the leaf
        let edges = [0.01f32, 0.27, 0.46, 0.7, 0.93, w];
        for (i, e) in edges.windows(2).enumerate() {
            let (sink, short) = ([0.0f32, 0.005, 0.001, 0.007, 0.002][i], b.rng.range(0.0, 0.014));
            self.planks.plank(b, vec3((e[0] + e[1]) * 0.5, 0.01 + (h - short) * 0.5, -sink), vec3((e[1] - e[0]) * 0.5 - 0.003, (h - short) * 0.5, 0.022), 0.006);
        }
        for side in [1.0f32, -1.0] {
            // Ledges and a brace that carries the weight down to the hinge
            for y in [0.3f32, 1.95] {
                b.mat_id(self.dark).plank(vec3(w * 0.5, y, side * 0.036), vec3(w * 0.47, 0.085, 0.018));
            }
            let angle = (1.48f32 / 0.9).atan().to_degrees();
            b.at(t(w * 0.5, 1.125, side * 0.034) * rz(angle), |b| {
                b.plank(Vec3::ZERO, vec3(0.865, 0.065, 0.015));
            });
            // Long forged hinges, wide at the pin and narrow at the end
            b.mat("iron_raw");
            for y in [0.3f32, 1.95] {
                b.at(t(0.0, y, side * 0.056), |b| {
                    b.extrude(&[vec2(0.015, -0.034), vec2(0.66, -0.014), vec2(0.72, 0.0), vec2(0.66, 0.014), vec2(0.015, 0.034)], 0.007, 0.0015);
                });
                b.cyl(vec3(0.022, y - 0.05, side * 0.045), vec3(0.022, y + 0.05, side * 0.045), 0.012, 0.012, 8);
                for x in [0.1f32, 0.5] {
                    b.bolt(vec3(x, y, side * 0.059), Vec3::Z * side, 0.012);
                }
                // Nails through the planks
                for x in [0.8f32, 0.86, 1.02, 1.1] {
                    b.cube(vec3(x, y + if x < 0.9 { 0.04 } else { -0.035 }, side * 0.0545), vec3(0.007, 0.007, 0.002), 0.0);
                }
            }
            // Plate behind the grip
            b.cube(vec3(1.05, 1.07, side * 0.0235), vec3(0.045, 0.17, 0.004), 0.001);
            b.cable(&[vec3(1.05, 0.95, side * 0.03), vec3(1.05, 0.97, side * 0.085), vec3(1.05, 1.17, side * 0.085), vec3(1.05, 1.19, side * 0.03)], 0.011, 8);
        }
    }

    fn roof(&self, b: &mut B) {
        // Half length of the slope. Local frame: x across, y out of the roof, z down the slope.
        let l = 1.5 / FRAC_1_SQRT_2;
        let (top, under) = (0.078f32, 0.03f32);
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            courses(b, "kit_wood_roof", self.roof, top, under, 0.026);
            // Boards below, as the ceiling of the room
            b.mat_id(self.ceiling);
            let c = [vec3(-1.5, under, l), vec3(1.5, under, l), vec3(1.5, under, -l), vec3(-1.5, under, -l)];
            quad(b, [c[3], c[2], c[1], c[0]], |p| vec2(p.x + 0.4, p.z + l) / MODULE);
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

    /// Steps let into two wide strings, closed with risers, on a carriage in the middle. Treads end where the next
    /// riser stands, so from below it is as whole as from above.
    fn stairs(&self, b: &mut B) {
        const X: f32 = 1.35;
        const THICK: f32 = 0.044;
        // How far a tread reaches over the riser below it
        const NOSE: f32 = 0.03;
        for i in 0..10 {
            // Step i has its top at 0.3 (i + 1)
            let (y, z) = (0.3 * (i + 1) as f32, 1.5 - 0.3 * i as f32);
            // Two boards a tread, the front one worn lower
            let (dip, gap) = (b.rng.range(0.002, 0.008), b.rng.range(0.004, 0.01));
            let (joint, back) = (z - b.rng.range(0.16, 0.2), z - if i < 9 { 0.306 + NOSE } else { 0.295 });
            let (top, under) = (y - dip, y - THICK);
            let edge = 0.007;
            let front = [vec2(joint, top), vec2(z - edge, top), vec2(z, top - edge), vec2(z, under), vec2(joint, under), vec2(joint, top)];
            self.planks.across(b, X, 0.2, &front);
            // The back one reaches below it, no light comes through the gap
            self.planks.across(b, X, 0.2, &[vec2(back, y), vec2(joint - gap, y), vec2(joint + 0.012, under - 0.001), vec2(back, under)]);
            // Risers are boards of the walls, all in one shade: each shade is a draw
            let (face, foot) = (z - NOSE - b.rng.range(0.0, 0.005), y - 0.3);
            let (back, low) = (z - NOSE - 0.022, (foot - THICK).max(0.0));
            let (_, at) = self.wall.pick(b, 0.27);
            b.mat_id(self.wall.shades[0]);
            across(b, X, &[vec2(face, under), vec2(face, foot)], at);
            across(b, X, &[vec2(face, low), vec2(back, low), vec2(back, under)], at);
        }
        // Cut level on the floor below and plumb against the one above
        for s in [-1.0f32, 1.0] {
            self.string(b, [s * 1.366 - 0.022, s * 1.366 + 0.022], 1.36, 1.825);
            // Ends of the treads, driven through the string
            for i in 0..10 {
                let (y, z) = (0.3 * (i + 1) as f32 - THICK * 0.5, 1.4 - 0.3 * i as f32 + b.rng.range(-0.01, 0.01));
                let end = [vec2(-0.05, -0.018), vec2(0.05, -0.018), vec2(0.05, 0.018), vec2(-0.05, 0.018)];
                let at = |p: Vec2, x: f32| vec3(s * x, y + p.y, z - s * p.x);
                let shift = b.rng.f();
                quad(b, end.map(|p| at(p, 1.4)), |p| vec2(shift + p.z, p.y));
                for k in 0..4 {
                    let (p, q) = (end[k], end[(k + 1) % 4]);
                    quad(b, [at(p, 1.386), at(q, 1.386), at(q, 1.4), at(p, 1.4)], |p| vec2(shift + p.z + p.y, p.x));
                }
            }
        }
        self.string(b, [-0.04, 0.04], 1.17, 1.42);
    }

    /// Timber along a flight between two slanting lines, y + z = `under` and `over`, cut off at the storey's ends.
    fn string(&self, b: &mut B, x: [f32; 2], under: f32, over: f32) {
        b.mat_id(self.dark);
        slant(b, x, under, over);
    }

    fn pillar(&self, b: &mut B) {
        // Four posts bound together, on a stone and under a cap of two timbers
        for (i, (sx, sz)) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)].into_iter().enumerate() {
            let top = 2.68 - [0.0f32, 0.006, 0.003, 0.0][i];
            b.mat_id(if i == 1 { self.beam } else { self.dark });
            b.plank(vec3(sx * 0.056, (top + 0.3) * 0.5, sz * 0.056), vec3(0.053, (top - 0.3) * 0.5, 0.053));
        }
        if let Some(stone) = self.stone {
            b.mat_id(stone).cube(vec3(0.0, 0.16, 0.0), vec3(0.17, 0.16, 0.17), 0.03);
        } else {
            self.beam(b, [-0.15, 0.0, -0.15], [0.15, 0.32, 0.15]);
        }
        self.beam(b, [-0.17, 2.66, -0.12], [0.17, 2.79, 0.12]);
        self.beam(b, [-0.12, 2.78, -0.17], [0.12, 2.9, 0.17]);
        b.mat("iron_raw");
        for y in [0.55f32, 2.4] {
            b.cube(vec3(0.0, y, 0.0), vec3(0.115, 0.025, 0.115), 0.003);
            for d in [Vec3::X, -Vec3::X, Vec3::Z, -Vec3::Z] {
                b.bolt(d * 0.115 + Vec3::Y * y, d, 0.014);
            }
        }
    }

    fn fence(&self, b: &mut B) {
        for x in [-1.45f32, 0.0, 1.45] {
            self.beam(b, [x - 0.05, 0.0, -0.07], [x + 0.05, 1.5, 0.014]);
        }
        for y in [0.4f32, 1.12] {
            b.mat_id(self.dark).rough_plank(vec3(0.0, y, 0.024), vec3(1.5, 0.055, 0.016), 0.4);
        }
        // Boards of any width that was at hand, close together, one of them broken off
        let mut x = -1.49;
        let broken = 3 + b.rng.below(6);
        for i in 0..20 {
            let w = b.rng.range(0.11, 0.23).min(1.49 - x);
            if w < 0.06 {
                break;
            }
            let tilt = b.rng.range(-1.2, 1.2);
            let h = if i == broken { 0.78 } else { b.rng.range(1.36, 1.58) };
            let (l, r) = (b.rng.range(0.0, 0.09), b.rng.range(0.0, 0.09));
            let (mat, at) = self.planks.pick(b, w);
            // Drawn lying, where the picture has it, then stood up
            let (u, v) = (at.x * MODULE, at.y * MODULE);
            let mut poly = vec![vec2(u, v), vec2(u + h - r, v)];
            if i == broken {
                poly.extend([vec2(u + h - 0.14, v + w * 0.3), vec2(u + h + 0.07, v + w * 0.45), vec2(u + h - 0.08, v + w * 0.7)]);
            }
            poly.extend([vec2(u + h - l, v + w), vec2(u, v + w)]);
            b.mat_id(mat).at(t(x + w, 0.015, 0.051) * rz(90.0 + tilt) * t(-u, -v, 0.0), |b| {
                b.extrude(&poly, 0.022, 0.0);
            });
            x += w + b.rng.range(0.004, 0.03);
        }
    }
}

/// A small house, a raised deck with stairs and a run of fence, put together as the game snaps them, in front of
/// the engine demo's camera at (0, 3, 14). Options: `--yaw=`, `--tilt=` in degrees, `--inside` leaves the front open.
/// `--room=floor` and `--room=roof` close the house under that ceiling and look at it from inside, as a player does:
/// with `--lights 0 --fx 3 --sun 319 35` the demo lights it by nothing but daylight through the openings.
/// `--row=wall` is five copies of a piece side by side, `--stairs` a flight between two floors with pillars beside it;
/// `--zoom=` brings those closer.
pub fn base(tier: &str, options: &[&str]) -> Result<Vec<u8>> {
    let (mut yaw, mut tilt, mut inside, mut room) = (-32.0f32, 14.0f32, false, None);
    let (mut row, mut stairs, mut zoom) = (None, false, 1.42f32);
    for o in options {
        let number = |v: &str| v.parse::<f32>().map_err(|_| Error::new(format!("bad option '{o}'")));
        match o.split_once('=') {
            Some(("--yaw", v)) => yaw = number(v)?,
            Some(("--tilt", v)) => tilt = number(v)?,
            Some(("--zoom", v)) => zoom = number(v)?,
            Some(("--row", v)) => row = Some(v),
            None if *o == "--stairs" => stairs = true,
            Some(("--room", v @ ("floor" | "roof"))) => room = Some(v),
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
    for m in &set.models {
        let (lo, hi) = m.bounds();
        println!("{:24} {:6} tris {:2} parts  {lo:.2} .. {hi:.2}", m.name, m.triangles(), m.parts.len());
    }
    println!("{:.1} MiB of textures", crate::pack::texture_list(&set)?.iter().map(|t| t.0 as f64).sum::<f64>() / 1048576.0);
    // (shape, place, quarter turns about y: the outside of a wall looks along +z before it is turned)
    let mut put: Vec<(&str, Vec3, f32)> = Vec::new();
    let cells = [vec3(-4.5, 0.0, -1.5), vec3(-1.5, 0.0, -1.5), vec3(-4.5, 0.0, 1.5), vec3(-1.5, 0.0, 1.5)];
    for c in cells {
        put.push(("foundation", c, 0.0));
        put.push((room.unwrap_or("roof"), c + Vec3::Y * 3.0, if c.z > 0.0 { 0.0 } else { 2.0 }));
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
    let mut middle = vec3(0.6, 1.9, 0.0);
    if let Some(name) = row {
        let shape = SHAPES.iter().find(|s| **s == name).ok_or_else(|| Error::new(format!("no piece '{name}'")))?;
        put = (-2..=2).map(|i| (*shape, vec3(3.0 * i as f32, 0.0, 0.0), 0.0)).collect();
        middle = Vec3::Y * 1.45;
    } else if stairs {
        put = [(0.0f32, 0.0f32), (3.0, 0.0), (0.0, -3.0), (3.0, -3.0)].map(|(x, z)| ("foundation", vec3(x, 0.0, z), 0.0)).to_vec();
        put.extend([(3.0f32, 0.0f32), (0.0, -3.0), (3.0, -3.0)].map(|(x, z)| ("floor", vec3(x, 3.0, z), 0.0)));
        put.extend([(1.5f32, 1.5f32), (4.5, 1.5), (4.5, -1.5), (1.5, -1.5)].map(|(x, z)| ("pillar", vec3(x, 0.0, z), 0.0)));
        put.extend([("stairs", Vec3::ZERO, 0.0), ("wall", vec3(0.0, 0.0, -4.5), 0.0), ("wall", vec3(3.0, 0.0, -4.5), 0.0)]);
        middle = vec3(0.9, 1.6, -0.6);
    }
    let view = Quat::from_rotation_x(tilt.to_radians()) * Quat::from_rotation_y(yaw.to_radians());
    // What the view turns about, where that is in the scene, and the scale. In a room it is the player's eye.
    let (centre, to, scale) = match room {
        Some(_) => (vec3(-0.6, 1.7, 2.4), vec3(0.0, 3.0, 14.0), 1.0),
        None => (middle, vec3(0.0, 3.0, 0.0), zoom),
    };
    let places: Vec<(usize, Placement)> = put
        .iter()
        .map(|&(shape, at, turns)| {
            let model = SHAPES.iter().position(|s| *s == shape).expect("a shape of the list");
            let rotation = view * Quat::from_rotation_y(turns * std::f32::consts::FRAC_PI_2);
            let translation = view * ((at - centre) * scale) + to;
            (model, Placement { translation: translation.to_array(), rotation: rotation.normalize().to_array(), scale })
        })
        .collect();
    crate::pack::placed(&set, &places)
}
