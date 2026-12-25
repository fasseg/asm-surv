//! Coats with a figure of their own (assets/MADE.md): cut out of it by what is measured on it, as a vest is, and
//! hung as the dust coat is.

use std::collections::{BTreeMap, HashMap, HashSet};
use std::f32::consts::TAU;

use glam::{Vec2, Vec3, vec2};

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
/// At most so many of them lie between shirt and coat, and so many are kept for the cut that opens the front.
const BACKING: usize = 800;
const FRONT: usize = 200;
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
            let at_neck = neck.beyond(p) > -0.1 && far < 0.078 || neck.beyond(p) > -0.05 && far < 0.095;
            // What of the collar stands higher than the figure's neck is cut in splinters where its head goes off
            !(p.y > chest + 0.05 && ((light && p.x.abs() < 0.12) || at_neck || neck.beyond(p) > -0.004))
        }
        2 | 3 => true,
        _ => false,
    };
    let mut m = figure.cut(&Cut { triangles: MADE_FUR * 7 / 10, low, turned: true, mended: true }, &keep);
    // The straight rims stay as they were cut
    let wrists = [true, false].map(|left| Seam::wrist(h, left).at);
    let straight = |p: Vec3| p.y < low + 0.02 || wrists.iter().any(|w| w.distance(p) < 0.14);
    let strands = unravelled(&mut m, 0.009, 12, &straight);
    let holes = closed(&mut m, &straight);
    // Where sleeve and trunk were spread apart on the figure and lie on each other on us, the cloth is torn into
    // points: evened there, before it is lifted off our clothes and after
    let pits = ["upper_arm_l", "upper_arm_r"].map(|bone| joint(h, bone) - Vec3::Y * 0.1);
    let torn = |p: Vec3| pits.iter().map(|q| smooth(0.26, 0.14, q.distance(p))).fold(0.0, f32::max);
    evened(&mut m, 6, &torn);
    // And the collar's rim along itself
    let shoulder = joint(h, "upper_arm_r").y;
    smoothed(&mut m, 8, &|p| p.y > shoulder);
    let collar = |p: Vec3| p.y > neck.at.y - 0.17 && p.x.abs() < 0.17;
    let belt = chest - 0.09..chest + 0.03;
    let mended = |m: &mut MeshData| {
        // Fur is thick, and so much room keeps the shirt inside when the arms move
        evened(m, 1, &torn);
        lifted(h, m, 0.022, 0.08);
        with_the_shirt(m, h, &torn);
        // What stands across or shows its back on sleeves and in the armpits is torn cloth, and so is what is left
        // of it at its rims
        let across = without_folds(m, h, &|p, arm| !straight(p) && (arm > 0.3 || pits.iter().any(|q| q.distance(p) < 0.2)));
        // The collar is of large triangles and keeps its rim, but for splinters in front of the neck
        let teeth = unravelled(m, f32::INFINITY, 3, &|p| straight(p) || p.y < hips + 0.03 || collar(p))
            + unravelled(m, 0.012, 3, &|p| !collar(p))
            + unravelled(m, f32::INFINITY, 4, &|p| p.z > neck.at.z - 0.02 || !(-0.16..0.0).contains(&neck.beyond(p)) || (p - neck.at).reject_from(neck.dir).length() > 0.125);
        let scraps = without_scraps(m, 60);
        smoothed(m, 8, &|p| !straight(p) && p.y > hips + 0.03);
        // Strokes and cracks painted on the fur, but not on the belt and not the seam along the hem
        let picture = Fur::of(id, m, fur, &|p| p.y < hips - 0.03 && p.y > low + 0.05);
        let flecks = picture.without_flecks(m, &|p| p.y < low + 0.05 || (belt.contains(&p.y) && p.x.abs() < 0.25));
        let own = m.idx.len() / 3;
        doubled(m, &collar);
        let lined = m.idx.len() / 3 - own;
        // And under all of it a second skin of fur: whatever is open in the cut-out cloth shows that
        let skirt = under_skirt(m, h, &picture, axis, low + 0.004, belt.start + 0.05);
        let used = own + lined + skirt.idx.len() / 3 + FRONT;
        let shirt = over_shirt(m, h, &picture, belt.start + 0.02, MADE_FUR.saturating_sub(used).min(BACKING));
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("{id}: gone {across} triangles of folds, {teeth} of ragged rims, {scraps} of scraps; {flecks} with flecks; {} pieces of clean fur", picture.places.len());
            eprintln!("{id}: {own} of the figure, {lined} the collar's lining, {} under the skirt, {} over the shirt", skirt.idx.len() / 3, shirt.idx.len() / 3);
        }
        m.append(&skirt);
        m.append(&shirt);
    };
    let m = hung_coat(h, id, m, 0, &mended);
    assert!(m.idx.len() / 3 <= MADE_FUR, "{id}: {} triangles", m.idx.len() / 3);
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

