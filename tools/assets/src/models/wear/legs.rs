//! Trousers off made figures (assets/MADE.md): belt and legs of a figure that wears them tucked into tall boots.
//! Where they begin and end is measured on the figure. They come in place of the made body's own trousers: they
//! are laid on those, close around its shirt above and go down onto the shafts of its boots.

use std::collections::HashMap;
use std::f32::consts::TAU;

use glam::Vec3;
use rayon::prelude::*;

use super::vest::{feel, nearer};
use super::{BOOTS, CAST, ON, SHIRT, TROUSERS, Under, Wearing, coat_cloth, joint, lifted, made_under, smooth};
use crate::body::{Clothes, Cut, Figure, Fit, Patch};
use crate::human::Human;
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};

/// The trousers that can be made, by the names of their models; her figures have `_w` after them. A look without
/// a figure in the made set is the hand-built pair in that look's materials.
pub const MADE: [&str; 3] = ["wear_trousers", "wear_trousers-fiber", "wear_trousers-hide"];
/// How many triangles made trousers may have.
pub const MADE_TROUSERS: usize = 4000;
/// How far above the ankle joints a leg ends: on the shaft of the made body's boots, as the hand-built legs do.
const END: f32 = 0.08;
/// How far the belt reaches up over the hem of the made shirt, which is tucked into it.
const LAP: f32 = 0.02;
/// The most that the cloth stands off the made body's own clothes: above the knees, where a made coat's skirt
/// and a made vest's hem lie 1 cm off those; on the shins; and at the leg's end, which goes into worn boots.
const THICK: [f32; 3] = [0.007, 0.02, 0.012];
/// Figures whose cloth came out in another colour than was asked for, his and hers: the picture in grey, times
/// what gives the cloth of the thighs this colour. His fibre came out pinkish, hers khaki like the body's own:
/// both are a pale straw, a little lighter than the fibre tunic.
const DYED: [(&str, [f32; 3]); 1] = [("wear_trousers-fiber", [0.72, 0.61, 0.46])];

