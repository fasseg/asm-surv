//! Vests off made figures (assets/MADE.md): worn pieces without sleeves and without a skirt. Where such a piece
//! ends is not said but measured on its figure: the sleeves are the shirt, the thighs the trousers, and what
//! lies around the belly is the vest.

use std::collections::HashMap;

use glam::Vec3;

use super::{CAST, coat_cloth, joint, lifted, widened};
use crate::body::{Cut, Figure, Fit, Patch, Seam};
use crate::human::Human;
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};

/// The vests that can be made, by the names of their models; her figures have `_w` after them. A look that is not
/// named here, or has no figure in the made set, is the hand-built vest in that look's materials.
pub const MADE: [&str; 3] = ["wear_vest", "wear_vest-fiber", "wear_vest-hide"];
/// How many triangles a made vest may have, the lining of its rims counted.
pub const MADE_VEST: usize = 4000;
/// How thick its cloth is where it ends.
const THICK: f32 = 0.006;
/// Figures whose cloth came out in another colour than was asked for: their picture in grey times this colour.
/// His hide vest is nearly black, hers the dark reddish brown that both were to have.
const DYED: [(&str, [f32; 3]); 1] = [("wear_vest-hide", [2.4, 1.0, 0.6])];

/// A colour as cloths are told apart by. Dirt and shade change how light a cloth is more than its hue: grey and
/// charcoal differ in the first, grey and straw, charcoal and dark khaki in the second.
pub(super) fn feel(c: Vec3) -> Vec3 {
    Vec3::new((c.x + c.y + c.z) / 3.0, (c.x - c.y) * 3.0, (c.y - c.z) * 3.0)
}

/// Whether the colour `c` is more like `a` than like `b`.
pub(super) fn nearer(c: Vec3, a: Vec3, b: Vec3) -> bool {
    feel(c).distance_squared(feel(a)) < feel(c).distance_squared(feel(b))
}

