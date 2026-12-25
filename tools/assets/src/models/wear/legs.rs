//! Trousers off made figures (assets/MADE.md): belt and legs of a figure that wears them tucked into tall boots.
//! Where they begin and end is measured on the figure. They come in place of the made body's own trousers: they
//! are laid on those, close around its shirt above and go down onto the shafts of its boots in plain cloth.

use std::collections::HashMap;
use std::f32::consts::TAU;

use glam::{Vec2, Vec3};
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
/// The side of the square of plain cloth that the legs below the figure's are made of (`longer`).
const TILE: f32 = 0.04;
/// Figures whose cloth came out in another colour than was asked for, his and hers: the picture in grey, times
/// what gives the cloth of the thighs this colour. His fibre came out pinkish, hers khaki like the body's own:
/// both are a pale straw, a little lighter than the fibre tunic.
const DYED: [(&str, [f32; 3]); 1] = [("wear_trousers-fiber", [0.72, 0.61, 0.46])];

/// The trousers off the made figure `id`: from the top of its belt, which comes to lie around the hem of the made
/// shirt, down to where its legs go into its boots, and from there on in plain cloth to the made boots.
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
    let thigh = |p: &Patch| p.region == 2 && p.at.y > knee.y + 0.08 && p.at.y < hip.y - 0.12;
    let cloth = mean("thighs", &thigh);
    // And what most of the cloth is like: patches and shadows make the mean darker than that
    let usual = Vec3::from_array(std::array::from_fn(|k| {
        let mut all: Vec<f32> = patches.iter().filter(|p| thigh(p)).map(|p| p.colour[k]).collect();
        all.sort_by(f32::total_cmp);
        all[all.len() / 2]
    }));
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
    // still grows wider upwards by more than a fifth of the way: there it puffs out over the boot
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
    let piece = |triangles: usize| {
        let keep = |region: usize, p: Vec3, _: Vec3| region != 0 && p.y < top + 0.03;
        let mut m = figure.cut(&Cut { triangles, low: end, turned: false, mended: true }, &keep);
        crate::body::topped(&mut m, top);
        let was = torn(&m, end + 0.02, crotch).0;
        // The figure's shirt hangs over its belt in places: a hole there if it is left out, so it is belt
        let over = |p: &Patch| p.at.y > top - 0.06 && nearer(p.colour, shirt, cloth) && nearer(p.colour, shirt, belt);
        let belts = strapped(&figure, &mut m, &over, &|p| p.at.y > top - 0.04 && nearer(p.colour, belt, shirt));
        // And nothing else of the figure shows in the cloth: no sliver of its shirt, its skin or its boots
        let may = crate::body::islands(&figure, &|p| p.region != 0 && p.at.y > end - 0.02 && p.at.y < top + 0.01 && !over(p));
        let drawn = crate::body::within(&may, &mut m);
        // All of it shows one side: no triangle is turned away from its neighbours
        let turned = crate::body::one_side(&mut m);
        let spot = plain(&figure, &may, &m, usual, [end + 0.03, crotch]);
        let grow = belted(&mut m, &body.shirt, axis, crotch);
        let own = m.idx.len() / 3;
        longer(h, &mut m, body, under, [end, low], spot);
        (m, own, grow, [was, belts, drawn, turned])
    };
    // What the legs get below takes from what the cut may have
    let mut ask = MADE_TROUSERS * 4 / 5;
    let (mut m, mut own, mut grow, mut note) = piece(ask);
    for _ in 0..5 {
        let all = m.idx.len() / 3;
        if all <= MADE_TROUSERS && all >= MADE_TROUSERS * 17 / 20 {
            break;
        }
        ask = ask * MADE_TROUSERS / all * 19 / 20;
        (m, own, grow, note) = piece(ask);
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
    let turned = note[3];
    if std::env::var_os("ASSETS_COUNT").is_some() {
        let bones = legs(h);
        let whole = MeshData { idx: m.idx[..own * 3].to_vec(), ..m.clone() };
        let (first, last) = (torn(figure.skin(), end + 0.02, crotch), torn(&whole, end + 0.02, crotch));
        let tris: Vec<[Vec3; 3]> = whole.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| whole.pos[i as usize])).filter(|t| t.iter().all(|p| p.y > end && p.y < crotch)).collect();
        let inward = tris.iter().filter(|[a, b, c]| {
            let mid = (*a + *b + *c) / 3.0;
            (*b - *a).cross(*c - *a).normalize_or_zero().dot((mid - middle(&bones, mid.x, mid.y)).normalize_or_zero()) < -0.3
        }).count();
        let long = tris.iter().filter(|[a, b, c]| a.distance(*b).max(b.distance(*c)).max(c.distance(*a)) > 0.1).count();
        eprintln!("{id}: {all} triangles, {} of them below the figure's legs, {turned} turned to the outside, {} points", all - own, m.pos.len());
        eprintln!("{id}: belt top at {top:.3} m, to the shirt's hem x {:.2} to {:.2} from {crotch:.3}; legs end at {end:.3}, go on to {low:.3}; knees at {:.3}", grow[0], grow[1], knee.y);
        eprintln!("{id}: rims in the legs: {} edges, {:.2} m in the figure; {} edges when cut, {} edges, {:.2} m at last; {} triangles of shirt made belt, {} drawn together in the picture", first.0, first.1, note[0], last.0, last.1, note[1], note[2]);
        eprintln!("{id}: of {} triangles in the legs {inward} face inwards, {long} are longer than 10 cm", tris.len());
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

