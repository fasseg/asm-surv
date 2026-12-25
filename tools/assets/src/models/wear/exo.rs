//! The powered exosuit off made figures (assets/MADE.md), one for him and one for her: a black suit from the neck to
//! the soles as its skin, and on it plates, struts and joints. It comes in place of shirt, trousers and boots of the
//! made body, with gloves on our own hands.

use std::collections::{HashMap, HashSet};
use std::f32::consts::TAU;

use cooker::scene::Skin;
use glam::{Vec2, Vec3, vec3};
use rayon::prelude::*;

use super::hazmat::{gloves, joined, painted, spot, under};
use super::{CAST, joint};
use crate::body::{Figure, Patch, Seam, Sheets, Standing, islands, one_side, outermost};
use crate::human::Human;
use crate::made::has;
use crate::mats::Mat;
use crate::mb::{B, MeshData, Model, used};

/// The suit, by the name of its model; her figure has `_w` after it.
pub const SUIT: &str = "wear_exosuit";
/// How many triangles the suit may have, its gloves and lamps counted.
pub const MADE_SUIT: usize = 11_000;
/// Its gloves (`hazmat::gloves`), what the soles get in addition, its lamps and the skin on our shins of these.
const GLOVES: usize = 2000;
const SOLES: usize = 400;
const LAMPS: usize = 660;
const SHINS: usize = 660;
const GLOVE: f32 = 0.005;
/// His plates are mid grey and hers nearly white: what their pictures are multiplied with.
const TINT: [[f32; 3]; 2] = [[1.55, 1.58, 1.64], [0.85, 0.87, 0.91]];

/// Where the joints of the two figures have their lights, on both sides of the body, as they stood: how far from the
/// middle, how high, how far behind it. Another figure has to be measured first.
const JOINTS: [&[Vec3]; 2] = [
    &[
        vec3(0.193, 1.467, -0.073),
        vec3(0.193, 1.463, 0.154),
        vec3(0.233, 0.853, 0.014),
        vec3(0.138, 0.978, -0.088),
        vec3(0.247, 0.615, 0.012),
        vec3(0.255, 0.416, 0.1),
        vec3(0.268, 0.137, 0.073),
        vec3(0.133, 0.129, 0.05),
    ],
    &[
        vec3(0.186, 0.968, -0.048),
        vec3(0.398, 1.239, -0.049),
        vec3(0.43, 1.277, 0.083),
        vec3(0.197, 0.515, 0.012),
        vec3(0.054, 0.502, 0.008),
        vec3(0.228, 0.125, 0.045),
        vec3(0.1, 0.115, 0.025),
    ],
];
/// And one light on the chest unit and one on the back.
const UNITS: [[Vec3; 2]; 2] = [[vec3(-0.054, 1.4, -0.129), vec3(0.0, 1.38, 0.17)], [vec3(0.0, 1.272, -0.15), vec3(0.0, 1.265, 0.13)]];

/// Both figures or none: his and hers have to match.
pub fn can() -> bool {
    has(SUIT) && has("wear_exosuit_w")
}

/// What the plates of the hand-built pieces of the set are made of beside the made suit.
pub const PLATE: &str = "composite_exo";
/// The plates of both suits as a player sees them, measured (`the_exo_pieces_have_the_colours_of_the_exosuit`):
/// colour, roughness and metal.
const PLATES: [([f32; 3], f32, f32); 2] = [([0.403, 0.411, 0.417], 0.44, 0.03), ([0.312, 0.319, 0.32], 0.6, 0.32)];
/// What dirt and wear leave of a piece's colour, add to its roughness and leave of its metal (`worn::bake`), measured
/// there, too. Mud makes boots yellower.
const WORN: [(&str, [f32; 3], f32, f32); 3] = [("wear_leg_armor-exo", [0.967; 3], 0.0, 1.0), ("wear_boots_sealed-exo", [0.665, 0.647, 0.626], 0.12, 0.86), ("wear_gauntlets-power", [0.95; 3], 0.0, 1.0)];

/// Gives the plates of a hand-built piece of the set the colour of his suit or hers. False for all else.
pub fn coloured(model: &mut Model, hers: bool) -> bool {
    let Some((_, left, more, metal)) =WORN.iter().find(|w| can() && w.0 == model.name) else { return false };
    let (colour, rough, metallic) = PLATES[usize::from(hers)];
    for p in model.parts.iter_mut().filter(|p| Mat::get(p.mat).name == PLATE) {
        let name = format!("{PLATE}_{}{}", model.name, if hers { "_w" } else { "" });
        let tint = std::array::from_fn(|k| colour[k] / left[k]);
        p.mat = Mat::register(Mat { name, tint, rough: rough - more, metallic: metallic / metal, ..Mat::get(p.mat).clone() });
    }
    true
}

/// The plates: light, and not dyed.
fn plate(c: Vec3) -> bool {
    c.element_sum() / 3.0 > 0.27
}

fn blue(c: Vec3) -> bool {
    c.z - c.x > 0.04 && c.z > 0.2
}

/// Skin and hair: nothing of the suit is brown.
fn brown(c: Vec3) -> bool {
    c.x > 0.13 && c.x - c.z > 0.045
}

