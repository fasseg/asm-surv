//! Hoods off made figures (assets/MADE.md): the figure's cloth without its head, laid around our own heads. One
//! hood serves all faces of a sex, so it is fitted to the outermost of them.

use std::collections::{HashMap, HashSet};
use std::f32::consts::{PI, TAU};
use std::sync::{Arc, Mutex};

use glam::{Vec2, Vec3, vec2, vec3};

use super::{CAST, ON, SHIRT, Under, Wearing, coat_cloth, smooth, suit};
use crate::body::{Figure, Fit, hit};
use crate::human::Human;
use crate::mb::{B, MeshData};
use crate::rig::skin_from;
use crate::scan::simplify_by;

/// The hoods that can be made, by the names of their models; her figures have `_w` after them. A look that is not
/// named here, or has no figure in the made set, is the hand-built hood in that look's materials.
pub const MADE: [&str; 1] = ["wear_hood"];
/// How many triangles a made hood may have, the lining counted, and how many of them are its outside.
pub const MADE_HOOD: usize = 3000;
const OUTSIDE: usize = 2150;
/// How far the cloth stays off scalp and ears: the hair under a hood is 5 mm high.
const ROOM: f32 = 0.013;
/// How high the cape lies on the shirt: a made coat or vest lies 12 mm above it.
const HIGH: [f32; 2] = [0.026, 0.034];
/// Directions around the opening for the face.
const AROUND: usize = 36;

/// Which cloth a colour of the figure is of: the hood's is brown, the shirt grey, skin far more red than yellow.
#[derive(Clone, Copy, PartialEq)]
enum Of {
    Hood,
    Shirt,
    Skin,
}

fn of(c: Vec3) -> Of {
    if c.x - c.z < 0.045 && c.element_sum() > 0.6 {
        Of::Shirt
    } else if c.x > 0.3 && c.x - c.y > (c.y - c.z) * 1.6 {
        Of::Skin
    } else {
        Of::Hood
    }
}

/// The nose's tip and the chin of a face, from places on it: on its middle line.
fn face(points: &[Vec3], eyes: f32) -> (Vec3, f32) {
    let mid = |p: &&Vec3| p.x.abs() < 0.012 && p.z < 0.0;
    let nose = points.iter().filter(mid).filter(|p| (p.y - eyes).abs() < 0.08).copied().reduce(|a, b| if b.z < a.z { b } else { a }).unwrap_or(Vec3::ZERO);
    // Down from the nose as long as the face does not go back towards the throat
    let mut chin = nose.y;
    while chin > nose.y - 0.12 && points.iter().filter(mid).any(|p| (p.y - chin).abs() < 0.004 && p.z < nose.z + 0.045) {
        chin -= 0.002;
    }
    (nose, chin)
}

