//! Masonry that crumbles: walls and floors with openings, lost plaster and broken edges, and what goes with them.

use std::collections::HashMap;

use glam::{Vec2, Vec3, vec2, vec3};

use crate::mb::{B, MeshData, planar_uv, rx, ry, rz, t};
use crate::noise::fbm;

#[derive(Clone, Copy)]
pub struct Hole {
    pub x: f32,
    pub w: f32,
    pub y0: f32,
    pub y1: f32,
}

/// Solid where positive, in metres to the break.
pub type Field<'a> = &'a dyn Fn(Vec2) -> f32;

/// Smooth noise around 0, about -1 to 1, with features of `size` metres.
pub fn patch(p: Vec2, size: f32, seed: u32) -> f32 {
    fbm(p.extend(seed as f32 * 7.3) / size, 4, 256, seed) * 1.7
}

fn grid(lo: f32, hi: f32, step: f32, cuts: impl Iterator<Item = f32>) -> Vec<f32> {
    let mut at: Vec<f32> = cuts.filter(|&c| c > lo + 0.01 && c < hi - 0.01).chain([lo, hi]).collect();
    at.sort_by(f32::total_cmp);
    at.dedup_by(|a, b| (*a - *b).abs() < 0.01);
    let mut out = vec![at[0]];
    for w in at.windows(2) {
        let n = ((w[1] - w[0]) / step).ceil().max(1.0);
        out.extend((1..=n as i32).map(|i| w[0] + (w[1] - w[0]) * i as f32 / n));
    }
    out
}

/// One layer of a wall in the xy plane.
pub struct Crust<'a> {
    pub lo: Vec2,
    pub hi: Vec2,
    pub holes: &'a [Hole],
    pub step: f32,
    /// The face looks from `back` to `front`.
    pub back: f32,
    pub front: f32,
    pub solid: Field<'a>,
    pub both: bool,
    /// Front faces that lie under another layer are left out where this is positive.
    pub hidden: Option<Field<'a>>,
    /// Metres between the points of a torn break inside a cell; 0 cuts every cell straight through.
    pub torn: f32,
}

/// Where the field changes its sign between a point inside and one outside of it.
fn crossing(f: Field, mut solid: Vec2, mut gone: Vec2) -> Vec2 {
    for _ in 0..10 {
        let m = (solid + gone) * 0.5;
        *(if f(m) > 0.0 { &mut solid } else { &mut gone }) = m;
    }
    (solid + gone) * 0.5
}

fn turn(a: Vec2, b: Vec2, c: Vec2) -> f32 {
    (b - a).perp_dot(c - a)
}

/// No edge of the outline touches another one.
fn simple(p: &[Vec2]) -> bool {
    let n = p.len();
    (0..n).all(|i| {
        let (a, b) = (p[i], p[(i + 1) % n]);
        (i + 2..n).filter(|&j| (j + 1) % n != i).all(|j| {
            let (c, d) = (p[j], p[(j + 1) % n]);
            turn(a, b, c) * turn(a, b, d) > 0.0 || turn(c, d, a) * turn(c, d, b) > 0.0
        })
    })
}

/// Triangles of a simple outline that runs counterclockwise.
fn ears(p: &[Vec2]) -> Vec<[usize; 3]> {
    let mut left: Vec<usize> = (0..p.len()).collect();
    let mut out = Vec::with_capacity(p.len() - 2);
    while left.len() > 3 {
        let n = left.len();
        let ear = |k: usize| [left[(k + n - 1) % n], left[k], left[(k + 1) % n]];
        let free = |&k: &usize| {
            let e = ear(k);
            let [a, b, c] = e.map(|i| p[i]);
            turn(a, b, c) > 1e-7 && left.iter().filter(|i| !e.contains(i)).all(|&i| turn(a, b, p[i]) < 0.0 || turn(b, c, p[i]) < 0.0 || turn(c, a, p[i]) < 0.0)
        };
        // The shortest cut first: fewer slivers
        let cut = |k: usize| p[ear(k)[0]].distance_squared(p[ear(k)[2]]);
        let k = (0..n).filter(free).min_by(|&a, &b| cut(a).total_cmp(&cut(b))).unwrap_or(0);
        out.push(ear(k));
        left.remove(k);
    }
    out.push([left[0], left[1], left[2]]);
    out
}

