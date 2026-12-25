//! Four-legged animals made with localpipe (`made::ingest_animal`): their skeleton and movements become a skeleton with
//! the clips the game asks for. See assets/MADE.md.

use std::sync::LazyLock;

use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::made;
use crate::mb::MeshData;
use crate::retarget::{Source, SourceClip};
use crate::rig::{Bone, Clip, FPS, Key, Skeleton, skin_from};
use crate::scan::simplify;
use crate::{Error, Result};

/// What says how large an animal is.
#[derive(Clone, Copy, Debug)]
pub enum Size {
    /// Its highest point as it stands
    Top(f32),
    /// The middle of its back, for one with antlers
    Back(f32),
}

/// What an animal has to be in the game, which was made for the sculpted one in `animals.rs`.
pub struct Kind {
    pub id: &'static str,
    pub skeleton: &'static str,
    pub size: Size,
    /// Half way between shoulders and hips
    pub middle: f32,
    pub triangles: usize,
    /// `speed` and `run_speed` in creatures.def
    pub walk: f32,
    pub run: f32,
    /// How high its head comes when it strikes. The game has a low animal jump at the face of whom it bites
    /// (`creature_tip` in scene.c); 0 leaves the movement as it is.
    pub leap: f32,
    /// Its head was made turned aside; neck and head share this turn back, in degrees.
    straight: f32,
    /// Back of the skull and throat (y, z), where localpipe did not find the head: what is before that line hangs on the
    /// head and nothing else does.
    skull: Option<[Vec2; 2]>,
    takes: [Take; 7],
}

