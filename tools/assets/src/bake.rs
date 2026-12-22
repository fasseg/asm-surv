//! Weathering of built things: baked occlusion and dirt per vertex, on meshes cut fine enough to carry it.

use std::collections::HashMap;

use glam::{Vec3, vec3};
use rayon::prelude::*;

use crate::mats::Mat;
use crate::mb::{MeshData, Model};

/// Triangles a model may have afterwards, and how far the cutting goes.
const LIMIT: usize = 56_000;
const RAYS: usize = 72;

/// `spend` limits what the cutting may add, as a share of the triangles there are.
pub fn weather(model: &mut Model, spend: f32) {
    let limit = LIMIT.min((model.triangles() as f32 * (1.0 + spend)) as usize + 600);
    let (lo, hi) = model.bounds();
    let size = (hi - lo).max_element();
    // How far things shade each other, and the light a room gets through its openings
    let (near, far) = ((size * 0.22).clamp(0.05, 0.7), (size * 2.0).min(14.0));
    let mut longest = (size / 14.0).clamp(0.05, 0.7);
    let painted = |m: &Model| -> Vec<bool> { m.parts.iter().map(|p| Mat::get(p.mat).paint.is_some()).collect() };
    let is_painted = painted(model);
    let start: Vec<MeshData> = model.parts.iter().map(|p| p.mesh.clone()).collect();
    loop {
        for ((part, mesh), &paint) in model.parts.iter_mut().zip(&start).zip(&is_painted) {
            part.mesh = mesh.clone();
            if paint {
                cut(&mut part.mesh, |a, b, _| a.distance(b) > longest);
            }
        }
        if model.triangles() < limit * 3 / 4 || longest > 6.0 {
            break;
        }
        longest *= 1.3;
    }
    let tree = Tree::new(model);
    // Floors and roofs are ceilings from below, with a storey of air under them
    let floor = if ["floor_", "roof_"].iter().any(|k| model.name.starts_with(k)) {
        lo.y - 3.0
    } else if lo.y < -0.45 {
        lo.y + 0.4
    } else {
        lo.y.min(0.0)
    };
    let dirs = directions();
    let shade = |p: Vec3, n: Vec3| tree.occlusion(p, n, &dirs, near, far, floor);
    let mut left = limit.saturating_sub(model.triangles());
    for (part, _) in model.parts.iter_mut().zip(&is_painted).filter(|(_, p)| **p) {
        let mesh = &mut part.mesh;
        mesh.paint.resize(mesh.pos.len(), Vec3::ZERO);
        let mut seen = light(mesh, 0, &shade, Vec::new());
        // Finer where the shade changes quickly
        for _ in 0..2 {
            let before = mesh.idx.len() / 3;
            if left < before {
                break;
            }
            let open: Vec<f32> = seen.iter().map(|s| s.0).collect();
            let old = mesh.pos.len();
            cut_by(mesh, |i, j, a, b| a.distance(b) > near * 0.16 && (open[i] - open[j]).abs() > 0.28);
            left = left.saturating_sub(mesh.idx.len() / 3 - before);
            seen = light(mesh, old, &shade, seen);
        }
        for (i, &(close, sky)) in seen.iter().enumerate() {
            let (p, n) = (mesh.pos[i], mesh.nrm[i]);
            let splash = if size > 1.5 { (1.0 - (p.y - floor) / 0.55).clamp(0.0, 1.0) * 0.4 } else { 0.0 };
            let dust = n.y.max(0.0) * 0.14;
            let dirt = ((1.0 - close) * 0.75 + splash + dust).min(1.0);
            let shade = 1.0 - close.powf(1.15) * (0.32 + 0.68 * sky);
            mesh.paint[i] = vec3(shade, dirt, mesh.paint[i].z);
        }
    }
}

