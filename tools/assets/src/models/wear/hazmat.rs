//! The hazmat suit and the rubber boots off made figures (assets/MADE.md): one figure for him and one for her
//! wears both. The suit comes in place of shirt, trousers and boots of the made body, and is all that the figure
//! wears from its collar to its soles, with gloves on our own hands; the boots alone are a piece of their own.

use std::collections::{HashMap, HashSet};

use std::f32::consts::TAU;

use cooker::scene::Skin;
use glam::{Vec2, Vec3, vec3};

use super::boots::{Leg, MADE_BOOTS};
use super::{BOOTS, CAST, ON, TROUSERS, Wearing, joint, keep_in, lifted, lighter, made_under};
use crate::body::{Figure, Fit, Islands, Patch, Seam, Sheets, hung as mixed, outermost as outside};
use crate::human::{Human, hand_bones};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData, t};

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

pub(super) fn under(h: &Human) -> &'static str {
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
pub fn made_suit(b: &mut B, h: &Human, id: &str, cooling: bool) -> Vec<Band> {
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
    let (drawn, speck) = Sheets::new(&figure).one_each(&mut m);
    // Her figure has a smear across the seat, brown enough to pass for a fold of the cloth, but less yellow
    let pure = |c: Vec3| (c.y - c.z) / c.x.max(0.01);
    let seat = |p: &Patch| id.ends_with("_w") && p.region != 0 && p.at.z > SEAT.1 && p.at.y < low && p.at.y > low - SEAT.0;
    let filled = without_crease(h, &mut m, low);
    // What shows something that is no cloth and no patch, on the belt no belt, on the boots no rubber, gets the
    // plain square of what it is. Cloth of another island is cloth, too
    let wrong: Vec<Option<usize>> = m.idx.as_chunks::<3>().0.iter().zip(speck.iter().zip(&filled)).map(|(t, (speck, filled))| {
        // What was a crease is dark in the picture
        if *filled {
            return Some(0);
        }
        let p = figure.patch(&m, t);
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let bad = |good: &dyn Fn(Vec2, Vec3) -> bool| all_over().map(|(u, v)| a + (b - a) * u + (c - a) * v).filter(|uv| !good(*uv, figure.colour(*uv))).count() as f32 / all_over().count() as f32;
        match zone(&p) {
            Zone::Cloth if *speck => Some(0),
            Zone::Belt if *speck => Some(usize::from(bad(&|_, c| yellow(c)) > 0.5)),
            Zone::Boots if *speck => Some(if bad(&|_, c| yellow(c)) > 0.5 { 2 } else { 0 }),
            Zone::Cloth if seat(&p) => (bad(&|_, c| yellow(c) && pure(c) > SMEAR * pure(usual_cloth)) > 0.03).then_some(0),
            Zone::Cloth => (bad(&|uv, c| yellow(c) || cloth.has(uv)) > 0.0).then_some(0),
            Zone::Belt => (bad(&|_, c| yellow(c) || c.distance(grey) < 0.13) > 0.03).then_some(usize::from(bad(&|_, c| yellow(c)) > 0.5)),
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
    let bands = equipment(b, h, &m, high, cooling);
    joined(&mut m, gloves(h, &spots[2]));
    if std::env::var_os("ASSETS_COUNT").is_some() {
        marks.retain(|k| k.0 > 1e-4);
        marks.sort_by(|a, b| b.0.total_cmp(&a.0));
        eprintln!("{id}: {} triangles, {} of them gloves, {} points, {turned} turned, {drawn} drawn together, {} rim edges in the suit",m.idx.len() / 3, m.idx.len() / 3 - own, m.pos.len(), crate::body::rims(&MeshData { idx: m.idx[..own * 3].to_vec(), ..m.clone() }).len());
        eprintln!("{id}: boots up to {boots:.3}, belt {low:.3} to {high:.3}, its grey {grey:.2}; made plain: {} of cloth, {} of belt, {} of boots", count[0], count[1], count[2]);
        marks.iter().take(14).for_each(|(area, at)| eprintln!("{id}: not cloth: {:.0} cm2 at {at:.2}", area * 1e4));
    }
    b.mat_id(rubberised(id, figure.mat, cooling)).add_raw(m);
    bands
}

/// Fills the crease that a figure has down its seat: its two walls lie on each other there, hang on different
/// thighs, and the sun leaks in between them as a ragged bright line. The seat is taken as seen from behind, with
/// its narrow valleys closed, and what lies deeper comes up to that, with weights between those around it. Up to
/// the belt at `low`. Which triangles did so.
fn without_crease(h: &Human, m: &mut MeshData, low: f32) -> Vec<bool> {
    const STEP: f32 = 0.008;
    const SIDE: i32 = 16;
    /// Valleys twice so many steps wide are closed.
    const NARROW: i32 = 5;
    let hips = joint(h, "hips");
    let (from, rows) = (hips.y - 0.1, ((low - hips.y + 0.1) / STEP) as i32 + 1);
    let wide = 2 * SIDE + 1;
    let cell = |x: i32, y: i32| (y.clamp(0, rows - 1) * wide + (x + SIDE).clamp(0, wide - 1)) as usize;
    let all = || (0..rows).flat_map(|y| (-SIDE..=SIDE).map(move |x| (x, y)));
    let seen: Vec<f32> = all().map(|(x, y)| outside(m, vec3(x as f32 * STEP, from + y as f32 * STEP, hips.z), Vec3::Z).map_or(hips.z, |p| p.0.z)).collect();
    let most = |of: &[f32], up: f32| -> Vec<f32> { all().map(|(x, y)| (-NARROW..=NARROW).map(|k| of[cell(x + k, y)] * up).fold(f32::MIN, f32::max) * up).collect() };
    let mut level = most(&most(&seen, 1.0), -1.0);
    for _ in 0..3 {
        level = all().map(|(x, y)| (-1..=1).flat_map(|a| (-1..=1).map(move |b| (a, b))).map(|(a, b)| level[cell(x + a, y + b)]).sum::<f32>() / 9.0).collect();
    }
    let at = |p: Vec3| {
        let (x, y) = (p.x / STEP, (p.y - from) / STEP);
        let (x0, y0) = (x.floor(), y.floor());
        let row = |r: i32| level[cell(x0 as i32, r)] * (1.0 - x + x0) + level[cell(x0 as i32 + 1, r)] * (x - x0);
        row(y0 as i32) * (1.0 - y + y0) + row(y0 as i32 + 1) * (y - y0)
    };
    // Creases of the sleeves, which no view from one side shows whole: where the cloth has cloth close before it, it
    // is drawn tight between what lies around
    let mut moved = tightened(m, &|p| {
        let p = p.with_x(p.x.abs());
        let (a, b) = (joint(h, "upper_arm_r"), joint(h, "hand_r"));
        let along = (p - a).dot(b - a) / a.distance_squared(b);
        // Not the cuff, which lies close to the glove
        (0.0..0.7).contains(&along) && a.lerp(b, along).distance(p) < 0.14
    });
    for (p, moved) in m.pos.iter_mut().zip(&mut moved) {
        if p.z < hips.z + 0.02 || p.y < from || p.y > low - 0.004 || p.x.abs() > SIDE as f32 * STEP {
            continue;
        }
        let share = ((p.y - from) / 0.05).min(1.0) * ((SIDE as f32 * STEP - p.x.abs()) / 0.03).min(1.0);
        let up = (at(*p) - 0.001 - p.z).max(0.0) * share;
        p.z += up;
        *moved = up > 0.004;
    }
    // Weights between those of the points around, place by place
    let place = |p: Vec3| p.to_array().map(f32::to_bits);
    let mut ids: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| { let next = ids.len(); *ids.entry(place(*p)).or_insert(next) }).collect();
    let mut skin = vec![Skin::default(); ids.len()];
    let mut ours = vec![false; ids.len()];
    let mut around: Vec<HashSet<usize>> = vec![HashSet::new(); ids.len()];
    for (i, k) in of.iter().enumerate() {
        skin[*k] = m.skin[i];
        ours[*k] |= moved[i];
    }
    for t in m.idx.as_chunks::<3>().0 {
        let k = t.map(|i| of[i as usize]);
        (0..3).for_each(|i| around[k[i]].extend([k[(i + 1) % 3], k[(i + 2) % 3]]));
    }
    for _ in 0..12 {
        skin = (0..skin.len()).map(|k| if ours[k] {
            let mut near: Vec<usize> = around[k].iter().copied().filter(|n| *n != k).collect();
            near.sort_unstable();
            mixed(&near.iter().map(|n| (skin[*n], 1.0)).collect::<Vec<_>>())
        } else { skin[k] }).collect();
    }
    of.iter().enumerate().for_each(|(i, k)| m.skin[i] = skin[*k]);
    shaded(m, &|p| ids.get(&place(p)).is_some_and(|k| ours[*k]));
    m.idx.as_chunks::<3>().0.iter().map(|t| t.iter().any(|i| moved[*i as usize])).collect()
}

/// Draws cloth tight that lies in a crease where `which` says so: every point with other cloth less than 3 cm
/// before it, and those up to two edges from one, go to the middle of their neighbours, again and again. Which points moved.
fn tightened(m: &mut MeshData, which: &dyn Fn(Vec3) -> bool) -> Vec<bool> {
    let mut ids: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| { let next = ids.len(); *ids.entry(p.to_array().map(f32::to_bits)).or_insert(next) }).collect();
    let (mut at, mut up) = (vec![Vec3::ZERO; ids.len()], vec![Vec3::ZERO; ids.len()]);
    of.iter().zip(&m.pos).for_each(|(k, p)| at[*k] = *p);
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); ids.len()];
    for t in m.idx.as_chunks::<3>().0 {
        let k = t.map(|i| of[i as usize]);
        let n = (at[k[1]] - at[k[0]]).cross(at[k[2]] - at[k[0]]);
        (0..3).for_each(|i| { up[k[i]] += n; around[k[i]].extend([k[(i + 1) % 3], k[(i + 2) % 3]]); });
    }
    around.iter_mut().for_each(|a| { a.sort_unstable(); a.dedup(); });
    let mut pinched: Vec<bool> = at.iter().zip(&up).map(|(p, n)| {
        let n = n.normalize_or_zero();
        which(*p) && n != Vec3::ZERO && crate::body::hit(m, *p + n * 0.001, n).is_some_and(|q| q.distance(*p) < 0.03)
    }).collect();
    for _ in 0..2 {
        pinched = (0..at.len()).map(|k| pinched[k] || (which(at[k]) && around[k].iter().any(|n| pinched[*n]))).collect();
    }
    let was = at.clone();
    for _ in 0..25 {
        at = (0..at.len()).map(|k| if pinched[k] { around[k].iter().map(|n| at[*n]).sum::<Vec3>() / around[k].len() as f32 } else { at[k] }).collect();
    }
    of.iter().zip(&mut m.pos).for_each(|(k, p)| *p = at[*k]);
    of.iter().map(|k| at[*k].distance(was[*k]) > 0.004).collect()
}