/// The vest off the made figure `id`, which wears it over the clothes of his or her made body: what of the trunk
/// has the vest's colour, from a straight hem up to the neck, without the figure's own shirt in armholes and
/// neck. It goes on the trunk's bones as a whole and is widened over the made shirt.
pub fn made_vest(b: &mut B, h: &Human, id: &str) {
    let under = if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" };
    let figure = Figure::seen(id, h, Fit { under: Some(under), whole: true, skirt: false });
    let patches = figure.patches();
    let (shoulder, chest, waist) = (joint(h, "upper_arm_r"), joint(h, "chest").y, joint(h, "spine").y);
    let (hips, knee) = (joint(h, "upper_leg_r").y, joint(h, "lower_leg_r").y);
    let (elbow, wrist) = (joint(h, "lower_arm_r"), joint(h, "hand_r"));
    let (neck, nape) = (Seam::neck(h), joint(h, "neck").y);
    let mean =|what: &str, of: &dyn Fn(&Patch) -> bool| -> Vec3 {
        let (sum, area) = patches.iter().filter(|p| of(p)).fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        assert!(area > 0.0, "{id}: the figure has no {what}");
        sum / area
    };
    // Both sides as the right one
    let right = |p: Vec3| p.with_x(p.x.abs());
    let forearm = |p: Vec3| (right(p) - elbow).dot(wrist - elbow) / (wrist - elbow).length_squared();
    let shirt = mean("sleeves", &|p| p.region == 0 && (0.15..0.7).contains(&forearm(p.at)));
    let legs = mean("thighs", &|p| p.region == 2 && p.at.y > knee + 0.08 && p.at.y < hips - 0.12);
    let cloth = mean("belly", &|p| p.region == 1 && p.at.x.abs() < 0.1 && p.at.y > waist && p.at.y < chest + 0.05);
    // The hem: ring by ring down from the chest, as long as a ring as a whole has the vest's colour. One triangle
    // tells little, a stain on the vest is as dark as the trousers
    let ring = |y: f32| {
        let around = patches.iter().filter(|p| (p.region == 1 || p.region == 2) && (p.at.y - y).abs() < 0.01);
        let (sum, area) = around.fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        area > 0.0 && nearer(sum / area, cloth, legs) && nearer(sum / area, cloth, shirt)
    };
    let mut low = chest;
    while low > hips - 0.25 && ring(low - 0.005) {
        low -= 0.005;
    }
    // A little above where half a ring is trousers
    low += 0.01;
    assert!(low < waist + 0.1, "{id}: no vest around the belly, it ends at {low} m");
    // Above the arm, as the figure spreads it: under it, cloth that the arm carries stands off as a flap
    let along = (elbow - shoulder).normalize();
    let above = |p: Vec3| (right(p) - shoulder).dot((Vec3::Y - along * along.y).normalize_or(Vec3::Y));
    let keep = |region: usize, p: Vec3, c: Vec3| {
        // Its shirt shows in the armholes and at the neck, not further down: there a light seam is a seam
        let shirt = nearer(c, shirt, cloth) && p.y > shoulder.y - 0.25;
        match region {
            // Of what the arms carry, the vest's shoulders
            0 => !shirt && p.x.abs() < shoulder.x + 0.05 && above(p) > -0.02,
            // Not the neck, nothing of the head that hangs down behind it, a tail of hair, and nothing between
            // arm and trunk
            1 | 2 => {
                let at_neck = neck.beyond(p) > -0.1 && (p - neck.at).reject_from(neck.dir).length() < 0.062;
                let armpit = right(p).x > shoulder.x && (-0.12..-0.02).contains(&above(p));
                !(shirt || at_neck || armpit || p.y > nape + 0.03)
            }
            _ => false,
        }
    };
    let mut m = figure.cut(&Cut { triangles: MADE_VEST * 3 / 4, low, turned: false, mended: true }, &keep);
    let regions = crate::body::regions(&h.skeleton);
    let arms = |s: &cooker::scene::Skin| s.bones.iter().zip(s.weights).filter(|b| regions[usize::from(*b.0)] == 0).map(|b| u32::from(b.1)).sum::<u32>();
    // Around our shirt as a whole, as the coat goes (`made_coat`), and what then shows its back is turned
    let trunk: Vec<f32> = m.skin.iter().map(|s| 1.0 - (arms(s) as f32 / 255.0).min(1.0)).collect();
    widened(h, &mut m, 0.01, shoulder.y - 0.08, &trunk);
    lifted(h, &mut m, 0.012, 0.08);
    // No more room than that around the shoulders: lifted to 3 cm there, the rims of the armholes came out in
    // strands, and the sleeve of an arm that reaches forward came through the edge as before
    let turned = crate::body::one_side(&mut m);
    // In front and behind, laces and toggles are as narrow as a strand
    let strands = without_strands(&mut m, &|p| p.y > shoulder.y - 0.25 && p.x.abs() > 0.05);
    let outside = m.idx.len() / 3;
    lined(&mut m, THICK, MADE_VEST - outside);
    if std::env::var_os("ASSETS_COUNT").is_some() {
        let all = m.idx.len() / 3;
        eprintln!("{id}: {all} triangles, {} of them rims and lining, {turned} turned to the outside, {strands} of strands gone; hem at {low:.3} m, hips at {hips:.3}", all - outside);
        eprintln!("{id}: shirt {shirt:.2}, trousers {legs:.2}, vest {cloth:.2}");
    }
    b.mat_id(vest_cloth(id, figure.mat)).add_raw(m);
}

