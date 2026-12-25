//! Armour off made figures (assets/MADE.md): plates of steel and the leather that holds them. A plate is hard, so
//! none of it is laid on the body point by point as cloth is: every plate is taken out of the figure where that
//! stood, brought to our body as a whole and hangs on one bone. Only what goes around the trunk leans with it.

use std::collections::HashMap;

use glam::{Affine3A, Mat3, Quat, Vec3};

use super::{CAST, ON, TROUSERS, Wearing, coat_cloth, joint, lifted, made_under, widened};
use crate::body::{Stood, neighbours};
use crate::human::Human;
use crate::mb::{B, MeshData, Model, used};
use crate::rig::skin_from;
use crate::scan::simplify;

/// The armour that can be made, by the names of the models, and how many triangles each may have, walls and lining
/// counted. Her figures have `_w` after them. A look of them (`wear_plate_armor-composite`) is hand-built.
pub const MADE: [(&str, usize); 2] = [("wear_plate_armor", 5000), ("wear_leg_armor", 3000)];

/// Whether this model can be made.
pub fn can(name: &str) -> bool {
    MADE.iter().any(|m| m.0 == name)
}

/// How thick a plate is where it ends.
const THICK: f32 = 0.005;
/// What is smaller than this, in square metres, is a scrap, and a gap in a plate that is smaller is none.
const SCRAP: f32 = 0.0006;
const GAP: f32 = 0.0004;
/// Half of what a strap is wide at least.
const THIN: f32 = 0.005;
/// How much of the way from the figure's spread arm down to our resting one a shoulder plate goes.
const LOWERED: f32 = 0.4;
/// How far shin guards stay off the trousers: a made boot's shaft goes between them.
const BOOT: f32 = 0.03;

/// The colours on both figures as `feel` has them, and whether that is armour: steel, leather, and what is under it.
const COLOURS: [(Vec3, bool); 11] = [
    (Vec3::new(0.36, 0.05, 0.03), true),
    (Vec3::new(0.46, 0.06, 0.04), true),
    (Vec3::new(0.52, 0.07, 0.05), true),
    (Vec3::new(0.42, 0.15, 0.11), true),
    (Vec3::new(0.18, 0.20, 0.11), true),
    // Shirt, trousers and their folds, skin, boots
    (Vec3::new(0.70, 0.05, 0.03), false),
    (Vec3::new(0.40, 0.21, 0.31), false),
    (Vec3::new(0.30, 0.20, 0.25), false),
    (Vec3::new(0.53, 0.62, 0.20), false),
    (Vec3::new(0.09, 0.00, 0.00), false),
    (Vec3::new(0.15, 0.04, 0.03), false),
];

/// How light a colour is and, three times as strongly, its hue (`vest::made_vest`).
fn feel(c: Vec3) -> Vec3 {
    Vec3::new((c.x + c.y + c.z) / 3.0, (c.x - c.y) * 3.0, (c.y - c.z) * 3.0)
}

fn armour(c: Vec3) -> bool {
    let c = feel(c);
    COLOURS.iter().min_by(|a, b| a.0.distance_squared(c).total_cmp(&b.0.distance_squared(c))).expect("colours").1
}

/// Where a plate sits, right or left.
#[derive(Clone, Copy, PartialEq, Debug)]
enum On {
    Trunk,
    Shoulder(bool),
    Forearm(bool),
    Thigh(bool),
    Shin(bool),
}