/// The share of a triangle where `is` holds for its colour.
fn share(figure: &Figure, m: &MeshData, t: &[u32; 3], is: &dyn Fn(Vec3) -> bool) -> f32 {
    const N: usize = 7;
    let [a, b, c] = t.map(|i| m.uv[i as usize]);
    let all = (0..=N).flat_map(|i| (0..=N - i).map(move |j| (i as f32 / N as f32, j as f32 / N as f32)));
    let (yes, count) = all.fold((0, 0), |(yes, count), (u, v)| (yes + usize::from(is(figure.colour(a + (b - a) * u + (c - a) * v))), count + 1));
    yes as f32 / count as f32
}

/// Which bone each place of the figure is fixed to, None for the cloth. Light places are plates, and dark ones that
/// stand off our skin are struts and joints. By where it stood, a part goes with the bone it lies on; a strut across
/// a joint hinges there.
fn hard(h: &Human, figure: &Figure, stand: &Standing, patches: &[Patch], joints: &[Vec3]) -> Vec<Option<usize>> {
    let m = figure.skin();
    let count = stand.at.len();
    let (mut light, mut all) = (vec![0.0f32; count], vec![1e-9f32; count]);
    for (t, p) in m.idx.as_chunks::<3>().0.iter().zip(patches) {
        for v in t {
            let k = stand.of[*v as usize];
            light[k] += if plate(p.colour) || blue(p.colour) { p.area } else { 0.0 };
            all[k] += p.area;
        }
    }
    let light: Vec<bool> = light.iter().zip(&all).map(|(l, a)| *l > a * 0.5).collect();
    // How far each place is off our skin
    let samples = h.samples();
    let mut worn = vec![Vec3::ZERO; count];
    stand.of.iter().zip(&m.pos).for_each(|(k, p)| worn[*k] = *p);
    let off: Vec<f32> = worn.par_iter().map(|p| {
        let s = samples.iter().min_by(|a, b| a.pos.distance_squared(*p).total_cmp(&b.pos.distance_squared(*p))).expect("skin");
        (*p - s.pos).dot(s.nrm)
    }).collect();
    let j = |n: &str, right: bool| stand.joints[&format!("{n}_{}", if right { "r" } else { "l" })];
    let neck = stand.joints["neck"];
    let bone = |p: Vec3, light: bool, off: f32| -> Option<String> {
        let right = p.x > 0.0;
        let (shoulder, elbow, hand) = (j("upper_arm", right), j("lower_arm", right), j("hand", right));
        let (hip, knee, foot) = (j("upper_leg", right), j("lower_leg", right), j("foot", right));
        let of = |n: &str| Some(format!("{n}_{}", if right { "r" } else { "l" }));
        // What stands out at the waist is as far from the middle, but not near the arm
        let along = |a: Vec3, b: Vec3| p.distance(a + (b - a) * ((p - a).dot(b - a) / (b - a).length_squared()).clamp(0.0, 1.0));
        let near = p.x.abs() > elbow.x.abs() || along(shoulder, elbow).min(along(elbow, hand)) < 0.16;
        if near && p.y > hip.y + 0.15 && p.x.abs() > shoulder.x.abs() - 0.012 {
            return match () {
                _ if (p - hand).dot((hand - elbow).normalize()) > 0.0 || !(light || off > 0.022) => None,
                _ if (p - elbow).dot((hand - elbow).normalize()) > -0.035 => of("lower_arm"),
                _ => of("upper_arm"),
            };
        }
        // Over the thigh plates, under what sits on the hips
        if p.y > hip.y + if std::ptr::eq(h, CAST.woman()) { 0.075 } else { 0.045 } {
            return match () {
                _ if p.y > neck.y + 0.03 => None,
                _ if p.y > neck.y - 0.33 => (light || off > 0.03).then(|| "chest".to_string()),
                _ => (light && p.x.abs() > 0.1 && p.y < hip.y + 0.14).then(|| "hips".to_string()),
            };
        }
        // The knee cap goes with the shin
        let over = if p.z < knee.z - 0.03 { 0.06 } else { 0.0 };
        match () {
            // A boot is no plate, nor is the joint at its ankle: they bend as our foot does
            _ if !(light || off > 0.022) || p.y < foot.y + if light { 0.05 } else { 0.1 } => None,
            _ if p.y > knee.y + over => of("upper_leg"),
            _ => of("lower_leg"),
        }
    };
    let id = |n: String| h.skeleton.find(&n);
    let mut out: Vec<Option<usize>> = (0..count).map(|k| bone(stand.at[k], light[k], off[k]).map(id)).collect();
    // What most around it is, it is too
    for _ in 0..3 {
        out = (0..count).map(|k| {
            let around = &stand.around[k];
            let same = around.iter().filter(|n| out[**n] == out[k]).count();
            if same * 3 >= around.len() {
                return out[k];
            }
            let most = around.iter().map(|n| (around.iter().filter(|o| out[**o] == out[*n]).count(), out[*n])).max();
            most.map_or(out[k], |m| m.1)
        }).collect();
    }
    // A plate is of one piece
    let mut seen = vec![false; count];
    for first in 0..count {
        if out[first].is_none() || !light[first] || std::mem::replace(&mut seen[first], true) {
            continue;
        }
        let (mut part, mut next) = (vec![first], 0);
        while next < part.len() {
            for &n in &stand.around[part[next]] {
                if light[n] && out[n].is_some() && !std::mem::replace(&mut seen[n], true) {
                    part.push(n);
                }
            }
            next += 1;
        }
        let most = part.iter().map(|k| out[*k]).max_by_key(|b| part.iter().filter(|k| out[**k] == *b).count()).expect("one");
        if part.iter().filter(|k| out[**k] == most).count() * 10 >= part.len() * 7 {
            part.iter().for_each(|k| out[*k] = most);
        }
    }
    // And so is a joint around its light
    for l in joints {
        if let Some(b) = bone(*l, true, 1.0).map(id) {
            (0..count).filter(|k| stand.at[*k].distance(*l) < 0.042).for_each(|k| if out[k].is_some() { out[k] = Some(b) });
        }
    }
    out
}

