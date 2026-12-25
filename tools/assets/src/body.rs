//! Bodies made with localpipe, on our skeletons. A made body stands as its picture stood and has joints of its
//! own (`made::ingest_body`). Each of our bones gets a transform that carries its stretch of the made body to
//! where that bone rests, so that the made joints lie on ours; every vertex then takes the weights that our own
//! skin has at that place. All clips of the skeleton play on it as they are.

use std::collections::{HashMap, HashSet};

use glam::{Affine3A, Mat3, Quat, Vec3};
use rayon::prelude::*;

use crate::human::{FACE, FINGERS, Human, Sample, hand_bones};
use crate::mats::MatId;
use crate::mb::MeshData;
use crate::rig::{Skeleton, skin_from, swing};

/// What of a made body moves on bones of its own.
#[derive(Clone, Copy)]
pub struct Moves {
    /// Each finger on its three bones. Without, a hand keeps the shape it was made in.
    pub fingers: bool,
    /// The jaw opens. The mouth of a made body is one skin: it stretches between the lips.
    pub jaw: bool,
}

/// Our bone and their joint, in the names of the rigs we know. `#` is the side.
const JOINTS: &[(&str, &[&str])] = &[
    ("hips", &["Hips", "pelvis", "DEF-hips"]),
    ("neck", &["Neck", "neck_01", "DEF-neck"]),
    ("head", &["Head", "head", "DEF-head"]),
    ("shoulder#", &["clavicle#", "DEF-shoulder#", "#Shoulder"]),
    ("upper_arm#", &["upperarm#", "DEF-upper_arm#", "#UpperArm"]),
    ("lower_arm#", &["lowerarm#", "DEF-forearm#", "#LowerArm"]),
    ("hand#", &["hand#", "DEF-hand#", "#Hand"]),
    ("thumb1#", &["thumb_01#", "DEF-thumb.01#"]),
    ("thumb2#", &["thumb_02#", "DEF-thumb.02#"]),
    ("thumb3#", &["thumb_03#", "DEF-thumb.03#"]),
    ("index1#", &["index_01#", "DEF-f_index.01#"]),
    ("index2#", &["index_02#", "DEF-f_index.02#"]),
    ("index3#", &["index_03#", "DEF-f_index.03#"]),
    ("middle1#", &["middle_01#", "DEF-f_middle.01#"]),
    ("middle2#", &["middle_02#", "DEF-f_middle.02#"]),
    ("middle3#", &["middle_03#", "DEF-f_middle.03#"]),
    ("ring1#", &["ring_01#", "DEF-f_ring.01#"]),
    ("ring2#", &["ring_02#", "DEF-f_ring.02#"]),
    ("ring3#", &["ring_03#", "DEF-f_ring.03#"]),
    ("little1#", &["pinky_01#", "DEF-f_pinky.01#"]),
    ("little2#", &["pinky_02#", "DEF-f_pinky.02#"]),
    ("little3#", &["pinky_03#", "DEF-f_pinky.03#"]),
    ("upper_leg#", &["thigh#", "DEF-thigh#", "#UpperLeg"]),
    ("lower_leg#", &["calf#", "DEF-shin#", "#LowerLeg"]),
    ("foot#", &["foot#", "DEF-foot#", "#Foot"]),
    ("toe#", &["ball#", "DEF-toe#", "#Toes"]),
];
/// Their spine between hips and neck. Spines are cut differently: ours takes the same share of the way.
const SPINE: &[&[&str]] = &[&["spine_01", "DEF-spine.001", "Spine"], &["spine_02", "DEF-spine.002", "Chest"], &["spine_03", "DEF-spine.003", "UpperChest"]];
/// How their names tell left from right
const SIDES: [[&str; 2]; 3] = [["_l", "_r"], [".L", ".R"], ["Left", "Right"]];

/// The bone a bone points to.
fn tail(stem: &str) -> Option<String> {
    let next = match stem {
        "hips" => "spine",
        "spine" => "spine_b",
        "spine_b" => "chest",
        "chest" => "neck",
        "neck" => "head",
        "shoulder" => "upper_arm",
        "upper_arm" => "lower_arm",
        "lower_arm" => "hand",
        "upper_leg" => "lower_leg",
        "lower_leg" => "foot",
        _ => {
            let (finger, k) = stem.split_at(stem.len() - 1);
            return (FINGERS.contains(&finger) && k != "3").then(|| format!("{finger}{}", if k == "1" { 2 } else { 3 }));
        }
    };
    Some(next.into())
}

/// Longer or shorter along a direction by `k`.
fn stretch(along: Vec3, k: f32) -> Mat3 {
    let a = along.normalize_or(Vec3::Y);
    Mat3::IDENTITY + Mat3::from_cols(a * a.x, a * a.y, a * a.z) * (k - 1.0)
}

/// The point at a share of the way along a line of points.
fn along(line: &[Vec3], share: f32) -> Vec3 {
    let total: f32 = line.windows(2).map(|w| w[0].distance(w[1])).sum();
    let mut left = share * total;
    for w in line.windows(2) {
        let d = w[0].distance(w[1]);
        if left <= d {
            return w[0].lerp(w[1], left / d.max(1e-6));
        }
        left -= d;
    }
    line[line.len() - 1]
}

fn flat(v: Vec3) -> Vec3 {
    Vec3::new(v.x, 0.0, v.z)
}

/// A made body turned to face as ours do, with its joints by the names of our bones.
struct Made {
    mesh: MeshData,
    joints: HashMap<String, Vec3>,
}

impl Made {
    fn load(id: &str, s: &Skeleton) -> (MatId, Self) {
        let (mat, mut mesh) = crate::scan::parts(id, &[], 1 << 24).swap_remove(0);
        let theirs: HashMap<String, Vec3> = crate::made::joints(id).unwrap_or_else(|e| panic!("{e}")).into_iter().collect();
        assert!(!theirs.is_empty(), "{id} has no joints, see made::ingest_body");
        let find = |names: &[&str], side: usize| names.iter().find_map(|n| SIDES.iter().find_map(|s| theirs.get(&n.replace('#', s[side]))).copied());
        let mut joints = HashMap::new();
        for (ours, names) in JOINTS {
            for side in 0..if ours.contains('#') { 2 } else { 1 } {
                if let Some(at) = find(names, side) {
                    joints.insert(ours.replace('#', ["_l", "_r"][side]), at);
                }
            }
        }
        let need = |joints: &HashMap<String, Vec3>, n: &str| *joints.get(n).unwrap_or_else(|| panic!("{id} has no joint for our {n}"));
        // Our spine at the same shares of theirs
        let line: Vec<Vec3> = std::iter::once(need(&joints, "hips")).chain(SPINE.iter().filter_map(|n| find(n, 0))).chain([need(&joints, "neck")]).collect();
        let bind = s.world(&s.bind());
        let ours: Vec<Vec3> = ["hips", "spine", "spine_b", "chest", "neck"].iter().map(|n| bind[s.find(n)].translation.into()).collect();
        let total: f32 = ours.windows(2).map(|w| w[0].distance(w[1])).sum();
        let mut way = 0.0;
        for (k, n) in ["spine", "spine_b", "chest"].iter().enumerate() {
            way += ours[k].distance(ours[k + 1]);
            joints.insert((*n).into(), along(&line, way / total));
        }
        // Their right to our +x: that settles where they look, too
        let across = need(&joints, "upper_leg_r") - need(&joints, "upper_leg_l") + need(&joints, "upper_arm_r") - need(&joints, "upper_arm_l");
        let turn = Affine3A::from_quat(Quat::from_rotation_y(across.z.atan2(across.x)));
        mesh.transform(&turn);
        joints.values_mut().for_each(|j| *j = turn.transform_point3(*j));
        let made = Self { mesh, joints };
        assert!((made.joints["toe_l"] - made.joints["foot_l"]).z < 0.0, "{id}: left and right of its joints are swapped");
        (mat, made)
    }
}

/// Per bone of ours: from where the made body stands to where that bone rests.
fn transforms(h: &Human, made: &Made) -> Vec<Affine3A> {
    let s = &h.skeleton;
    let bind = s.world(&s.bind());
    let ours = |n: &str| Vec3::from(bind[s.find(n)].translation);
    let ground = made.mesh.pos.iter().map(|p| p.y).fold(f32::INFINITY, f32::min);
    let mut out: Vec<Affine3A> = Vec::with_capacity(s.bones.len());
    for (i, bone) in s.bones.iter().enumerate() {
        let name = bone.name.as_str();
        let (stem, side) = match name.len().checked_sub(2).map(|n| name.split_at(n)) {
            Some((stem, side @ ("_l" | "_r"))) => (stem, side),
            _ => (name, ""),
        };
        let parent = bone.parent.map(|p| out[p]);
        let theirs = |n: &str| made.joints.get(&format!("{n}{}", if s.bones.iter().any(|b| b.name == n) { "" } else { side })).copied();
        let to = Vec3::from(bind[i].translation);
        let Some(from) = theirs(stem) else {
            // Twists, the face, grips: as what they hang on
            out.push(parent.unwrap_or_else(|| panic!("no joint for {name}")));
            continue;
        };
        let turned = parent.map_or(Mat3::IDENTITY, |p| Mat3::from(p.matrix3));
        let both = |n: &str| theirs(n).map(|t| (t, ours(&format!("{n}{}", if s.bones.iter().any(|b| b.name == n) { "" } else { side }))));
        let linear = match stem {
            "head" => Mat3::IDENTITY,
            "foot" => match both("toe") {
                // Flat on the ground, here as there
                Some((ball, toe)) => {
                    let (a, b) = (flat(ball - from), flat(toe - to));
                    let sole = (to.y / (from.y - ground).max(0.02)).clamp(0.6, 1.6);
                    Mat3::from_quat(swing(a, b)) * stretch(Vec3::Y, sole) * stretch(a, b.length() / a.length().max(0.02))
                }
                None => turned,
            },
            "hand" => {
                let knuckles = |n: &str| both(n).unzip();
                match (knuckles("index1"), knuckles("middle1"), knuckles("ring1"), knuckles("little1")) {
                    ((Some(a), Some(i)), (Some(b), Some(j)), (Some(c), Some(k)), (Some(d), Some(l))) => {
                        // Along the fingers, and from the little finger to the index
                        let frame = |wrist: Vec3, f: [Vec3; 4]| {
                            let up = (f[0] - f[3]).normalize();
                            let ahead = (f.iter().sum::<Vec3>() / 4.0 - wrist).reject_from(up);
                            (Mat3::from_cols(ahead.normalize(), up, ahead.normalize().cross(up)), ahead.length(), f[0].distance(f[3]))
                        };
                        let ((theirs, long, wide), (mine, my_long, my_wide)) = (frame(from, [a, b, c, d]), frame(to, [i, j, k, l]));
                        mine * Mat3::from_diagonal(Vec3::new(my_long / long.max(0.01), my_wide / wide.max(0.01), 1.0)) * theirs.transpose()
                    }
                    // No fingers known: the hand goes on as the forearm
                    _ => Mat3::from_quat(swing(from - made.joints[&format!("lower_arm{side}")], to - ours(&format!("lower_arm{side}")))),
                }
            }
            _ => match tail(stem).and_then(|n| both(&n)) {
                Some((their_end, end)) => {
                    let (a, b) = (their_end - from, end - to);
                    Mat3::from_quat(swing(a, b)) * stretch(a, b.length() / a.length().max(1e-4))
                }
                // Finger tips and toes go on as what they hang on
                None => turned,
            },
        };
        out.push(Affine3A::from_translation(to) * Affine3A::from_mat3(linear) * Affine3A::from_translation(-from));
    }
    out
}

/// Weights of all bones for every point: the weights of the samples nearest to it, those that face the other way last.
fn carried(points: &[(Vec3, Vec3)], samples: &[(Vec3, Vec3, &[(usize, f32)])], bones: usize) -> Vec<Vec<f32>> {
    points
        .par_iter()
        .map(|&(p, n)| {
            let mut best = [(f32::INFINITY, 0usize); 4];
            for (k, s) in samples.iter().enumerate() {
                let mut d = s.0.distance_squared(p);
                if d < best[3].0 {
                    // The inside of the other leg is not the nearest skin
                    if s.1.dot(n) < -0.2 {
                        d = (d.sqrt() + 0.04).powi(2);
                    }
                    if d < best[3].0 {
                        best[3] = (d, k);
                        best.sort_by(|a, b| a.0.total_cmp(&b.0));
                    }
                }
            }
            let mut w = vec![0.0; bones];
            let near = best[0].0.sqrt();
            for (d, k) in best.into_iter().filter(|b| b.0.is_finite()) {
                let share = 1.0 / (d.sqrt() - near + 0.004).powi(2);
                samples[k].2.iter().for_each(|&(bone, weight)| w[bone] += weight * share);
            }
            let total: f32 = w.iter().sum();
            w.iter_mut().for_each(|v| *v /= total.max(1e-9));
            w
        })
        .collect()
}

/// A weighted mix of the transforms.
fn mixed(of: &[Affine3A], w: &[f32]) -> Affine3A {
    let mut m = Affine3A::ZERO;
    for (t, &w) in of.iter().zip(w).filter(|t| *t.1 > 0.0) {
        m.matrix3 += t.matrix3 * w;
        m.translation += t.translation * w;
    }
    m
}

/// Vertices at the same place are one, whatever seams the picture has: its number per vertex, and how many there are.
fn welded(m: &MeshData) -> (Vec<usize>, usize) {
    let mut seen: HashMap<[u32; 3], usize> = HashMap::new();
    let of = m.pos.iter().map(|p| {
        let next = seen.len();
        *seen.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    });
    (of.collect(), seen.len())
}

/// The made body `id` in the rest pose of `h`, with weights for its skeleton, and its material.
pub fn bound(id: &str, h: &Human, moves: Moves) -> (MatId, MeshData) {
    let (mat, mesh, _) = bind(id, h, moves, Fit::default());
    (mat, mesh)
}

