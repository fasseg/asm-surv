//! Sandals off made figures (assets/MADE.md): sole and straps by their colour, without the figure's foot. The foot
//! in them is the player's own, in the tone of his or her skin (`chars::barefoot`).

use std::collections::{BTreeMap, HashMap};

use glam::{Vec2, Vec3, vec2, vec3};

use super::{CAST, coat_cloth, joint, smooth};
use crate::body::{Figure, Fit, Patch};
use crate::human::Human;
use crate::mb::{B, MeshData};

/// The sandals that can be made; her figure has `_w` after it. Without a file they are hand-built.
pub const MADE: [&str; 1] = ["wear_sandals"];
/// How many triangles a pair may have, the insoles counted.
pub const MADE_SANDALS: usize = 2000;
/// How far straps stand off the foot, from to.
const OFF: (f32, f32) = (0.003, 0.008);

/// Skin is far more red than yellow, leather and fibre are not.
fn skin(c: Vec3) -> bool {
    c.x > 0.3 && c.x - c.y > (c.y - c.z) * 1.6 && c.x > 0.42 - (c.x - c.y) * 0.5
}

pub fn made_sandals(b: &mut B, h: &Human, id: &str) {
    let under = if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" };
    let figure = Figure::seen(id, h, Fit { under: Some(under), whole: false, skirt: false });
    let ankle = joint(h, "foot_r");
    let count = std::env::var_os("ASSETS_COUNT").is_some();
    if count {
        // From the ground up: how much of a row is skin
        for i in 0..14 {
            let y = i as f32 * 0.012;
            let row: Vec<_> = figure.patches().into_iter().filter(|p| p.region >= 3 && (p.at.y - y - 0.006).abs() < 0.006).collect();
            let area = |of: &dyn Fn(&Patch) -> bool| row.iter().filter(|p| of(p)).map(|p| p.area).sum::<f32>() * 1e4;
            let mean = row.iter().filter(|p| !skin(p.colour)).fold(Vec3::ZERO, |s, p| s + p.colour * p.area) / (area(&|p| !skin(p.colour)) * 1e-4).max(1e-9);
            eprintln!("{id}: {y:.3} m: skin {:.0} cm2, other {:.0} cm2 of colour {mean:.2}", area(&|p| skin(p.colour)), area(&|p| !skin(p.colour)));
        }
    }
    let top = ankle.y + 0.035;
    let mut m = figure.below([top; 2], MADE_SANDALS - 160, &|_, p| !skin(p.colour), &skin);
    tidy(&mut m);
    // The straps on our own foot
    let foot: Vec<(Vec3, Vec3)> = h.pos[..13380].iter().zip(&h.nrm).filter(|(p, _)| p.y < top + 0.03).map(|(p, n)| (crate::models::chars::raised(*p), *n)).collect();
    // As long and wide as our foot and a rim around it: the figure has feet of its own
    for side in [-1.0f32, 1.0] {
        let span = |of: &mut dyn Iterator<Item = Vec3>| of.filter(|p| p.x * side > 0.0).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |b, p| (b.0.min(p), b.1.max(p)));
        let to = span(&mut foot.iter().map(|p| p.0).filter(|p| p.y < 0.035));
        let from = span(&mut m.pos.iter().copied().filter(|p| p.y < 0.02));
        let to = (to.0 - vec3(0.009, 0.0, 0.012), to.1 + vec3(0.009, 0.0, 0.01));
        if count {
            eprintln!("{id}: sole {:.3} by {:.3} m for a foot of {:.3} by {:.3}", from.1.x - from.0.x, from.1.z - from.0.z, to.1.x - to.0.x, to.1.z - to.0.z);
        }
        for p in m.pos.iter_mut().filter(|p| p.x * side > 0.0) {
            let q = to.0 + (*p - from.0) * (to.1 - to.0) / (from.1 - from.0);
            *p = vec3(q.x, p.y, q.z);
        }
    }
    for p in m.pos.iter_mut() {
        let (q, n) = foot.iter().min_by(|a, b| a.0.distance_squared(*p).total_cmp(&b.0.distance_squared(*p))).expect("a foot");
        let up = (*p - *q).dot(n.normalize_or(Vec3::Y));
        // The sole keeps its shape, only its rim makes room
        let by = up.clamp(OFF.0, OFF.1) - up;
        let share = if by > 0.0 { smooth(0.011, 0.016, p.y) } else { smooth(0.022, 0.035, p.y) };
        *p += n.normalize_or(Vec3::Y) * by.clamp(-0.02, 0.03) * share;
        p.y = p.y.max(0.0);
    }
    // What is left of the top of the sole lies level with the insole
    for (p, n) in m.pos.iter_mut().zip(&m.nrm).filter(|(p, n)| (0.006..0.024).contains(&p.y) && n.y > 0.75) {
        p.y = 0.012 + (n.y - 1.0) * 0.004;
    }
    let outside = m.idx.len() / 3;
    insoles(&mut m);
    if count {
        eprintln!("{id}: {} triangles, {outside} off the figure, {} vertices", m.idx.len() / 3, m.pos.len());
    }
    assert!(m.idx.len() / 3 <= MADE_SANDALS, "{id}: {} triangles", m.idx.len() / 3);
    b.mat_id(coat_cloth(id, figure.mat, None)).add_raw(m);
}

