//! Coats with a figure of their own (assets/MADE.md): cut out of it by what is measured on it, as a vest is, and
//! hung as the dust coat is.

use std::collections::{HashMap, HashSet};
use std::f32::consts::TAU;

use glam::Vec3;

use cooker::scene::Skin;

use super::{CAST, hung_coat, joint, lifted, smooth};
use crate::body::{Cut, Figure, Fit, Patch, Seam};
use crate::human::Human;
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::models::chars;
use crate::rig::skin_from;

/// The looks of the coat that can be a garment of their own, by the names of their models; her figures have `_w`
/// after them. Without its figure in the made set such a look is the hand-built coat in that look's materials.
pub const MADE: [&str; 1] = ["wear_coat-fur"];
/// How many triangles such a coat may have, the lining of its skirt counted.
pub const MADE_FUR: usize = 5600;
/// The fur came out so dark that neither pelts nor seams show in daylight: its picture times this.
const LIFT: [f32; 3] = [1.6, 1.55, 1.5];
/// How many of them are kept for the other side of folds under the arms.
const FOLDS: usize = 450;
/// In how many directions the hem is measured.
const WAYS: usize = 24;

/// The fur coat off the made figure `id`, which wears it over the clothes of his or her made body: sleeves, trunk
/// without the figure's own neck and shirt, and the skirt down to a hem that is made level first.
pub fn made_fur(b: &mut B, h: &Human, id: &str) {
    let under = if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" };
    let mut figure = Figure::seen(id, h, Fit { under: Some(under), whole: true, skirt: true });
    let patches = figure.patches();
    let chest = joint(h, "chest").y;
    let hips = joint(h, "upper_leg_r").y;
    let neck = Seam::neck(h);
    let mean = |what: &str, of: &dyn Fn(&Patch) -> bool| -> Vec3 {
        let (sum, area) = patches.iter().filter(|p| of(p)).fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        assert!(area > 0.0, "{id}: the figure has no {what}");
        sum / area
    };
    let grey = |c: Vec3| c.max_element() - c.min_element() < 0.2 * c.max_element() && c.min_element() > 0.3;
    let fur = mean("skirt", &|p| p.region != 0 && p.at.y < hips && p.at.y > hips - 0.2);
    let shirt = mean("shirt in the collar", &|p| p.region == 1 && p.at.y > chest + 0.05 && neck.beyond(p.at) < 0.0 && p.at.x.abs() < 0.12 && grey(p.colour));

    // The hem by its shape, all around: there the figure is suddenly less wide, or there is nothing between the
    // legs. Its colour does not tell, dark fur is like trousers in its shade
    let axis = (joint(h, "upper_leg_l") + joint(h, "upper_leg_r")) * 0.5;
    let way = |p: Vec3| ((p.x - axis.x).atan2(p.z - axis.z) / TAU).rem_euclid(1.0) * WAYS as f32;
    let height = |ring: usize| hips - 0.16 - 0.01 * ring as f32;
    let mut hem: Vec<f32> = (0..WAYS).map(|k| {
        let wide: Vec<f32> = (0..30).map(|ring| {
            let here = patches.iter().filter(|p| p.region != 0 && way(p.at) as usize == k && (p.at.y - height(ring)).abs() < 0.015);
            here.map(|p| (p.at - axis).with_y(0.0).length()).fold(0.0, f32::max)
        }).collect();
        let drop = |ring: &usize| (wide[*ring] - wide[ring + 2]) / wide[*ring].max(0.05);
        // From above, the first that is a clear step, else the clearest: under the hem the legs have steps too
        let step = (0..28).find(|r| drop(r) > 0.12 && drop(r) >= drop(&(r + 1).min(27))).or_else(|| (0..28).max_by(|a, b| drop(a).total_cmp(&drop(b))));
        height(step.expect("rings") + 1)
    }).collect();
    let measured = hem.clone();
    // One direction may err. Then even, as the cloth is
    let three = |of: &[f32], k: usize| [of[(k + WAYS - 1) % WAYS], of[k], of[(k + 1) % WAYS]];
    hem = (0..WAYS).map(|k| {
        let mut n = three(&hem, k);
        n.sort_by(f32::total_cmp);
        n[1]
    }).collect();
    hem = (0..WAYS).map(|k| three(&hem, k).iter().sum::<f32>() / 3.0).collect();
    let level = hem.iter().sum::<f32>() / WAYS as f32;
    // Below the hips the skirt gets longer or shorter in every direction until it ends at one height
    let top = hips - 0.05;
    figure.moved(&|p, arm| {
        if p.y >= top || arm > 0.5 {
            return p;
        }
        let k = way(p) - 0.5 + WAYS as f32;
        let (at, f) = (k as usize, k.fract());
        let end = hem[at % WAYS] * (1.0 - f) + hem[(at + 1) % WAYS] * f;
        p.with_y(top + (p.y - top) * (top - level) / (top - end))
    });
    // The lumps between the directions are above this
    let low = level + 0.018;

    let keep = |region: usize, p: Vec3, c: Vec3| match region {
        0 => true,
        // The skirt goes with the hips, and the legs in it are gone, see `body::worn`
        1 if p.y < hips => true,
        1 => {
            let light = c.distance_squared(shirt) < c.distance_squared(fur);
            let far = (p - neck.at).reject_from(neck.dir).length();
            let at_neck = neck.beyond(p) > -0.1 && far < 0.062 || neck.beyond(p) > -0.05 && far < 0.095;
            // What of the collar stands higher than the figure's neck is cut in splinters where its head goes off
            !(p.y > chest + 0.05 && ((light && p.x.abs() < 0.12) || at_neck || neck.beyond(p) > -0.004))
        }
        2 | 3 => true,
        _ => false,
    };
    let mut m = figure.cut(&Cut { triangles: MADE_FUR * 3 / 4, low, turned: true, mended: true }, &keep);
    // The straight rims stay as they were cut
    let wrists = [true, false].map(|left| Seam::wrist(h, left).at);
    let straight = |p: Vec3| p.y < low + 0.02 || wrists.iter().any(|w| w.distance(p) < 0.14);
    let strands = unravelled(&mut m, &straight);
    let holes = closed(&mut m, &straight);
    // Where sleeve and trunk were spread apart on the figure and lie on each other on us, the cloth is torn into
    // points: evened there, before it is lifted off our clothes and after
    let pits = ["upper_arm_l", "upper_arm_r"].map(|bone| joint(h, bone) - Vec3::Y * 0.1);
    let torn = |p: Vec3| pits.iter().map(|q| smooth(0.26, 0.14, q.distance(p))).fold(0.0, f32::max);
    evened(&mut m, 6, &torn);
    // And the collar's rim along itself
    let shoulder = joint(h, "upper_arm_r").y;
    smoothed(&mut m, 8, &|p| p.y > shoulder);
    // Room for the collar's lining and for the folds under the arms
    let collar = |p: Vec3| p.y > neck.at.y - 0.17 && p.x.abs() < 0.17;
    let inside = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| collar(m.pos[i as usize]))).count();
    // Fur is thick, and so much room keeps the shirt inside when the arms move
    let mut m = hung_coat(h, id, m, MADE_FUR - inside - FOLDS, &|m| {
        evened(m, 1, &torn);
        lifted(h, m, 0.022, 0.08);
        with_the_shirt(m, h, &torn);
    });
    let left = MADE_FUR.saturating_sub(m.idx.len() / 3 + inside);
    let folds = folds_closed(&mut m, h, left, &|p| p.y > hips + 0.05 && !collar(p) && pits.iter().any(|q| q.distance(p) < 0.36));
    doubled(&mut m, &collar);
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles in all, {inside} of them the collar's lining, {folds} the other side of folds", m.idx.len() / 3);
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: fur {fur:.2}, shirt {shirt:.2}; hem measured {measured:.2?}, level {level:.3}, cut at {low:.3}; {} vertices", m.pos.len());
        eprintln!("{id}: {strands} triangles of strands gone, holes closed {holes:.3?}");
    }
    b.mat_id(fur_cloth(id, figure.mat)).add_raw(m);
}

