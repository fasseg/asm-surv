//! Where hair begins: strands that thin out on the skin around a hair style, and fringes that keep off the eyes.

use std::collections::HashMap;

use glam::{Quat, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use super::animals::smooth;
use super::chars::CURLS;
use crate::human::Human;
use crate::mb::MeshData;
use crate::noise::Rng;
use crate::strand::{Field, uneven};

/// Share of the picture that the hair keeps, the strands come below it. See `strand`.
pub const KEPT: f32 = 0.875;
/// How far the strands reach under the hair and out of it, metres.
const UNDER: f32 = 0.022;
const OUT: f32 = 0.0095;
/// Width of the strands' picture on the head.
const TILE: f32 = 0.12;

fn eyes(h: &Human) -> Vec3 {
    (h.eye(true) + h.eye(false)) * 0.5
}

/// Lifts what hangs before the eyes to just above the brows, further back it falls as before.
pub fn clear_eyes(h: &Human, m: &mut MeshData) {
    let e = eyes(h);
    m.pos.iter_mut().for_each(|p| *p = lifted(*p, e, 0.024, 0.032));
}

fn lifted(p: Vec3, e: Vec3, floor: f32, band: f32) -> Vec3 {
    let q = p - e;
    let side = q.x.abs().atan2(0.09 - q.z).to_degrees();
    let floor = floor - 0.13 * smooth(33.0, 62.0, side);
    if q.z < 0.06 && side < 62.0 && q.y < floor + band {
        return p.with_y(e.y + floor + band * ((q.y - floor - band) / band).exp());
    }
    p
}

/// Distance along a ray to a triangle.
fn hit(o: Vec3, d: Vec3, t: &[Vec3; 3]) -> Option<f32> {
    hit_at(o, d, t).map(|h| h.0)
}

/// The same with the shares of its second and third corner.
fn hit_at(o: Vec3, d: Vec3, t: &[Vec3; 3]) -> Option<(f32, f32, f32)> {
    let (a, b) = (t[1] - t[0], t[2] - t[0]);
    let p = d.cross(b);
    let det = a.dot(p);
    if det.abs() < 1e-14 {
        return None;
    }
    let s = o - t[0];
    let (u, q) = (s.dot(p) / det, s.cross(a));
    let (v, far) = (d.dot(q) / det, b.dot(q) / det);
    (u >= 0.0 && v >= 0.0 && u + v <= 1.0).then_some((far, u, v))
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

/// How far inside `hair` every vertex of the skin is, never below where hair grows. None off the head.
/// Hair further off than `reach` does not count.
fn depths(h: &Human, skin: &MeshData, hair: &MeshData, reach: f32) -> Vec<Option<f32>> {
    let e = eyes(h);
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
                triangles.iter().any(|t| hit(p, d, t).is_some_and(|far| (-0.004..reach).contains(&far)))
            })
        })
        .collect();
    let edge = |i: usize, own: bool| {
        let p = skin.pos[i];
        let other = covered.iter().zip(&skin.pos).filter(|(c, q)| **c == Some(!own) && q.distance_squared(p) < 0.0009);
        // Half way between a vertex of each kind
        (other.map(|(_, q)| q.distance(p)).fold(0.03f32, f32::min) - 0.0025).max(0.0)
    };
    covered
        .par_iter()
        .enumerate()
        .map(|(i, c)| {
            let own = (*c)?;
            let q = skin.pos[i] - e;
            let line = if q.z > 0.1 { -0.075 } else { 0.056 - 0.05 * smooth(-0.005, 0.05, q.z) + 0.02 * smooth(0.05, 0.07, q.x.abs()) * smooth(0.03, 0.0, q.z) };
            let grows = q.y - line + 0.0056;
            let ear = ears.iter().map(|a| ((skin.pos[i] - *a) * vec3(1.0, 0.8, 1.0)).length() - 0.03).fold(f32::INFINITY, f32::min);
            Some((if own { edge(i, true) } else { -edge(i, false) }).min(grows).min(ear))
        })
        .collect()
}