impl Crust<'_> {
    /// Points of the break between `p` and `q` in the cell from `lo` to `hi`: each goes to where the field changes its
    /// sign, at most `reach` of the way between its neighbours to the side.
    fn tear(&self, p: Vec2, q: Vec2, lo: Vec2, hi: Vec2, reach: f32, out: &mut Vec<Vec2>) {
        let l = p.distance(q);
        if l < self.torn * 1.4 {
            return;
        }
        const STEPS: i32 = 6;
        let (m, n) = ((p + q) * 0.5, (q - p).perp() / l);
        let at = |k: i32| m + n * l * reach * k as f32 / STEPS as f32;
        let inside = (self.solid)(m) > 0.0;
        let found = (1..=STEPS).flat_map(|k| [k, -k]).find(|&k| ((self.solid)(at(k)) > 0.0) != inside);
        let x = found.map_or(m, |k| {
            let (near, far) = (at(k - k.signum()), at(k));
            if inside { crossing(self.solid, near, far) } else { crossing(self.solid, far, near) }
        });
        let edge = (hi - lo) * 0.03;
        let x = x.clamp(lo + edge, hi - edge);
        if x.distance(p).min(x.distance(q)) < 0.01 {
            return;
        }
        self.tear(p, x, lo, hi, reach, out);
        out.push(x);
        self.tear(x, q, lo, hi, reach, out);
    }

    /// Adds the layer in the current material. Returns middles and outward directions of the breaks.
    pub fn build(&self, b: &mut B) -> Vec<(Vec2, Vec2)> {
        let xs = grid(self.lo.x, self.hi.x, self.step, self.holes.iter().flat_map(|o| [o.x - o.w * 0.5, o.x + o.w * 0.5]));
        let ys = grid(self.lo.y, self.hi.y, self.step, self.holes.iter().flat_map(|o| [o.y0, o.y1]));
        let (nx, ny) = (xs.len() - 1, ys.len() - 1);
        let open = |i: isize, j: isize| {
            if i < 0 || j < 0 || i as usize >= nx || j as usize >= ny {
                return true;
            }
            let c = vec2(xs[i as usize] + xs[i as usize + 1], ys[j as usize] + ys[j as usize + 1]) * 0.5;
            self.holes.iter().any(|o| (c.x - o.x).abs() < o.w * 0.5 && c.y > o.y0 && c.y < o.y1)
        };
        let eval = |f: Field, i: usize, j: usize| f(vec2(xs[i], ys[j]));
        let solid: Vec<f32> = (0..=ny).flat_map(|j| (0..=nx).map(move |i| (i, j))).map(|(i, j)| eval(self.solid, i, j)).collect();
        let covered: Option<Vec<f32>> =
            self.hidden.map(|h| (0..=ny).flat_map(|j| (0..=nx).map(move |i| (i, j))).map(|(i, j)| eval(h, i, j)).collect());
        let mut m = MeshData::default();
        let mut seen: HashMap<(i32, i32, u8), u32> = HashMap::new();
        let facing = (self.front - self.back).signum();
        let mut breaks = Vec::new();
        for j in 0..ny {
            for i in 0..nx {
                if open(i as isize, j as isize) {
                    continue;
                }
                let at = [(i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)];
                let v = at.map(|(i, j)| solid[j * (nx + 1) + i]);
                if v.iter().all(|&v| v <= 0.0) {
                    continue;
                }
                // Clipped cell. Every corner knows which side the edge after it lies on, 4 is the break.
                let mut poly: Vec<(Vec2, u8, bool)> = Vec::with_capacity(6);
                for k in 0..4 {
                    let n = (k + 1) % 4;
                    let (p, q) = (vec2(xs[at[k].0], ys[at[k].1]), vec2(xs[at[n].0], ys[at[n].1]));
                    if v[k] > 0.0 {
                        poly.push((p, k as u8, false));
                    }
                    if (v[k] > 0.0) != (v[n] > 0.0) {
                        let s = if self.torn == 0.0 {
                            v[k] / (v[k] - v[n])
                        } else {
                            let x = if v[k] > 0.0 { crossing(self.solid, p, q) } else { crossing(self.solid, q, p) };
                            x.distance(p) / q.distance(p)
                        };
                        poly.push((p.lerp(q, s.clamp(0.02, 0.98)), if v[k] > 0.0 { 4 } else { k as u8 }, true));
                    }
                }
                if poly.len() < 3 {
                    continue;
                }
                let mut faces: Option<Vec<[usize; 3]>> = None;
                if self.torn > 0.0 && poly.iter().any(|c| c.1 == 4) {
                    let (lo, hi) = (vec2(xs[i], ys[j]), vec2(xs[i + 1], ys[j + 1]));
                    // Deep bays first, flatter ones where they would run into each other
                    for reach in [0.5, 0.25, 0.1] {
                        let mut torn = Vec::with_capacity(24);
                        for k in 0..poly.len() {
                            torn.push(poly[k]);
                            if poly[k].1 == 4 {
                                let mut points = Vec::new();
                                self.tear(poly[k].0, poly[(k + 1) % poly.len()].0, lo, hi, reach, &mut points);
                                torn.extend(points.into_iter().map(|x| (x, 4, true)));
                            }
                        }
                        let outline: Vec<Vec2> = torn.iter().map(|c| c.0).collect();
                        if simple(&outline) {
                            faces = Some(ears(&outline));
                            poly = torn;
                            break;
                        }
                    }
                }
                let faces = faces.unwrap_or_else(|| (1..poly.len() - 1).map(|k| [0, k, k + 1]).collect());
                let mut vertex = |p: Vec2, back: bool, worn: bool, m: &mut MeshData| {
                    let key = ((p.x * 2000.0).round() as i32, (p.y * 2000.0).round() as i32, u8::from(back) + 2 * u8::from(worn));
                    *seen.entry(key).or_insert_with(|| {
                        let at = p.extend(if back { self.back } else { self.front });
                        m.paint.push(vec3(0.0, 0.0, if worn { 0.55 } else { 0.0 }));
                        m.push(at, Vec3::Z * if back { -facing } else { facing }, planar_uv(at, Vec3::Z))
                    })
                };
                let under = covered.as_ref().is_some_and(|c| at.iter().all(|&(i, j)| c[j * (nx + 1) + i] > 0.0));
                for back in [false, true] {
                    if (back && !self.both) || (!back && under) {
                        continue;
                    }
                    let ids: Vec<u32> = poly.iter().map(|&(p, _, worn)| vertex(p, back, worn, &mut m)).collect();
                    for f in &faces {
                        let tri = f.map(|k| ids[k]);
                        m.idx.extend(if back == (facing > 0.0) { [tri[0], tri[2], tri[1]] } else { tri });
                    }
                }
                for k in 0..poly.len() {
                    let ((p, side, _), (q, ..)) = (poly[k], poly[(k + 1) % poly.len()]);
                    let (i, j) = (i as isize, j as isize);
                    let edge = match side {
                        0 => open(i, j - 1),
                        1 => open(i + 1, j),
                        2 => open(i, j + 1),
                        3 => open(i - 1, j),
                        _ => true,
                    };
                    if !edge || p.distance(q) < 1e-3 || (self.front - self.back).abs() < 0.002 {
                        continue;
                    }
                    let d = (q - p).normalize();
                    let n = vec2(d.y, -d.x);
                    if side == 4 {
                        breaks.push(((p + q) * 0.5, n));
                    }
                    // A break is not cut clean through
                    let bulge = if side == 4 && self.both { n * (self.front - self.back).abs() * 0.18 } else { Vec2::ZERO };
                    let mid = (self.front + self.back) * 0.5;
                    let rows = [p.extend(self.front), q.extend(self.front), (q + bulge).extend(mid), (p + bulge).extend(mid), q.extend(self.back), p.extend(self.back)];
                    let quads: &[[usize; 4]] = if bulge == Vec2::ZERO { &[[0, 1, 4, 5]] } else { &[[0, 1, 2, 3], [3, 2, 4, 5]] };
                    for quad in quads {
                        let base = m.pos.len() as u32;
                        for &r in quad {
                            let along = if d.x.abs() > d.y.abs() { rows[r].x } else { rows[r].y };
                            m.paint.push(Vec3::ZERO);
                            m.push(rows[r], n.extend(0.0), vec2(along, rows[r].z));
                        }
                        let tri = [base, base + 1, base + 2, base, base + 2, base + 3];
                        m.idx.extend(if facing > 0.0 { [tri[0], tri[2], tri[1], tri[3], tri[5], tri[4]] } else { tri });
                    }
                }
            }
        }
        b.add(m);
        breaks
    }
}