/// Takes strands off the rims, from their ends on: triangles with two free edges that are thinner than `thin`, as
/// many `times`. Not where `straight` says that a rim was cut straight. How many went.
fn unravelled(m: &mut MeshData, thin: f32, times: usize, straight: &dyn Fn(Vec3) -> bool) -> usize {
    let (of, _) = places(m);
    let before = m.idx.len() / 3;
    for _ in 0..times {
        let rim = rims(m, &of);
        let strand = |t: &[u32; 3]| {
            let p = t.map(|i| m.pos[i as usize]);
            let free = edges(t).iter().filter(|e| rim.contains(&(of[e.0 as usize], of[e.1 as usize]))).count();
            let long = edges(t).iter().map(|e| m.pos[e.0 as usize].distance(m.pos[e.1 as usize])).fold(0.0, f32::max);
            free >= 2 && (p[1] - p[0]).cross(p[2] - p[0]).length() / long.max(1e-6) < thin && !p.iter().any(|p| straight(*p))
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

/// Folds under the arms stand across the arm or show their back in places, and cloth of one side is a hole there:
/// such triangles go, where `which` says so by their place and how much the arms carry of it. How many went.
fn without_folds(m: &mut MeshData, h: &Human, which: &dyn Fn(Vec3, f32) -> bool) -> usize {
    let Some(under) = Shirt::of(h) else { return 0 };
    let before = m.idx.len() / 3;
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let (middle, skin) = ((a + b + c) / 3.0, &m.skin[t[0] as usize]);
        let up = || under.mesh.nrm[under.nearest(middle, None, skin)];
        !which(middle, Shirt::carried(&under.regions, skin)) || (b - a).cross(c - a).normalize_or_zero().dot(up()) > 0.1
    }).flatten().copied().collect();
    before - m.idx.len() / 3
}

/// Which triangles hang together, over the seams of the picture: a number for each of `tris`.
fn pieces(m: &MeshData, tris: &[usize]) -> Vec<usize> {
    fn root(of: &mut [usize], mut i: usize) -> usize {
        while of[i] != i {
            of[i] = of[of[i]];
            i = of[i];
        }
        i
    }
    let (of, _) = places(m);
    let mut piece: Vec<usize> = (0..tris.len()).collect();
    let mut first: HashMap<(usize, usize), usize> = HashMap::new();
    for (k, &t) in tris.iter().enumerate() {
        for (a, b) in edges(&m.idx.as_chunks::<3>().0[t]) {
            let (a, b) = (of[a as usize], of[b as usize]);
            let other = *first.entry((a.min(b), a.max(b))).or_insert(k);
            let (x, y) = (root(&mut piece, k), root(&mut piece, other));
            piece[x] = y;
        }
    }
    (0..tris.len()).map(|k| root(&mut piece, k)).collect()
}

/// Drops what hangs together with fewer than `least` triangles. How many went.
fn without_scraps(m: &mut MeshData, least: usize) -> usize {
    let all: Vec<usize> = (0..m.idx.len() / 3).collect();
    let piece = pieces(m, &all);
    let mut size: HashMap<usize, usize> = HashMap::new();
    piece.iter().for_each(|p| *size.entry(*p).or_default() += 1);
    m.idx = m.idx.as_chunks::<3>().0.iter().zip(&piece).filter(|t| size[t.1] >= least).flat_map(|t| *t.0).collect();
    all.len() - m.idx.len() / 3
}

/// Clean pieces of fur in the figure's picture, to lay where the figure has none.
struct Fur {
    picture: cooker::scene::Image,
    /// Their corners in the picture's points, and their colours
    places: Vec<(Vec2, Vec3)>,
    side: f32,
    /// The picture's points on a metre of cloth
    dense: f32,
    colour: Vec3,
}

impl Fur {
    /// A piece is so many cells of so many points wide, at least and at most.
    const CELLS: (usize, usize) = (4, 24);
    const CELL: usize = 8;

    /// Looked for in the picture of the figure `id` where the cloth `which` of the coat has it; `colour` is the fur's.
    fn of(id: &str, m: &MeshData, colour: Vec3, which: &dyn Fn(Vec3) -> bool) -> Self {
        let picture = crate::made::image(&format!("{id}:diff")).unwrap_or_else(|e| panic!("{e}"));
        let (wide, high) = (picture.width as usize, picture.height as usize);
        let size = vec2(wide as f32, high as f32);
        let mut cloth = vec![false; wide * high];
        let mut scales = Vec::new();
        for t in m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| which(m.pos[i as usize]))) {
            let [a, b, c] = t.map(|i| m.uv[i as usize] * size);
            let [p, q, r] = t.map(|i| m.pos[i as usize]);
            let (area, real) = ((b - a).perp_dot(c - a), (q - p).cross(r - p).length());
            if area.abs() < 1.0 || real < 1e-6 {
                continue;
            }
            scales.push((area.abs() / real).sqrt());
            let (lo, hi) = (a.min(b).min(c).max(Vec2::ZERO), a.max(b).max(c).min(size - 1.0));
            for y in lo.y as usize..=hi.y as usize {
                for x in lo.x as usize..=hi.x as usize {
                    let at = vec2(x as f32 + 0.5, y as f32 + 0.5);
                    let (u, v, w) = ((b - at).perp_dot(c - at) / area, (c - at).perp_dot(a - at) / area, (a - at).perp_dot(b - at) / area);
                    cloth[y * wide + x] |= u >= 0.0 && v >= 0.0 && w >= 0.0;
                }
            }
        }
        scales.sort_by(f32::total_cmp);
        let mut fur = Self { picture, places: Vec::new(), side: 0.0, dense: scales.get(scales.len() / 2).copied().unwrap_or(1000.0), colour };
        let (across, down) = (wide / Self::CELL, high / Self::CELL);
        let cells: Vec<(Vec3, usize)> = (0..across * down).map(|k| {
            let (x0, y0) = (k % across * Self::CELL, k / across * Self::CELL);
            let of_cloth = (0..Self::CELL * Self::CELL).map(|i| (x0 + i % Self::CELL, y0 + i / Self::CELL)).filter(|(x, y)| cloth[y * wide + x]);
            let clean = of_cloth.map(|(x, y)| fur.point(x, y)).filter(|c| !fur.pale(*c) && !fur.black(*c));
            clean.fold((Vec3::ZERO, 0), |(s, n), c| (s + c, n + 1))
        }).collect();
        for wide in (Self::CELLS.0..=Self::CELLS.1).rev() {
            for y in 0..=down - wide {
                for x in 0..=across - wide {
                    let (sum, n) = (0..wide * wide).map(|i| cells[(y + i / wide) * across + x + i % wide]).fold((Vec3::ZERO, 0), |a, b| (a.0 + b.0, a.1 + b.1));
                    if n * 100 >= (wide * Self::CELL).pow(2) * 98 {
                        fur.places.push((vec2((x * Self::CELL) as f32, (y * Self::CELL) as f32), sum / n as f32));
                    }
                }
            }
            fur.side = (wide * Self::CELL) as f32;
            // A few to choose the colour from
            if fur.places.len() >= 12 {
                break;
            }
            if wide > Self::CELLS.0 {
                fur.places.clear();
            }
        }
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("{id}: picture {size}, {:.0} points a metre, {} clean pieces of {} points", fur.dense, fur.places.len(), fur.side);
        }
        assert!(!fur.places.is_empty(), "{id}: no clean fur in its picture");
        fur
    }

    fn point(&self, x: usize, y: usize) -> Vec3 {
        let i = (y.min(self.picture.height as usize - 1) * self.picture.width as usize + x.min(self.picture.width as usize - 1)) * 4;
        Vec3::from([0, 1, 2].map(|k| f32::from(self.picture.pixels[i + k]) / 255.0))
    }

    fn pale(&self, c: Vec3) -> bool {
        c.element_sum() > (self.colour.element_sum() * 1.8).max(1.33)
    }

    fn black(&self, c: Vec3) -> bool {
        c.element_sum() < 0.18
    }

    /// The clean piece of a colour nearest to `like`.
    fn piece(&self, like: Vec3) -> Vec2 {
        self.places.iter().min_by(|a, b| a.1.distance_squared(like).total_cmp(&b.1.distance_squared(like))).expect("some").0
    }

    /// Lays one clean piece over the triangles `tris`, straight from the side they face, there and back again where
    /// they are larger than it.
    fn laid(&self, m: &mut MeshData, tris: &[usize], piece: Vec2) {
        let size = vec2(self.picture.width as f32, self.picture.height as f32);
        let side = self.side - 4.0;
        let fold = |v: f32| {
            let v = (v * self.dense).rem_euclid(2.0 * side);
            2.0 + if v > side { 2.0 * side - v } else { v }
        };
        let mut new: HashMap<(u32, usize), u32> = HashMap::new();
        for &k in tris {
            let t = [0, 1, 2].map(|i| m.idx[k * 3 + i]);
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            let n = (b - a).cross(c - a).abs();
            let axis = if n.y > n.x.max(n.z) { 1 } else if n.x > n.z { 0 } else { 2 };
            for (i, v) in t.into_iter().enumerate() {
                m.idx[k * 3 + i] = *new.entry((v, axis)).or_insert_with(|| {
                    let (p, n, skin) = (m.pos[v as usize], m.nrm[v as usize], m.skin[v as usize]);
                    let at = [vec2(p.z, p.y), vec2(p.x, p.z), vec2(p.x, p.y)][axis];
                    m.skin.push(skin);
                    m.push(p, n, (piece + vec2(fold(at.x), fold(at.y))) / size)
                });
            }
        }
    }

    /// Triangles on which the picture has pale strokes or black cracks get clean fur of the colour around, but where
    /// `stays` says so. How many did.
    fn without_flecks(&self, m: &mut MeshData, stays: &dyn Fn(Vec3) -> bool) -> usize {
        const STEPS: usize = 12;
        let size = vec2(self.picture.width as f32, self.picture.height as f32);
        let mut found: Vec<(usize, Vec3, usize)> = Vec::new();
        for (k, t) in m.idx.as_chunks::<3>().0.iter().enumerate() {
            if stays(t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0) {
                continue;
            }
            let [a, b, c] = t.map(|i| m.uv[i as usize] * size);
            let (mut pale, mut black, mut sum, mut clean, mut all) = (0, 0, Vec3::ZERO, 0, 0);
            for i in 0..=STEPS {
                for j in 0..=STEPS - i {
                    let at = a + (b - a) * (i as f32 / STEPS as f32) + (c - a) * (j as f32 / STEPS as f32);
                    let colour = self.point(at.x.max(0.0) as usize, at.y.max(0.0) as usize);
                    all += 1;
                    if self.pale(colour) {
                        pale += 1;
                    } else if self.black(colour) {
                        black += 1;
                    } else {
                        sum += colour;
                        clean += 1;
                    }
                }
            }
            // So many points of the picture are a fleck of half a centimetre
            let points = (b - a).perp_dot(c - a).abs() * 0.5 / all as f32;
            if pale * 40 > all || (pale > 0 && pale as f32 * points > 12.0) || black * 8 > all {
                found.push((k, sum, clean));
            }
        }
        let tris: Vec<usize> = found.iter().map(|f| f.0).collect();
        let mut groups: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
        pieces(m, &tris).into_iter().enumerate().for_each(|(i, piece)| groups.entry(piece).or_default().push(i));
        for group in groups.values() {
            let (sum, n) = group.iter().fold((Vec3::ZERO, 0), |(s, n), &i| (s + found[i].1, n + found[i].2));
            let like = if n > 20 { sum / n as f32 } else { self.colour };
            self.laid(m, &group.iter().map(|&i| found[i].0).collect::<Vec<_>>(), self.piece(like));
        }
        tris.len()
    }
}