/// The places of a mesh, whatever seams its picture has: which one every vertex is at, and how many there are.
fn places(m: &MeshData) -> (Vec<usize>, usize) {
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of = m.pos.iter().map(|p| {
        let next = places.len();
        *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    (of, places.len())
}

fn edges(t: &[u32; 3]) -> [(u32, u32); 3] {
    [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])]
}

/// The edges that only one triangle has, as places.
fn rims(m: &MeshData, of: &[usize]) -> HashSet<(usize, usize)> {
    let all: HashSet<(usize, usize)> = m.idx.as_chunks::<3>().0.iter().flat_map(edges).map(|(a, b)| (of[a as usize], of[b as usize])).collect();
    all.iter().filter(|e| e.0 != e.1 && !all.contains(&(e.1, e.0))).copied().collect()
}

/// Takes strands off the rims, from their ends on: triangles as thin as a thread with two free edges. Not where
/// `straight` says that a rim was cut straight. How many went.
fn unravelled(m: &mut MeshData, straight: &dyn Fn(Vec3) -> bool) -> usize {
    const THIN: f32 = 0.009;
    let (of, _) = places(m);
    let before = m.idx.len() / 3;
    for _ in 0..12 {
        let rim = rims(m, &of);
        let strand = |t: &[u32; 3]| {
            let p = t.map(|i| m.pos[i as usize]);
            let free = edges(t).iter().filter(|e| rim.contains(&(of[e.0 as usize], of[e.1 as usize]))).count();
            let long = edges(t).iter().map(|e| m.pos[e.0 as usize].distance(m.pos[e.1 as usize])).fold(0.0, f32::max);
            free >= 2 && (p[1] - p[0]).cross(p[2] - p[0]).length() / long.max(1e-6) < THIN && !p.iter().any(|p| straight(*p))
        };
        let left: Vec<u32> = m.idx.as_chunks::<3>().0.iter().filter(|t| !strand(t)).flatten().copied().collect();
        if left.len() == m.idx.len() {
            break;
        }
        m.idx = left;
    }
    before - m.idx.len() / 3
}

