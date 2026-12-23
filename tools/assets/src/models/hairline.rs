//! Where hair begins: strands that thin out on the skin around a hair style, and fringes that keep off the eyes.

use std::collections::HashMap;

use glam::{Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use super::animals::smooth;
use crate::human::Human;
use crate::mb::MeshData;

/// Share of the picture that the hair keeps, the strands come below it. See the texture op `#e`.
pub const KEPT: f32 = 0.875;
/// How far the strands reach under the hair and out of it, metres.
const UNDER: f32 = 0.014;
const OUT: f32 = 0.0075;
/// Width of the strands' picture on the head.
const TILE: f32 = 0.12;

fn eyes(h: &Human) -> Vec3 {
    (h.eye(true) + h.eye(false)) * 0.5
}

/// Lifts what hangs before the eyes to just above the brows, further back it falls as before.
pub fn clear_eyes(h: &Human, m: &mut MeshData) {
    let e = eyes(h);
    for p in &mut m.pos {
        let q = *p - e;
        let side = q.x.abs().atan2(0.09 - q.z).to_degrees();
        let floor = 0.024 - 0.13 * smooth(33.0, 62.0, side);
        let band = 0.032;
        if q.z < 0.06 && side < 62.0 && q.y < floor + band {
            p.y = e.y + floor + band * ((q.y - floor - band) / band).exp();
        }
    }
}

/// Distance along a ray to a triangle.
fn hit(o: Vec3, d: Vec3, t: &[Vec3; 3]) -> Option<f32> {
    let (a, b) = (t[1] - t[0], t[2] - t[0]);
    let p = d.cross(b);
    let det = a.dot(p);
    if det.abs() < 1e-14 {
        return None;
    }
    let s = o - t[0];
    let (u, q) = (s.dot(p) / det, s.cross(a));
    let (v, far) = (d.dot(q) / det, b.dot(q) / det);
    (u >= 0.0 && v >= 0.0 && u + v <= 1.0).then_some(far)
}

/// Every triangle in four.
fn finer(m: &MeshData) -> MeshData {
    let mut out = m.clone();
    out.idx.clear();
    let mut middle: HashMap<(u32, u32), u32> = HashMap::new();
    for t in m.idx.as_chunks::<3>().0 {
        let half = [0, 1, 2].map(|k| {
            let (a, b) = (t[k].min(t[(k + 1) % 3]), t[k].max(t[(k + 1) % 3]));
            *middle.entry((a, b)).or_insert_with(|| {
                let (i, j) = (a as usize, b as usize);
                out.pos.push((m.pos[i] + m.pos[j]) * 0.5);
                out.nrm.push((m.nrm[i] + m.nrm[j]).normalize_or(m.nrm[i]));
                out.uv.push((m.uv[i] + m.uv[j]) * 0.5);
                out.skin.push(m.skin[i]);
                out.pos.len() as u32 - 1
            })
        });
        out.idx.extend([t[0], half[0], half[2], half[0], t[1], half[1], half[2], half[1], t[2], half[0], half[1], half[2]]);
    }
    out
}

/// The strands around `hair`, lying on the skin of all these heads. Short hair comes down to them at its edge.
pub fn strands(heads: &[Human], hair: &mut MeshData, short: bool) -> MeshData {
    let h = &heads[0];
    let e = eyes(h);
    let all: Vec<MeshData> = heads.iter().map(|h| finer(&h.part("body", &Default::default(), &|_, _| true))).collect();
    let skin = &all[0];
    let ear = |right: bool| {
        let near = skin.pos.iter().filter(|p| (p.x > 0.0) == right && (p.y - e.y).abs() < 0.05 && (p.z - e.z) > 0.04 && (p.z - e.z) < 0.14);
        near.copied().max_by(|a, b| a.x.abs().total_cmp(&b.x.abs())).unwrap_or(e)
    };
    let ears = [ear(false), ear(true)];
    let on_head = |p: Vec3| (p.y - e.y) > -0.09 && p.distance(e + vec3(0.0, 0.02, 0.09)) < 0.17;
    let triangles: Vec<[Vec3; 3]> = hair.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| hair.pos[i as usize])).collect();
    let middle = e + vec3(0.0, 0.02, 0.09);
    let covered: Vec<Option<bool>> = skin
        .pos
        .par_iter()
        .map(|&p| {
            on_head(p).then(|| {
                let d = (p - middle).normalize_or(Vec3::Y);
                triangles.iter().any(|t| hit(p, d, t).is_some_and(|far| (-0.004..0.035).contains(&far)))
            })
        })
        .collect();
    let edge = |i: usize, own: bool| {
        let p = skin.pos[i];
        let other = covered.iter().zip(&skin.pos).filter(|(c, q)| **c == Some(!own) && q.distance_squared(p) < 0.0009);
        // Half way between a vertex of each kind
        (other.map(|(_, q)| q.distance(p)).fold(0.03f32, f32::min) - 0.0025).max(0.0)
    };
    // How far inside the hair every vertex is, never below where hair grows
    let depth: Vec<f32> = covered
        .par_iter()
        .enumerate()
        .map(|(i, c)| {
            let Some(own) = *c else { return -1.0 };
            let q = skin.pos[i] - e;
            let line = if q.z > 0.1 { -0.075 } else { 0.056 - 0.05 * smooth(-0.005, 0.05, q.z) + 0.02 * smooth(0.05, 0.07, q.x.abs()) * smooth(0.03, 0.0, q.z) };
            let grows = q.y - line + UNDER * 0.4;
            let ear = ears.iter().map(|a| ((skin.pos[i] - *a) * vec3(1.0, 0.8, 1.0)).length() - 0.03).fold(f32::INFINITY, f32::min);
            (if own { edge(i, true) } else { -edge(i, false) }).min(grows).min(ear)
        })
        .collect();
    // Faces differ a little, all of it lies on the furthest
    let lift = |i: usize, n: Vec3| all.iter().map(|m| (m.pos[i] - skin.pos[i]).dot(n)).fold(0.0f32, f32::max).min(0.008);
    // Not a lid that hovers over the forehead
    let head: Vec<usize> = (0..skin.pos.len()).filter(|&i| short && covered[i].is_some()).collect();
    hair.pos.par_iter_mut().for_each(|p| {
        let near = head.iter().copied().min_by(|&a, &b| skin.pos[a].distance_squared(*p).total_cmp(&skin.pos[b].distance_squared(*p)));
        let Some(i) = near.filter(|&i| depth[i] > -OUT) else { return };
        let n = skin.nrm[i].normalize_or(Vec3::Y);
        let off = (*p - skin.pos[i]).dot(n);
        // The picture's edge lies further in than the mesh's
        let down = smooth(0.022, 0.006, depth[i]) * smooth(0.035, 0.02, off);
        let floor = 0.0018 + 0.004 * smooth(0.002, 0.014, depth[i]) + lift(i, n);
        *p -= n * ((off - floor).max(0.0) * down);
        // The widest face stays below it too
        *p += n * (lift(i, n) + 0.0026 - off).clamp(0.0, 0.008);
    });
    let round = |p: Vec3| (p.x - e.x).atan2(e.z + 0.09 - p.z);
    let mut out = MeshData::default();
    let mut place = vec![u32::MAX; skin.pos.len()];
    for t in skin.idx.as_chunks::<3>().0 {
        let d = t.map(|i| depth[i as usize]);
        let a = t.map(|i| round(skin.pos[i as usize]));
        let seam = (a[0] - a[1]).abs().max((a[1] - a[2]).abs()) > 3.0;
        if seam || d.iter().all(|d| *d < -OUT) || d.iter().all(|d| *d > UNDER) || t.iter().any(|&i| covered[i as usize].is_none()) {
            continue;
        }
        for &i in t {
            let i = i as usize;
            if place[i] == u32::MAX {
                let n = skin.nrm[i].normalize_or(Vec3::Y);
                let v = ((UNDER - depth[i]) / (UNDER + OUT)).clamp(0.0, 1.0);
                let uv = vec2(round(skin.pos[i]) * 0.088 / TILE, KEPT + (0.04 + 0.92 * v) * (1.0 - KEPT));
                place[i] = out.push(skin.pos[i] + n * (0.0011 + lift(i, n)), n, uv);
                out.skin.push(skin.skin[i]);
            }
            out.idx.push(place[i]);
        }
    }
    out
}

/// Makes room for the strands below the hair.
pub fn squeeze(m: &mut MeshData) {
    m.uv.iter_mut().for_each(|uv: &mut Vec2| *uv = vec2(uv.x, uv.y.clamp(0.001, 0.999) * KEPT));
}
