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
/// after them. Without its figure in the made set such a look is what `restyle` in wear.rs makes of it.
pub const MADE: [&str; 3] = ["wear_coat-fur", "wear_coat-rain", "wear_coat-parka"];
/// The dust coat with long sleeves, his figure and hers: with it `wear_coat` is cut out of that one, and not out of
/// `wear_coat.glb`, whose sleeves are short.
pub const LONG: &str = "wear_coat_long";
pub const LONG_W: &str = "wear_coat_long_w";
/// How many triangles such a coat may have, the lining of its skirt counted.
pub const MADE_FUR: usize = 5600;

/// What one coat needs otherwise than the next; all else is measured on its figure.
#[derive(Clone, Copy)]
struct Kind {
    /// So many centimetres its hem may be below the hips, less 16 above and 2 below
    rings: usize,
    /// How far above our clothes it lies
    thick: f32,
    /// Its picture times this
    tint: [f32; 3],
    /// Painted faults: lighter than the cloth by so much and by the sum of the three colours, and darker than that
    pale: (f32, f32),
    black: f32,
    /// Light and grey on cloth that has a colour is a fault, too
    grey: bool,
    /// Its sleeves end at the figure's wrists and are drawn out to ours, and its picture stays in its islands
    long: bool,
    /// A hood lies behind the neck: what stands higher than the figure's neck there is no splinter
    hood: bool,
    /// It has an edge of light fur that is no shirt: that is in front, inside the collar
    edged: bool,
    /// Something stands off the back in the middle that is none of the coat: how high, and how far around that the
    /// cloth is laid flat and gets a clean picture
    flap: Option<(f32, f32)>,
}

impl Kind {
    fn of(id: &str) -> Self {
        let long = Self { rings: 46, thick: 0.014, tint: [1.0; 3], pale: (1.8, 1.9), black: 0.42, grey: true, long: true, hood: false, edged: false, flap: None };
        match id {
            // It came out so dark that neither pelts nor seams show in daylight
            "wear_coat-fur" | "wear_coat-fur_w" => Self { rings: 30, thick: 0.022, tint: [1.6, 1.55, 1.5], pale: (1.8, 1.33), black: 0.18, grey: false, long: false, ..long },
            // The hem is below the knees and the buttons are black. Oilskin that was to be yellow came out olive, hers
            // brown: both get one colour
            "wear_coat-rain" => Self { rings: 56, tint: [1.45, 1.35, 1.0], black: 0.0, grey: false, hood: true, ..long },
            "wear_coat-rain_w" => Self { rings: 56, tint: [1.6, 2.0, 0.5], black: 0.0, grey: false, hood: true, ..long },
            // Its quilting has black grooves and its hood a light edge
            "wear_coat-parka" | "wear_coat-parka_w" => Self { thick: 0.022, pale: (9.0, 9.0), black: 0.0, grey: false, hood: true, edged: true, ..long },
            // A flap of cloth stands off his back, between shoulder blades and belt
            LONG => Self { flap: Some((1.27, 0.15)), ..long },
            _ => long,
        }
    }
}
/// At most so many of them lie between shirt and coat, and so many are kept for the cut that opens the front.
const BACKING: usize = 800;
const FRONT: usize = 200;
/// In how many directions the hem is measured.
const WAYS: usize = 24;

/// A coat off the made figure `id`, which wears it over the clothes of his or her made body.
pub fn made_own(b: &mut B, h: &Human, id: &str) {
    let under = if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" };
    let figure = Figure::seen(id, h, Fit { under: Some(under), whole: true, skirt: true });
    let cloth = own_cloth(id, figure.mat);
    let m = cut_out(h, id, figure);
    b.mat_id(cloth).add_raw(m);
    b.skeleton = Some(super::coat_index());
}

