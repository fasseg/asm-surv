//! The shack of the second tier: corrugated sheets and cut-up car bodies on welded frames. The pictures are flat,
//! the ribs of the sheets are modelled.

use std::f32::consts::TAU;

use super::*;
use crate::mb::sheet_mesh;

/// Front of the lowest sheet of a wall, and of its lining inside.
const FACE: f32 = 0.05;
const LINING: f32 = 0.016;

pub struct Scrap {
    zinc: MatId,
    rust: MatId,
    /// Riveted plates of several colours, for flat pieces and patches.
    plate: MatId,
    tread: MatId,
    steel: MatId,
    /// Sheets seen from below, without dirt: ceilings are dark enough.
    ceiling: MatId,
}

impl Scrap {
    pub fn get() -> Option<Self> {
        let has = ["kit_scrap_zinc", "kit_scrap_rust", "kit_scrap_plate", "kit_scrap_floor", "kit_scrap_beam"].iter().all(|n| surface::has(n));
        has.then(|| Self {
            zinc: surface::tinted("kit_scrap_zinc_0", "kit_scrap_zinc", MODULE, "corrugated", [0.66, 0.62, 0.57]),
            rust: surface::mat("kit_scrap_rust", MODULE, "rust"),
            plate: surface::mat("kit_scrap_plate", MODULE, "rust"),
            tread: surface::tinted("kit_scrap_floor_0", "kit_scrap_floor", MODULE, "rust", [0.72, 0.68, 0.63]),
            steel: surface::mat("kit_scrap_beam", 1.0, "rust"),
            ceiling: surface::bare("kit_scrap_ceiling", "kit_scrap_zinc", MODULE, [1.0, 0.94, 0.86]),
        })
    }

