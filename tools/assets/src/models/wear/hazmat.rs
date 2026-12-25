//! The hazmat suit and the rubber boots off made figures (assets/MADE.md): one figure for him and one for her
//! wears both. The suit comes in place of shirt, trousers and boots of the made body, and is all that the figure
//! wears from its collar to its soles, with gloves on our own hands; the boots alone are a piece of their own.

use std::collections::{HashMap, HashSet};

use glam::{Vec2, Vec3};

use super::boots::{Leg, MADE_BOOTS};
use super::{BOOTS, CAST, ON, TROUSERS, Wearing, joint, keep_in, lifted, lighter, made_under};
use crate::body::{Figure, Fit, Islands, Patch, Seam};
use crate::human::{Human, hand_bones};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};

/// The suit, by the name of its model; her figure has `_w` after it.
pub const SUIT: &str = "wear_hazmat";
/// Its look, which is the same figure in other cloth.
pub const COOLING_SUIT: &str = "wear_hazmat-cooling";
/// How many triangles the suit may have, its gloves counted.
pub const MADE_SUIT: usize = 8600;
/// And its gloves of these.
const GLOVES: usize = 2000;
/// How thick the gloves are.
const GLOVE: f32 = 0.005;
/// The side of the square of plain cloth, belt or rubber that a stained triangle shows instead.
const TILE: f32 = 0.03;
/// How the cloth is dyed, his and hers: how much lighter what is colourful gets, and a tint for all. His yellow
/// came out olive, hers a pale ochre. Belt, patches and boots are grey and get the tint alone.
const DYED: [(f32, [f32; 3]); 2] = [(2.0, [1.28, 1.0, 0.45]), (1.6, [0.95, 0.87, 0.35])];
/// The cooling suit is the same in pale cotton: the picture in grey times this.
const COOLING: [[f32; 3]; 2] = [[2.7, 2.85, 3.0], [1.9, 2.0, 2.1]];

fn under(h: &Human) -> &'static str {
    if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" }
}

/// The figure's cloth: yellow, however dark a fold is. Its belt, its patches, its boots and its skin are not.
fn yellow(c: Vec3) -> bool {
    c.x > 0.18 && c.y - c.z > 0.25 * c.x
}

/// Places all over a triangle, as shares of two of its edges.
fn all_over() -> impl Iterator<Item = (f32, f32)> {
    (0..=6).flat_map(|i| (0..=6 - i).map(move |j| (i as f32 / 6.0, j as f32 / 6.0)))
}

/// The share of a triangle where `is` holds for its colour.
fn share(figure: &Figure, m: &MeshData, t: &[u32; 3], is: &dyn Fn(Vec3) -> bool) -> f32 {
    let [a, b, c] = t.map(|i| m.uv[i as usize]);
    all_over().filter(|&(u, v)| is(figure.colour(a + (b - a) * u + (c - a) * v))).count() as f32 / all_over().count() as f32
}