pub fn made_hood(b: &mut B, h: &Human, id: &str) {
    let woman = std::ptr::eq(h, CAST.woman());
    let count = std::env::var_os("ASSETS_COUNT").is_some();
    let fit = Fit { under: Some(if woman { "char_woman" } else { "char_man" }), whole: true, skirt: false };
    let figure = Figure::all(id, h, fit);
    let (patches, full) = (figure.patches(), figure.mesh());
    let (c, _) = super::head(h);
    let heads: Vec<Vec3> = if woman { &CAST.women } else { &CAST.men }.iter().flat_map(|h| h.pos[..13380].iter().copied()).filter(|p| p.y > c.y - 0.2 && p.x.abs() < 0.12).collect();
    let (nose, chin) = face(&h.pos[..13380], h.eye(true).y - 0.03);
    let skin: Vec<Vec3> = patches.iter().filter(|p| p.at.y > c.y - 0.13 && of(p.colour) == Of::Skin).map(|p| p.at).collect();
    let (their_nose, their_chin) = face(&skin, nose.y);

    // The cloth, and what lies between hood and cape in the shirt's colour: that takes the cloth's picture
    let between = |y: f32| y > c.y - 0.17;
    let tris = full.idx.as_chunks::<3>().0;
    let plain = patches.iter().zip(tris).filter(|(p, _)| of(p.colour) == Of::Hood && p.at.z > c.z + 0.08 && (p.at.y - c.y).abs() < 0.04 && p.at.x.abs() < 0.04);
    let plain: Vec<Vec2> = plain.max_by(|a, b| a.0.area.total_cmp(&b.0.area)).expect("a hood behind the head").1.iter().map(|&i| full.uv[i as usize]).collect();
    // The head's part to our head, by nose and chin
    let headed = |y: f32| smooth(c.y - 0.2, c.y - 0.105, y);
    let size = ((nose.y - chin) / (their_nose.y - their_chin)).clamp(1.0, 1.25);
    let mut m = full.clone();
    for p in &mut m.pos {
        let to = nose + (*p - their_nose) * vec3(1.0 + (size - 1.0) * 0.7, size, 1.0 + (size - 1.0) * 0.5);
        *p = p.lerp(to, headed(p.y));
    }
    // Off the outermost of the heads, seen from the middle of the skull
    let from = c + vec3(0.0, 0.0, 0.015);
    let ways: Vec<(Vec3, Vec3)> = heads.iter().map(|q| (*q - from, (*q - from).normalize_or_zero())).collect();
    let head_at = |out: Vec3| ways.iter().filter(|w| w.1.dot(out) > 0.985).map(|w| w.0.dot(out)).fold(0.0, f32::max);
    let mut which: Vec<Of> = patches.iter().map(|p| of(p.colour)).collect();
    {
        use rayon::prelude::*;
        let inner: Vec<bool> = tris.par_iter().map(|t| {
            let [p, q, r] = t.map(|i| m.pos[i as usize]);
            let (d, n) = ((p + q + r) / 3.0 - from, (q - p).cross(r - p).normalize_or_zero());
            let out = d.normalize_or(Vec3::Y);
            // The head in the hood, and the hood's own inside behind the rim: it gets another one (`inside`)
            let deep = head_at(out) - d.length();
            d.y > -0.12 && ((deep > 0.055 && d.y > -0.07) || (deep > 0.02 && n.dot(out) < 0.3) || (n.dot(out) < -0.2 && d.z > -0.07))
        }).collect();
        which.iter_mut().zip(inner).filter(|w| w.1).for_each(|(w, _)| *w = Of::Skin);
    }
    // Only what one sees from outside: the underside of the cape and the walls of folds would come through it. The
    // valley of a fold that is left out is a hole, but there is a coif under the hood (`coif`)
    let key = |m: &MeshData, t: &[u32; 3]| t.map(|i| m.pos[i as usize].to_array().map(f32::to_bits));
    let seen = Figure::seen(id, h, fit);
    let seen: HashSet<_> = seen.mesh().idx.as_chunks::<3>().0.iter().map(|t| key(seen.mesh(), t)).collect();
    which.iter_mut().enumerate().for_each(|(k, w)| if !seen.contains(&key(full, &tris[k])) { *w = Of::Skin });
    // What of another colour lies inside the cloth, a stain or a shadow, is cloth
    let small = holes(full, &which);
    m.idx.clear();
    for (k, (p, t)) in patches.iter().zip(tris).enumerate() {
        if p.at.y < c.y - 0.34 {
            continue;
        }
        if which[k] == Of::Hood || (small[k] && of(p.colour) == Of::Hood) {
            m.idx.extend(t);
        } else if small[k] || (which[k] == Of::Shirt && between(p.at.y)) {
            for k in 0..3 {
                let i = t[k] as usize;
                let at = m.push(m.pos[i], m.nrm[i], plain[k]);
                m.skin.push(m.skin[i]);
                m.idx.push(at);
            }
        }
    }
    let mut m = largest(&crate::mb::used(&m));
    let all = m.idx.len() / 3;
    // The crown is what one sees against the sky: it keeps more than the fringe of the hem
    let thin = simplify_by(&m, OUTSIDE, &|p| if p.y > c.y - 0.05 { 2.0 } else { 0.8 });
    let mut m = { let full = std::mem::replace(&mut m, thin); figure.recoloured(&mut m, &full, &|c| of(c) != Of::Hood || c.element_sum() < 0.3); m };
    super::sandals::tidy(&mut m);
    // What was too small or too torn to be told cloth is a hole: closed, but for the opening for the face. First each
    // that is few steps around, for it may touch the hem at a corner and then counts as a part of that
    let mut small_ones = 0;
    loop {
        let (of, _) = places(&m);
        let corners = |t: &[u32; 3]| [(0, 1), (1, 2), (2, 0)].map(|(a, b)| (of[t[a] as usize], of[t[b] as usize], t[a]));
        let all: HashSet<(usize, usize)> = m.idx.as_chunks::<3>().0.iter().flat_map(corners).map(|e| (e.0, e.1)).collect();
        let rim: Vec<(usize, usize, u32)> = m.idx.as_chunks::<3>().0.iter().flat_map(corners).filter(|e| e.0 != e.1 && !all.contains(&(e.1, e.0))).collect();
        let mut from: HashMap<usize, Vec<(usize, u32)>> = HashMap::new();
        rim.iter().for_each(|e| from.entry(e.0).or_default().push((e.1, e.2)));
        // The shortest way along rims from the end of an edge back to its start
        let ring = rim.iter().find_map(|&(start, next, corner)| {
            let mut ways = vec![(next, vec![corner])];
            for _ in 0..7 {
                ways = ways.into_iter().flat_map(|(at, way)| from.get(&at).into_iter().flatten().map(move |&(to, corner)| (to, [&way[..], &[corner]].concat()))).collect();
                if let Some((_, way)) = ways.iter().find(|w| w.0 == start) {
                    let at: Vec<Vec3> = way.iter().map(|&i| m.pos[i as usize]).collect();
                    let around: f32 = (0..at.len()).map(|i| at[i].distance(at[(i + 1) % at.len()])).sum();
                    return (around < 0.15 && at.iter().all(|p| p.y < c.y - 0.13)).then(|| way.clone());
                }
            }
            None
        });
        let Some(ring) = ring.filter(|_| small_ones < 40) else { break };
        for k in 2..ring.len() {
            m.idx.extend([ring[0], ring[k], ring[k - 1]]);
        }
        small_ones += 1;
    }
    let mut holes = super::coat::closed(&mut m, &|p| p.z < c.z - 0.06 && p.y > c.y - 0.2, &|uv| (figure.colour(uv).element_sum() - 1.0).abs()).len();
    holes += small_ones;
    let nearest = |at: Vec3| patches.iter().min_by(|a, b| a.at.distance_squared(at).total_cmp(&b.at.distance_squared(at))).expect("a figure").colour;
    unstretched(&mut m, &|at| of(nearest(at)) == Of::Hood, &|uv| figure.colour(uv).element_sum(), c);
    // Cloth for what is added: a wide piece of it for the inside, and one that lies in the shade for what is under it
    let cloth = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| { let p = m.pos[i as usize]; p.z > c.z + 0.05 && (p.y - c.y).abs() < 0.07 }));
    let area = |t: &[u32; 3]| { let [a, b, c] = t.map(|i| m.uv[i as usize]); (b - a).perp_dot(c - a).abs() };
    let wide: Vec<Vec2> = cloth.max_by(|a, b| area(a).total_cmp(&area(b))).map_or(plain.clone(), |t| t.iter().map(|&i| m.uv[i as usize]).collect());
    let light = patches.iter().filter(|p| of(p.colour) == Of::Hood && p.at.z > c.z + 0.05 && (p.at.y - c.y).abs() < 0.07).map(|p| p.colour.element_sum()).fold(0.0, f32::max);
    let shade = patches.iter().zip(tris).filter(|(p, _)| of(p.colour) == Of::Hood && p.at.y > c.y - 0.25 && (0.45..0.65).contains(&(p.colour.element_sum() / light)));
    let shade: Vec<Vec2> = shade.max_by(|a, b| a.0.area.total_cmp(&b.0.area)).map_or(plain.clone(), |t| t.1.iter().map(|&i| full.uv[i as usize]).collect());

    // The opening: as wide as the whole face from the brows to below the chin
    let (top, bottom) = (h.eye(true).y + 0.042, chin - 0.02);
    let middle = vec2(0.0, (top + bottom) * 0.5);
    let size_of = vec2(0.071, (top - bottom) * 0.5);
    let turn = |d: Vec2| (d.y.atan2(d.x) / TAU).rem_euclid(1.0) * AROUND as f32;
    let opening = |m: &MeshData| -> Vec<(f32, f32, f32)> {
        let mut rim = vec![(f32::INFINITY, 0.0f32); AROUND];
        let mut front: Vec<(f32, f32, usize)> = Vec::new();
        // Of the edges, not the corners alone: they are long
        for t in m.idx.as_chunks::<3>().0 {
            for (a, b) in [(0, 1), (1, 2), (2, 0)] {
                for f in 0..8 {
                    let p = m.pos[t[a] as usize].lerp(m.pos[t[b] as usize], f as f32 / 8.0);
                    let d = p.truncate() - middle;
                    let at = &mut rim[turn(d) as usize % AROUND];
                    if p.z < c.z - 0.02 {
                        at.0 = at.0.min(d.length());
                        front.push((d.length(), p.z, turn(d) as usize % AROUND));
                    }
                }
            }
        }
        // Its front, and how far that is off the middle: some of the inside may be nearer to it
        front.iter().for_each(|f| if f.0 < rim[f.2].0 + 0.03 { rim[f.2].1 = rim[f.2].1.min(f.1) });
        let mut edge = vec![f32::INFINITY; AROUND];
        front.iter().for_each(|f| if f.1 < rim[f.2].1 + 0.02 { edge[f.2] = edge[f.2].min(f.0) });
        rim.iter().zip(edge).map(|(r, e)| (r.0, r.1, e)).collect()
    };
    let target = |k: f32| {
        let (s, c) = (k / AROUND as f32 * TAU).sin_cos();
        1.0 / vec2(c / size_of.x, s / size_of.y).length()
    };
    for round in 0..4 {
        let rim = opening(&m);
        // A rim that stands off further comes nearer, once
        let mut more: Vec<f32> = rim.iter().enumerate().map(|(k, r)| {
            let to = target(k as f32 + 0.5);
            if !r.0.is_finite() { 0.0 } else if r.0 < to { to - r.0 } else if round == 0 { (to * 1.1 - r.0).clamp(-0.03, 0.0) } else { 0.0 }
        }).collect();
        for _ in 0..2 {
            let wider: Vec<f32> = if round == 0 { more.clone() } else { (0..AROUND).map(|k| more[(k + AROUND - 1) % AROUND].max(more[k]).max(more[(k + 1) % AROUND])).collect() };
            more = (0..AROUND).map(|k| (wider[(k + AROUND - 1) % AROUND] + wider[k] * 2.0 + wider[(k + 1) % AROUND]) / 4.0).collect();
        }
        for p in m.pos.iter_mut().filter(|p| p.z < c.z + 0.04) {
            let d = p.truncate() - middle;
            let t = turn(d) + AROUND as f32 - 0.5;
            let (k, f) = (t as usize, t.fract());
            let by = more[k % AROUND] * (1.0 - f) + more[(k + 1) % AROUND] * f;
            // Below the chin the cloth goes down with the rim as far as the cape
            let share = smooth(c.z + 0.04, c.z - 0.03, p.z) * smooth(c.y - 0.24, c.y - 0.14, p.y) * smooth(target(t) + 0.14, target(t) + 0.02, d.length());
            *p += (d.normalize_or_zero() * by * share).extend(0.0);
        }
    }
    // Off the heads, the middles of the triangles, too: over the crown they are large
    let mut most = 0.0f32;
    for _ in 0..2 {
        use rayon::prelude::*;
        let need = |p: Vec3| {
            let d = p - from;
            let out = d.normalize_or(Vec3::Y);
            let by = head_at(out) + ROOM - d.length();
            // Far inside the outline of the head is what lies under the chin, before the throat
            if d.y < -0.12 || by > 0.05 { Vec3::ZERO } else { out * by.max(0.0) }
        };
        let mut all: Vec<Vec3> = m.pos.par_iter().map(|p| need(*p)).collect();
        most = most.max(all.iter().map(|n| n.length()).fold(0.0, f32::max));
        let mids: Vec<([u32; 3], Vec3)> = m.idx.as_chunks::<3>().0.par_iter().map(|t| {
            let [a, b, c] = t.map(|i| m.pos[i as usize] + all[i as usize]);
            let by = [(a + b + c) / 3.0, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5].map(need);
            (*t, by.into_iter().max_by(|a, b| a.length_squared().total_cmp(&b.length_squared())).expect("four"))
        }).collect();
        let first = all.clone();
        for (i, by) in mids.iter().flat_map(|(t, by)| t.map(|i| (i as usize, *by))) {
            if (first[i] + by).length_squared() > all[i].length_squared() {
                all[i] = first[i] + by;
            }
        }
        eased(&mut m, all);
    }
    // The cape on the shirt: nowhere nearer than `HIGH`, and what stands off further comes down to it
    let _on = Wearing(ON.replace(SHIRT));
    let under = suit(h);
    let laid: Vec<Vec3> = {
        use rayon::prelude::*;
        m.pos.par_iter().map(|p| {
            let free = 1.0 - smooth(c.y - 0.22, c.y - 0.15, p.y);
            if free <= 0.0 {
                return Vec3::ZERO;
            }
            let k = (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(*p).total_cmp(&under.pos[b].distance_squared(*p))).expect("clothes");
            let up = (*p - under.pos[k]).dot(under.nrm[k]);
            let high = HIGH[std::ptr::eq(h, CAST.woman()) as usize];
            let to = if up < high { high - (high - up) * 0.2 } else { high + (up - high) * 0.4 };
            under.nrm[k] * (to - up).clamp(-0.05, 0.05) * free
        }).collect()
    };
    eased(&mut m, laid);
    let since = std::time::Instant::now();
    let coats = coats(h);
    let built = since.elapsed();
    let deepest = over_coats(&mut m, &coats, under, c);
    if count {
        eprintln!("{id}: {:.1} s for the coats, {:.1} s to lie on them", built.as_secs_f32(), (since.elapsed() - built).as_secs_f32());
    }
    // What shows its back after that is turned, as at the coat and the vests
    let back: Vec<bool> = m.idx.as_chunks::<3>().0.iter().map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        (b - a).cross(c - a).dot(t.iter().map(|&i| m.nrm[i as usize]).sum::<Vec3>()) < 0.0
    }).collect();
    m.idx.as_chunks_mut::<3>().0.iter_mut().zip(back).filter(|t| t.1).for_each(|(t, _)| t.swap(1, 2));
    let turned = facing_alike(&mut m);
    let rim = opening(&m);
    // The hood's own inside behind the rim, where some of it is left
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| {
        let [a, b, c_] = t.map(|i| m.pos[i as usize]);
        let (at, n) = ((a + b + c_) / 3.0, (b - a).cross(c_ - a).normalize_or_zero());
        let d = at.truncate() - middle;
        !(at.y > c.y - 0.19 && n.truncate().dot(d.normalize_or_zero()) < 0.0 && at.z > rim[turn(d) as usize % AROUND].1 + 0.02 && at.z < c.z + 0.05 && d.length() < rim[turn(d) as usize % AROUND].2 + 0.02)
    }).flatten().copied().collect();
    m = crate::mb::used(&m);
    let outside = m.idx.len() / 3;
    inside(&mut m, &rim, middle, &heads, &wide, c, &target);
    coif(&mut m, &heads, under, &shade, c, top);
    let (mut around, left) = (yoke(&m, h, under, &shade), MADE_HOOD - m.idx.len() / 3);
    let left = left - around.idx.len() / 3;
    lined(&mut m, left, c.y - 0.2);
    as_the_coat(&mut m, &coats, c);
    bind(h, &mut m, c);
    // The yoke goes as the cape above it
    let cape: Vec<usize> = (0..m.pos.len()).filter(|&i| m.pos[i].y < c.y - 0.16).collect();
    around.skin = around.pos.iter().map(|p| m.skin[cape.iter().copied().min_by(|&a, &b| m.pos[a].distance_squared(*p).total_cmp(&m.pos[b].distance_squared(*p))).expect("a cape")]).collect();
    m.append(&around);
    if count {
        eprintln!("{id}: {} triangles, {outside} outside of {all}, {} vertices", m.idx.len() / 3, m.pos.len());
        eprintln!("{id}: nose {their_nose:.3?} chin {their_chin:.3} to {nose:.3?} {chin:.3}, size {size:.2}, off the heads by up to {:.0} mm", most * 1000.0);
        eprintln!("{id}: {} holes closed, {turned} triangles turned over, off {} coats by up to {:.0} mm", holes, coats.len(), deepest * 1000.0);
        eprintln!("{id}: opening {:?}",rim.iter().map(|r| (r.0 * 1000.0) as i32).collect::<Vec<_>>());
    }
    assert!(m.idx.len() / 3 <= MADE_HOOD, "{id}: {} triangles", m.idx.len() / 3);
    b.mat_id(coat_cloth(id, figure.mat, None)).add_raw(m);
}