/// The coat that `figure` wears: sleeves, trunk without the figure's own neck and shirt, and the skirt down to a hem
/// that is made level first.
pub fn cut_out(h: &Human, id: &str, mut figure: Figure) -> MeshData {
    let kind = Kind::of(id);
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
    let mut hem: Vec<f32> = if kind.long { level_hem(figure.skin(), h, axis, kind.rings, &way, &height) } else { (0..WAYS).map(|k| {
        let wide: Vec<f32> = (0..kind.rings).map(|ring| {
            let here = patches.iter().filter(|p| p.region != 0 && way(p.at) as usize == k && (p.at.y - height(ring)).abs() < 0.015);
            here.map(|p| (p.at - axis).with_y(0.0).length()).fold(0.0, f32::max)
        }).collect();
        let drop = |ring: &usize| (wide[*ring] - wide[ring + 2]) / wide[*ring].max(0.05);
        // From above, the first that is a clear step, else the clearest: under the hem the legs have steps too
        let last = kind.rings - 2;
        let step = (0..last).find(|r| drop(r) > 0.12 && drop(r) >= drop(&(r + 1).min(last - 1))).or_else(|| (0..last).max_by(|a, b| drop(a).total_cmp(&drop(b))));
        height(step.expect("rings") + 1)
    }).collect() };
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
            let light = light && (!kind.edged || (far < 0.1 && p.z < neck.at.z + 0.02));
            // What of the collar stands higher than the figure's neck is cut in splinters where its head goes off
            let above = neck.beyond(p);
            // Nor is what of the hood reaches up to the ears: there it is torn, and the figure's nape and jaw are near
            let head = c.x > c.z * 1.35 && c.distance(fur) > 0.16;
            let high = above > -0.004 && (!kind.hood || far < 0.105 || above > 0.055 || (kind.edged && head));
            !(p.y > chest + 0.05 && ((light && p.x.abs() < 0.12) || at_neck || high))
        }
        2 | 3 => true,
        _ => false,
    };
    let mut m = figure.cut(&Cut { triangles: if kind.long { MADE_FUR * 31 / 50 } else { MADE_FUR * 7 / 10 }, low, turned: true, mended: !kind.edged }, &keep);
    let mut drawn = 0;
    if kind.long {
        // Cloth, and not the skin, the shirt or the boot beside it in the picture
        let hands = [true, false].map(|left| Seam::wrist(h, left));
        let hand = |p: &Patch| p.region == 0 && hands.iter().any(|w| w.beyond(p.at) > -0.012 && (p.at - w.at).reject_from(w.dir).length() < 0.12);
        let may = crate::body::islands(&figure, &|p| p.at.y > low && !hand(p) && keep(p.region, p.at, p.colour));
        drawn = crate::body::within(&may, &mut m);
        to_the_wrists(&mut m, h);
    }
    // The straight rims stay as they were cut
    let wrists = [true, false].map(|left| Seam::wrist(h, left).at);
    let straight = |p: Vec3| p.y < low + 0.02 || wrists.iter().any(|w| w.distance(p) < 0.14);
    let strands = unravelled(&mut m, 0.009, 12, &straight);
    // The hood stands open around the head
    let holes = closed(&mut m, &|p| straight(p) || (kind.hood && neck.beyond(p) > -0.06),&|uv| if kind.long { figure.colour(uv).distance(fur) } else { 0.0 });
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
    // A dark belt is no painted fault: where it is, by its colour around the trunk
    let mut dark: Vec<(f32, f32)> = patches.iter().filter(|p| p.region == 1 && p.at.y > hips + 0.03 && p.at.y < shoulder - 0.15 && p.colour.element_sum() < 0.55 * fur.element_sum()).map(|p| (p.at.y, p.area)).collect();
    dark.sort_by(|a, b| a.0.total_cmp(&b.0));
    let area: f32 = dark.iter().map(|d| d.1).sum();
    let share = |of: f32| dark.iter().scan(0.0, |s, d| { *s += d.1; Some((d.0, *s)) }).find(|d| d.1 >= of * area).map_or(0.0, |d| d.0);
    let strap = if !kind.long { belt.clone() } else if area > 0.015 { share(0.1) - 0.03..share(0.9) + 0.03 } else { 0.0..0.0 };
    // The light edge of a hood: where it lies behind the neck, neither cloth nor skin
    let edge = kind.edged.then(|| {
        let whole = figure.skin();
        let light = |p: &Patch| p.region == 1 && p.at.y > chest + 0.05 && p.at.z > neck.at.z && p.colour.y > 0.76 * p.colour.x && p.colour.x > 0.35;
        let idx: Vec<u32> = whole.idx.as_chunks::<3>().0.iter().filter(|t| light(&figure.patch(whole, t))).flatten().copied().collect();
        let colour = mean("light edge", &light);
        Fur::of(id, &MeshData { idx, ..whole.clone() }, colour, Kind { black: 0.75 * colour.element_sum(), ..kind }, &|_| true)
    });
    let yoke = |p: Vec3| p.y > shoulder - 0.07 && (p - neck.at).reject_from(neck.dir).length() < 0.24;
    let mended = |m: &mut MeshData| {
        // Fur is thick, and so much room keeps the shirt inside when the arms move
        evened(m, 1, &torn);
        lifted(h, m, kind.thick, 0.08);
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
        let picture = Fur::of(id, m, fur, kind, &|p| p.y < hips - 0.03 && p.y > low + 0.05);
        if kind.long {
            // At a rim in the armpits what hangs on the arm at one corner and on the trunk at the next is a spike as
            // soon as the arm goes up. Then the holes there are closed once more
            let regions = crate::body::regions(&h.skeleton);
            for _ in 0..3 {
                let (of, _) = places(m);
                let rim = rims(m, &of);
                m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| {
                    let arm = t.map(|i| Shirt::carried(&regions, &m.skin[i as usize]));
                    let apart = arm.iter().copied().fold(0.0, f32::max) - arm.iter().copied().fold(1.0, f32::min);
                    !(apart > 0.45 && torn(m.pos[t[0] as usize]) > 0.3 && edges(t).iter().any(|e| rim.contains(&(of[e.0 as usize], of[e.1 as usize]))))
                }).flatten().copied().collect();
            }
            closed(m, &|p| straight(p) || torn(p) <= 0.0, &|uv| picture.colour(uv).distance(fur));
            // Nothing stands off the hem in front, where one sees it from the side
            let was = m.pos.clone();
            evened(m, 3, &|p| if p.y < low + 0.03 && p.z < axis.z { 1.0 } else { 0.0 });
            m.pos.iter_mut().zip(was).for_each(|(p, was)| p.y = was.y);
        }
        let mut rest = MeshData::default();
        if let Some(edge) = &edge {
            // The hood goes as a whole, with whatever stands off the shoulders, and a roll of its edge comes for it
            let under = Shirt::of(h).expect("a shirt");
            clipped(m, &|p, s| {
                if p.y < chest + 0.02 || (p.y < shoulder && Shirt::carried(&under.regions, s) > 0.6) {
                    return 1.0;
                }
                let near = under.nearest(p, None, s);
                let off = (p - under.mesh.pos[near]).length();
                (0.045 + 0.3 * smooth(shoulder - 0.01, shoulder - 0.09, p.y) - off).min(beside_neck(&neck, p) - HOOD)
            });
            without_folds(m, h, &|p, _| yoke(p));
            unravelled(m, 0.02, 3, &|p| !yoke(p));
            without_scraps(m, 40);
            smoothed(m, 6, &yoke);
            // And its fur that is painted on the cloth beside it
            let painted: Vec<usize> = m.idx.as_chunks::<3>().0.iter().enumerate().filter(|(_, t)| {
                let [a, b, c] = t.map(|i| m.uv[i as usize]);
                let middle = (a + b + c) / 3.0;
                m.pos[t[0] as usize].y > chest + 0.08 && [middle, middle.lerp(a, 0.6), middle.lerp(b, 0.6), middle.lerp(c, 0.6)].iter().any(|uv| {
                    let c = picture.colour(*uv);
                    c.x > 0.15 && c.y > 0.6 * c.x
                })
            }).map(|t| t.0).collect();
            picture.laid(m, &painted, picture.piece(fur));
            rest.append(&rolled(h, edge, kind.thick));
        } else if kind.hood {
            // Nothing beside our own head
            m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().any(|&i| neck.beyond(m.pos[i as usize]) > 0.06)).flatten().copied().collect();
            unravelled(m, 0.03, 8, &|p| neck.beyond(p) < -0.06 || (p - neck.at).reject_from(neck.dir).length() > 0.24);
            smoothed(m, 12, &|p| neck.beyond(p) > -0.05);
            without_scraps(m, 40);
        }
        if kind.long {
            rest.append(&cuffs(m, h, &picture));
        }
        let mut flecks = picture.without_flecks(m, &|p| p.y < low + 0.05 || (strap.contains(&p.y) && p.x.abs() < 0.25));
        if let Some((high, far)) = kind.flap {
            let above = |p: Vec3| p.z > axis.z && p.y > strap.end;
            flecks += laid_flat(m, &picture, &|p| if above(p) { smooth(far, far * 0.6, p.with_z(0.0).distance(Vec3::Y * high)) } else { 0.0 });
            // Only there: what hangs over elsewhere is not lifted a second time
            let was = m.pos.clone();
            lifted(h, m, kind.thick, 0.08);
            m.pos.iter_mut().zip(was).for_each(|(p, was)| if !above(was) || was.with_z(0.0).distance(Vec3::Y * high) > far { *p = was });
        }
        let own = m.idx.len() / 3;
        if edge.is_none() {
            doubled(m, &collar);
        }
        let lined = m.idx.len() / 3 - own;
        // And under all of it a second skin of fur: whatever is open in the cut-out cloth shows that
        let mut skirt = under_skirt(m, h, &picture, axis, low + 0.004, belt.start + 0.05);
        let used = own + lined + (skirt.idx.len() + rest.idx.len()) / 3 + FRONT;
        let mut shirt = over_shirt(m, h, &picture, belt.start + 0.02, edge.is_some(), MADE_FUR.saturating_sub(used).min(BACKING));
        if kind.long {
            tucked(m, &mut skirt);
            // Not in the armpits: the coat is torn there, and this keeps the shirt in
            let was = shirt.pos.clone();
            tucked(m, &mut shirt);
            shirt.pos.iter_mut().zip(was).for_each(|(p, was)| if torn(was) > 0.3 || (edge.is_some() && yoke(was)) { *p = was });
        }
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("{id}: gone {across} triangles of folds, {teeth} of ragged rims, {scraps} of scraps; {flecks} with flecks; {} pieces of clean fur", picture.places.len());
            eprintln!("{id}: {own} of the figure, {lined} the collar's lining, {} under the skirt, {} over the shirt", skirt.idx.len() / 3, shirt.idx.len() / 3);
        }
        m.append(&skirt);
        m.append(&shirt);
        m.append(&rest);
    };
    let m = hung_coat(h, id, m, 0, &mended);
    assert!(m.idx.len() / 3 <= MADE_FUR, "{id}: {} triangles", m.idx.len() / 3);
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: fur {fur:.2}, shirt {shirt:.2}; hem measured {measured:.2?}, level {level:.3}, cut at {low:.3}; {} vertices", m.pos.len());
        eprintln!("{id}: {strands} triangles of strands gone, holes closed {holes:.3?}; {drawn} kept in their islands");
    }
    m
}