/// How far behind the coat its backing lies.
const BEHIND: f32 = 0.006;

/// Values on a mesh or grid where some are `known`: the others are those around them, and all are evened, no known one
/// more than it was.
fn spread(known: &[Option<f32>], around: &[Vec<usize>], least: f32) -> Vec<f32> {
    let mut have = known.to_vec();
    for _ in 0..60 {
        have = (0..have.len()).map(|k| have[k].or_else(|| {
            let near: Vec<f32> = around[k].iter().filter_map(|&n| have[n]).collect();
            (!near.is_empty()).then(|| near.iter().sum::<f32>() / near.len() as f32)
        })).collect();
    }
    let mut by: Vec<f32> = have.into_iter().map(|v| v.unwrap_or(least)).collect();
    for _ in 0..4 {
        by = (0..by.len()).map(|k| {
            let mean = (by[k] + around[k].iter().map(|&n| by[n]).sum::<f32>()) / (around[k].len() + 1) as f32;
            known[k].map_or(mean, |v| mean.min(v))
        }).collect();
    }
    by
}

/// A second skirt right behind the coat's, a ring of plain cloth from the height `low` to `top`, seen from outside
/// through every gap and from below as its lining.
fn under_skirt(m: &MeshData, h: &Human, fur: &Fur, axis: Vec3, low: f32, top: f32) -> MeshData {
    const COLS: usize = 32;
    let regions = crate::body::regions(&h.skeleton);
    let trunk = |i: u32| Shirt::carried(&regions, &m.skin[i as usize]) < 0.3;
    let coat = MeshData { pos: m.pos.clone(), idx: m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| trunk(i))).flatten().copied().collect(), ..MeshData::default() };
    let clothes = chars::made_player(std::ptr::eq(h, CAST.woman()));
    let rows = ((top - low) / 0.065).ceil() as usize;
    let way = |col: usize| {
        let (s, c) = (col as f32 / COLS as f32 * TAU).sin_cos();
        Vec3::new(s, 0.0, c)
    };
    let from = |row: usize| axis.with_y(low + (top - low) * row as f32 / rows as f32);
    // The clothes under it, and the first of the coat after them
    let at: Vec<(f32, Option<f32>)> = (0..(rows + 1) * COLS).map(|k| {
        let (o, d) = (from(k / COLS), way(k % COLS));
        let mut inner = 0.0f32;
        for mesh in clothes.iter().flat_map(|c| [&c.trousers, &c.shirt]) {
            let mut far = 0.0;
            for _ in 0..12 {
                let Some(p) = crate::body::hit(mesh, o + d * (far + 0.001), d) else { break };
                far = (p - o).length();
                if far > 0.3 {
                    break;
                }
                inner = inner.max(far);
            }
        }
        let cloth = crate::body::hit(&coat, o + d * inner, d).map(|p| (p - o).length() - BEHIND);
        (inner, cloth.filter(|far| *far < 0.42))
    }).collect();
    let around: Vec<Vec<usize>> = (0..at.len()).map(|k| {
        let (row, col) = (k / COLS, k % COLS);
        let mut near = vec![row * COLS + (col + 1) % COLS, row * COLS + (col + COLS - 1) % COLS];
        if row > 0 { near.push(k - COLS) }
        if row < rows { near.push(k + COLS) }
        near
    }).collect();
    let far = spread(&at.iter().map(|a| a.1).collect::<Vec<_>>(), &around, 0.15);
    let held: Vec<usize> = (0..m.pos.len()).filter(|&i| trunk(i as u32)).collect();
    let mut out = MeshData::default();
    for inside in [false, true] {
        let base = out.pos.len() as u32;
        for k in 0..at.len() {
            let (o, d) = (from(k / COLS), way(k % COLS));
            let p = o + d * far[k].max(at[k].0 + BEHIND);
            let near = *held.iter().min_by(|&&a, &&b| m.pos[a].distance_squared(p).total_cmp(&m.pos[b].distance_squared(p))).expect("a coat");
            out.push(p, if inside { -d } else { d }, Vec2::ZERO);
            out.skin.push(m.skin[near]);
        }
        for k in 0..rows * COLS {
            if inside && from(k / COLS).y > axis.y {
                continue;
            }
            let [a, b, c, d] = [k, k / COLS * COLS + (k + 1) % COLS, k + COLS, (k / COLS + 1) * COLS + (k + 1) % COLS].map(|i| base + i as u32);
            for t in [[a, b, d], [a, d, c]] {
                out.idx.extend(if inside { [t[0], t[2], t[1]] } else { t });
            }
        }
    }
    let all: Vec<usize> = (0..out.idx.len() / 3).collect();
    fur.laid(&mut out, &all, fur.piece(fur.colour));
    crate::mb::used(&out)
}