/// Builds the coats that the hoods among the models `names` need, before these are built side by side: then none of them
/// finds the coats missing and builds them once more for itself.
pub fn prepare(names: &[&str]) {
    let hoods: Vec<&&str> = names.iter().filter(|n| n.contains("_hood")).collect();
    std::thread::scope(|scope| {
        // His is built for hers, too
        if !hoods.is_empty() && crate::made::has("wear_hood") {
            scope.spawn(|| coats(&CAST.survivor));
        }
        if hoods.iter().any(|n| n.ends_with("_w")) && crate::made::has("wear_hood_w") {
            scope.spawn(|| coats(CAST.woman()));
        }
    });
}

/// What coats of the made set he or she may wear under the hood: shoulders and collar of each.
fn coats(h: &Human) -> Arc<Vec<MeshData>> {
    static KNOWN: [Mutex<Option<Arc<Vec<MeshData>>>>; 2] = [const { Mutex::new(None) }; 2];
    // Never locked while they are built: that waits for other threads, and in the meantime builds other models here,
    // which may be a hood, too
    let known = || KNOWN[std::ptr::eq(h, CAST.woman()) as usize].lock().expect("nobody panicked");
    if let Some(coats) = known().clone() {
        return coats;
    }
    use rayon::prelude::*;
    let sex = if std::ptr::eq(h, CAST.woman()) { "_w" } else { "" };
    let low = super::joint(h, "head").y - 0.45;
    let names: Vec<&str> = super::coat::MADE.iter().chain(&["wear_coat"]).copied().filter(|name| crate::made::has(&format!("{name}{sex}"))).collect();
    let coats: Vec<MeshData> = names.par_iter().map(|name| {
        let _on = Wearing::new("wear_coat");
        let (id, mut b) = (format!("{name}{sex}"), B::new("wear_coat"));
        if *name == "wear_coat" { super::made_coat(&mut b, h, &id, None) } else { super::coat::made_own(&mut b, h, &id) }
        let mut m = MeshData::default();
        b.finish(&id).parts.iter().for_each(|p| m.append(&p.mesh));
        m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().any(|&i| m.pos[i as usize].y > low)).flatten().copied().collect();
        crate::mb::used(&m)
    }).collect();
    let coats = Arc::new(coats);
    *known() = Some(coats.clone());
    coats
}