/// Closes the small holes in the cloth, where the figure had a fold that nobody sees from outside while its arms
/// are spread: with a fan in the plain colour of one place of the rim. Where they were and how long their rims.
fn closed(m: &mut MeshData, straight: &dyn Fn(Vec3) -> bool) -> Vec<(Vec3, f32)> {
    const LONGEST: f32 = 0.7;
    let (of, _) = places(m);
    let mut next: HashMap<usize, Vec<usize>> = HashMap::new();
    let mut rim: Vec<(usize, usize)> = rims(m, &of).into_iter().collect();
    rim.sort_unstable();
    rim.iter().for_each(|e| next.entry(e.0).or_default().push(e.1));
    let mut vertex: HashMap<usize, u32> = HashMap::new();
    m.idx.iter().for_each(|&i| { vertex.entry(of[i as usize]).or_insert(i); });
    let mut found = Vec::new();
    for &(start, _) in &rim {
        let mut ring = vec![start];
        while let Some(to) = next.get_mut(ring.last().expect("one")).and_then(Vec::pop) {
            if to == start {
                break;
            }
            ring.push(to);
        }
        let ring: Vec<u32> = ring.iter().map(|k| vertex[k]).collect();
        let at: Vec<Vec3> = ring.iter().map(|&i| m.pos[i as usize]).collect();
        let around: f32 = (0..at.len()).map(|i| at[i].distance(at[(i + 1) % at.len()])).sum();
        if ring.len() < 3 || around > LONGEST || at.iter().any(|p| straight(*p)) {
            if std::env::var_os("ASSETS_COUNT").is_some() && ring.len() > 2 {
                eprintln!("open rim of {} places, {around:.3} m around {:.3}", ring.len(), at.iter().sum::<Vec3>() / at.len() as f32);
            }
            continue;
        }
        let uv = m.uv[ring[0] as usize];
        let mut own: Vec<u32> = ring.iter().map(|&i| {
            let (p, n, skin) = (m.pos[i as usize], m.nrm[i as usize], m.skin[i as usize]);
            m.skin.push(skin);
            m.push(p, n, uv)
        }).collect();
        // Like a zip: always across the corner whose neighbours are closest to each other
        while own.len() > 2 {
            let n = own.len();
            let beside = |i: usize| (own[(i + n - 1) % n], own[(i + 1) % n]);
            let wide = |i: &usize| m.pos[beside(*i).0 as usize].distance(m.pos[beside(*i).1 as usize]);
            let i = (0..n).min_by(|a, b| wide(a).total_cmp(&wide(b))).expect("three");
            let (before, after) = beside(i);
            m.idx.extend([after, own[i], before]);
            own.remove(i);
        }
        found.push((at.iter().sum::<Vec3>() / at.len() as f32, around));
    }
    found
}

