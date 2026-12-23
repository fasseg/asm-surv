//! Organic bodies: rounded cones blended into a distance field, turned into a skinned surface,
//! unwrapped into charts and painted by functions of the position.

use std::collections::{BTreeMap, HashMap};

use cooker::scene::Image;
use glam::{IVec3, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::mb::MeshData;
use crate::rig::skin_from;
use crate::tex::linear_to_srgb;

/// A cone with rounded ends from `a` to `b`. Hair grows from `a` towards `b`.
#[derive(Clone, Debug)]
pub struct Shape {
    pub bone: String,
    pub a: Vec3,
    pub b: Vec3,
    pub ra: f32,
    pub rb: f32,
    /// Stretch along the model's axes.
    pub scale: Vec3,
    /// Blending radius
    pub k: f32,
    pub cut: bool,
    /// Also on the other side, with `_r` turned into `_l`.
    pub pair: bool,
    /// Shapes of different groups meet in a crease.
    pub group: usize,
    /// Half size of a box with corners of radius `ra` around `a`, instead of a capsule
    pub block: Option<Vec3>,
}

pub fn s(bone: &str, a: [f32; 3], b: [f32; 3], ra: f32, rb: f32) -> Shape {
    Shape { bone: bone.into(), a: a.into(), b: b.into(), ra, rb, scale: Vec3::ONE, k: 0.04, cut: false, pair: false, group: 0, block: None }
}

/// A box with rounded edges.
pub fn block(bone: &str, c: [f32; 3], half: [f32; 3], r: f32) -> Shape {
    Shape { block: Some(half.into()), ..s(bone, c, c, r, r) }
}

impl Shape {
    pub fn sq(mut self, x: f32, y: f32, z: f32) -> Self {
        self.scale = vec3(x, y, z);
        self
    }
    pub fn k(mut self, k: f32) -> Self {
        self.k = k;
        self
    }
    pub fn cut(mut self) -> Self {
        self.cut = true;
        self
    }
    pub fn pair(mut self) -> Self {
        self.pair = true;
        self
    }
    pub fn group(mut self, g: usize) -> Self {
        self.group = g;
        self
    }
}

struct Solid {
    bone: usize,
    a: Vec3,
    ab: Vec3,
    inv: Vec3,
    ra: f32,
    rb: f32,
    k: f32,
    cut: bool,
    group: usize,
    flow: Vec3,
    block: Option<Vec3>,
}

impl Solid {
    fn distance(&self, p: Vec3) -> f32 {
        if let Some(half) = self.block {
            let q = (p - self.a).abs() - half + self.ra;
            return q.max(Vec3::ZERO).length() + q.max_element().min(0.0) - self.ra;
        }
        let p = (p - self.a) * self.inv;
        let f = (p.dot(self.ab) / self.ab.length_squared().max(1e-9)).clamp(0.0, 1.0);
        let d = p - self.ab * f;
        let l = d.length();
        // Divided by the slope, so a stretched shape still measures metres.
        let slope = if l > 1e-6 { (d / l * self.inv).length() } else { self.inv.min_element() };
        (l - (self.ra + (self.rb - self.ra) * f)) / slope
    }
}

pub struct Sculpture {
    solids: Vec<Solid>,
    groups: usize,
    /// How far a bone's influence reaches past the nearest one, by bone.
    pub soft: Vec<f32>,
    /// Crease radius between groups
    pub crease: f32,
    /// Added to the distance, for folds
    pub ripple: fn(Vec3) -> f32,
    pub lips: Option<Lips>,
}

/// The line of a mouth: in front of its corner the skin above it is the head's and what lies below is the jaw's.
pub struct Lips {
    pub head: usize,
    pub jaw: usize,
    /// Its front and its back end, and the width there
    pub line: (Vec3, Vec3),
    pub width: f32,
    /// How far back it is open
    pub corner: f32,
}

impl Lips {
    pub fn height(&self, z: f32) -> f32 {
        let (a, b) = self.line;
        a.y + (b.y - a.y) * ((z - a.z) / (b.z - a.z)).clamp(0.0, 1.0)
    }
}

fn smin(a: f32, b: f32, k: f32) -> f32 {
    let h = (k - (a - b).abs()).max(0.0) / k.max(1e-6);
    a.min(b) - h * h * k * 0.25
}

impl Sculpture {
    /// `bone` finds an index by name.
    pub fn new(shapes: &[Shape], bones: usize, bone: impl Fn(&str) -> usize, soft: f32) -> Self {
        let mut solids = Vec::new();
        for s in shapes {
            for side in [1.0f32, -1.0] {
                if side < 0.0 && !s.pair {
                    continue;
                }
                let m = vec3(side, 1.0, 1.0);
                let name = if side < 0.0 { s.bone.strip_suffix("_r").map_or(s.bone.clone(), |n| format!("{n}_l")) } else { s.bone.clone() };
                let inv = 1.0 / s.scale;
                solids.push(Solid {
                    bone: bone(&name),
                    a: s.a * m,
                    ab: (s.b - s.a) * m * inv,
                    inv,
                    ra: s.ra,
                    rb: s.rb,
                    k: s.k,
                    cut: s.cut,
                    // Pairs of a group stay apart.
                    group: if s.group > 0 && s.pair { s.group * 2 + usize::from(side < 0.0) } else { s.group * 2 },
                    flow: ((s.b - s.a) * m).normalize_or(Vec3::Z),
                    block: s.block,
                });
            }
        }
        let groups = solids.iter().map(|s| s.group).max().unwrap_or(0) + 1;
        Self { solids, groups, soft: vec![soft; bones], crease: 0.012, ripple: |_| 0.0, lips: None }
    }

    pub fn field(&self, p: Vec3) -> f32 {
        let mut d = [f32::INFINITY; 32];
        for s in &self.solids {
            let e = s.distance(p);
            if s.cut {
                // Carves everything added before.
                for g in &mut d[..self.groups] {
                    if g.is_finite() {
                        *g = -smin(-*g, e, s.k);
                    }
                }
                continue;
            }
            let g = &mut d[s.group];
            *g = if g.is_finite() { smin(*g, e, s.k) } else { e };
        }
        d[1..self.groups].iter().filter(|g| g.is_finite()).fold(d[0], |a, &b| smin(a, b, self.crease)) + (self.ripple)(p)
    }

    pub fn normal(&self, p: Vec3, e: f32) -> Vec3 {
        let d = |v: Vec3| self.field(p + v) - self.field(p - v);
        vec3(d(Vec3::X * e), d(Vec3::Y * e), d(Vec3::Z * e)).normalize_or(Vec3::Y)
    }

    /// Moves a point onto the surface, returns it with its normal.
    pub fn snap(&self, mut p: Vec3) -> (Vec3, Vec3) {
        let mut n = Vec3::Y;
        for _ in 0..16 {
            n = self.normal(p, 0.002);
            p -= n * self.field(p) * 0.8;
        }
        (p, n)
    }

    pub fn weights(&self, p: Vec3) -> Vec<(usize, f32)> {
        let mut near: BTreeMap<usize, f32> = BTreeMap::new();
        for s in self.solids.iter().filter(|s| !s.cut) {
            let e = near.entry(s.bone).or_insert(f32::INFINITY);
            *e = e.min(s.distance(p));
        }
        let (first, best) = near.iter().fold((0, f32::INFINITY), |b, (i, d)| if *d < b.1 { (*i, *d) } else { b });
        let mut found: Vec<(usize, f32)> = near
            .into_iter()
            .map(|(b, d)| (b, (1.0 - (d - best) / self.soft[b].min(self.soft[first])).max(0.0).powi(2)))
            .filter(|w| w.1 > 0.01)
            .collect();
        if let Some(l) = &self.lips {
            let split = ((l.line.1.z + l.width * 0.3 - p.z) / (l.width * 0.8)).clamp(0.0, 1.0);
            let (mine, other) = if p.y > l.height(p.z) { (l.head, l.jaw) } else { (l.jaw, l.head) };
            let mut moved = 0.0;
            for w in found.iter_mut().filter(|w| w.0 == other) {
                moved += w.1 * split;
                w.1 *= 1.0 - split;
            }
            match found.iter_mut().find(|w| w.0 == mine) {
                Some(w) => w.1 += moved,
                None if moved > 0.0 => found.push((mine, moved)),
                None => {}
            }
        }
        found
    }

    /// Direction of the hair at a surface point.
    pub fn flow(&self, p: Vec3, n: Vec3) -> Vec3 {
        let best = self.solids.iter().filter(|s| !s.cut).map(|s| s.distance(p)).fold(f32::INFINITY, f32::min);
        let sum: Vec3 = self
            .solids
            .iter()
            .filter(|s| !s.cut)
            .map(|s| s.flow * (-(s.distance(p) - best) / 0.02).exp())
            .sum();
        // Gravity pulls it down the flanks.
        let sum = sum.normalize_or(Vec3::Z) - Vec3::Y * 0.35 * (1.0 - n.y.abs());
        sum.reject_from(n).normalize_or(n.any_orthonormal_vector())
    }

    fn bounds(&self) -> (Vec3, Vec3) {
        self.solids.iter().filter(|s| !s.cut).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), s| {
            let r = s.block.unwrap_or(s.ra.max(s.rb) / s.inv) + 0.02;
            let b = s.a + s.ab / s.inv;
            (lo.min(s.a.min(b) - r), hi.max(s.a.max(b) + r))
        })
    }

    /// Surface nets on a fine grid. No uvs, normals follow the field.
    pub fn surface(&self, cell: f32) -> MeshData {
        const BLOCK: i32 = 8;
        let (lo, hi) = self.bounds();
        let blocks = ((hi - lo) / (cell * BLOCK as f32)).ceil().as_ivec3() + 1;
        let n = blocks * BLOCK;
        let index = |i: IVec3| (i.z as usize * n.y as usize + i.y as usize) * n.x as usize + i.x as usize;
        let at = |i: IVec3| lo + i.as_vec3() * cell;
        let reach = cell * BLOCK as f32 * 0.87 * 1.7;
        let slab = n.x as usize * n.y as usize * BLOCK as usize;
        let mut values = vec![1.0f32; slab * blocks.z as usize];
        values.par_chunks_mut(slab).enumerate().for_each(|(bz, out)| {
            for by in 0..blocks.y {
                for bx in 0..blocks.x {
                    let base = IVec3::new(bx, by, bz as i32) * BLOCK;
                    let middle = self.field(at(base) + Vec3::splat(cell * BLOCK as f32 * 0.5));
                    let far = middle.abs() > reach;
                    for z in 0..BLOCK {
                        for y in 0..BLOCK {
                            for x in 0..BLOCK {
                                let i = base + IVec3::new(x, y, z);
                                let k = index(IVec3::new(i.x, i.y, z));
                                out[k] = if far { middle } else { self.field(at(i)) };
                            }
                        }
                    }
                }
            }
        });
        let corners: [IVec3; 8] = std::array::from_fn(|i| IVec3::new(i as i32 & 1, i as i32 >> 1 & 1, i as i32 >> 2));
        let mut vertex = vec![u32::MAX; values.len()];
        let mut pos = Vec::new();
        for z in 0..n.z - 1 {
            for y in 0..n.y - 1 {
                for x in 0..n.x - 1 {
                    let c = IVec3::new(x, y, z);
                    let v = corners.map(|o| values[index(c + o)]);
                    let inside = v.iter().filter(|v| **v < 0.0).count();
                    if inside == 0 || inside == 8 {
                        continue;
                    }
                    let (mut sum, mut count) = (Vec3::ZERO, 0.0);
                    for i in 0..8usize {
                        for axis in [1, 2, 4] {
                            let j = i | axis;
                            if j != i && (v[i] < 0.0) != (v[j] < 0.0) {
                                sum += at(c + corners[i]).lerp(at(c + corners[j]), v[i] / (v[i] - v[j]));
                                count += 1.0;
                            }
                        }
                    }
                    vertex[index(c)] = pos.len() as u32;
                    pos.push(sum / count);
                }
            }
        }
        let nrm: Vec<Vec3> = pos.par_iter().map(|p| self.normal(*p, cell * 0.7)).collect();
        let mut m = MeshData { uv: vec![Vec2::ZERO; pos.len()], pos, nrm, ..MeshData::default() };
        for z in 1..n.z - 1 {
            for y in 1..n.y - 1 {
                for x in 1..n.x - 1 {
                    let c = IVec3::new(x, y, z);
                    for axis in 0..3 {
                        let (mut step, mut u, mut v) = (IVec3::ZERO, IVec3::ZERO, IVec3::ZERO);
                        (step[axis], u[(axis + 1) % 3], v[(axis + 2) % 3]) = (1, 1, 1);
                        let (a, b) = (values[index(c)], values[index(c + step)]);
                        if (a < 0.0) == (b < 0.0) {
                            continue;
                        }
                        let q = [c - u - v, c - v, c, c - u].map(|k| vertex[index(k)]);
                        let q = if a < 0.0 { q } else { [q[3], q[2], q[1], q[0]] };
                        m.idx.extend([q[0], q[1], q[2], q[0], q[2], q[3]]);
                    }
                }
            }
        }
        m
    }

    pub fn skin(&self, m: &mut MeshData) {
        m.skin = m.pos.par_iter().map(|p| skin_from(&self.weights(*p))).collect();
    }
}