/// How far above and below the hip joints a skirt goes over from the trunk's bones to hanging.
const HANG: f32 = 0.07;

/// How a figure that wears a piece over the clothes of a made body is bound (`bind`), so that the piece keeps its
/// shape. Three things, each on its own: a body has none of them, a coat all, a vest the first two, and what lies
/// on the legs bone by bone, trousers and boots, at most the first.
#[derive(Clone, Copy, Default)]
pub struct Fit<'a> {
    /// The made body of this name is the one under the piece. Through thick clothes the joints of trunk and legs
    /// are guessed, and are taken from that body.
    pub under: Option<&'a str>,
    /// From the hips to the neck the piece goes as a whole: a stretch, a lean, a widening to our shoulders. Only
    /// what the arms carry is laid along our arms. Without, it is laid on our bones one by one as a body is, and
    /// cloth that stands a hand off the bones comes out in steps.
    pub whole: bool,
    /// Below the hips the piece is a skirt: it is not laid around our legs, which would tear it between them, but
    /// goes with the hips as a whole, the ground staying the ground. Its caller hangs it on bones of its own.
    /// Only with `whole`.
    pub skirt: bool,
}

/// The same, bound as `fit` says. Last, where every vertex was as the figure was made: there its arms are spread
/// and nothing lies on anything.
fn bind(id: &str, h: &Human, moves: Moves, fit: Fit) -> (MatId, MeshData, Vec<Vec3>) {
    assert!(fit.whole || !fit.skirt, "{id}: a skirt hangs on a trunk that goes as a whole");
    let s = &h.skeleton;
    let bones = s.bones.len();
    let (mat, mut made) = Made::load(id, s);
    // Through a coat the joints of trunk and legs are guessed, hers a hand too low. The figure is the body it is
    // worn on, and that one's are known; it stands a little further back or forth, as neck and arms tell
    if let Some(body) = fit.under {
        let (_, own) = Made::load(body, s);
        let seen = ["neck", "head", "upper_arm_l", "upper_arm_r"];
        let shift = seen.iter().map(|n| made.joints[*n].z - own.joints[*n].z).sum::<f32>() / seen.len() as f32;
        for (name, at) in own.joints {
            let stem = name.trim_end_matches("_l").trim_end_matches("_r");
            if ["hips", "spine", "spine_b", "chest", "upper_leg", "lower_leg", "foot", "toe"].contains(&stem) {
                made.joints.insert(name, at + Vec3::Z * shift);
            }
        }
    }
    let to_bind = transforms(h, &made);
    let back: Vec<Affine3A> = to_bind.iter().map(Affine3A::inverse).collect();
    let skin: Vec<Sample> = h.samples();
    let dense = |w: &[(usize, f32)]| {
        let mut out = vec![0.0; bones];
        w.iter().for_each(|&(b, v)| out[b] += v);
        let total: f32 = out.iter().sum();
        out.iter_mut().for_each(|v| *v /= total.max(1e-9));
        out
    };
    let normal = |m: &Affine3A, n: Vec3| (m.matrix3.inverse().transpose() * n).normalize_or(n);

    // One vertex per place
    let (of, count) = welded(&made.mesh);
    let mut first = vec![usize::MAX; count];
    of.iter().enumerate().rev().for_each(|(v, &k)| first[k] = v);
    let points: Vec<(Vec3, Vec3)> = first.iter().map(|&v| (made.mesh.pos[v], made.mesh.nrm[v])).collect();

    // Our skin, brought to where the made body stands: there it tells every vertex its bones
    let posed: Vec<(Vec3, Vec3, &[(usize, f32)])> = skin
        .iter()
        .map(|s| {
            let m = mixed(&back, &dense(&s.weights));
            (m.transform_point3(s.pos), normal(&m, s.nrm), &s.weights[..])
        })
        .collect();
    let mut weights = carried(&points, &posed, bones);
    // And once more where our skin rests, now that the made body can be brought there
    let rest: Vec<(Vec3, Vec3, &[(usize, f32)])> = skin.iter().map(|s| (s.pos, s.nrm, &s.weights[..])).collect();
    let place = |weights: &[Vec<f32>]| -> Vec<(Vec3, Vec3)> {
        let at = |(&(p, n), w): (&(Vec3, Vec3), &Vec<f32>)| {
            let m = mixed(&to_bind, w);
            (m.transform_point3(p), normal(&m, n))
        };
        points.iter().zip(weights).map(at).collect()
    };
    weights = carried(&place(&weights), &rest, bones);

    // What does not move on its own goes with what it hangs on
    let fixed = |name: &str| {
        let finger = FINGERS.iter().any(|f| name.starts_with(f));
        (finger && !moves.fingers) || (name.starts_with("jaw") && !moves.jaw) || (FACE.contains(&name) && name != "head" && name != "jaw")
    };
    for w in &mut weights {
        for b in (0..bones).rev().filter(|&b| fixed(&s.bones[b].name)) {
            w[s.bones[b].parent.expect("not the hips")] += w[b];
            w[b] = 0.0;
        }
    }
    // Smoothed along the made skin, which our skin knows nothing of
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); count];
    for t in made.mesh.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if a != b {
                around[a].push(b);
                around[b].push(a);
            }
        }
    }
    for _ in 0..3 {
        let next: Vec<Vec<f32>> = (0..count)
            .into_par_iter()
            .map(|v| {
                let share = 0.5 / around[v].len().max(1) as f32;
                let mut w: Vec<f32> = weights[v].iter().map(|w| w * if around[v].is_empty() { 1.0 } else { 0.5 }).collect();
                around[v].iter().for_each(|&n| w.iter_mut().zip(&weights[n]).for_each(|(w, o)| *w += o * share));
                w
            })
            .collect();
        weights = next;
    }
    // No bone of the other side, but where the legs meet
    let at = place(&weights);
    for (w, (p, _)) in weights.iter_mut().zip(&at) {
        for (b, bone) in s.bones.iter().enumerate() {
            let other = (bone.name.ends_with("_l") && p.x > 0.0) || (bone.name.ends_with("_r") && p.x < 0.0);
            if other {
                w[b] *= (1.0 - (p.x.abs() - 0.01) / 0.03).clamp(0.0, 1.0);
            }
        }
        // Four bones move a vertex in the game: the place is made with those
        let skin = skin_from(&w.iter().copied().enumerate().collect::<Vec<_>>());
        w.fill(0.0);
        skin.bones.iter().zip(skin.weights).for_each(|(&b, v)| w[usize::from(b)] += f32::from(v) / 255.0);
    }
    let mut at = place(&weights);
    // How much of a vertex is laid along our bones
    let mut bent = vec![1.0f32; count];
    if fit.whole {
        let legs = |of: &dyn Fn(&str) -> Vec3| (of("upper_leg_l") + of("upper_leg_r")) * 0.5;
        let bind = s.world(&s.bind());
        let ours = |n: &str| Vec3::from(bind[s.find(n)].translation);
        let (from, to) = (legs(&|n| made.joints[n]), legs(&ours));
        let ground = made.mesh.pos.iter().map(|p| p.y).fold(f32::INFINITY, f32::min);
        let tall = to.y / (from.y - ground).max(0.1);
        let hips = s.find("hips");
        // Bone by bone the trunk is turned and squeezed a little differently from one bone to the next. A body
        // follows that, it lies on the bones; cloth a hand away from them comes out in steps, row by row
        let (neck, to_neck) = (made.joints["neck"], ours("neck"));
        let span = (neck.y - from.y).max(0.1);
        let wide = ours("upper_arm_r").x / made.joints["upper_arm_r"].x.max(0.05);
        let whole = |p: Vec3| {
            if fit.skirt && p.y <= from.y {
                return to + (p - from) * Vec3::new(1.0, tall, 1.0);
            }
            // Without a skirt the piece ends about at the hips: the little below them goes on as the trunk does
            let t = ((p.y - from.y) / span).clamp(-0.3, 1.2);
            let lean = (to.z - from.z) + ((to_neck.z - neck.z) - (to.z - from.z)) * t;
            Vec3::new(to.x + (p.x - from.x) * (1.0 + (wide - 1.0) * t.min(1.0)), to.y + (p.y - from.y) * (to_neck.y - to.y) / span, p.z + lean)
        };
        let region = regions(s);
        for (((at, w), (p, _)), bent) in at.iter_mut().zip(&mut weights).zip(&points).zip(&mut bent) {
            let arms: Vec<f32> = w.iter().zip(&region).map(|(w, r)| if *r == 0 { *w } else { 0.0 }).collect();
            let total: f32 = arms.iter().sum();
            let share = (total / w.iter().sum::<f32>().max(1e-6)).clamp(0.0, 1.0);
            *bent = share * share * (3.0 - 2.0 * share);
            let by_arm = if total > 0.0 { mixed(&to_bind, &arms.iter().map(|a| a / total).collect::<Vec<_>>()).transform_point3(*p) } else { whole(*p) };
            at.0 = whole(*p).lerp(by_arm, *bent);
            let free = if fit.skirt { ((from.y + HANG - p.y) / (2.0 * HANG)).clamp(0.0, 1.0) } else { 0.0 };
            let free = free * free * (3.0 - 2.0 * free);
            if free > 0.0 {
                w.iter_mut().for_each(|w| *w *= 1.0 - free);
                w[hips] += free;
            }
        }
    }

    let mut mesh = made.mesh;
    let stood = mesh.pos.clone();
    for (v, &k) in of.iter().enumerate() {
        let m = mixed(&to_bind, &weights[k]);
        mesh.pos[v] = at[k].0;
        mesh.nrm[v] = mesh.nrm[v].lerp(normal(&m, mesh.nrm[v]), bent[k]).normalize_or(mesh.nrm[v]);
    }
    mesh.skin = of.iter().map(|&k| skin_from(&weights[k].iter().copied().enumerate().collect::<Vec<_>>())).collect();
    (mat, mesh, stood)
}

/// Where a made body ends and a part of our own body goes on: what lies beyond the point, along the direction,
/// is ours. Our part starts `LAP` before it, inside the made sleeve or collar.
#[derive(Clone, Copy)]
pub struct Seam {
    pub at: Vec3,
    pub dir: Vec3,
}

/// How far our part reaches into the made body
pub const LAP: f32 = 0.03;

impl Seam {
    /// A little above the wrist. Our hand has fingers, a made one has none.
    pub fn wrist(h: &Human, left: bool) -> Self {
        let side = if left { "_l" } else { "_r" };
        let (elbow, wrist) = (joint(h, &format!("lower_arm{side}")), joint(h, &format!("hand{side}")));
        let dir = (wrist - elbow).normalize();
        Self { at: wrist - dir * 0.02, dir }
    }

    /// Half way up the neck. Our head has a jaw, lids and eyes that move, a made one has none.
    pub fn neck(h: &Human) -> Self {
        let (neck, head) = (joint(h, "neck"), joint(h, "head"));
        Self { at: neck.lerp(head, 0.5), dir: (head - neck).normalize() }
    }

    /// How far beyond the seam a place is.
    pub fn beyond(&self, p: Vec3) -> f32 {
        (p - self.at).dot(self.dir)
    }
}

fn joint(h: &Human, bone: &str) -> Vec3 {
    let s = &h.skeleton;
    s.world(&s.bind())[s.find(bone)].translation.into()
}

/// How far from the axis of a seam the part beyond it reaches.
#[derive(Clone, Copy)]
struct Reach {
    /// Within this, all beyond the seam is the part, whatever it hangs on: a hand made beside the thigh
    all: f32,
    /// What hangs on the part's bones is only the part if it is of one piece with something this near the axis: a
    /// tank behind the shoulder is no head
    core: f32,
    /// Triangles across the seam are divided along it: a straight rim, however large they are. Without, they go
    /// whole
    exact: bool,
}

/// How far beyond a seam a point still counts as on it
const ON: f32 = 1e-5;

/// Whether a cut takes this triangle if it reaches over the seam.
fn taken(m: &MeshData, t: &[u32; 3], seam: Seam, bones: &[usize], reach: Reach) -> bool {
    let hangs = |v: u32| {
        let s = &m.skin[v as usize];
        s.bones.iter().zip(s.weights).filter(|b| bones.contains(&usize::from(*b.0))).map(|b| u32::from(b.1)).sum::<u32>()
    };
    let c = t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
    let near = (c - seam.at).reject_from(seam.dir).length() < reach.all && seam.beyond(c) < 3.0 * reach.all;
    near || t.iter().map(|&v| hangs(v)).sum::<u32>() > 3 * 255 / 2
}

