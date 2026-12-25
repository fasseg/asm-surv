//! The last tier: laminated panels, sealed at their seams and bolted onto a frame of alloy, with strips of light.
//! The panels are modelled, each shows another place of the same picture.

use glam::Mat3;

use super::*;
use crate::texgen::label;

/// Foot and face of a panel, and the seal behind the seams.
const SEAL: f32 = 0.06;
const RISE: f32 = 0.022;
/// Heights where the rows of panels meet: the same in every piece, and those of the openings.
const FOOT: f32 = 0.06;
const BELT: f32 = 1.0;
const RAIL: [f32; 2] = [2.2, 2.3];
const HEAD: f32 = 2.84;
/// Half the gap between two panels.
const GAP: f32 = 0.007;

pub struct Composite {
    panel: MatId,
    /// The same picture, darker: linings, and panels from another batch.
    dim: MatId,
    /// The same, lighter and without dirt: a ceiling gets only the light that comes in through the openings.
    ceiling: MatId,
    /// Underside and back of the stairs, which stand in the sun: as light as the panels, without dirt.
    under: MatId,
    floor: MatId,
    alloy: MatId,
}

impl Composite {
    pub fn get() -> Option<Self> {
        let has = ["kit_composite_panel", "kit_composite_floor", "kit_composite_alloy"].iter().all(|n| surface::has(n));
        has.then(|| Self {
            panel: surface::mat("kit_composite_panel", MODULE, "composite"),
            dim: surface::tinted("kit_composite_dim", "kit_composite_panel", MODULE, "composite", [0.62, 0.66, 0.67]),
            ceiling: surface::bare("kit_composite_ceiling", "kit_composite_panel", MODULE, [2.1, 2.13, 2.1]),
            under: surface::bare("kit_composite_under", "kit_composite_panel", MODULE, [0.95; 3]),
            floor: surface::mat("kit_composite_floor", MODULE, "composite"),
            alloy: surface::mat("kit_composite_alloy", 1.0, "steel"),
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

    /// Alloy section of the frame, brushed along its length. Edge wear costs triangles, only `worn` ones have it.
    fn section(&self, b: &mut B, lo: [f32; 3], hi: [f32; 3], worn: bool) {
        let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
        let wear = b.wear;
        if !worn {
            b.wear = 0.0;
        }
        b.mat_id(self.alloy).plank((lo + hi) * 0.5, (hi - lo) * 0.5);
        b.wear = wear;
    }

    fn bar(&self, b: &mut B, lo: [f32; 3], hi: [f32; 3]) {
        self.section(b, lo, hi, false);
    }

    fn glow(b: &mut B, lo: [f32; 3], hi: [f32; 3]) {
        b.mat("glow_cyan").bx(lo, hi, 0.0);
    }

    /// Panel over a rectangle of the local xy plane, seen from +z: bevelled, two corners cut off, its rubbed edges
    /// as far out as `rise`.
    fn tray(&self, b: &mut B, mat: MatId, x: [f32; 2], y: [f32; 2], rise: f32) {
        const EDGE: f32 = 0.012;
        let (hx, hy) = ((x[1] - x[0]) * 0.5 - GAP, (y[1] - y[0]) * 0.5 - GAP);
        let c = vec2((x[0] + x[1]) * 0.5, (y[0] + y[1]) * 0.5);
        let cut = 0.06f32.min(hx * 0.5).min(hy * 0.5);
        let outline = |e: f32| {
            let (x, y) = (hx - e, hy - e);
            [vec2(cut - x, -y), vec2(x, -y), vec2(x, y - cut), vec2(x - cut, y), vec2(-x, y), vec2(-x, cut - y)]
        };
        let (foot, face) = (outline(0.0), outline(EDGE));
        let at = if mat == self.floor {
            // One of the nine plates of that picture, just inside its seams
            const PLATES: [f32; 3] = [0.19, 0.51, 0.83];
            vec2(PLATES[b.rng.below(3)], PLATES[b.rng.below(3)] + 0.027)
        } else {
            vec2(b.rng.f(), b.rng.f())
        };
        let uv = |p: Vec2| at + vec2(p.x, -p.y) / MODULE;
        let mut m = MeshData::default();
        for p in face {
            m.push((c + p).extend(rise), Vec3::Z, uv(p));
        }
        m.idx.extend([0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5]);
        m.paint.resize(6, Vec3::ZERO);
        for i in 0..6 {
            let k = (i + 1) % 6;
            let out = (foot[k] - foot[i]).normalize();
            let n = vec3(out.y * rise, -out.x * rise, EDGE).normalize();
            let base = m.pos.len() as u32;
            for (p, z) in [(foot[i], 0.0), (foot[k], 0.0), (face[k], rise), (face[i], rise)] {
                m.push((c + p).extend(z), n, uv(p));
                m.paint.push(Vec3::Z * if z > 0.0 { b.wear } else { 0.0 });
            }
            m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
        }
        b.mat_id(mat).add_raw(m);
    }

    /// Six-sided heads of the bolts at the corners of a panel, at the face `z`.
    fn bolts(&self, b: &mut B, x: [f32; 2], y: [f32; 2], z: f32) {
        let inset = 0.05;
        for (px, py) in [(x[0] + inset, y[1] - inset), (x[1] - inset, y[0] + inset), (x[0] + inset + 0.05, y[0] + inset), (x[1] - inset - 0.05, y[1] - inset)] {
            self.bolt(b, vec3(px, py, z));
        }
    }

    /// Head of a bolt that looks along +z.
    fn bolt(&self, b: &mut B, at: Vec3) {
        let ring: [Vec2; 6] = std::array::from_fn(|i| Vec2::from_angle(std::f32::consts::FRAC_PI_3 * i as f32) * 0.013);
        let mut m = MeshData::default();
        for p in ring {
            m.push(at + (p * 0.8).extend(0.007), Vec3::Z, p);
        }
        m.idx.extend([0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 5]);
        for i in 0..6 {
            let (p, q) = (ring[i], ring[(i + 1) % 6]);
            let n = (p + q).normalize().extend(0.6).normalize();
            let base = m.pos.len() as u32;
            for v in [p.extend(0.0), q.extend(0.0), (q * 0.8).extend(0.007), (p * 0.8).extend(0.007)] {
                m.push(at + v, n, vec2(v.x, v.y));
            }
            m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
        }
        b.mat_id(self.alloy).add_raw(m);
    }

    /// Panels over a wall, seen from +z: between the `xs` and in the rows, on their seal.
    fn clad(&self, b: &mut B, mat: MatId, xs: &[f32], rows: &[[f32; 2]], bolted: bool) {
        let (x0, x1) = (xs[0], xs[xs.len() - 1]);
        b.mat("composite_dark");
        for r in rows {
            quad(b, [vec3(x0, r[0], SEAL), vec3(x1, r[0], SEAL), vec3(x1, r[1], SEAL), vec3(x0, r[1], SEAL)], |p| vec2(p.x, -p.y));
            for x in xs.windows(2) {
                b.at(t(0.0, 0.0, SEAL), |b| self.tray(b, mat, [x[0], x[1]], *r, RISE));
                if bolted {
                    self.bolts(b, [x[0], x[1]], *r, SEAL + RISE);
                }
            }
        }
    }

    /// Both sides: pale panels bolted on outside, a darker lining inside.
    fn skin(&self, b: &mut B, xs: &[f32], rows: &[[f32; 2]]) {
        self.clad(b, self.panel, xs, rows, true);
        let back: Vec<f32> = xs.iter().rev().map(|x| -x).collect();
        b.at(ry(180.0), |b| self.clad(b, self.dim, &back, rows, false));
    }

    /// Frame of a wall `h` high: half a post at each end, the head and the foot between them.
    fn frame(&self, b: &mut B, h: f32, feet: &[[f32; 2]]) {
        for s in [-1.0f32, 1.0] {
            self.section(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, h, HALF], true);
            // Bolted plates where the rails end
            for z in [-1.0f32, 1.0] {
                for y in [0.09f32, h - 0.09] {
                    b.at(t(s * 1.47, y, z * HALF) * ry(if z < 0.0 { 180.0 } else { 0.0 }), |b| self.bolt(b, Vec3::ZERO));
                }
            }
        }
        self.bar(b, [-1.44, h - 0.06, -HALF], [1.44, h, HALF]);
        for f in feet {
            self.bar(b, [f[0], 0.0, -HALF], [f[1], FOOT, HALF]);
        }
    }

    /// Rail above the openings with its strip of light on both sides.
    fn rail(&self, b: &mut B, x0: f32, x1: f32) {
        self.bar(b, [x0, RAIL[0], -0.092], [x1, RAIL[1], 0.092]);
        let y = (RAIL[0] + RAIL[1]) * 0.5;
        Self::glow(b, [x0 + 0.05, y - 0.005, -0.094], [x1 - 0.05, y + 0.005, 0.094]);
    }

    /// Slots of an air duct, seen from +z.
    fn vent(&self, b: &mut B, x: f32, y: f32, z: f32) {
        self.bar(b, [x - 0.17, y - 0.075, z - 0.004], [x + 0.17, y + 0.075, z + 0.006]);
        b.mat("composite_dark");
        for i in 0..4 {
            let y = y - 0.042 + 0.028 * i as f32;
            quad(b, [vec3(x - 0.14, y - 0.008, z + 0.0068), vec3(x + 0.14, y - 0.008, z + 0.0068), vec3(x + 0.14, y + 0.008, z + 0.0068), vec3(x - 0.14, y + 0.008, z + 0.0068)], |p| vec2(p.x, p.y));
        }
    }

    /// A hole that was mended: a plate of the darker batch, bolted over it.
    fn mend(&self, b: &mut B, x: f32, y: f32, w: f32, h: f32, turn: f32) {
        b.at(t(x, y, SEAL + RISE) * rz(turn), |b| {
            self.tray(b, self.dim, [-w * 0.5, w * 0.5], [-h * 0.5, h * 0.5], 0.008);
            self.bolts(b, [-w * 0.5, w * 0.5], [-h * 0.5, h * 0.5], 0.008);
        });
    }

    fn wall(&self, b: &mut B) {
        self.skin(b, &[-1.44, -0.5, 0.5, 1.44], &[[FOOT, BELT], [BELT, RAIL[0]], [RAIL[1], HEAD]]);
        self.frame(b, 2.9, &[[-1.44, 1.44]]);
        self.rail(b, -1.44, 1.44);
        self.vent(b, 0.97, 0.24, SEAL + RISE);
        b.at(ry(180.0), |b| self.vent(b, -0.97, 0.24, SEAL + RISE));
        self.mend(b, -0.86, 1.42, 0.42, 0.3, -6.0);
    }

    fn half_wall(&self, b: &mut B) {
        self.skin(b, &[-1.44, -0.5, 0.5, 1.44], &[[FOOT, BELT]]);
        for s in [-1.0f32, 1.0] {
            self.section(b, [s * 1.47 - 0.03, 0.0, -HALF], [s * 1.47 + 0.03, 1.0, HALF], true);
        }
        self.bar(b, [-1.44, 0.0, -HALF], [1.44, FOOT, HALF]);
        self.section(b, [-1.5, 1.0, -0.115], [1.5, 1.105, 0.115], true);
        for z in [-1.0f32, 1.0] {
            Self::glow(b, [-1.38, 0.991, z * 0.1 - 0.004], [1.38, 1.001, z * 0.1 + 0.004]);
        }
        self.vent(b, 0.97, 0.24, SEAL + RISE);
        self.mend(b, -0.2, 0.62, 0.34, 0.26, 5.0);
    }

    fn doorway(&self, b: &mut B) {
        let rows = [[FOOT, BELT], [BELT, RAIL[0]], [RAIL[1], HEAD]];
        self.skin(b, &[-1.44, -0.68], &rows);
        self.skin(b, &[0.68, 1.44], &rows);
        self.skin(b, &[-0.68, 0.0, 0.68], &rows[2..]);
        self.frame(b, 2.9, &[[-1.44, -0.68], [0.68, 1.44]]);
        self.rail(b, -1.44, -0.68);
        self.rail(b, 0.68, 1.44);
        for s in [-1.0f32, 1.0] {
            self.section(b, [s * 0.64 - 0.04, 0.0, -0.107], [s * 0.64 + 0.04, 2.38, 0.107], true);
            for z in [0.0f32, 180.0] {
                b.at(ry(z), |b| {
                    for y in [0.3f32, 1.15, 2.0] {
                        self.bolt(b, vec3(s * 0.64, y, 0.107));
                    }
                });
            }
        }
        self.section(b, [-0.6, 2.3, -0.107], [0.6, 2.38, 0.107], true);
        Self::glow(b, [-0.5, 2.296, -0.014], [0.5, 2.302, 0.014]);
        // Panel for the lock, dead or alive
        b.mat("composite_dark").cube(vec3(1.0, 1.3, SEAL + RISE + 0.008), vec3(0.06, 0.1, 0.01), 0.004);
        b.mat("glow_cyan").cube(vec3(1.0, 1.36, SEAL + RISE + 0.018), vec3(0.036, 0.004, 0.001), 0.0);
        self.vent(b, -1.06, 0.24, SEAL + RISE);
    }

    fn window(&self, b: &mut B) {
        let xs = [-1.44f32, -0.78, 0.78, 1.44];
        self.skin(b, &[-1.44, -0.5, 0.5, 1.44], &[[FOOT, 0.93]]);
        self.skin(b, &xs[..2], &[[0.93, RAIL[0]]]);
        self.skin(b, &xs[2..], &[[0.93, RAIL[0]]]);
        self.skin(b, &[-1.44, -0.5, 0.5, 1.44], &[[RAIL[1], HEAD]]);
        self.frame(b, 2.9, &[[-1.44, 1.44]]);
        self.rail(b, -1.44, -0.78);
        self.rail(b, 0.78, 1.44);
        for s in [-1.0f32, 1.0] {
            self.section(b, [s * 0.74 - 0.04, 0.93, -0.105], [s * 0.74 + 0.04, 2.3, 0.105], true);
        }
        self.section(b, [-0.7, 2.2, -0.105], [0.7, 2.3, 0.105], true);
        self.section(b, [-0.84, 0.93, -0.13], [0.84, 1.0, 0.13], true);
        Self::glow(b, [-0.56, 2.196, -0.012], [0.56, 2.202, 0.012]);
        // Seal and rebate of the opening, and the corners of its frame
        b.mat("composite_dark");
        for (lo, hi) in [([-0.7f32, 1.0f32], [0.7f32, 1.035f32]), ([-0.7, 2.165], [0.7, 2.2]), ([-0.7, 1.035], [-0.665, 2.165]), ([0.665, 1.035], [0.7, 2.165])] {
            let wear = std::mem::take(&mut b.wear);
            b.bx([lo[0], lo[1], -0.022], [hi[0], hi[1], 0.022], 0.0);
            b.wear = wear;
        }
        for z in [0.0f32, 180.0] {
            b.at(ry(z), |b| {
                for (x, y) in [(-0.74f32, 1.12f32), (0.74, 1.12), (-0.74, 2.08), (0.74, 2.08)] {
                    self.bolt(b, vec3(x, y, 0.105));
                }
            });
        }
        // Sun blade over the opening
        b.at(t(0.0, 2.33, 0.112) * rx(24.0), |b| self.bar(b, [-0.8, -0.005, -0.028], [0.8, 0.005, 0.022]));
        self.vent(b, 0.97, 0.24, SEAL + RISE);
    }

    /// Top and edge of a deck, `depth` thick: plates of the picture, one metre each, between edges of alloy.
    fn deck(&self, b: &mut B, depth: f32) {
        let (m, e) = (1.485f32, 0.015f32);
        b.mat("composite_dark");
        quad(b, [vec3(-m, -0.008, m), vec3(m, -0.008, m), vec3(m, -0.008, -m), vec3(-m, -0.008, -m)], |p| vec2(p.x, p.z));
        b.at(t(0.0, -0.008, 0.0) * rx(-90.0), |b| {
            for i in 0..9 {
                let (x, y) = ((i % 3) as f32 - 1.0, (i / 3) as f32 - 1.0);
                let lap = |v: f32| [(v - 0.5).max(-m), (v + 0.5).min(m)];
                self.tray(b, self.floor, lap(x), lap(y), 0.008);
                for s in [-1.0f32, 1.0] {
                    b.at(t(0.0, 0.0, 0.005), |b| self.bolt(b, vec3(x + s * 0.43, y + s * 0.43, 0.0)));
                }
            }
        });
        b.mat_id(self.alloy);
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                let uv = |p: Vec3| vec2(p.y + p.z, p.x);
                quad(b, [vec3(-1.5, -e, 1.5), vec3(1.5, -e, 1.5), vec3(m, 0.0, m), vec3(-m, 0.0, m)], uv);
                // A channel: lip, web and lower lip
                let (a, c, z) = (-0.055, 0.045 - depth, 1.488);
                quad(b, [vec3(-1.5, a, 1.5), vec3(1.5, a, 1.5), vec3(1.5, -e, 1.5), vec3(-1.5, -e, 1.5)], uv);
                quad(b, [vec3(-1.5, a, z), vec3(1.5, a, z), vec3(1.5, a, 1.5), vec3(-1.5, a, 1.5)], uv);
                quad(b, [vec3(-1.5, c, z), vec3(1.5, c, z), vec3(1.5, a, z), vec3(-1.5, a, z)], uv);
                quad(b, [vec3(-1.5, c, 1.5), vec3(1.5, c, 1.5), vec3(1.5, c, z), vec3(-1.5, c, z)], uv);
                quad(b, [vec3(-1.5, -depth, 1.5), vec3(1.5, -depth, 1.5), vec3(1.5, c, 1.5), vec3(-1.5, c, 1.5)], uv);
            });
        }
    }

    fn floor(&self, b: &mut B) {
        self.deck(b, 0.2);
        // Ceiling of the storey below: panels between the ribs
        b.at(t(0.0, -0.155, 0.0) * rx(90.0), |b| {
            for x in [[-1.42f32, -0.04], [0.04, 1.42]] {
                for y in [[-1.42f32, -0.04], [0.04, 1.42]] {
                    self.tray(b, self.ceiling, x, y, RISE);
                }
            }
        });
        for s in [-1.0f32, 1.0] {
            self.bar(b, [-1.488, -0.2, s * 1.454 - 0.034], [1.488, -0.14, s * 1.454 + 0.034]);
            self.bar(b, [s * 1.454 - 0.034, -0.2, -1.42], [s * 1.454 + 0.034, -0.14, 1.42]);
        }
        self.bar(b, [-0.04, -0.2, -1.42], [0.04, -0.14, 1.42]);
        self.bar(b, [-1.42, -0.195, -0.04], [1.42, -0.14, 0.04]);
        b.mat("composite_dark");
        quad(b, [vec3(-1.42, -0.15, -1.42), vec3(1.42, -0.15, -1.42), vec3(1.42, -0.15, 1.42), vec3(-1.42, -0.15, 1.42)], |p| vec2(p.x, p.z));
    }

    fn foundation(&self, b: &mut B) {
        self.deck(b, 0.22);
        for (sx, sz) in [(-1.0f32, -1.0f32), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0)] {
            self.section(b, [sx * 1.394 - 0.1, -1.5, sz * 1.394 - 0.1], [sx * 1.394 + 0.1, -0.22, sz * 1.394 + 0.1], true);
        }
        for side in 0..4 {
            b.at(ry(90.0 * side as f32), |b| {
                b.at(t(0.0, 0.0, 1.36), |b| {
                    self.clad(b, self.panel, &[-1.3, -0.45, 0.45, 1.3], &[[-1.22, -0.32]], true);
                });
                self.bar(b, [-1.3, -1.5, 1.3], [1.3, -1.22, 1.43]);
                self.bar(b, [-1.3, -0.32, 1.3], [1.3, -0.22, 1.43]);
                Self::glow(b, [-1.2, -0.276, 1.428], [1.2, -0.264, 1.434]);
                for y in [-0.4f32, -1.35] {
                    self.bolt(b, vec3(-1.4, y, 1.4935));
                    self.bolt(b, vec3(1.4, y, 1.4935));
                }
                if side % 2 == 0 {
                    b.at(t(0.0, 0.0, 1.36), |b| {
                        self.vent(b, 0.87, -1.05, SEAL + RISE);
                        self.mend(b, 0.1, -0.7, 0.4, 0.28, 7.0);
                    });
                }
            });
        }
    }

    fn door(&self, b: &mut B) {
        let (w, h) = (1.18f32, 2.27f32);
        let wear = std::mem::take(&mut b.wear);
        b.mat("composite_dark").cube(vec3(0.595, 1.14, 0.0), vec3(0.545, 1.09, 0.026), 0.0);
        for x in [[0.01f32, 0.07], [w - 0.06, w]] {
            self.bar(b, [x[0], 0.005, -0.036], [x[1], h + 0.005, 0.036]);
        }
        for y in [[0.005f32, 0.09], [1.12, 1.2], [h - 0.055, h + 0.005]] {
            self.bar(b, [0.07, y[0], -0.034], [w - 0.06, y[1], 0.034]);
        }
        for side in [0.0f32, 180.0] {
            b.at(t(0.595, 0.0, 0.0) * ry(side), |b| {
                b.wear = wear;
                b.at(t(0.0, 0.0, 0.026), |b| {
                    let mat = if side == 0.0 { self.panel } else { self.dim };
                    self.tray(b, mat, [-0.525, 0.525], [0.09, 1.12], 0.016);
                    self.tray(b, mat, [-0.525, 0.525], [1.2, h - 0.055], 0.016);
                });
                b.wear = 0.0;
                Self::glow(b, [-0.5, 1.155, 0.032], [0.3, 1.165, 0.036]);
                b.mat("label").decal(vec3(0.0, 0.16, 0.0425), vec3(0.4, 0.0, 0.0), vec3(0.0, 0.05, 0.0), label("hazard"));
            });
            // Lock with its light, and a bar to pull on
            let z = if side == 0.0 { 1.0f32 } else { -1.0 };
            b.mat("composite_dark").cube(vec3(1.03, 1.16, z * 0.04), vec3(0.05, 0.085, 0.008), 0.003);
            b.mat("glow_green").cube(vec3(1.03, 1.205, z * 0.0485), vec3(0.02, 0.005, 0.001), 0.0);
            b.mat_id(self.alloy);
            b.tube(&[vec3(0.97, 0.72, z * 0.04), vec3(0.97, 0.74, z * 0.075), vec3(0.97, 1.0, z * 0.075), vec3(0.97, 1.02, z * 0.04)], 0.012, 6);
        }
        b.wear = wear;
    }

    fn roof(&self, b: &mut B) {
        let l = 1.5 / FRAC_1_SQRT_2;
        b.at(t(0.0, 1.5, 0.0) * rx(45.0), |b| {
            let rows = [[-l + 0.03, -0.72], [-0.72, 0.72], [0.72, l - 0.03]];
            let cols = [[-1.46f32, -0.5], [-0.5, 0.5], [0.5, 1.46]];
            // Outside: local y of the panels points up the slope
            b.at(t(0.0, 0.05, 0.0) * rx(-90.0), |b| {
                b.mat("composite_dark");
                quad(b, [vec3(-1.5, -l, 0.0), vec3(1.5, -l, 0.0), vec3(1.5, l, 0.0), vec3(-1.5, l, 0.0)], |p| vec2(p.x, p.y));
                for (i, x) in cols.into_iter().enumerate() {
                    for (k, y) in rows.into_iter().enumerate() {
                        let mat = if (i + 2 * k) % 5 == 3 { self.dim } else { self.panel };
                        self.tray(b, mat, x, y, 0.028);
                        self.bolt(b, vec3(x[0] + 0.05, y[1] - 0.05, 0.028));
                        self.bolt(b, vec3(x[1] - 0.05, y[0] + 0.05, 0.028));
                    }
                }
                for x in [-0.5f32, 0.5] {
                    Self::glow(b, [x - 0.004, -l + 0.1, 0.0], [x + 0.004, l - 0.1, 0.008]);
                }
            });
            // Seams that stand up over the joints of two pieces, and the ridge
            for s in [-1.0f32, 1.0] {
                self.section(b, [s * 1.48 - 0.02, -0.05, -l], [s * 1.48 + 0.02, 0.096, l], true);
                self.bar(b, [-1.46, -0.05, s * (l - 0.015) - 0.015], [1.46, 0.076, s * (l - 0.015) + 0.015]);
            }
            // Ceiling below it
            b.at(t(0.0, -0.045, 0.0) * rx(90.0), |b| {
                b.mat("composite_dark");
                quad(b, [vec3(-1.46, -l, 0.0), vec3(1.46, -l, 0.0), vec3(1.46, l, 0.0), vec3(-1.46, l, 0.0)], |p| vec2(p.x, p.y));
                for x in cols {
                    for y in [[-l + 0.04, -0.05], [0.05, l - 0.04]] {
                        self.tray(b, self.ceiling, x, y, 0.02);
                    }
                }
            });
            for x in [-1.43f32, -0.5, 0.5, 1.43] {
                self.bar(b, [x - 0.03, -0.11, -l + 0.08], [x + 0.03, -0.045, l - 0.08]);
            }
            self.bar(b, [-1.4, -0.1, -0.05], [1.4, -0.045, 0.05]);
        });
        // Gutter along the low edge, closes the gap above the wall
        self.section(b, [-1.5, -0.14, 1.37], [1.5, 0.08, 1.47], true);
    }

    fn stairs(&self, b: &mut B) {
        let x = 1.36f32;
        let seal = crate::mats::Mat::by_name("composite_dark");
        flight(b, x, self.panel, seal);
        // Panels below, like those of a ceiling: local y runs up the slope, z out of it
        let (foot, head) = (vec3(0.0, 0.0, 1.1), vec3(0.0, 2.55, -1.5));
        let (up, long) = ((head - foot).normalize(), foot.distance(head));
        let slope = Mat3::from_cols(-Vec3::X, up, -Vec3::X.cross(up));
        let third = x / 1.5;
        b.at(Affine3A::from_mat3_translation(slope, foot), |b| {
            for row in 0..4 {
                let y = [0.03, 0.03 + (long - 0.04) * 0.25].map(|y| y + (long - 0.04) * 0.25 * row as f32);
                for i in 0..3 {
                    self.tray(b, self.under, [third * i as f32 - x, third * (i + 1) as f32 - x], y, 0.014);
                }
            }
        });
        b.at(t(0.0, 2.775, -1.5) * ry(180.0), |b| self.tray(b, self.under, [-x, x], [-0.22, 0.225], 0.01));
        for i in 0..10 {
            // Step i has its top at 0.3 (i + 1)
            let (y, z) = (0.3 * (i + 1) as f32, 1.5 - 0.3 * i as f32);
            b.mat("composite_dark");
            quad(b, [vec3(-x, y - 0.3, z - 0.006), vec3(x, y - 0.3, z - 0.006), vec3(x, y - 0.03, z - 0.006), vec3(-x, y - 0.03, z - 0.006)], |p| vec2(p.x, p.y));
            // Plate with a nosing of alloy and a strip of light under it
            b.mat_id(self.floor);
            let u = b.rng.f();
            quad(b, [vec3(-1.4, y, z - 0.04), vec3(1.4, y, z - 0.04), vec3(1.4, y, z - 0.3), vec3(-1.4, y, z - 0.3)], |p| vec2(p.x / MODULE + u, 0.12 + (z - p.z) / MODULE));
            self.bar(b, [-1.4, y - 0.035, z - 0.045], [1.4, y + 0.002, z]);
            Self::glow(b, [-1.2, y - 0.045, z - 0.008], [1.2, y - 0.036, z - 0.003]);
            // Ends of the plate, which stands out over the sides
            b.mat_id(self.alloy);
            for s in [-1.0f32, 1.0] {
                let (e, back) = (s * 1.4, z - 0.3);
                let (near, far) = if s > 0.0 { (z - 0.04, back) } else { (back, z - 0.04) };
                quad(b, [vec3(e, y - 0.035, near), vec3(e, y - 0.035, far), vec3(e, y, far), vec3(e, y, near)], |p| vec2(p.y, p.z));
                quad(b, [vec3(s * 1.36, y - 0.035, far), vec3(e, y - 0.035, far), vec3(e, y - 0.035, near), vec3(s * 1.36, y - 0.035, near)], |p| vec2(p.x, p.z));
            }
        }
    }

    fn pillar(&self, b: &mut B) {
        self.section(b, [-0.11, 0.0, -0.11], [0.11, 2.9, 0.11], false);
        for y in [[0.0f32, 0.07], [2.83, 2.9]] {
            self.section(b, [-0.15, y[0], -0.15], [0.15, y[1], 0.15], true);
        }
        for side in 0..4 {
            b.at(ry(90.0 * side as f32) * t(0.0, 0.0, 0.115), |b| {
                for y in [[0.09f32, 0.94], [0.98, 1.92], [1.96, 2.81]] {
                    self.tray(b, self.panel, [-0.138, 0.138], y, 0.026);
                }
                for y in [0.2f32, 2.7] {
                    self.bolt(b, vec3(0.0, y, 0.026));
                }
            });
        }
        for y in [0.96f32, 1.94] {
            b.mat("glow_cyan").cube(vec3(0.0, y, 0.0), vec3(0.113, 0.008, 0.113), 0.0);
        }
    }

    fn fence(&self, b: &mut B) {
        for s in [-1.0f32, 1.0] {
            self.section(b, [s * 1.43 - 0.07, 0.0, -0.06], [s * 1.43 + 0.07, 1.6, 0.06], true);
            Self::glow(b, [s * 1.43 - 0.03, 1.35, -0.0615], [s * 1.43 + 0.03, 1.45, 0.0615]);
        }
        for y in [0.09f32, 0.98, 1.5] {
            self.bar(b, [-1.36, y - 0.025, -0.035], [1.36, y + 0.025, 0.035]);
        }
        // Panels below, blades above them
        b.mat("composite_dark");
        for turn in [0.0f32, 180.0] {
            b.at(ry(turn), |b| {
                b.mat("composite_dark");
                quad(b, [vec3(-1.36, 0.11, 0.008), vec3(1.36, 0.11, 0.008), vec3(1.36, 0.96, 0.008), vec3(-1.36, 0.96, 0.008)], |p| vec2(p.x, p.y));
                b.at(t(0.0, 0.0, 0.008), |b| {
                    for x in [[-1.36f32, -0.45], [-0.45, 0.45], [0.45, 1.36]] {
                        let mat = if turn == 0.0 { self.panel } else { self.dim };
                        self.tray(b, mat, x, [0.115, 0.955], 0.016);
                    }
                });
            });
        }
        for y in [1.11f32, 1.24, 1.37] {
            b.at(t(0.0, y, 0.0) * rx(-28.0), |b| self.bar(b, [-1.36, -0.045, -0.007], [1.36, 0.045, 0.007]));
        }
    }
}