/// (openness nearby, openness of the wider surroundings) of the vertices from `first` on.
fn light(m: &MeshData, first: usize, shade: &(impl Fn(Vec3, Vec3) -> Option<(f32, f32)> + Sync), mut seen: Vec<(f32, f32)>) -> Vec<(f32, f32)> {
    let new: Vec<Option<(f32, f32)>> = (first..m.pos.len()).into_par_iter().with_min_len(64).map(|i| shade(m.pos[i], m.nrm[i])).collect();
    let mut known: Vec<Option<(f32, f32)>> = seen.drain(..).map(Some).chain(new).collect();
    // Vertices buried in other parts take the light of their neighbours
    for _ in 0..3 {
        let mut sums: HashMap<u32, (f32, f32, f32)> = HashMap::new();
        for t in m.idx.as_chunks::<3>().0 {
            for k in 0..3 {
                let (a, b) = (t[k], t[(k + 1) % 3]);
                for (hidden, other) in [(a, b), (b, a)] {
                    if known[hidden as usize].is_none() && let Some((c, s)) = known[other as usize] {
                        let e = sums.entry(hidden).or_default();
                        *e = (e.0 + c, e.1 + s, e.2 + 1.0);
                    }
                }
            }
        }
        for (i, (c, s, n)) in sums {
            known[i as usize] = Some((c / n * 0.6, s / n));
        }
    }
    known.into_iter().map(|k| k.unwrap_or((0.3, 0.5))).collect()
}

/// Evenly spread over the sphere.
fn directions() -> Vec<Vec3> {
    (0..RAYS * 2)
        .map(|i| {
            let y = 1.0 - (i as f32 + 0.5) / RAYS as f32;
            let r = (1.0 - y * y).sqrt();
            let a = i as f32 * 2.399_963;
            vec3(a.cos() * r, y, a.sin() * r)
        })
        .collect()
}

fn cut(m: &mut MeshData, long: impl Fn(Vec3, Vec3, usize) -> bool) {
    for round in 0..8 {
        if !cut_by(m, |_, _, a, b| long(a, b, round)) {
            break;
        }
    }
}

/// Halves every edge the test picks. Equal edges of neighbouring faces are cut alike, so no gaps open.
fn cut_by(m: &mut MeshData, pick: impl Fn(usize, usize, Vec3, Vec3) -> bool) -> bool {
    let mut middle: HashMap<(u32, u32), Option<u32>> = HashMap::new();
    let mut out = Vec::with_capacity(m.idx.len() * 2);
    if !m.paint.is_empty() {
        m.paint.resize(m.pos.len(), Vec3::ZERO);
    }
    let idx = std::mem::take(&mut m.idx);
    let mut any = false;
    for t in idx.as_chunks::<3>().0 {
        let mid: [Option<u32>; 3] = std::array::from_fn(|k| {
            let (a, b) = (t[k].min(t[(k + 1) % 3]), t[k].max(t[(k + 1) % 3]));
            *middle.entry((a, b)).or_insert_with(|| {
                let (i, j) = (a as usize, b as usize);
                pick(i, j, m.pos[i], m.pos[j]).then(|| {
                    if !m.paint.is_empty() {
                        m.paint.push((m.paint[i] + m.paint[j]) * 0.5);
                    }
                    m.push((m.pos[i] + m.pos[j]) * 0.5, (m.nrm[i] + m.nrm[j]).normalize_or(m.nrm[i]), (m.uv[i] + m.uv[j]) * 0.5)
                })
            })
        });
        any |= mid.iter().any(Option::is_some);
        let [a, b, c] = *t;
        match mid {
            [None, None, None] => out.extend([a, b, c]),
            [Some(x), Some(y), Some(z)] => out.extend([a, x, z, x, b, y, z, y, c, x, y, z]),
            _ => {
                // Turn it so that the first edge is cut, and the third is not when two are
                let k = (0..3).find(|&k| mid[k].is_some() && mid[(k + 2) % 3].is_none()).expect("one or two");
                let (a, b, c) = (t[k], t[(k + 1) % 3], t[(k + 2) % 3]);
                let x = mid[k].expect("cut");
                match mid[(k + 1) % 3] {
                    Some(y) => out.extend([x, b, y, a, x, y, a, y, c]),
                    None => out.extend([a, x, c, x, b, c]),
                }
            }
        }
    }
    m.idx = out;
    any
}

struct Node {
    lo: Vec3,
    hi: Vec3,
    /// Leaf: first triangle and count. Else: right child and 0, the left one follows.
    first: u32,
    count: u32,
}

struct Tree {
    nodes: Vec<Node>,
    tris: Vec<[Vec3; 3]>,
}