/// Divides the triangles `which` along the plane of the seam, so that a cut leaves what of them lies before it,
/// or so that there are points to move where the triangles are large. For a cut each new point is there twice,
/// with the bones of the corner on its side; `whole` it is one point of both sides, with the bones of both corners.
fn divide(m: &mut MeshData, seam: Seam, which: &dyn Fn(&MeshData, &[u32; 3]) -> bool, whole: bool) {
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mut idx = Vec::with_capacity(m.idx.len());
    for t in tris {
        let far = t.map(|i| seam.beyond(m.pos[i as usize]));
        let across = far.iter().any(|f| *f > ON) && far.iter().any(|f| *f < -ON);
        if !across || !which(m, &t) {
            idx.extend(t);
            continue;
        }
        let (mut before, mut beyond) = (Vec::new(), Vec::new());
        for k in 0..3 {
            let (a, b, fa, fb) = (t[k], t[(k + 1) % 3], far[k], far[(k + 1) % 3]);
            if fa > ON { beyond.push(a) } else { before.push(a) }
            if (fa > ON) != (fb > ON) {
                // From the corner before the seam, so that both triangles at this edge find the same point
                let (lo, hi, share) = if fa > ON { (b as usize, a as usize, fb / (fb - fa)) } else { (a as usize, b as usize, fa / (fa - fb)) };
                let (at, n, uv) = (m.pos[lo].lerp(m.pos[hi], share), m.nrm[lo].lerp(m.nrm[hi], share).normalize_or(m.nrm[lo]), m.uv[lo].lerp(m.uv[hi], share));
                if whole {
                    let mut mix: HashMap<usize, f32> = HashMap::new();
                    for (corner, part) in [(lo, 1.0 - share), (hi, share)] {
                        let s = m.skin[corner];
                        s.bones.iter().zip(s.weights).for_each(|(&b, w)| *mix.entry(usize::from(b)).or_default() += f32::from(w) * part);
                    }
                    let v = m.push(at, n, uv);
                    m.skin.push(skin_from(&mix.into_iter().collect::<Vec<_>>()));
                    before.push(v);
                    beyond.push(v);
                    continue;
                }
                for (side, corner) in [(&mut before, lo), (&mut beyond, hi)] {
                    side.push(m.push(at, n, uv));
                    m.skin.push(m.skin[corner]);
                }
            }
        }
        for side in [before, beyond] {
            for k in 1..side.len().saturating_sub(1) {
                idx.extend([side[0], side[k], side[k + 1]]);
            }
        }
    }
    m.idx = idx;
}

/// Ends a piece straight at the height `high`: nothing of it is left above. Trousers end so at their belt.
pub fn topped(m: &mut MeshData, high: f32) {
    divide(m, Seam { at: Vec3::Y * high, dir: Vec3::Y }, &|_, _| true, false);
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().map(|&i| m.pos[i as usize].y).sum::<f32>() / 3.0 < high).flatten().copied().collect();
    *m = crate::mb::used(m);
}

/// The edges of a piece that have a triangle on one side only, whatever seams the picture has: its rims and
/// those of its holes, each the way its triangle goes along it.
pub fn rims(m: &MeshData) -> Vec<(u32, u32)> {
    let (of, _) = welded(m);
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    let mut times: HashMap<(usize, usize), u32> = HashMap::new();
    for (a, b) in m.idx.as_chunks::<3>().0.iter().flat_map(edges) {
        let (a, b) = (of[a as usize], of[b as usize]);
        *times.entry((a.min(b), a.max(b))).or_default() += 1;
    }
    let open = |&(a, b): &(u32, u32)| {
        let (x, y) = (of[a as usize], of[b as usize]);
        x != y && times[&(x.min(y), x.max(y))] == 1
    };
    m.idx.as_chunks::<3>().0.iter().flat_map(edges).filter(open).collect()
}

/// Keeps the picture of a thinned piece inside what the figure's own skin shows of it. A figure's picture is
/// many small islands side by side, shirt beside cloth beside skin, with nothing between them. Where the rim of
/// an island was a curved line, a triangle of the thinned skin has a straight one and shows a sliver of the next
/// island: light lines in dark cloth, as if one saw through it. `own` names the figure's triangles that the
/// piece may show (`islands`). A triangle of the piece that shows more draws its picture together, towards the
/// middle of what it may show, until nothing else is left in it; it has corners of its own then. How many.
pub fn within(may: &Islands, m: &mut MeshData) -> usize {
    use glam::Vec2;
    let size = Vec2::new(may.w as f32, may.h as f32);
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let (mut idx, mut drawn) = (Vec::with_capacity(m.idx.len()), 0);
    for t in tris {
        let uv = t.map(|i| m.uv[i as usize]);
        // Every other texel of it
        let long = (0..3).map(|k| ((uv[(k + 1) % 3] - uv[k]) * size).length()).fold(0.0, f32::max);
        let n = ((long / 2.0) as usize).clamp(3, 64);
        let places: Vec<[f32; 2]> = (0..=n).flat_map(|i| (0..=n - i).map(move |j| [i as f32 / n as f32, j as f32 / n as f32])).collect();
        let at = |uv: &[Vec2; 3], s: &[f32; 2]| uv[0] + (uv[1] - uv[0]) * s[0] + (uv[2] - uv[0]) * s[1];
        let good: Vec<Vec2> = places.iter().map(|s| at(&uv, s)).filter(|p| may.has(*p)).collect();
        if good.len() == places.len() || good.is_empty() {
            idx.extend(t);
            continue;
        }
        let mid = good.iter().sum::<Vec2>() / good.len() as f32;
        let mid = *good.iter().min_by(|a, b| a.distance_squared(mid).total_cmp(&b.distance_squared(mid))).expect("one");
        let fits = |by: f32| places.iter().all(|s| may.has(at(&uv.map(|c| mid + (c - mid) * by), s)));
        let by = [0.85, 0.7, 0.55, 0.4, 0.25, 0.1].into_iter().find(|by| fits(*by)).unwrap_or(0.0);
        for (&v, c) in t.iter().zip(uv) {
            let (p, nrm, skin) = (m.pos[v as usize], m.nrm[v as usize], m.skin[v as usize]);
            m.skin.push(skin);
            idx.push(m.push(p, nrm, mid + (c - mid) * by));
        }
        drawn += 1;
    }
    m.idx = idx;
    *m = crate::mb::used(m);
    drawn
}

/// Turns the triangles of a piece so that neighbours across an edge show the same side, whatever seams the
/// picture has, and all that hangs together shows the side that most of it shows by the normals of its points.
/// A triangle judged by its own normals alone is turned away where those are poor, and one looks through the
/// cloth there: a slit, as long and thin as the triangle. How many were turned.
pub fn one_side(m: &mut MeshData) -> usize {
    let (of, _) = welded(m);
    let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
    let mut along: HashMap<(usize, usize), Vec<(usize, bool)>> = HashMap::new();
    for (i, t) in tris.iter().enumerate() {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if a != b {
                along.entry((a.min(b), a.max(b))).or_default().push((i, a < b));
            }
        }
    }
    // Two that go along their edge the same way show different sides
    let mut beside: Vec<Vec<(usize, bool)>> = vec![Vec::new(); tris.len()];
    for pair in along.values().filter(|p| p.len() == 2) {
        let ((i, x), (j, y)) = (pair[0], pair[1]);
        beside[i].push((j, x == y));
        beside[j].push((i, x == y));
    }
    let side = |i: usize| {
        let [a, b, c] = tris[i].map(|v| m.pos[v as usize]);
        (b - a).cross(c - a).dot(tris[i].iter().map(|&v| m.nrm[v as usize]).sum::<Vec3>().normalize_or_zero())
    };
    let mut turn: Vec<Option<bool>> = vec![None; tris.len()];
    let mut out = vec![false; tris.len()];
    for first in 0..tris.len() {
        if turn[first].is_some() {
            continue;
        }
        turn[first] = Some(false);
        let (mut part, mut next, mut vote) = (vec![first], 0, 0.0f32);
        while next < part.len() {
            let i = part[next];
            next += 1;
            let mine = turn[i] == Some(true);
            vote += if mine { -side(i) } else { side(i) };
            for &(j, other) in &beside[i] {
                if turn[j].is_none() {
                    turn[j] = Some(mine != other);
                    part.push(j);
                }
            }
        }
        part.iter().for_each(|&i| out[i] = (turn[i] == Some(true)) != (vote < 0.0));
    }
    m.idx.as_chunks_mut::<3>().0.iter_mut().zip(&out).filter(|t| *t.1).for_each(|(t, _)| t.swap(1, 2));
    out.iter().filter(|o| **o).count()
}

/// What of a figure's picture a piece may show (`within`): the islands of the figure's own triangles that were
/// named, and a texel around them.
pub struct Islands {
    w: i32,
    h: i32,
    shown: Vec<bool>,
}

impl Islands {
    pub fn has(&self, uv: glam::Vec2) -> bool {
        let at = |v: f32, n: i32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as i32;
        self.shown[(at(uv.y, self.h) * self.w + at(uv.x, self.w)) as usize]
    }
}

/// The islands of the figure's triangles that `own` names.
pub fn islands(figure: &Figure, own: &dyn Fn(&Patch) -> bool) -> Islands {
    use glam::Vec2;
    let (w, h) = (figure.picture.width as i32, figure.picture.height as i32);
    let size = Vec2::new(w as f32, h as f32);
    let mut shown = vec![false; (w * h) as usize];
    for t in figure.mesh.idx.as_chunks::<3>().0.iter().filter(|t| own(&figure.patch(&figure.mesh, t))) {
        let [a, b, c] = t.map(|i| figure.mesh.uv[i as usize] * size);
        let (lo, hi) = (a.min(b).min(c).floor() - 1.0, a.max(b).max(c).ceil() + 1.0);
        for y in lo.y as i32..=hi.y as i32 {
            for x in lo.x as i32..=hi.x as i32 {
                let p = Vec2::new(x as f32 + 0.5, y as f32 + 0.5);
                // A texel beyond an edge still shows what is on this side of it
                let off = |a: Vec2, b: Vec2, c: Vec2| (b - a).perp_dot(p - a) * (b - a).perp_dot(c - a).signum() / (b - a).length().max(1e-6);
                if off(a, b, c) > -1.0 && off(b, c, a) > -1.0 && off(c, a, b) > -1.0 {
                    shown[(y.rem_euclid(h) * w + x.rem_euclid(w)) as usize] = true;
                }
            }
        }
    }
    Islands { w, h, shown }
}

/// How deep the closing of a hole lies behind its rim: one looks into a sleeve, not onto a lid.
const SUNK: f32 = 0.03;

/// Takes away the triangles beyond the seam that mostly hang on `bones`, and closes the hole with the picture
/// and the bones of its rim.
fn cut(m: &mut MeshData, seam: Seam, bones: &[usize], reach: Reach) {
    if reach.exact {
        divide(m, seam, &|m, t| taken(m, t, seam, bones, reach), false);
    }
    let (of, _) = welded(m);
    let off = |p: Vec3| (p - seam.at).reject_from(seam.dir).length();
    let tris = m.idx.as_chunks::<3>().0;
    let centre = |t: &[u32; 3]| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
    // Whatever reaches over the plane: by their middles, the triangles from a wide cuff in to the wrist would
    // stay as a crown of teeth
    let over = if reach.exact { ON } else { 0.0 };
    let mut gone: Vec<bool> = tris.iter().map(|t| t.iter().any(|&i| seam.beyond(m.pos[i as usize]) > over) && taken(m, t, seam, bones, reach)).collect();
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    if reach.core.is_finite() {
        // Pieces of what would go, across the edges of the mesh
        let mut piece: Vec<usize> = (0..tris.len()).collect();
        fn root(of: &mut [usize], mut i: usize) -> usize {
            while of[i] != i {
                of[i] = of[of[i]];
                i = of[i];
            }
            i
        }
        let mut at: HashMap<(usize, usize), usize> = HashMap::new();
        for (i, t) in tris.iter().enumerate().filter(|t| gone[t.0]) {
            for (a, b) in edges(t).map(|(a, b)| (of[a as usize], of[b as usize])) {
                if let Some(&j) = at.get(&(b, a)).or(at.get(&(a, b))) {
                    let (x, y) = (root(&mut piece, i), root(&mut piece, j));
                    piece[x] = y;
                }
                at.insert((a, b), i);
            }
        }
        let inner: HashSet<usize> = (0..tris.len()).filter(|&i| gone[i] && off(centre(&tris[i])) < reach.core).map(|i| root(&mut piece, i)).collect();
        for i in 0..tris.len() {
            gone[i] = gone[i] && inner.contains(&root(&mut piece, i));
        }
    }
    let (lost, kept): (Vec<_>, Vec<_>) = tris.iter().zip(&gone).partition(|t| *t.1);
    let (gone, kept): (Vec<[u32; 3]>, Vec<[u32; 3]>) = (lost.into_iter().map(|t| *t.0).collect(), kept.into_iter().map(|t| *t.0).collect());
    let lost: HashSet<(usize, usize)> = gone.iter().flat_map(edges).map(|(a, b)| (of[a as usize], of[b as usize])).collect();
    let rim: Vec<(u32, u32)> = kept.iter().flat_map(edges).filter(|&(a, b)| lost.contains(&(of[b as usize], of[a as usize]))).collect();
    m.idx = kept.into_iter().flatten().collect();
    // A straight edge: the rim comes to lie in the plane where it is near it, and with it all that is left of
    // the part itself
    let edge: HashSet<usize> = rim.iter().flat_map(|e| [of[e.0 as usize], of[e.1 as usize]]).collect();
    for (p, v) in m.pos.iter_mut().zip(&of) {
        let far = seam.beyond(*p);
        if (edge.contains(v) && far.abs() < 0.03) || (far > 0.0 && off(*p) < reach.all && far < 3.0 * reach.all) {
            *p -= seam.dir * far;
        }
    }
    // Every hole is closed on its own: a neck and a strap beside it are two
    let mut hole: HashMap<usize, usize> = edge.iter().map(|&v| (v, v)).collect();
    let root = |hole: &HashMap<usize, usize>, mut v: usize| {
        while hole[&v] != v {
            v = hole[&v];
        }
        v
    };
    for &(a, b) in &rim {
        let (a, b) = (root(&hole, of[a as usize]), root(&hole, of[b as usize]));
        hole.insert(a, b);
    }
    let mut middle: HashMap<usize, (Vec3, f32)> = HashMap::new();
    for &(a, _) in &rim {
        let at = middle.entry(root(&hole, of[a as usize])).or_default();
        *at = (at.0 + m.pos[a as usize], at.1 + 1.0);
    }
    for (a, b) in rim {
        let (sum, count) = middle[&root(&hole, of[a as usize])];
        let c = m.push(sum / count - seam.dir * SUNK, seam.dir, (m.uv[a as usize] + m.uv[b as usize]) * 0.5);
        m.skin.push(m.skin[a as usize]);
        m.idx.extend([b, a, c]);
    }
}