/// The armour off the made figure `id`, in at most `most` triangles: what of it has the colours of steel and
/// leather, on trunk and arms or on the legs.
pub fn made_armor(b: &mut B, h: &Human, id: &str) {
    let base = id.trim_end_matches("_w");
    let most = MADE.iter().find(|m| m.0 == base).expect("asked before").1;
    let legs = base == "wear_leg_armor";
    let figure = Stood::seen(id, h, if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" });
    let at = |bone: &str| figure.joints[bone];
    let side = |bone: &str, right: bool| figure.joints[&format!("{bone}_{}", if right { "r" } else { "l" })];
    let (hips, neck, nape) = (at("upper_leg_r").y, at("neck"), at("head"));
    let ankle = at("foot_r").y;
    let within = |p: Vec3| {
        if legs {
            return p.y < hips - 0.04 && p.y > ankle + 0.015;
        }
        let head = p.y > neck.y && p.reject_from(Vec3::Y).distance(neck.reject_from(Vec3::Y)) < 0.09 || p.y > nape.y;
        p.y > hips - 0.02 && !head
    };
    // What touches another plate on the figure and moves without it: the shoulder plates lie against the straps
    // of the breastplate, and a strap above the knee goes with the thigh, not with the knee cap it holds
    let (joint_at, knee) = (side("upper_arm", true), side("lower_leg", true));
    let mut pieces = Vec::new();
    for mut m in cut(&figure, &within) {
        if legs {
            // How far behind the middle of the shin
            open_behind(&mut m, &|p| {
                let (top, low) = (side("lower_leg", p.x > 0.0), side("foot", p.x > 0.0));
                (p.y < knee.y + 0.035).then(|| p.z - top.lerp(low, (top.y - p.y) / (top.y - low.y)).z)
            });
        }
        for right in [false, true] {
            let there = |p: Vec3| (p.x > 0.0) == right;
            let parted = if legs {
                parted(&figure, &mut m, &|leather, p| there(p) && leather && p.y > knee.y + 0.035)
            } else {
                // Over the edge that the breastplate has at the armhole, and lower the further out
                parted(&figure, &mut m, &|leather, p| {
                    let (out, up) = (p.x.abs() - joint_at.x, p.y - joint_at.y);
                    let edge = if out < -0.055 { -0.055 - (out + 0.055) * 2.0 } else { -0.055 - (out + 0.055) * 0.6 };
                    there(p) && !leather && (-0.085..0.14).contains(&out) && up > edge
                })
            };
            pieces.extend(parted);
        }
        pieces.push(m);
    }
    let mut plates: Vec<(On, MeshData)> = pieces.into_iter().map(|m| {
        let (c, area) = middle(&m);
        let right = c.x > 0.0;
        let arm = (c - side("lower_arm", right)).dot((side("hand", right) - side("lower_arm", right)).normalize());
        let shoulder = side("upper_arm", right);
        let on = match legs {
            true if c.y > knee.y + 0.035 => On::Thigh(right),
            true => On::Shin(right),
            false if arm > 0.0 => On::Forearm(right),
            false if c.x.abs() > shoulder.x.abs() && c.y > shoulder.y - 0.06 => On::Shoulder(right),
            false => On::Trunk,
        };
        if std::env::var_os("ASSETS_COUNT").is_some() {
            let (lo, hi) = m.pos.iter().fold((Vec3::MAX, Vec3::MIN), |b, p| (b.0.min(*p), b.1.max(*p)));
            eprintln!("{id}: {on:?} {:.1} cm2 in {} triangles, {lo:.3} .. {hi:.3}", area * 1e4, m.idx.len() / 3);
        }
        (on, m)
    }).collect();

    // The outside first, by its area, a strap a little finer; walls at every rim; what is left is the lining
    let part = |m: &MeshData| middle(m).1.powf(0.8);
    let whole: f32 = plates.iter().map(|p| part(&p.1)).sum();
    let outside = most as f32 * if legs { 0.38 } else { 0.5 };
    plates.retain(|p| middle(&p.1).1 > SCRAP);
    let mut out = MeshData::default();
    for (on, m) in &mut plates {
        *m = simplify(m, ((outside * part(m) / whole) as usize).max(16));
        stained(&figure, m);
        placed(h, &figure, *on, m);
        let mut m = m.clone();
        walled(&mut m);
        out.append(&m);
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles outside, {} with walls", plates.iter().map(|p| p.1.idx.len() / 3).sum::<usize>(), out.idx.len() / 3);
    }
    // The small ones whole: one looks into them when the arm goes up. Trunk and shins get what is left
    let large = |on: &On| matches!(on, On::Trunk | On::Shin(_));
    plates.sort_by_key(|p| (large(&p.0), p.1.idx.len()));
    let mut open: usize = plates.iter().filter(|p| large(&p.0)).map(|p| p.1.idx.len() / 3).sum();
    for (on, m) in &plates {
        let (left, count) = (most.saturating_sub(out.idx.len() / 3), m.idx.len() / 3);
        if large(on) {
            out.append(&lining(m, left * count / open.max(1)));
            open -= count;
        } else {
            out.append(&lining(m, left));
        }
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles, {} points", out.idx.len() / 3, out.pos.len());
    }
    b.mat_id(coat_cloth(id, figure.mat, None)).add_raw(out);
}

/// The middle of a mesh by area, and its area.
fn middle(m: &MeshData) -> (Vec3, f32) {
    let (sum, area) = m.idx.as_chunks::<3>().0.iter().fold((Vec3::ZERO, 0.0), |(s, a), t| {
        let [p, q, r] = t.map(|i| m.pos[i as usize]);
        let size = (q - p).cross(r - p).length() * 0.5;
        (s + (p + q + r) / 3.0 * size, a + size)
    });
    (sum / area.max(1e-9), area)
}

/// How much of a triangle is armour in the figure's picture.
fn share(figure: &Stood, m: &MeshData, t: &[u32; 3]) -> f32 {
    let [a, b, c] = t.map(|i| m.uv[i as usize]);
    let mid = (a + b + c) / 3.0;
    let spots = (0..4).flat_map(|i| (0..4 - i).map(move |j| (i as f32 / 3.0, j as f32 / 3.0)));
    spots.filter(|(u, v)| armour(figure.colour(mid.lerp(a + (b - a) * *u + (c - a) * *v, 0.85)))).count() as f32 / 10.0
}

/// A gap that was closed has the colour of shirt or skin. It takes that of the plate beside it, from one small spot:
/// no point, for the picture's directions are taken from the corners. Last, for each such triangle gets points of
/// its own and could not be thinned out.
fn stained(figure: &Stood, m: &mut MeshData) {
    let mut tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mids: Vec<Vec3> = tris.iter().map(|t| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0).collect();
    let much: Vec<f32> = tris.iter().map(|t| share(figure, m, t)).collect();
    let old = tris.clone();
    for i in (0..tris.len()).filter(|&i| much[i] < 0.65) {
        let near = (0..old.len()).filter(|&k| much[k] > 0.95).min_by(|&a, &b| mids[a].distance_squared(mids[i]).total_cmp(&mids[b].distance_squared(mids[i])));
        let Some(from) = near else { return };
        let [a, b, c] = old[from].map(|v| m.uv[v as usize]);
        let mid = (a + b + c) / 3.0;
        let to = [mid.lerp(a, 0.2), mid.lerp(b, 0.2), mid.lerp(c, 0.2)];
        tris[i] = std::array::from_fn(|k| { let v = old[i][k] as usize; m.push(m.pos[v], m.nrm[v], to[k]) });
    }
    m.idx = tris.into_iter().flatten().collect();
    *m = used(m);
}

/// The pieces of armour on the figure where `within` allows, each of one piece with itself, their rims even.
fn cut(figure: &Stood, within: &dyn Fn(Vec3) -> bool) -> Vec<MeshData> {
    let mut m = figure.mesh.clone();
    // How much of a triangle is armour in the picture
    let share = |m: &MeshData, t: &[u32; 3]| share(figure, m, t);
    // Finer where armour ends inside a triangle: the edge of a plate follows the picture, not the triangles
    for _ in 0..2 {
        let split: Vec<bool> = m.idx.as_chunks::<3>().0.iter().map(|t| {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            within((a + b + c) / 3.0) && a.distance(b).max(b.distance(c)).max(c.distance(a)) > 0.004 && (0.05..0.95).contains(&share(&m, t))
        }).collect();
        m = finer(&m, &split);
    }
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mids: Vec<Vec3> = tris.iter().map(|t| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0).collect();
    let size: Vec<f32> = tris.iter().map(|t| {
        let [p, q, r] = t.map(|i| m.pos[i as usize]);
        (q - p).cross(r - p).length() * 0.5
    }).collect();
    let mut kept: Vec<bool> = tris.iter().zip(&mids).map(|(t, p)| within(*p) && share(&m, t) >= 0.5).collect();
    let beside = neighbours(&m);
    for _ in 0..3 {
        kept = (0..tris.len()).map(|i| {
            let same = beside[i].iter().filter(|&&j| kept[j] == kept[i]).count();
            if beside[i].len() == 3 && same <= 1 && within(mids[i]) { !kept[i] } else { kept[i] }
        }).collect();
    }
    let islands = |kept: &[bool], which: bool| -> Vec<Vec<usize>> {
        let mut seen = vec![false; tris.len()];
        let mut all = Vec::new();
        for i in 0..tris.len() {
            if seen[i] || kept[i] != which {
                continue;
            }
            seen[i] = true;
            let (mut one, mut next) = (vec![i], 0);
            while next < one.len() {
                for &j in &beside[one[next]] {
                    if !seen[j] && kept[j] == which {
                        seen[j] = true;
                        one.push(j);
                    }
                }
                next += 1;
            }
            all.push(one);
        }
        all
    };
    let area = |of: &[usize]| of.iter().map(|&i| size[i]).sum::<f32>();
    for hole in islands(&kept, false) {
        if area(&hole) < GAP && hole.iter().all(|&i| beside[i].len() >= 3 && within(mids[i])) {
            hole.iter().for_each(|&i| kept[i] = true);
        }
    }
    // Nothing thinner than a strap: along a strap the brown edge of a boot or a shadow is armour by its colour
    let ends: Vec<Vec3> = (0..tris.len()).filter(|&i| kept[i] && (beside[i].len() < 3 || beside[i].iter().any(|&j| !kept[j]))).map(|i| mids[i]).collect();
    let near = |of: &[Vec3], p: Vec3, far: f32| of.iter().any(|q| q.distance_squared(p) < far * far);
    let core: Vec<Vec3> = (0..tris.len()).filter(|&i| kept[i] && !near(&ends, mids[i], THIN)).map(|i| mids[i]).collect();
    (0..tris.len()).for_each(|i| kept[i] = kept[i] && near(&core, mids[i], THIN * 1.8));
    islands(&kept, true).into_iter().filter(|one| area(one) > SCRAP).map(|one| {
        let mut piece = used(&MeshData { idx: one.iter().flat_map(|&i| tris[i]).collect(), ..m.clone() });
        even(&mut piece);
        piece
    }).collect()
}

/// Takes the largest piece out of `m` that `goes` by whether it is leather and where it lies; `m` keeps the rest.
fn parted(figure: &Stood, m: &mut MeshData, goes: &dyn Fn(bool, Vec3) -> bool) -> Option<MeshData> {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mids: Vec<Vec3> = tris.iter().map(|t| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0).collect();
    let mut take: Vec<bool> = tris.iter().zip(&mids).map(|(t, p)| {
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let mid = (a + b + c) / 3.0;
        let c = feel([mid, mid.lerp(a, 0.5), mid.lerp(b, 0.5), mid.lerp(c, 0.5)].map(|uv| figure.colour(uv)).iter().sum::<Vec3>() / 4.0);
        goes(c.x < 0.27 && c.y > 0.1, *p)
    }).collect();
    let beside = neighbours(m);
    // Rivets, stains and the shadow at an edge are what lies around them
    for _ in 0..6 {
        take = (0..tris.len()).map(|i| {
            let yes = beside[i].iter().filter(|&&j| take[j]).count();
            if yes * 2 == beside[i].len() { take[i] } else { yes * 2 > beside[i].len() }
        }).collect();
    }
    let mut mine: Vec<usize> = Vec::new();
    let mut seen = vec![false; tris.len()];
    for which in [true, false] {
        // The largest that goes, and then what of the rest hangs on nothing but it
        let mut found: Vec<Vec<usize>> = Vec::new();
        for i in 0..tris.len() {
            if seen[i] || take[i] != which {
                continue;
            }
            seen[i] = true;
            let (mut one, mut next) = (vec![i], 0);
            while next < one.len() {
                for &j in &beside[one[next]] {
                    if !seen[j] && take[j] == which {
                        seen[j] = true;
                        one.push(j);
                    }
                }
                next += 1;
            }
            found.push(one);
        }
        found.sort_by_key(|f| std::cmp::Reverse(f.len()));
        if which {
            mine = found.into_iter().next()?;
            take = vec![false; tris.len()];
            mine.iter().for_each(|&i| take[i] = true);
            seen.clone_from(&take);
        } else {
            found.iter().skip(1).filter(|f| f.len() * 4 < mine.len()).for_each(|f| f.iter().for_each(|&i| take[i] = true));
        }
    }
    let of = |which: bool| {
        let mut piece = used(&MeshData { idx: (0..tris.len()).filter(|&i| take[i] == which).flat_map(|i| tris[i]).collect(), ..m.clone() });
        (0..3).for_each(|_| even(&mut piece));
        piece
    };
    let (piece, rest) = (of(true), of(false));
    if middle(&piece).1 < SCRAP * 2.0 || rest.idx.is_empty() {
        return None;
    }
    *m = rest;
    Some(piece)
}

/// A shin guard that is open behind ends where its steel does: on the figure its straps go on around a boot, and
/// without that boot they stand in the air like claws. One that closes behind the calf stays as it is.
fn open_behind(m: &mut MeshData, behind: &dyn Fn(Vec3) -> Option<f32>) {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let of: Vec<(Option<f32>, f32)> = tris.iter().map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        (behind((a + b + c) / 3.0), (b - a).cross(c - a).length())
    }).collect();
    let area = |far: f32| of.iter().filter(|o| o.0.is_some_and(|b| b > far)).map(|o| o.1).sum::<f32>();
    if area(0.05) > area(f32::NEG_INFINITY) * 0.15 {
        return;
    }
    m.idx = tris.iter().zip(&of).filter(|t| t.1.0.is_none_or(|b| b < 0.03)).flat_map(|t| *t.0).collect();
    *m = used(m);
    even(m);
}