/// The suit off the made figure `id`, dyed, or in the cloth of the cooling suit.
pub fn made_suit(b: &mut B, h: &Human, id: &str, cooling: bool) {
    // All of its skin: nothing is worn under it, and a fold's valley left out is a hole
    let figure = Figure::all(id, h, Fit { under: Some(under(h)), whole: false, skirt: false });
    let skin = figure.skin();
    let tris: Vec<[u32; 3]> = skin.idx.as_chunks::<3>().0.to_vec();
    let patches = figure.patches();
    let odd: Vec<f32> = tris.iter().map(|t| 1.0 - share(&figure, skin, t, &yellow)).collect();
    let (knee, waist) = (joint(h, "lower_leg_r").y, joint(h, "spine").y);
    // Rings of 1 cm: how much of them is not cloth
    let ring = |y: f32, low: bool| {
        let here = patches.iter().zip(&odd).filter(|(p, _)| p.region != 0 && (p.region >= 3) == low && (p.at.y - y).abs() < 0.006);
        let (not, all) = here.fold((0.0, 1e-9), |(n, a), (p, odd)| (n + odd * p.area, a + p.area));
        not / all
    };
    // The boots, up to where the legs of the suit come out of them, and the belt
    let mut boots = joint(h, "foot_r").y + 0.05;
    while boots < knee && ring(boots, true) > 0.5 {
        boots += 0.005;
    }
    let belt: Vec<f32> = (0..50).map(|i| waist - 0.1 + i as f32 * 0.005).filter(|y| ring(*y, false) > 0.45).collect();
    let (low, high) = (belt.iter().copied().fold(f32::MAX, f32::min), belt.iter().copied().fold(0.0, f32::max));
    assert!(boots < knee && high > low && high - low < 0.12, "{id}: boots up to {boots} m, knee at {knee}, a belt from {low} to {high}");
    // What is not cloth and is of one piece: a patch is large, a mark small. Skin is neither
    let beside = crate::body::neighbours(skin);
    let seams = [(Seam::neck(h), 0.12), (Seam::wrist(h, true), 0.12), (Seam::wrist(h, false), 0.12)];
    let at_seam = |p: Vec3| seams.iter().any(|(s, wide)| s.beyond(p) > -0.09 && (p - s.at).reject_from(s.dir).length() < *wide);
    let zone = |p: &Patch| {
        if p.region >= 3 && p.at.y < boots + 0.03 {
            Zone::Boots
        } else if p.region != 0 && p.at.y > low - 0.02 && p.at.y < high + 0.02 {
            Zone::Belt
        } else {
            Zone::Cloth
        }
    };
    let mut good = vec![true; tris.len()];
    let mut seen = vec![false; tris.len()];
    let mut marks: Vec<(f32, Vec3)> = Vec::new();
    let loose = |i: usize| odd[i] > 0.04 && zone(&patches[i]) == Zone::Cloth;
    for first in (0..tris.len()).filter(|&i| loose(i)) {
        if seen[first] {
            continue;
        }
        seen[first] = true;
        let (mut part, mut next) = (vec![first], 0);
        while next < part.len() {
            for &j in &beside[part[next]] {
                if loose(j) && !seen[j] {
                    seen[j] = true;
                    part.push(j);
                }
            }
            next += 1;
        }
        let area: f32 = part.iter().map(|&i| patches[i].area * odd[i]).sum();
        let middle = part.iter().map(|&i| patches[i].at * patches[i].area * odd[i]).sum::<Vec3>() / area.max(1e-9);
        let patch = area > PATCH && !at_seam(middle);
        marks.push((area, middle));
        if !patch {
            part.iter().for_each(|&i| good[i] = false);
        }
    }
    let grey = {
        let mut all: Vec<Vec3> = patches.iter().zip(&odd).filter(|(p, odd)| **odd > 0.9 && p.region == 1 && p.at.y > low && p.at.y < high).map(|(p, _)| p.colour).collect();
        all.sort_by(|a, b| a.element_sum().total_cmp(&b.element_sum()));
        all[all.len() / 2]
    };
    let strap = |c: Vec3| c.distance(grey) < 0.16;
    let black = |c: Vec3| c.max_element() < 0.3 && !yellow(c);
    // What each part of the suit may show of the picture. `islands` asks by patch: its place names the triangle
    let may = |is: &dyn Fn(usize) -> bool| -> Islands {
        let bits = |p: Vec3| p.to_array().map(f32::to_bits);
        let ours: HashSet<[u32; 3]> = (0..tris.len()).filter(|&i| is(i)).map(|i| bits(patches[i].at)).collect();
        crate::body::islands(&figure, &|p| ours.contains(&bits(p.at)))
    };
    let whole = |i: usize, is: &dyn Fn(Vec3) -> bool| share(&figure, skin, &tris[i], is) > 0.98;
    let within = |i: usize, of: Zone| zone(&patches[i]) == of;
    let cloth = may(&|i| within(i, Zone::Cloth) && good[i]);
    let plain_cloth = may(&|i| odd[i] < 0.01);
    let plain_band = may(&|i| within(i, Zone::Belt) && whole(i, &strap));
    let plain_rubber = may(&|i| within(i, Zone::Boots) && whole(i, &black));
    // Each in the colour that most of it has
    let usual = |is: &dyn Fn(&Patch) -> bool| {
        Vec3::from_array(std::array::from_fn(|k| {
            let mut all: Vec<f32> = patches.iter().filter(|p| is(p)).map(|p| p.colour[k]).collect();
            all.sort_by(f32::total_cmp);
            all[all.len() / 2]
        }))
    };
    let usual_cloth = usual(&|p| p.region == 2 && yellow(p.colour));
    let spots = [
        spot(&figure, &plain_cloth, TILE, usual_cloth),
        spot(&figure, &plain_band, TILE * 0.6, grey),
        spot(&figure, &plain_rubber, TILE, usual(&|p| p.region >= 3 && black(p.colour))),
    ];

    let mut m = figure.whole(MADE_SUIT - GLOVES, GLOVE, &|c| !yellow(c));
    let turned = crate::body::one_side(&mut m);
    // What shows something that is no cloth and no patch, on the belt no belt, on the boots no rubber, gets the
    // plain square of what it is. Cloth of another island is cloth, too
    let wrong: Vec<Option<usize>> = m.idx.as_chunks::<3>().0.iter().map(|t| {
        let p = figure.patch(&m, t);
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let bad = |good: &dyn Fn(Vec2, Vec3) -> bool| all_over().map(|(u, v)| a + (b - a) * u + (c - a) * v).filter(|uv| !good(*uv, figure.colour(*uv))).count() as f32 / all_over().count() as f32;
        match zone(&p) {
            // Her figure has a smear below the belt at the back, brown enough to pass for a fold of the cloth
            Zone::Cloth if p.region != 0 && p.at.z < 0.0 && p.at.y < low && p.at.y > low - 0.08 => (bad(&|_, c| yellow(c) && c.x > 0.72 * usual_cloth.x) > 0.03).then_some(0),
            Zone::Cloth => (bad(&|uv, c| yellow(c) || cloth.has(uv)) > 0.03).then_some(0),
            Zone::Belt => (bad(&|_, c| yellow(c) || strap(c)) > 0.03).then_some(usize::from(bad(&|_, c| yellow(c)) > 0.5)),
            Zone::Boots if p.at.y < boots - 0.015 => (bad(&|_, c| black(c)) > 0.03).then_some(2),
            Zone::Boots => (bad(&|_, c| yellow(c) || black(c)) > 0.03).then_some(if bad(&|_, c| yellow(c)) > 0.5 { 2 } else { 0 }),
        }
    }).collect();
    let count = [0, 1, 2].map(|k| wrong.iter().filter(|w| **w == Some(k)).count());
    painted(&mut m, &wrong, &spots);
    {
        // Our own shins are 6 mm inside the made trousers and boots, which the game does not draw under it. Not
        // higher: the lining of collar and cuffs lies deeper than the shirt, and has to
        let _all = Wearing(ON.replace(TROUSERS | BOOTS));
        let mut up = m.clone();
        lifted(h, &mut up, 0.002, 0.03);
        m.pos.iter_mut().zip(up.pos).filter(|p| p.1.y < knee + 0.08).for_each(|(p, up)| *p = up);
    }
    let own = m.idx.len() / 3;
    joined(&mut m, gloves(h, &spots[2]));
    if std::env::var_os("ASSETS_COUNT").is_some() {
        marks.retain(|k| k.0 > 1e-4);
        marks.sort_by(|a, b| b.0.total_cmp(&a.0));
        eprintln!("{id}: {} triangles, {} of them gloves, {} points, {turned} turned, {} rim edges in the suit", m.idx.len() / 3, m.idx.len() / 3 - own, m.pos.len(), crate::body::rims(&MeshData { idx: m.idx[..own * 3].to_vec(), ..m.clone() }).len());
        eprintln!("{id}: boots up to {boots:.3}, belt {low:.3} to {high:.3}, its grey {grey:.2}; made plain: {} of cloth, {} of belt, {} of boots", count[0], count[1], count[2]);
        marks.iter().take(14).for_each(|(area, at)| eprintln!("{id}: not cloth: {:.0} cm2 at {at:.2}", area * 1e4));
    }
    b.mat_id(rubberised(id, figure.mat, cooling)).add_raw(m);
}