fn found(h: &Human, names: &[&str]) -> Vec<usize> {
    names.iter().map(|n| h.skeleton.find(n)).collect()
}

/// Widens the made body before a seam where it is narrower than our part that goes into it there: no made wrist
/// comes through our glove, no collar through our neck. `out` is how far off our skin it has to stay.
fn around(m: &mut MeshData, h: &Human, seam: Seam, out: f32, exact: bool) {
    let off = |p: Vec3| (p - seam.at).reject_from(seam.dir).length();
    if exact {
        // Large triangles have no points where our part is: rings of them at the seam and where our part begins
        let near = |m: &MeshData, t: &[u32; 3]| off(t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0) < 0.12;
        divide(m, seam, &near, true);
        divide(m, Seam { at: seam.at - seam.dir * LAP, dir: seam.dir }, &near, true);
    }
    let skin: Vec<Sample> = h.samples().into_iter().filter(|s| seam.beyond(s.pos).abs() < LAP + 0.03 && off(s.pos) < 0.12).collect();
    for p in &mut m.pos {
        let far = seam.beyond(*p);
        if far < -LAP - 0.01 || far > 0.002 || off(*p) > 0.1 {
            continue;
        }
        let Some(s) = skin.iter().min_by(|a, b| a.pos.distance_squared(*p).total_cmp(&b.pos.distance_squared(*p))) else { continue };
        let under = out - (*p - s.pos).dot(s.nrm);
        if under > 0.0 && under < 0.03 {
            // From nothing where our part begins
            *p += s.nrm * under * ((far + LAP + 0.01) / 0.01).clamp(0.0, 1.0);
        }
    }
}

/// Ends the made arms at the wrist seams and closes the sleeves there, for our own hands, which are `thick`
/// with what they wear.
pub fn handless(m: &mut MeshData, h: &Human, thick: f32) {
    hands_off(m, h, thick, false);
}

fn hands_off(m: &mut MeshData, h: &Human, thick: f32, exact: bool) {
    let hands = hand_bones();
    for left in [true, false] {
        let side = if left { "_l" } else { "_r" };
        let mut bones = found(h, &hands.iter().map(String::as_str).filter(|n| n.ends_with(side)).collect::<Vec<_>>());
        bones.extend(found(h, &[&format!("lower_arm{side}"), &format!("twist{side}")]));
        around(m, h, Seam::wrist(h, left), thick + 0.0015, exact);
        cut(m, Seam::wrist(h, left), &bones, Reach { all: 0.1, core: f32::INFINITY, exact });
    }
}

/// Ends the made body at the neck seam and closes the collar there, for our own head. What it carries beside
/// the head stays, though it hangs on the same bones: the head is what the line through neck and head meets.
pub fn headless(m: &mut MeshData, h: &Human) {
    head_off(m, h, false);
}

fn head_off(m: &mut MeshData, h: &Human, exact: bool) {
    // Between the points of a ring the collar is straight and the neck round: more room where the rings are all
    around(m, h, Seam::neck(h), if exact { 0.004 } else { 0.0015 }, exact);
    cut(m, Seam::neck(h), &found(h, &FACE.iter().copied().chain(["neck"]).collect::<Vec<_>>()), Reach { all: 0.0, core: 0.05, exact });
}

/// A made body in the pieces that the game colours, shows and hides each on its own: all of them have the one
/// picture of the body and meet along edges of its mesh.
pub struct Clothes {
    pub mat: MatId,
    /// Collar, sleeves and all down to the belt, in a light colour for the game's tint
    pub shirt: MeshData,
    /// Belt and trousers down to the boots
    pub trousers: MeshData,
    pub boots: MeshData,
    /// How light the shirt's picture is, 0 to 1 in red, green and blue: what a tint has to work with
    #[cfg_attr(not(test), allow(dead_code))]
    pub shirt_colour: Vec3,
}

const SHIRT: u8 = 0;
const TROUSERS: u8 = 1;
const BOOTS: u8 = 2;

/// The made body `id` without head and hands, in at most `triangles`, by its clothes. Sleeves are shirt, thighs
/// trousers and feet boots; between them the colours of the picture say where one ends, as the nearer of the
/// colours that these have.
pub fn clothes(id: &str, h: &Human, triangles: usize) -> Clothes {
    let (mat, mesh) = bound(id, h, Moves { fingers: false, jaw: false });
    let picture = crate::made::image(&format!("{id}:diff")).unwrap_or_else(|e| panic!("{e}"));
    let texel = |uv: glam::Vec2| {
        let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
        let i = (at(uv.y, picture.height) * picture.width as usize + at(uv.x, picture.width)) * 4;
        Vec3::new(f32::from(picture.pixels[i]), f32::from(picture.pixels[i + 1]), f32::from(picture.pixels[i + 2])) / 255.0
    };
    // The colour of a triangle: its middle and half way to each corner
    let colour = |m: &MeshData, t: &[u32; 3]| {
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let mid = (a + b + c) / 3.0;
        [mid, mid.lerp(a, 0.5), mid.lerp(b, 0.5), mid.lerp(c, 0.5)].map(texel).iter().sum::<Vec3>() / 4.0
    };
    // Made skin left before a seam, a neck inside a wide collar or a chin grown into it, would show beside ours in
    // the tone of the picture
    let seams: [(Seam, f32, f32); 3] = [(Seam::neck(h), 0.1, 0.1), (Seam::wrist(h, true), 0.08, 0.06), (Seam::wrist(h, false), 0.08, 0.06)];
    let before = |m: &MeshData, t: &[u32; 3], seams: &[(Seam, f32, f32)]| {
        let at = t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
        seams.iter().any(|(s, before, off)| s.beyond(at) > -*before && (at - s.at).reject_from(s.dir).length() < *off)
    };
    let skin = |c: Vec3| c.x - c.z > 0.12 && c.x > c.y;
    // It becomes cloth: a small piece of the collar's picture, the lightest and plainest there is
    let cover = |m: &mut MeshData| {
        let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
        let plain = |t: &&[u32; 3]| {
            let c = colour(m, t);
            let spread = t.iter().map(|&i| texel(m.uv[i as usize]).distance(c)).fold(0.0, f32::max);
            c.min_element() - 3.0 * spread - 3.0 * (c.max_element() - c.min_element())
        };
        let Some(cloth) = tris.iter().filter(|t| before(m, t, &seams[..1]) && !skin(colour(m, t))).max_by(|a, b| plain(a).total_cmp(&plain(b))).copied() else { return };
        let uvs = cloth.map(|i| m.uv[i as usize]);
        let mid = (uvs[0] + uvs[1] + uvs[2]) / 3.0;
        for (k, t) in tris.iter().enumerate() {
            if !(before(m, t, &seams) && skin(colour(m, t))) {
                continue;
            }
            for (c, &i) in t.iter().enumerate() {
                let i = i as usize;
                m.idx[3 * k + c] = m.push(m.pos[i], m.nrm[i], mid.lerp(uvs[c], 0.2));
                m.skin.push(m.skin[i]);
            }
        }
    };
    // Thinned out before it is cut, so that the rims stay straight; once more to use what head and hands took
    let ends = |target: usize| {
        let mut m = crate::scan::simplify(&mesh, target);
        hands_off(&mut m, h, 0.0, true);
        head_off(&mut m, h, true);
        cover(&mut m);
        m
    };
    let mut m = ends(triangles);
    let left = m.idx.len() / 3;
    if left < triangles * 19 / 20 {
        m = ends(triangles * triangles / left.max(1) * 19 / 20);
    }
    let s = &h.skeleton;
    let height = |bone: &str| joint(h, bone).y;
    // 0 sleeves, 1 trunk, 2 thighs, 3 shins, 4 feet
    let region = |name: &str| match name.rsplit_once('_').map_or(name, |n| if n.1 == "l" || n.1 == "r" { n.0 } else { name }) {
        "upper_leg" => 2,
        "lower_leg" => 3,
        "foot" | "toe" => 4,
        "hips" | "spine" | "spine_b" | "chest" | "neck" | "shoulder" => 1,
        _ if FACE.contains(&name) => 1,
        _ => 0,
    };
    let regions: Vec<usize> = s.bones.iter().map(|b| region(&b.name)).collect();
    let tris = m.idx.as_chunks::<3>().0;
    let seen: Vec<(usize, Vec3, Vec3)> = tris
        .iter()
        .map(|t| {
            let mut share = [0u32; 5];
            for &v in t {
                let k = &m.skin[v as usize];
                k.bones.iter().zip(k.weights).for_each(|(&b, w)| share[regions[usize::from(b)]] += u32::from(w));
            }
            let most = (0..5).max_by_key(|&r| share[r]).expect("five");
            (most, colour(&m, t), t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0)
        })
        .collect();
    let mean = |of: usize| {
        let (sum, n) = seen.iter().filter(|t| t.0 == of).fold((Vec3::ZERO, 0.0), |(s, n), t| (s + t.1, n + 1.0));
        assert!(n > 0.0, "{id}: nothing of it hangs on its {}", ["arms", "trunk", "thighs", "shins", "feet"][of]);
        sum / n
    };
    let (shirt, trousers, boots) = (mean(0), mean(2), mean(4));
    // What the picture may decide: below the middle of the trunk shirt or trousers, on the shins trousers or boots
    // Trousers may sit high: with a belt above the middle of the trunk, all above it was shirt, belt and all
    let belt = height("spine_b") + 0.06;
    let open = |t: &(usize, Vec3, Vec3)| match t.0 {
        1 if t.2.y < belt => Some((SHIRT, TROUSERS)),
        3 => Some((TROUSERS, BOOTS)),
        _ => None,
    };
    let nearer = |c: Vec3, a: (u8, Vec3), b: (u8, Vec3)| if c.distance_squared(a.1) <= c.distance_squared(b.1) { a.0 } else { b.0 };
    let mut label: Vec<u8> = seen
        .iter()
        .map(|t| match (t.0, open(t)) {
            (_, Some((SHIRT, _))) => nearer(t.1, (SHIRT, shirt), (TROUSERS, trousers)),
            (_, Some(_)) => nearer(t.1, (TROUSERS, trousers), (BOOTS, boots)),
            (0 | 1, None) => SHIRT,
            (2, None) => TROUSERS,
            _ => BOOTS,
        })
        .collect();
    // Triangles across an edge, whatever seams the picture has
    let (of, _) = welded(&m);
    let mut across: HashMap<(usize, usize), usize> = HashMap::new();
    let mut beside: Vec<Vec<usize>> = vec![Vec::new(); tris.len()];
    for (i, t) in tris.iter().enumerate() {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if let Some(&j) = across.get(&(b, a)) {
                beside[i].push(j);
                beside[j].push(i);
            }
            across.insert((a, b), i);
        }
    }
    // A stain is no trousers and a patch no shirt: what most around it are, it is too
    for _ in 0..4 {
        let next: Vec<u8> = (0..tris.len())
            .map(|i| {
                let Some((a, b)) = open(&seen[i]) else { return label[i] };
                let other = if label[i] == a { b } else { a };
                let (same, others) = beside[i].iter().fold((0u32, 0u32), |(s, o), &j| if label[j] == label[i] { (s + 1, o) } else { (s, o + (label[j] == other) as u32) });
                if others > same + 1 { other } else { label[i] }
            })
            .collect();
        label = next;
    }
    // Islands that touch nothing sure of their kind, but something of the other: a shadow under the belt
    let mut island: Vec<usize> = (0..tris.len()).collect();
    fn root(of: &mut [usize], mut i: usize) -> usize {
        while of[i] != i {
            of[i] = of[of[i]];
            i = of[i];
        }
        i
    }
    for i in 0..tris.len() {
        for &j in &beside[i] {
            if label[i] == label[j] {
                let (a, b) = (root(&mut island, i), root(&mut island, j));
                island[a] = b;
            }
        }
    }
    let roots: Vec<usize> = (0..tris.len()).map(|i| root(&mut island, i)).collect();
    let sure: HashSet<usize> = (0..tris.len()).filter(|&i| open(&seen[i]).is_none()).map(|i| roots[i]).collect();
    let touches: HashSet<usize> = (0..tris.len()).filter(|&i| beside[i].iter().any(|&j| label[j] != label[i])).map(|i| roots[i]).collect();
    for i in 0..tris.len() {
        if let Some((a, b)) = open(&seen[i]).filter(|_| !sure.contains(&roots[i]) && touches.contains(&roots[i])) {
            label[i] = if label[i] == a { b } else { a };
        }
    }
    // The picture is a patchwork: shirt lies beside trousers and skin in it. Thinned out, a triangle may have its
    // corners in two patches and shows what lies between them: a white speck on the trousers, one of skin or of
    // boot on a sleeve. Such a triangle gets one plain place of its own cloth
    let light = |c: Vec3| c.dot(Vec3::new(0.3, 0.6, 0.1));
    // A place for what has none of its own: the middle of the triangle that is most like the cloth
    let means = [shirt, trousers, boots];
    let home: Vec<Option<glam::Vec2>> = [SHIRT, TROUSERS, BOOTS]
        .iter()
        .map(|&which| {
            let like = |i: &usize| seen[*i].1.distance_squared(means[which as usize]);
            let sure = (0..tris.len()).filter(|&i| label[i] == which && open(&seen[i]).is_none());
            sure.min_by(|a, b| like(a).total_cmp(&like(b))).map(|i| tris[i].iter().map(|&v| m.uv[v as usize]).sum::<glam::Vec2>() / 3.0)
        })
        .collect();
    // Far lighter than the legs' cloth and grey: the shirt beside it in the picture, and white threads painted on
    // torn knees, which are white specks from a few steps away
    let shirt_grey = |c: Vec3| c.max_element() - c.min_element() < 0.12 && light(c) > light(trousers) + 0.2;
    // A leg seen through a slit in a cuff: lighter and redder than any cloth of the legs
    let bare = |c: Vec3| c.x - c.z > 0.22 && c.x > c.y + 0.04 && light(c) > light(trousers) + 0.04;
    let strange = |which: u8, c: Vec3| match which {
        TROUSERS => shirt_grey(c) || bare(c),
        // Laces and eyelets are light, too
        BOOTS => bare(c),
        _ => skin(c) || light(c) < 0.4 * light(shirt),
    };
    let plain = |t: &[u32; 3], which: u8| {
        const STEPS: usize = 6;
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let mid = (a + b + c) / 3.0;
        let at = |i: usize, j: usize, inside: f32| mid.lerp(a + (b - a) * (i as f32 / STEPS as f32) + (c - a) * (j as f32 / STEPS as f32), inside);
        let grid = |inside: f32| -> Vec<(glam::Vec2, Vec3)> { (0..=STEPS).flat_map(|i| (0..=STEPS - i).map(move |j| (i, j))).map(|(i, j)| (at(i, j, inside), texel(at(i, j, inside)))).collect() };
        // A sliver along the rim of a patch has the next patch on its edge only: looked for on the whole triangle
        let all = grid(1.0);
        let odd = all.iter().filter(|s| strange(which, s.1)).count();
        if odd < 2 {
            return None;
        }
        // Its new place not on its edges: there the patch ends. Where it is most like its cloth, or the cloth's own
        let inner = grid(0.7);
        let mean = means[which as usize];
        let own = inner.iter().filter(|s| !strange(which, s.1)).min_by(|x, y| x.1.distance_squared(mean).total_cmp(&y.1.distance_squared(mean)));
        own.filter(|s| s.1.distance(mean) < 0.12).map(|s| s.0).or(home[which as usize])
    };
    let piece = |which: u8| {
        let mut place = vec![u32::MAX; m.pos.len()];
        let mut out = MeshData::default();
        for (t, _) in tris.iter().zip(&label).filter(|t| *t.1 == which) {
            if let Some(spot) = plain(t, which) {
                // Not one point: the picture's directions are taken from the corners
                let texel = 1.5 / picture.width as f32;
                for (&i, by) in t.iter().zip([glam::Vec2::X, glam::Vec2::Y, glam::Vec2::NEG_ONE]) {
                    let i = i as usize;
                    let v = out.push(m.pos[i], m.nrm[i], spot + by * texel);
                    out.idx.push(v);
                    out.skin.push(m.skin[i]);
                }
                continue;
            }
            for &i in t {
                let i = i as usize;
                if place[i] == u32::MAX {
                    place[i] = out.push(m.pos[i], m.nrm[i], m.uv[i]);
                    out.skin.push(m.skin[i]);
                }
                out.idx.push(place[i]);
            }
        }
        out
    };
    let (mut top, mut legs, feet) = (piece(SHIRT), piece(TROUSERS), piece(BOOTS));
    hem(&mut top, &legs);
    hem(&mut legs, &feet);
    Clothes { mat, shirt: top, trousers: legs, boots: feet, shirt_colour: shirt }
}