/// A wall along x, outside towards +z, centred on z = 0, standing on y = 0.
pub struct Wall<'a> {
    pub len: f32,
    pub h: f32,
    pub thick: f32,
    pub holes: &'a [Hole],
    /// Plaster outside and inside over the core; empty for bare masonry.
    pub out: &'a str,
    pub core: &'a str,
    pub inn: &'a str,
    /// Share of plaster that is gone, about 0 to 1.
    pub loss: [f32; 2],
    pub step: f32,
    /// Metres between the points of the plaster's outline.
    pub torn: f32,
    pub seed: u32,
    pub solid: Field<'a>,
}

pub const WHOLE: Field<'static> = &|_| 1.0;

impl Default for Wall<'_> {
    fn default() -> Self {
        Self { len: 1.0, h: 1.0, thick: 0.2, holes: &[], out: "", core: "brick_old", inn: "", loss: [0.25; 2], step: 0.3, torn: 0.11, seed: 1, solid: WHOLE }
    }
}

impl Wall<'_> {
    pub fn build(&self, b: &mut B) -> Vec<(Vec2, Vec2)> {
        const COAT: f32 = 0.022;
        let (lo, hi) = (vec2(-self.len * 0.5, 0.0), vec2(self.len * 0.5, self.h));
        // Plaster goes first at the foot, below openings and near breaks
        let coat = |p: Vec2, side: usize| {
            let foot = (1.0 - p.y / 0.7).max(0.0) * 0.35;
            let sills = self.holes.iter().filter(|o| o.y0 > 0.3).map(|o| {
                let d = vec2(((p.x - o.x).abs() - o.w * 0.5).max(0.0), if p.y > o.y1 { p.y - o.y1 } else { (o.y0 - p.y).max(0.0) });
                0.22 * (1.0 - d.length() / 0.5).max(0.0)
            });
            let near = sills.fold(foot, f32::max);
            let f = 0.75 - self.loss[side] * 1.35 - near * (0.3 + self.loss[side]).min(1.0) + patch(p, 1.7, self.seed + side as u32 * 31);
            // Bays and tongues of the break line
            let bays = 0.17 * patch(p, 0.55, self.seed + 5 + side as u32 * 31) + 0.08 * patch(p, 0.2, self.seed + 9);
            (f * 0.6 + bays).min((self.solid)(p) - 0.07 - 0.05 * patch(p, 0.3, self.seed))
        };
        let (coat_out, coat_in) = (|p: Vec2| coat(p, 0), |p: Vec2| coat(p, 1));
        let half = self.thick * 0.5;
        let front = if self.out.is_empty() { half } else { half - COAT };
        let back = if self.inn.is_empty() { -half } else { -half + COAT };
        let covered = |p: Vec2| coat_out(p) - 0.02;
        let layer = |back: f32, front: f32, solid| Crust { lo, hi, holes: self.holes, step: self.step, back, front, solid, both: false, hidden: None, torn: 0.0 };
        b.mat(self.core);
        let breaks = Crust {
            both: self.inn.is_empty(),
            hidden: if self.out.is_empty() { None } else { Some(&covered) },
            ..layer(back, front, self.solid)
        }
        .build(b);
        if !self.out.is_empty() {
            b.mat(self.out);
            Crust { torn: self.torn, ..layer(front, half, &coat_out) }.build(b);
        }
        if !self.inn.is_empty() {
            let hidden = |p: Vec2| coat_in(p) - 0.02;
            b.mat(self.core);
            // Only the inner face, its rim belongs to the core above
            Crust { hidden: Some(&hidden), ..layer(back + 0.001, back, self.solid) }.build(b);
            b.mat(self.inn);
            Crust { torn: self.torn, ..layer(back, -half, &coat_in) }.build(b);
        }
        breaks
    }
}