/// The trousers off the made figure `id`: from the top of its belt, which comes to lie around the hem of the made
/// shirt, down to where its legs go into its boots, and from there on in the same cloth to the made boots.
pub fn made_trousers(b: &mut B, h: &Human, id: &str) {
    let woman = std::ptr::eq(h, CAST.woman());
    // All of the figure's skin: nothing is worn under trousers, and a fold's valley left out is a hole
    let figure = Figure::all(id, h, Fit { under: Some(if woman { "char_woman" } else { "char_man" }), whole: false, skirt: false });
    let patches = figure.patches();
    let (hip, knee, ankle) = (joint(h, "upper_leg_r"), joint(h, "lower_leg_r"), joint(h, "foot_r"));
    let (elbow, wrist) = (joint(h, "lower_arm_r"), joint(h, "hand_r"));
    let mean = |what: &str, of: &dyn Fn(&Patch) -> bool| -> Vec3 {
        let (sum, area) = patches.iter().filter(|p| of(p)).fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        assert!(area > 0.0, "{id}: the figure has no {what}");
        sum / area
    };
    let forearm = |p: Vec3| (p.with_x(p.x.abs()) - elbow).dot(wrist - elbow) / (wrist - elbow).length_squared();
    let shirt = mean("sleeves", &|p| p.region == 0 && (0.15..0.7).contains(&forearm(p.at)));
    let cloth = mean("thighs", &|p| p.region == 2 && p.at.y > knee.y + 0.08 && p.at.y < hip.y - 0.12);
    let shaft = mean("boots", &|p| p.region >= 3 && p.at.y > ankle.y && p.at.y < ankle.y + 0.08);
    // One triangle tells little: rings of 2 cm, as the vests' hem is found
    let ring = |y: f32, of: &dyn Fn(&Patch) -> bool| {
        let (sum, area) = patches.iter().filter(|p| (p.at.y - y).abs() < 0.01 && of(p)).fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        (area > 0.0).then(|| sum / area)
    };
    // Where the legs go into the boots: down from the thighs, as long as a ring is cloth
    let low = ankle.y + END;
    let mut end = (hip.y + knee.y) * 0.5;
    while end > low && ring(end - 0.005, &|p| p.region >= 2).is_some_and(|c| nearer(c, cloth, shaft)) {
        end -= 0.005;
    }
    // Well above where half a ring is boot: the cuff of a boot stands up around the leg. And not where the leg
    // still grows wider upwards by more than a fifth of the way: it puffs out over the boot, and the cloth is
    // turned over at its end (`longer`), which is a groove around the leg where the cloth goes inwards
    let around = |y: f32| {
        let c = knee.lerp(ankle, (knee.y - y) / (knee.y - ankle.y));
        let ring = patches.iter().filter(|p| p.region >= 2 && (p.at.y - y).abs() < 0.01);
        let (sum, area) = ring.fold((0.0, 0.0), |(s, a), p| (s + (p.at.x.abs() - c.x).hypot(p.at.z - c.z) * p.area, a + p.area));
        sum / f32::max(area, 1e-9)
    };
    let end = if end > low { (0..12).map(|i| end + 0.025 + i as f32 * 0.005).find(|y| around(y + 0.01) - around(*y) < 0.002).unwrap_or(end + 0.085) } else { low };
    // The top of the belt: down the front of the shirt, as long as a ring is shirt. What sticks out above the
    // belt at the back, a roll or a fold of cloth, is not asked
    let far = feel(cloth).distance(feel(shirt));
    let front = |p: &Patch| (p.region == 1 || p.region == 2) && p.at.z < hip.z;
    let mut top = joint(h, "spine").y + 0.12;
    while top > hip.y && ring(top - 0.005, &front).is_none_or(|c| feel(c).distance(feel(shirt)) < 0.4 * far) {
        top -= 0.005;
    }
    assert!(top > hip.y + 0.02 && end < knee.y + 0.05, "{id}: no trousers, from {top} m down to {end}; hips at {}, knees at {}", hip.y, knee.y);
    let belt = ring(top - 0.02, &front).unwrap_or(cloth);
    let body = super::super::chars::made_player(woman).expect("the body under the figure");
    let under = {
        let _all = Wearing(ON.replace(SHIRT | TROUSERS | BOOTS));
        made_under(h).expect("the body's clothes")
    };
    let (axis, crotch) = (hip.with_x(0.0), hip.y - 0.08);
    // All of it in one length of the cloth above the end: shorter lengths, laid there and back, are each cut out
    // of the triangles and take half of what the piece may have
    let fold = end - low;
    let piece = |triangles: usize| {
        // The figure's shirt hangs over its belt in places
        let keep = |region: usize, p: Vec3, c: Vec3| region != 0 && p.y < top + 0.03 && !(p.y > top - 0.06 && nearer(c, shirt, cloth) && nearer(c, shirt, belt));
        let mut m = figure.cut(&Cut { triangles, low: end, turned: false, mended: true }, &keep);
        crate::body::topped(&mut m, top);
        let grow = belted(&mut m, &body.shirt, axis, crotch);
        let own = m.idx.len() / 3;
        longer(h, &mut m, body, under, [end, low, fold]);
        (m, own, grow)
    };
    // What the legs get below takes from what the cut may have
    let mut ask = MADE_TROUSERS * 4 / 5;
    let (mut m, mut own, mut grow) = piece(ask);
    for _ in 0..5 {
        let all = m.idx.len() / 3;
        if all <= MADE_TROUSERS && all >= MADE_TROUSERS * 17 / 20 {
            break;
        }
        ask = ask * MADE_TROUSERS / all * 19 / 20;
        (m, own, grow) = piece(ask);
    }
    let all = m.idx.len() / 3;
    assert!(all <= MADE_TROUSERS, "{id}: {all} triangles");
    let laid = {
        // On the made body's own clothes, not thicker than a coat or boots over them allow
        let _all = Wearing(ON.replace(SHIRT | TROUSERS | BOOTS));
        let most = |y: f32| {
            let shin = smooth(knee.y + 0.02, knee.y - 0.06, y);
            THICK[0] + shin * (THICK[2] - THICK[0] + (THICK[1] - THICK[2]) * smooth(ankle.y + 0.12, ankle.y + 0.2, y))
        };
        let laid = pressed(under, &mut m, &most);
        lifted(h, &mut m, 0.003, 0.03);
        laid
    };
    // What shows its back after all that is turned to the outside
    let back: Vec<bool> = m.idx.as_chunks::<3>().0.iter().map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        (b - a).cross(c - a).dot(t.iter().map(|&i| m.nrm[i as usize]).sum::<Vec3>()) < 0.0
    }).collect();
    let turned = back.iter().filter(|b| **b).count();
    for (t, _) in m.idx.as_chunks_mut::<3>().0.iter_mut().zip(back).filter(|t| t.1) {
        t.swap(1, 2);
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {all} triangles, {} of them below the figure's legs, {turned} turned to the outside, {} points", all - own, m.pos.len());
        eprintln!("{id}: belt top at {top:.3} m, to the shirt's hem x {:.2} to {:.2} from {crotch:.3}; legs end at {end:.3}, go on to {low:.3} in folds of {fold:.2}; knees at {:.3}", grow[0], grow[1], knee.y);
        eprintln!("{id}: {} places laid down, by {:.3} m at most", laid.0, laid.1);
        eprintln!("{id}: shirt {shirt:.2}, cloth {cloth:.2}, belt {belt:.2}, boots {shaft:.2}");
    }
    b.mat_id(legs_cloth(id, figure.mat, cloth)).add_raw(m);
}