/// What a triangle of a made figure hangs on most: 0 arms, 1 trunk, 2 thighs, 3 shins, 4 feet.
pub fn regions(s: &Skeleton) -> Vec<usize> {
    let region = |name: &str| match name.rsplit_once('_').map_or(name, |n| if n.1 == "l" || n.1 == "r" { n.0 } else { name }) {
        "upper_leg" => 2,
        "lower_leg" => 3,
        "foot" | "toe" => 4,
        "hips" | "spine" | "spine_b" | "chest" | "neck" | "shoulder" => 1,
        _ if FACE.contains(&name) => 1,
        _ => 0,
    };
    s.bones.iter().map(|b| region(&b.name)).collect()
}

/// One piece of clothing off a made figure that wears it over the body's own clothes: the figure `id` is bound
/// to `h` as a body is and ended at neck and wrists; of the rest stays what `keep` takes by region (`regions`),
/// place and colour of each triangle, nothing below the height `low`, where the piece gets a straight hem, and no
/// scraps: what is of one piece with less than a twentieth of the largest. At most `triangles`.
///
/// Before anything else the figure loses what one cannot see of it from outside (`outside`): the legs in a skirt
/// and its underside, the dark inner sides of collar and flaps, what lies in a fold. How it is bound says `fit`;
/// under a skirt, what is below the hips counts as seen only from beside and above. A piece with sleeves, whose
/// cuffs and hem are turned in: see `Figure` for one without.
pub fn worn(id: &str, h: &Human, triangles: usize, low: f32, fit: Fit, keep: &dyn Fn(usize, Vec3, Vec3) -> bool) -> (MatId, MeshData) {
    let figure = Figure::seen(id, h, fit);
    (figure.mat, figure.cut(&Cut { triangles, low, turned: true, mended: false }, keep))
}

/// A made figure that wears a piece over the body's own clothes: bound to one of ours (`bind`), and of it what
/// one sees from outside (`outside`). Whoever cuts a piece out of it can measure it first (`patches`): which
/// colour its sleeves have, where its cloth ends.
pub struct Figure<'a> {
    id: &'a str,
    h: &'a Human,
    pub mat: MatId,
    mesh: MeshData,
    picture: cooker::scene::Image,
    regions: Vec<usize>,
}

/// A triangle of a figure: what it hangs on most (`regions`), its middle, its colour in the figure's picture
/// and its area.
#[derive(Clone, Copy)]
pub struct Patch {
    pub region: usize,
    pub at: Vec3,
    pub colour: Vec3,
    pub area: f32,
}

/// How a piece is cut out of a figure (`Figure::cut`).
pub struct Cut {
    /// At most so many triangles
    pub triangles: usize,
    /// Nothing below this height: there the piece gets a straight hem
    pub low: f32,
    /// The rims that the cuts at cuffs and hem leave are turned in (`turned`). Without, the caller sees to all
    /// rims: those that `keep` leaves, armholes and neck, are not straight
    pub turned: bool,
    /// A small hole that `keep` left in the cloth is closed: lacing, a light seam, a stain in the colour of the shirt
    pub mended: bool,
}

impl<'a> Figure<'a> {
    pub fn seen(id: &'a str, h: &'a Human, fit: Fit) -> Self {
        Self::of(id, h, fit, true)
    }

    /// The same with all of its skin, also what one does not see from outside: for a piece with nothing under
    /// it, trousers, where the valley of a fold that is left out is a hole one looks through.
    pub fn all(id: &'a str, h: &'a Human, fit: Fit) -> Self {
        Self::of(id, h, fit, false)
    }

    fn of(id: &'a str, h: &'a Human, fit: Fit, outer: bool) -> Self {
        let (mat, mut mesh, stood) = bind(id, h, Moves { fingers: false, jaw: false }, fit);
        if outer {
            let skirt = joint(h, "upper_leg_r").y + HANG;
            // At full detail: thinned out, an inner side comes through the outer one in slivers
            let level: Vec<bool> = mesh.idx.as_chunks::<3>().0.iter().map(|t| fit.skirt && t.iter().map(|&i| mesh.pos[i as usize].y).sum::<f32>() / 3.0 < skirt).collect();
            let seen = outside(&MeshData { pos: stood, idx: mesh.idx.clone(), ..MeshData::default() }, &level);
            mesh.idx = mesh.idx.as_chunks::<3>().0.iter().zip(&seen).filter(|t| *t.1).flat_map(|t| *t.0).collect();
        }
        let mesh = crate::mb::used(&mesh);
        let picture = crate::made::image(&format!("{id}:diff")).unwrap_or_else(|e| panic!("{e}"));
        Self { id, h, mat, mesh, picture, regions: regions(&h.skeleton) }
    }

    /// The figure's skin at full detail.
    pub fn skin(&self) -> &MeshData {
        &self.mesh
    }

    /// The colour of the figure's picture at a place in it.
    pub fn colour(&self, uv: glam::Vec2) -> Vec3 {
        let picture = &self.picture;
        let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
        let i = (at(uv.y, picture.height) * picture.width as usize + at(uv.x, picture.width)) * 4;
        Vec3::new(f32::from(picture.pixels[i]), f32::from(picture.pixels[i + 1]), f32::from(picture.pixels[i + 2])) / 255.0
    }

    /// A triangle of the figure, at full detail or thinned out.
    pub fn patch(&self, m: &MeshData, t: &[u32; 3]) -> Patch {
        let texel = |uv: glam::Vec2| self.colour(uv);
        let mut share = [0u32; 5];
        for &v in t {
            let k = &m.skin[v as usize];
            k.bones.iter().zip(k.weights).for_each(|(&b, w)| share[self.regions[usize::from(b)]] += u32::from(w));
        }
        let [a, b, c] = t.map(|i| m.uv[i as usize]);
        let mid = (a + b + c) / 3.0;
        let colour = [mid, mid.lerp(a, 0.5), mid.lerp(b, 0.5), mid.lerp(c, 0.5)].map(texel).iter().sum::<Vec3>() / 4.0;
        let [p, q, r] = t.map(|i| m.pos[i as usize]);
        Patch { region: (0..5).max_by_key(|&r| share[r]).expect("five"), at: t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0, colour, area: (q - p).cross(r - p).length() * 0.5 }
    }

    /// All triangles of the figure at full detail, head and hands too.
    pub fn patches(&self) -> Vec<Patch> {
        self.mesh.idx.as_chunks::<3>().0.iter().map(|t| self.patch(&self.mesh, t)).collect()
    }

    /// The piece: the figure ended at neck and wrists, and of the rest what `keep` takes by region, place and
    /// colour of each triangle, without scraps.
    pub fn cut(&self, cut: &Cut, keep: &dyn Fn(usize, Vec3, Vec3) -> bool) -> MeshData {
        let (id, triangles) = (self.id, cut.triangles);
        // Thinned out before it is cut, so that the rims stay straight: as often as it takes to use what is allowed
        let mut target = triangles * 3 / 2;
        let mut m = self.piece(cut, keep, target);
        for _ in 0..4 {
            let left = m.idx.len() / 3;
            assert!(left > 0, "{id}: nothing of it is the piece");
            if left <= triangles && left >= triangles * 9 / 10 {
                break;
            }
            target = target * triangles / left * 19 / 20;
            m = self.piece(cut, keep, target);
        }
        assert!(m.idx.len() / 3 <= triangles, "{id}: {} triangles", m.idx.len() / 3);
        m
    }

    /// The piece out of the figure thinned out to `target` triangles.
    fn piece(&self, cut: &Cut, keep: &dyn Fn(usize, Vec3, Vec3) -> bool, target: usize) -> MeshData {
        let (h, low) = (self.h, cut.low);
        let hem = Seam { at: Vec3::Y * low, dir: Vec3::NEG_Y };
        let mut m = crate::scan::simplify(&self.mesh, target);
        // A sleeve ends where its cloth does, straight across the arm: the wrist that comes out of it is thinner.
        // How wide the arm is, centimetre by centimetre back from the wrist
        let mut cuffs: Vec<Seam> = Vec::new();
        for left in [true, false] {
            let wrist = Seam::wrist(h, left);
            let off = |p: Vec3| (p - wrist.at).reject_from(wrist.dir).length();
            let mut wide = [0.0f32; 24];
            for p in m.pos.iter().filter(|p| off(**p) < ARM && (-0.24..=0.0).contains(&wrist.beyond(**p))) {
                let at = &mut wide[((-wrist.beyond(*p) * 100.0) as usize).min(23)];
                *at = at.max(off(*p));
            }
            let mut sleeve = wide[8..20].to_vec();
            sleeve.sort_by(f32::total_cmp);
            let end = wide.iter().position(|w| *w > sleeve[6] * 0.8).unwrap_or(0);
            let cuff = Seam { at: wrist.at - wrist.dir * (end as f32 * 0.01 + 0.025), dir: wrist.dir };
            divide(&mut m, cuff, &|m, t| off(t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0) < ARM, false);
            cuffs.push(cuff);
        }
        head_off(&mut m, h, true);
        divide(&mut m, hem, &|_, _| true, false);
        let tris = m.idx.as_chunks::<3>().0;
        let mut kept: Vec<bool> = tris
            .iter()
            .map(|t| {
                let Patch { region, at, colour, .. } = self.patch(&m, t);
                let hand = region == 0 && cuffs.iter().any(|c| c.beyond(at) > 0.0 && (at - c.at).reject_from(c.dir).length() < ARM);
                at.y > low && !hand && keep(region, at, colour)
            })
            .collect();
        let beside = beside(&m);
        // A stain is no hole and a light fold no shirt: what most around it are, it is too
        for _ in 0..2 {
            kept = (0..tris.len()).map(|i| {
                let same = beside[i].iter().filter(|&&j| kept[j] == kept[i]).count();
                let above = tris[i].iter().all(|&v| m.pos[v as usize].y > low - ON);
                if beside[i].len() == 3 && same == 0 && above { !kept[i] } else { kept[i] }
            }).collect();
        }
        fn root(of: &mut [usize], mut i: usize) -> usize {
            while of[i] != i {
                of[i] = of[of[i]];
                i = of[i];
            }
            i
        }
        // What is of one piece: the triangles that are kept, or those that are not
        let pieces = |kept: &[bool], which: bool| -> (Vec<usize>, HashMap<usize, usize>) {
            let mut island: Vec<usize> = (0..tris.len()).collect();
            for i in (0..tris.len()).filter(|&i| kept[i] == which) {
                for &j in beside[i].iter().filter(|&&j| kept[j] == which) {
                    let (a, b) = (root(&mut island, i), root(&mut island, j));
                    island[a] = b;
                }
            }
            let mut size: HashMap<usize, usize> = HashMap::new();
            (0..tris.len()).filter(|&i| kept[i] == which).for_each(|i| *size.entry(root(&mut island, i)).or_default() += 1);
            let of = (0..tris.len()).map(|i| root(&mut island, i)).collect();
            (of, size)
        };
        if cut.mended {
            // A hole has cloth all around it: no rim of the figure's own, and nothing of it below the hem
            let (of, size) = pieces(&kept, false);
            let most = pieces(&kept, true).1.values().copied().max().unwrap_or(0);
            let mut open: HashSet<usize> = HashSet::new();
            for i in (0..tris.len()).filter(|&i| !kept[i]) {
                if beside[i].len() < 3 || tris[i].iter().any(|&v| m.pos[v as usize].y < low + ON) {
                    open.insert(of[i]);
                }
            }
            for i in 0..tris.len() {
                if !kept[i] && !open.contains(&of[i]) && size[&of[i]] * 40 < most {
                    kept[i] = true;
                }
            }
        }
        let (of, size) = pieces(&kept, true);
        let most = size.values().copied().max().unwrap_or(0);
        let idx: Vec<u32> = (0..tris.len()).filter(|&i| kept[i] && size[&of[i]] * 20 >= most).flat_map(|i| tris[i]).collect();
        m.idx = idx;
        if cut.turned {
            cuffs.iter().for_each(|c| turned(&mut m, *c, 0.006));
            turned(&mut m, Seam { at: ((joint(h, "upper_leg_l") + joint(h, "upper_leg_r")) * 0.5).with_y(low), dir: Vec3::NEG_Y }, 0.012);
        }
        crate::mb::used(&m)
    }
}