/// The leg armour as it lies on a pile, hand-built, for its looks: they are other materials of that one, and the
/// made one has none to exchange. Laid down as `carried` lays the pair.
pub fn folded(model: &mut Model) {
    let h = &CAST.survivor;
    let _on = Wearing::new("wear_leg_armor");
    let mut b = B::new("wear_leg_armor");
    super::hand_built(&mut b, h, "wear_leg_armor");
    let mut pile = B::new("fold_leg_armor");
    for part in b.finish("wear_leg_armor").parts {
        pile.mat_id(part.mat);
        for (right, side, s) in [(false, -1.0f32, "l"), (true, 1.0, "r")] {
            let (hip, foot) = (joint(h, &format!("upper_leg_{s}")), joint(h, &format!("foot_{s}")));
            let along = (foot - hip).normalize();
            let up = Vec3::NEG_Z.reject_from(along).normalize();
            let turn = Affine3A::from_mat3(Mat3::from_cols(along, up, along.cross(up)).transpose());
            let mut half = part.mesh.clone();
            half.skin.clear();
            half.idx = half.idx.as_chunks::<3>().0.iter().filter(|t| (t.iter().map(|&i| half.pos[i as usize].x).sum::<f32>() > 0.0) == right).flatten().copied().collect();
            half.transform(&(Affine3A::from_translation(Vec3::new(0.0, 0.075, side * 0.095)) * turn * Affine3A::from_translation(-hip.lerp(foot, 0.45))));
            pile.add_raw(used(&half));
        }
    }
    model.parts = pile.finish(&model.name).parts;
}