/// The material of the made trousers `id`, from the material `of` their file: named like a scan as the coat's is
/// (`coat_cloth`), and dyed if they are in `DYED`, so that cloth of the colour `cloth` comes out as asked.
fn legs_cloth(id: &str, of: MatId, cloth: Vec3) -> MatId {
    let Some((_, to)) = DYED.iter().find(|d| d.0 == id.trim_end_matches("_w")) else {
        return coat_cloth(id, of, None);
    };
    // The picture is made grey as light is counted, and the tint is light, too
    let light = |c: f32| c.powf(2.2);
    let grey = light(cloth.x) * 0.2126 + light(cloth.y) * 0.7152 + light(cloth.z) * 0.0722;
    let made = Mat::get(of);
    let base = made.base.as_ref().map(|key| format!("{}#d100", key.split('#').next().unwrap_or(key)));
    Mat::register(Mat { name: format!("scan_{id}"), base, tint: to.map(|c| light(c) / grey), ..made.clone() })
}

/// Brings the top of the piece, its belt, up around the hem of the made `shirt`, direction by direction around
/// `axis`: neither is level, and where the belt stays below the hem one sees the strip that hangs under it
/// (`body::hem`), or through. Heights above `crotch` are stretched; the least and the most stretch come back.
fn belted(m: &mut MeshData, shirt: &MeshData, axis: Vec3, crotch: f32) -> [f32; 2] {
    const AROUND: usize = 24;
    let turn = |p: Vec3| ((p.x - axis.x).atan2(p.z - axis.z) / TAU).rem_euclid(1.0) * AROUND as f32;
    // A notch in a rim or a scrap under it is not the rim: no further than 2 cm from the middle one, and evened
    let even = |mut at: [f32; AROUND]| -> [f32; AROUND] {
        let mut all: Vec<f32> = at.iter().copied().filter(|v| v.is_finite()).collect();
        all.sort_by(f32::total_cmp);
        let mid = all.get(all.len() / 2).copied().unwrap_or(crotch + 0.2);
        at.iter_mut().for_each(|v| *v = if v.is_finite() { v.clamp(mid - 0.02, mid + 0.02) } else { mid });
        std::array::from_fn(|i| (at[(i + AROUND - 1) % AROUND] + 2.0 * at[i] + at[(i + 1) % AROUND]) / 4.0)
    };
    let (mut top, mut hem) = ([f32::NEG_INFINITY; AROUND], [f32::INFINITY; AROUND]);
    for p in &m.pos {
        let at = &mut top[turn(*p) as usize % AROUND];
        *at = at.max(p.y);
    }
    for p in shirt.pos.iter().filter(|p| p.x.abs() < 0.2) {
        let at = &mut hem[turn(*p) as usize % AROUND];
        *at = at.min(p.y);
    }
    let (top, hem) = (even(top), even(hem));
    let mut grow = [f32::INFINITY, 0.0];
    for p in m.pos.iter_mut().filter(|p| p.y > crotch) {
        // Between the middles of the directions
        let c = turn(*p) - 0.5 + AROUND as f32;
        let (i, f) = (c as usize, c.fract());
        let of = |at: &[f32; AROUND]| at[i % AROUND] * (1.0 - f) + at[(i + 1) % AROUND] * f;
        let by = (of(&hem) + 0.015 + LAP - crotch) / (of(&top) - crotch);
        grow = [grow[0].min(by), grow[1].max(by)];
        p.y = crotch + (p.y - crotch) * by;
    }
    grow
}