/// Where the hem is in each of `WAYS` directions around `axis`, `height` of ring after ring of a centimetre: all
/// around at about one height the figure gets suddenly less wide. Each direction on its own takes a fold or a
/// pocket for it, so all of them say first about where, and then each one exactly.
fn level_hem(m: &MeshData, h: &Human, axis: Vec3, rings: usize, way: &dyn Fn(Vec3) -> f32, height: &dyn Fn(usize) -> f32) -> Vec<f32> {
    let regions = crate::body::regions(&h.skeleton);
    let mut wide = vec![vec![0.0f32; rings]; WAYS];
    for t in m.idx.as_chunks::<3>().0.iter().filter(|t| Shirt::carried(&regions, &m.skin[t[0] as usize]) < 0.3) {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        for (u, v) in (0..=6).flat_map(|i| (0..=6 - i).map(move |j| (i as f32 / 6.0, j as f32 / 6.0))) {
            let p = a + (b - a) * u + (c - a) * v;
            let ring = (height(0) + 0.005 - p.y) / 0.01;
            if ring >= 0.0 && (ring as usize) < rings {
                let at = &mut wide[way(p) as usize % WAYS][ring as usize];
                *at = at.max((p - axis).with_y(0.0).length());
            }
        }
    }
    let drop = |k: usize, r: usize| ((wide[k][r] - wide[k][r + 2]) / wide[k][r].max(0.05)).clamp(0.0, 0.5);
    let all = |r: usize| (0..WAYS).map(|k| drop(k, r)).sum::<f32>();
    let about = (1..rings - 3).max_by(|&a, &b| (all(a - 1) + all(a) + all(a + 1)).total_cmp(&(all(b - 1) + all(b) + all(b + 1)))).expect("rings");
    (0..WAYS).map(|k| {
        let best = (about.saturating_sub(7)..(about + 8).min(rings - 2)).max_by(|&a, &b| drop(k, a).total_cmp(&drop(k, b))).expect("rings");
        height(if drop(k, best) > 0.06 { best } else { about } + 1)
    }).collect()
}