/// Divides the triangles that are to be `split` in four, and those beside them so that no edge has a point that
/// only one side knows.
fn finer(m: &MeshData, split: &[bool]) -> MeshData {
    let mut out = m.clone();
    let place = |i: u32| m.pos[i as usize].to_array().map(f32::to_bits);
    let pair = |a: u32, b: u32| { let (a, b) = (place(a), place(b)); if a < b { (a, b) } else { (b, a) } };
    let tris = m.idx.as_chunks::<3>().0;
    let marked: std::collections::HashSet<_> =
        tris.iter().zip(split).filter(|t| *t.1).flat_map(|(t, _)| [pair(t[0], t[1]), pair(t[1], t[2]), pair(t[2], t[0])]).collect();
    let mut half: HashMap<(u32, u32), u32> = HashMap::new();
    out.idx.clear();
    for t in tris {
        let mut mid = [None; 3];
        for k in 0..3 {
            let (a, b) = (t[k], t[(k + 1) % 3]);
            if marked.contains(&pair(a, b)) {
                mid[k] = Some(*half.entry((a.min(b), a.max(b))).or_insert_with(|| {
                    let (a, b) = (a as usize, b as usize);
                    out.push((m.pos[a] + m.pos[b]) * 0.5, (m.nrm[a] + m.nrm[b]).normalize_or(m.nrm[a]), (m.uv[a] + m.uv[b]) * 0.5)
                }));
            }
        }
        // Around the triangle, new points and old
        let rim: Vec<u32> = (0..3).flat_map(|k| [Some(t[k]), mid[k]]).flatten().collect();
        match mid {
            [Some(a), Some(b), Some(c)] => out.idx.extend([t[0], a, c, a, t[1], b, c, b, t[2], a, b, c]),
            // A fan from a new point, so that none of its triangles is flat
            [None, None, None] => out.idx.extend(t),
            _ => {
                let from = rim.iter().position(|v| mid.contains(&Some(*v))).expect("one is new");
                let at = |k: usize| rim[(from + k) % rim.len()];
                (1..rim.len() - 1).for_each(|k| out.idx.extend([at(0), at(k), at(k + 1)]));
            }
        }
    }
    out
}