/// Without scraps, and with smooth edges: cut out by colour, cloth is torn along its triangles.
pub fn tidy(m: &mut MeshData) {
    let mut ids: HashMap<[i32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| { let n = ids.len(); *ids.entry((*p * 5000.0).round().as_ivec3().to_array()).or_insert(n) }).collect();
    let tris = m.idx.as_chunks::<3>().0.to_vec();
    let mut piece: Vec<usize> = (0..ids.len()).collect();
    loop {
        let mut same = true;
        for t in &tris {
            let least = t.iter().map(|&i| piece[of[i as usize]]).min().expect("three");
            for &i in t {
                same &= piece[of[i as usize]] == least;
                piece[of[i as usize]] = least;
            }
        }
        if same {
            break;
        }
    }
    let mut size: HashMap<usize, usize> = HashMap::new();
    tris.iter().for_each(|t| *size.entry(piece[of[t[0] as usize]]).or_default() += 1);
    let tris: Vec<[u32; 3]> = tris.into_iter().filter(|t| size[&piece[of[t[0] as usize]]] >= 24).collect();
    // In order: where more than two rims meet, a sum in another order is another number
    let mut edges: BTreeMap<(usize, usize), i32> = BTreeMap::new();
    for t in &tris {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            *edges.entry((a.min(b), a.max(b))).or_default() += 1;
        }
    }
    let mut at = vec![Vec3::ZERO; ids.len()];
    (0..m.pos.len()).for_each(|i| at[of[i]] = m.pos[i]);
    for _ in 0..6 {
        let mut sum = vec![(Vec3::ZERO, 0.0f32); at.len()];
        for (&(a, b), _) in edges.iter().filter(|e| *e.1 == 1) {
            sum[a] = (sum[a].0 + at[b], sum[a].1 + 1.0);
            sum[b] = (sum[b].0 + at[a], sum[b].1 + 1.0);
        }
        for (p, (s, n)) in at.iter_mut().zip(sum).filter(|p| p.1.1 > 1.0) {
            *p = p.lerp(s / n, 0.5);
        }
    }
    (0..m.pos.len()).for_each(|i| m.pos[i] = at[of[i]]);
    m.idx = tris.into_flattened();
}

/// The same cloth is tidied into the same bits every time: where many rims meet in one place, their sum depends on the
/// order, and a HashMap has another one each time. Building real sandals twice takes a minute, this does not.
#[cfg(test)]
#[test]
fn tidied_twice_is_the_same() {
    let tidied = || {
        let mut m = MeshData::default();
        for k in 0..40 {
            let at = |turn: f32| vec3(turn.sin(), 0.1 * turn, turn.cos()) / (k as f32 + 3.0);
            let v = [Vec3::ZERO, at(k as f32 * 0.7), at(k as f32 * 0.7 + 0.3)].map(|p| m.push(p, Vec3::Y, Vec2::ZERO));
            m.idx.extend(v);
        }
        tidy(&mut m);
        assert_eq!(m.idx.len(), 120);
        m.pos.iter().flat_map(|p| p.to_array()).map(f32::to_bits).collect::<Vec<_>>()
    };
    let first = tidied();
    assert!((0..20).all(|_| tidied() == first));
}

/// The figure's foot stood where the soles are open: each gets a level top, a little inside its outline.
fn insoles(m: &mut MeshData) {
    for side in [-1.0f32, 1.0] {
        let low: Vec<usize> = (0..m.pos.len()).filter(|&i| m.pos[i].x * side > 0.0 && m.pos[i].y < 0.02).collect();
        let mut at: Vec<(Vec2, usize)> = low.iter().map(|&i| (vec2(m.pos[i].x, m.pos[i].z), i)).collect();
        at.sort_by(|a, b| a.0.x.total_cmp(&b.0.x).then(a.0.y.total_cmp(&b.0.y)));
        // The outline: the hull of what lies on the ground
        let mut hull: Vec<(Vec2, usize)> = Vec::new();
        for pass in 0..2 {
            let start = hull.len();
            let all: Vec<(Vec2, usize)> = if pass == 0 { at.clone() } else { at.iter().rev().copied().collect() };
            for p in all {
                while hull.len() >= start + 2 && (hull[hull.len() - 1].0 - hull[hull.len() - 2].0).perp_dot(p.0 - hull[hull.len() - 1].0) <= 0.0 {
                    hull.pop();
                }
                hull.push(p);
            }
            hull.pop();
        }
        if hull.len() < 3 {
            continue;
        }
        let middle = hull.iter().map(|p| p.0).sum::<Vec2>() / hull.len() as f32;
        // One dark place of the sole's side for all of it, the foot stands on it
        let uv = m.uv[hull[0].1];
        let mut known: HashMap<usize, u32> = HashMap::new();
        let mut on = |m: &mut MeshData, at: Vec2, i: usize| *known.entry(i).or_insert_with(|| {
            m.skin.push(m.skin[i]);
            m.push(vec3(at.x, 0.0115, at.y), Vec3::Y, uv)
        });
        // Three across its length, so that it bends with the toes
        let n = hull.len();
        let inner: Vec<u32> = hull.iter().map(|(p, i)| on(m, middle + (*p - middle) * 0.96, *i)).collect();
        let near = low.iter().copied().min_by(|&a, &b| vec2(m.pos[a].x, m.pos[a].z).distance(middle).total_cmp(&vec2(m.pos[b].x, m.pos[b].z).distance(middle))).expect("a sole");
        let mid = m.push(vec3(middle.x, 0.0115, middle.y), Vec3::Y, uv);
        m.skin.push(m.skin[near]);
        for k in 0..n {
            let (a, c) = (inner[k], inner[(k + 1) % n]);
            let up = (m.pos[a as usize] - m.pos[mid as usize]).cross(m.pos[c as usize] - m.pos[mid as usize]).y;
            m.idx.extend(if up > 0.0 { [mid, a, c] } else { [mid, c, a] });
        }
    }
}