/// One of our clips, the movements it may come from (the first one that is there) and the seconds of the first of
/// them that are used, 0 for all.
struct Take(&'static str, &'static [&'static str], (f32, f32));

const ALL: (f32, f32) = (0.0, 0.0);
const IDLE: Take = Take("idle", &["idle"], ALL);
const HIT: Take = Take("hit", &["hit_left", "hit_right", "idle"], ALL);
const DIE: Take = Take("die", &["die"], ALL);
/// Without the way down and up again
const THREAT: Take = Take("threat", &["head_low", "idle"], (0.7, 2.6));
const BITE: Take = Take("attack", &["bite"], ALL);
const BUTT: Take = Take("attack", &["headbutt", "bite"], ALL);
const WALK: Take = Take("walk", &["walk"], ALL);
const RUN: Take = Take("run", &["gallop"], ALL);

pub const KINDS: [Kind; 4] = [
    Kind { id: "char_wolf", skeleton: "wolf", size: Size::Top(0.99), middle: 0.0325, triangles: 12_000, walk: 1.8, run: 7.4, leap: 1.3, straight: 0.0, skull: None, takes: [IDLE, WALK, RUN, BITE, HIT, DIE, THREAT] },
    Kind { id: "char_boar", skeleton: "boar", size: Size::Top(0.88), middle: 0.025, triangles: 12_000, walk: 1.4, run: 6.2, leap: 1.2, straight: 0.0, skull: None, takes: [IDLE, WALK, RUN, BUTT, HIT, DIE, THREAT] },
    Kind {
        id: "char_deer", skeleton: "deer", size: Size::Back(1.11), middle: 0.03, triangles: 12_000, walk: 1.6, run: 9.0, leap: 0.0, straight: -20.0, skull: Some([vec2(1.367, -0.609), vec2(1.187, -0.81)]),
        takes: [IDLE, Take("walk", &["walk_like_horse", "walk"], ALL), Take("run", &["gallop_like_horse", "gallop"], ALL), BUTT, HIT, DIE, THREAT],
    },
    Kind { id: "char_bear", skeleton: "bear", size: Size::Top(1.41), middle: 0.05, triangles: 14_000, walk: 1.5, run: 7.0, leap: 0.0, straight: -12.0, skull: None, takes: [IDLE, WALK, RUN, BITE, HIT, DIE, THREAT] },
];

/// The game lands a blow this long after its clip has begun, and gives the clip about a second.
const BLOW: f32 = 0.3;
const ATTACK: f32 = 1.0;
/// No more cycles of steps in a second than this
const CADENCE: f32 = 5.0;
/// Where the leap between steps is drawn out, this much of a cycle is without a paw on the ground.
const AIR: f32 = 0.45;
/// A paw lower than this is on the ground.
pub const DOWN: f32 = 0.02;

/// Names of localpipe's joints, in both ways it writes them, and ours. `#` is the side.
const BONES: [(&str, &str, &str); 18] = [
    ("Root", "Root", "root"), ("Hips", "Hips", "hips"), ("Spine", "Spine", "spine"), ("Chest", "Chest", "chest"), ("UpperChest", "UpperChest", "withers"), ("Neck", "Neck", "neck"), ("Head", "Head", "head"),
    ("FrontShoulder.#", "#Shoulder", "front_shoulder_#"), ("FrontUpperLeg.#", "#UpperArm", "front_upper_#"), ("FrontLowerLeg.#", "#LowerArm", "front_lower_#"), ("FrontFoot.#", "#Hand", "front_foot_#"), ("FrontToes.#", "#FrontToes", "front_toe_#"),
    ("BackUpperLeg.#", "#UpperLeg", "back_upper_#"), ("BackLowerLeg.#", "#LowerLeg", "back_lower_#"), ("BackFoot.#", "#Foot", "back_foot_#"), ("BackToes.#", "#Toes", "back_toe_#"), ("Tail1", "Tail1", "tail"), ("Tail4", "Tail4", "tail_tip"),
];
/// In this order everywhere; `#` is `upper`, `lower`, `foot` or `toe`.
pub const LEGS: [&str; 4] = ["front_#_l", "front_#_r", "back_#_l", "back_#_r"];

fn our_name(theirs: &str) -> String {
    for (a, b, ours) in BONES {
        for (short, long, side) in [("L", "Left", "l"), ("R", "Right", "r")] {
            if theirs == a.replace('#', short) || theirs == b.replace('#', long) {
                return ours.replace('#', side);
            }
        }
    }
    theirs.to_lowercase().replace('.', "_")
}

/// Every bone in model space
type Pose = Vec<(Vec3, Quat)>;

fn mix(a: &Pose, b: &Pose, f: f32) -> Pose {
    a.iter().zip(b).map(|(a, b)| (a.0.lerp(b.0, f), a.1.slerp(b.1, f))).collect()
}

fn smooth(lo: f32, hi: f32, v: f32) -> f32 {
    crate::models::animals::smooth(lo, hi, v)
}

pub struct Animal {
    pub kind: &'static Kind,
    pub skeleton: Skeleton,
    pub mesh: MeshData,
    /// What was measured and changed, one line per clip
    pub notes: Vec<String>,
}

/// Their rig in our space: nose towards -z, in the size of the game.
struct Rig<'a> {
    source: &'a Source,
    /// Their node of each of our bones
    nodes: Vec<usize>,
    /// Their rest pose
    rest: Vec<Affine3A>,
    /// Where our bones rest, not always in the place of theirs
    bind: Vec<Vec3>,
    straight: f32,
    /// The head turns about another place than theirs
    hinged: bool,
    /// From their space to ours
    to: Affine3A,
    turn: Quat,
    skeleton: Skeleton,
    mesh: MeshData,
    /// The bone that moves each vertex most
    owner: Vec<u8>,
    paws: Paws,
}

/// The skin of the paws, to see where they are.
pub struct Paws {
    mesh: MeshData,
    /// Which leg each vertex belongs to
    leg: Vec<usize>,
    toes: [usize; 4],
}

impl Paws {
    pub fn new(s: &Skeleton, mesh: &MeshData) -> Self {
        let bones: Vec<[usize; 2]> = LEGS.iter().map(|l| ["foot", "toe"].map(|p| s.find(&l.replace('#', p)))).collect();
        let mut out = Self { mesh: MeshData::default(), leg: Vec::new(), toes: [0, 1, 2, 3].map(|k| bones[k][1]) };
        for (i, skin) in mesh.skin.iter().enumerate() {
            if let Some(k) = bones.iter().position(|b| b.contains(&usize::from(skin.bones[0]))) {
                out.mesh.push(mesh.pos[i], mesh.nrm[i], mesh.uv[i]);
                out.mesh.skin.push(*skin);
                out.leg.push(k);
            }
        }
        out
    }

    /// Of each paw its lowest point and how far back its toe joint is.
    pub fn at(&self, s: &Skeleton, pose: &[Key]) -> [(f32, f32); 4] {
        let mut m = self.mesh.clone();
        s.deform(&mut m, None, pose);
        let world = s.world(pose);
        let mut out = self.toes.map(|t| (f32::INFINITY, world[t].translation.z));
        for (p, &k) in m.pos.iter().zip(&self.leg) {
            out[k].0 = out[k].0.min(p.y);
        }
        out
    }
}

/// Speed at which paws go back over the ground through a cycle of steps, in metres per `dt` seconds from one entry to
/// the next: that of the paws that are down, but for the moments in which they come down or leave.
pub fn paw_speed(cycle: &[[(f32, f32); 4]], dt: f32) -> f32 {
    let n = cycle.len();
    let mut all = Vec::new();
    for k in 0..4 {
        let steps: Vec<f32> = (0..n)
            .filter(|&f| cycle[f][k].0 < DOWN && cycle[(f + 1) % n][k].0 < DOWN)
            .map(|f| cycle[(f + 1) % n][k].1 - cycle[f][k].1)
            .collect();
        let most = steps.iter().copied().fold(0.0, f32::max);
        all.extend(steps.into_iter().filter(|s| *s > most * 0.5));
    }
    all.iter().sum::<f32>() / all.len().max(1) as f32 / dt
}

impl Rig<'_> {
    /// Our bones rest unturned, so a turn of one is about the axes of the model, whatever theirs are.
    fn pose(&self, clip: &SourceClip, t: f32) -> Pose {
        let world = self.source.pose(Some(clip), t);
        let place = |m: &Affine3A| self.to.transform_point3(m.translation.into());
        let turned = |m: &Affine3A| m.to_scale_rotation_translation().1;
        let mut out: Pose = self
            .nodes
            .iter()
            .zip(&self.bind)
            .map(|(&n, &bind)| {
                let q = (self.turn * turned(&world[n]) * turned(&self.rest[n]).inverse() * self.turn.inverse()).normalize();
                (place(&world[n]) + q * (bind - place(&self.rest[n])), q)
            })
            .collect();
        if self.hinged {
            let [neck, head] = ["neck", "head"].map(|n| self.skeleton.find(n));
            out[head].0 = out[neck].0 + out[neck].1 * (self.bind[head] - self.bind[neck]);
        }
        if self.straight != 0.0 {
            let mut keys = self.keys(&out);
            for name in ["neck", "head"] {
                keys[self.skeleton.find(name)].rot *= Quat::from_rotation_y(self.straight.to_radians() * 0.5);
            }
            out = self.skeleton.world(&keys).iter().map(|m| (m.translation.into(), Quat::from_mat3a(&m.matrix3).normalize())).collect();
        }
        out
    }

    fn keys(&self, pose: &Pose) -> Vec<Key> {
        let bones = self.skeleton.bones.iter().zip(pose);
        bones
            .map(|(b, &(pos, rot))| match b.parent {
                None => Key { pos, rot },
                Some(p) => Key { pos: pose[p].1.inverse() * (pos - pose[p].0), rot: (pose[p].1.inverse() * rot).normalize() },
            })
            .collect()
    }

    /// Lowest point of what hangs on some bones
    fn lowest(&self, pose: &Pose, of: impl Fn(usize) -> bool) -> Vec3 {
        let mut m = self.mesh.clone();
        self.skeleton.deform(&mut m, None, &self.keys(pose));
        let mine = m.pos.iter().zip(&self.owner).filter(|(_, b)| of(usize::from(**b))).map(|(p, _)| *p);
        mine.min_by(|a, b| a.y.total_cmp(&b.y)).unwrap_or(Vec3::ZERO)
    }

    /// A bone and all that hangs on it
    fn chain(&self, name: &str) -> Vec<bool> {
        let first = self.skeleton.find(name);
        let mut on = vec![false; self.skeleton.bones.len()];
        for (i, b) in self.skeleton.bones.iter().enumerate() {
            on[i] = i == first || b.parent.is_some_and(|p| on[p]);
        }
        on
    }

    /// Turns a neck, tail or leg up around its first joint until nothing of it is under the ground, or down, by `down`
    /// of the way, until it lies there.
    fn lay(&self, pose: &mut Pose, name: &str, down: f32) {
        let chain = self.chain(name);
        let pivot = pose[self.skeleton.find(name)].0;
        for _ in 0..4 {
            let low = self.lowest(pose, |b| chain[b]);
            let way = if low.y < 0.0 { 1.0 } else { down };
            let arm = low - pivot;
            let flat = vec3(arm.x, 0.0, arm.z);
            if way == 0.0 || flat.length() < 0.03 {
                return;
            }
            let angle = ((-pivot.y / arm.length()).clamp(-1.0, 1.0).asin() - arm.y.atan2(flat.length())) * way;
            let q = Quat::from_axis_angle(flat.cross(Vec3::Y).normalize(), angle.clamp(-0.6, 0.6));
            for (p, _) in pose.iter_mut().zip(&chain).filter(|(_, on)| **on) {
                *p = (pivot + q * (p.0 - pivot), (q * p.1).normalize());
            }
        }
    }

    /// Steps in place become steps at `speed`: the cycle is played as fast as its paws have to go, from where the left
    /// hind paw comes down. Where that gives more than `CADENCE` cycles a second, only the part with a paw on the ground
    /// is played so fast, and the leap between them lasts longer.
    fn steps(&self, clip: &SourceClip, speed: f32) -> (Vec<Pose>, String) {
        const FINE: usize = 4;
        let source = clip.end - clip.start;
        let n = (source * FPS).round() as usize * FINE;
        let at = |u: f32| self.pose(clip, clip.start + u.rem_euclid(1.0) * source);
        let paws: Vec<_> = (0..n).map(|f| self.paws.at(&self.skeleton, &self.keys(&at(f as f32 / n as f32)))).collect();
        let own = paw_speed(&paws, source / n as f32);
        let covers = own * source;
        let first = (0..n).min_by(|a, b| paws[*a][2].1.total_cmp(&paws[*b][2].1)).unwrap_or(0);
        // The longest time without a paw on the ground
        let air = |f: usize| paws[f % n].iter().all(|p| p.0 > DOWN);
        let (from, long) = (0..n).map(|f| (f, (0..n).take_while(|i| air(f + i)).count())).max_by_key(|a| a.1).unwrap_or((0, 0));
        let exact = covers / speed;
        let ground = exact * (n - long) as f32 / n as f32;
        let leaps = exact < 1.0 / CADENCE && long > 0;
        let seconds = if leaps { (ground / (1.0 - AIR)).max(1.0 / CADENCE) } else { exact.max(1.0 / CADENCE) };
        let frames = (seconds * FPS).round().max(2.0);
        // How far the cycle is at a share of the clip
        let (start, share) = (from as f32 / n as f32, long as f32 / n as f32);
        let stands = ground * FPS / frames;
        let source_at = |v: f32| {
            let v = v.rem_euclid(1.0);
            start + share + if v < stands { v / stands * (1.0 - share) } else { 1.0 - share + (v - stands) / (1.0 - stands) * share }
        };
        // Both gaits begin with the same paw, they are blended
        let begin = first as f32 / n as f32;
        let shift = if leaps { (0..400).map(|i| i as f32 / 400.0).min_by(|a, b| apart(source_at(*a), begin).total_cmp(&apart(source_at(*b), begin))).unwrap_or(0.0) } else { 0.0 };
        let mut poses: Vec<Pose> = (0..frames as usize).map(|f| f as f32 / frames).map(|v| at(if leaps { source_at(v + shift) } else { begin + v })).collect();
        // Broad paws that tip over dip into the ground: they are bent up, or the whole animal had to hop
        for p in &mut poses {
            for leg in LEGS {
                self.lay(p, &leg.replace('#', "toe"), 0.0);
                self.lay(p, &leg.replace('#', "foot"), 0.0);
            }
        }
        let shown = if leaps { speed } else { covers * FPS / frames };
        let note = format!(
            "{covers:.2} m in {source:.2} s ({own:.2} m/s), now {:.2} s for {speed} m/s: {:.1} cycles/s, {:.0} % in the air, paws at {shown:.2} m/s",
            frames / FPS, FPS / frames, 100.0 * if leaps { 1.0 - stands } else { share }
        );
        (poses, note)
    }

    /// The head is at its goal when the game lands the blow, and a low animal has jumped up to a face by then.
    fn strike(&self, poses: &[Pose], leap: f32) -> (Vec<Pose>, String) {
        let head = self.skeleton.find("head");
        let far = |p: &Pose| p[head].0.distance(poses[0][head].0);
        let most = poses.iter().map(far).fold(0.0, f32::max);
        let hits = poses.iter().position(|p| far(p) >= most * 0.85).unwrap_or(0).max(1) as f32;
        let last = (poses.len() - 1) as f32;
        let frames = (ATTACK * FPS) as usize;
        let hind = (poses[0][self.paws.toes[2]].0 + poses[0][self.paws.toes[3]].0) * vec3(0.0, 0.5, 0.5);
        let mut out: Vec<Pose> = (0..=frames)
            .map(|f| {
                let t = f as f32 / FPS;
                let s = if t < BLOW { t / BLOW * hits } else { hits + (t - BLOW) / (ATTACK - BLOW) * (last - hits) };
                let i = (s as usize).min(poses.len() - 2);
                mix(&poses[i], &poses[i + 1], s - i as f32)
            })
            .collect();
        let mut note = format!("the blow is at {:.2} s of {:.2} s, now {BLOW} of {ATTACK}", hits / FPS, last / FPS);
        if leap > 0.0 {
            // Up around the hind paws, then off the ground
            let at = out[(BLOW * FPS) as usize][head].0 - hind;
            let pitch = (((leap - hind.y) / at.length()).min(1.0).asin() - at.y.atan2(-at.z)).clamp(0.0, 0.7);
            let rise = (leap - (hind + Quat::from_rotation_x(pitch) * at).y).clamp(0.0, 0.2);
            for (f, p) in out.iter_mut().enumerate() {
                let t = f as f32 / FPS;
                let up = smooth(0.08, BLOW - 0.02, t) * smooth(0.75, 0.42, t);
                let q = Quat::from_rotation_x(pitch * up);
                p.iter_mut().for_each(|b| *b = (hind + q * (b.0 - hind) + Vec3::Y * rise * up, (q * b.1).normalize()));
            }
            note += &format!(", jumps {:.0} degrees and {rise:.2} m up", pitch.to_degrees());
        }
        (out, note)
    }

    /// Lets the dead body lie on the ground, whatever it was made to lie on.
    fn fall(&self, poses: &mut [Pose]) -> String {
        let trunk = ["hips", "spine", "chest", "withers"].map(|n| self.skeleton.find(n));
        let low = |p: &Pose| self.lowest(p, |b| trunk.contains(&b)).y;
        let (Some(first), Some(last)) = (poses.first(), poses.last()) else { return String::new() };
        let hips = trunk[0];
        let (high, end, sunk) = (first[hips].0.y, last[hips].0.y, -low(last));
        let mut lifts = 0.0f32;
        for p in poses.iter_mut() {
            let down = ((high - p[hips].0.y) / (high - end).max(0.01)).clamp(0.0, 1.0);
            let lift = (-low(p)).max(sunk * down);
            p.iter_mut().for_each(|b| b.0.y += lift);
            for leg in LEGS {
                self.lay(p, &leg.replace("#", if leg.starts_with("front") { "shoulder" } else { "upper" }), 0.0);
            }
            self.lay(p, "tail", 0.0);
            self.lay(p, "neck", smooth(0.9, 1.0, down));
            lifts = lift;
        }
        format!("lies {lifts:.3} m higher than it was made")
    }
}