/// One number per place, whatever seams the picture has there.
fn places(m: &MeshData) -> (Vec<usize>, usize) {
    let mut seen: HashMap<[u32; 3], usize> = HashMap::new();
    let of = m.pos.iter().map(|p| { let next = seen.len(); *seen.entry(p.to_array().map(f32::to_bits)).or_insert(next) }).collect();
    (of, seen.len())
}

/// The edges at which a mesh ends, as its triangles run.
fn rims(m: &MeshData, of: &[usize]) -> Vec<(u32, u32)> {
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    let pair = |a: u32, b: u32| (of[a as usize].min(of[b as usize]), of[a as usize].max(of[b as usize]));
    let mut times: HashMap<(usize, usize), u32> = HashMap::new();
    m.idx.as_chunks::<3>().0.iter().flat_map(edges).for_each(|(a, b)| *times.entry(pair(a, b)).or_default() += 1);
    m.idx.as_chunks::<3>().0.iter().flat_map(edges).filter(|&(a, b)| times[&pair(a, b)] == 1).collect()
}

/// Takes the teeth out of the rims: every place there goes towards the middle of the two beside it.
fn even(m: &mut MeshData) {
    let (of, count) = places(m);
    let mut beside: Vec<Vec<usize>> = vec![Vec::new(); count];
    for (a, b) in rims(m, &of) {
        beside[of[a as usize]].push(of[b as usize]);
        beside[of[b as usize]].push(of[a as usize]);
    }
    let mut at = vec![Vec3::ZERO; count];
    m.pos.iter().zip(&of).for_each(|(p, &k)| at[k] = *p);
    for _ in 0..8 {
        at = (0..count).map(|k| match beside[k][..] {
            [a, b] => at[k].lerp((at[a] + at[b]) * 0.5, 0.5),
            _ => at[k],
        }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p = at[k]);
}

/// The way out of a mesh at every vertex, the same on both sides of a seam.
fn out_of(m: &MeshData) -> Vec<Vec3> {
    let (of, count) = places(m);
    let mut out = vec![Vec3::ZERO; count];
    for t in m.idx.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        t.iter().for_each(|&i| out[of[i as usize]] += (b - a).cross(c - a));
    }
    of.iter().zip(&m.nrm).map(|(&k, n)| out[k].normalize_or(*n)).collect()
}