/// How far from the axis of the forearm a sleeve and the hand in it reach at most
const ARM: f32 = 0.12;

/// Turns the rim that a cut along the seam's plane left inwards by `deep`, towards the seam's axis: there one sees
/// cloth that has a thickness, and not the edge of a shell.
fn turned(m: &mut MeshData, seam: Seam, deep: f32) {
    let (of, _) = welded(m);
    let mut times: HashMap<(usize, usize), u32> = HashMap::new();
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    for (a, b) in m.idx.as_chunks::<3>().0.iter().flat_map(edges) {
        let (a, b) = (of[a as usize], of[b as usize]);
        *times.entry((a.min(b), a.max(b))).or_default() += 1;
    }
    let on = |m: &MeshData, v: u32| seam.beyond(m.pos[v as usize]).abs() < 1e-4;
    let rim: Vec<(u32, u32)> = m.idx.as_chunks::<3>().0.iter().flat_map(edges).filter(|&(a, b)| {
        let (x, y) = (of[a as usize], of[b as usize]);
        on(m, a) && on(m, b) && times[&(x.min(y), x.max(y))] == 1
    }).collect();
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for (a, b) in rim {
        let [c, d] = [a, b].map(|v| {
            *inner.entry(v).or_insert_with(|| {
                let p = m.pos[v as usize];
                let to = (seam.at - p).reject_from(seam.dir);
                let new = m.push(p + to.normalize_or_zero() * deep.min(to.length() * 0.5), seam.dir, m.uv[v as usize]);
                m.skin.push(m.skin[v as usize]);
                new
            })
        });
        m.idx.extend([a, b, d, d, c, a]);
    }
}

/// The triangles across the edges of each triangle, whatever seams the picture has.
fn beside(m: &MeshData) -> Vec<Vec<usize>> {
    let tris = m.idx.as_chunks::<3>().0;
    let (of, _) = welded(m);
    let mut across: HashMap<(usize, usize), usize> = HashMap::new();
    let mut beside: Vec<Vec<usize>> = vec![Vec::new(); tris.len()];
    for (i, t) in tris.iter().enumerate() {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if let Some(&j) = across.get(&(b, a)) {
                beside[i].push(j);
                beside[j].push(i);
            }
            across.insert((a, b), i);
        }
    }
    beside
}

/// Which triangles of a figure one sees from outside. A generated figure is a skin with an inside: under a skirt
/// it has legs and the skirt's underside, cloth that stands free has a second side, a fold has walls, and all of
/// that is dark in its picture. The figure is drawn from all around, and a triangle counts as seen from where it
/// faces the eye and nothing lies before it; those `level` not from below. It stays if it is seen at all, and of
/// the two sides of a sheet of cloth the one that is seen from clearly more: the other is its lining, which the
/// same triangles show when they are drawn from both sides.
fn outside(m: &MeshData, level: &[bool]) -> Vec<bool> {
    const VIEWS: usize = 96;
    const SIDE: usize = 768;
    /// Seen from fewer places it is not seen: one view alone may err
    const LEAST: u32 = 2;
    /// How far behind the nearest a triangle may lie and be seen, and how thick a sheet of cloth is at most
    const BEHIND: f32 = 0.008;
    const SHEET: f32 = 0.02;
    let tris = m.idx.as_chunks::<3>().0;
    let (lo, hi) = m.pos.iter().fold((Vec3::MAX, Vec3::MIN), |b, p| (b.0.min(*p), b.1.max(*p)));
    let (mid, reach) = ((lo + hi) * 0.5, (hi - lo).length() * 0.51);
    let scale = SIDE as f32 / (2.0 * reach);
    let out: Vec<Vec3> = tris
        .iter()
        .map(|t| {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            (b - a).cross(c - a).normalize_or(Vec3::Y)
        })
        .collect();
    let eyes: Vec<Vec3> = (0..VIEWS)
        .map(|i| {
            let y = 1.0 - (2 * i + 1) as f32 / VIEWS as f32;
            let (r, a) = ((1.0 - y * y).sqrt(), i as f32 * 2.399_963);
            Vec3::new(r * a.cos(), y, r * a.sin())
        })
        .collect();
    let seen: Vec<Vec<bool>> = eyes
        .par_iter()
        .map(|&eye| {
            let u = eye.any_orthonormal_vector();
            let v = eye.cross(u);
            let to = |p: Vec3| Vec3::new(((p - mid).dot(u) + reach) * scale, ((p - mid).dot(v) + reach) * scale, (p - mid).dot(eye));
            let mut near = vec![f32::NEG_INFINITY; SIDE * SIDE];
            for t in tris {
                let [a, b, c] = t.map(|i| to(m.pos[i as usize]));
                let area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                if area.abs() < 1e-9 {
                    continue;
                }
                let span = |a: f32, b: f32, c: f32| (a.min(b).min(c).floor().max(0.0) as usize, (a.max(b).max(c).ceil() as usize).min(SIDE - 1));
                let ((x0, x1), (y0, y1)) = (span(a.x, b.x, c.x), span(a.y, b.y, c.y));
                for y in y0..=y1 {
                    for x in x0..=x1 {
                        let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
                        let wa = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
                        let wb = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area;
                        let wc = 1.0 - wa - wb;
                        if wa >= 0.0 && wb >= 0.0 && wc >= 0.0 {
                            let at = &mut near[y * SIDE + x];
                            *at = at.max(a.z * wa + b.z * wb + c.z * wc);
                        }
                    }
                }
            }
            let first = |p: &Vec3| p.z >= near[(p.y as usize).min(SIDE - 1) * SIDE + (p.x as usize).min(SIDE - 1)] - BEHIND;
            tris.iter()
                .zip(&out)
                .zip(level)
                .map(|((t, n), level)| {
                    if n.dot(eye) < 0.3 || (*level && eye.y < -0.2) {
                        return false;
                    }
                    let [a, b, c] = t.map(|i| to(m.pos[i as usize]));
                    let mid = (a + b + c) / 3.0;
                    [mid, mid.lerp(a, 0.5), mid.lerp(b, 0.5), mid.lerp(c, 0.5)].iter().any(first)
                })
                .collect()
        })
        .collect();
    let count: Vec<u32> = (0..tris.len()).map(|t| seen.iter().filter(|s| s[t]).count() as u32).collect();
    // The other side of the same sheet, if that is seen: the first thing behind a triangle, looking the other way
    let sheet: Vec<Option<usize>> = (0..tris.len())
        .into_par_iter()
        .map(|t| {
            let [a, b, c] = tris[t].map(|i| m.pos[i as usize]);
            let other = met(m, (a + b + c) / 3.0 - out[t] * 0.0005, -out[t]);
            other.filter(|&(far, other, back)| back && far < SHEET && count[other] >= LEAST).map(|o| o.1)
        })
        .collect();
    // Far less: the two sides of a pleat are both the outside, though one is seen from fewer places
    let lining: Vec<bool> = (0..tris.len()).map(|t| sheet[t].is_some_and(|other| count[t] * 4 <= count[other])).collect();
    let mut keep: Vec<bool> = (0..tris.len()).map(|t| count[t] >= LEAST && !lining[t]).collect();
    // The bottom of a crease is seen from nowhere and still is the outside: what lies among seen ones is as they
    // are, and one alone among unseen ones too. Not the lesser side of a sheet: a lining would grow back in from
    // every rim
    let beside = beside(m);
    for _ in 0..4 {
        keep = (0..tris.len())
            .map(|i| match beside[i].iter().filter(|&&j| keep[j]).count() {
                0 if beside[i].len() == 3 => false,
                n if n >= 2 && !sheet[i].is_some_and(|other| count[i] < count[other]) => true,
                _ => keep[i],
            })
            .collect();
    }
    keep
}

/// A strip under the rim of a piece, just inside the piece below it. The engine thins out every part on its
/// own for its far levels and their rims part: then this shows, and not what is behind the body.
fn hem(upper: &mut MeshData, lower: &MeshData) {
    const DOWN: f32 = 0.015;
    const IN: f32 = 0.004;
    let bits = |p: Vec3| p.to_array().map(f32::to_bits);
    let theirs: HashSet<[u32; 3]> = lower.pos.iter().map(|p| bits(*p)).collect();
    let (of, _) = welded(upper);
    let tris = upper.idx.as_chunks::<3>().0;
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    let all: HashSet<(usize, usize)> = tris.iter().flat_map(edges).map(|(a, b)| (of[a as usize], of[b as usize])).collect();
    let shared = |i: u32| theirs.contains(&bits(upper.pos[i as usize]));
    let rim: Vec<(u32, u32)> = tris.iter().flat_map(edges).filter(|&(a, b)| !all.contains(&(of[b as usize], of[a as usize])) && shared(a) && shared(b)).collect();
    let mut under: HashMap<u32, u32> = HashMap::new();
    for (a, b) in rim {
        let [la, lb] = [a, b].map(|i| {
            *under.entry(i).or_insert_with(|| {
                let k = i as usize;
                let at = upper.push(upper.pos[k] - Vec3::Y * DOWN - upper.nrm[k] * IN, upper.nrm[k], upper.uv[k]);
                upper.skin.push(upper.skin[k]);
                at
            })
        });
        upper.idx.extend([b, a, la, b, la, lb]);
    }
}

/// Where a ray first meets the body.
pub fn hit(m: &MeshData, from: Vec3, dir: Vec3) -> Option<Vec3> {
    hit_side(m, from, dir).map(|(far, _)| from + dir * far)
}

/// How far a ray goes until it meets the body, and whether it meets it from behind.
fn hit_side(m: &MeshData, from: Vec3, dir: Vec3) -> Option<(f32, bool)> {
    met(m, from, dir).map(|(far, _, back)| (far, back))
}

/// The same, with the triangle that it meets.
fn met(m: &MeshData, from: Vec3, dir: Vec3) -> Option<(f32, usize, bool)> {
    let near = m.idx.as_chunks::<3>().0.iter().enumerate().filter_map(|(i, t)| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let (e, f) = (b - a, c - a);
        let p = dir.cross(f);
        let det = e.dot(p);
        let s = from - a;
        let (u, q) = (s.dot(p) / det, s.cross(e));
        let (v, far) = (dir.dot(q) / det, f.dot(q) / det);
        (det.abs() > 1e-12 && u >= 0.0 && v >= 0.0 && u + v <= 1.0 && far > 0.0).then_some((far, i, det < 0.0))
    });
    near.min_by(|a, b| a.0.total_cmp(&b.0))
}

impl Figure<'_> {
    /// Moves every place of the figure before a piece is cut out of it, to even out what was made crooked. `to` is
    /// asked with the place and the share of it that hangs on the arms.
    pub fn moved(&mut self, to: &dyn Fn(Vec3, f32) -> Vec3) {
        let regions = &self.regions;
        for (p, skin) in self.mesh.pos.iter_mut().zip(&self.mesh.skin) {
            let arms: u32 = skin.bones.iter().zip(skin.weights).filter(|b| regions[usize::from(*b.0)] == 0).map(|b| u32::from(b.1)).sum();
            *p = to(*p, arms as f32 / 255.0);
        }
    }
}