/// From how much on what is not cloth is a patch sewn on, in square metres.
const PATCH: f32 = 0.0032;

#[derive(Clone, Copy, PartialEq)]
enum Zone {
    Cloth,
    Belt,
    Boots,
}

/// A square of the figure's picture `tile` wide in which all is what `may` says, the most even one of about the
/// colour `like`: its middle, and where a metre across the figure and a metre down it lead from there.
fn spot(figure: &Figure, may: &Islands, tile: f32, like: Vec3) -> [Vec2; 3] {
    const N: usize = 11;
    let m = figure.skin();
    let mut best: Option<(f32, [Vec2; 3])> = None;
    for t in m.idx.as_chunks::<3>().0 {
        let ([p, q, r], [a, b, c]) = (t.map(|i| m.pos[i as usize]), t.map(|i| m.uv[i as usize]));
        let mid = (a + b + c) / 3.0;
        let (e1, e2, n) = (q - p, r - p, (q - p).cross(r - p).normalize_or_zero());
        let (d11, d12, d22) = (e1.dot(e1), e1.dot(e2), e2.dot(e2));
        let det = d11 * d22 - d12 * d12;
        if !may.has(mid) || n.y.abs() > 0.8 || n == Vec3::ZERO || det < 1e-12 {
            continue;
        }
        let way = |d: Vec3| {
            let (x, y) = (d.dot(e1), d.dot(e2));
            (b - a) * ((x * d22 - y * d12) / det) + (c - a) * ((y * d11 - x * d12) / det)
        };
        let across = n.cross(Vec3::Y).normalize();
        let s = [mid, way(across), way(n.cross(across))];
        let at = |k: usize| s[0] + (s[1] * ((k % N) as f32 / (N - 1) as f32 - 0.5) + s[2] * ((k / N) as f32 / (N - 1) as f32 - 0.5)) * tile;
        let places: Vec<Vec2> = (0..N * N).map(at).collect();
        if !places.iter().all(|uv| may.has(*uv)) {
            continue;
        }
        let seen: Vec<Vec3> = places.iter().map(|uv| figure.colour(*uv)).collect();
        let mean = seen.iter().sum::<Vec3>() / seen.len() as f32;
        let spread = seen.iter().map(|c| c.distance(mean)).fold(0.0, f32::max) + 2.0 * mean.distance(like);
        if best.is_none_or(|b| spread < b.0) {
            best = Some((spread, s));
        }
    }
    best.expect("a plain place on the figure").1
}