/// How far along the line from there in that direction a triangle lies, given as a corner and two edges, or behind it.
fn meets([a, e, f, _]: &[Vec3; 4], from: Vec3, dir: Vec3) -> Option<f32> {
    let (s, across) = (from - *a, dir.cross(*f));
    let det = e.dot(across);
    let (u, r) = (s.dot(across) / det, s.cross(*e));
    let (v, far) = (dir.dot(r) / det, f.dot(r) / det);
    (det.abs() > 1e-12 && u >= 0.0 && v >= 0.0 && u + v <= 1.0).then_some(far)
}

/// Turns triangles over that lie the other way round than most beside them: of one side, each would be a hole.
fn facing_alike(m: &mut MeshData) -> usize {
    let (of, _) = places(m);
    let mut turned = 0;
    let corners = |t: &[u32; 3]| [(0, 1), (1, 2), (2, 0)].map(|(a, b)| (of[t[a] as usize], of[t[b] as usize]));
    let mut edges: HashMap<(usize, usize), i32> = HashMap::new();
    m.idx.as_chunks::<3>().0.iter().flat_map(corners).for_each(|e| *edges.entry(e).or_default() += 1);
    // One after the other: each turn makes more of them agree, so it ends
    loop {
        let before = turned;
        for t in m.idx.as_chunks_mut::<3>().0 {
            let all = corners(t);
            let (against, with) = all.iter().fold((0, 0), |n, e| (n.0 + edges[e] - 1, n.1 + edges.get(&(e.1, e.0)).copied().unwrap_or(0)));
            if against > with {
                t.swap(1, 2);
                all.iter().for_each(|e| { *edges.entry(*e).or_default() -= 1; });
                corners(t).iter().for_each(|e| *edges.entry(*e).or_default() += 1);
                turned += 1;
            }
        }
        if turned == before {
            return turned;
        }
    }
}