/// Which way each class of charts is projected: normal, u and v axis.
const AXES: [(Vec3, Vec3, Vec3); 6] = [
    (Vec3::X, Vec3::NEG_Z, Vec3::NEG_Y), (Vec3::NEG_X, Vec3::Z, Vec3::NEG_Y), (Vec3::Y, Vec3::X, Vec3::Z),
    (Vec3::NEG_Y, Vec3::X, Vec3::NEG_Z), (Vec3::Z, Vec3::X, Vec3::NEG_Y), (Vec3::NEG_Z, Vec3::NEG_X, Vec3::NEG_Y),
];

/// Cuts the surface into charts seen along the axes and packs them. `detail` scales a place's
/// share of the texture. Returns texels per metre at detail 1 for a texture of `size`.
pub fn unwrap(m: &mut MeshData, size: u32, detail: &dyn Fn(Vec3) -> f32) -> f32 {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let normal: Vec<Vec3> = tris
        .iter()
        .map(|t| {
            let p = t.map(|i| m.pos[i as usize]);
            (p[1] - p[0]).cross(p[2] - p[0]).normalize_or(Vec3::Y)
        })
        .collect();
    let mut edges: HashMap<(u32, u32), Vec<usize>> = HashMap::new();
    for (i, t) in tris.iter().enumerate() {
        for k in 0..3 {
            let (a, b) = (t[k], t[(k + 1) % 3]);
            edges.entry((a.min(b), a.max(b))).or_default().push(i);
        }
    }
    let beside: Vec<Vec<usize>> = tris
        .iter()
        .enumerate()
        .map(|(i, t)| {
            (0..3)
                .flat_map(|k| {
                    let (a, b) = (t[k], t[(k + 1) % 3]);
                    edges[&(a.min(b), a.max(b))].clone()
                })
                .filter(|&j| j != i)
                .collect()
        })
        .collect();
    let fit = |i: usize, c: usize| normal[i].dot(AXES[c].0);
    let mut class: Vec<usize> =
        (0..tris.len()).map(|i| (0..6).max_by(|&a, &b| fit(i, a).total_cmp(&fit(i, b))).unwrap_or(0)).collect();
    for _ in 0..12 {
        for i in 0..tris.len() {
            let mut votes = [0.0f32; 6];
            votes[class[i]] += 0.9;
            for &j in &beside[i] {
                votes[class[j]] += 1.0;
            }
            for (c, v) in votes.iter_mut().enumerate() {
                *v *= if fit(i, c) > 0.3 { 0.5 + fit(i, c) } else { 0.0 };
            }
            class[i] = (0..6).max_by(|&a, &b| votes[a].total_cmp(&votes[b])).unwrap_or(class[i]);
        }
    }
    let components = |class: &[usize]| {
        let mut chart = vec![usize::MAX; tris.len()];
        let mut list: Vec<Vec<usize>> = Vec::new();
        for start in 0..tris.len() {
            if chart[start] != usize::MAX {
                continue;
            }
            let id = list.len();
            chart[start] = id;
            let mut all = vec![start];
            let mut k = 0;
            while k < all.len() {
                for &j in &beside[all[k]] {
                    if chart[j] == usize::MAX && class[j] == class[start] {
                        chart[j] = id;
                        all.push(j);
                    }
                }
                k += 1;
            }
            list.push(all);
        }
        (chart, list)
    };
    // Crumbs join a neighbour that still sees them.
    for _ in 0..4 {
        let (chart, list) = components(&class);
        for all in list.iter().filter(|a| a.len() < 24) {
            let mut around: BTreeMap<usize, usize> = BTreeMap::new();
            for &i in all {
                for &j in beside[i].iter().filter(|&&j| chart[j] != chart[i]) {
                    *around.entry(class[j]).or_default() += 1;
                }
            }
            let worst = |c: usize| all.iter().map(|&i| fit(i, c)).fold(1.0, f32::min);
            if let Some((&c, _)) = around.iter().filter(|(c, _)| worst(**c) > 0.05).max_by_key(|(_, n)| **n) {
                all.iter().for_each(|&i| class[i] = c);
            }
        }
    }
    let (_, list) = components(&class);
    struct Chart {
        tris: Vec<usize>,
        lo: Vec2,
        size: Vec2,
        detail: f32,
        class: usize,
    }
    let project = |p: Vec3, c: usize| vec2(p.dot(AXES[c].1), p.dot(AXES[c].2));
    let mut charts: Vec<Chart> = list
        .into_iter()
        .map(|all| {
            let c = class[all[0]];
            let (mut lo, mut hi, mut sum) = (Vec2::INFINITY, Vec2::NEG_INFINITY, 0.0);
            for &i in &all {
                for v in tris[i] {
                    let p = m.pos[v as usize];
                    let q = project(p, c);
                    (lo, hi) = (lo.min(q), hi.max(q));
                    sum += detail(p) / 3.0;
                }
            }
            Chart { detail: sum / all.len() as f32, size: hi - lo, tris: all, lo, class: c }
        })
        .collect();
    charts.sort_by(|a, b| (b.size.y * b.detail).total_cmp(&(a.size.y * a.detail)));
    // Shelves, with the largest density that fits.
    let side = size as f32;
    let gap = 6.0 * side / 2048.0 + 2.0;
    let place = |density: f32| -> Option<Vec<Vec2>> {
        let (mut x, mut y, mut row) = (gap, gap, 0.0f32);
        let mut out = Vec::new();
        for c in &charts {
            let s = c.size * c.detail * density;
            if x + s.x + gap > side {
                (x, y, row) = (gap, y + row + gap, 0.0);
            }
            if x + s.x + gap > side || y + s.y + gap > side {
                return None;
            }
            out.push(vec2(x, y));
            x += s.x + gap;
            row = row.max(s.y);
        }
        Some(out)
    };
    let (mut lo, mut hi) = (1.0f32, side * 20.0);
    for _ in 0..40 {
        let mid = (lo * hi).sqrt();
        if place(mid).is_some() { lo = mid } else { hi = mid }
    }
    let spots = place(lo).unwrap_or_else(|| vec![Vec2::ZERO; charts.len()]);
    let mut out = MeshData::default();
    for (c, at) in charts.iter().zip(spots) {
        let mut seen: HashMap<u32, u32> = HashMap::new();
        for &i in &c.tris {
            for v in tris[i] {
                let id = *seen.entry(v).or_insert_with(|| {
                    let p = m.pos[v as usize];
                    let uv = (at + (project(p, c.class) - c.lo) * c.detail * lo) / side;
                    if let Some(s) = m.skin.get(v as usize) {
                        out.skin.push(*s);
                    }
                    out.push(p, m.nrm[v as usize], uv)
                });
                out.idx.push(id);
            }
        }
    }
    *m = out;
    lo
}