/// A second skin between the made shirt and the coat: the shirt itself, thinned out to `most` triangles, blown up until
/// it lies right behind the coat and covered with fur. It has the shirt's shape in the armpits, where the coat is torn,
/// and moves as the coat around it does. Not at the neck, not in the opening of the collar, not beyond the sleeves.
fn over_shirt(m: &MeshData, h: &Human, fur: &Fur, low: f32, most: usize) -> MeshData {
    let Some(under) = Shirt::of(h) else { return MeshData::default() };
    let (shirt, neck, chest) = (under.mesh, Seam::neck(h), joint(h, "chest"));
    let (elbow, wrist) = (joint(h, "lower_arm_r"), joint(h, "hand_r"));
    let along = |p: Vec3| (p.with_x(p.x.abs()) - elbow).dot((wrist - elbow).normalize());
    let arm = |s: &Skin| Shirt::carried(&under.regions, s);
    // How far down each sleeve goes, whatever hangs off its rim
    let end = [false, true].map(|right| {
        let mut down: Vec<f32> = (0..m.pos.len()).filter(|&i| arm(&m.skin[i]) > 0.5 && (m.pos[i].x > 0.0) == right).map(|i| along(m.pos[i])).collect();
        down.sort_by(f32::total_cmp);
        down.get(down.len() * 9 / 10).map_or(0.0, |d| d - 0.035)
    });
    let (of, count) = places(shirt);
    let mut skin = MeshData { pos: vec![Vec3::ZERO; count], nrm: vec![Vec3::ZERO; count], uv: vec![Vec2::ZERO; count], skin: vec![Skin::default(); count], ..MeshData::default() };
    of.iter().enumerate().for_each(|(v, &k)| (skin.pos[k], skin.skin[k]) = (shirt.pos[v], shirt.skin[v]));
    for t in shirt.idx.as_chunks::<3>().0 {
        let t = t.map(|i| of[i as usize]);
        let [a, b, c] = t.map(|k| skin.pos[k]);
        let n = (b - a).cross(c - a);
        t.iter().for_each(|&k| skin.nrm[k] += n);
        let middle = (a + b + c) / 3.0;
        let on = if arm(&skin.skin[t[0]]) > 0.5 { along(middle) < end[(middle.x > 0.0) as usize] } else { middle.y > low && neck.beyond(middle) < -0.02 };
        if on {
            skin.idx.extend(t.map(|k| k as u32));
        }
    }
    skin.nrm.iter_mut().for_each(|n| *n = n.normalize_or(Vec3::Y));
    let mut skin = crate::scan::simplify(&crate::mb::used(&skin), most);
    let known: Vec<Option<f32>> = skin.pos.iter().zip(&skin.nrm).map(|(p, n)| {
        let far = crate::body::hit(m, *p, *n)?.distance(*p);
        (far < 0.09).then_some(far - BEHIND)
    }).collect();
    // The opening of the collar shows the shirt
    let open: Vec<bool> = skin.pos.iter().zip(&known).map(|(p, k)| k.is_none() && p.y > chest.y + 0.1 && p.z < neck.at.z && p.x.abs() < 0.11).collect();
    skin.idx = skin.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().any(|&i| open[i as usize])).flatten().copied().collect();
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); skin.pos.len()];
    for (a, b) in skin.idx.as_chunks::<3>().0.iter().flat_map(edges) {
        around[a as usize].push(b as usize);
        around[b as usize].push(a as usize);
    }
    let by = spread(&known, &around, 0.01);
    (0..by.len()).for_each(|k| skin.pos[k] += skin.nrm[k] * by[k].clamp(0.008, 0.08));
    lifted(h, &mut skin, 0.008, 0.08);
    // It goes with the coat right over it, or else with the shirt
    for k in 0..skin.pos.len() {
        let (p, own) = (skin.pos[k], arm(&skin.skin[k]));
        let far = |i: &usize| m.pos[*i].distance_squared(p) + (0.08 * (arm(&m.skin[*i]) - own)).powi(2);
        let near = (0..m.pos.len()).min_by(|a, b| far(a).total_cmp(&far(b))).expect("a coat");
        if far(&near) < 0.03 * 0.03 {
            skin.skin[k] = m.skin[near];
        }
    }
    let all: Vec<usize> = (0..skin.idx.len() / 3).collect();
    fur.laid(&mut skin, &all, fur.piece(fur.colour));
    crate::mb::used(&skin)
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