/// The suit off the made figure `id`.
pub fn made_suit(b: &mut B, h: &Human, id: &str) {
    let woman = std::ptr::eq(h, CAST.woman());
    let (mut figure, stand) = Figure::standing(id, h, under(h));
    let patches = figure.patches();
    let stood: Vec<Vec3> = figure.skin().idx.as_chunks::<3>().0.iter().map(|t| t.iter().map(|v| stand.at[stand.of[*v as usize]]).sum::<Vec3>() / 3.0).collect();
    let joints: Vec<Vec3> = JOINTS[usize::from(woman)].iter().flat_map(|p| [*p, p.with_x(-p.x)]).collect();
    let bones = hard(h, &figure, &stand, &patches, &joints);
    figure.stiffened(&stand, &bones, 0.035);
    let lamps: Vec<(Vec3, Vec3)> = joints.iter().chain(&UNITS[usize::from(woman)]).map(|at| lamp(&figure, &stood, *at)).collect();
    // Screens and lights that are no joint's: on the trunk they become plate, behind her knees cloth
    let patches = figure.patches();
    let knee = stand.joints["lower_leg_r"];
    let odd: Vec<(Vec3, usize)> = patches.iter().zip(&stood).filter(|(p, at)| blue(p.colour) && joints.iter().all(|j| j.distance(**at) > 0.03)).filter_map(|(p, at)| match p.region {
        1 => Some((p.at, 0)),
        2 | 3 if at.z > 0.045 && (at.y - knee.y).abs() < 0.13 => Some((p.at, 2)),
        _ => None,
    }).collect();
    // Hair that hangs down over the collar
    let neck = stand.joints["neck"];
    let full = figure.skin().clone();
    figure.without(&|i| stood[i].z > neck.z && stood[i].y > neck.y - 0.12 && stood[i].x.abs() < 0.09 && brown(patches[i].colour));

    let mut m = figure.whole(MADE_SUIT - GLOVES - SOLES - LAMPS - SHINS, GLOVE, &brown);
    // The figure's fingers, further from the forearm's line than any cuff
    let wrists = [true, false].map(|left| Seam::wrist(h, left));
    let finger = |p: Vec3| wrists.iter().any(|w| w.beyond(p) > 0.004 && p.distance(w.at) < 0.35 && (p.x > 0.0) == (w.at.x > 0.0));
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !finger(t.iter().map(|i| m.pos[*i as usize]).sum::<Vec3>() / 3.0)).flatten().copied().collect();
    let turned = one_side(&mut m);
    let sheets = Sheets::new(&figure);
    redrawn(&figure, &sheets, &mut m);
    let (drawn, speck) = sheets.one_each(&mut m);
    let spot_at: Vec<(Vec3, Vec3)> = m.idx.as_chunks::<3>().0.iter().map(|t| middle(&m, t)).collect();
    // What lay where a triangle is that shows no more than a speck: a plate only where nearly all of it was one
    let from: Vec<Option<Vec3>> = spot_at.par_iter().zip(&speck).zip(m.idx.par_chunks(3)).map(|(((at, n), speck), t)| speck.then(|| {
        let of = |p: Vec3| patches[closest(&full, p, *n)].colour;
        let around = [0, 1, 2].map(|c| of(at.lerp(m.pos[t[c] as usize], 0.6)));
        let mid = of(*at);
        if plate(mid) && around.iter().filter(|c| plate(**c)).count() < 2 { around.into_iter().find(|c| !plate(*c)).expect("one is none") } else { mid }
    })).collect();
    // Plain squares of plate and cloth
    let usual = |is: &dyn Fn(&Patch) -> bool| {
        Vec3::from_array(std::array::from_fn(|k| {
            let mut all: Vec<f32> = patches.iter().filter(|p| is(p)).map(|p| p.colour[k]).collect();
            all.sort_by(f32::total_cmp);
            all[all.len() * 3 / 5]
        }))
    };
    // Neither metal nor in the shade of what stands beside it
    let arm = crate::made::image(&format!("{id}:arm")).unwrap_or_else(|e| panic!("{e}"));
    let dull = |uv: Vec2| {
        let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
        let i = (at(uv.y, arm.height) * arm.width as usize + at(uv.x, arm.width)) * 4;
        arm.pixels[i] > 200 && arm.pixels[i + 2] < 50
    };
    let bits = |p: Vec3| p.to_array().map(f32::to_bits);
    let whole = figure.skin();
    let even: HashSet<[u32; 3]> = whole.idx.as_chunks::<3>().0.iter().filter(|t| {
        let uv = t.map(|i| whole.uv[i as usize]);
        dull((uv[0] + uv[1] + uv[2]) / 3.0) && uv.iter().all(|uv| dull(*uv))
    }).map(|t| bits(t.iter().map(|i| whole.pos[*i as usize]).sum::<Vec3>() / 3.0)).collect();
    let top = joint(h, "neck").y;
    let trunk = |p: &Patch| p.region == 1 && p.at.y < top;
    let (grey, black) = (usual(&|p| trunk(p) && p.colour.min_element() > 0.47 && !blue(p.colour)), usual(&|p| trunk(p) && p.colour.max_element() < 0.2));
    let cloth = spot(&figure, &islands(&figure, &|p| trunk(p) && p.colour.distance(black) < 0.06), 0.03, black);
    let steel = spot(&figure, &islands(&figure, &|p| p.at.y < top && p.colour.distance(grey) < 0.1 && even.contains(&bits(p.at))), 0.025, grey);
    let collar = Seam::neck(h);
    let which: Vec<Option<usize>> = m.idx.as_chunks::<3>().0.iter().zip(&from).map(|(t, from)| {
        let p = figure.patch(&m, t);
        let (high, far) = (collar.beyond(p.at), (p.at - collar.at).reject_from(collar.dir).length());
        if (high > -0.12 && far < 0.12 && share(&figure, &m, t, &brown) > 0.0) || (high > -0.055 && far < 0.085 && share(&figure, &m, t, &plate) > 0.1) {
            return Some(2);
        }
        let near = odd.iter().filter(|o| o.0.distance(p.at) < 0.06).min_by(|a, b| a.0.distance_squared(p.at).total_cmp(&b.0.distance_squared(p.at)));
        match (*from, near) {
            (Some(c), Some(near)) if blue(c) => Some(near.1),
            (Some(c), _) => Some(if plate(c) { 0 } else { 2 }),
            (None, Some(near)) => (share(&figure, &m, t, &blue) > 0.03).then_some(near.1),
            _ => None,
        }
    }).collect();
    let plain = which.iter().flatten().count();
    // The glass of a screen is no plate: its sides and its middle look one way
    for (t, _) in m.idx.as_chunks::<3>().0.to_vec().iter().zip(&which).filter(|w| *w.1 == Some(0)) {
        let n = middle(&m, t).1;
        t.iter().for_each(|i| m.nrm[*i as usize] = n);
    }
    painted(&mut m, &which, &[steel, steel, cloth]);
    // Where our toes bend, the soles need points: a long triangle stays straight and lets them out
    let more = split(&mut m, 0.032, &|p| p.y < 0.045 && p.z < -0.05 && p.z > -0.22);
    super::boots::around_foot(&mut m, &crate::models::chars::bare_foot(h, woman), id);
    let light: Vec<bool> = m.uv.iter().map(|uv| plate(figure.colour(*uv))).collect();
    let tied = fixed(h, &mut m, &light, &lamps[..joints.len()]);
    // A light of the picture that still lies between two bones is drawn long as they bend. The disc shines anyway
    let long: Vec<Option<usize>> = m.idx.as_chunks::<3>().0.iter().map(|t| {
        let mut on = [0u32; 256];
        t.iter().map(|i| m.skin[*i as usize]).for_each(|s| (0..4).for_each(|k| on[usize::from(s.bones[k])] += u32::from(s.weights[k])));
        let apart = on.iter().max().is_some_and(|most| *most < 700) && share(&figure, &m, t, &blue) > 0.03;
        apart.then(|| if share(&figure, &m, t, &|c| plate(c) && !blue(c)) > 0.5 { 0 } else { 2 })
    }).collect();
    let streaks = long.iter().flatten().count();
    painted(&mut m, &long, &[steel, steel, cloth]);
    let light: Vec<bool> = m.uv.iter().map(|uv| plate(figure.colour(*uv))).collect();
    let wider = around_shin(h, &mut m, &light, &cloth);
    if !tied.is_empty() {
        // Those triangles are cloth
        let which: Vec<Option<usize>> = m.idx.as_chunks::<3>().0.iter().map(|t| {
            let ends = t.iter().any(|i| tied.contains(&m.pos[*i as usize]));
            (ends && t.iter().all(|i| plate(figure.colour(m.uv[*i as usize])))).then_some(2)
        }).collect();
        painted(&mut m, &which, &[steel, steel, cloth]);
    }
    let own = m.idx.len() / 3;
    joined(&mut m, gloves(h, &cloth));
    if std::env::var_os("ASSETS_COUNT").is_some() {
        let mut of: std::collections::BTreeMap<&str, usize> = std::collections::BTreeMap::new();
        bones.iter().for_each(|b| *of.entry(b.map_or("cloth", |b| h.skeleton.bones[b].name.as_str())).or_default() += 1);
        eprintln!("{id}: places on {of:?}");
        eprintln!("{id}: tied to plates they are no part of: {tied:.3?}; {streaks} triangles with a light between two bones made plain");
        eprintln!("{id}: {} triangles, {own} without gloves, {} points, {turned} turned, {drawn} drawn together, {plain} made plain, {more} more in the soles, shins up to {:.0} mm wider, plates {grey:.2}, cloth {black:.2}", m.idx.len() / 3, m.pos.len(), wider * 1e3);
    }
    let mat = Mat::register(Mat { name: format!("scan_{id}"), tint: TINT[usize::from(woman)], ..Mat::get(figure.mat).clone() });
    lit(b, &m, &lamps);
    b.mat_id(mat).add_raw(used(&m));
}