impl Tree {
    fn new(model: &Model) -> Self {
        let mut tris: Vec<[Vec3; 3]> = model
            .parts
            .iter()
            .filter(|p| {
                let m = Mat::get(p.mat);
                m.cutoff == 0.0 && !["glass", "label", "screen", "glow", "decal"].iter().any(|g| m.name.starts_with(g))
            })
            .flat_map(|p| p.mesh.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| p.mesh.pos[i as usize])))
            .collect();
        let mut nodes = Vec::new();
        let count = tris.len();
        split(&mut nodes, &mut tris, 0, count);
        Self { nodes, tris }
    }

    /// Distance to the first hit, and whether it was the back of a surface.
    fn hit(&self, o: Vec3, d: Vec3, far: f32) -> Option<(f32, bool)> {
        let inv = d.recip();
        let (mut best, mut stack, mut top) = (None, [0u32; 48], 1usize);
        let mut limit = far;
        while top > 0 {
            top -= 1;
            let at = stack[top];
            let n = &self.nodes[at as usize];
            let (a, b) = ((n.lo - o) * inv, (n.hi - o) * inv);
            let (near, end) = (a.min(b).max_element(), a.max(b).min_element());
            if near > end || end < 0.0 || near > limit {
                continue;
            }
            if n.count == 0 {
                stack[top] = at + 1;
                stack[top + 1] = n.first;
                top += 2;
                continue;
            }
            for t in &self.tris[n.first as usize..(n.first + n.count) as usize] {
                let (e1, e2) = (t[1] - t[0], t[2] - t[0]);
                let p = d.cross(e2);
                let det = e1.dot(p);
                if det.abs() < 1e-12 {
                    continue;
                }
                let s = (o - t[0]) / det;
                let u = s.dot(p);
                let q = s.cross(e1);
                let v = d.dot(q);
                let at = e2.dot(q);
                if u >= 0.0 && v >= 0.0 && u + v <= 1.0 && at > 0.0 && at < limit {
                    limit = at;
                    best = Some((at, det < 0.0));
                }
            }
        }
        best
    }

    /// None if the point is buried in something.
    fn occlusion(&self, p: Vec3, n: Vec3, dirs: &[Vec3], near: f32, far: f32, floor: f32) -> Option<(f32, f32)> {
        let o = p + n * (near * 0.02).max(0.0015);
        let (mut open, mut sky, mut all, mut above, mut buried) = (0.0, 0.0, 0.0, 0.0, 0.0);
        for &d in dirs {
            let w = d.dot(n);
            if w < 0.08 {
                continue;
            }
            let ground = if d.y < -0.01 { ((o.y - floor) / -d.y).max(0.0) } else { f32::INFINITY };
            let hit = self.hit(o, d, far);
            let t = hit.map_or(f32::INFINITY, |h| h.0).min(ground);
            all += w;
            open += w * (t / near).min(1.0);
            if hit.is_some_and(|(t, back)| back && t < near) {
                buried += w;
            }
            let up = w * (d.y + 0.25).max(0.0);
            above += up;
            if hit.is_none() {
                sky += up;
            }
        }
        if buried > all * 0.6 {
            return None;
        }
        Some((open / all.max(1e-4), if above > 1e-3 { sky / above } else { open / all.max(1e-4) }))
    }
}

fn split(nodes: &mut Vec<Node>, tris: &mut [[Vec3; 3]], first: usize, count: usize) {
    let (mut lo, mut hi) = (Vec3::INFINITY, Vec3::NEG_INFINITY);
    for p in tris[first..first + count].iter().flatten() {
        (lo, hi) = (lo.min(*p), hi.max(*p));
    }
    let at = nodes.len();
    nodes.push(Node { lo: lo - 1e-4, hi: hi + 1e-4, first: first as u32, count: count as u32 });
    if count <= 4 {
        return;
    }
    let size = hi - lo;
    let axis = if size.x >= size.y && size.x >= size.z { 0 } else if size.y >= size.z { 1 } else { 2 };
    let key = |t: &[Vec3; 3]| t[0][axis] + t[1][axis] + t[2][axis];
    let half = count / 2;
    tris[first..first + count].select_nth_unstable_by(half, |a, b| key(a).total_cmp(&key(b)));
    split(nodes, tris, first, half);
    nodes[at].count = 0;
    nodes[at].first = nodes.len() as u32;
    split(nodes, tris, first + half, count - half);
}