/// A wall along every rim, `THICK` inwards. How many triangles that took.
fn walled(m: &mut MeshData) -> usize {
    let (of, _) = places(m);
    let (rim, out) = (rims(m, &of), out_of(m));
    let mut aside: HashMap<u32, Vec3> = HashMap::new();
    for &(a, b) in &rim {
        let way = (m.pos[b as usize] - m.pos[a as usize]).cross(out[a as usize] + out[b as usize]).normalize_or_zero();
        *aside.entry(a).or_default() += way;
        *aside.entry(b).or_default() += way;
    }
    let mut wall: HashMap<u32, [u32; 2]> = HashMap::new();
    for &(a, b) in &rim {
        let [[a, c], [b, d]] = [a, b].map(|v| {
            *wall.entry(v).or_insert_with(|| {
                let (k, n) = (v as usize, aside[&v].normalize_or(Vec3::Y));
                let (p, uv, skin) = (m.pos[k], m.uv[k], m.skin[k]);
                m.skin.extend([skin, skin]);
                [m.push(p, n, uv), m.push(p - out[k] * THICK, n, uv)]
            })
        });
        m.idx.extend([b, a, c, c, d, b]);
    }
    rim.len() * 2
}

/// The inner side of a plate: its own triangles turned over, `THICK` inwards, from its rims as far as `most` go.
fn lining(m: &MeshData, most: usize) -> MeshData {
    let (of, count) = places(m);
    let out = out_of(m);
    let tris = m.idx.as_chunks::<3>().0;
    let mut far = vec![u32::MAX; count];
    rims(m, &of).iter().for_each(|&(a, b)| [a, b].iter().for_each(|&v| far[of[v as usize]] = 0));
    for ring in 0..64 {
        for t in tris {
            let t = t.map(|v| of[v as usize]);
            if t.iter().any(|&k| far[k] == ring) {
                t.iter().for_each(|&k| far[k] = far[k].min(ring + 1));
            }
        }
    }
    let mut inside: Vec<&[u32; 3]> = tris.iter().collect();
    inside.sort_by_key(|t| t.iter().map(|&v| far[of[v as usize]]).max());
    let mut back = MeshData { idx: inside.iter().take(most).flat_map(|t| [t[0], t[2], t[1]]).collect(), ..m.clone() };
    back.pos.iter_mut().zip(&out).for_each(|(p, n)| *p -= *n * THICK);
    back.nrm.iter_mut().for_each(|n| *n = -*n);
    used(&back)
}