/// Halves every edge over `long` whose middle is where `there` says, on both of its sides, the picture as it was.
/// Says how many triangles that made.
fn split(m: &mut MeshData, long: f32, there: &dyn Fn(Vec3) -> bool) -> usize {
    let first = m.idx.len() / 3;
    for _ in 0..12 {
        let mut idx = Vec::with_capacity(m.idx.len());
        for t in std::mem::take(&mut m.idx).as_chunks::<3>().0 {
            let p = t.map(|i| m.pos[i as usize]);
            let far = |k: usize| p[k].distance(p[(k + 1) % 3]);
            let cut = (0..3).filter(|k| far(*k) > long && there((p[*k] + p[(*k + 1) % 3]) * 0.5)).max_by(|a, b| far(*a).total_cmp(&far(*b)));
            let Some(k) = cut else {
                idx.extend(t);
                continue;
            };
            let (a, b, c) = (t[k], t[(k + 1) % 3], t[(k + 2) % 3]);
            let (i, j) = (a as usize, b as usize);
            m.skin.push(m.skin[if m.pos[i].to_array() < m.pos[j].to_array() { i } else { j }]);
            let half = m.push((m.pos[i] + m.pos[j]) * 0.5, (m.nrm[i] + m.nrm[j]).normalize_or(m.nrm[i]), (m.uv[i] + m.uv[j]) * 0.5);
            idx.extend([a, half, c, half, b, c]);
        }
        m.idx = idx;
    }
    m.idx.len() / 3 - first
}