impl Figure<'_> {
    /// Its triangles at full detail in the order of `patches`.
    pub fn mesh(&self) -> &MeshData {
        &self.mesh
    }

    /// What the figure has on its feet, up to the height that `top` says for the left and the right leg, in at
    /// most `triangles`: a straight rim, and of what lies below it what `keep` takes. `keep` sees each triangle
    /// and the whole foot with its shaft, so that it can tell a trouser leg inside a shaft from the shaft. `strange`
    /// is a colour that nothing on these feet has.
    pub fn below(&self, top: [f32; 2], triangles: usize, keep: &dyn Fn(&MeshData, &Patch) -> bool, strange: &(dyn Fn(Vec3) -> bool + Sync)) -> MeshData {
        let high = |p: Vec3| top[usize::from(p.x > 0.0)];
        let on_foot = |m: &MeshData, over: f32, t: &[u32; 3]| {
            let p = self.patch(m, t);
            p.region >= 3 && p.at.y < high(p.at) + over
        };
        let only = |m: &MeshData, which: &dyn Fn(&[u32; 3]) -> bool| {
            let idx = m.idx.as_chunks::<3>().0.iter().filter(|t| which(t)).flatten().copied().collect();
            crate::mb::used(&MeshData { idx, ..m.clone() })
        };
        // A little more than the shaft, thinned out before it is cut, so that the rim stays straight
        let legs = only(&self.mesh, &|t| on_foot(&self.mesh, 0.04, t));
        let piece = |target: usize| {
            let mut m = crate::scan::simplify(&legs, target);
            for side in [false, true] {
                let rim = Seam { at: Vec3::Y * top[usize::from(side)], dir: Vec3::Y };
                divide(&mut m, rim, &|m, t| (m.pos[t[0] as usize].x > 0.0) == side, false);
            }
            let m = only(&m, &|t| on_foot(&m, 0.0, t));
            only(&m, &|t| keep(&m, &self.patch(&m, t)))
        };
        let mut target = triangles * 5 / 4;
        let mut m = piece(target);
        for _ in 0..5 {
            let left = m.idx.len() / 3;
            assert!(left > 0, "{}: nothing on its feet", self.id);
            if left <= triangles && left >= triangles * 9 / 10 {
                break;
            }
            target = target * triangles / left * 24 / 25;
            m = piece(target);
        }
        // No scraps: what is of one piece with less than a fortieth of it
        let tris = m.idx.as_chunks::<3>().0;
        let beside = beside(&m);
        let mut of = vec![usize::MAX; tris.len()];
        let mut size: Vec<usize> = Vec::new();
        for first in 0..tris.len() {
            let mut next = vec![first];
            while let Some(i) = next.pop() {
                if of[i] == usize::MAX {
                    of[i] = size.len();
                    next.extend(&beside[i]);
                }
            }
            size.push(of.iter().filter(|o| **o == size.len()).count());
        }
        let idx = (0..tris.len()).filter(|&i| size[of[i]] * 40 >= tris.len()).flat_map(|i| tris[i]).collect();
        let mut m = crate::mb::used(&MeshData { idx, ..m.clone() });
        self.own_colours(&mut m, &legs, strange);
        m
    }

    /// Thinned out, a triangle may have its corners in two patches of the picture and shows what lies between them:
    /// a brown wedge on a pale shaft. Such a one, and one of a `strange` colour, takes the picture of the triangle
    /// that is nearest to it in `full`.
    fn own_colours(&self, m: &mut MeshData, full: &MeshData, strange: &(dyn Fn(Vec3) -> bool + Sync)) {
        // Looked at all over the triangle: a speck in a corner of it is one, too
        let odd = |m: &MeshData, t: &[u32; 3]| {
            let [a, b, c] = t.map(|i| m.uv[i as usize]);
            (0..=6).flat_map(|i| (0..=6 - i).map(move |j| (i as f32 / 6.0, j as f32 / 6.0))).filter(|&(u, v)| {
                let uv = a + (b - a) * u + (c - a) * v;
                let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
                let i = (at(uv.y, self.picture.height) * self.picture.width as usize + at(uv.x, self.picture.width)) * 4;
                strange(Vec3::from([0, 1, 2].map(|k| f32::from(self.picture.pixels[i + k]) / 255.0)))
            }).count() > 0
        };
        let theirs: Vec<(Patch, [u32; 3])> = full.idx.as_chunks::<3>().0.iter().filter(|t| !odd(full, t)).map(|t| (self.patch(full, t), *t)).collect();
        let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
        let other: Vec<Option<[u32; 3]>> = tris.par_iter().map(|t| {
            let mine = self.patch(m, t);
            let mut near: Vec<&(Patch, [u32; 3])> = theirs.iter().collect();
            let far = |p: &Patch| p.at.distance_squared(mine.at);
            near.sort_by(|a, b| far(&a.0).total_cmp(&far(&b.0)));
            near.truncate(6);
            let like = |p: &Patch| p.colour.distance(mine.colour);
            (odd(m, t) || near.iter().all(|n| like(&n.0) > 0.1)).then(|| near[0].1)
        }).collect();
        for (k, t) in other.iter().enumerate().filter_map(|(k, t)| Some((k, (*t)?))) {
            for c in 0..3 {
                let i = tris[k][c] as usize;
                m.idx[3 * k + c] = m.push(m.pos[i], m.nrm[i], full.uv[t[c] as usize]);
                m.skin.push(m.skin[i]);
            }
        }
    }
}

/// A made figure as it was made, its arms spread, for hard pieces: `Figure` lays every vertex on our body, which
/// bends a plate. Whoever takes a plate out of this one brings it to our body as a whole.
pub struct Stood {
    pub mat: MatId,
    /// What one sees of the figure from outside, at full detail, without weights
    pub mesh: MeshData,
    /// Its joints by the names of our bones
    pub joints: HashMap<String, Vec3>,
    /// Per bone of ours what brings the figure's part on it to where the bone rests
    pub to: Vec<Affine3A>,
    picture: cooker::scene::Image,
}

impl Stood {
    /// The figure `id`, worn over the clothes of the made body `under`, which knows the joints of trunk and legs
    /// (as in `bind`).
    pub fn seen(id: &str, h: &Human, under: &str) -> Self {
        let (mat, mut made) = Made::load(id, &h.skeleton);
        let (_, own) = Made::load(under, &h.skeleton);
        let seen = ["neck", "head", "upper_arm_l", "upper_arm_r"];
        let shift = seen.iter().map(|n| made.joints[*n].z - own.joints[*n].z).sum::<f32>() / seen.len() as f32;
        for (name, at) in own.joints {
            let stem = name.trim_end_matches("_l").trim_end_matches("_r");
            if ["hips", "spine", "spine_b", "chest", "upper_leg", "lower_leg", "foot", "toe"].contains(&stem) {
                made.joints.insert(name, at + Vec3::Z * shift);
            }
        }
        let to = transforms(h, &made);
        let Made { mut mesh, joints } = made;
        let seen = outside(&mesh, &vec![false; mesh.idx.len() / 3]);
        mesh.idx = mesh.idx.as_chunks::<3>().0.iter().zip(&seen).filter(|t| *t.1).flat_map(|t| *t.0).collect();
        let picture = crate::made::image(&format!("{id}:diff")).unwrap_or_else(|e| panic!("{e}"));
        Self { mat, mesh: crate::mb::used(&mesh), joints, to, picture }
    }

    /// The colour of its picture at a place, over three texels each way.
    pub fn colour(&self, uv: glam::Vec2) -> Vec3 {
        let (w, h) = (self.picture.width as i32, self.picture.height as i32);
        let (x, y) = (((uv.x - uv.x.floor()) * w as f32) as i32, ((uv.y - uv.y.floor()) * h as f32) as i32);
        let texel = |x: i32, y: i32| {
            let i = ((y.clamp(0, h - 1) * w + x.clamp(0, w - 1)) * 4) as usize;
            Vec3::from([0, 1, 2].map(|k| f32::from(self.picture.pixels[i + k]) / 255.0))
        };
        (0..9).map(|k| texel(x + k % 3 - 1, y + k / 3 - 1)).sum::<Vec3>() / 9.0
    }
}

/// The triangles across the edges of each triangle (`beside`), for pieces that are cut elsewhere.
pub fn neighbours(m: &MeshData) -> Vec<Vec<usize>> {
    beside(m)
}


impl Figure<'_> {
    /// Gives every triangle of `m`, a piece of the figure that was thinned out, a picture of its own cloth: one that
    /// got its corners in two patches, or shows a `strange` colour anywhere, takes that of the nearest one in `full`,
    /// the piece before that (`own_colours`).
    pub fn recoloured(&self, m: &mut MeshData, full: &MeshData, strange: &(dyn Fn(Vec3) -> bool + Sync)) {
        self.own_colours(m, full, strange);
    }
}

/// Ends a suit straight at the seam, for our neck or our hand, which comes out of it there: nothing of it is left
/// beyond, within `wide` or `tail` of the seam's axis. Collar and cuff keep their outer side alone; what lay inside, their
/// inner side and the figure's own neck and arm (`strange` colours), goes. Instead the rim gets a wall and a lining
/// down to a floor, a little higher than our part begins, so that one never looks into the suit.
fn sealed(m: &mut MeshData, seam: Seam, wide: f32, tail: f32, strange:&dyn Fn(&MeshData, &[u32; 3]) -> bool) {
    const DEEP: f32 = LAP - 0.002;
    const THICK: f32 = 0.004;
    let mid = |m: &MeshData, t: &[u32; 3]| t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
    let off = |p: Vec3| (p - seam.at).reject_from(seam.dir);
    let near = |p: Vec3| off(p).length() < wide && seam.beyond(p) < 3.0 * wide;
    let here = |m: &MeshData, t: &[u32; 3]| near(mid(m, t));
    divide(m, seam, &here, true);
    // Hair that hangs down behind the head is further out than any collar
    let gone = |p: Vec3| seam.beyond(p) > 0.0 && (near(p) || off(p).length() < tail);
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !gone(mid(m, t))).flatten().copied().collect();
    // No deeper than the floor: below it nobody sees them, and what faces inwards there may be a fold's valley
    let inner = |t: &[u32; 3]| {
        let c = mid(m, t);
        if !near(c) || seam.beyond(c) < -DEEP - 0.008 {
            return false;
        }
        let [p, q, r] = t.map(|i| m.pos[i as usize]);
        let out = off(c).normalize_or(Vec3::X);
        let covered = || hit(m, c + out * 0.0005, out).is_some_and(|q| q.distance(c) < 0.06);
        strange(m, t) || ((q - p).cross(r - p).normalize_or_zero().dot(out) < -0.1 && covered())
    };
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !inner(t)).flatten().copied().collect();
    // Bits that hung on what went
    let beside = beside(m);
    let mut of = vec![usize::MAX; beside.len()];
    let mut size: Vec<usize> = Vec::new();
    for first in 0..of.len() {
        let mut next = vec![first];
        let mut count = 0;
        while let Some(i) = next.pop() {
            if of[i] == usize::MAX {
                of[i] = size.len();
                count += 1;
                next.extend(&beside[i]);
            }
        }
        size.push(count);
    }
    m.idx = m.idx.as_chunks::<3>().0.iter().enumerate().filter(|(i, t)| !(here(m, t) && size[of[*i]] < 40)).flat_map(|t| *t.1).collect();

    let on = |p: Vec3| seam.beyond(p).abs() < 1e-4 && near(p);
    let rim: Vec<(u32, u32)> = rims(m).into_iter().filter(|r| on(m.pos[r.0 as usize]) && on(m.pos[r.1 as usize])).collect();
    let axis = rim.iter().map(|r| m.pos[r.0 as usize]).sum::<Vec3>() / rim.len().max(1) as f32;
    let floor = axis - seam.dir * DEEP;
    let shell = m.clone();
    let faced = |m: &mut MeshData, t: [u32; 3], out: Vec3| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        m.idx.extend(if (b - a).cross(c - a).dot(out) < 0.0 { [t[0], t[2], t[1]] } else { t });
    };
    let mut made: HashMap<u32, [u32; 4]> = HashMap::new();
    for (a, b) in rim {
        let [a, b] = [a, b].map(|v| {
            *made.entry(v).or_insert_with(|| {
                let (p, uv, skin) = (m.pos[v as usize], m.uv[v as usize], m.skin[v as usize]);
                let out = (p - axis).normalize_or(Vec3::X);
                let far = p.distance(axis);
                // Down there inside the cloth, however narrow that is
                let low = hit(&shell, floor, out).map_or(far, |q| q.distance(floor)).min(far) - THICK;
                m.skin.extend([skin; 4]);
                let inside = p - out * THICK;
                [m.push(p, seam.dir, uv), m.push(inside, (seam.dir - out).normalize(), uv), m.push(floor + out * low, (seam.dir - out).normalize(), uv), m.push(floor, seam.dir, uv)]
            })
        });
        let inwards = axis - (m.pos[a[0] as usize] + m.pos[b[0] as usize]) * 0.5;
        faced(m, [a[0], b[0], b[1]], seam.dir);
        faced(m, [a[0], b[1], a[1]], seam.dir);
        faced(m, [a[1], b[1], b[2]], inwards);
        faced(m, [a[1], b[2], a[2]], inwards);
        faced(m, [a[2], b[2], b[3]], seam.dir);
    }
}

/// Closes the holes that are less than `wide` across, each with a fan in the colours of its rim.
fn closed(m: &mut MeshData, wide: f32) {
    let (of, _) = welded(m);
    let rim = rims(m);
    let mut at: HashMap<usize, Vec<usize>> = HashMap::new();
    for (i, (a, b)) in rim.iter().enumerate() {
        [a, b].iter().for_each(|v| at.entry(of[**v as usize]).or_default().push(i));
    }
    let mut used = vec![false; rim.len()];
    for first in 0..rim.len() {
        if used[first] {
            continue;
        }
        used[first] = true;
        let (start, mut here) = (of[rim[first].0 as usize], of[rim[first].1 as usize]);
        let mut hole = vec![first];
        while here != start {
            let Some(&next) = at[&here].iter().find(|i| !used[**i]) else { break };
            used[next] = true;
            hole.push(next);
            let ends = [rim[next].0, rim[next].1].map(|v| of[v as usize]);
            here = if ends[0] == here { ends[1] } else { ends[0] };
        }
        let places: Vec<Vec3> = hole.iter().flat_map(|i| [rim[*i].0, rim[*i].1]).map(|v| m.pos[v as usize]).collect();
        let (lo, hi) = places.iter().fold((Vec3::MAX, Vec3::MIN), |(lo, hi), p| (lo.min(*p), hi.max(*p)));
        if here != start || hole.len() < 3 || lo.distance(hi) > wide {
            continue;
        }
        let mid = places.iter().sum::<Vec3>() / places.len() as f32;
        // One set of weights for the middle
        let skin = m.skin[rim[first].0 as usize];
        for (a, b) in hole.iter().map(|i| rim[*i]) {
            m.skin.push(skin);
            let c = m.push(mid, m.nrm[a as usize], m.uv[a as usize]);
            m.idx.extend([b, a, c]);
        }
    }
}