/// Rods that stick out of a break, in the plane of the crust.
pub fn rods(b: &mut B, breaks: &[(Vec2, Vec2)], z: f32, share: f32, down: Vec3) {
    b.mat("rust");
    for &(p, n) in breaks {
        if b.rng.f() > share {
            continue;
        }
        let l = b.rng.range(0.18, 0.75);
        let (a, d) = (p.extend(z), n.extend(b.rng.range(-0.15, 0.15)));
        let sag = down * l * b.rng.range(0.0, 0.7) + vec3(b.rng.range(-0.1, 0.1), b.rng.range(-0.1, 0.1), 0.0) * l;
        b.tube(&[a - d * 0.1, a + d * l * 0.45, a + d * l + sag], 0.011, 4);
    }
}

#[derive(Clone, Copy, PartialEq)]
pub enum Fill {
    Boards,
    Glass,
    Bars,
    /// Frame without glass
    Open,
    /// Not even a frame
    Gone,
}

/// Window for an opening in a wall `thick` deep: sill, frame, casements, and what is left of the glass.
pub fn window(b: &mut B, o: Hole, thick: f32, frame: &str, fill: Fill) {
    // Thin bars would spend too many triangles on their edges
    let wear = std::mem::take(&mut b.wear);
    window_bare(b, o, thick, frame, fill);
    b.wear = wear;
}