/// Thinned out, points of plates have shares of what was around them. Each plate above the boots goes back to one bone,
/// the one most of it hangs on; where it is grown together with the plate of another bone, point by point. Gives back
/// the places that light triangles tie to a plate they are no part of. What is around one of the `lamps` is of one
/// piece, too. His knee caps go half with the thigh and half with the shin, as a knee cap does: on the shin alone they
/// stand far off a bent knee.
fn fixed(h: &Human, m: &mut MeshData, light: &[bool], lamps: &[(Vec3, Vec3)]) -> Vec<Vec3> {
    let (mut tied, mut caps) = (Vec::new(), Vec::new());
    let mut ids: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| { let n = ids.len(); *ids.entry(p.to_array().map(f32::to_bits)).or_insert(n) }).collect();
    let mut at = vec![Vec3::ZERO; ids.len()];
    of.iter().zip(&m.pos).for_each(|(k, p)| at[*k] = *p);
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); ids.len()];
    let mut own = vec![[0.0f32; 256]; ids.len()];
    for t in m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|i| light[*i as usize] && m.pos[*i as usize].y > 0.17)) {
        let ([a, b, c], k) = (t.map(|i| m.pos[i as usize]), t.map(|i| of[i as usize]));
        let area = (b - a).cross(c - a).length();
        for n in 0..3 {
            around[k[n]].extend([k[(n + 1) % 3], k[(n + 2) % 3]]);
            let s = m.skin[t[n] as usize];
            (0..4).for_each(|w| own[k[n]][usize::from(s.bones[w])] += f32::from(s.weights[w]) * area);
        }
    }
    let best = |all: &[f32; 256]| (0..256).max_by(|a, b| all[*a].total_cmp(&all[*b])).expect("256 bones");
    let mut bone: Vec<Option<usize>> = around.iter().zip(&own).map(|(a, own)| (!a.is_empty()).then(|| best(own))).collect();
    let mut seen = vec![false; ids.len()];
    for first in 0..ids.len() {
        if around[first].is_empty() || std::mem::replace(&mut seen[first], true) {
            continue;
        }
        let (mut part, mut next, mut sum) = (vec![first], 0, [0.0f32; 256]);
        while next < part.len() {
            sum.iter_mut().zip(&own[part[next]]).for_each(|(s, o)| *s += o);
            for &n in &around[part[next]] {
                if !std::mem::replace(&mut seen[n], true) {
                    part.push(n);
                }
            }
            next += 1;
        }
        let most = best(&sum);
        // His caps lie in front of the joint and above it, one of them grown together with a strut beside it
        let cap = |p: Vec3| {
            let d = p.with_x(p.x.abs()) - joint(h, "lower_leg_r");
            std::ptr::eq(h, &CAST.survivor) && d.x.abs() < 0.072 && (-0.012..0.145).contains(&d.y) && d.z < -0.005
        };
        caps.extend(part.iter().copied().filter(|k| cap(at[*k])));
        if sum[most] > 0.7 * sum.iter().sum::<f32>() {
            // Not a place of the cloth high over the joint that a long triangle ties to the plate: as the joint bends it
            // would come through the plate in front of it
            let start = joint(h, &h.skeleton.bones[most].name);
            let strange = |k: usize| own[k][most] < 0.1 * own[k].iter().sum::<f32>() && at[k].y > start.y + 0.2;
            for k in part {
                if strange(k) { tied.push(at[k]) } else { bone[k] = Some(most) }
            }
        }
    }
    // At the knees alone: at the hips it would tie the thigh plate to the trunk
    let knee = joint(h, "lower_leg_r").y;
    for (lamp, _) in lamps.iter().filter(|l| (l.0.y - knee).abs() < 0.15) {
        let near = |p: Vec3| p.distance(*lamp) < 0.03;
        let mut sum = [0.0f32; 256];
        m.skin.iter().zip(&of).filter(|p| near(at[*p.1])).for_each(|(s, _)| (0..4).for_each(|w| sum[usize::from(s.bones[w])] += f32::from(s.weights[w])));
        (0..at.len()).filter(|k| near(at[*k])).for_each(|k| bone[k] = Some(best(&sum)));
    }
    for (s, k) in m.skin.iter_mut().zip(&of) {
        if let Some(b) = bone[*k] {
            *s = Skin { bones: [b as u8, 0, 0, 0], weights: [255, 0, 0, 0] };
        }
    }
    let caps: HashSet<usize> = caps.into_iter().collect();
    for ((s, _), p) in m.skin.iter_mut().zip(&of).zip(&m.pos).filter(|p| caps.contains(p.0.1)) {
        let [thigh, shin] = ["upper_leg", "lower_leg"].map(|n| h.skeleton.find(&format!("{n}_{}", if p.x > 0.0 { "r" } else { "l" })) as u8);
        *s = Skin { bones: [thigh, shin, 0, 0], weights: [128, 127, 0, 0] };
    }
    tied
}