/// Takes away what hangs at the rims in strands where `which` says so: cloth without a point inside it, and not
/// beside a triangle that has one. How many triangles went.
fn without_strands(m: &mut MeshData, which: &dyn Fn(Vec3) -> bool) -> usize {
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| {
        let next = places.len();
        *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let edges = |t: &[u32; 3]| [(0, 1), (1, 2), (2, 0)].map(|(a, b)| { let (a, b) = (of[t[a] as usize], of[t[b] as usize]); (a.min(b), a.max(b)) });
    let mut times: HashMap<(usize, usize), u32> = HashMap::new();
    tris.iter().flat_map(edges).for_each(|e| *times.entry(e).or_default() += 1);
    let mut rim = vec![false; places.len()];
    tris.iter().flat_map(edges).filter(|e| times[e] == 1).for_each(|e| (rim[e.0], rim[e.1]) = (true, true));
    let firm = |t: &[u32; 3]| t.iter().any(|&v| !rim[of[v as usize]]);
    let mut held: HashMap<(usize, usize), bool> = HashMap::new();
    tris.iter().filter(|t| firm(t)).flat_map(edges).for_each(|e| { held.insert(e, true); });
    m.idx = tris.iter().filter(|t| firm(t) || edges(t).iter().any(|e| held.contains_key(e)) || !which(t.iter().map(|&v| m.pos[v as usize]).sum::<Vec3>() / 3.0)).flatten().copied().collect();
    tris.len() - m.idx.len() / 3
}

/// The material of the made vest `id`, from the material `of` its file: named like a scan as the coat's is
/// (`coat_cloth`), and dyed if it is in `DYED`.
fn vest_cloth(id: &str, of: MatId) -> MatId {
    let Some((_, tint)) = DYED.iter().find(|d| d.0 == id) else {
        return coat_cloth(id, of, None);
    };
    let made = Mat::get(of);
    let grey = made.base.as_ref().map(|key| format!("{}#d100", key.split('#').next().unwrap_or(key)));
    Mat::register(Mat { name: format!("scan_{id}"), base: grey, tint: *tint, ..made.clone() })
}

/// Gives cloth of one side a thickness where it ends: along every rim a wall that goes `deep` inwards, and behind
/// it a lining of the cloth's own triangles, turned over, as far from the rims as `most` triangles in all reach.
/// One sees it in an armhole, at the neck and under the hem, where one-sided cloth alone would show the shirt.
fn lined(m: &mut MeshData, deep: f32, most: usize) {
    /// No further from a rim than so many edges
    const RINGS: u32 = 4;
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| {
        let next = places.len();
        *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    let mut out = vec![Vec3::ZERO; places.len()];
    m.nrm.iter().zip(&of).for_each(|(n, &k)| out[k] += *n);
    out.iter_mut().for_each(|n| *n = n.normalize_or(Vec3::Y));
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    let pair = |a: u32, b: u32| (of[a as usize].min(of[b as usize]), of[a as usize].max(of[b as usize]));
    let mut times: HashMap<(usize, usize), u32> = HashMap::new();
    tris.iter().flat_map(edges).for_each(|(a, b)| *times.entry(pair(a, b)).or_default() += 1);
    let rim: Vec<(u32, u32)> = tris.iter().flat_map(edges).filter(|&(a, b)| times[&pair(a, b)] == 1).collect();
    // How many edges every place is from a rim
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); places.len()];
    for (a, b) in times.keys() {
        around[*a].push(*b);
        around[*b].push(*a);
    }
    let mut far = vec![u32::MAX; places.len()];
    let mut front: Vec<usize> = rim.iter().flat_map(|&(a, b)| [of[a as usize], of[b as usize]]).collect();
    front.iter().for_each(|&k| far[k] = 0);
    while let Some(k) = front.pop() {
        for &n in &around[k] {
            if far[n] > far[k] + 1 {
                far[n] = far[k] + 1;
                front.push(n);
            }
        }
    }
    // The walls first: a wall's points have its own direction, away from the cloth, for a normal
    let mut aside: HashMap<u32, Vec3> = HashMap::new();
    for &(a, b) in &rim {
        let way = (m.pos[b as usize] - m.pos[a as usize]).cross(out[of[a as usize]] + out[of[b as usize]]).normalize_or_zero();
        *aside.entry(a).or_default() += way;
        *aside.entry(b).or_default() += way;
    }
    let mut wall: HashMap<u32, [u32; 2]> = HashMap::new();
    let mut walls = 0;
    for &(a, b) in rim.iter().take(most / 2) {
        let [[a, c], [b, d]] = [a, b].map(|v| {
            *wall.entry(v).or_insert_with(|| {
                let (k, n) = (v as usize, aside[&v].normalize_or(Vec3::Y));
                let (p, uv, skin) = (m.pos[k], m.uv[k], m.skin[k]);
                m.skin.extend([skin, skin]);
                [m.push(p, n, uv), m.push(p - out[of[k]] * deep, n, uv)]
            })
        });
        m.idx.extend([b, a, c, c, d, b]);
        walls += 2;
    }
    // Then the lining, ring by ring from the rims
    let ring = |t: &[u32; 3]| t.iter().map(|&v| far[of[v as usize]]).max().expect("three");
    let mut inside: Vec<&[u32; 3]> = tris.iter().filter(|t| ring(t) <= RINGS).collect();
    inside.sort_by_key(|t| ring(t));
    inside.truncate(most.saturating_sub(walls));
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for t in inside {
        let [a, b, c] = t.map(|v| {
            *inner.entry(v).or_insert_with(|| {
                let k = v as usize;
                let (p, n, uv, skin) = (m.pos[k], m.nrm[k], m.uv[k], m.skin[k]);
                m.skin.push(skin);
                m.push(p - out[of[k]] * deep, -n, uv)
            })
        });
        m.idx.extend([a, c, b]);
    }
}