/// Lifts the cape off every one of the `coats`, straight up from the shirt `under` them, and not only its corners: its
/// triangles are larger than the folds of a coat. By how much at most.
fn over_coats(m: &mut MeshData, coats: &[MeshData], under: &Under, c: Vec3) -> f32 {
    use rayon::prelude::*;
    /// How far above the coat, and how far above the shirt a coat may be
    const GAP: f32 = 0.007;
    const HIGHEST: f32 = 0.12;
    let cloth: Vec<[Vec3; 4]> = coats.iter().flat_map(|m| m.idx.as_chunks::<3>().0.iter().map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        [a, b - a, c - a, (b - a).cross(c - a).normalize_or_zero()]
    })).collect();
    if cloth.is_empty() {
        return 0.0;
    }
    // One place of the shirt for each centimetre is enough, with the direction of what is around it
    let all: Vec<(Vec3, Vec3)> = under.pos.iter().copied().zip(under.nrm.iter().copied()).filter(|p| p.0.y > c.y - 0.5).collect();
    let mut cells = HashSet::new();
    let few: Vec<Vec3> = all.iter().map(|p| p.0).filter(|p| cells.insert((*p * 100.0).floor().as_ivec3().to_array())).collect();
    let shirt: Vec<(Vec3, Vec3)> = few.par_iter().map(|q| (*q, all.iter().filter(|s| s.0.distance_squared(*q) < 0.03 * 0.03).map(|s| s.1).sum::<Vec3>().normalize_or(Vec3::Y))).collect();
    // Around the neck a collar stands upright: there it is off its axis, and not off the shirt. Not in front: coats are
    // open there, and at the throat the hood's folds lie on each other and would be torn apart
    let collar = |p: Vec3| -> Vec3 {
        let free = smooth(c.y - 0.03, c.y - 0.07, p.y) * smooth(c.y - 0.24, c.y - 0.2, p.y) * smooth(c.z - 0.03, c.z + 0.03, p.z);
        let from = vec3(c.x, p.y, c.z);
        let (d, beside) = ((p - from).normalize_or_zero(), p.distance(from));
        if free <= 0.0 || beside < 0.03 {
            return Vec3::ZERO;
        }
        let top = cloth.iter().filter(|t| t[3].dot(d) > 0.5).filter_map(|t| meets(t, from, d)).filter(|far| (0.0..beside + 0.05).contains(far)).fold(0.0, f32::max);
        if top > 0.0 { d * (top + GAP - beside).max(0.0) * free } else { Vec3::ZERO }
    };
    let need = |p: Vec3| -> Vec3 {
        let free = 1.0 - smooth(c.y - 0.17, c.y - 0.11, p.y);
        if free <= 0.0 {
            return Vec3::ZERO;
        }
        let (q, n) = *shirt.iter().min_by(|a, b| a.0.distance_squared(p).total_cmp(&b.0.distance_squared(p))).expect("a shirt");
        // The outermost cloth on the line through this place that shows its face
        let from = p - n * (p - q).dot(n);
        let top = cloth.iter().filter(|t| t[3].dot(n) > 0.0).filter_map(|t| meets(t, from, n)).filter(|far| *far < HIGHEST).fold(f32::NEG_INFINITY, f32::max);
        n * (top + GAP - (p - q).dot(n)).max(0.0) * free
    };
    let mut deepest = 0.0f32;
    for _ in 0..3 {
        let tris = m.idx.as_chunks::<3>().0;
        let ups: Vec<([u32; 3], Vec3)> = tris.par_iter().map(|t| {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            let places = (0..=4).flat_map(|i| (0..=4 - i).map(move |j| (i as f32 / 4.0, j as f32 / 4.0)));
            (*t, places.map(|(u, v)| a + (b - a) * u + (c - a) * v).flat_map(|p| [need(p), collar(p)]).fold(Vec3::ZERO, |a, b| if b.length_squared() > a.length_squared() { b } else { a }))
        }).collect();
        let mut all = vec![Vec3::ZERO; m.pos.len()];
        for (i, by) in ups.iter().flat_map(|(t, by)| t.map(|i| (i as usize, *by))) {
            if by.length_squared() > all[i].length_squared() {
                all[i] = by;
            }
        }
        deepest = deepest.max(all.iter().map(|n| n.length()).fold(0.0, f32::max));
        together(m, all);
    }
    deepest
}

/// Moves every place by the most that any place close to it needs, evened: layers of a fold that lie on each other,
/// or a trim beside its cloth, stay as they lie. Each on its own, all of them would come to lie at one height.
fn together(m: &mut MeshData, need: Vec<Vec3>) {
    const NEAR: f32 = 0.035;
    let (of, around) = places(m);
    let mut at = vec![Vec3::ZERO; around.len()];
    let mut most = at.clone();
    for ((k, n), p) in of.iter().zip(need).zip(&m.pos) {
        at[*k] = *p;
        if n.length_squared() > most[*k].length_squared() {
            most[*k] = n;
        }
    }
    let near: Vec<Vec<usize>> = at.iter().map(|p| (0..at.len()).filter(|&k| at[k].distance_squared(*p) < NEAR * NEAR).collect()).collect();
    let longest = |a: Vec3, b: Vec3| if b.length_squared() > a.length_squared() { b } else { a };
    let mut by: Vec<Vec3> = near.iter().map(|n| n.iter().fold(Vec3::ZERO, |a, &k| longest(a, most[k]))).collect();
    for _ in 0..3 {
        by = near.iter().map(|n| n.iter().map(|&k| by[k]).sum::<Vec3>() / n.len() as f32).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| {
        let way = most[k].normalize_or_zero();
        *p += by[k] + way * (most[k].length() - by[k].dot(way)).max(0.0);
    });
}

/// The cape moves as the first of the `coats` does under it, the thickest: each place as the mean of what is around it
/// there. Where arm and trunk share the cloth in another way it would come through as soon as the arms hang down.
fn as_the_coat(m: &mut MeshData, coats: &[MeshData], c: Vec3) {
    let Some(coat) = coats.first() else { return };
    for (p, skin) in m.pos.iter().zip(&mut m.skin).filter(|v| v.0.y < c.y - 0.1) {
        let near = coat.pos.iter().map(|q| q.distance_squared(*p)).fold(f32::INFINITY, f32::min).sqrt() + 0.02;
        let mut all: HashMap<usize, f32> = HashMap::new();
        for (q, s) in coat.pos.iter().zip(&coat.skin) {
            let share = 1.0 - q.distance(*p) / near;
            if share > 0.0 {
                s.bones.iter().zip(s.weights).for_each(|(b, w)| *all.entry(usize::from(*b)).or_default() += f32::from(w) * share);
            }
        }
        let mut all: Vec<(usize, f32)> = all.into_iter().collect();
        all.sort_unstable_by_key(|b| b.0);
        *skin = skin_from(&all);
    }
}

/// Places by number, whatever seams the picture has, and which lie beside which.
fn places(m: &MeshData) -> (Vec<usize>, Vec<Vec<usize>>) {
    let mut known: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| {
        let next = known.len();
        *known.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    let mut around = vec![Vec::new(); known.len()];
    for t in m.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if a != b {
                around[a].push(b);
                around[b].push(a);
            }
        }
    }
    (of, around)
}