/// Brings a plate from where the figure stood to our body, clear of the clothes there, and hangs it on its bone.
fn placed(h: &Human, figure: &Stood, on: On, m: &mut MeshData) {
    let s = &h.skeleton;
    let name = |bone: &str, right: bool| format!("{bone}_{}", if right { "r" } else { "l" });
    let by = |m: &mut MeshData, way: Affine3A| {
        let turn = way.matrix3.inverse().transpose();
        m.pos.iter_mut().for_each(|p| *p = way.transform_point3(*p));
        m.nrm.iter_mut().for_each(|n| *n = Vec3::from(turn * glam::Vec3A::from(*n)).normalize_or(*n));
    };
    let hang = |m: &mut MeshData, bones: &[(usize, f32)]| m.skin = vec![skin_from(bones); m.pos.len()];
    match on {
        On::Trunk => {
            // As the vests go (`body::bind`): a stretch between hips and neck, a lean, a widening to our shoulders
            let from = (figure.joints["upper_leg_l"] + figure.joints["upper_leg_r"]) * 0.5;
            let to = (joint(h, "upper_leg_l") + joint(h, "upper_leg_r")) * 0.5;
            let (neck, to_neck) = (figure.joints["neck"], joint(h, "neck"));
            let (span, wide) = ((neck.y - from.y).max(0.1), joint(h, "upper_arm_r").x / figure.joints["upper_arm_r"].x.max(0.05));
            for p in &mut m.pos {
                let t = ((p.y - from.y) / span).clamp(-0.3, 1.2);
                let lean = (to.z - from.z) + ((to_neck.z - neck.z) - (to.z - from.z)) * t;
                *p = Vec3::new(to.x + (p.x - from.x) * (1.0 + (wide - 1.0) * t.min(1.0)), to.y + (p.y - from.y) * (to_neck.y - to.y) / span, p.z + lean);
            }
            // By height alone: front and back lean together and no plate gets a dent
            let line: Vec<(usize, f32)> = ["hips", "spine", "spine_b", "chest"].iter().map(|n| (s.find(n), joint(h, n).y)).collect();
            m.skin = m.pos.iter().map(|p| {
                let k = line.iter().rposition(|l| p.y >= l.1).unwrap_or(0);
                let next = (k + 1).min(line.len() - 1);
                let f = if next == k { 0.0 } else { ((p.y - line[k].1) / (line[next].1 - line[k].1)).clamp(0.0, 1.0) };
                skin_from(&[(line[k].0, 1.0 - f), (line[next].0, f)])
            }).collect();
            let all = vec![1.0; m.pos.len()];
            widened(h, m, 0.01, joint(h, "upper_arm_r").y - 0.08, &all);
            lifted(h, m, 0.008, 0.08);
        }
        On::Shoulder(right) => {
            let arm = s.find(&name("upper_arm", right));
            // Not quite as far down as the arm: hanging beside the body it would stand up beside the neck
            let turn = Quat::IDENTITY.slerp(Quat::from_mat3a(&figure.to[arm].matrix3).normalize(), LOWERED);
            let (from, to) = (figure.joints[&name("upper_arm", right)], joint(h, &name("upper_arm", right)));
            by(m, Affine3A::from_translation(to) * Affine3A::from_quat(turn) * Affine3A::from_translation(-from));
            hang(m, &[(arm, 1.0)]);
            let way = m.nrm.iter().sum::<Vec3>().normalize_or(Vec3::Y);
            let need = clear(h, m, 0.008);
            m.pos.iter_mut().for_each(|p| *p += way * need);
        }
        On::Forearm(right) | On::Thigh(right) | On::Shin(right) => {
            let (bone, end, gap) = match on {
                On::Forearm(_) => ("lower_arm", "hand", 0.008),
                On::Thigh(_) => ("upper_leg", "lower_leg", 0.01),
                _ => ("lower_leg", "foot", BOOT),
            };
            let bone = name(bone, right);
            let k = s.find(&bone);
            by(m, figure.to[k]);
            hang(m, &[(k, 1.0)]);
            let from = joint(h, &bone);
            // A worn boot takes the place of the body's own: shins are measured from the trousers
            let _on = Wearing(ON.replace(if matches!(on, On::Shin(_)) { TROUSERS } else { ON.get() }));
            around(h, m, from, joint(h, &name(end, right)) - from, gap);
        }
    }
}