/// Gives the triangles that `which` names the plain square of that number in `spots`, each its middle.
fn painted(m: &mut MeshData, which: &[Option<usize>], spots: &[[Vec2; 3]; 3]) {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    for (k, (t, which)) in tris.iter().zip(which).enumerate() {
        let Some(which) = which else { continue };
        let uv = laid(t.map(|i| m.pos[i as usize]), &spots[*which], if *which == 1 { TILE * 0.6 } else { TILE });
        for c in 0..3 {
            let i = t[c] as usize;
            m.idx[3 * k + c] = m.push(m.pos[i], m.nrm[i], uv[c]);
            m.skin.push(m.skin[i]);
        }
    }
    *m = crate::mb::used(m);
}

/// Where in the picture a triangle lies that shows a plain square: as large as it is, or as the square allows.
fn laid(p: [Vec3; 3], spot: &[Vec2; 3], tile: f32) -> [Vec2; 3] {
    let mid = (p[0] + p[1] + p[2]) / 3.0;
    let n = (p[1] - p[0]).cross(p[2] - p[0]).normalize_or(Vec3::Z);
    let across = n.cross(Vec3::Y).normalize_or(Vec3::X);
    let down = n.cross(across);
    let flat = p.map(|p| Vec2::new((p - mid).dot(across), (p - mid).dot(down)));
    let far = flat.iter().map(|f| f.abs().max_element()).fold(1e-6, f32::max);
    let by = (tile * 0.5 / far).min(1.0);
    flat.map(|f| spot[0] + (spot[1] * f.x + spot[2] * f.y) * by)
}