/// Lowers the scalp where all these hair styles cover it: from afar both get simpler, and it would come through.
pub fn sink(h: &Human, skin: &mut MeshData, hair: &[MeshData]) {
    let all: Vec<_> = hair.iter().map(|m| depths(h, skin, m, 0.09)).collect();
    for (i, (p, n)) in skin.pos.iter_mut().zip(&skin.nrm).enumerate() {
        let depth = all.iter().map(|d| d[i].unwrap_or(-1.0)).fold(f32::INFINITY, f32::min);
        *p -= n.normalize_or_zero() * 0.012 * smooth(0.0112, 0.027, depth);
    }
}

/// Lowers the skin under cloth in the same way, away from where it comes out.
pub fn sink_under(skin: &mut MeshData, cloth: &MeshData) {
    let triangles: Vec<[Vec3; 3]> = cloth.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| cloth.pos[i as usize])).collect();
    let covers = |(&p, n): (&Vec3, &Vec3)| {
        let d = n.normalize_or(Vec3::Y);
        triangles.iter().any(|t| hit(p, d, t).is_some_and(|far| (-0.003..0.04).contains(&far)))
    };
    let covered: Vec<bool> = skin.pos.par_iter().zip(&skin.nrm).map(covers).collect();
    let bare: Vec<Vec3> = skin.pos.iter().zip(&covered).filter(|(_, c)| !**c).map(|(p, _)| *p).collect();
    skin.pos.par_iter_mut().zip(&skin.nrm).zip(&covered).filter(|(_, c)| **c).for_each(|((p, n), _)| {
        let edge = bare.iter().map(|q| q.distance_squared(*p)).fold(f32::INFINITY, f32::min).sqrt();
        *p -= n.normalize_or_zero() * 0.016 * smooth(0.004, 0.028, edge);
    });
}