/// Pushes what lies behind the coat back in where it comes out of it: over a waist or a fold that is hollow, its large
/// triangles reach through the cloth.
fn tucked(coat: &MeshData, skin: &mut MeshData) {
    use rayon::prelude::*;
    const DEEP: f32 = 0.05;
    let cloth: Vec<[Vec3; 4]> = coat.idx.as_chunks::<3>().0.iter().map(|t| {
        let [a, b, c] = t.map(|i| coat.pos[i as usize]);
        [a, b - a, c - a, (b - a).cross(c - a).normalize_or_zero()]
    }).collect();
    let (of, count) = places(skin);
    for _ in 0..3 {
        let out: Vec<(Vec3, f32)> = skin.idx.as_chunks::<3>().0.par_iter().map(|t| {
            let [a, b, c] = t.map(|i| skin.pos[i as usize]);
            let (n, middle) = ((b - a).cross(c - a).normalize_or_zero(), (a + b + c) / 3.0);
            let near: Vec<&[Vec3; 4]> = cloth.iter().filter(|c| c[3].dot(n) > 0.2 && c[0].distance(middle) < 0.2 + c[1].length().max(c[2].length())).collect();
            let mut by = 0.0f32;
            for (i, j) in (0..=4).flat_map(|i| (0..=4 - i).map(move |j| (i as f32 / 4.0, j as f32 / 4.0))) {
                let q = middle.lerp(a + (b - a) * i + (c - a) * j, 0.98);
                // How far the cloth is before this place, or behind it
                let (mut before, mut behind) = (false, f32::INFINITY);
                for [o, e, f, _] in near.iter().map(|c| **c) {
                    let p = n.cross(f);
                    let det = e.dot(p);
                    if det.abs() < 1e-12 {
                        continue;
                    }
                    let s = q - o;
                    let (u, r) = (s.dot(p) / det, s.cross(e));
                    let v = n.dot(r) / det;
                    if u < 0.0 || v < 0.0 || u + v > 1.0 {
                        continue;
                    }
                    let far = f.dot(r) / det;
                    if (0.001..DEEP).contains(&far) {
                        before = true;
                    } else if far <= 0.001 && far > -DEEP {
                        behind = behind.min(-far);
                    }
                }
                if !before && behind.is_finite() {
                    // Large triangles swing a little otherwise than small ones
                    by = by.max(behind + 0.007);
                }
            }
            (n, by)
        }).collect();
        let mut push = vec![(Vec3::ZERO, 0.0f32); count];
        for (t, (n, by)) in skin.idx.as_chunks::<3>().0.iter().zip(out).filter(|t| t.1.1 > 0.0) {
            t.iter().map(|&i| of[i as usize]).for_each(|k| push[k] = (push[k].0 + n * by, push[k].1.max(by)));
        }
        skin.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p -= push[k].0.normalize_or_zero() * push[k].1);
    }
}