impl Figure<'_> {
    /// All that the figure wears, from neck to soles, for a suit in place of a body's clothes: ended at the seams
    /// of neck and wrists (`sealed`), the collar around our neck and the cuffs around our wrists, which are `thick`
    /// with what they wear. `strange` is a colour that collar and cuffs do not have. In at most `triangles`.
    pub fn whole(&self, triangles: usize, thick: f32, strange: &dyn Fn(Vec3) -> bool) -> MeshData {
        let odd = |m: &MeshData, t: &[u32; 3]| strange(self.patch(m, t).colour);
        let ends = |target: usize| {
            let mut m = crate::scan::simplify(&self.mesh, target);
            let cuff = |left: bool| (Seam::wrist(self.h, left), 0.1, 0.1, thick + 0.0015);
            for (seam, wide, tail, room) in [(Seam::neck(self.h), 0.14, 0.4, 0.004), cuff(true), cuff(false)] {
                around(&mut m, self.h, seam, room, true);
                sealed(&mut m, seam, wide, tail, &odd);
            }
            closed(&mut m, 0.2);
            // Points at one place that hang on different bones come apart in a pose
            let (of, _) = welded(&m);
            let mut first = HashMap::new();
            for (i, place) in of.iter().enumerate() {
                m.skin[i] = *first.entry(*place).or_insert(m.skin[i]);
            }
            crate::mb::used(&m)
        };
        let mut target = triangles;
        let mut m = ends(target);
        for _ in 0..5 {
            let all = m.idx.len() / 3;
            if all <= triangles && all >= triangles * 19 / 20 {
                break;
            }
            target = target * triangles / all.max(1) * 49 / 50;
            m = ends(target);
        }
        assert!(m.idx.len() / 3 <= triangles, "{}: {} triangles", self.id, m.idx.len() / 3);
        m
    }
}

/// Which island of a figure's picture each texel belongs to, numbered from 1, a texel around it too. Triangles that
/// share a corner of the picture are of one island.
pub struct Sheets {
    w: i32,
    h: i32,
    of: Vec<u32>,
}

impl Sheets {
    pub fn new(figure: &Figure) -> Self {
        use glam::Vec2;
        fn top(of: &mut [usize], mut i: usize) -> usize {
            while of[i] != i {
                of[i] = of[of[i]];
                i = of[i];
            }
            i
        }
        let m = &figure.mesh;
        let mut known: HashMap<[u32; 2], usize> = HashMap::new();
        let corner: Vec<usize> = m.uv.iter().map(|uv| {
            let next = known.len();
            *known.entry(uv.to_array().map(f32::to_bits)).or_insert(next)
        }).collect();
        let mut island: Vec<usize> = (0..known.len()).collect();
        for t in m.idx.as_chunks::<3>().0 {
            for k in 1..3 {
                let (a, b) = (top(&mut island, corner[t[0] as usize]), top(&mut island, corner[t[k] as usize]));
                island[a] = b;
            }
        }
        let (w, h) = (figure.picture.width as i32, figure.picture.height as i32);
        let size = Vec2::new(w as f32, h as f32);
        let mut of = vec![0u32; (w * h) as usize];
        for margin in [0.0, -1.0] {
            for t in m.idx.as_chunks::<3>().0 {
                let own = top(&mut island, corner[t[0] as usize]) as u32 + 1;
                let [a, b, c] = t.map(|i| m.uv[i as usize] * size);
                let (lo, hi) = (a.min(b).min(c).floor() - 1.0, a.max(b).max(c).ceil() + 1.0);
                for y in lo.y as i32..=hi.y as i32 {
                    for x in lo.x as i32..=hi.x as i32 {
                        let p = Vec2::new(x as f32 + 0.5, y as f32 + 0.5);
                        let off = |a: Vec2, b: Vec2, c: Vec2| (b - a).perp_dot(p - a) * (b - a).perp_dot(c - a).signum() / (b - a).length().max(1e-6);
                        let at = &mut of[(y.rem_euclid(h) * w + x.rem_euclid(w)) as usize];
                        if *at == 0 && off(a, b, c) >= margin && off(b, c, a) >= margin && off(c, a, b) >= margin {
                            *at = own;
                        }
                    }
                }
            }
        }
        Self { w, h, of }
    }

    fn at(&self, uv: glam::Vec2) -> u32 {
        let at = |v: f32, n: i32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as i32;
        self.of[(at(uv.y, self.h) * self.w + at(uv.x, self.w)) as usize]
    }

    /// `within`, island by island: a triangle of a thinned piece that runs over the edge of the island that most of
    /// it shows draws its picture together until it shows that one alone. Another island of the same cloth is wrong
    /// there, too: its edge is a ragged line across the triangle. How many were drawn together, and for each
    /// triangle whether so little was left that it shows no more than a speck.
    pub fn one_each(&self, m: &mut MeshData) -> (usize, Vec<bool>) {
        use glam::Vec2;
        let size = Vec2::new(self.w as f32, self.h as f32);
        let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
        let (mut idx, mut drawn, mut speck) = (Vec::with_capacity(m.idx.len()), 0, vec![false; tris.len()]);
        for (k, t) in tris.iter().enumerate() {
            let uv = t.map(|i| m.uv[i as usize]);
            let long = (0..3).map(|k| ((uv[(k + 1) % 3] - uv[k]) * size).length()).fold(0.0, f32::max);
            let n = (long as usize).clamp(3, 96);
            let places: Vec<[f32; 2]> = (0..=n).flat_map(|i| (0..=n - i).map(move |j| [i as f32 / n as f32, j as f32 / n as f32])).collect();
            let at = |uv: &[Vec2; 3], s: &[f32; 2]| uv[0] + (uv[1] - uv[0]) * s[0] + (uv[2] - uv[0]) * s[1];
            let shown: Vec<(u32, Vec2)> = places.iter().map(|s| at(&uv, s)).map(|p| (self.at(p), p)).collect();
            let mut times: HashMap<u32, usize> = HashMap::new();
            shown.iter().filter(|s| s.0 != 0).for_each(|s| *times.entry(s.0).or_default() += 1);
            let Some((&own, &most)) = times.iter().max_by_key(|t| (*t.1, *t.0)) else {
                speck[k] = true;
                idx.extend(t);
                continue;
            };
            if most == shown.len() {
                idx.extend(t);
                continue;
            }
            let mid = shown.iter().filter(|s| s.0 == own).map(|s| s.1).sum::<Vec2>() / most as f32;
            let mid = shown.iter().filter(|s| s.0 == own).map(|s| s.1).min_by(|a, b| a.distance_squared(mid).total_cmp(&b.distance_squared(mid))).expect("one");
            let fits = |by: f32| places.iter().all(|s| self.at(at(&uv.map(|c| mid + (c - mid) * by), s)) == own);
            let by = [0.92, 0.85, 0.75, 0.65, 0.55, 0.45, 0.35, 0.25].into_iter().find(|by| fits(*by));
            speck[k] = by.is_none();
            for (&v, c) in t.iter().zip(uv) {
                let (p, nrm, skin) = (m.pos[v as usize], m.nrm[v as usize], m.skin[v as usize]);
                m.skin.push(skin);
                idx.push(m.push(p, nrm, mid + (c - mid) * by.unwrap_or(0.0)));
            }
            drawn += 1;
        }
        m.idx = idx;
        *m = crate::mb::used(m);
        (drawn, speck)
    }
}

/// Weights put together from several, each with its share.
pub fn hung(of: &[(cooker::scene::Skin, f32)]) -> cooker::scene::Skin {
    let mut mix: HashMap<usize, f32> = HashMap::new();
    for (skin, share) in of {
        skin.bones.iter().zip(skin.weights).for_each(|(&b, w)| *mix.entry(usize::from(b)).or_default() += f32::from(w) * share);
    }
    skin_from(&mix.into_iter().collect::<Vec<_>>())
}

/// The outermost place of a piece in a direction from inside it, with the weights that the cloth has there.
pub fn outermost(m: &MeshData, from: Vec3, dir: Vec3) -> Option<(Vec3, cooker::scene::Skin)> {
    const FAR: f32 = 1.2;
    let (far, k, _) = met(m, from + dir * FAR, -dir).filter(|hit| hit.0 < FAR)?;
    let (p, t) = (from + dir * (FAR - far), m.idx.as_chunks::<3>().0[k]);
    let [a, b, c] = t.map(|i| m.pos[i as usize]);
    let part = |a: Vec3, b: Vec3| (a - p).cross(b - p).length();
    Some((p, hung(&[(m.skin[t[0] as usize], part(b, c)), (m.skin[t[1] as usize], part(c, a)), (m.skin[t[2] as usize], part(a, b))])))
}

/// A made figure with hard parts on its suit as it stood, arms spread: place by place, whatever seams its picture
/// has there. `Figure::stiffened` lays it on our body again once the parts have their bones.
pub struct Standing {
    /// The place of each point of the figure's skin
    pub of: Vec<usize>,
    /// Where each place stood, and the places around it
    pub at: Vec<Vec3>,
    pub around: Vec<Vec<usize>>,
    /// The figure's joints by the names of our bones
    pub joints: HashMap<String, Vec3>,
    /// Which way each point of the skin looked
    nrm: Vec<Vec3>,
    to: Vec<Affine3A>,
}

impl<'a> Figure<'a> {
    /// `Figure::all`, worn over the made body `under`, and how it stood.
    pub fn standing(id: &'a str, h: &'a Human, under: &str) -> (Self, Standing) {
        let (mat, mesh, _) = bind(id, h, Moves { fingers: false, jaw: false }, Fit { under: Some(under), whole: false, skirt: false });
        let picture = crate::made::image(&format!("{id}:diff")).unwrap_or_else(|e| panic!("{e}"));
        // The joints as `bind` has them
        let (_, mut made) = Made::load(id, &h.skeleton);
        let (_, own) = Made::load(under, &h.skeleton);
        let seen = ["neck", "head", "upper_arm_l", "upper_arm_r"];
        let shift = seen.iter().map(|n| made.joints[*n].z - own.joints[*n].z).sum::<f32>() / seen.len() as f32;
        for (name, at) in own.joints {
            let stem = name.trim_end_matches("_l").trim_end_matches("_r");
            if ["hips", "spine", "spine_b", "chest", "upper_leg", "lower_leg", "foot", "toe"].contains(&stem) {
                made.joints.insert(name, at + Vec3::Z * shift);
            }
        }
        let to = transforms(h, &made);
        let (of, count) = welded(&made.mesh);
        let mut at = vec![Vec3::ZERO; count];
        of.iter().zip(&made.mesh.pos).for_each(|(k, p)| at[*k] = *p);
        let mut around: Vec<Vec<usize>> = vec![Vec::new(); count];
        for t in made.mesh.idx.as_chunks::<3>().0 {
            let k = t.map(|i| of[i as usize]);
            (0..3).for_each(|c| around[k[c]].extend([k[(c + 1) % 3], k[(c + 2) % 3]].iter().filter(|n| **n != k[c])));
        }
        around.iter_mut().for_each(|a| {
            a.sort_unstable();
            a.dedup();
        });
        let figure = Self { id, h, mat, mesh, picture, regions: regions(&h.skeleton) };
        (figure, Standing { of, at, around, joints: made.joints, nrm: made.mesh.nrm, to })
    }

    /// Leaves out the triangles that `gone` names by their number.
    pub fn without(&mut self, gone: &dyn Fn(usize) -> bool) {
        self.mesh.idx = self.mesh.idx.as_chunks::<3>().0.iter().enumerate().filter(|t| !gone(t.0)).flat_map(|t| *t.1).collect();
    }

    /// Hard parts keep their shape: a place with a bone in `bones` goes where that one bone brings it, and hangs on
    /// it alone. The cloth up to `soft` metres away goes with it, less and less, or it is torn off the part's foot.
    pub fn stiffened(&mut self, stand: &Standing, bones: &[Option<usize>], soft: f32) {
        let count = stand.at.len();
        let mut weights = vec![vec![0.0f32; stand.to.len()]; count];
        for (skin, k) in self.mesh.skin.iter().zip(&stand.of) {
            weights[*k].fill(0.0);
            skin.bones.iter().zip(skin.weights).for_each(|(&b, w)| weights[*k][usize::from(b)] += f32::from(w) / 255.0);
        }
        // How far along the skin the nearest hard place is, and its bone
        let mut near: Vec<(f32, usize)> = bones.iter().map(|b| b.map_or((f32::MAX, 0), |b| (0.0, b))).collect();
        loop {
            let next: Vec<(f32, usize)> = (0..count).map(|k| {
                let by = stand.around[k].iter().filter(|n| near[**n].0 < soft).map(|n| (near[*n].0 + stand.at[*n].distance(stand.at[k]), near[*n].1));
                by.chain([near[k]]).min_by(|a, b| a.0.total_cmp(&b.0)).expect("itself")
            }).collect();
            if next == near {
                break;
            }
            near = next;
        }
        for (w, (far, bone)) in weights.iter_mut().zip(&near).filter(|n| n.1.0 < soft) {
            let share = (1.0 - far / soft).powi(2);
            w.iter_mut().for_each(|w| *w *= 1.0 - share);
            w[*bone] += share;
        }
        let skins: Vec<cooker::scene::Skin> = weights.iter().map(|w| skin_from(&w.iter().copied().enumerate().collect::<Vec<_>>())).collect();
        for (v, &k) in stand.of.iter().enumerate().filter(|v| near[*v.1].0 < soft) {
            let mut w = vec![0.0; stand.to.len()];
            skins[k].bones.iter().zip(skins[k].weights).for_each(|(&b, v)| w[usize::from(b)] += f32::from(v) / 255.0);
            let m = mixed(&stand.to, &w);
            self.mesh.pos[v] = m.transform_point3(stand.at[k]);
            self.mesh.nrm[v] = (m.matrix3.inverse().transpose() * stand.nrm[v]).normalize_or(stand.nrm[v]);
            self.mesh.skin[v] = skins[k];
        }
    }
}