/// Continues the legs from where the figure's go into its boots down to the made boots; `span` is the height of
/// that end, the height to reach and how much cloth is taken at a time. The cloth above the end is laid below it
/// once more, turned over at the end so that its picture goes on without a seam, and turned back and over again
/// until it is long enough. It lies along the bones of the leg, as wide as the made body's own leg is there
/// against where the cloth came from, and hangs on the bones that this one hangs on.
fn longer(h: &Human, m: &mut MeshData, body: &Clothes, under: &Under, span: [f32; 3]) {
    const ON_IT: f32 = 1e-4;
    let [end, low, fold] = span;
    if end - low < 0.005 {
        return;
    }
    let bones: [[Vec3; 3]; 2] = ["l", "r"].map(|s| ["upper_leg", "lower_leg", "foot"].map(|b| joint(h, &format!("{b}_{s}"))));
    // The middle of a leg at a height: of the thigh above the knee, of the shin below it
    let middle = |x: f32, y: f32| {
        let [hip, knee, ankle] = bones[usize::from(x > 0.0)];
        let (a, b) = if y > knee.y { (hip, knee) } else { (knee, ankle) };
        a.lerp(b, (a.y - y) / (a.y - b.y))
    };
    // How far the made body's own leg is from that middle, all around
    let wide = |x: f32, y: f32| {
        let c = middle(x, y);
        let ring = under.pos.iter().filter(|p| (p.x > 0.0) == (x > 0.0) && (p.y - y).abs() < 0.012);
        let (sum, n) = ring.fold((0.0f32, 0.0f32), |(s, n), p| (s + (p.x - c.x).hypot(p.z - c.z), n + 1.0));
        (sum / n.max(1.0)).max(0.02)
    };
    let held = |p: Vec3| {
        let all = [&body.trousers, &body.boots].into_iter().flat_map(|c| c.pos.iter().zip(&c.skin));
        *all.min_by(|a, b| a.0.distance_squared(p).total_cmp(&b.0.distance_squared(p))).expect("legs").1
    };
    // Whole lengths of cloth, and of the last one what is still needed: cut out straight
    let layers = ((end - low) / fold - ON_IT).ceil().max(1.0) as usize;
    let rest = end - low - (layers - 1) as f32 * fold;
    let last = if (layers - 1) % 2 == 0 { 0.0..rest } else { fold - rest..fold };
    crate::body::scored(m, end + fold);
    if rest < fold - ON_IT {
        crate::body::scored(m, end + if last.start > 0.0 { last.start } else { last.end });
    }
    let up = |y: f32| y - end;
    let band: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| up(m.pos[i as usize].y) < fold + ON_IT)).copied().collect();
    for layer in 0..layers {
        let (from, over) = (end - layer as f32 * fold, layer % 2 == 0);
        let mut twin: HashMap<u32, u32> = HashMap::new();
        for t in &band {
            if layer + 1 == layers && !t.iter().all(|&i| (last.start - ON_IT..last.end + ON_IT).contains(&up(m.pos[i as usize].y))) {
                continue;
            }
            let [a, b, c]: [u32; 3] = std::array::from_fn(|k| {
                let (i, p) = (t[k], m.pos[t[k] as usize]);
                // The rim itself is where the cloth is turned over first
                if layer == 0 && up(p.y) < ON_IT {
                    return i;
                }
                *twin.entry(i).or_insert_with(|| {
                    let y = (if over { from - up(p.y) } else { from - fold + up(p.y) }).max(low);
                    let (was, is, by) = (middle(p.x, p.y), middle(p.x, y), wide(p.x, y) / wide(p.x, p.y));
                    let (at, n) = (Vec3::new(is.x + (p.x - was.x) * by, y, is.z + (p.z - was.z) * by), m.nrm[i as usize]);
                    m.skin.push(held(at));
                    m.push(at, if over { n.with_y(-n.y) } else { n }, m.uv[i as usize])
                })
            });
            m.idx.extend(if over { [a, c, b] } else { [a, b, c] });
        }
    }
}

/// Lays cloth down that stands further off the clothes `under` than `most` allows at its height: thick cloth
/// comes through what is worn over it, and does not go into a boot. The cloth around a place that is laid down
/// goes with it, less and less: laid down point by point its folds crumple. How many places, and the furthest.
fn pressed(under: &Under, m: &mut MeshData, most: &(dyn Fn(f32) -> f32 + Sync)) -> (usize, f32) {
    let need: Vec<Vec3> = m.pos.par_iter().map(|p| {
        let k = (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(*p).total_cmp(&under.pos[b].distance_squared(*p))).expect("clothes");
        let high = (*p - under.pos[k]).dot(under.nrm[k]);
        if under.pos[k].distance(*p) < 0.1 && high > most(p.y) { under.nrm[k] * (most(p.y) - high) } else { Vec3::ZERO }
    }).collect();
    // The same place of the picture's seams goes the same way
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| {
        let next = places.len();
        *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    let mut want = vec![Vec3::ZERO; places.len()];
    for (&k, by) in of.iter().zip(&need) {
        if by.length_squared() > want[k].length_squared() {
            want[k] = *by;
        }
    }
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); places.len()];
    for t in m.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if a != b {
                around[a].push(b);
                around[b].push(a);
            }
        }
    }
    let mut by = want.clone();
    for _ in 0..4 {
        by = (0..by.len()).map(|k| {
            let mean = (by[k] + around[k].iter().map(|&n| by[n]).sum::<Vec3>()) / (around[k].len() + 1) as f32;
            let way = want[k].normalize_or_zero();
            mean + way * (want[k].length() - mean.dot(way)).max(0.0)
        }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p += by[k]);
    (want.iter().filter(|w| **w != Vec3::ZERO).count(), want.iter().map(|w| w.length()).fold(0.0, f32::max))
}