/// What the hand-built suit carries, on the cloth `m` of the made one: zip, shoulder straps with an air bottle on
/// them, its hose and the label. All but the bottle lies on the cloth and has the weights of the cloth below it, so
/// that it goes where that goes. `belt` is where the belt ends. The cooling suit's bottle is blue, and it has no
/// label. Gives back the bands that lie on the cloth.
fn equipment(b: &mut B, h: &Human, m: &MeshData, belt: f32, cooling: bool) -> Vec<Band> {
    let (chest, neck, mid) = (joint(h, "chest").y, joint(h, "neck").y, joint(h, "chest").z);
    let (c, wide) = (chest + 0.06, joint(h, "upper_arm_r").x * 0.63);
    // The cloth out from a place, as high as the highest of it over `half` to both sides
    let on = |from: Vec3, dir: Vec3, side: Vec3, half: f32| -> (f32, Skin) {
        let hits = [0.0, -1.0, -0.5, 0.5, 1.0].map(|k| outside(m, from + side * half * k, dir));
        let far = hits.iter().flatten().map(|p| (p.0 - from).dot(dir)).fold(0.0, f32::max);
        (far, hits.into_iter().flatten().next().map(|p| p.1).unwrap_or_default())
    };
    // A band on the cloth that lies in these directions. Its way is that of the cloth under its middle, evened over a
    // few centimetres; from there each edge and the middle go to the cloth below them, and up where a fold between
    // them would come through
    let band = |b: &mut B, name: &'static str, mat: &str, ways: &[(Vec3, Vec3)], width: f32, thick: f32| -> Band {
        const STEP: f32 = 0.03;
        /// Looks at the cloth so many times for each step.
        const FINE: usize = 5;
        let mut way: Vec<(Vec3, Vec3)> = ways.iter().filter_map(|w| outside(m, w.0, w.1).map(|p| (p.0, w.1))).collect();
        let end = way.len() - 1;
        for _ in 0..4 {
            way = (0..=end).map(|i| if i == 0 || i == end { way[i] } else { ((way[i - 1].0 + way[i].0 * 2.0 + way[i + 1].0) * 0.25, way[i].1) }).collect();
        }
        let mut run = vec![0.0f32];
        way.windows(2).for_each(|w| run.push(run[run.len() - 1] + w[0].0.distance(w[1].0)));
        let at = |s: f32| {
            let s = s.clamp(0.0, run[end]);
            let i = run.partition_point(|r| *r <= s).clamp(1, end);
            let f = (s - run[i - 1]) / (run[i] - run[i - 1]).max(1e-6);
            (way[i - 1].0.lerp(way[i].0, f), way[i - 1].1.lerp(way[i].1, f))
        };
        let n = (run[end] / STEP).ceil() as usize;
        // A place in the middle, out from the cloth and to the edge there
        let frame = |j: usize| {
            let s = run[end] * j as f32 / (n * FINE) as f32;
            let along = (at(s + 0.01).0 - at(s - 0.01).0).normalize();
            let out = at(s).1.reject_from(along).normalize();
            (at(s).0, out, along.cross(out) * width * 0.5)
        };
        // How high the cloth is over that, at five places from edge to edge
        let cloth: Vec<[Option<(f32, Skin, Vec3)>; 5]> = (0..=n * FINE).map(|j| {
            let (p, out, side) = frame(j);
            std::array::from_fn(|k| {
                let q = p + side * (k as f32 * 0.5 - 1.0);
                outside(m, q - out * 0.04, out).map(|hit| ((hit.0 - q).dot(out), hit.1, hit.0)).filter(|hit| hit.0 < 0.05)
            })
        }).collect();
        let steps: Vec<(Vec3, Vec3, Vec3)> = (0..=n).map(|i| frame(i * FINE)).collect();
        let mut high: Vec<[f32; 3]> = (0..=n).map(|i| std::array::from_fn(|c| {
            let near: Vec<f32> = ((i * FINE).saturating_sub(2)..=(i * FINE + 2).min(n * FINE)).flat_map(|j| cloth[j][(2 * c).saturating_sub(1)..=(2 * c + 1).min(4)].iter().flatten().map(|h| h.0)).collect();
            near.iter().sum::<f32>() / near.len().max(1) as f32
        })).collect();
        for _ in 0..8 {
            for (i, high) in high.iter_mut().enumerate() {
                if let Some((h, ..)) = cloth[i * FINE][2] {
                    high[1] = high[1].clamp(h - 0.004, h + 0.01);
                }
            }
            for (j, row) in cloth.iter().enumerate() {
                let (i, f) = ((j / FINE).min(n - 1), j as f32 / FINE as f32);
                let f = f - i as f32;
                for (k, place) in row.iter().enumerate().filter_map(|(k, h)| h.map(|h| (k, h.2))) {
                    let (c, g) = ((k / 2).min(1), k as f32 / 2.0 - (k / 2).min(1) as f32);
                    let of = [(i, c, (1.0 - f) * (1.0 - g)), (i, c + 1, (1.0 - f) * g), (i + 1, c, f * (1.0 - g)), (i + 1, c + 1, f * g)];
                    // Against the straight piece between two steps, which cuts a bend short
                    let lies: Vec3 = of.iter().map(|(i, c, w)| (steps[*i].0 + steps[*i].2 * (*c as f32 - 1.0) + steps[*i].1 * high[*i][*c]) * *w).sum();
                    let lack = (place - lies).dot(steps[i].1.lerp(steps[i + 1].1, f).normalize()) - thick * 0.1;
                    let square: f32 = of.iter().map(|o| o.2 * o.2).sum();
                    of.iter().filter(|_| lack > 0.0).for_each(|(i, c, w)| high[*i][*c] += lack * w / square);
                }
            }
        }
        // A steep fold at one edge can tip a band over. Then it lies less tipped, or without what lifted it: the first
        // way that is well within what the test allows, or else the best
        let laid = |high: &[[f32; 3]]| -> Vec<Vec3> {
            high.iter().zip(&steps).flat_map(|(high, (p, out, side))| [0usize, 1, 2].map(|c| *p + *side * (c as f32 - 1.0) + *out * (high[c] + 0.0005))).collect()
        };
        let worst = |high: &[[f32; 3]]| -> f32 {
            let over = Band::over(m, &laid(high));
            let mut middle: Vec<f32> = over.iter().skip(1).step_by(3).copied().collect();
            middle.sort_by(f32::total_cmp);
            let sunk = -over.iter().copied().fold(0.0, f32::min);
            (middle[middle.len() / 2] / 0.006).max(middle[middle.len() - 1] / 0.015).max(sunk / 0.008)
        };
        let mean: Vec<[f32; 3]> = (0..=n).map(|i| std::array::from_fn(|c| {
            let near: Vec<f32> = ((i * FINE).saturating_sub(2)..=(i * FINE + 2).min(n * FINE)).flat_map(|j| cloth[j][(2 * c).saturating_sub(1)..=(2 * c + 1).min(4)].iter().flatten().map(|h| h.0)).collect();
            near.iter().sum::<f32>() / near.len().max(1) as f32
        })).collect();
        let tipped = |of: &[[f32; 3]], most: f32| -> Vec<[f32; 3]> {
            of.iter().enumerate().map(|(i, h)| {
                let mid = cloth[i * FINE][2].map_or(h[1], |c| h[1].clamp(c.0 - 0.004, c.0 + 0.01));
                [h[0].clamp(mid - most, mid + most), mid, h[2].clamp(mid - most, mid + most)]
            }).collect()
        };
        let mut tries: Vec<Vec<[f32; 3]>> = vec![high.clone()];
        for most in [0.02, 0.012, 0.006] {
            tries.extend([tipped(&high, most), tipped(&mean, most)]);
        }
        tries.push(mean);
        let bad: Vec<f32> = tries.iter().map(|high| worst(high)).collect();
        let best = bad.iter().position(|b| *b < 0.85).or_else(|| (0..bad.len()).min_by(|&a, &b| bad[a].total_cmp(&bad[b]))).expect("a way to lie");
        let high = tries.swap_remove(best);
        let mut under = MeshData::default();
        let rings: Vec<Vec<Vec3>> = high.iter().enumerate().map(|(i, high)| {
            let (p, out, side) = frame(i * FINE);
            let [l, mid, r] = [0, 1, 2].map(|c| {
                let q = p + side * (c as f32 - 1.0) + out * (high[c] + 0.0005);
                under.push(q, out, Vec2::ZERO);
                under.skin.push(cloth[i * FINE][2 * c].or(cloth[i * FINE][2]).map(|h| h.1).unwrap_or_default());
                q
            });
            let up = out * thick;
            // This way round its faces look outwards
            vec![l, l + up, mid + up, r + up, r]
        }).collect();
        let mut mesh = crate::mb::loft_mesh(&rings, true, true, 40.0);
        let nearest = |p: Vec3| (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(p).total_cmp(&under.pos[b].distance_squared(p))).expect("a band");
        mesh.skin = mesh.pos.iter().map(|p| under.skin[nearest(*p)]).collect();
        b.mat(mat).add(mesh.clone());
        Band { name, under, mesh }
    };
    // Parts built as they stand, each point with its weights
    let hung = |b: &mut B, built: B, skin: &dyn Fn(Vec3) -> Skin| {
        for part in built.finish("part").parts {
            let mut mesh = part.mesh;
            mesh.skin = mesh.pos.iter().map(|p| skin(*p)).collect();
            b.mat_id(part.mat).add_raw(mesh);
        }
    };

    let rows = |from: f32, to: f32, x: &dyn Fn(f32) -> f32, dir: Vec3| -> Vec<(Vec3, Vec3)> {
        let n = ((to - from).abs() / 0.012).ceil().max(1.0);
        (0..=n as usize).map(|i| { let s = i as f32 / n; (vec3(x(s), from + (to - from) * s, mid), dir) }).collect()
    };
    let mut bands = vec![band(b, "zip", "plastic_black", &rows(belt + 0.012, neck - 0.045, &|_| 0.0, -Vec3::Z), 0.024, 0.003)];
    for side in [-1.0f32, 1.0] {
        let mut ways = rows(belt + 0.012, c, &|_| side * 0.095, -Vec3::Z);
        ways.extend((1..45).map(|i| {
            let a = (i as f32 * 4.0).to_radians();
            (vec3(side * (0.095 + (wide - 0.095) * a.sin()), c, mid), vec3(0.0, a.sin(), -a.cos()))
        }));
        // On to the bottle's lower ring
        ways.extend(rows(c, (chest - 0.06).max(belt + 0.012), &|s| side * (0.095 - 0.05 * s), Vec3::Z));
        bands.push(band(b, if side < 0.0 { "left strap" } else { "right strap" }, "rubber", &ways, 0.036, 0.005));
    }
    // Thinner than the straps, under which its ends go
    let across: Vec<(Vec3, Vec3)> = (0..=16).map(|i| (vec3((i as f32 / 8.0 - 1.0) * 0.1, chest + 0.11, mid), Vec3::Z)).collect();
    bands.push(band(b, "cross band", "rubber", &across, 0.032, 0.0035));

    // The bottle is where the hand-built suit has it, off the body and not off the loose cloth, and on the one bone
    // that packs hang on: so it stays inside of them
    const ROUND: f32 = 0.058;
    /// Shorter than the hand-built one by this: its valve stood above the small packs.
    const LESS: f32 = 0.1;
    let at = chest + 0.04;
    // On her as deep in a pack as on him, for her packs are his, moved; and no further out than her hand-built one
    let him = &CAST.survivor;
    let deeper = if std::ptr::eq(h, him) { 0.0 } else { 0.005 };
    let back = super::torso_z(him, 0.0, joint(him, "chest").y + 0.08, 1.0) + 0.073 - deeper + super::pack_place(h).z - super::pack_place(him).z;
    let hold = Skin { bones: [h.skeleton.find("chest") as u8, 0, 0, 0], weights: [255, 0, 0, 0] };
    let mut bottle = B::new("part");
    bottle.mat(if cooling { "plastic_blue" } else { "paint_yellow" }).at(t(0.0, at, back), |b| {
        b.lathe(&[(0.0, -0.17), (0.04, -0.165), (ROUND, -0.14), (ROUND, 0.12 - LESS), (0.04, 0.155 - LESS), (0.015, 0.165 - LESS), (0.015, 0.185 - LESS), (0.0, 0.186 - LESS)], 18, TAU);
        b.mat("steel_dark").cube(vec3(0.0, 0.2 - LESS, 0.0), vec3(0.026, 0.012, 0.012), 0.003);
        for y in [-0.09f32, 0.07 - LESS] {
            b.torus(vec3(0.0, y, 0.0), Vec3::Y, ROUND + 0.0005, 0.005, 16, 5);
        }
    });
    hung(b, bottle, &|_| hold);

    // The hose goes from the valve over the strap of one shoulder to a coupling on the chest
    let start = vec3(-0.026, at + 0.2 - LESS, back);
    let turn = vec3(-0.07, at + 0.225 - LESS, (back - 0.02).max(mid + on(vec3(-0.07, at + 0.225 - LESS, mid), Vec3::Z, Vec3::X, 0.01).0 + 0.02));
    let mut way: Vec<(Vec3, Skin)> = vec![(start, hold), (turn, hold)];
    way.extend([(128.0f32, 0.098f32), (96.0, wide), (66.0, 0.095), (42.0, 0.062)].map(|(a, x)| {
        let (from, dir) = (vec3(-x, c, mid), vec3(0.0, a.to_radians().sin(), -a.to_radians().cos()));
        let (far, skin) = on(from, dir, Vec3::X, 0.012);
        (from + dir * (far + 0.018), skin)
    }));
    let points: Vec<Vec3> = way.iter().map(|w| w.0).collect();
    let (end, last) = (points[5], (points[5] - points[4]).normalize());
    let mut hose = B::new("part");
    hose.mat("rubber").cable(&points, 0.01, 7);
    hose.mat("steel_dark").cyl(end - last * 0.012, end + last * 0.03, 0.015, 0.013, 12);
    hung(b, hose, &|p| {
        let share = |i: usize| ((p - points[i]).dot(points[i + 1] - points[i]) / points[i].distance_squared(points[i + 1])).clamp(0.0, 1.0);
        let off = |i: usize| points[i].lerp(points[i + 1], share(i)).distance_squared(p);
        let i = (0..points.len() - 1).min_by(|&a, &b| off(a).total_cmp(&off(b))).expect("a hose");
        mixed(&[(way[i].1, 1.0 - share(i)), (way[i + 1].1, share(i))])
    });

    if cooling {
        return bands;
    }
    // The label lies on the cloth between zip and strap
    const N: usize = 6;
    let (r, half) = (crate::texgen::label("biohazard"), 0.029);
    let mut mesh = MeshData::default();
    for i in 0..=N * (N + 2) {
        let (u, v) = ((i % (N + 1)) as f32 / N as f32, (i / (N + 1)) as f32 / N as f32);
        let from = vec3(0.045 + half - 2.0 * half * u, chest + 0.1 + half - 2.0 * half * v, mid);
        let (far, skin) = on(from, -Vec3::Z, Vec3::X, 0.004);
        mesh.push(from - Vec3::Z * (far + 0.002), -Vec3::Z, Vec2::new(r[0] + r[2] * u, r[1] + r[3] * v));
        mesh.skin.push(skin);
    }
    for i in (0..N * (N + 1)).filter(|i| i % (N + 1) < N) {
        let [a, b, c, d] = [i, i + 1, i + N + 1, i + N + 2].map(|i| i as u32);
        mesh.idx.extend([a, c, b, b, c, d]);
    }
    let turned = |t: &[u32]| { let [a, b, c] = [t[0], t[1], t[2]].map(|i| mesh.pos[i as usize]); (b - a).cross(c - a).z > 0.0 };
    if turned(&mesh.idx) {
        mesh.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
    }
    b.mat("label").add_raw(mesh);
    bands
}