/// Our own shins are drawn under a suit, too (the game has them, the hands and the neck in one part), and the
/// figure's may be thinner. So its legs are widened from the ankle to below the knee: cell by cell around the leg as
/// much as its plates (`light`, point by point) lack there, evened. Under them our own shins get a black skin off the
/// square `cloth`, which bends as they do. Says how much wider the legs are.
fn around_shin(h: &Human, m: &mut MeshData, light: &[bool], cloth: &[Vec2; 3]) -> f32 {
    const AROUND: usize = 16;
    const HIGH: f32 = 0.02;
    const ROWS: usize = 24;
    /// Off our skin
    const CLEAR: f32 = 0.008;
    // As the game draws it
    let (who, skin) = if std::ptr::eq(h, CAST.woman()) { ("char_woman_0_0", "skin_woman_") } else { ("char_man_0_0", "skin_man_") };
    let mut body = B::new(who);
    assert!(crate::models::chars::build(&mut body, who), "no {who}");
    let mut ours = body.finish(who).parts.into_iter().find(|p| Mat::get(p.mat).name.starts_with(skin)).expect("skin").mesh;
    // Without soles and toes
    let shin = |i: &u32| (0.025..0.5).contains(&ours.pos[*i as usize].y) && ours.pos[*i as usize].z > -0.1;
    ours.idx = ours.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(shin)).flatten().copied().collect();
    let line = [false, true].map(|r| ["lower_leg", "foot"].map(|n| joint(h, &format!("{n}_{}", if r { "r" } else { "l" }))));
    let from = |p: Vec3| {
        let [knee, foot] = line[usize::from(p.x > 0.0)];
        (p - foot.lerp(knee, (p.y - foot.y) / (knee.y - foot.y))).with_y(0.0)
    };
    let cell = |p: Vec3| {
        let (d, y) = (from(p), (p.y / HIGH) as usize);
        let c = ((d.z.atan2(d.x) / TAU + 1.0) * AROUND as f32) as usize % AROUND;
        (y < ROWS).then_some((usize::from(p.x > 0.0) * ROWS + y) * AROUND + c)
    };
    let mut skin = vec![0.0f32; 2 * ROWS * AROUND];
    for t in ours.idx.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| ours.pos[i as usize]);
        for (u, v) in (0..=8).flat_map(|i| (0..=8 - i).map(move |j| (i as f32 / 8.0, j as f32 / 8.0))) {
            let p = a + (b - a) * u + (c - a) * v;
            if let Some(k) = cell(p) {
                skin[k] = skin[k].max(from(p).length());
            }
        }
    }
    let near = |of: &[f32], i: usize| -> [f32; 9] {
        let (s, r, c) = (i / AROUND / ROWS, i / AROUND % ROWS, i % AROUND);
        std::array::from_fn(|k| of[(s * ROWS + (r + k / 3).saturating_sub(1).min(ROWS - 1)) * AROUND + (c + AROUND + k % 3 - 1) % AROUND])
    };
    let reach: Vec<f32> = (0..skin.len()).map(|k| if skin[k] > 0.0 { skin[k] } else { near(&skin, k).into_iter().fold(0.0, f32::max) }).collect();
    // How much of the plates lies too deep, the middles of their triangles and their edges, too
    let mut lack = vec![0.0f32; reach.len()];
    for t in m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|i| light[*i as usize])) {
        let ([a, b, c], n) = (t.map(|i| m.pos[i as usize]), middle(m, t).1);
        for p in [(a + b + c) / 3.0, a, b, c, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5] {
            let (Some(k), d) = (cell(p), from(p)) else { continue };
            let less = reach[k] + CLEAR - d.length();
            if p.y > 0.11 && p.y < 0.41 && n.dot(d.normalize_or_zero()) > 0.4 && less < 0.035 {
                lack[k] = lack[k].max(less);
            }
        }
    }
    for _ in 0..2 {
        lack =(0..lack.len()).map(|i| near(&lack, i).into_iter().fold(0.0, f32::max)).collect();
    }
    for _ in 0..2 {
        lack = (0..lack.len()).map(|i| near(&lack, i).iter().sum::<f32>() / 9.0).collect();
    }
    let mut most = 0.0f32;
    for p in &mut m.pos {
        let d = from(*p);
        if p.y > 0.47 || p.y < 0.07 || d.length() > 0.2 {
            continue;
        }
        let (r, c) = ((p.y / HIGH - 0.5).max(0.0), (d.z.atan2(d.x) / TAU + 1.0) * AROUND as f32 - 0.5);
        let row = |r: usize| {
            let at = |c: usize| lack[(usize::from(p.x > 0.0) * ROWS + r.min(ROWS - 1)) * AROUND + c % AROUND];
            at(c as usize) * (1.0 - c.fract()) + at(c as usize + 1) * c.fract()
        };
        let by = (row(r as usize) * (1.0 - r.fract()) + row(r as usize + 1) * r.fract()) * super::smooth(0.07, 0.11, p.y) * super::smooth(0.47, 0.41, p.y);
        most = most.max(by);
        *p += d.normalize_or_zero() * by;
    }
    // The same skin once more in black, for where the cloth is thinner: each triangle off its own face, as our skin
    // has folds there that no smooth stocking covers
    let there = |v: f32| ((v / 0.03).rem_euclid(2.0) - 1.0).abs() - 0.5;
    let mut black = MeshData::default();
    for t in ours.idx.as_chunks::<3>().0 {
        let (at, n) = middle(&ours, t);
        for k in 0..3 {
            let [i, a, b] = [0, 1, 2].map(|j| t[(k + j) % 3] as usize);
            // Every edge out by as much, a thin triangle's, too: over a ridge the pieces stand apart, and our skin
            // showed there as a thin line
            let (u, v) = ((ours.pos[i] - ours.pos[a]).normalize_or_zero(), (ours.pos[i] - ours.pos[b]).normalize_or_zero());
            let wider = (u + v) * (0.0018 / u.cross(v).length().max(0.2));
            let p = at + (ours.pos[i] - at) * 1.1 + wider + n * 0.003;
            black.skin.push(ours.skin[i]);
            let new = black.push(p, ours.nrm[i], cloth[0] + (cloth[1] * there(p.x + p.z) + cloth[2] * there(p.y)) * 0.03);
            black.idx.push(new);
        }
    }
    joined(m, black);
    most
}