/// The strands around `hair`, lying on the skin of all these heads. Short hair comes down to them at its edge.
pub fn strands(heads: &[Human], hair: &mut MeshData, short: bool) -> MeshData {
    let e = eyes(&heads[0]);
    let all: Vec<MeshData> = heads.iter().map(|h| finer(&h.part("body", &Default::default(), &|_, _| true))).collect();
    let skin = &all[0];
    let known = depths(&heads[0], skin, hair, 0.035);
    let depth: Vec<f32> = known.iter().map(|d| d.unwrap_or(-1.0)).collect();
    // Faces differ a little, all of it lies on the furthest
    let lift = |i: usize, n: Vec3| all.iter().map(|m| (m.pos[i] - skin.pos[i]).dot(n)).fold(0.0f32, f32::max).min(0.008);
    // Not a lid that hovers over the forehead
    let head: Vec<usize> = (0..skin.pos.len()).filter(|&i| short && known[i].is_some()).collect();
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
        if seam || d.iter().all(|d| *d < -OUT) || d.iter().all(|d| *d > UNDER) || t.iter().any(|&i| known[i as usize].is_none()) {
            continue;
        }
        for &i in t {
            let i = i as usize;
            if place[i] == u32::MAX {
                let n = skin.nrm[i].normalize_or(Vec3::Y);
                // Six tenths of the picture lie under the hair, where it is closed
                let v = if depth[i] > 0.0 { 0.6 * (1.0 - depth[i] / UNDER) } else { 0.6 - 0.4 * depth[i] / OUT }.clamp(0.0, 1.0);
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

/// The middle of the skull, a little behind the eyes.
fn middle(h: &Human) -> Vec3 {
    eyes(h) + vec3(0.0, 0.02, 0.09)
}

/// Uneven like locks and not smooth like a shell, and a fringe that lies on the forehead instead of standing off
/// like the peak of a cap.
pub fn rough_up(h: &Human, m: &mut MeshData, item: &str) {
    let (e, c) = (eyes(h), middle(h));
    let skin = h.part("body", &Default::default(), &|_, _| true);
    let front: Vec<usize> = (0..skin.pos.len()).filter(|&i| skin.pos[i].y > e.y - 0.02 && skin.pos[i].z < e.z + 0.08 && skin.pos[i].distance(c) < 0.17).collect();
    let curls = item == "afro01";
    let falls = matches!(item, "long01" | "bob01" | "bob02" | "short03");
    m.pos.par_iter_mut().zip(&mut m.nrm).for_each(|(p, n)| {
        let q = *p - e;
        let brow = smooth(0.03, -0.012, q.z) * smooth(0.105, 0.055, q.y) * smooth(-0.03, 0.0, q.y);
        if brow > 0.0 && let Some(&i) = front.iter().min_by(|&&a, &&b| skin.pos[a].distance_squared(*p).total_cmp(&skin.pos[b].distance_squared(*p))) {
            let up = skin.nrm[i].normalize_or(Vec3::NEG_Z);
            let off = (*p - skin.pos[i]).dot(up);
            *p -= up * ((off - 0.009).max(0.0) * 0.65 * brow);
        }
        let d = (*p - c).normalize_or(Vec3::Y);
        if curls {
            // A ball of curls takes light as one
            *n = (*n * 0.35 + d * 0.65).normalize_or(d);
            *p += d * 0.0055 * uneven(*p * 1.5, false);
        } else {
            let step = 0.004;
            let (u, v) = d.any_orthonormal_pair();
            let at = |q: Vec3| 0.0042 * uneven(q, falls);
            let here = at(*p);
            let slope = u * (at(*p + u * step) - here) + v * (at(*p + v * step) - here);
            *n = (*n - slope / step).normalize_or(d);
            // Hardly inwards, where the scalp is
            *p += d * here.max(-0.0012);
        }
    });
}

/// Locks that stand off a little, mostly where hair ends: they break the outline and the hem.
/// `m` still has the uvs of the pack's picture.
pub fn tufts(h: &Human, m: &MeshData, field: &Field, item: &str) -> MeshData {
    let curls = item == "afro01";
    // An afro is all tufts, its pack mesh has fewer triangles
    let count = if curls { 320 } else { 145 };
    let (e, c) = (eyes(h), middle(h));
    // Combed back or falling
    let back = matches!(item, "short04" | "ponytail01");
    let (short, long, off) = match item {
        "afro01" => (0.013, 0.021, 0.013),
        "short01" => (0.012, 0.022, 0.005),
        "short02" | "short03" => (0.018, 0.034, 0.005),
        "short04" | "ponytail01" => (0.02, 0.034, 0.0025),
        _ => (0.024, 0.045, 0.004),
    };
    let tris = m.idx.as_chunks::<3>().0;
    let corners: Vec<[Vec3; 3]> = tris.iter().map(|t| t.map(|i| m.pos[i as usize])).collect();
    let mut sum = 0.0f32;
    let areas: Vec<f32> = corners
        .iter()
        .map(|t| {
            let head = t[0].y > e.y - 0.15 && t[0].distance(c) < 0.2;
            sum += if head { (t[1] - t[0]).cross(t[2] - t[0]).length() } else { 0.0 };
            sum
        })
        .collect();
    let drawn = |k: usize, s: f32, t: f32| {
        let [a, b, c] = tris[k].map(|i| m.uv[i as usize]);
        field.alpha(a + (b - a) * s + (c - a) * t) > 0.7
    };
    // Hair, not only its mesh, on this ray
    let covered = |o: Vec3, d: Vec3, reach: f32| {
        corners.par_iter().enumerate().any(|(k, t)| hit_at(o, d, t).is_some_and(|(far, s, t)| (0.0..reach).contains(&far) && drawn(k, s, t)))
    };
    let mut rng = Rng::from_name(item);
    let mut out = MeshData::default();
    let mut roots: Vec<(Vec3, bool)> = Vec::new();
    // The hem first, it needs them most
    for turn in 0..40000 {
        let hem_only = turn < 24000;
        if hem_only && roots.len() >= count.min(145) * 3 / 5 {
            continue;
        }
        if roots.len() == count {
            break;
        }
        let k = areas.partition_point(|a| *a < rng.f() * sum).min(tris.len() - 1);
        let (mut s, mut t) = (rng.f(), rng.f());
        if s + t > 1.0 {
            (s, t) = (1.0 - s, 1.0 - t);
        }
        let i = tris[k].map(|i| i as usize);
        let [p0, p1, p2] = corners[k];
        let p = p0 + (p1 - p0) * s + (p2 - p0) * t;
        let d = (p - c).normalize_or(Vec3::Y);
        let mut n = (m.nrm[i[0]] * (1.0 - s - t) + m.nrm[i[1]] * s + m.nrm[i[2]] * t).normalize_or(d);
        if n.dot(d) < 0.0 {
            n = -n;
        }
        // Along the painted strands, carried over from the picture to the head
        let [a, b, g] = i.map(|i| m.uv[i]);
        let (du, dv) = (b - a, g - a);
        let det = du.perp_dot(dv);
        if det.abs() < 1e-9 || n.dot(d) < 0.3 || !drawn(k, s, t) {
            continue;
        }
        let way = field.way(a + du * s + dv * t);
        let (x, y) = (way.perp_dot(dv) / det, du.perp_dot(way) / det);
        let along = (p1 - p0) * x + (p2 - p0) * y;
        let mut along = (along - n * along.dot(n)).normalize_or_zero();
        // From the crown outwards
        let crown = e + vec3(0.0, 0.11, 0.13);
        let tail = p.distance(c) > 0.135;
        let to = if tail { Vec3::NEG_Y } else if back { vec3(0.0, -0.25, 1.0) } else { (p - crown).normalize_or(Vec3::NEG_Y) + vec3(0.0, -0.35, 0.0) };
        let to = (to - n * to.dot(n)).normalize_or(along);
        if along.dot(to) < 0.0 {
            along = -along;
        }
        // Where the paint ends it tells little of the way
        if along.dot(to) < 0.6 {
            along = to;
        }
        if curls {
            along = Quat::from_axis_angle(n, rng.range(-2.0, 2.0)) * to;
        }
        let ahead = p + along * 0.014 - n * 0.001;
        let hem = !covered(ahead - d * 0.02, d, 0.04);
        if hem_only && !hem {
            continue;
        }
        let apart = if hem { 0.0075f32 } else if curls { 0.0112 } else { 0.0155 };
        if along == Vec3::ZERO || roots.iter().any(|(q, edge)| q.distance(p) < if *edge { apart.min(0.0075) } else { apart }) {
            continue;
        }
        // Only the uppermost layer
        if covered(p + d * 0.0015, d, 0.03) {
            continue;
        }
        roots.push((p, hem));
        let along = Quat::from_axis_angle(n, rng.range(-0.22, 0.22)) * along;
        let side = n.cross(along);
        let len = rng.range(short, long) * if hem { 0.75 } else { 1.0 };
        let (wide, off) = (rng.range(0.0045, 0.0085) * if curls { 1.7 } else { 1.0 }, off * rng.range(0.3, 1.0));
        // Single tips fall over the brows, or the fringe ends in a line
        let lowest = rng.range(0.013, 0.024);
        let u = if curls { rng.range(0.08, 0.92) } else { rng.f() };
        for row in 0..3u32 {
            let f = row as f32 * 0.5;
            // Bent around the head, which is about this wide
            let q = p - n * 0.0012 + along * (len * f) + n * (off * f * f + 0.0016 * f - (len * f).powi(2) / 0.22);
            let up = (n + along * (len * f / 0.11)).normalize();
            // A lock is thinner at a hem, where it lies on the skin, and runs out to a point with the picture cut to
            // it. Of the picture it has the part where the hairs come apart: with its closed part it is a block
            let wide = wide * if curls { 1.0 - 0.35 * f } else { (1.0 - 0.75 * f * f) * if hem { 0.7 } else { 1.0 } };
            for s in [-1.0f32, 1.0] {
                let uv = if curls { vec2(u + s * 0.07, (0.83 - (0.83 - CURLS) * f) * KEPT) } else { vec2(u + s * wide / TILE, KEPT + (0.4 + 0.57 * f) * (1.0 - KEPT)) };
                out.push(lifted(q + side * (s * wide), e, lowest, 0.006), (up + side * (s * if curls { 0.0 } else { 0.3 })).normalize(), uv);
                out.skin.push(m.skin[i[0]]);
            }
        }
        let v = out.pos.len() as u32 - 6;
        out.idx.extend([0, 2, 1, 1, 2, 3, 2, 4, 3, 3, 4, 5].map(|k| v + k));
    }
    out
}