fn window_bare(b: &mut B, o: Hole, thick: f32, frame: &str, fill: Fill) {
    let (x0, x1) = (o.x - o.w * 0.5, o.x + o.w * 0.5);
    let half = thick * 0.5;
    // Sloping sill with a drip edge
    b.at(t(o.x, o.y0 - 0.005, half) * rx(7.0), |b| {
        b.mat("concrete_old").bx([-o.w * 0.5 - 0.07, -0.05, -0.08], [o.w * 0.5 + 0.07, 0.0, 0.07], 0.008);
    });
    if fill == Fill::Gone {
        return;
    }
    let (f, d, z) = (0.055, 0.032, half * 0.15);
    let bar = |b: &mut B, lo: [f32; 2], hi: [f32; 2], d: f32| {
        b.bx([lo[0], lo[1], z - d], [hi[0], hi[1], z + d], 0.0);
    };
    b.mat(frame);
    bar(b, [x0, o.y0], [x0 + f, o.y1], d);
    bar(b, [x1 - f, o.y0], [x1, o.y1], d);
    bar(b, [x0 + f, o.y1 - f], [x1 - f, o.y1], d);
    bar(b, [x0 + f, o.y0], [x1 - f, o.y0 + f], d);
    let n = (o.w / 0.85).round().max(1.0) as i32;
    let tall = o.y1 - o.y0 > 1.1;
    let split = if tall { o.y1 - (o.y1 - o.y0) * 0.3 } else { o.y1 - f };
    let cell = (o.w - 2.0 * f) / n as f32;
    if tall {
        bar(b, [x0 + f, split - 0.025], [x1 - f, split + 0.025], d * 0.9);
    }
    for i in 0..n {
        let (l, r) = (x0 + f + cell * i as f32, x0 + f + cell * (i + 1) as f32);
        if i > 0 {
            b.mat(frame);
            bar(b, [l - 0.025, o.y0 + f], [l + 0.025, o.y1 - f], d * 0.9);
        }
        let swing = if fill != Fill::Boards && fill != Fill::Bars && b.rng.f() < 0.22 { b.rng.range(-75.0, -25.0) } else { 0.0 };
        let (cw, ch) = (cell - 0.05, split - o.y0 - f - 0.03);
        // Casement, some hang open
        let droop = if swing != 0.0 { b.rng.range(-3.0, 0.0) } else { 0.0 };
        b.at(t(l + 0.025, o.y0 + f, z) * ry(swing) * rz(droop), |b| {
            b.mat(frame);
            for (a, c) in [([0.0, 0.0], [0.04, ch]), ([cw - 0.04, 0.0], [cw, ch]), ([0.04, 0.0], [cw - 0.04, 0.045]), ([0.04, ch - 0.04], [cw - 0.04, ch])] {
                b.bx([a[0], a[1], -0.02], [c[0], c[1], 0.02], 0.0);
            }
            if fill == Fill::Glass {
                shards(b, vec2(0.04, 0.045), vec2(cw - 0.04, ch - 0.04));
            }
        });
        if fill == Fill::Glass && tall {
            b.at(t(0.0, 0.0, z), |b| shards(b, vec2(l + 0.02, split + 0.02), vec2(r - 0.02, o.y1 - f)));
        }
    }
    match fill {
        Fill::Boards => {
            let n = ((o.y1 - o.y0) / 0.22) as i32;
            for i in 0..n {
                if b.rng.f() < 0.16 {
                    continue;
                }
                let y = o.y0 + (i as f32 + 0.5) * (o.y1 - o.y0) / n as f32;
                let kind = b.rng.below(3);
                b.mat(["wood", "wood_dark", "planks"][kind]);
                let slope = if b.rng.f() < 0.15 { b.rng.range(-14.0, 14.0) } else { b.rng.range(-2.5, 2.5) };
                let off = b.rng.range(-0.06, 0.06);
                b.at(t(o.x + off, y, half + 0.014) * rz(slope), |b| {
                    b.plank(Vec3::ZERO, vec3(o.w * 0.5 + 0.13, 0.085, 0.012));
                    b.mat("rust");
                    for s in [-1.0f32, 1.0] {
                        b.cube(vec3(s * (o.w * 0.5 + 0.06), 0.03, 0.013), vec3(0.008, 0.008, 0.003), 0.0);
                    }
                });
            }
        }
        Fill::Bars => {
            b.mat("rust_dark");
            let n = (o.w / 0.14) as i32;
            for i in 1..n {
                let x = x0 + o.w * i as f32 / n as f32;
                b.cyl(vec3(x, o.y0, half * 0.7), vec3(x, o.y1, half * 0.7), 0.01, 0.01, 5);
            }
            for y in [o.y0 + 0.2, o.y1 - 0.2] {
                b.bx([x0, y - 0.018, half * 0.7 - 0.006], [x1, y + 0.018, half * 0.7 + 0.006], 0.0);
            }
        }
        _ => {}
    }
}