/// Gloves on our own hands, in the rubber of the figure's boots: from inside the cuffs on.
fn gloves(h: &Human, rubber: &[Vec2; 3]) -> MeshData {
    let hands = hand_bones();
    let bones: Vec<&str> = hands.iter().map(String::as_str).chain(["lower_arm_l", "lower_arm_r", "twist_l", "twist_r"]).collect();
    let (wrist, reach) = (Seam::wrist(h, false), 0.025);
    let keep = keep_in(h, &bones, |p| wrist.beyond(p.with_x(p.x.abs())) > -reach);
    let shell = lighter(&h.shell("body", &keep, &|_| GLOVE, 1), GLOVES);
    // One point per place: rubber is so even that its square, there and back over the glove, needs no seams
    let there = |v: f32| ((v / TILE).rem_euclid(2.0) - 1.0).abs() * TILE - TILE * 0.5;
    let mut m = MeshData::default();
    let mut known: HashMap<([u32; 3], [i32; 3]), u32> = HashMap::new();
    for &i in &shell.idx {
        let (p, n) = (shell.pos[i as usize], shell.nrm[i as usize]);
        let at = *known.entry((p.to_array().map(f32::to_bits), (n * 50.0).round().as_ivec3().to_array())).or_insert_with(|| {
            m.skin.push(shell.skin[i as usize]);
            m.push(p, n, rubber[0] + rubber[1] * there(p.x) + rubber[2] * there(p.z + p.y))
        });
        m.idx.push(at);
    }
    m
}

fn joined(m: &mut MeshData, other: MeshData) {
    let first = m.pos.len() as u32;
    m.pos.extend(other.pos);
    m.nrm.extend(other.nrm);
    m.uv.extend(other.uv);
    m.skin.extend(other.skin);
    m.idx.extend(other.idx.iter().map(|i| i + first));
}

/// The material of the suit `id`, from the material `of` its file: named like a scan as the made coat's is, and
/// dyed.
fn rubberised(id: &str, of: MatId, cooling: bool) -> MatId {
    let hers = usize::from(id.ends_with("_w"));
    let made = Mat::get(of);
    let plain = made.base.as_ref().map(|key| key.split('#').next().unwrap_or(key).to_string());
    let (name, op, tint) = if cooling { (format!("scan_{id}-cooling"), "#d100".to_string(), COOLING[hers]) } else { (format!("scan_{id}"), format!("#i{}", DYED[hers].0), DYED[hers].1) };
    Mat::register(Mat { name, base: plain.map(|key| key + &op), tint, ..made.clone() })
}

/// The rubber boots, by the name of their model.
pub const RUBBER_BOOTS: &str = "wear_boots_sealed";
/// Where their shafts end, as a share of the height of the knee: his figure's do so, hers are pulled up to it.
const RIM: f32 = 0.66;
/// The rubber of his figure is lighter than hers: their pictures times this.
const RUBBER: [f32; 2] = [1.3, 2.6];