/// The middle of a triangle and the way it looks.
fn middle(m: &MeshData, t: &[u32; 3]) -> (Vec3, Vec3) {
    let [a, b, c] = t.map(|i| m.pos[i as usize]);
    ((a + b + c) / 3.0, (b - a).cross(c - a).normalize_or(Vec3::Y))
}

/// The triangle of `full` that is nearest to a place and looks about the same way: a plate has an inner side, too.
fn closest(full: &MeshData, at: Vec3, n: Vec3) -> usize {
    const SPOTS: [Vec3; 7] = [vec3(0.34, 0.33, 0.33), vec3(0.8, 0.1, 0.1), vec3(0.1, 0.8, 0.1), vec3(0.1, 0.1, 0.8), vec3(0.46, 0.46, 0.08), vec3(0.08, 0.46, 0.46), vec3(0.46, 0.08, 0.46)];
    let far = |t: &[u32; 3]| {
        let [a, b, c] = t.map(|i| full.pos[i as usize]);
        let off = SPOTS.iter().map(|s| (a * s.x + b * s.y + c * s.z).distance_squared(at)).fold(f32::MAX, f32::min);
        let turned = 1.0 - (b - a).cross(c - a).normalize_or_zero().dot(n);
        off + (turned * 0.02).powi(2)
    };
    let all = full.idx.as_chunks::<3>().0.iter().enumerate().map(|(i, t)| (far(t), i));
    all.min_by(|a, b| a.0.total_cmp(&b.0)).expect("a figure").1
}