/// Cuts away the cloth where `field` is not more than nothing, straight through the triangles.
fn clipped(m: &mut MeshData, field: &dyn Fn(Vec3, &Skin) -> f32) {
    let by: Vec<f32> = (0..m.pos.len()).map(|v| field(m.pos[v], &m.skin[v])).collect();
    let mut cut: HashMap<(u32, u32), u32> = HashMap::new();
    for t in std::mem::take(&mut m.idx).as_chunks::<3>().0 {
        if t.iter().all(|&i| by[i as usize] > 0.0) {
            m.idx.extend(t);
            continue;
        }
        let mut rim = Vec::new();
        for (i, j) in edges(t) {
            if by[i as usize] > 0.0 {
                rim.push(i);
            }
            if (by[i as usize] > 0.0) != (by[j as usize] > 0.0) {
                rim.push(*cut.entry((i.min(j), i.max(j))).or_insert_with(|| {
                    // From the same end on both sides of a seam of the picture, or it opens
                    let (i, j) = if m.pos[i as usize].to_array().map(f32::to_bits) < m.pos[j as usize].to_array().map(f32::to_bits) { (i as usize, j as usize) } else { (j as usize, i as usize) };
                    let f = by[i] / (by[i] - by[j]);
                    m.skin.push(m.skin[if f < 0.5 { i } else { j }]);
                    m.push(m.pos[i].lerp(m.pos[j], f), m.nrm[i].lerp(m.nrm[j], f).normalize_or(m.nrm[i]), m.uv[i].lerp(m.uv[j], f))
                }));
            }
        }
        for k in 2..rim.len() {
            m.idx.extend([rim[0], rim[k - 1], rim[k]]);
        }
    }
}

/// A sheet of `rows` by `cols` places, closed around, from what `at` says of each: place, normal, where in the clean
/// piece of `picture` in metres, and its bones.
fn band(picture: &Fur, piece: Vec2, rows: usize, cols: usize, at: &dyn Fn(usize, usize) -> (Vec3, Vec3, Vec2, Skin)) -> MeshData {
    let mut out = MeshData::default();
    for (row, col) in (0..rows).flat_map(|r| (0..=cols).map(move |c| (r, c))) {
        let (p, n, uv, skin) = at(row, col);
        out.skin.push(skin);
        out.push(p, n, picture.within(piece, uv));
    }
    let wide = cols as u32 + 1;
    for (row, col) in (0..rows as u32 - 1).flat_map(|r| (0..cols as u32).map(move |c| (r, c))) {
        let [a, b, c, d] = [row * wide + col, row * wide + col + 1, (row + 1) * wide + col, (row + 1) * wide + col + 1];
        for t in [[a, b, d], [a, d, c]] {
            let [p, q, r] = t.map(|i| out.pos[i as usize]);
            let up = t.iter().map(|&i| out.nrm[i as usize]).sum::<Vec3>();
            out.idx.extend(if (q - p).cross(r - p).dot(up) < 0.0 { [t[0], t[2], t[1]] } else { t });
        }
    }
    out
}