/// The rubber boots off the made figure `id`, as the other pairs are made (`boots::made_boots`): cut where the
/// yellow legs of the suit come out of them, pulled up to `RIM` and widened for trousers.
pub fn made_boots(b: &mut B, h: &Human, id: &str) {
    let woman = std::ptr::eq(h, CAST.woman());
    let figure = Figure::seen(id, h, Fit { under: Some(under(h)), whole: false, skirt: false });
    let (leg, patches) = (Leg::new(h), figure.patches());
    let (knee, ankle) = (joint(h, "lower_leg_r").y, joint(h, "foot_r").y);
    // The legs of the suit hang over the shafts a little: a shaft ends where the first of twelve sides is yellow
    let top = [false, true].map(|right| {
        let side = |p: &Patch| (leg.turn(p.at) * 12.0) as usize;
        let yellows = patches.iter().filter(|p| p.region >= 2 && (p.at.x > 0.0) == right && p.at.y > ankle + 0.08 && p.at.y < knee && p.area > 1e-6 && yellow(p.colour));
        let mut low = [f32::MAX; 12];
        yellows.for_each(|p| low[side(p).min(11)] = low[side(p).min(11)].min(p.at.y));
        low.sort_by(f32::total_cmp);
        low[2] - 0.008
    });
    assert!(top.iter().all(|t| *t > ankle + 0.1 && *t < knee), "{id}: shafts that end at {top:?}");
    let keep = |_: &MeshData, p: &Patch| !yellow(p.colour);
    let mut m = figure.below(top, MADE_BOOTS * 4 / 5, &keep, &|c| yellow(c) || c.x > 0.35);
    let shafts = m.pos.clone();
    let _on = Wearing(ON.replace(TROUSERS | BOOTS));
    let mut high = top;
    if let Some(body) = made_under(h) {
        let ends = leg.trousers_end(woman);
        high = ends.map(|end| (RIM * knee).max(end + 0.012));
        const FROM: f32 = 0.1;
        m.pos.iter_mut().filter(|p| p.y > FROM).for_each(|p| {
            let s = usize::from(p.x > 0.0);
            p.y = FROM + (p.y - FROM) * (high[s] - FROM) / (top[s] - FROM);
        });
        leg.widened(&mut m, body);
        // Over the folds of the made trousers place by place, as the other pairs go
        ON.set(TROUSERS);
        // and over the shafts of the suit, which are the figure's as they were
        let mut cloth: Vec<Vec3> = made_under(h).map(|u| u.pos.iter().filter(|p| p.y < 0.45).copied().collect()).unwrap_or_default();
        cloth.extend(shafts);
        for p in m.pos.iter_mut().filter(|p| p.y > 0.13) {
            let (out, far) = (leg.out(*p), leg.from_middle(*p).length());
            let beside = |q: &&Vec3| (q.x > 0.0) == (p.x > 0.0) && (q.y - p.y).abs() < 0.03 && leg.out(**q).dot(out) > 0.93;
            let reach = cloth.iter().filter(beside).map(|q| leg.from_middle(*q).length()).fold(0.0, f32::max);
            *p += out * (reach + 0.008 - far).clamp(0.0, 0.04) * ((p.y - 0.13) / 0.05).min(1.0);
        }
    }
    let turned = crate::body::one_side(&mut m);
    let outside = m.idx.len() / 3;
    leg.finished(&mut m, high);
    assert!(m.idx.len() / 3 <= MADE_BOOTS, "{id}: {} triangles", m.idx.len() / 3);
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles, {} of them rims and lining, {turned} turned, {} points; shafts end at {top:.3?} m on the figure, at {high:.3?} worn", m.idx.len() / 3, m.idx.len() / 3 - outside, m.pos.len());
    }
    let tint = [RUBBER[usize::from(woman)]; 3];
    b.mat_id(Mat::register(Mat { name: format!("scan_{id}"), tint, ..Mat::get(figure.mat).clone() })).add_raw(m);
}