/// Thinned out, a triangle may have its corners in two islands of the picture and shows what lies between them. Such
/// a one gets the picture of the triangle of the figure that lay there, which goes on over all of it.
fn redrawn(figure: &Figure, sheets: &Sheets, m: &mut MeshData) {
    let full = figure.skin();
    let mut test = m.clone();
    sheets.one_each(&mut test);
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let new: Vec<Option<[Vec2; 3]>> = tris.par_iter().zip(test.idx.as_chunks::<3>().0).map(|(t, was)| {
        if (0..3).all(|c| m.uv[t[c] as usize] == test.uv[was[c] as usize]) {
            return None;
        }
        let (at, n) = middle(m, t);
        let from = full.idx.as_chunks::<3>().0[closest(full, at, n)];
        let ([p, q, r], [a, b, c]) = (from.map(|i| full.pos[i as usize]), from.map(|i| full.uv[i as usize]));
        let (e1, e2) = (q - p, r - p);
        let (d11, d12, d22) = (e1.dot(e1), e1.dot(e2), e2.dot(e2));
        let det = d11 * d22 - d12 * d12;
        (det > 1e-13).then(|| t.map(|i| {
            let d = m.pos[i as usize] - p;
            let (x, y) = (d.dot(e1), d.dot(e2));
            a + (b - a) * ((x * d22 - y * d12) / det) + (c - a) * ((y * d11 - x * d12) / det)
        }))
    }).collect();
    for (k, uv) in new.iter().enumerate().filter_map(|(k, uv)| Some((k, (*uv)?))) {
        for c in 0..3 {
            let i = tris[k][c] as usize;
            m.idx[3 * k + c] = m.push(m.pos[i], m.nrm[i], uv[c]);
            m.skin.push(m.skin[i]);
        }
    }
    *m = used(m);
}

/// Where a light of the figure is on our body, and which way it looks: `at` is where it stood, and `stood` where the
/// middle of each triangle did.
fn lamp(figure: &Figure, stood: &[Vec3], at: Vec3) -> (Vec3, Vec3) {
    let m = figure.skin();
    let tris = m.idx.as_chunks::<3>().0;
    let near = (0..tris.len()).min_by(|a, b| stood[*a].distance_squared(at).total_cmp(&stood[*b].distance_squared(at))).expect("a figure");
    let normal = |i: usize| {
        let [p, q, r] = tris[i].map(|v| m.pos[v as usize]);
        (q - p).cross(r - p)
    };
    let (mut to, mut out, mut all) = (Vec3::ZERO, Vec3::ZERO, 1e-12);
    for i in (0..tris.len()).filter(|i| stood[*i].distance(stood[near]) < 0.02 && normal(*i).dot(normal(near)) > 0.0) {
        let (n, mid) = (normal(i), tris[i].iter().map(|v| m.pos[*v as usize]).sum::<Vec3>() / 3.0);
        (to, out, all) = (to + mid * n.length(), out + n, all + n.length());
    }
    (to / all, out.normalize_or(Vec3::X))
}

/// A glowing disc on each light, on the bone of what it lies on.
fn lit(b: &mut B, m: &MeshData, lamps: &[(Vec3, Vec3)]) {
    const ROUND: f32 = 0.013;
    const SIDES: u32 = 12;
    let mut all = MeshData::default();
    for &(at, out) in lamps {
        let side = out.any_orthonormal_vector();
        let up = out.cross(side);
        // Over the highest of what lies under it
        let hits = (0..7).filter_map(|k| {
            let (sin, cos) = (k as f32 * TAU / 6.0).sin_cos();
            let from = at + (side * cos + up * sin) * if k == 6 { 0.0 } else { ROUND * 0.8 } - out * 0.01;
            outermost(m, from, out).filter(|p| (p.0 - from).dot(out) < 0.03)
        }).collect::<Vec<_>>();
        let Some(hang) = hits.last().map(|p| p.1) else { continue };
        let high = hits.iter().map(|p| (p.0 - at).dot(out)).fold(f32::MIN, f32::max);
        let most = (0..4).max_by_key(|k| hang.weights[*k]).expect("four");
        let on = at + out * (high + 0.0015);
        let first = all.pos.len() as u32;
        let ring = |all: &mut MeshData, deep: f32, round: f32, lean: f32| (0..SIDES).for_each(|k| {
            let (sin, cos) = (k as f32 * TAU / SIDES as f32).sin_cos();
            let way = side * cos + up * sin;
            all.push(on + way * round - out * deep, (out + way * lean).normalize(), Vec2::new(cos, sin) * 0.02);
        });
        all.push(on, out, Vec2::ZERO);
        ring(&mut all, 0.0, ROUND * 0.85, 0.3);
        ring(&mut all, 0.008, ROUND, 3.0);
        for k in 0..SIDES {
            let (a, b) = (first + 1 + k, first + 1 + (k + 1) % SIDES);
            all.idx.extend([first, a, b, a, a + SIDES, b, b, a + SIDES, b + SIDES]);
        }
        all.skin.resize(all.pos.len(), Skin { bones: [hang.bones[most], 0, 0, 0], weights: [255, 0, 0, 0] });
    }
    b.mat("glow_cyan").add_raw(all);
}