/// What a painter returns for a point of the surface.
#[derive(Clone, Copy, Debug)]
pub struct Texel {
    /// Linear
    pub color: Vec3,
    pub rough: f32,
    /// Relief in metres
    pub height: f32,
    /// Shape normal in model space
    pub normal: Vec3,
    pub metal: f32,
}

pub struct Point {
    pub pos: Vec3,
    pub nrm: Vec3,
    /// Interpolated extra vector of the vertices, the hair direction of animals.
    pub flow: Vec3,
    pub uv: Vec2,
}

pub struct Painted {
    pub base: Image,
    pub normal: Image,
    pub mr: Image,
}

/// Paints the texture of a mesh with unique uvs.
pub fn paint(m: &MeshData, flow: &[Vec3], size: u32, f: &(dyn Fn(&Point) -> Texel + Sync)) -> Painted {
    let n = size as usize;
    let side = size as f32;
    // Which triangle owns a texel; a border of half a texel is included.
    let mut owner = vec![u32::MAX; n * n];
    let mut inside = vec![-9.0f32; n * n];
    for (i, t) in m.idx.as_chunks::<3>().0.iter().enumerate() {
        let p = t.map(|v| m.uv[v as usize] * side - 0.5);
        let area = (p[1] - p[0]).perp_dot(p[2] - p[0]);
        if area.abs() < 1e-9 {
            continue;
        }
        let lo = (p[0].min(p[1]).min(p[2]) - 1.5).max(Vec2::ZERO);
        let hi = (p[0].max(p[1]).max(p[2]) + 1.5).min(Vec2::splat(side - 1.0));
        let longest = p[0].distance(p[1]).max(p[1].distance(p[2])).max(p[2].distance(p[0]));
        for y in lo.y as usize..=hi.y.max(0.0) as usize {
            for x in lo.x as usize..=hi.x.max(0.0) as usize {
                let q = vec2(x as f32, y as f32);
                let w0 = (p[1] - q).perp_dot(p[2] - q) / area;
                let w1 = (p[2] - q).perp_dot(p[0] - q) / area;
                let least = w0.min(w1).min(1.0 - w0 - w1);
                let k = y * n + x;
                // Inside wins, then whoever is closest.
                let near = if least >= 0.0 { 0.0 } else { least * area.abs() / longest };
                if near > -1.5 && near > inside[k] {
                    (owner[k], inside[k]) = (i as u32, near);
                }
            }
        }
    }
    let texels: Vec<Option<(Texel, [Vec3; 3], Vec2)>> = owner
        .par_iter()
        .enumerate()
        .map(|(i, &o)| {
            let t = *m.idx.as_chunks::<3>().0.get(o as usize)?;
            let v = t.map(|v| v as usize);
            let q = vec2((i % n) as f32, (i / n) as f32);
            let p = v.map(|v| m.uv[v] * side - 0.5);
            let area = (p[1] - p[0]).perp_dot(p[2] - p[0]);
            let w0 = (p[1] - q).perp_dot(p[2] - q) / area;
            let w1 = (p[2] - q).perp_dot(p[0] - q) / area;
            let w = [w0, w1, 1.0 - w0 - w1];
            let mix = |a: &[Vec3]| (0..3).map(|k| a[v[k]] * w[k]).sum::<Vec3>();
            let nrm = mix(&m.nrm).normalize_or(Vec3::Y);
            let point = Point {
                pos: mix(&m.pos),
                nrm,
                flow: if flow.is_empty() { Vec3::ZERO } else { mix(flow) },
                uv: (q + 0.5) / side,
            };
            // The same frame the cooker makes: along u, and against v.
            let (e1, e2) = (m.pos[v[1]] - m.pos[v[0]], m.pos[v[2]] - m.pos[v[0]]);
            let (d1, d2) = (p[1] - p[0], p[2] - p[0]);
            let du = (e1 * d2.y - e2 * d1.y) / area;
            let up = -(e2 * d1.x - e1 * d2.x) / area;
            let tangent = du.reject_from(nrm).normalize_or(nrm.any_orthonormal_vector());
            let cross = nrm.cross(tangent);
            let bitangent = if cross.dot(up) < 0.0 { -cross } else { cross };
            // Metres per texel
            let pitch = vec2(du.length().max(1e-6), up.length().max(1e-6));
            Some((f(&point), [tangent, bitangent, nrm], pitch))
        })
        .collect();
    let height = |x: usize, y: usize, own: f32| {
        texels[y.min(n - 1) * n + x.min(n - 1)].as_ref().map_or(own, |t| t.0.height)
    };
    let mut base = vec![[0.0f32; 4]; n * n];
    let mut other = vec![[0.0f32; 4]; n * n];
    let mut metal = vec![0.0f32; n * n];
    base.par_iter_mut().zip(&mut other).zip(&mut metal).enumerate().for_each(|(i, ((b, o), m))| {
        let Some((t, frame, pitch)) = &texels[i] else { return };
        let (x, y) = (i % n, i / n);
        let slope = vec2(
            (height(x + 1, y, t.height) - height(x.saturating_sub(1), y, t.height)) / (2.0 * pitch.x),
            -(height(x, y + 1, t.height) - height(x, y.saturating_sub(1), t.height)) / (2.0 * pitch.y),
        );
        let shape = vec3(t.normal.dot(frame[0]), t.normal.dot(frame[1]), t.normal.dot(frame[2]).max(0.15));
        let q = (shape / shape.z - slope.clamp(Vec2::splat(-1.6), Vec2::splat(1.6)).extend(0.0)).normalize();
        *b = [t.color.x, t.color.y, t.color.z, 1.0];
        *o = [q.x, q.y, t.rough, 1.0];
        *m = t.metal;
    });
    fill_gaps(&mut base, n);
    fill_gaps(&mut other, n);
    let byte = |v: f32| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
    let image = |f: &(dyn Fn(usize) -> [u8; 4] + Sync)| Image {
        width: size,
        height: size,
        pixels: (0..n * n).into_par_iter().flat_map_iter(f).collect(),
    };
    let mr = image(&|i| [255, byte(other[i][2]), byte(metal[i]), 255]);
    Painted {
        base: image(&|i| [byte(linear_to_srgb(base[i][0])), byte(linear_to_srgb(base[i][1])), byte(linear_to_srgb(base[i][2])), 255]),
        normal: image(&|i| {
            let (x, y) = (other[i][0], other[i][1]);
            [byte(x * 0.5 + 0.5), byte(y * 0.5 + 0.5), byte((1.0 - x * x - y * y).max(0.0).sqrt() * 0.5 + 0.5), 255]
        }),
        mr: crate::tex::shrink(&mr, size / 2),
    }
}