/// Teeth of glass in a frame from `lo` to `hi`, sometimes a whole pane.
fn shards(b: &mut B, lo: Vec2, hi: Vec2) {
    let size = hi - lo;
    if size.min_element() < 0.05 {
        return;
    }
    b.mat("glass");
    let luck = b.rng.f();
    if luck < 0.22 {
        b.bx([lo.x, lo.y, -0.002], [hi.x, hi.y, 0.002], 0.0);
        return;
    }
    if luck > 0.72 {
        return;
    }
    // Triangles that stand on the frame
    for k in 0..b.rng.below(3) + 2 {
        let l = b.rng.range(0.12, 0.6) * size.min_element();
        let (a, c, tip) = match k % 4 {
            0 => (vec2(lo.x, lo.y), vec2(lo.x + l * 1.3, lo.y), vec2(lo.x, lo.y + l * 1.6)),
            1 => (vec2(hi.x, hi.y), vec2(hi.x - l, hi.y), vec2(hi.x, hi.y - l * 1.9)),
            2 => (vec2(hi.x - l * 1.4, lo.y), vec2(hi.x, lo.y), vec2(hi.x, lo.y + l)),
            _ => (vec2(lo.x + l * 1.2, hi.y), vec2(lo.x, hi.y), vec2(lo.x, hi.y - l * 1.2)),
        };
        b.extrude(&[a, c, tip.clamp(lo, hi)], 0.004, 0.0);
    }
}

/// Slack line between two points.
pub fn line(b: &mut B, from: Vec3, to: Vec3, sag: f32, r: f32) {
    let n = 7;
    let path: Vec<Vec3> = (0..=n)
        .map(|i| {
            let f = i as f32 / n as f32;
            from.lerp(to, f) - Vec3::Y * sag * 4.0 * f * (1.0 - f)
        })
        .collect();
    b.tube(&path, r, 4);
}
