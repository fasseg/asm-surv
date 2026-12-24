//! The shelter of the third tier: a cast frame with walls poured lift by lift into it, from whatever cement was left.
//! Edges are chipped, and where a corner has broken off its gravel and reinforcement show.

use super::*;
use crate::texgen::label;

/// Face of the poured wall, behind that of the frame.
const FACE: f32 = 0.076;
/// Height of a lift, and how far the formwork of each stood out: the same in every piece, so the joints run on.
const LIFT: f32 = 2.9 / 6.0;
const PROUD: [f32; 6] = [0.0, 0.007, 0.002, 0.008, 0.001, 0.006];
/// First joint between two lifts in the picture and their distance, in repeats.
const JOINT: f32 = 0.1475;
const JOINTS: f32 = 0.1672;
/// Where the picture of the frame is plain, and where its band of bare gravel lies, in repeats from the top.
const PLAIN: [f32; 2] = [0.03, 0.72];
const GRAVEL: [f32; 2] = [0.84, 0.9];

pub struct Concrete {
    wall: MatId,
    floor: MatId,
    felt: MatId,
    frame: MatId,
    /// Rusty reinforcement: the picture of the frame in brown.
    rebar: MatId,
    /// The wall's picture without dirt: undersides keep their few triangles, and are dark enough.
    ceiling: MatId,
}

/// A corner broken off an edge. `edge` points from the middle of the bar to it, `at` is the place along the bar.
struct Chip {
    edge: [f32; 3],
    at: f32,
    len: f32,
    deep: f32,
}

fn chip(edge: [f32; 3], at: f32, len: f32, deep: f32) -> Chip {
    Chip { edge, at, len, deep }
}

impl Concrete {
    pub fn get() -> Option<Self> {
        let has = ["kit_concrete_wall", "kit_concrete_floor", "kit_concrete_roof", "kit_concrete_beam"].iter().all(|n| surface::has(n));
        has.then(|| Self {
            wall: surface::mat("kit_concrete_wall", MODULE, "concrete"),
            floor: surface::mat("kit_concrete_floor", MODULE, "concrete"),
            felt: surface::mat("kit_concrete_roof", MODULE, "asphalt"),
            frame: surface::mat("kit_concrete_beam", 1.0, "concrete"),
            rebar: surface::bare("kit_concrete_rebar", "kit_concrete_beam", 1.0, [0.5, 0.25, 0.14]),
            ceiling: surface::bare("kit_concrete_ceiling", "kit_concrete_wall", MODULE, [0.85; 3]),
        })
    }