/// Evens cloth out where it is `torn`, by how much of 0 to 1: every place goes towards the middle of those
/// around it.
fn evened(m: &mut MeshData, times: usize, torn: &dyn Fn(Vec3) -> f32) {
    let (of, count) = places(m);
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); count];
    for (a, b) in m.idx.as_chunks::<3>().0.iter().flat_map(edges) {
        let (a, b) = (of[a as usize], of[b as usize]);
        if a != b {
            around[a].push(b);
            around[b].push(a);
        }
    }
    let mut at = vec![Vec3::ZERO; count];
    m.pos.iter().zip(&of).for_each(|(p, &k)| at[k] = *p);
    let share: Vec<f32> = at.iter().map(|p| torn(*p)).collect();
    for _ in 0..times {
        at = (0..count).map(|k| {
            let middle = around[k].iter().map(|&n| at[n]).sum::<Vec3>() / around[k].len().max(1) as f32;
            if around[k].is_empty() { at[k] } else { at[k].lerp(middle, 0.6 * share[k]) }
        }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p = at[k]);
}

/// The shirt of his or her made body, under the coat.
struct Shirt {
    mesh: &'static MeshData,
    regions: Vec<usize>,
    /// How much of every vertex the arms carry
    arms: Vec<f32>,
}

impl Shirt {
    fn of(h: &Human) -> Option<Self> {
        let mesh = &chars::made_player(std::ptr::eq(h, CAST.woman()))?.shirt;
        let regions = crate::body::regions(&h.skeleton);
        let arms = mesh.skin.iter().map(|s| Self::carried(&regions, s)).collect();
        Some(Self { mesh, regions, arms })
    }

    fn carried(regions: &[usize], s: &Skin) -> f32 {
        // The skirt's bones come after the body's
        s.bones.iter().zip(s.weights).filter(|b| regions.get(usize::from(*b.0)) == Some(&0)).map(|b| f32::from(b.1) / 255.0).sum()
    }

    /// Its vertex under a place of the coat, on the side the normal tells if there is one. The sleeve's inner side
    /// is as near to the trunk's shirt as to its own: like goes to like.
    fn nearest(&self, p: Vec3, n: Option<Vec3>, skin: &Skin) -> usize {
        let own = Self::carried(&self.regions, skin);
        let far = |k: &usize| {
            let behind = n.is_some_and(|n| self.mesh.nrm[*k].dot(n) < 0.0);
            self.mesh.pos[*k].distance_squared(p) + (0.08 * (self.arms[*k] - own)).powi(2) + if behind { 0.01 } else { 0.0 }
        };
        (0..self.arms.len()).min_by(|a, b| far(a).total_cmp(&far(b))).expect("a shirt")
    }
}

/// Folds under the arms show their back in places, and cloth of one side is a hole there: such triangles, where
/// `which` says so, get their other side too, the clearest first and at most `most`. How many did.
fn folds_closed(m: &mut MeshData, h: &Human, most: usize, which: &dyn Fn(Vec3) -> bool) -> usize {
    let Some(under) = Shirt::of(h) else { return 0 };
    let mut backs: Vec<(f32, [u32; 3])> = m.idx.as_chunks::<3>().0.iter().filter_map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let middle = (a + b + c) / 3.0;
        if !which(middle) {
            return None;
        }
        let up = under.mesh.nrm[under.nearest(middle, None, &m.skin[t[0] as usize])];
        let faces = (b - a).cross(c - a).normalize_or_zero().dot(up);
        (faces < 0.35).then_some((faces, *t))
    }).collect();
    // What lies on its face shows nothing on the side it has, and is only turned over
    let flat: HashSet<[u32; 3]> = backs.iter().filter(|b| b.0 < -0.4).map(|b| b.1).collect();
    m.idx.as_chunks_mut::<3>().0.iter_mut().filter(|t| flat.contains(*t)).for_each(|t| t.swap(1, 2));
    backs.retain(|b| b.0 >= -0.4);
    backs.sort_by(|a, b| a.0.total_cmp(&b.0));
    backs.truncate(most);
    for (_, t) in &backs {
        let [a, b, c] = t.map(|i| {
            let k = i as usize;
            let (p, n, uv, skin) = (m.pos[k], m.nrm[k], m.uv[k], m.skin[k]);
            m.skin.push(skin);
            m.push(p, -n, uv)
        });
        m.idx.extend([a, c, b]);
    }
    backs.len()
}