    pub fn build(&self, b: &mut B, shape: &str) -> bool {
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

    /// Steel section of the frame.
    fn bar(&self, b: &mut B, lo: [f32; 3], hi: [f32; 3]) {
        let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
        let h = (hi - lo) * 0.5;
        b.mat_id(self.steel).vary().cube((lo + hi) * 0.5, h, (h.min_element() * 0.3).min(0.005));
    }

    /// Corrugated sheet around the origin of the local xy plane, ribs along y, seen from +z. Somebody or something
    /// has run into it.
    fn ribbed(&self, b: &mut B, mat: MatId, w: f32, h: f32, rows: u32) {
        let waves = (w / 0.125).round().max(1.0);
        let (du, dv, deep) = (b.rng.range(0.15, 0.85), b.rng.range(0.25, 0.75), b.rng.range(0.004, 0.02));
        let m = sheet_mesh(waves as u32 * 4, rows, vec2(w, h), |u, v| {
            let away = vec2((u - du) * w, (v - dv) * h).length() / 0.35;
            let dent = if rows > 1 { deep * (-away * away).exp() } else { 0.0 };
            vec3((u - 0.5) * w, (v - 0.5) * h, (u * waves * TAU).sin() * 0.012 - dent)
        });
        b.mat_id(mat).vary().add(m);
    }

    /// Flat plate around the origin of the local xy plane, bolted on at its corners.
    fn patch(&self, b: &mut B, mat: MatId, w: f32, h: f32) {
        self.plain(b, mat, w, h);
        b.mat("iron_raw");
        for (sx, sy) in [(1.0f32, 1.0f32), (-1.0, 1.0), (1.0, -1.0), (-1.0, -1.0)] {
            b.at(t(sx * (w * 0.5 - 0.035), sy * (h * 0.5 - 0.035), 0.005) * rz(30.0 * sx * sy), |b| {
                b.cube(Vec3::ZERO, vec3(0.012, 0.012, 0.004), 0.0);
            });
        }
    }

    /// The same without bolts of its own: the riveted plates have them in the picture.
    fn plain(&self, b: &mut B, mat: MatId, w: f32, h: f32) {
        let wear = std::mem::take(&mut b.wear);
        b.mat_id(mat).vary().cube(Vec3::ZERO, vec3(w * 0.5, h * 0.5, 0.003), 0.0);
        b.wear = wear;
    }

    /// One of the three kinds of cladding, never the same twice in a row.
    fn next(b: &mut B, last: &mut usize) -> usize {
        *last = (*last + 1 + b.rng.below(2)) % 3;
        *last
    }

    /// Sheets over a rectangle of wall, seen from +z: the upper ones lap over the lower ones, each is what was found.
    fn sheets(&self, b: &mut B, x: [f32; 2], y: [f32; 2], face: f32) {
        let (w, h) = (x[1] - x[0], y[1] - y[0]);
        let n = (w / 1.05).ceil();
        let step = w / n;
        // Only the outside of a whole wall is worth the triangles of dents
        let dents = if w > 2.0 && h > 1.2 && face > LINING { 3 } else { 1 };
        // What shows where two sheets gape, behind the deepest dent
        b.mat_id(self.rust);
        let z = face - if dents > 1 { 0.034 } else { 0.022 };
        quad(b, [vec3(x[0], y[0], z), vec3(x[1], y[0], z), vec3(x[1], y[1], z), vec3(x[0], y[1], z)], |p| vec2(p.x, -p.y) / MODULE);
        let mut last = b.rng.below(3);
        for i in 0..n as i32 {
            let c = x[0] + step * (i as f32 + 0.5);
            let split = if h > 1.5 { b.rng.range(0.34, 0.66) } else { 1.0 };
            let over = 0.009 * (i % 2) as f32;
            let cut = y[0] + h * split;
            for (lo, hi, up) in [(y[0], (cut + 0.05).min(y[1]), 0.0), (cut, y[1], 0.015)] {
                if hi - lo < 0.1 {
                    continue;
                }
                let kind = Self::next(b, &mut last);
                let tilt = b.rng.range(-0.5, 0.5);
                b.at(t(c, (lo + hi) * 0.5, face + over + up) * rz(tilt), |b| match kind {
                    0 => self.ribbed(b, self.zinc, step + 0.02, hi - lo, dents),
                    1 => self.ribbed(b, self.rust, step + 0.02, hi - lo, dents),
                    _ => self.plain(b, self.plate, step - 0.01, hi - lo),
                });
            }
        }
    }

    /// Sheets outside and a lining inside, with room for the frame to show in front of it.
    fn skin(&self, b: &mut B, x0: f32, x1: f32, y0: f32, y1: f32) {
        self.sheets(b, [x0, x1], [y0, y1], FACE);
        b.at(ry(180.0), |b| self.sheets(b, [-x1, -x0], [y0, y1], LINING));
    }

    /// Welded frame of a wall `h` high: half a post at each end, rails at the top and the foot.
    fn frame(&self, b: &mut B, h: f32, foot: &[[f32; 2]]) {
        for s in [-1.0f32, 1.0] {
            self.bar(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, h, HALF]);
        }
        self.bar(b, [-1.44, h - 0.07, -HALF], [1.44, h, HALF]);
        for f in foot {
            self.bar(b, [f[0], 0.0, -HALF], [f[1], 0.07, HALF]);
        }
    }

    /// Angle iron of the frame, seen from inside.
    fn stud(&self, b: &mut B, x: f32, y0: f32, y1: f32) {
        self.bar(b, [x - 0.025, y0, -HALF + 0.004], [x + 0.025, y1, -0.05]);
    }

    /// Triangles welded into a corner of the frame; `x`, `y` point into the wall.
    fn gusset(&self, b: &mut B, at: Vec3, x: f32, y: f32) {
        let mut poly = vec![vec2(0.0, 0.0), vec2(0.2 * x, 0.0), vec2(0.0, 0.2 * y)];
        if x * y < 0.0 {
            poly.swap(1, 2);
        }
        b.mat_id(self.steel).vary().at(Affine3A::from_translation(at), |b| {
            b.extrude(&poly, 0.008, 0.0);
        });
    }