    pub fn build(&self, b: &mut B, shape: &str) -> bool {
        match shape {
            "foundation" => self.foundation(b),
            "floor" => self.floor(b),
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

    /// Bar of the frame: a box with bevelled edges, from which the chips are missing.
    fn bar(&self, b: &mut B, lo: [f32; 3], hi: [f32; 3], chips: &[Chip]) {
        self.cast(b, self.frame, lo, hi, chips);
    }

    /// The same with the picture `mat` on its flat sides.
    fn cast(&self, b: &mut B, mat: MatId, lo: [f32; 3], hi: [f32; 3], chips: &[Chip]) {
        const EDGE: f32 = 0.007;
        let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
        let (c, h) = ((lo + hi) * 0.5, (hi - lo) * 0.5);
        let long = (0..3).max_by(|&i, &k| h[i].total_cmp(&h[k])).expect("three sides");
        let (e1, e2) = ((long + 1) % 3, (long + 2) % 3);
        let room = h[e1].min(h[e2]) * 0.9;
        // Corners counter-clockwise, seen against the long axis
        const CORNERS: [(f32, f32); 4] = [(1.0, 1.0), (-1.0, 1.0), (-1.0, -1.0), (1.0, -1.0)];
        let len = h[long] * 2.0;
        let mut stops = vec![0.0, len];
        // Outline of a break: places along it from -0.5 to 0.5, and how deep it is there. Every other one is mirrored.
        const BREAK: [(f32, f32); 6] = [(-0.5, 0.0), (-0.41, 0.62), (-0.16, 1.0), (0.05, 0.55), (0.3, 0.74), (0.5, 0.0)];
        let turned = |k: &Chip| if (k.at * 100.0) as i32 % 2 == 0 { 1.0f32 } else { -1.0 };
        for k in chips {
            stops.extend(BREAK.map(|(f, _)| (k.at + f * turned(k) * k.len).clamp(0.0, len)));
        }
        stops.sort_by(f32::total_cmp);
        stops.dedup_by(|a, b| (*a - *b).abs() < 0.004);
        let on = |corner: usize, k: &Chip| k.edge[e1] * CORNERS[corner].0 > 0.0 && k.edge[e2] * CORNERS[corner].1 > 0.0;
        let whole = |corner: usize| !chips.iter().any(|k| on(corner, k));
        let cut = |corner: usize, s: f32| {
            let gone = chips.iter().filter(|k| on(corner, k)).map(|k| {
                let d = (s - k.at) / k.len * turned(k);
                let part = BREAK.windows(2).find(|w| (w[0].0..=w[1].0).contains(&d));
                k.deep * part.map_or(0.0, |w| w[0].1 + (w[1].1 - w[0].1) * (d - w[0].0) / (w[1].0 - w[0].0))
            });
            gone.fold(EDGE, f32::max).min(room)
        };
        let ring = |s: f32| -> [Vec3; 8] {
            let mut r = [Vec3::ZERO; 8];
            for (i, &(s1, s2)) in CORNERS.iter().enumerate() {
                let gone = cut(i, s);
                let (on1, on2) = ((h[e1], h[e2] - gone), (h[e1] - gone, h[e2]));
                // The edge runs from the side it comes from to the next one
                let (first, last) = if i % 2 == 0 { (on1, on2) } else { (on2, on1) };
                for (k, (x, y)) in [first, last].into_iter().enumerate() {
                    let mut p = Vec3::ZERO;
                    (p[e1], p[e2], p[long]) = (x * s1, y * s2, s - h[long]);
                    r[i * 2 + k] = c + p;
                }
            }
            r
        };
        let tile = crate::mats::Mat::get(mat).tile;
        let across = h[e1].max(h[e2]) * 2.0 / tile;
        // A slab lies within one lift of the wall's picture
        let from = if mat == self.wall { JOINT + JOINTS * b.rng.below(6) as f32 + 0.004 } else { PLAIN[0] + (PLAIN[1] - PLAIN[0] - across).max(0.0) * b.rng.f() };
        let u0 = b.rng.f();
        let rings: Vec<[Vec3; 8]> = stops.iter().map(|&s| ring(s)).collect();
        for i in 0..rings.len() - 1 {
            for j in 0..8 {
                let k = (j + 1) % 8;
                // Sides without a break are one face from end to end
                let plain = whole(j / 2) && whole(k / 2);
                if plain && i > 0 {
                    continue;
                }
                let w = [&rings[i], &rings[if plain { rings.len() - 1 } else { i + 1 }]];
                let p = [w[0][j], w[0][k], w[1][k], w[1][j]];
                if j % 2 == 1 {
                    b.mat_id(mat);
                    let side = if (j / 2) % 2 == 0 { e1 } else { e2 };
                    quad(b, p, |q| vec2(u0 + (q[long] - lo[long]) / tile + j as f32 * 0.17, from + (q[side] - lo[side]) / tile));
                } else {
                    b.mat_id(self.frame);
                    let open = cut(j / 2, stops[i]).max(cut(j / 2, stops[i + 1])) > 0.02;
                    let band = if open { GRAVEL } else { [PLAIN[0], PLAIN[0] + 0.01] };
                    let first = [w[0][j], w[1][j]];
                    quad(b, p, |q| vec2(u0 + q[long] - lo[long], if first.contains(&q) { band[0] } else { band[1] }));
                }
            }
        }
        b.mat_id(mat);
        for (r, up) in [(&rings[0], false), (&rings[rings.len() - 1], true)] {
            let uv = |q: Vec3| vec2(u0 + (q[e1] - lo[e1]) / tile, from + (q[e2] - lo[e2]) / tile);
            for q in [[0, 1, 2, 3], [0, 3, 4, 7], [4, 5, 6, 7]] {
                let q = if up { q } else { [q[3], q[2], q[1], q[0]] };
                quad(b, q.map(|i| r[i]), uv);
            }
        }
    }

    /// Reinforcement bar.
    fn iron(&self, b: &mut B, points: &[Vec3]) {
        b.mat_id(self.rebar).tube(points, 0.008, 4);
    }

    /// Poured wall over a rectangle, seen from +z, one lift above the other. `u`: shift of the picture, in repeats.
    fn lifts(&self, b: &mut B, x: [f32; 2], y: [f32; 2], face: f32, u: f32) {
        b.mat_id(self.wall);
        let row = |i: i32| face - 0.008 + PROUD[i.rem_euclid(6) as usize];
        let rows = (y[0] / LIFT + 0.01).floor() as i32..(y[1] / LIFT - 0.01).ceil() as i32;
        for i in rows.clone() {
            let head = (i + 1) as f32 * LIFT;
            let (lo, hi) = ((i as f32 * LIFT).max(y[0]), head.min(y[1]));
            let top = JOINT + JOINTS * (5 - i).rem_euclid(6) as f32 + 0.002;
            let z = row(i);
            let uv = |p: Vec3| vec2(p.x / MODULE + u, top + (head - p.y + z - p.z) / MODULE);
            quad(b, [vec3(x[0], lo, z), vec3(x[1], lo, z), vec3(x[1], hi, z), vec3(x[0], hi, z)], uv);
            if i + 1 < rows.end {
                let above = row(i + 1);
                let (a, c) = if above > z { (above, z) } else { (z, above) };
                let mut p = [vec3(x[0], hi, c), vec3(x[1], hi, c), vec3(x[1], hi, a), vec3(x[0], hi, a)];
                if above < z {
                    p.reverse();
                }
                quad(b, p, uv);
            }
        }
    }

    /// Both sides of a rectangle of wall. The rust of the picture runs down in the middle and beside the posts.
    fn skin(&self, b: &mut B, x0: f32, x1: f32, y0: f32, y1: f32) {
        self.lifts(b, [x0, x1], [y0, y1], FACE, 0.392);
        b.at(ry(180.0), |b| self.lifts(b, [-x1, -x0], [y0, y1], FACE, 0.62));
    }

    /// Holes that the ties of the formwork left, seen from +z.
    fn ties(&self, b: &mut B, holes: &[(f32, f32)], face: f32) {
        b.mat("rubber");
        for &(x, y) in holes {
            let mut m = MeshData::default();
            for i in 0..8 {
                let a = std::f32::consts::FRAC_PI_4 * i as f32;
                m.push(vec3(x + 0.015 * a.cos(), y + 0.015 * a.sin(), face + 0.002), Vec3::Z, vec2(a.cos(), a.sin()));
            }
            m.idx.extend((1..7).flat_map(|i| [0, i, i + 1]));
            b.add_raw(m);
        }
    }

    /// Half a post at each end, `h` high. The chips are at the edges towards the wall.
    fn posts(&self, b: &mut B, h: f32) {
        for s in [-1.0f32, 1.0] {
            let foot = if s > 0.0 { 0.28f32 } else { 0.9 };
            let low = chip([-s, 0.0, s], foot.min(h * 0.6), 0.34, 0.05);
            let high = chip([-s, 0.0, -s], h * 0.62, 0.22, 0.04);
            self.bar(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, h, HALF], &[low, high]);
        }
    }

    fn wall(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 2.9);
        self.posts(b, 2.9);
        // Ring beam, with a piece broken off its lower edge, and the footing
        self.bar(b, [-1.44, 2.7, -HALF], [1.44, 2.9, HALF], &[chip([0.0, -1.0, 1.0], 2.2, 0.62, 0.085), chip([0.0, -1.0, -1.0], 0.5, 0.4, 0.06)]);
        self.iron(b, &[vec3(0.35, 2.735, 0.06), vec3(0.62, 2.722, 0.068), vec3(0.84, 2.728, 0.066), vec3(1.15, 2.735, 0.06)]);
        self.iron(b, &[vec3(0.7, 2.79, 0.075), vec3(0.7, 2.74, 0.078), vec3(0.7, 2.715, 0.05)]);
        self.bar(b, [-1.44, 0.0, -HALF], [1.44, 0.13, HALF], &[chip([0.0, 1.0, 1.0], 0.8, 0.5, 0.05), chip([0.0, 1.0, -1.0], 2.1, 0.4, 0.045)]);
        let holes = [(-1.05, 0.72), (-0.35, 0.72), (0.35, 0.72), (1.05, 0.72), (-1.05, 2.17), (-0.35, 2.17), (0.35, 2.17), (1.05, 2.17)];
        self.ties(b, &holes, FACE);
        b.at(ry(180.0), |b| self.ties(b, &holes, FACE));
    }