/// Between two places of a cycle
fn apart(a: f32, b: f32) -> f32 {
    let d = (a - b).rem_euclid(1.0);
    d.min(1.0 - d)
}

fn make(kind: &'static Kind) -> Result<Animal> {
    let bad = |what: &str| Error::new(format!("{}: {what}", kind.id));
    let (source, mut mesh) = made::animal(kind.id)?;
    let rest = source.pose(None, 0.0);
    let nodes: Vec<usize> = (0..source.nodes.len()).filter(|&i| source.nodes[i].joint).collect();
    let names: Vec<String> = nodes.iter().map(|&i| our_name(&source.nodes[i].name)).collect();
    let at = |name: &str| names.iter().position(|n| n == name).map(|i| Vec3::from(rest[nodes[i]].translation)).ok_or_else(|| bad(&format!("no joint for our bone {name}")));
    if names.first().is_none_or(|n| n != "root") {
        return Err(bad("the first joint is no root"));
    }
    for name in LEGS.iter().flat_map(|l| ["upper", "lower", "foot", "toe"].map(|p| l.replace('#', p))).chain(["spine", "chest", "withers", "neck", "head", "tail", "front_shoulder_l", "front_shoulder_r"].map(String::from)) {
        at(&name)?;
    }
    // Nose towards -z, on the ground, in the place and size of the sculpted one
    let shoulders = (at("front_upper_l")? + at("front_upper_r")?) * 0.5;
    let hips = (at("back_upper_l")? + at("back_upper_r")?) * 0.5;
    let ahead = shoulders - hips;
    let turn = Quat::from_rotation_y(-f32::atan2(-ahead.x, -ahead.z));
    mesh.transform(&Affine3A::from_quat(turn));
    let middle = turn * ((shoulders + hips) * 0.5);
    let (lo, hi) = mesh.bounds();
    let scale = match kind.size {
        Size::Top(h) => h / (hi.y - lo.y),
        Size::Back(h) => h / (back(&mesh, middle) - lo.y),
    };
    let place = Affine3A::from_translation(vec3(0.0, 0.0, kind.middle)) * Affine3A::from_scale(Vec3::splat(scale)) * Affine3A::from_translation(-vec3(middle.x, lo.y, middle.z));
    mesh.transform(&place);
    let to = place * Affine3A::from_quat(turn);
    if to.transform_point3(at("front_upper_l")?).x > to.transform_point3(at("front_upper_r")?).x {
        return Err(bad("left and right are the wrong way round"));
    }

    let mut bind: Vec<Vec3> = nodes.iter().map(|&i| to.transform_point3(rest[i].translation.into())).collect();
    bind[0] = vec3(0.0, to.transform_point3(at("hips")?).y, 0.0);
    // Among antlers localpipe may put the joint of the head beside the skull. It belongs where the head's skin meets
    // the neck's, or the head slides off the neck when the game turns it.
    let (neck, head) = (nodes[names.iter().position(|n| n == "neck").unwrap_or(0)], names.iter().position(|n| n == "head").unwrap_or(0));
    if let Some([nape, throat]) = kind.skull {
        let ahead = vec2(nape.y - throat.y, throat.x - nape.x).normalize();
        for (p, s) in mesh.pos.iter().zip(&mut mesh.skin) {
            let list: Vec<(usize, f32)> = s.bones.iter().zip(s.weights).map(|(b, w)| (usize::from(*b), f32::from(w))).collect();
            let both: f32 = list.iter().filter(|(b, _)| *b == neck || *b == nodes[head]).map(|l| l.1).sum();
            if both == 0.0 {
                continue;
            }
            // Antlers reach back over the line
            let on = smooth(-0.035, 0.035, (vec2(p.y, p.z) - (nape + throat) * 0.5).dot(ahead)).max(smooth(0.0, 0.05, p.y - nape.x));
            let rest = list.into_iter().filter(|(b, _)| *b != neck && *b != nodes[head]).map(|(b, w)| (b, w * (1.0 - on)));
            *s = skin_from(&rest.chain([(neck, both * (1.0 - on)), (nodes[head], (both + 255.0) * on)]).collect::<Vec<_>>());
        }
    }
    let share = |s: &cooker::scene::Skin, n: usize| s.bones.iter().zip(s.weights).filter(|(b, _)| usize::from(**b) == n).map(|(_, w)| f32::from(w)).sum::<f32>();
    let seam = mesh.pos.iter().zip(&mesh.skin).map(|(p, s)| (*p, share(s, neck) * share(s, nodes[head]))).fold((Vec3::ZERO, 0.0), |a, (p, w)| (a.0 + p * w, a.1 + w));
    let (mut notes, mut hinged) = (Vec::new(), false);
    if seam.1 > 0.0 {
        let to = seam.0 / seam.1;
        let off = to.distance(bind[head]);
        let nose = mesh.pos.iter().zip(&mesh.skin).filter(|(_, s)| share(s, nodes[head]) > 200.0).map(|(p, _)| *p).min_by(|a, b| a.z.total_cmp(&b.z)).unwrap_or(to);
        notes.push(format!("head joint at {:.3}, {off:.2} m from its seam with the neck at {to:.3}, muzzle turned {:.0} degrees to the left", bind[head], (to.x - nose.x).atan2(to.z - nose.z).to_degrees()));
        if off > 0.15 {
            (bind[head], hinged) = (to, true);
        }
    }
    let bones = nodes.iter().zip(&names).enumerate().map(|(k, (&i, name))| {
        let parent = source.nodes[i].parent.and_then(|p| nodes.iter().position(|&n| n == p));
        Bone { name: name.clone(), parent, pos: parent.map_or(bind[k], |p| bind[k] - bind[p]), rot: Quat::IDENTITY }
    });
    let skeleton = Skeleton { name: kind.skeleton.into(), bones: bones.collect(), clips: Vec::new() };
    for s in &mut mesh.skin {
        for b in &mut s.bones {
            *b = nodes.iter().position(|&n| n == usize::from(*b)).unwrap_or(0) as u8;
        }
    }
    let mesh = simplify(&mesh, kind.triangles);
    let owner = mesh.skin.iter().map(|s| s.bones[0]).collect();
    let paws = Paws::new(&skeleton, &mesh);
    let mut rig = Rig { source: &source, nodes, rest, bind, straight: kind.straight, hinged, to, turn, skeleton, mesh, owner, paws };

    let mut clips = Vec::new();
    for Take(name, from, cut) in &kind.takes {
        let clip = from.iter().find_map(|f| source.clip(f)).ok_or_else(|| bad(&format!("none of the movements {from:?} for {name}")))?;
        if clip.name != from[0] {
            println!("note: {} has no movement {}, its {name} is {}", kind.id, from[0], clip.name);
        }
        let (start, end) = if clip.name == from[0] && cut.1 > 0.0 { *cut } else { (0.0, clip.end - clip.start) };
        let end = end.min(clip.end - clip.start);
        let n = ((end - start) * FPS).round() as usize;
        let wide = |a: &Pose, b: &Pose| a.iter().zip(b).map(|(a, b)| a.1.angle_between(b.1)).fold(0.0, f32::max);
        let mut poses: Vec<Pose> = (0..=n).map(|f| rig.pose(clip, clip.start + start + f as f32 / FPS)).collect();
        let note = match *name {
            "walk" | "run" => {
                let (steps, note) = rig.steps(clip, if *name == "walk" { kind.walk } else { kind.run });
                poses = steps;
                note
            }
            "attack" => {
                let (blow, note) = rig.strike(&poses, kind.leap);
                poses = blow;
                note
            }
            "die" => rig.fall(&mut poses),
            "idle" | "threat" => {
                // The last frame is the first again. A piece out of the middle ends where it is most like its beginning,
                // and the rest of the way is mixed in.
                if cut.1 > 0.0 {
                    let end = (n / 2..=n).min_by(|a, b| wide(&poses[*a], &poses[0]).total_cmp(&wide(&poses[*b], &poses[0]))).unwrap_or(n);
                    poses.truncate(end + 1);
                }
                let last = poses.pop().ok_or_else(|| bad("an empty movement"))?;
                let wide = wide(&last, &poses[0]);
                if wide > 0.01 {
                    let begin = poses[0].clone();
                    let n = poses.len();
                    for (f, p) in poses.iter_mut().enumerate().skip(n.saturating_sub(12)) {
                        *p = mix(p, &begin, smooth(0.0, 12.0, (f + 12 - n + 1) as f32));
                    }
                }
                format!("{:.1} degrees from its end to its start", wide.to_degrees())
            }
            _ => String::new(),
        };
        // Nothing sinks in
        let mut deep = 0.0f32;
        for p in &mut poses {
            let low = rig.lowest(p, |_| true).y;
            deep = deep.min(low);
            if low < -0.01 && *name != "die" {
                p.iter_mut().for_each(|b| b.0.y -= low + 0.01);
            }
        }
        let looped = matches!(*name, "idle" | "walk" | "run" | "threat");
        let clip_of_ours = Clip { name: (*name).into(), looped, frames: poses.iter().map(|p| rig.keys(p)).collect() };
        notes.push(format!("{name:6} {:4.2} s  from {:18} lowest {deep:6.3}  {note}", clip_of_ours.duration(), clip.name));
        clips.push(clip_of_ours);
    }
    rig.skeleton.clips = clips;
    Ok(Animal { kind, skeleton: rig.skeleton, mesh: rig.mesh, notes })
}

/// Height of the back half way between shoulders and hips
pub fn back(mesh: &MeshData, middle: Vec3) -> f32 {
    let near = mesh.pos.iter().filter(|p| (p.x - middle.x).abs() < 0.05 && (p.z - middle.z).abs() < 0.05);
    near.map(|p| p.y).fold(f32::NEG_INFINITY, f32::max)
}

static ANIMALS: LazyLock<Vec<Animal>> =
    LazyLock::new(|| KINDS.par_iter().filter(|k| made::has(k.id)).map(|k| make(k).unwrap_or_else(|e| panic!("{e}"))).collect());

/// The made animal of this name, if its file is there.
pub fn get(id: &str) -> Option<&'static Animal> {
    ANIMALS.iter().find(|a| a.kind.id == id)
}

pub fn describe() -> String {
    use std::fmt::Write;
    let mut out = String::new();
    for a in ANIMALS.iter() {
        let (lo, hi) = a.mesh.bounds();
        let _ = writeln!(out, "{}: {} triangles, {} bones, {lo:.3} .. {hi:.3}", a.kind.id, a.mesh.idx.len() / 3, a.skeleton.bones.len());
        for n in &a.notes {
            let _ = writeln!(out, "  {n}");
        }
    }
    out
}
