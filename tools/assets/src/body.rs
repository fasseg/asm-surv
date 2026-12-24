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
    let s = &h.skeleton;
    let bones = s.bones.len();
    let (mat, made) = Made::load(id, s);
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
    let at = place(&weights);

    let mut mesh = made.mesh;
    for (v, &k) in of.iter().enumerate() {
        let m = mixed(&to_bind, &weights[k]);
        mesh.pos[v] = at[k].0;
        mesh.nrm[v] = normal(&m, mesh.nrm[v]);
    }
    mesh.skin = of.iter().map(|&k| skin_from(&weights[k].iter().copied().enumerate().collect::<Vec<_>>())).collect();
    (mat, mesh)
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

/// Takes away the triangles beyond the seam that mostly hang on `bones`, and closes the hole with the picture
/// and the bones of its rim.
fn cut(m: &mut MeshData, seam: Seam, bones: &[usize]) {
    let (of, _) = welded(m);
    let hangs = |v: u32| {
        let s = &m.skin[v as usize];
        s.bones.iter().zip(s.weights).filter(|b| bones.contains(&usize::from(*b.0))).map(|b| u32::from(b.1)).sum::<u32>()
    };
    let gone = |t: &[u32; 3]| seam.beyond(t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0) > 0.0 && t.iter().map(|&v| hangs(v)).sum::<u32>() > 3 * 255 / 2;
    let (gone, kept): (Vec<[u32; 3]>, Vec<[u32; 3]>) = m.idx.as_chunks::<3>().0.iter().partition(|t| gone(t));
    let edges = |t: &[u32; 3]| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])];
    let lost: HashSet<(usize, usize)> = gone.iter().flat_map(edges).map(|(a, b)| (of[a as usize], of[b as usize])).collect();
    let rim: Vec<(u32, u32)> = kept.iter().flat_map(edges).filter(|&(a, b)| lost.contains(&(of[b as usize], of[a as usize]))).collect();
    m.idx = kept.into_iter().flatten().collect();
    // A straight edge: the rim comes to lie in the plane
    let edge: HashSet<usize> = rim.iter().map(|e| of[e.0 as usize]).collect();
    for (p, _) in m.pos.iter_mut().zip(&of).filter(|v| edge.contains(v.1)) {
        *p -= seam.dir * seam.beyond(*p);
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
        let c = m.push(sum / count, seam.dir, (m.uv[a as usize] + m.uv[b as usize]) * 0.5);
        m.skin.push(m.skin[a as usize]);
        m.idx.extend([b, a, c]);
    }
}

fn found(h: &Human, names: &[&str]) -> Vec<usize> {
    names.iter().map(|n| h.skeleton.find(n)).collect()
}

/// Ends the made arms at the wrist seams and closes the sleeves there, for our own hands.
pub fn handless(m: &mut MeshData, h: &Human) {
    let hands = hand_bones();
    for left in [true, false] {
        let side = if left { "_l" } else { "_r" };
        let mut bones = found(h, &hands.iter().map(String::as_str).filter(|n| n.ends_with(side)).collect::<Vec<_>>());
        bones.extend(found(h, &[&format!("lower_arm{side}"), &format!("twist{side}")]));
        cut(m, Seam::wrist(h, left), &bones);
    }
}

/// Ends the made body at the neck seam and closes the collar there, for our own head.
pub fn headless(m: &mut MeshData, h: &Human) {
    cut(m, Seam::neck(h), &found(h, &FACE.iter().copied().chain(["neck"]).collect::<Vec<_>>()));
}

/// Where a ray first meets the body.
pub fn hit(m: &MeshData, from: Vec3, dir: Vec3) -> Option<Vec3> {
    let near = m.idx.as_chunks::<3>().0.iter().filter_map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let (e, f) = (b - a, c - a);
        let p = dir.cross(f);
        let det = e.dot(p);
        let s = from - a;
        let (u, q) = (s.dot(p) / det, s.cross(e));
        let (v, far) = (dir.dot(q) / det, f.dot(q) / det);
        (det.abs() > 1e-12 && u >= 0.0 && v >= 0.0 && u + v <= 1.0 && far > 0.0).then_some(far)
    });
    near.min_by(f32::total_cmp).map(|far| from + dir * far)
}