    fn half_wall(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 1.0);
        self.posts(b, 0.99);
        self.bar(b, [-1.44, 0.0, -HALF], [1.44, 0.13, HALF], &[chip([0.0, 1.0, 1.0], 0.8, 0.5, 0.05)]);
        let holes = [(-1.05, 0.72), (-0.35, 0.72), (0.35, 0.72), (1.05, 0.72)];
        self.ties(b, &holes, FACE);
        b.at(ry(180.0), |b| self.ties(b, &holes, FACE));
        // Coping, shot at or run into
        self.bar(b, [-1.5, 0.98, -0.115], [1.5, 1.105, 0.115], &[chip([0.0, 1.0, 1.0], 0.95, 0.5, 0.075), chip([0.0, 1.0, -1.0], 2.2, 0.36, 0.06), chip([0.0, -1.0, 1.0], 2.3, 0.3, 0.04)]);
        self.iron(b, &[vec3(-0.85, 1.07, 0.08), vec3(-0.65, 1.08, 0.088), vec3(-0.5, 1.076, 0.086), vec3(-0.25, 1.07, 0.08)]);
    }

    fn doorway(&self, b: &mut B) {
        self.skin(b, -1.5, -0.6, 0.0, 2.9);
        self.skin(b, 0.6, 1.5, 0.0, 2.9);
        self.skin(b, -0.6, 0.6, 2.3, 2.9);
        self.posts(b, 2.9);
        self.bar(b, [-1.44, 2.7, -HALF], [1.44, 2.9, HALF], &[chip([0.0, -1.0, 1.0], 2.4, 0.5, 0.07)]);
        self.iron(b, &[vec3(0.7, 2.735, 0.06), vec3(0.9, 2.722, 0.068), vec3(1.0, 2.728, 0.066), vec3(1.25, 2.735, 0.06)]);
        for s in [-1.0f32, 1.0] {
            // Jambs stand a little proud of the frame
            let knocks = [chip([s, 0.0, s], 0.5 + 0.35 * s, 0.4, 0.05), chip([s, 0.0, -s], 1.5, 0.3, 0.045)];
            self.bar(b, [s * 0.66 - 0.06, 0.0, -0.108], [s * 0.66 + 0.06, 2.3, 0.108], &knocks);
            self.bar(b, [s * 1.08 - 0.36, 0.0, -HALF], [s * 1.08 + 0.36, 0.13, HALF], &[chip([0.0, 1.0, s], 0.3, 0.3, 0.045)]);
        }
        self.bar(b, [-0.8, 2.3, -0.108], [0.8, 2.48, 0.108], &[chip([0.0, 1.0, 1.0], 0.3, 0.36, 0.05), chip([0.0, 1.0, -1.0], 1.2, 0.3, 0.05)]);
        let holes = [(-1.08, 0.72), (1.08, 0.72), (-1.08, 2.17), (1.08, 2.17)];
        self.ties(b, &holes, FACE);
        b.at(ry(180.0), |b| self.ties(b, &holes, FACE));
    }

    fn window(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 1.0);
        self.skin(b, -1.5, 1.5, 2.2, 2.9);
        self.skin(b, -1.5, -0.7, 1.0, 2.2);
        self.skin(b, 0.7, 1.5, 1.0, 2.2);
        self.posts(b, 2.9);
        self.bar(b, [-1.44, 2.7, -HALF], [1.44, 2.9, HALF], &[chip([0.0, -1.0, 1.0], 0.55, 0.5, 0.07), chip([0.0, -1.0, -1.0], 0.9, 0.4, 0.06)]);
        self.bar(b, [-1.44, 0.0, -HALF], [1.44, 0.13, HALF], &[chip([0.0, 1.0, 1.0], 2.2, 0.5, 0.05)]);
        for s in [-1.0f32, 1.0] {
            self.bar(b, [s * 0.75 - 0.05, 1.0, -0.106], [s * 0.75 + 0.05, 2.2, 0.106], &[]);
        }
        self.bar(b, [-0.8, 2.2, -0.106], [0.8, 2.34, 0.106], &[chip([0.0, 1.0, -1.0], 1.2, 0.3, 0.05)]);
        // The sill sheds water outside and is a shelf inside
        self.bar(b, [-0.86, 0.9, -0.135], [0.86, 1.0, 0.135], &[chip([0.0, 1.0, 1.0], 1.35, 0.3, 0.05), chip([0.0, 1.0, -1.0], 0.4, 0.26, 0.04)]);
        // Reinforcement cast into the opening
        b.mat_id(self.rebar);
        for x in [-0.42f32, -0.14, 0.14, 0.42] {
            b.cyl(vec3(x, 1.0, 0.0), vec3(x, 2.2, 0.0), 0.012, 0.012, 6);
        }
        for y in [1.4f32, 1.8] {
            b.cyl(vec3(-0.7, y, 0.014), vec3(0.7, y, 0.014), 0.012, 0.012, 6);
        }
        // Steel shutters, folded back against the wall
        for s in [-1.0f32, 1.0] {
            b.at(t(s * 0.8, 1.6, 0.1), |b| {
                b.mat("paint_grey").vary();
                b.cube(vec3(s * 0.32, 0.0, 0.004), vec3(0.3, 0.6, 0.004), 0.0);
                for x in [0.045f32, 0.595] {
                    b.cube(vec3(s * x, 0.0, 0.014), vec3(0.025, 0.6, 0.008), 0.002);
                }
                for y in [-0.575f32, 0.0, 0.575] {
                    b.cube(vec3(s * 0.32, y, 0.013), vec3(0.25, 0.025, 0.007), 0.0);
                }
                b.mat_id(self.rebar);
                for y in [-0.4f32, 0.4] {
                    b.cyl(vec3(s * 0.008, y - 0.06, 0.012), vec3(s * 0.008, y + 0.06, 0.012), 0.014, 0.014, 6);
                }
            });
        }
        let holes = [(-1.05, 0.72), (-0.35, 0.72), (0.35, 0.72), (1.05, 0.72)];
        self.ties(b, &holes, FACE);
        b.at(ry(180.0), |b| self.ties(b, &holes, FACE));
    }

    /// Slab over 3 x 3 m with its top at y = 0 on ribs.
    fn floor(&self, b: &mut B) {
        self.slab(b);
        let (deep, up) = (-0.2, -0.12);
        b.mat_id(self.ceiling);
        quad(b, [vec3(-1.4, up, -1.4), vec3(1.4, up, -1.4), vec3(1.4, up, 1.4), vec3(-1.4, up, 1.4)], |p| vec2(p.x, p.z) / MODULE);
        let uv = |p: Vec3| vec2(p.x, 1.7 - p.z - p.y) / MODULE;
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                quad(b, [vec3(-1.4, deep, 1.4), vec3(1.4, deep, 1.4), vec3(1.5, deep, 1.5), vec3(-1.5, deep, 1.5)], uv);
                quad(b, [vec3(1.4, deep, 1.4), vec3(-1.4, deep, 1.4), vec3(-1.36, up, 1.36), vec3(1.36, up, 1.36)], uv);
            });
        }
        // One more in the middle
        let y = -0.19;
        quad(b, [vec3(-1.4, y, -0.06), vec3(1.4, y, -0.06), vec3(1.4, y, 0.06), vec3(-1.4, y, 0.06)], |p| vec2(p.x, p.z + 0.6) / MODULE);
        for s in [-1.0f32, 1.0] {
            quad(b, [vec3(-1.4 * s, y, s * 0.06), vec3(1.4 * s, y, s * 0.06), vec3(1.4 * s, up, s * 0.075), vec3(-1.4 * s, up, s * 0.075)], |p| vec2(p.x, p.y + 0.8) / MODULE);
        }
    }

    /// Top and edges of the slab, 0.2 m deep.
    fn slab(&self, b: &mut B) {
        let (m, e) = (1.488f32, 0.012f32);
        b.mat_id(self.floor);
        quad(b, [vec3(-m, 0.0, m), vec3(m, 0.0, m), vec3(m, 0.0, -m), vec3(-m, 0.0, -m)], |p| vec2(p.x, p.z) / MODULE);
        b.mat_id(self.frame);
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                let uv = |p: Vec3| vec2(p.x + 0.3 * side as f32, 0.1 - p.y);
                quad(b, [vec3(-1.5, -e, 1.5), vec3(1.5, -e, 1.5), vec3(m, 0.0, m), vec3(-m, 0.0, m)], uv);
                quad(b, [vec3(-1.5, -0.2, 1.5), vec3(1.5, -0.2, 1.5), vec3(1.5, -e, 1.5), vec3(-1.5, -e, 1.5)], uv);
            });
        }
    }

    fn foundation(&self, b: &mut B) {
        self.slab(b);
        for (i, (sx, sz)) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)].into_iter().enumerate() {
            let knocks = [chip([-sx, 0.0, sz], 0.8 + 0.1 * i as f32, 0.4, 0.075), chip([sx, 0.0, -sz], 0.5 + 0.12 * i as f32, 0.34, 0.07)];
            self.bar(b, [sx * 1.39 - 0.11, -1.5, sz * 1.39 - 0.11], [sx * 1.39 + 0.11, -0.2, sz * 1.39 + 0.11], &knocks);
        }
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                self.lifts(b, [-1.3, 1.3], [-1.5, -0.2], 1.42, 0.392 + 0.23 * side as f32);
                // Buttress, one of them broken down to its iron
                let gone = side % 2 == 0;
                let knock = chip([if gone { 1.0 } else { -1.0 }, 0.0, 1.0], if gone { 0.98 } else { 0.5 }, 0.5, 0.09);
                self.bar(b, [-0.12, -1.5, 1.3], [0.12, -0.2, 1.49], &[knock]);
                if gone {
                    self.iron(b, &[vec3(0.085, -0.95, 1.455), vec3(0.092, -0.65, 1.462), vec3(0.088, -0.5, 1.46), vec3(0.085, -0.22, 1.455)]);
                    self.iron(b, &[vec3(0.02, -0.52, 1.475), vec3(0.075, -0.525, 1.462), vec3(0.105, -0.53, 1.4)]);
                }
                self.ties(b, &[(-0.95, -0.72), (-0.45, -0.72), (0.45, -0.72), (0.95, -0.72)], 1.42);
            });
        }
    }

    fn door(&self, b: &mut B) {
        let (w, h) = (1.18f32, 2.27f32);
        b.mat("paint_grey").vary();
        b.cube(vec3(0.6, 1.14, 0.0), vec3(0.585, 1.133, 0.016), 0.003);
        for side in [1.0f32, -1.0] {
            // Edge wear costs triangles: only the leaf has it
            b.wear = 0.0;
            b.at(ry(if side < 0.0 { 180.0 } else { 0.0 }) * t(if side < 0.0 { -1.2 } else { 0.0 }, 0.0, 0.0), |b| {
                // Flat bars welded on around the leaf, across it and as a brace in the lower half
                b.mat("paint_grey").vary();
                for x in [0.055f32, w - 0.035] {
                    b.cube(vec3(x, 1.14, 0.021), vec3(0.04, 1.13, 0.008), 0.003);
                }
                for y in [0.05f32, 1.05, h - 0.035] {
                    b.cube(vec3(0.6, y, 0.021), vec3(0.51, 0.04, 0.0075), 0.0);
                }
                b.at(t(0.6, 0.55, 0.02) * rz(43.0 * side), |b| {
                    b.cube(Vec3::ZERO, vec3(0.66, 0.035, 0.006), 0.0);
                });
                // Slit to look through, in a frame of its own
                b.mat("rubber").cube(vec3(0.6, 1.62, 0.0175), vec3(0.2, 0.03, 0.002), 0.0);
                b.mat("steel_dark");
                for y in [1.58f32, 1.66] {
                    b.cube(vec3(0.6, y, 0.024), vec3(0.235, 0.012, 0.01), 0.002);
                }
                for x in [0.38f32, 0.82] {
                    b.cube(vec3(x, 1.62, 0.024), vec3(0.015, 0.03, 0.01), 0.0);
                }
                b.mat("label").decal(vec3(0.6, 1.9, 0.0175), vec3(0.2, 0.0, 0.0), vec3(0.0, 0.1, 0.0), label("danger"));
            });
            // Lock case and lever, bolts that go into the frame
            b.mat("steel_dark").cube(vec3(1.05, 1.07, side * 0.036), vec3(0.075, 0.13, 0.014), 0.004);
            b.mat("steel");
            b.cyl(vec3(1.05, 1.1, side * 0.045), vec3(1.05, 1.1, side * 0.082), 0.018, 0.018, 8);
            b.cube(vec3(0.97, 1.1, side * 0.084), vec3(0.1, 0.014, 0.01), 0.004);
            for (x, y) in [(0.055f32, 0.35f32), (0.055, 1.14), (0.055, 1.93), (1.145, 0.35), (1.145, 1.93)] {
                for d in [-0.06f32, 0.06] {
                    b.cube(vec3(x, y + d, side * 0.031), vec3(0.011, 0.011, 0.004), 0.0);
                }
            }
        }
        b.mat("steel");
        for y in [0.35f32, 1.14, 1.93] {
            b.cyl(vec3(0.012, y - 0.08, 0.0), vec3(0.012, y + 0.08, 0.0), 0.022, 0.022, 8);
        }
    }

    fn roof(&self, b: &mut B) {
        let l = 1.5 / FRAC_1_SQRT_2;
        let (top, under) = (0.095f32, -0.035f32);
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            courses(b, "kit_concrete_roof", self.felt, top, 0.01, 0.012);
            // Edge of the slab below the felt, and its underside with the marks of the formwork
            b.mat_id(self.ceiling);
            let uv = |p: Vec3| vec2(p.x / MODULE + 0.2, (p.z + l) / MODULE);
            quad(b, [vec3(-1.5, under, -l), vec3(1.5, under, -l), vec3(1.5, under, l), vec3(-1.5, under, l)], uv);
            b.mat_id(self.frame);
            let edge = |p: Vec3| vec2(p.x + p.z, 0.2 - p.y);
            for s in [-1.0f32, 1.0] {
                quad(b, [vec3(s * 1.5, under, s * l), vec3(s * 1.5, under, -s * l), vec3(s * 1.5, 0.012, -s * l), vec3(s * 1.5, 0.012, s * l)], edge);
                quad(b, [vec3(-s * 1.5, under, s * l), vec3(s * 1.5, under, s * l), vec3(s * 1.5, 0.012, s * l), vec3(-s * 1.5, 0.012, s * l)], edge);
            }
            // Ribs below it
            for (x, half) in [(-1.41f32, 0.09f32), (0.0, 0.07), (1.41, 0.09)] {
                let knock = chip([if x > 0.0 { -1.0 } else { 1.0 }, -1.0, 0.0], 2.3 + x, 0.6, 0.06);
                self.bar(b, [x - half, -0.17, -l + 0.1], [x + half, under + 0.004, l - 0.1], &[knock]);
            }
            self.bar(b, [-1.32, -0.12, -0.07], [1.32, under + 0.004, 0.07], &[]);
        });
        // Beam along the low edge, closes the gap above the wall
        self.bar(b, [-1.5, -0.14, 1.37], [1.5, 0.08, 1.47], &[chip([0.0, -1.0, 1.0], 2.1, 0.5, 0.05)]);
    }

    fn stairs(&self, b: &mut B) {
        let half = 1.4f32;
        let x = half - 0.004;
        flight(b, x, self.wall, self.wall);
        for i in 0..10 {
            // Step i has its top at 0.3 (i + 1)
            let (y, z) = (0.3 * (i + 1) as f32, 1.5 - 0.3 * i as f32);
            let shift = b.rng.f();
            b.mat_id(self.wall);
            quad(b, [vec3(-x, y - 0.3, z - 0.006), vec3(x, y - 0.3, z - 0.006), vec3(x, y - 0.05, z - 0.006), vec3(-x, y - 0.05, z - 0.006)], |p| vec2(p.x / MODULE + shift, JOINT + JOINTS * 3.0 + 0.01 + (y - p.y) / MODULE));
            b.mat_id(self.floor);
            quad(b, [vec3(-x, y - 0.004, z - 0.05), vec3(x, y - 0.004, z - 0.05), vec3(x, y - 0.004, z - 0.3), vec3(-x, y - 0.004, z - 0.3)], |p| vec2(p.x / MODULE + shift, p.z / MODULE + shift));
            // Nosing, broken where people step
            let knocks = [chip([0.0, 1.0, 1.0], b.rng.range(0.7, 2.1), b.rng.range(0.3, 0.8), b.rng.range(0.025, 0.05))];
            self.bar(b, [-half, y - 0.06, z - 0.07], [half, y, z], if i % 3 == 2 { &[] } else { &knocks });
        }
    }

    fn pillar(&self, b: &mut B) {
        self.bar(b, [-0.15, 0.0, -0.15], [0.15, 0.2, 0.15], &[]);
        self.bar(b, [-0.15, 2.74, -0.15], [0.15, 2.9, 0.15], &[]);
        let knocks = [chip([1.0, 0.0, 1.0], 1.25, 0.8, 0.12), chip([-1.0, 0.0, -1.0], 0.6, 0.6, 0.1)];
        self.bar(b, [-0.13, 0.19, -0.13], [0.13, 2.75, 0.13], &knocks);
        for (s, y0, y1) in [(1.0f32, 1.0f32, 1.85f32), (-1.0, 0.5, 1.1)] {
            let m = (y0 + y1) * 0.5;
            self.iron(b, &[vec3(s * 0.085, y0, s * 0.085), vec3(s * 0.093, m, s * 0.09), vec3(s * 0.085, y1, s * 0.085)]);
            let y = m + 0.09 * s;
            self.iron(b, &[vec3(s * 0.02, y, s * 0.1), vec3(s * 0.092, y, s * 0.098), vec3(s * 0.098, y, s * 0.02)]);
        }
    }

    fn fence(&self, b: &mut B) {
        for s in [-1.0f32, 1.0] {
            let knocks = [chip([-s, 0.0, 1.0], 0.8 + 0.4 * s, 0.4, 0.05), chip([-s, 0.0, -1.0], 1.45, 0.3, 0.05)];
            self.bar(b, [s * 1.42 - 0.08, 0.0, -0.06], [s * 1.42 + 0.08, 1.6, 0.06], &knocks);
        }
        // Slabs let into the posts one above the other, the top one broken
        for i in 0..4 {
            let y = 0.012 + 0.385 * i as f32;
            let knocks = match i {
                3 => vec![chip([0.0, 1.0, 1.0], 1.9, 0.6, 0.036), chip([0.0, 1.0, -1.0], 1.75, 0.5, 0.036)],
                _ => vec![],
            };
            let lean = b.rng.range(-0.004, 0.004);
            self.cast(b, self.wall, [-1.36, y, -0.04 + lean], [1.36, y + 0.377, 0.04 + lean], &knocks);
        }
        self.iron(b, &[vec3(0.15, 1.52, 0.0), vec3(0.35, 1.555, 0.005), vec3(0.55, 1.548, 0.008), vec3(0.78, 1.51, 0.0)]);
    }
}