/// Spreads the charts' colours outwards, so that small mips stay clean.
fn fill_gaps(a: &mut [[f32; 4]], n: usize) {
    let mut levels = vec![(n, a.to_vec())];
    while levels[levels.len() - 1].0 > 1 {
        let (w, last) = &levels[levels.len() - 1];
        let h = w / 2;
        let next = (0..h * h)
            .map(|i| {
                let (x, y) = (i % h * 2, i / h * 2);
                let mut sum = [0.0f32; 4];
                for (dx, dy) in [(0, 0), (1, 0), (0, 1), (1, 1)] {
                    let t = last[(y + dy) * w + x + dx];
                    (0..4).for_each(|k| sum[k] += t[k] * if k < 3 { t[3] } else { 1.0 });
                }
                let w = sum[3].max(1e-6);
                [sum[0] / w, sum[1] / w, sum[2] / w, (sum[3]).min(1.0)]
            })
            .collect();
        levels.push((h, next));
    }
    for l in (0..levels.len() - 1).rev() {
        let (w, coarse) = (levels[l].0, levels[l + 1].1.clone());
        for (i, t) in levels[l].1.iter_mut().enumerate() {
            if t[3] < 1.0 {
                let c = coarse[(i / w / 2) * (w / 2) + i % w / 2];
                let f = t[3];
                *t = [t[0] * f + c[0] * (1.0 - f), t[1] * f + c[1] * (1.0 - f), t[2] * f + c[2] * (1.0 - f), 1.0];
            }
        }
    }
    a.copy_from_slice(&levels[0].1);
}

/// An opaque pixel from a linear colour.
pub fn srgb(c: Vec3) -> [u8; 4] {
    let b = |v: f32| (linear_to_srgb(v) * 255.0 + 0.5) as u8;
    [b(c.x), b(c.y), b(c.z), 255]
}