    fn wall(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 2.9);
        self.frame(b, 2.9, &[[-1.44, 1.44]]);
        for x in [-0.5f32, 0.5] {
            self.stud(b, x, 0.07, 2.83);
        }
        self.bar(b, [-1.44, 1.42, -HALF + 0.004], [1.44, 1.47, -0.055]);
        for s in [-1.0f32, 1.0] {
            self.gusset(b, vec3(s * 1.44, 2.83, -0.09), -s, -1.0);
            self.gusset(b, vec3(s * 1.44, 0.07, -0.09), -s, 1.0);
        }
        // Patches over the holes, not unlike what they lie on, and a strip of steel against the wind. It is level and runs
        // on in the next wall: a slanting one, or a dark patch, shows every wall of a row as a copy of the first
        for (x, y, w, h) in [(-0.62f32, 1.05f32, 0.62f32, 0.44f32), (0.75, 2.05, 0.46, 0.6)] {
            let (dx, dy, tilt) = (b.rng.range(-0.2, 0.2), b.rng.range(-0.25, 0.25), b.rng.range(-9.0, 9.0));
            b.at(t(x + dx, y + dy, 0.09) * rz(tilt), |b| self.patch(b, self.plate, w, h));
        }
        b.mat_id(self.steel).vary().cube(vec3(0.0, 1.47, 0.097), vec3(1.44, 0.028, 0.004), 0.001);
    }

    fn half_wall(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 1.06);
        self.frame(b, 1.06, &[[-1.44, 1.44]]);
        for x in [-0.5f32, 0.5] {
            self.stud(b, x, 0.07, 1.0);
        }
        let tilt = b.rng.range(-7.0, 7.0);
        b.at(t(0.35, 0.5, 0.09) * rz(tilt), |b| self.patch(b, self.tread, 0.6, 0.42));
        // Channel laid over the edges
        self.bar(b, [-1.5, 1.06, -0.115], [1.5, 1.105, 0.115]);
    }

    fn doorway(&self, b: &mut B) {
        self.skin(b, -1.5, -0.6, 0.0, 2.9);
        self.skin(b, 0.6, 1.5, 0.0, 2.9);
        self.skin(b, -0.6, 0.6, 2.3, 2.9);
        self.frame(b, 2.9, &[[-1.44, -0.65], [0.65, 1.44]]);
        for s in [-1.0f32, 1.0] {
            self.bar(b, [s * 0.63 - 0.03, 0.0, -0.107], [s * 0.63 + 0.03, 2.9, 0.107]);
            for z in [-0.103f32, 0.103] {
                self.gusset(b, vec3(s * 0.66, 2.3, z), s, -1.0);
            }
            self.bar(b, [s * 1.05 - 0.39, 1.2, -HALF + 0.004], [s * 1.05 + 0.39, 1.25, -0.055]);
        }
        self.bar(b, [-0.6, 2.3, -0.107], [0.6, 2.36, 0.107]);
        let tilt = b.rng.range(-8.0, 8.0);
        b.at(t(-1.05, 0.72, 0.09) * rz(tilt), |b| self.patch(b, self.tread, 0.5, 0.56));
    }

    fn window(&self, b: &mut B) {
        self.skin(b, -1.5, 1.5, 0.0, 1.0);
        self.skin(b, -1.5, 1.5, 2.2, 2.9);
        self.skin(b, -1.5, -0.7, 1.0, 2.2);
        self.skin(b, 0.7, 1.5, 1.0, 2.2);
        self.frame(b, 2.9, &[[-1.44, 1.44]]);
        for s in [-1.0f32, 1.0] {
            self.bar(b, [s * 0.725 - 0.025, 1.0, -0.105], [s * 0.725 + 0.025, 2.2, 0.105]);
            self.stud(b, s * 0.725, 0.07, 0.95);
            self.stud(b, s * 0.725, 2.25, 2.83);
        }
        self.bar(b, [-0.78, 2.2, -0.105], [0.78, 2.25, 0.105]);
        // The sill, a bent plate that sheds the rain
        self.bar(b, [-0.82, 0.955, -0.12], [0.82, 1.0, 0.12]);
        // Reinforcement bars, one of them bent aside
        b.mat_id(self.steel);
        for i in 0..6 {
            let x = -0.58 + 0.232 * i as f32;
            if i == 3 {
                b.cable(&[vec3(x, 1.0, 0.0), vec3(x + 0.02, 1.3, 0.01), vec3(x + 0.07, 1.62, 0.03), vec3(x + 0.02, 1.95, 0.01), vec3(x, 2.2, 0.0)], 0.011, 5);
            } else {
                b.cyl(vec3(x, 1.0, 0.0), vec3(x, 2.2, 0.0), 0.011, 0.011, 6);
            }
        }
        b.cyl(vec3(-0.7, 1.4, 0.015), vec3(0.7, 1.4, 0.015), 0.011, 0.011, 6);
        b.cyl(vec3(-0.7, 1.86, 0.015), vec3(0.7, 1.83, 0.015), 0.011, 0.011, 6);
    }

    /// Tread plates over 3 x 3 m with their top at y = 0 on a grid of steel, corrugated sheets below them.
    fn deck(&self, b: &mut B, depth: f32) {
        b.mat_id(self.tread);
        quad(b, [vec3(-1.5, 0.0, 1.5), vec3(1.5, 0.0, 1.5), vec3(1.5, 0.0, -1.5), vec3(-1.5, 0.0, -1.5)], |p| vec2(p.x, p.z) / MODULE);
        // Plates laid over the holes
        for (x, z, w, d, mat) in [(-0.7f32, 0.62f32, 0.74f32, 0.5f32, self.rust), (0.72, -0.55, 0.56, 0.72, self.plate)] {
            let tilt = b.rng.range(-6.0, 6.0);
            b.at(t(x, 0.002, z) * ry(tilt) * rx(-90.0), |b| self.patch(b, mat, w, d));
        }
        for i in 0..3 {
            b.at(t(i as f32 - 1.0, -0.055 - 0.006 * (i % 2) as f32, 0.0) * rx(90.0), |b| self.ribbed(b, self.ceiling, 1.02, 2.96, 1));
        }
        for s in [-1.0f32, 1.0] {
            self.bar(b, [-1.5, -depth, s * 1.475 - 0.025], [1.5, -0.002, s * 1.475 + 0.025]);
            self.bar(b, [s * 1.475 - 0.025, -depth, -1.45], [s * 1.475 + 0.025, -0.002, 1.45]);
            self.bar(b, [s * 0.5 - 0.03, -depth + 0.01, -1.45], [s * 0.5 + 0.03, -0.07, 1.45]);
        }
    }

    fn foundation(&self, b: &mut B) {
        self.deck(b, 0.2);
        for (sx, sz) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)] {
            self.bar(b, [sx * 1.44 - 0.06, -1.5, sz * 1.44 - 0.06], [sx * 1.44 + 0.06, -0.2, sz * 1.44 + 0.06]);
        }
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                self.sheets(b, [-1.38, 1.38], [-1.5, -0.2], 1.448);
                for y in [-0.36f32, -1.24] {
                    self.bar(b, [-1.38, y - 0.025, 1.476], [1.38, y + 0.025, 1.496]);
                }
                let (x, tilt) = (b.rng.range(-0.8, 0.8), b.rng.range(-8.0, 8.0));
                let mat = if side % 2 == 0 { self.tread } else { self.plate };
                b.at(t(x, -0.8, 1.486) * rz(tilt), |b| self.patch(b, mat, 0.66, 0.5));
            });
        }
    }

    fn door(&self, b: &mut B) {
        let (w, h) = (1.18f32, 2.27f32);
        for x in [0.035f32, w - 0.025] {
            self.bar(b, [x - 0.025, 0.01, -0.028], [x + 0.025, h, 0.028]);
        }
        for y in [0.035f32, 1.12, h - 0.025] {
            self.bar(b, [0.06, y - 0.025, -0.027], [w - 0.05, y + 0.025, 0.027]);
        }
        for side in [1.0f32, -1.0] {
            b.at(ry(if side < 0.0 { 180.0 } else { 0.0 }) * t(if side < 0.0 { -w } else { 0.0 }, 0.0, 0.0), |b| {
                // From here on x runs from left to right for the one who looks at this side
                b.mat_id(self.plate).vary();
                b.cube(vec3(w * 0.5, 1.68, 0.012), vec3(w * 0.5 - 0.055, 0.55, 0.004), 0.0);
                b.at(t(w * 0.5, 0.58, 0.012), |b| self.ribbed(b, if side > 0.0 { self.rust } else { self.zinc }, w - 0.1, 1.06, 1));
                b.at(t(w * 0.5, 0.58, 0.031) * rz(42.0 * side), |b| self.patch(b, self.steel, 1.34, 0.06));
                b.at(t(0.62, 1.98, 0.021) * rz(-4.0), |b| self.patch(b, self.tread, 0.46, 0.3));
                // Slit to look through, with a lip
                b.mat("rubber").cube(vec3(w * 0.5, 1.6, 0.0175), vec3(0.15, 0.028, 0.002), 0.0);
                self.bar(b, [w * 0.5 - 0.18, 1.63, 0.016], [w * 0.5 + 0.18, 1.65, 0.05]);
            });
            // Hinges
            for y in [0.35f32, 1.9] {
                self.bar(b, [0.02, y - 0.03, side * 0.032 - 0.004], [0.42, y + 0.03, side * 0.032 + 0.004]);
            }
            b.mat_id(self.steel);
            b.cable(&[vec3(1.05, 0.95, side * 0.03), vec3(1.05, 0.97, side * 0.085), vec3(1.05, 1.17, side * 0.085), vec3(1.05, 1.19, side * 0.03)], 0.012, 6);
        }
    }

    fn roof(&self, b: &mut B) {
        let l = 1.5 / FRAC_1_SQRT_2;
        // Local frame: x across, y out of the roof, z down the slope
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            let mut last = b.rng.below(3);
            for i in 0..3 {
                let x = i as f32 - 1.0;
                let cut = b.rng.range(-0.5, 0.5);
                for (z0, z1, y) in [(cut, l, 0.04), (-l, cut + 0.12, 0.058)] {
                    let mat = [self.zinc, self.rust, self.zinc][Self::next(b, &mut last)];
                    let tilt = b.rng.range(-0.5, 0.5);
                    b.at(t(x, y + 0.008 * (i % 2) as f32, (z0 + z1) * 0.5) * ry(tilt) * rx(-90.0), |b| self.ribbed(b, mat, 1.03, z1 - z0, 2));
                }
                b.at(t(x, 0.022, 0.0) * rx(90.0), |b| self.ribbed(b, self.ceiling, 1.0, 2.0 * l - 0.02, 1));
            }
            for x in [-1.46f32, 0.0, 1.46] {
                self.bar(b, [x - 0.03, -0.08, -l], [x + 0.03, 0.015, l]);
            }
            for z in [-l + 0.1, -0.7, 0.7, l - 0.1] {
                self.bar(b, [-1.43, -0.035, z - 0.025], [1.43, 0.012, z + 0.025]);
            }
            for (x, z, w, d, mat) in [(0.55f32, 0.55f32, 0.9f32, 0.62f32, self.plate), (-0.5, 1.35, 0.56, 0.5, self.tread)] {
                let tilt = b.rng.range(-14.0, 14.0);
                b.at(t(x, 0.082, z) * ry(tilt) * rx(-90.0), |b| self.patch(b, mat, w, d));
            }
            // Things that keep the sheets from flying away
            b.scan("old_tyre", &[], 500, t(-0.85, 0.14, -0.9) * rx(90.0));
            self.bar(b, [-0.35, 0.075, -1.32], [1.25, 0.125, -1.25]);
        });
        // Board along the low edge, closes the gap above the wall
        self.bar(b, [-1.5, -0.14, 1.37], [1.5, 0.08, 1.47]);
    }

    fn stairs(&self, b: &mut B) {
        const X: f32 = 1.35;
        for i in 0..10 {
            // Step i has its top at 0.3 (i + 1)
            let (y, z) = (0.3 * (i + 1) as f32, 1.5 - 0.3 * i as f32);
            // Trays of whatever was thick enough, both edges folded down
            let mat = if [3, 7].contains(&i) { self.rust } else { self.tread };
            let (at, lip) = (vec2(b.rng.f(), b.rng.f()), b.rng.range(0.05, 0.07));
            let (top, back) = (y - 0.002, z - 0.298);
            b.mat_id(mat);
            across(b, X, &[vec2(back, y - 0.05), vec2(back, top), vec2(z, top), vec2(z, y - lip), vec2(z - 0.006, y - lip), vec2(z - 0.006, y - 0.01), vec2(back, y - 0.01)], at);
            // Bar welded on where the feet have worn the edge bright
            let wear = std::mem::take(&mut b.wear);
            b.mat("iron_raw").vary().cube(vec3(0.0, y - 0.005, z - 0.007), vec3(X, 0.005, 0.007), 0.0);
            b.wear = wear;
            // Risers where there was a piece left over
            if [0, 2, 5, 8].contains(&i) {
                let (face, foot) = (z - 0.04, y - 0.29);
                let (x, w, h) = (b.rng.range(-0.15, 0.15), b.rng.range(2.1, 2.36), y - 0.02 - foot);
                let tilt = b.rng.range(-0.4, 0.4);
                b.at(t(x, foot + h * 0.5, face) * rz(tilt), |b| self.patch(b, self.plate, w, h));
            }
            for s in [-1.0f32, 1.0] {
                self.gusset(b, vec3(s * 1.34, y - 0.012, z - 0.15), -s, -1.0);
            }
        }
        // Corrugated sheets below, screwed to the channels: they keep the rain and the dust off what stands there
        b.at(t(0.0, 1.5, 0.0) * rx(45.0) * t(0.0, -0.065, 0.0), |b| {
            for (i, mat) in [self.ceiling, self.rust, self.ceiling].into_iter().enumerate() {
                let (x, y) = (0.89 * (i as f32 - 1.0), 0.004 * (i % 2) as f32);
                // Cut off above the floor and before the beam of the next one
                b.at(t(x, y, -0.05) * rx(-90.0), |b| self.ribbed(b, mat, 0.9, 4.0, 1));
                b.at(t(x, y - 0.003, -0.05) * rx(90.0), |b| self.ribbed(b, self.ceiling, 0.9, 4.0, 1));
            }
            for z in [-1.2f32, 0.0, 1.2] {
                self.bar(b, [-1.33, -0.075, z - 0.025], [1.33, -0.035, z + 0.025]);
            }
        });
        // Channels, open to the outside, cut level on the floor below and plumb against the one above
        for s in [-1.0f32, 1.0] {
            b.mat_id(self.steel);
            slant(b, [s * 1.352 - 0.008, s * 1.352 + 0.008], 1.37, 1.82);
            for foot in [1.365f32, 1.8] {
                slant(b, [s * 1.372 - 0.028, s * 1.372 + 0.028], foot, foot + 0.026);
            }
        }
    }

    fn pillar(&self, b: &mut B) {
        // Four angle irons, held together by flat bars welded across them in a zigzag: the leg of an old mast
        const A: f32 = 0.125;
        let legs = [vec2(A, A), vec2(A - 0.065, A), vec2(A - 0.065, A - 0.009), vec2(A - 0.009, A - 0.009), vec2(A - 0.009, A - 0.065), vec2(A, A - 0.065)];
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                b.mat_id(self.steel).vary().at(t(0.0, 1.45, 0.0) * rx(-90.0), |b| {
                    b.extrude(&legs, 2.86, 0.0);
                });
                let wear = std::mem::take(&mut b.wear);
                b.mat_id(self.steel);
                const PITCH: f32 = 0.3;
                for i in 0..6 {
                    // Neighbouring sides start at the other leg, so the bars meet at the corners
                    let lean = if (i + side) % 2 == 0 { 1.0f32 } else { -1.0 };
                    let slope = (PITCH / (2.0 * A - 0.05)).atan().to_degrees();
                    b.vary().at(t(0.0, 1.05 + PITCH * (i as f32 + 0.5), A - 0.013) * rz(lean * slope), |b| {
                        b.cube(Vec3::ZERO, vec3(0.195, 0.018, 0.004), 0.0);
                    });
                }
                b.wear = wear;
                // Bent around the foot where carts run into it, one plate over the other
                let (mat, tilt) = ([self.plate, self.tread][side % 2], b.rng.range(-1.5, 1.5));
                b.at(t(0.0, 0.6, A + 0.004 + 0.003 * (side % 2) as f32) * rz(tilt), |b| self.patch(b, mat, 0.262, 0.86));
                self.gusset(b, vec3(A, 2.875, 0.0), 0.12, -0.6);
            });
        }
        for y in [0.0f32, 2.875] {
            self.bar(b, [-0.15, y, -0.15], [0.15, y + 0.025, 0.15]);
        }
        // Collars where two lengths were joined, and around the plates
        for (y, h) in [(1.0f32, 0.022f32), (0.24, 0.022)] {
            self.bar(b, [-A - 0.012, y - h, -A - 0.012], [A + 0.012, y + h, A + 0.012]);
        }
    }

    fn fence(&self, b: &mut B) {
        b.mat_id(self.steel);
        for x in [-1.46f32, 0.0, 1.46] {
            b.vary().cyl(vec3(x, 0.0, 0.0), vec3(x, 1.58, 0.0), 0.03, 0.03, 8);
        }
        for y in [0.1f32, 1.5] {
            b.vary().cyl(vec3(-1.46, y, 0.0), vec3(1.46, y, 0.0), 0.02, 0.02, 8);
        }
        b.mat("chainlink");
        let uv = |x: f32, y: f32| vec2(x / 0.32, -y / 0.32);
        b.card(
            [vec3(-1.46, 0.1, 0.0), vec3(1.46, 0.1, 0.0), vec3(1.46, 1.5, 0.0), vec3(-1.46, 1.5, 0.0)],
            [uv(0.0, 0.0), uv(2.92, 0.0), uv(2.92, 1.4), uv(0.0, 1.4)],
            None,
        );
        // Whatever was at hand, wired to it; the back of a sheet is another sheet
        for (x, y, w, h, z, tilt, mat) in [
            (-0.98f32, 0.6f32, 0.92f32, 1.12f32, 0.028f32, 1.5f32, self.rust),
            (-0.2, 0.5, 0.72, 0.86, 0.022, -2.5, self.zinc),
            (1.05, 0.56, 0.74, 0.98, 0.026, 2.0, self.zinc),
        ] {
            b.at(t(x, y, z) * rz(tilt), |b| {
                self.ribbed(b, mat, w, h, 1);
                b.at(t(0.0, 0.0, -0.003) * ry(180.0), |b| self.ribbed(b, mat, w, h, 1));
            });
        }
        b.at(t(0.52, 0.74, 0.038) * rz(-4.0), |b| self.patch(b, self.plate, 0.62, 0.9));
        b.mat("iron_raw");
        for k in 0..2 {
            let y = 1.53 + 0.05 * k as f32;
            let path: Vec<Vec3> = (0..=20).map(|i| vec3(-1.48 + i as f32 * 0.148, y + (i as f32 * 1.7).sin() * 0.012, 0.02)).collect();
            b.tube(&path, 0.0035, 3);
        }
    }
}