/// Around the armpits the coat takes the weights of the made shirt under it, by how much `torn` says: what the arms
/// carry and what the trunk goes over into each other at the same places, or the shirt comes through where the
/// arms hang lower than in the bind pose.
fn with_the_shirt(m: &mut MeshData, h: &Human, torn: &dyn Fn(Vec3) -> f32) {
    let Some(under) = Shirt::of(h) else { return };
    let shirt = under.mesh;
    for v in 0..m.pos.len() {
        let share = torn(m.pos[v]);
        if share <= 0.0 {
            continue;
        }
        let near = under.nearest(m.pos[v], Some(m.nrm[v]), &m.skin[v]);
        let part = |s: &Skin, by: f32| s.bones.iter().zip(s.weights).map(|(b, w)| (usize::from(*b), f32::from(w) / 255.0 * by)).collect::<Vec<_>>();
        let mut both: HashMap<usize, f32> = HashMap::new();
        part(&m.skin[v], 1.0 - share).into_iter().chain(part(&shirt.skin[near], share)).for_each(|(b, w)| *both.entry(b).or_default() += w);
        let mut both: Vec<(usize, f32)> = both.into_iter().collect();
        both.sort_unstable_by_key(|b| b.0);
        m.skin[v] = skin_from(&both);
    }
}

/// Gives the cloth where `which` says so an inside of its own triangles, 4 mm behind it: a collar is seen from both
/// sides, and without it one looks through the far one.
fn doubled(m: &mut MeshData, which: &dyn Fn(Vec3) -> bool) {
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for t in m.idx.as_chunks::<3>().0.to_vec() {
        if !t.iter().all(|&i| which(m.pos[i as usize])) {
            continue;
        }
        let [a, b, c] = t.map(|i| *inner.entry(i).or_insert_with(|| {
            let (p, n, uv, skin) = (m.pos[i as usize], m.nrm[i as usize], m.uv[i as usize], m.skin[i as usize]);
            m.skin.push(skin);
            m.push(p - n * 0.004, -n, uv)
        }));
        m.idx.extend([a, c, b]);
    }
}

/// Takes the points off a ragged rim where `which` says so: every place of it goes towards the middle of its two
/// neighbours on the rim.
fn smoothed(m: &mut MeshData, times: usize, which: &dyn Fn(Vec3) -> bool) {
    let (of, count) = places(m);
    let mut beside: Vec<Vec<usize>> = vec![Vec::new(); count];
    let mut rim: Vec<(usize, usize)> = rims(m, &of).into_iter().collect();
    rim.sort_unstable();
    for (a, b) in rim {
        beside[a].push(b);
        beside[b].push(a);
    }
    let mut at = vec![Vec3::ZERO; count];
    m.pos.iter().zip(&of).for_each(|(p, &k)| at[k] = *p);
    let ours: Vec<bool> = at.iter().zip(&beside).map(|(p, n)| n.len() == 2 && which(*p)).collect();
    for _ in 0..times {
        at = (0..count).map(|k| if ours[k] { at[k].lerp((at[beside[k][0]] + at[beside[k][1]]) * 0.5, 0.5) } else { at[k] }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p = at[k]);
}

/// Its material, from the material `of` its file: named like a scan as the dust coat's is, and lighter.
fn fur_cloth(id: &str, of: MatId) -> MatId {
    Mat::register(Mat { name: format!("scan_{id}"), tint: LIFT, ..Mat::get(of).clone() })
}