/// A band of the suit, for the tests: its underside from place to place, there one edge, the middle and the other
/// edge, and all of it.
#[allow(dead_code)]
pub struct Band {
    pub name: &'static str,
    pub under: MeshData,
    pub mesh: MeshData,
}

#[allow(dead_code)]
impl Band {
    /// How far the points of an underside are over the cloth, straight out from the band, both as they are posed.
    /// Less than nothing is under the cloth.
    pub fn over(cloth: &MeshData, under: &[Vec3]) -> Vec<f32> {
        const OUT: f32 = 0.04;
        let last = under.len() / 3 - 1;
        (0..under.len()).map(|k| {
            let i = k / 3;
            let along = under[3 * (i + 1).min(last) + 1] - under[3 * i.saturating_sub(1) + 1];
            let out = (under[3 * i + 2] - under[3 * i]).cross(along).normalize_or_zero();
            let from = under[k] + out * OUT;
            crate::body::hit(cloth, from, -out).map_or(f32::MAX, |p| p.distance(from) - OUT)
        }).collect()
    }
}

/// Where the smear on her figure is: so far below the belt, behind this depth. And how yellow, as a share of the
/// usual, is still cloth there.
const SEAT: (f32, f32) = (0.2, 0.0);
const SMEAR: f32 = 0.8;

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
pub(super) fn spot(figure: &Figure, may: &Islands, tile: f32, like: Vec3) -> [Vec2; 3] {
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
pub(super) fn painted(m: &mut MeshData, which: &[Option<usize>], spots: &[[Vec2; 3]; 3]) {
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
pub(super) fn gloves(h: &Human, rubber: &[Vec2; 3]) -> MeshData {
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

pub(super) fn joined(m: &mut MeshData, other: MeshData) {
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

/// Gives the points that `which` names the normals of the shape as it is now: those of the figure show where it
/// had its dents.
fn shaded(m: &mut MeshData, which: &dyn Fn(Vec3) -> bool) {
    let place = |p: Vec3| p.to_array().map(f32::to_bits);
    let mut up: HashMap<[u32; 3], Vec3> = HashMap::new();
    for t in m.idx.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        [a, b, c].into_iter().for_each(|p| *up.entry(place(p)).or_default() += (b - a).cross(c - a));
    }
    for (p, n) in m.pos.iter().zip(&mut m.nrm).filter(|v| which(*v.0)) {
        let new = up.get(&place(*p)).copied().unwrap_or_default().normalize_or(*n);
        *n = if new.dot(*n) < 0.0 { -new } else { new };
    }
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
        cloth.extend(patches.iter().filter(|p| p.region >= 3 && yellow(p.colour) && p.at.y < high[usize::from(p.at.x > 0.0)] + 0.01).map(|p| p.at));
        // As one even tube: how far these reach on rings around the leg, evened, and no point of the shaft much
        // nearer or further. Pushed point by point it got dents
        const RING: f32 = 0.015;
        const AROUND: usize = 24;
        let rows = (high[0].max(high[1]) / RING) as usize + 4;
        let cell = |s: usize, r: usize, c: usize| (s * rows + r.min(rows - 1)) * AROUND + c % AROUND;
        let mut reach = vec![0.0f32; 2 * rows * AROUND];
        // The shaft itself counts, too: it has room for thicker trousers than the made body's, and only its dents go
        for (q, room) in cloth.iter().map(|q| (q, 0.006)).chain(m.pos.iter().map(|q| (q, 0.0))).filter(|q| q.0.y > 0.0 && q.0.y < rows as f32 * RING) {
            let k = cell(usize::from(q.x > 0.0), (q.y / RING) as usize, (leg.turn(*q) * AROUND as f32) as usize);
            reach[k] = reach[k].max(leg.from_middle(*q).length() + room);
        }
        let near = |of: &[f32], i: usize| -> [f32; 9] {
            let (s, r, c) = (i / AROUND / rows, i / AROUND % rows, i % AROUND);
            std::array::from_fn(|k| of[cell(s, (r + k / 3).saturating_sub(1), c + AROUND + k % 3 - 1)])
        };
        // Evened as often as widened: so it is nowhere less than it was
        for _ in 0..2 {
            reach = (0..reach.len()).map(|i| near(&reach, i).into_iter().fold(0.0, f32::max)).collect();
        }
        for _ in 0..2 {
            reach =(0..reach.len()).map(|i| near(&reach, i).iter().sum::<f32>() / 9.0).collect();
        }
        // His has no dents and would only get wider: it goes over the folds point by point, as the other pairs do
        for p in m.pos.iter_mut().filter(|p| !woman && p.y > 0.13) {
            let (out, far) = (leg.out(*p), leg.from_middle(*p).length());
            let beside = |q: &&Vec3| (q.x > 0.0) == (p.x > 0.0) && (q.y - p.y).abs() < 0.015 && leg.out(**q).dot(out) > 0.97;
            let reach = cloth.iter().filter(beside).map(|q| leg.from_middle(*q).length()).fold(0.0, f32::max);
            *p += out * (reach + 0.006 - far).clamp(0.0, 0.04) * ((p.y - 0.13) / 0.05).min(1.0);
        }
        for p in m.pos.iter_mut().filter(|p| woman && p.y > 0.09) {
            let (out, far, s) = (leg.out(*p), leg.from_middle(*p).length(), usize::from(p.x > 0.0));
            let (r, c) = ((p.y / RING - 0.5).max(0.0), leg.turn(*p) * AROUND as f32 - 0.5 + AROUND as f32);
            let row = |r: usize| reach[cell(s, r, c as usize)] * (1.0 - c.fract()) + reach[cell(s, r, c as usize + 1)] * c.fract();
            let least = row(r as usize) * (1.0 - r.fract()) + row(r as usize + 1) * r.fract();
            let up = ((p.y - 0.09) / 0.09).min(1.0);
            *p += out * (least - far).max(0.0) * up * up * (3.0 - 2.0 * up);
        }
        shaded(&mut m, &|p| p.y > 0.09);
        super::boots::around_foot(&mut m, &crate::models::chars::bare_foot(h, woman), id);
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