/// The sleeves were cut where the figure's hand comes out of them, and that rim has teeth. Each gets a cuff of its
/// own cloth around it that ends at our wrist's seam and reaches up as far as the rim is not whole.
fn cuffs(m: &mut MeshData, h: &Human, picture: &Fur) -> MeshData {
    const COLS: usize = 12;
    let regions = crate::body::regions(&h.skeleton);
    let mut out = MeshData::default();
    for left in [true, false] {
        let wrist = Seam::wrist(h, left);
        let across = wrist.dir.any_orthonormal_vector();
        let up = wrist.dir.cross(across);
        let off = |p: Vec3| (p - wrist.at).reject_from(wrist.dir);
        let of_arm = |p: Vec3, s: &Skin| Shirt::carried(&regions, s) > 0.5 && (p.x < 0.0) == left && off(p).length() < 0.15;
        clipped(m, &|p, s| if of_arm(p, s) { -0.012 - wrist.beyond(p) } else { 1.0 });
        // How wide the sleeve is all around, and how far down it is whole: points on it, not only its corners
        let (mut wide, mut down) = (vec![Vec::new(); COLS], [f32::MIN; COLS]);
        let mut colours = (Vec3::ZERO, 0.0);
        for t in m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| of_arm(m.pos[i as usize], &m.skin[i as usize]) && wrist.beyond(m.pos[i as usize]) > -0.2)) {
            let [a, b, c] = t.map(|i| (m.pos[i as usize], m.uv[i as usize]));
            for (u, v) in (0..=5).flat_map(|i| (0..=5 - i).map(move |j| (i as f32 / 5.0, j as f32 / 5.0))) {
                let p = a.0 + (b.0 - a.0) * u + (c.0 - a.0) * v;
                let (to, along) = (off(p), wrist.beyond(p));
                let col = (to.dot(up).atan2(to.dot(across)) / TAU * COLS as f32).rem_euclid(COLS as f32) as usize % COLS;
                down[col] = down[col].max(along);
                if along > -0.1 {
                    wide[col].push(to.length());
                    colours = (colours.0 + picture.colour(a.1 + (b.1 - a.1) * u + (c.1 - a.1) * v), colours.1 + 1.0);
                }
            }
        }
        let mut all: Vec<f32> = wide.iter().flatten().copied().collect();
        all.sort_by(f32::total_cmp);
        let Some(&usual) = all.get(all.len() / 2) else { continue };
        let own: Vec<f32> = wide.iter_mut().map(|w| {
            w.sort_by(f32::total_cmp);
            w.get(w.len() * 9 / 10).map_or(usual, |r| r.clamp(usual * 0.8, usual * 1.2))
        }).collect();
        let own: Vec<f32> = (0..COLS).map(|k| (own[(k + COLS - 1) % COLS] + 2.0 * own[k] + own[(k + 1) % COLS]) / 4.0).collect();
        let from = (down.iter().copied().fold(f32::MAX, f32::min) - 0.012).clamp(-0.08, -0.04);
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("cuff from {from:.3} m, {usual:.3} m wide; the sleeve goes down to {down:.3?}");
        }
        // It dives into the sleeve above and turns in below
        let rows = [(from, -0.004), (from + 0.008, 0.004), (-0.004, 0.004), (0.0, 0.0), (-0.004, -0.007), (-0.035, -0.009)];
        let skins: Vec<Skin> = rows.iter().map(|r| {
            let p = wrist.at + wrist.dir * r.0.min(-0.02);
            let far = |v: &usize| (wrist.at + wrist.dir * wrist.beyond(m.pos[*v])).distance_squared(p) + if of_arm(m.pos[*v], &m.skin[*v]) { 0.0 } else { 9.0 };
            m.skin[(0..m.pos.len()).min_by(|a, b| far(a).total_cmp(&far(b))).expect("a sleeve")]
        }).collect();
        let piece = picture.piece(colours.0 / f32::max(colours.1, 1.0));
        out.append(&band(picture, piece, rows.len(), COLS, &|row, col| {
            let (s, c) = (((col % COLS) as f32 + 0.5) * TAU / COLS as f32).sin_cos();
            let (way, (along, more)) = (across * c + up * s, rows[row]);
            let n = match row { 0 => way - wrist.dir * 0.5, 3 => way * 0.4 + wrist.dir, 4 => wrist.dir - way * 0.4, 5 => -way, _ => way };
            (wrist.at + wrist.dir * along + way * (own[col % COLS] + more), n.normalize(), vec2(col as f32 / COLS as f32 * TAU * usual, along - more), skins[row])
        }));
    }
    out
}