/// Hips, knees and ankles: of the left leg, then of the right.
fn legs(h: &Human) -> [[Vec3; 3]; 2] {
    ["l", "r"].map(|s| ["upper_leg", "lower_leg", "foot"].map(|b| joint(h, &format!("{b}_{s}"))))
}

/// The middle of a leg at a height: of the thigh above the knee, of the shin below it.
fn middle(legs: &[[Vec3; 3]; 2], x: f32, y: f32) -> Vec3 {
    let [hip, knee, ankle] = legs[usize::from(x > 0.0)];
    let (a, b) = if y > knee.y { (hip, knee) } else { (knee, ankle) };
    a.lerp(b, (a.y - y) / (a.y - b.y))
}

/// The rims of a piece between two heights, where it should have none: how many edges, and how long together.
fn torn(m: &MeshData, from: f32, to: f32) -> (usize, f32) {
    let rims = crate::body::rims(m);
    let within = rims.iter().map(|r| [m.pos[r.0 as usize], m.pos[r.1 as usize]]).filter(|e| e.iter().all(|p| p.y > from && p.y < to));
    within.fold((0, 0.0), |(n, long), [a, b]| (n + 1, long + a.distance(b)))
}

/// Gives each triangle that `over` names the colour of the nearest one that `strap` names, all of it the same:
/// what of the figure's shirt hangs over its belt becomes belt. How many.
fn strapped(figure: &Figure, m: &mut MeshData, over: &dyn Fn(&Patch) -> bool, strap: &dyn Fn(&Patch) -> bool) -> usize {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let seen: Vec<Patch> = tris.iter().map(|t| figure.patch(m, t)).collect();
    let from: Vec<usize> = (0..tris.len()).filter(|&i| !over(&seen[i]) && strap(&seen[i])).collect();
    let (mut idx, mut made) = (Vec::with_capacity(m.idx.len()), 0);
    for (i, t) in tris.iter().enumerate() {
        let near = |&a: &usize, &b: &usize| seen[a].at.distance_squared(seen[i].at).total_cmp(&seen[b].at.distance_squared(seen[i].at));
        let Some(j) = from.iter().copied().min_by(near).filter(|_| over(&seen[i])) else {
            idx.extend(t);
            continue;
        };
        let uv = tris[j].iter().map(|&v| m.uv[v as usize]).sum::<Vec2>() / 3.0;
        for &v in t {
            let (p, n, skin) = (m.pos[v as usize], m.nrm[v as usize], m.skin[v as usize]);
            m.skin.push(skin);
            idx.push(m.push(p, n, uv));
        }
        made += 1;
    }
    m.idx = idx;
    *m = crate::mb::used(m);
    made
}