/// How much further out every point of a plate has to be to lie `gap` off the clothes under it. None where there
/// are none.
fn needs(h: &Human, m: &MeshData, gap: f32) -> Vec<Option<f32>> {
    use rayon::prelude::*;
    let Some(under) = made_under(h) else { return vec![None; m.pos.len()] };
    m.pos.par_iter().map(|p| {
        let k = (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(*p).total_cmp(&under.pos[b].distance_squared(*p)))?;
        let high = (*p - under.pos[k]).dot(under.nrm[k]);
        (under.pos[k].distance(*p) < 0.08 && high > -0.06).then_some(gap - high)
    }).collect()
}

/// The same for the plate as a whole: what nine tenths of it need.
fn clear(h: &Human, m: &MeshData, gap: f32) -> f32 {
    let mut need: Vec<f32> = needs(h, m, gap).into_iter().flatten().collect();
    need.sort_by(f32::total_cmp);
    need.get(need.len() * 9 / 10).copied().unwrap_or(0.0).max(0.0)
}

/// Lays a plate that goes around a limb `gap` off the clothes, close but clear of them: wider or narrower, and
/// moved aside, both as evenly from one end to the other as a cone is. What is left is as stiff as it was.
fn around(h: &Human, m: &mut MeshData, from: Vec3, limb: Vec3, gap: f32) {
    /// So much of it is to be clear
    const CLEAR: f32 = 0.9;
    let (along, long) = (limb.normalize(), limb.length());
    let (u, v) = along.any_orthonormal_pair();
    for round in 0..3 {
        let what: Vec<([f32; 6], Vec3)> = m.pos.iter().map(|p| {
            let f = (*p - from).dot(along) / long - 0.5;
            let out = (*p - from).reject_from(along).normalize_or_zero();
            ([1.0, f, out.dot(u), out.dot(v), out.dot(u) * f, out.dot(v) * f], out)
        }).collect();
        let need = needs(h, m, gap);
        let by = |w: &[f32; 6], x: &[f32; 6]| w.iter().zip(x).map(|(a, b)| a * b).sum::<f32>();
        let mut w = [0.0f32; 6];
        let count = need.iter().flatten().count().max(1) as f32;
        for step in 0..600 {
            let mut way = [0.0f32; 6];
            for ((x, _), need) in what.iter().zip(&need).filter_map(|(x, n)| Some((x, (*n)?))) {
                let pull = if by(&w, x) > need { 1.0 - CLEAR } else { -CLEAR };
                way.iter_mut().zip(x).for_each(|(s, x)| *s += pull * x / count);
            }
            w.iter_mut().zip(way).for_each(|(w, s)| *w -= s * 0.012 * (1.0 - step as f32 / 600.0));
        }
        if std::env::var_os("ASSETS_COUNT").is_some() {
            let mut off: Vec<f32> = need.iter().flatten().map(|n| (gap - n) * 1e3).collect();
            off.sort_by(f32::total_cmp);
            let at = |share: usize| off.get(off.len() * share / 100).copied().unwrap_or(0.0);
            eprintln!("  {round}: off the clothes {:.0} mm at 5 %, {:.0} at 15 %, {:.0} at half, {:.0} at 90 %; {:.1} mm wider", at(5), at(15), at(50), at(90), w[0] * 1e3);
        }
        for (p, (x, _)) in m.pos.iter_mut().zip(&what) {
            // The way it is moved is one for all, only the widening goes outwards
            let out = (*p - from).reject_from(along).normalize_or_zero();
            *p += out * (w[0] + w[1] * x[1]) + u * (w[2] + w[4] * x[1]) + v * (w[3] + w[5] * x[1]);
        }
    }
}