/// A lowered hood as a roll of `picture` around the neck, on the shirt's shoulders and thicker behind: the figure's own
/// is torn where its head goes off. `on` is how far above the shirt the coat lies.
fn rolled(h: &Human, picture: &Fur, on: f32) -> MeshData {
    const COLS: usize = 24;
    const AROUND: usize = 9;
    let Some(under) = Shirt::of(h) else { return MeshData::default() };
    let neck = Seam::neck(h);
    let across = Vec3::X.reject_from(neck.dir).normalize();
    let behind = across.cross(neck.dir);
    let behind = if behind.z < 0.0 { -behind } else { behind };
    let way = |col: usize| {
        let (s, c) = (col as f32 / COLS as f32 * TAU).sin_cos();
        behind * c + across * s
    };
    let back = |col: usize| 0.5 + 0.5 * (col as f32 / COLS as f32 * TAU).cos();
    let thick = |col: usize| 0.024 + 0.016 * back(col);
    let mut at: Vec<Vec3> = (0..COLS).map(|col| {
        let o = neck.at + way(col) * (HOOD + 0.022 * back(col));
        let ground = crate::body::hit(under.mesh, o + neck.dir * 0.08, -neck.dir).unwrap_or(o - neck.dir * 0.08);
        ground + neck.dir * (on + thick(col) * 0.5)
    }).collect();
    for _ in 0..4 {
        at = (0..COLS).map(|k| (at[(k + COLS - 1) % COLS] + 2.0 * at[k] + at[(k + 1) % COLS]) / 4.0).collect();
    }
    let skins: Vec<Skin> = at.iter().map(|p| under.mesh.skin[under.nearest(*p - neck.dir * 0.05, None, &Skin::default())]).collect();
    let long: f32 = (0..COLS).map(|k| at[k].distance(at[(k + 1) % COLS])).sum();
    band(picture, picture.piece(picture.colour), COLS + 1, AROUND, &|row, k| {
        let col = row % COLS;
        let along = (at[(col + 1) % COLS] - at[(col + COLS - 1) % COLS]).normalize();
        let out = neck.dir.cross(along).normalize();
        let a = (k % AROUND) as f32 / AROUND as f32 * TAU;
        let n = out * a.cos() + neck.dir.reject_from(along).normalize() * a.sin();
        // Not as even as a tyre
        let lump = 1.0 + 0.07 * (col as f32 * 2.4 + a).sin() + 0.05 * (col as f32 * 4.1 - 2.0 * a).sin();
        (at[col] + n * thick(col) * lump, n, vec2(row as f32 / COLS as f32 * long, k as f32 / AROUND as f32 * TAU * thick(col)), skins[col])
    })
}

/// How far from the neck's axis the hood's roll begins in front.
const HOOD: f32 = 0.098;

/// How far a place is from the neck's axis. That one goes on down into the back: below the neck everything is far.
fn beside_neck(neck: &Seam, p: Vec3) -> f32 {
    (p - neck.at).reject_from(neck.dir).length() + 3.0 * (-0.1 - neck.beyond(p)).max(0.0)
}

/// Lays the cloth flat where `share` is more than nothing, and covers it with a clean piece of the picture where it
/// is half and more. How many triangles got that.
fn laid_flat(m: &mut MeshData, picture: &Fur, share: &dyn Fn(Vec3) -> f32) -> usize {
    let by: Vec<f32> = m.pos.iter().map(|p| share(*p)).collect();
    evened(m, 40, share);
    let (of, count) = places(m);
    let mut up = vec![Vec3::ZERO; count];
    for t in m.idx.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        t.iter().for_each(|&i| up[of[i as usize]] += (b - a).cross(c - a));
    }
    for v in 0..by.len() {
        m.nrm[v] = m.nrm[v].lerp(up[of[v]].normalize_or(m.nrm[v]), by[v]).normalize_or(m.nrm[v]);
    }
    let tris: Vec<usize> = m.idx.as_chunks::<3>().0.iter().enumerate().filter(|t| t.1.iter().all(|&i| by[i as usize] >= 0.5)).map(|t| t.0).collect();
    picture.laid(m, &tris, picture.piece(picture.colour));
    tris.len()
}