/// A square of plain cloth on the legs between two heights, `TILE` wide: one that has the colour `cloth` on the
/// whole and no patch, no seam and no shadow in it, and all of which is cloth that the piece `may` show, not
/// what fills the picture between its islands. Where its middle is in the picture, and where a metre around the
/// leg and a metre down it lead from there.
fn plain(figure: &Figure, may: &crate::body::Islands, m: &MeshData, cloth: Vec3, heights: [f32; 2]) -> [Vec2; 3] {
    let mut spots: Vec<([Vec2; 3], usize, [f32; 2])> = Vec::new();
    for t in m.idx.as_chunks::<3>().0 {
        let ([p, q, r], [a, b, c]) = (t.map(|i| m.pos[i as usize]), t.map(|i| m.uv[i as usize]));
        let (mid, n) = ((p + q + r) / 3.0, (q - p).cross(r - p).normalize_or_zero());
        let (e1, e2) = (q - p, r - p);
        let (d11, d12, d22) = (e1.dot(e1), e1.dot(e2), e2.dot(e2));
        let det = d11 * d22 - d12 * d12;
        if mid.y < heights[0] || mid.y > heights[1] || n.y.abs() > 0.7 || n == Vec3::ZERO || det < 1e-12 {
            continue;
        }
        // Where a way along the cloth leads in the picture
        let way = |d: Vec3| {
            let (x, y) = (d.dot(e1), d.dot(e2));
            (b - a) * ((x * d22 - y * d12) / det) + (c - a) * ((y * d11 - x * d12) / det)
        };
        let across = n.cross(Vec3::Y).normalize();
        let spot = [(a + b + c) / 3.0, way(across), way(n.cross(across))];
        let at = |k: usize| spot[0] + (spot[1] * ((k % 17) as f32 / 16.0 - 0.5) + spot[2] * ((k / 17) as f32 / 16.0 - 0.5)) * TILE;
        let seen: Vec<Vec3> = (0..17 * 17).map(at).filter(|uv| may.has(*uv)).map(|uv| feel(figure.colour(uv))).collect();
        let mean = seen.iter().sum::<Vec3>() / seen.len().max(1) as f32;
        let most = seen.iter().map(|c| c.distance(feel(cloth))).fold(0.0, f32::max);
        spots.push((spot, seen.len(), [mean.distance(feel(cloth)), most]));
    }
    let whole = spots.iter().map(|s| s.1).max().expect("cloth on the legs");
    spots.retain(|s| s.1 == whole);
    // The cloth's colour on the whole, and as even as the evener ones are: the smoothest one is a blur where the
    // figure's picture knew nothing, and one as most are has a quilting seam in it, which comes again in every
    // square as a zigzag
    let mut all: Vec<f32> = spots.iter().map(|s| s.2[1]).collect();
    all.sort_by(f32::total_cmp);
    let usual = all[all.len() / 4];
    let off = |s: &([Vec2; 3], usize, [f32; 2])| s.2[0] + (s.2[1] - usual).abs();
    spots.iter().min_by(|a, b| off(a).total_cmp(&off(b))).expect("one").0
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
/// that end and the height to reach. A tube around each leg of the made body, a little wider than that leg,
/// begins inside the figure's cloth, and the rim of that cloth is turned in onto it: a closed ring, whatever
/// the figure has around its boots. The tube is plain cloth, the square `plain` of the figure's picture
/// (`plain`) turned over at each of its edges, so that it goes on without a seam and no patch comes twice. It
/// hangs on the bones that the made body's legs and boots hang on there.
fn longer(h: &Human, m: &mut MeshData, body: &Clothes, under: &Under, span: [f32; 2], plain: [Vec2; 3]) {
    const AROUND: usize = 10;
    const INSIDE: f32 = 0.05;
    const OFF: f32 = 0.008;
    let [end, low] = span;
    if end - low < 0.005 {
        return;
    }
    let bones = legs(h);
    // How far the tube is from the middle of the made body's own leg, all around
    let wide = |x: f32, y: f32| {
        let c = middle(&bones, x, y);
        let ring = under.pos.iter().filter(|p| (p.x > 0.0) == (x > 0.0) && (p.y - y).abs() < 0.012);
        let (sum, n) = ring.fold((0.0f32, 0.0f32), |(s, n), p| (s + (p.x - c.x).hypot(p.z - c.z), n + 1.0));
        (sum / n.max(1.0)).max(0.02) + OFF
    };
    let held = |p: Vec3| {
        let all = [&body.trousers, &body.boots].into_iter().flat_map(|c| c.pos.iter().zip(&c.skin));
        *all.min_by(|a, b| a.0.distance_squared(p).total_cmp(&b.0.distance_squared(p))).expect("legs").1
    };
    // A triangle that shows its face the way `out`
    fn faced(m: &mut MeshData, t: [u32; 3], out: Vec3) {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        m.idx.extend(if (b - a).cross(c - a).dot(out) < 0.0 { [t[0], t[2], t[1]] } else { t });
    }
    // The rim is not level everywhere: where the figure's cloth is tucked into its boot in a fold, it ends higher
    let rim: Vec<(u32, u32)> = crate::body::rims(m).into_iter().filter(|r| m.pos[r.0 as usize].y.max(m.pos[r.1 as usize].y) < end + INSIDE - 0.01).collect();
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for (a, b) in rim {
        let [c, d] = [a, b].map(|v| {
            *inner.entry(v).or_insert_with(|| {
                let p = m.pos[v as usize];
                let mid = middle(&bones, p.x, p.y);
                let out = (p - mid).with_y(0.0);
                let at = mid + out.normalize_or(Vec3::X) * (wide(p.x, p.y) - 0.004).min(out.length());
                m.skin.push(held(at));
                m.push(at, Vec3::NEG_Y, m.uv[v as usize])
            })
        });
        // Seen from below and, into the fold between cloth and tube, from above
        for out in [Vec3::NEG_Y, Vec3::Y] {
            faced(m, [a, b, d], out);
            faced(m, [d, c, a], out);
        }
    }
    let rows = ((end + INSIDE - low) / TILE).ceil().max(1.0) as usize;
    let half = |k: usize| if k % 2 == 0 { -0.5 * TILE } else { 0.5 * TILE };
    for side in [-1.0f32, 1.0] {
        let first = m.pos.len() as u32;
        for j in 0..=rows {
            let y = (end + INSIDE - j as f32 * TILE).max(low);
            // It comes out of the leg itself: where the cloth lies closer than the tube, one would look into it
            let (c, r) = (middle(&bones, side, y), wide(side, y) - if j == 0 { OFF + 0.002 } else { 0.0 });
            for i in 0..AROUND {
                let turn = i as f32 / AROUND as f32 * TAU;
                let out = Vec3::new(turn.sin(), 0.0, turn.cos());
                m.skin.push(held(c + out * r));
                m.push(c + out * r, out, plain[0] + plain[1] * half(i) + plain[2] * half(j));
            }
        }
        let v = |i: usize, j: usize| first + (j * AROUND + i % AROUND) as u32;
        for (i, j) in (0..rows).flat_map(|j| (0..AROUND).map(move |i| (i, j))) {
            let out = m.nrm[v(i, j) as usize];
            faced(m, [v(i, j), v(i, j + 1), v(i + 1, j + 1)], out);
            faced(m, [v(i, j), v(i + 1, j + 1), v(i + 1, j)], out);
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