/// The largest piece of it.
fn largest(m: &MeshData) -> MeshData {
    let (of, around) = places(m);
    let mut part = vec![usize::MAX; around.len()];
    let mut sizes = Vec::new();
    for first in 0..around.len() {
        let mut next = vec![first];
        let mut size = 0;
        while let Some(k) = next.pop() {
            if part[k] == usize::MAX {
                part[k] = sizes.len();
                size += 1;
                next.extend(&around[k]);
            }
        }
        sizes.push(size);
    }
    let most = (0..sizes.len()).max_by_key(|&k| sizes[k]).expect("cloth");
    let idx = m.idx.as_chunks::<3>().0.iter().filter(|t| part[of[t[0] as usize]] == most).flatten().copied().collect();
    crate::mb::used(&MeshData { idx, ..m.clone() })
}

/// Moves every place by what it needs, and the cloth around it with it, less and less.
fn eased(m: &mut MeshData, need: Vec<Vec3>) {
    let (of, around) = places(m);
    let mut most = vec![Vec3::ZERO; around.len()];
    for (k, n) in of.iter().zip(need) {
        if n.length_squared() > most[*k].length_squared() {
            most[*k] = n;
        }
    }
    let mut by = most.clone();
    for _ in 0..6 {
        by = (0..by.len()).map(|k| {
            let mean = (by[k] + around[k].iter().map(|&n| by[n]).sum::<Vec3>()) / (around[k].len() + 1) as f32;
            let way = most[k].normalize_or_zero();
            mean + way * (most[k].length() - mean.dot(way)).max(0.0)
        }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p += by[k]);
}

/// Which triangles that are no cloth lie in holes of it: few, and with cloth all around them.
fn holes(m: &MeshData, which: &[Of]) -> Vec<bool> {
    let tris = m.idx.as_chunks::<3>().0;
    let (of, _) = places(m);
    let mut across: HashMap<(usize, usize), usize> = HashMap::new();
    for (i, t) in tris.iter().enumerate() {
        (0..3).for_each(|k| { across.insert((of[t[k] as usize], of[t[(k + 1) % 3] as usize]), i); });
    }
    let mut small = vec![false; tris.len()];
    let mut done = vec![false; tris.len()];
    for first in 0..tris.len() {
        let (mut next, mut all) = (vec![first], Vec::new());
        while let Some(i) = next.pop() {
            if done[i] || which[i] == Of::Hood {
                continue;
            }
            done[i] = true;
            all.push(i);
            let t = tris[i];
            next.extend((0..3).filter_map(|k| across.get(&(of[t[(k + 1) % 3] as usize], of[t[k] as usize]))));
        }
        if all.len() < 60 {
            all.iter().for_each(|&i| small[i] = true);
        }
    }
    small
}

/// The inside that one sees through the opening: from its rim back to the face all around, on the forehead below
/// the hair, before the ears, and under the chin at the throat, for the jaw needs the room. So nobody looks past
/// the face into the hood. `target` is the line around the face where it ends.
fn inside(m: &mut MeshData, rim: &[(f32, f32, f32)], middle: Vec2, heads: &[Vec3], plain: &[Vec2], c: Vec3, target: &dyn Fn(f32) -> f32) {
    const ROWS: u32 = 5;
    let first = m.pos.len() as u32;
    let even = |v: Vec<f32>| -> Vec<f32> { (0..AROUND).map(|k| (v[(k + AROUND - 1) % AROUND] + v[k] * 2.0 + v[(k + 1) % AROUND]) / 4.0).collect() };
    let r = even(rim.iter().map(|r| r.2 + 0.007).collect());
    let z = even(rim.iter().map(|r| r.1 + 0.012).collect());
    let way = |k: usize| Vec2::from_angle((k as f32 + 0.5) / AROUND as f32 * TAU);
    let face = |k: usize| {
        let at = middle + way(k) * target(k as f32 + 0.5);
        let near = heads.iter().filter(|q| q.z < c.z + 0.03 && q.truncate().distance(at) < 0.012).map(|q| q.z).fold(f32::INFINITY, f32::min);
        near.min(c.z - 0.01)
    };
    let end = even(even((0..AROUND).map(face).collect()));
    for k in 0..AROUND {
        for row in 0..ROWS {
            let f = (row as f32 / (ROWS - 2) as f32).min(1.0);
            // Back first and then in
            let (to, at) = (r[k] + (target(k as f32 + 0.5) - r[k]) * f * f, z[k] + (end[k] + 0.006 - z[k]) * (1.0 - (1.0 - f) * (1.0 - f)));
            // And on into the head and the neck: no gap beside the jaw
            let (to, at) = if row == ROWS - 1 { (to * 0.45, at + 0.03) } else { (to, at) };
            let uv = plain[0].lerp(plain[1], (k % 8) as f32 / 8.0).lerp(plain[2], f * 0.9);
            m.push((middle + way(k) * to).extend(at), (-way(k)).extend(-0.6).normalize(), uv);
            m.skin.push(m.skin[0]);
        }
    }
    for k in 0..AROUND as u32 {
        for row in 0..ROWS - 1 {
            let at = |k: u32, row: u32| first + (k % AROUND as u32) * ROWS + row;
            m.idx.extend([at(k, row), at(k, row + 1), at(k + 1, row), at(k + 1, row), at(k, row + 1), at(k + 1, row + 1)]);
        }
    }
}

/// A coif of plain cloth under the hood, between hair and hood and around the neck, open in front: where a fold of the
/// hood has no valley, or hood and cape part, one sees cloth and no hair, and never through to the other side.
fn coif(m: &mut MeshData, heads: &[Vec3], under: &Under, plain: &[Vec2], c: Vec3, top: f32) {
    const COLS: usize = 18;
    const ROWS: usize = 8;
    let first = m.pos.len() as u32;
    let shirt: Vec<Vec3> = under.pos.iter().copied().filter(|p| p.y > c.y - 0.2 && p.x.abs() < 0.12).collect();
    let crown = heads.iter().map(|p| p.y).fold(f32::NEG_INFINITY, f32::max) + 0.009;
    for row in 0..ROWS {
        let f = row as f32 / (ROWS - 1) as f32;
        let y = crown - 0.012 - (crown - 0.012 - c.y + 0.135) * f * (0.4 + 0.6 * f);
        // 0 looks to the back; above the opening it goes all around
        let far = if y > top + 0.02 { PI } else { 2.1 };
        for col in 0..=COLS {
            let a = far * (2.0 * col as f32 / COLS as f32 - 1.0);
            let d = vec2(a.sin(), a.cos());
            let near = |p: &&Vec3| (p.y - y).abs() < 0.012 && vec2(p.x, p.z - c.z).normalize_or_zero().dot(d) > 0.95;
            let r = heads.iter().chain(&shirt).filter(near).map(|p| vec2(p.x, p.z - c.z).dot(d)).fold(0.02, f32::max) + 0.007;
            // The slope of the shoulders is the cape's
            let r = if row == ROWS - 1 { 0.052 } else if y < c.y - 0.08 { r.min(0.072) } else { r };
            let uv = plain[0].lerp(plain[1], (col % 6) as f32 / 6.0).lerp(plain[2], f * 0.9);
            // And under the hood's own cloth
            let cloth = if y < c.y - 0.05 { hit(m, vec3(0.0, y, c.z), vec3(d.x, 0.0, d.y)).map_or(1.0, |q| vec2(q.x, q.z - c.z).length()) } else { 1.0 };
            // Close under it where that was widened for a collar: one looks in between hood and cape behind
            let r = if y < c.y - 0.05 && d.y > 0.0 && cloth < 0.16 { r.max(cloth - 0.016) } else { r };
            let r = r.min((cloth - 0.008).max(0.03));
            m.push(vec3(d.x * r, y, c.z + d.y * r), vec3(d.x, 0.6 - f, d.y).normalize(), uv);
            m.skin.push(m.skin[0]);
        }
    }
    let wide = COLS as u32 + 1;
    for row in 0..ROWS as u32 - 1 {
        for col in 0..COLS as u32 {
            let (a, b) = (first + row * wide + col, first + (row + 1) * wide + col);
            m.idx.extend([a, b, a + 1, a + 1, b, b + 1]);
        }
    }
}

/// What lies around the neck under the cape, close on the shirt: where hood and cape are two layers, one looks between
/// them when the head turns.
fn yoke(cape: &MeshData, h: &Human, under: &Under, plain: &[Vec2]) -> MeshData {
    let (mut m, neck) = (MeshData::default(), super::joint(h, "neck"));
    const COLS: usize = 18;
    for far in [0.055f32, 0.085, 0.12, 0.155] {
        for col in 0..COLS {
            let d = Vec2::from_angle(col as f32 / COLS as f32 * TAU);
            // Less in front and behind, where the body goes down steeply
            let at = vec2(neck.x, neck.z) + d * (0.055 + (far - 0.055) * (1.0 - 0.6 * d.y.abs().powi(3)));
            let near = under.pos.iter().filter(|p| vec2(p.x, p.z).distance(at) < 0.024 && p.y > neck.y - 0.2);
            let y = near.map(|p| p.y).fold(neck.y - 0.12, f32::max).min(neck.y + 0.01) + 0.013;
            let y = hit(cape, vec3(at.x, y - 0.08, at.y), Vec3::Y).map_or(y, |q| (q.y - 0.012).clamp(y - 0.006, y + 0.05));
            // Where the back is steep the cape is not above it but around it
            let room = hit(cape, vec3(neck.x, y, neck.z), vec3(d.x, 0.0, d.y)).map_or(1.0, |q| vec2(q.x - neck.x, q.z - neck.z).length() - 0.01);
            let at = vec2(neck.x, neck.z) + (at - vec2(neck.x, neck.z)).clamp_length_max(room.max(0.03));
            let uv = plain[0].lerp(plain[1], (col % 6) as f32 / 6.0).lerp(plain[2], far * 5.0);
            m.push(vec3(at.x, y, at.y), vec3(d.x * 0.5, 1.0, d.y * 0.5).normalize(), uv);
        }
    }
    for row in 0..3u32 {
        for col in 0..COLS as u32 {
            let at = |r: u32, k: u32| r * COLS as u32 + k % COLS as u32;
            let (a, b, c, d) = (at(row, col), at(row, col + 1), at(row + 1, col), at(row + 1, col + 1));
            m.idx.extend([a, b, c, b, d, c]);
        }
    }
    m
}

/// Thinned, a triangle may reach over places that lie far apart in the picture, and shows all that is between them. It
/// gets the piece of picture of one beside it that does not and is `cloth`. So does one that got a far too small piece
/// (`Figure::recoloured` gives it that of a triangle of the figure) and shows it drawn out to pale or dark streaks. Of
/// those beside it the one of middling light, not the nearest: that may be a trim. And so does what has a stain by the
/// `light` of the picture; `c` is the head's joint.
fn unstretched(m: &mut MeshData, cloth: &dyn Fn(Vec3) -> bool, light: &dyn Fn(Vec2) -> f32, c: Vec3) {
    let tris = m.idx.as_chunks::<3>().0.to_vec();
    let at = |m: &MeshData, t: &[u32; 3]| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
    let rate: Vec<f32> = tris.iter().map(|t| (0..3).map(|k| {
        let (a, b) = (t[k] as usize, t[(k + 1) % 3] as usize);
        m.uv[a].distance(m.uv[b]) / m.pos[a].distance(m.pos[b]).max(0.002)
    }).fold(0.0, f32::max)).collect();
    let mut sorted = rate.clone();
    sorted.sort_by(f32::total_cmp);
    let usual = sorted[sorted.len() / 2];
    let most = usual * 2.5;
    // By its area: drawn out one way only, one edge may be as it should
    let small: Vec<bool> = tris.iter().map(|t| {
        let ([a, b, c], [p, q, r]) = (t.map(|i| m.uv[i as usize]), t.map(|i| m.pos[i as usize]));
        ((b - a).perp_dot(c - a).abs() / (q - p).cross(r - p).length().max(1e-7)).sqrt() < usual * 0.35
    }).collect();
    // Painted on the cape: a dark blot looks like a hole, and what is under a trim is flat and pale. A trim is pale, too,
    // but knobbly, and most of it is along the hem
    let shown: Vec<Vec<f32>> = tris.iter().map(|t| {
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        (0..=8).flat_map(|i| (0..=8 - i).map(move |j| (i as f32 / 8.0, j as f32 / 8.0))).map(|(u, v)| light(a + (b - a) * u + (c - a) * v)).collect()
    }).collect();
    let mean = |of: &[f32]| of.iter().sum::<f32>() / of.len().max(1) as f32;
    let mut lights: Vec<f32> = shown.iter().map(|s| mean(s)).collect();
    lights.sort_by(f32::total_cmp);
    let own = lights[lights.len() / 2];
    let (of, _) = places(m);
    let edges = |t: &[u32; 3]| [(0, 1), (1, 2), (2, 0)].map(|(a, b)| (of[t[a] as usize], of[t[b] as usize]));
    let all: HashSet<(usize, usize)> = tris.iter().flat_map(edges).collect();
    let hem: Vec<Vec3> = tris.iter().flat_map(|t| edges(t).into_iter().zip(*t)).filter(|((a, b), _)| !all.contains(&(*b, *a))).map(|(_, i)| m.pos[i as usize]).filter(|p| p.y < c.y - 0.24).collect();
    let stained: Vec<bool> = tris.iter().zip(&shown).map(|(t, shown)| {
        let here = at(m, t);
        let pale: Vec<f32> = shown.iter().copied().filter(|l| *l > own * 1.35).collect();
        let usual = mean(&pale);
        // Its light part alone is evener than all of a trim's
        let even = if pale.len() * 10 > shown.len() * 9 { 0.055f32 } else { 0.04 };
        let flat = pale.iter().map(|l| (l - usual).powi(2)).sum::<f32>() < even.powi(2) * pale.len() as f32;
        let dark = shown.iter().filter(|l| **l < own * 0.4).count();
        here.y < c.y - 0.13 && ((dark * 5 > shown.len() && pale.is_empty()) || (pale.len() * 8 > shown.len() && flat)) && hem.iter().all(|p| p.distance(here) > 0.035)
    }).collect();
    // Trim is mended with trim, and cloth with cloth
    let trim = |k: usize| !stained[k] && mean(&shown[k]) > own * 1.25;
    let good: Vec<(Vec3, [Vec2; 3], f32, bool)> = (0..tris.len()).filter(|&k| rate[k] < most && !small[k] && !stained[k]).map(|k| (at(m, &tris[k]), tris[k].map(|i| m.uv[i as usize]), mean(&shown[k]), trim(k))).filter(|g| g.3 || cloth(g.0)).collect();
    let mut n = 0;
    for (k, t) in tris.iter().enumerate().filter(|(k, _)| rate[*k] >= most || small[*k] || stained[*k]) {
        let here = at(m, t);
        let mut near: Vec<&(Vec3, [Vec2; 3], f32, bool)> = good.iter().filter(|g| g.3 == trim(k)).collect();
        near.sort_by(|a, b| a.0.distance_squared(here).total_cmp(&b.0.distance_squared(here)));
        near.truncate(9);
        near.sort_by(|a, b| a.2.total_cmp(&b.2));
        let Some((_, uv, ..)) = near.get(near.len() / 2) else { continue };
        for j in 0..3 {
            let i = t[j] as usize;
            let (p, normal, skin) = (m.pos[i], m.nrm[i], m.skin[i]);
            m.skin.push(skin);
            m.idx[k * 3 + j] = m.push(p, normal, uv[j]);
        }
        n += 1;
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{n} stretched triangles of {}", tris.len());
    }
}

/// The hood in fur: the shape with the tool's own fur, wrapped around the head with its seam behind.
pub fn fur(parts: &mut [crate::mb::Part], h: &Human) {
    let (c, mat) = (super::joint(h, "head"), super::Mat::by_name("fur_dark"));
    let tile = super::Mat::get(mat).tile;
    // Whole pictures around it
    let around = (0.13 * TAU / tile).round().max(1.0) / TAU;
    for p in parts {
        p.mat = mat;
        let m = &mut p.mesh;
        let angle: Vec<f32> = m.pos.iter().map(|q| q.x.atan2(c.z - q.z)).collect();
        m.uv = m.pos.iter().zip(&angle).map(|(q, a)| vec2(a * around, -q.y / tile)).collect();
        let mut over: HashMap<u32, u32> = HashMap::new();
        for t in 0..m.idx.len() / 3 {
            let of = [0, 1, 2].map(|k| angle[m.idx[t * 3 + k] as usize]);
            if of.into_iter().fold(f32::MIN, f32::max) - of.into_iter().fold(f32::MAX, f32::min) < PI {
                continue;
            }
            for k in (0..3).filter(|&k| of[k] < 0.0) {
                let i = m.idx[t * 3 + k];
                m.idx[t * 3 + k] = *over.entry(i).or_insert_with(|| {
                    let j = i as usize;
                    let (at, n, uv, skin) = (m.pos[j], m.nrm[j], m.uv[j], m.skin[j]);
                    m.skin.push(skin);
                    m.push(at, n, uv + vec2(TAU * around, 0.0))
                });
            }
        }
    }
}

/// The underside of the cape along its hem: the cloth's own triangles turned over, the lowest first, `most` of them.
fn lined(m: &mut MeshData, most: usize, below: f32) {
    let low = |t: &[u32; 3]| t.iter().map(|&i| m.pos[i as usize].y).fold(f32::NEG_INFINITY, f32::max);
    let mut tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.iter().filter(|t| low(t) < below).copied().collect();
    tris.sort_by(|a, b| low(a).total_cmp(&low(b)));
    tris.truncate(most);
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for t in tris {
        let [a, b, c] = t.map(|i| *inner.entry(i).or_insert_with(|| {
            let k = i as usize;
            let (p, n, uv, skin) = (m.pos[k], m.nrm[k], m.uv[k], m.skin[k]);
            m.skin.push(skin);
            m.push(p - n * 0.004, -n, uv)
        }));
        m.idx.extend([a, c, b]);
    }
}

/// The head's part on the head, the cape on what is under it, and between them the neck takes a share.
fn bind(h: &Human, m: &mut MeshData, c: Vec3) {
    let find = |b: &str| h.skeleton.find(b);
    let (neck, head, chest) = (find("neck"), find("head"), find("chest"));
    let trunk: Vec<bool> = h.skeleton.bones.iter().map(|b| ["chest", "spine_b", "shoulder_l", "shoulder_r", "upper_arm_l", "upper_arm_r"].contains(&b.name.as_str())).collect();
    for (p, skin) in m.pos.iter().zip(&mut m.skin) {
        // Behind, the way from cape to head is longer: when he looks down the hood goes away from the cape there
        let t = ((p.y - (c.y - 0.21)) / (0.11 + 0.08 * smooth(c.z + 0.02, c.z + 0.12, p.z))).clamp(0.0, 1.0);
        let (up, low) = (smooth(0.35, 1.0, t), 1.0 - smooth(0.0, 0.65, t));
        let mut w = vec![(head, up), (neck, 1.0 - up - low)];
        let own: Vec<(usize, f32)> = skin.bones.iter().zip(skin.weights).filter(|b| trunk[usize::from(*b.0)]).map(|(b, w)| (usize::from(*b), f32::from(w))).collect();
        let total: f32 = own.iter().map(|o| o.1).sum();
        if total > 0.0 { w.extend(own.iter().map(|o| (o.0, o.1 / total * low))) } else { w.push((chest, low)) }
        *skin = skin_from(&w);
    }
}