/// Draws each sleeve out along the forearm, less and less towards the elbow, until its rim is at our wrist's seam:
/// it was cut behind the rim that its cloth had on the figure.
fn to_the_wrists(m: &mut MeshData, h: &Human) {
    let regions = crate::body::regions(&h.skeleton);
    for left in [true, false] {
        let (elbow, wrist) = (joint(h, if left { "lower_arm_l" } else { "lower_arm_r" }), Seam::wrist(h, left));
        let along = |p: Vec3| (p - elbow).dot(wrist.dir);
        let own: Vec<usize> = (0..m.pos.len()).filter(|&i| Shirt::carried(&regions, &m.skin[i]) > 0.5 && (m.pos[i].x < 0.0) == left && along(m.pos[i]) > 0.0).collect();
        let end = own.iter().map(|&i| along(m.pos[i])).fold(0.0, f32::max);
        let by = along(wrist.at) - 0.002 - end;
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("sleeve ends {by:.3} m before the wrist");
        }
        if (0.0..0.12).contains(&by) {
            for i in own {
                let far = along(m.pos[i]) / end;
                m.pos[i] += wrist.dir * by * far;
            }
        }
    }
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
///
/// That place is the one `strange` says least of: a hole beside the belt is filled with cloth, not with belt.
pub(super) fn closed(m: &mut MeshData, straight: &dyn Fn(Vec3) -> bool, strange: &dyn Fn(Vec2) -> f32) -> Vec<(Vec3, f32)> {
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
        // The belt is a piece of its own on the figure, and all around such a hole there may be nothing but belt
        let middle = at.iter().sum::<Vec3>() / at.len() as f32;
        let beside = (0..of.len()).filter(|&i| m.pos[i].distance(middle) < 0.1).map(|i| i as u32);
        let uv = ring.iter().copied().chain(beside).map(|i| m.uv[i as usize]).min_by(|a, b| strange(*a).total_cmp(&strange(*b))).expect("three");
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
    kind: Kind,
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

    /// Looked for in the picture of the figure `id` where the cloth `which` of the coat has it; `colour` is the fur's,
    /// and `kind` says what is a fault on it.
    fn of(id: &str, m: &MeshData, colour: Vec3, kind: Kind, which: &dyn Fn(Vec3) -> bool) -> Self {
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
        let mut fur = Self { kind, picture, places: Vec::new(), side: 0.0, dense: scales.get(scales.len() / 2).copied().unwrap_or(1000.0), colour };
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
        let tone = |c: Vec3| (c.max_element() - c.min_element()) / c.max_element().max(1e-3);
        let own = self.colour.element_sum();
        c.element_sum() > (own * self.kind.pale.0).max(self.kind.pale.1) || (self.kind.grey && c.element_sum() > own * 1.15 && tone(c) < tone(self.colour) * 0.5)
    }

    fn black(&self, c: Vec3) -> bool {
        c.element_sum() < self.kind.black
    }

    /// The picture's colour at a place in it.
    fn colour(&self, uv: Vec2) -> Vec3 {
        self.point((uv.x.max(0.0) * self.picture.width as f32) as usize, (uv.y.max(0.0) * self.picture.height as f32) as usize)
    }

    /// Where in the picture a place of so many metres across and down is, on the clean `piece` laid there and back.
    fn within(&self, piece: Vec2, at: Vec2) -> Vec2 {
        let side = self.side - 4.0;
        let fold = |v: f32| {
            let v = (v * self.dense).rem_euclid(2.0 * side);
            2.0 + if v > side { 2.0 * side - v } else { v }
        };
        (piece + vec2(fold(at.x), fold(at.y))) / vec2(self.picture.width as f32, self.picture.height as f32)
    }

    /// The clean piece of a colour nearest to `like`.
    fn piece(&self, like: Vec3) -> Vec2 {
        self.places.iter().min_by(|a, b| a.1.distance_squared(like).total_cmp(&b.1.distance_squared(like))).expect("some").0
    }

    /// Lays one clean piece over the triangles `tris`, straight from the side they face, there and back again where
    /// they are larger than it.
    fn laid(&self, m: &mut MeshData, tris: &[usize], piece: Vec2) {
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
                    m.push(p, n, self.within(piece, at))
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
/// and moves as the coat around it does. Not at the neck, not in the opening of the collar if it is not `shut`, not
/// beyond the sleeves. Behind, a shut collar's roll sits lower than in front, so it ends lower there.
fn over_shirt(m: &MeshData, h: &Human, fur: &Fur, low: f32, shut: bool, most: usize) -> MeshData {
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
        let on = if arm(&skin.skin[t[0]]) > 0.5 { along(middle) < end[(middle.x > 0.0) as usize] } else { middle.y > low && neck.beyond(middle) < if shut && middle.z > neck.at.z { -0.06 } else { -0.02 } && (!shut || beside_neck(&neck, middle) > HOOD - 0.04) };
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
    let open: Vec<bool> = skin.pos.iter().zip(&known).map(|(p, k)| !shut && k.is_none() && p.y > chest.y + 0.1 && p.z < neck.at.z && p.x.abs() < 0.11).collect();
    skin.idx = skin.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().any(|&i| open[i as usize])).flatten().copied().collect();
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); skin.pos.len()];
    for (a, b) in skin.idx.as_chunks::<3>().0.iter().flat_map(edges) {
        around[a as usize].push(b as usize);
        around[b as usize].push(a as usize);
    }
    let by = spread(&known, &around, 0.01);
    // Where it has to be the coat itself it lies as high as one
    let least = if shut { 0.015 } else { 0.008 };
    (0..by.len()).for_each(|k| skin.pos[k] += skin.nrm[k] * by[k].clamp(least, 0.08));
    lifted(h, &mut skin, least, 0.08);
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

/// Its material, from the material `of` its file: named like a scan as the dust coat's is, and in its `Kind`'s tint.
fn own_cloth(id: &str, of: MatId) -> MatId {
    Mat::register(Mat { name: format!("scan_{id}"), tint: Kind::of(id).tint, ..Mat::get(of).clone() })
}
