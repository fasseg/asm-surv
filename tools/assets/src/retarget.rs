//! Clips of a foreign rig (glTF binary) carried over to our skeletons by bone name.

use std::collections::BTreeMap;
use std::f32::consts::{PI, TAU};
use std::path::Path;

use glam::{Affine3A, Mat3, Quat, Vec3};

use crate::human::Human;
use crate::rig::{Clip, FPS, Key, Skeleton, swing, two_bone};
use crate::{Error, Result};

#[derive(Clone, Copy, Debug)]
pub struct Trs {
    pub pos: Vec3,
    pub rot: Quat,
    pub scale: Vec3,
}

impl Trs {
    fn matrix(&self) -> Affine3A {
        Affine3A::from_scale_rotation_translation(self.scale, self.rot, self.pos)
    }
}

pub struct Node {
    pub name: String,
    pub parent: Option<usize>,
    pub rest: Trs,
    /// Part of the skin
    pub joint: bool,
}

/// Keys of one property of one node.
struct Channel<T> {
    times: Vec<f32>,
    values: Vec<T>,
    step: bool,
}

impl<T: Copy> Channel<T> {
    fn at(&self, t: f32, mix: impl Fn(T, T, f32) -> T) -> T {
        let n = self.times.len();
        let i = self.times.partition_point(|&k| k <= t);
        if i == 0 || n == 1 {
            return self.values[0];
        }
        if i >= n {
            return self.values[n - 1];
        }
        let (a, b) = (self.times[i - 1], self.times[i]);
        if self.step || b <= a {
            return self.values[i - 1];
        }
        mix(self.values[i - 1], self.values[i], (t - a) / (b - a))
    }
}

#[derive(Default)]
struct Track {
    pos: Option<Channel<Vec3>>,
    rot: Option<Channel<Quat>>,
    scale: Option<Channel<Vec3>>,
}

pub struct SourceClip {
    pub name: String,
    pub start: f32,
    pub end: f32,
    /// Keys per second of the densest channel
    pub rate: f32,
    tracks: BTreeMap<usize, Track>,
}

/// A rig with its clips; nodes come parents first.
pub struct Source {
    pub nodes: Vec<Node>,
    pub clips: Vec<SourceClip>,
}

impl Source {
    pub fn load(path: &Path) -> Result<Self> {
        let fail = |e: &dyn std::fmt::Display| Error::new(format!("{}: {e}", path.display()));
        let bytes = std::fs::read(path).map_err(|e| fail(&e))?;
        let gltf = gltf::Gltf::from_slice(&bytes).map_err(|e| fail(&e))?;
        let blob = gltf.blob.as_deref().ok_or_else(|| fail(&"not a binary glTF"))?;
        let doc = &gltf.document;
        let count = doc.nodes().len();
        let mut parent = vec![None; count];
        for n in doc.nodes() {
            for c in n.children() {
                parent[c.index()] = Some(n.index());
            }
        }
        // Parents first, whatever order the file has.
        let mut order: Vec<usize> = Vec::with_capacity(count);
        let mut place = vec![usize::MAX; count];
        let mut depth_first: Vec<usize> = (0..count).rev().filter(|&i| parent[i].is_none()).collect();
        while let Some(i) = depth_first.pop() {
            if place[i] != usize::MAX {
                return Err(fail(&"nodes form a loop"));
            }
            place[i] = order.len();
            order.push(i);
            let node = doc.nodes().nth(i).expect("counted");
            depth_first.extend(node.children().map(|c| c.index()).collect::<Vec<_>>().into_iter().rev());
        }
        if order.len() != count {
            return Err(fail(&"nodes form a loop"));
        }
        let joints: Vec<usize> = doc.skins().flat_map(|s| s.joints().map(|j| j.index()).collect::<Vec<_>>()).collect();
        let all: Vec<gltf::Node<'_>> = doc.nodes().collect();
        let nodes = order
            .iter()
            .map(|&i| {
                let (t, r, s) = all[i].transform().decomposed();
                Node {
                    name: all[i].name().unwrap_or("").to_string(),
                    parent: parent[i].map(|p| place[p]),
                    rest: Trs { pos: t.into(), rot: Quat::from_array(r).normalize(), scale: s.into() },
                    joint: joints.contains(&i),
                }
            })
            .collect();
        let mut clips = Vec::new();
        for a in doc.animations() {
            let mut clip = SourceClip {
                name: a.name().unwrap_or("").to_string(),
                start: f32::INFINITY,
                end: f32::NEG_INFINITY,
                rate: 0.0,
                tracks: BTreeMap::new(),
            };
            for c in a.channels() {
                let reader = c.reader(|_| Some(blob));
                let Some(times) = reader.read_inputs() else { continue };
                let mut times: Vec<f32> = times.collect();
                if times.is_empty() || times.iter().any(|t| !t.is_finite()) {
                    continue;
                }
                use gltf::animation::Interpolation;
                use gltf::animation::util::ReadOutputs;
                let kind = c.sampler().interpolation();
                // Spline keys come as (tangent, value, tangent); the values alone are close enough at this density.
                let pick = |n: usize| if kind == Interpolation::CubicSpline { n * 3 + 1 } else { n };
                let track = clip.tracks.entry(place[c.target().node().index()]).or_default();
                let step = kind == Interpolation::Step;
                let keys = times.len();
                match reader.read_outputs() {
                    Some(ReadOutputs::Translations(v)) => {
                        let v: Vec<Vec3> = v.map(Vec3::from).collect();
                        let values: Vec<Vec3> = (0..keys).filter_map(|n| v.get(pick(n)).copied()).collect();
                        times.truncate(values.len());
                        track.pos = Some(Channel { times: times.clone(), values, step });
                    }
                    Some(ReadOutputs::Rotations(v)) => {
                        let v: Vec<Quat> = v.into_f32().map(|q| Quat::from_array(q).normalize()).collect();
                        let values: Vec<Quat> = (0..keys).filter_map(|n| v.get(pick(n)).copied()).collect();
                        times.truncate(values.len());
                        track.rot = Some(Channel { times: times.clone(), values, step });
                    }
                    Some(ReadOutputs::Scales(v)) => {
                        let v: Vec<Vec3> = v.map(Vec3::from).collect();
                        let values: Vec<Vec3> = (0..keys).filter_map(|n| v.get(pick(n)).copied()).collect();
                        times.truncate(values.len());
                        track.scale = Some(Channel { times: times.clone(), values, step });
                    }
                    _ => continue,
                }
                if let (Some(first), Some(last)) = (times.first(), times.last()) {
                    clip.start = clip.start.min(*first);
                    clip.end = clip.end.max(*last);
                    if times.len() > 1 && last > first {
                        clip.rate = clip.rate.max((times.len() - 1) as f32 / (last - first));
                    }
                }
            }
            if clip.end > clip.start {
                clips.push(clip);
            }
        }
        Ok(Self { nodes, clips })
    }

    pub fn find(&self, name: &str) -> Option<usize> {
        self.nodes.iter().position(|n| n.name == name)
    }

    pub fn clip(&self, name: &str) -> Option<&SourceClip> {
        self.clips.iter().find(|c| c.name == name)
    }

    /// Every node relative to its parent at a time of a clip, or in the rest pose.
    pub fn locals(&self, clip: Option<&SourceClip>, t: f32) -> Vec<Trs> {
        let mut out: Vec<Trs> = self.nodes.iter().map(|n| n.rest).collect();
        for (&i, track) in clip.iter().flat_map(|c| &c.tracks) {
            let k = &mut out[i];
            if let Some(c) = &track.pos {
                k.pos = c.at(t, |a, b, f| a.lerp(b, f));
            }
            if let Some(c) = &track.rot {
                k.rot = c.at(t, |a, b, f| a.slerp(b, f));
            }
            if let Some(c) = &track.scale {
                k.scale = c.at(t, |a, b, f| a.lerp(b, f));
            }
        }
        out
    }

    /// Model space transforms at a time of a clip, or of the rest pose.
    pub fn pose(&self, clip: Option<&SourceClip>, t: f32) -> Vec<Affine3A> {
        let mut out: Vec<Affine3A> = Vec::with_capacity(self.nodes.len());
        for (n, k) in self.nodes.iter().zip(self.locals(clip, t)) {
            let local = k.matrix();
            out.push(n.parent.map_or(local, |p| out[p] * local));
        }
        out
    }

    /// The rig and its clips as text.
    pub fn describe(&self) -> String {
        use std::fmt::Write;
        let mut out = String::new();
        let world = self.pose(None, 0.0);
        let depth = |mut i: usize| {
            let mut d = 0;
            while let Some(p) = self.nodes[i].parent {
                (i, d) = (p, d + 1);
            }
            d
        };
        let _ = writeln!(out, "{} nodes, {} joints", self.nodes.len(), self.nodes.iter().filter(|n| n.joint).count());
        for (i, n) in self.nodes.iter().enumerate() {
            let (s, r, t) = world[i].to_scale_rotation_translation();
            let (axis, angle) = r.to_axis_angle();
            let _ = writeln!(
                out,
                "{:2} {}{}{}  at {:.3} {:.3} {:.3}  turned {:.0} deg about {:.2} {:.2} {:.2}  scale {:.3}  local {:.3} {:.3} {:.3}",
                i,
                "  ".repeat(depth(i)),
                n.name,
                if n.joint { "" } else { " (no joint)" },
                t.x, t.y, t.z,
                angle.to_degrees(), axis.x, axis.y, axis.z,
                s.x,
                n.rest.pos.x, n.rest.pos.y, n.rest.pos.z,
            );
        }
        let _ = writeln!(out, "{} clips", self.clips.len());
        for c in &self.clips {
            let _ = writeln!(out, "{:32} {:6.3} s  {:3.0} Hz  {} tracks", c.name, c.end - c.start, c.rate, c.tracks.len());
        }
        out
    }

    /// Where the hips, hands and feet of a clip are at each tenth of a second, to find its moments.
    pub fn trace(&self, name: &str) -> Result<String> {
        use std::fmt::Write;
        let clip = self.clip(name).ok_or_else(|| Error::new(format!("no clip {name}")))?;
        let ends = |part: &str| self.nodes.iter().position(|n| n.joint && n.name.to_lowercase().ends_with(part));
        let joints: Vec<(&str, usize)> = [
            ("hips", ends("hips").or(ends("pelvis"))),
            ("hand l", ends("hand.l").or(ends("hand_l"))),
            ("hand r", ends("hand.r").or(ends("hand_r"))),
            ("foot l", ends("foot.l").or(ends("foot_l"))),
            ("foot r", ends("foot.r").or(ends("foot_r"))),
        ]
        .into_iter()
        .filter_map(|(n, i)| Some((n, i?)))
        .collect();
        let mut out = format!("{name}: time, then x y z of {}\n", joints.iter().map(|j| j.0).collect::<Vec<_>>().join(", "));
        let steps = ((clip.end - clip.start) * 10.0).round() as usize;
        for i in 0..=steps {
            let t = i as f32 * 0.1;
            let world = self.pose(Some(clip), clip.start + t);
            let _ = write!(out, "{t:4.1}");
            for &(_, j) in &joints {
                let p = world[j].translation;
                let _ = write!(out, "  {:5.2} {:5.2} {:5.2}", p.x, p.y, p.z);
            }
            out.push('\n');
        }
        Ok(out)
    }
}

/// How one of our bones takes over a turn of theirs.
#[derive(Clone, Copy, PartialEq)]
enum Kind {
    /// Both rest poses mean the same upright stance.
    Trunk,
    /// Brought to their rest direction first: their arms are level, their legs straight down.
    Limb,
    /// Fingers and toes keep to the hand or foot as theirs do.
    Leaf,
}

/// Their bone in library 1 and library 2, ours (the first that exists), and how. `#` is the side.
const BONES: &[(&str, &str, &[&str], Kind)] = &[
    ("DEF-hips", "pelvis", &["hips"], Kind::Trunk),
    ("DEF-spine.001", "spine_01", &["spine"], Kind::Trunk),
    ("DEF-spine.002", "spine_02", &["spine_b"], Kind::Trunk),
    ("DEF-spine.003", "spine_03", &["chest"], Kind::Trunk),
    ("DEF-neck", "neck_01", &["neck"], Kind::Trunk),
    ("DEF-head", "Head", &["head"], Kind::Trunk),
    ("DEF-shoulder#", "clavicle#", &["shoulder#"], Kind::Trunk),
    ("DEF-upper_arm#", "upperarm#", &["upper_arm#"], Kind::Limb),
    ("DEF-forearm#", "lowerarm#", &["lower_arm#"], Kind::Limb),
    ("DEF-hand#", "hand#", &["hand#"], Kind::Limb),
    ("DEF-thumb.01#", "thumb_01#", &["thumb1#"], Kind::Leaf),
    ("DEF-thumb.02#", "thumb_02#", &["thumb2#", "thumb#"], Kind::Leaf),
    ("DEF-thumb.03#", "thumb_03#", &["thumb3#"], Kind::Leaf),
    ("DEF-f_index.01#", "index_01#", &["index1#"], Kind::Leaf),
    ("DEF-f_index.02#", "index_02#", &["index2#"], Kind::Leaf),
    ("DEF-f_index.03#", "index_03#", &["index3#"], Kind::Leaf),
    ("DEF-f_middle.01#", "middle_01#", &["middle1#", "fingers_a#"], Kind::Leaf),
    ("DEF-f_middle.02#", "middle_02#", &["middle2#", "fingers_b#"], Kind::Leaf),
    ("DEF-f_middle.03#", "middle_03#", &["middle3#"], Kind::Leaf),
    ("DEF-f_ring.01#", "ring_01#", &["ring1#"], Kind::Leaf),
    ("DEF-f_ring.02#", "ring_02#", &["ring2#"], Kind::Leaf),
    ("DEF-f_ring.03#", "ring_03#", &["ring3#"], Kind::Leaf),
    ("DEF-f_pinky.01#", "pinky_01#", &["little1#"], Kind::Leaf),
    ("DEF-f_pinky.02#", "pinky_02#", &["little2#"], Kind::Leaf),
    ("DEF-f_pinky.03#", "pinky_03#", &["little3#"], Kind::Leaf),
    ("DEF-thigh#", "thigh#", &["upper_leg#"], Kind::Limb),
    ("DEF-shin#", "calf#", &["lower_leg#"], Kind::Limb),
    ("DEF-foot#", "foot#", &["foot#"], Kind::Trunk),
    ("DEF-toe#", "ball#", &["toe#"], Kind::Leaf),
];

/// One of our clips, cut from one of theirs.
#[derive(Clone, Copy)]
pub struct Take {
    pub name: &'static str,
    pub from: &'static str,
    pub looped: bool,
    /// Seconds into their clip; an end of 0 is their end.
    pub cut: (f32, f32),
    pub mirror: bool,
    pub reverse: bool,
    /// Played this much faster.
    pub rate: f32,
    /// 0: arms turned as theirs. 1: wrists where theirs are before the chest, for hands that touch.
    pub hands: f32,
    /// Turns the whole body so that its chest faces ahead on average.
    pub face: bool,
    /// Feet apart: their distance from the middle times `.0`, plus `.1` metres per side.
    pub stance: (f32, f32),
    /// Hips higher by this many metres, for knees that are bent more than we like.
    pub rise: f32,
    /// Hanging arms closer to the body, degrees.
    pub tuck: f32,
    /// The upper body bends forwards by this many degrees, the head half of it back.
    pub lean: f32,
    /// The feet travel this many degrees to the left of ahead, the body keeps facing ahead;
    /// `.1` is how much of the foot's roll from heel to toe goes away.
    pub travel: (f32, f32),
    /// How much of their hips' dip below standing is kept, for softer landings.
    pub sink: f32,
    /// Steps this much longer than theirs.
    pub stride: f32,
    /// How much of the bend of their fingers is kept: their idle hands are fists, ours hang loose.
    pub grip: f32,
}

pub const fn take(name: &'static str, from: &'static str, looped: bool) -> Take {
    Take {
        name,
        from,
        looped,
        cut: (0.0, 0.0),
        mirror: false,
        reverse: false,
        rate: 1.0,
        hands: 0.0,
        face: false,
        stance: (1.0, 0.0),
        rise: 0.0,
        tuck: 0.0,
        lean: 0.0,
        travel: (0.0, 0.0),
        sink: 1.0,
        stride: 1.0,
        grip: 0.3,
    }
}

impl Take {
    pub const fn cut(mut self, from: f32, to: f32) -> Self {
        self.cut = (from, to);
        self
    }
    pub const fn mirror(mut self) -> Self {
        self.mirror = true;
        self
    }
    pub const fn reverse(mut self) -> Self {
        self.reverse = true;
        self
    }
    pub const fn rate(mut self, rate: f32) -> Self {
        self.rate = rate;
        self
    }
    pub const fn hands(mut self, share: f32) -> Self {
        self.hands = share;
        self
    }
    pub const fn face(mut self) -> Self {
        self.face = true;
        self
    }
    pub const fn stance(mut self, scale: f32, add: f32) -> Self {
        self.stance = (scale, add);
        self
    }
    pub const fn tuck(mut self, degrees: f32) -> Self {
        self.tuck = degrees;
        self
    }
    pub const fn lean(mut self, degrees: f32) -> Self {
        self.lean = degrees;
        self
    }
    pub const fn travel(mut self, degrees: f32, flat: f32) -> Self {
        self.travel = (degrees, flat);
        self
    }
    pub const fn sink(mut self, share: f32) -> Self {
        self.sink = share;
        self
    }
    pub const fn stride(mut self, scale: f32) -> Self {
        self.stride = scale;
        self
    }
    pub const fn grip(mut self, share: f32) -> Self {
        self.grip = share;
        self
    }
    pub const fn named(mut self, name: &'static str) -> Self {
        self.name = name;
        self
    }
}

struct Mapped {
    /// Their node
    node: usize,
    /// Their nodes that cover the same stretch of the spine, with their shares; empty elsewhere.
    spine: Vec<(usize, f32)>,
    /// Brings our bind pose to their rest stance, in model space.
    stance: Quat,
}

/// Sole points of a foot, relative to the ankle (heel, ball) and to the toe joint (tip).
#[derive(Clone, Copy)]
struct Sole {
    heel: Vec3,
    ball: Vec3,
    tip: Vec3,
}

struct Side {
    /// upper, lower, end bone
    leg: [usize; 3],
    arm: [usize; 3],
    toe: usize,
    twist: Option<usize>,
    sole: Sole,
    /// Their nodes: thigh, foot, ball, upper arm, hand
    theirs: [usize; 5],
    their_sole: Sole,
}

/// Fits the clips of one source to one of our skeletons.
pub struct Fit<'a> {
    source: &'a Source,
    s: &'a Skeleton,
    map: Vec<Option<Mapped>>,
    /// Their rest pose, facing our way.
    rest: Vec<(Vec3, Quat)>,
    /// Their node on the other side, for mirrored takes.
    partner: Vec<usize>,
    bind: Vec<(Vec3, Quat)>,
    sides: [Side; 2],
    /// Our leg length over theirs.
    scale: f32,
    /// Our reach from the breastbone to the wrist over theirs.
    reach: f32,
    /// Per bone: the arm it belongs to, and how many of spine and chest it hangs on (head: 3).
    arm_of: Vec<Option<usize>>,
    above: Vec<u8>,
    /// Which bones are parts of fingers
    finger: Vec<bool>,
    /// Their chest
    chest: usize,
}

fn turned(m: &Affine3A) -> (Vec3, Quat) {
    // Theirs face +z, ours -z.
    let (_, r, t) = m.to_scale_rotation_translation();
    (Vec3::new(-t.x, t.y, -t.z), (Quat::from_rotation_y(PI) * r).normalize())
}

fn mirrored(k: (Vec3, Quat)) -> (Vec3, Quat) {
    (Vec3::new(-k.0.x, k.0.y, k.0.z), Quat::from_xyzw(k.1.x, -k.1.y, -k.1.z, k.1.w))
}

impl<'a> Fit<'a> {
    pub fn new(source: &'a Source, h: &'a Human) -> Result<Self> {
        let s = &h.skeleton;
        let bind: Vec<(Vec3, Quat)> = s
            .world(&s.bind())
            .iter()
            .map(|m| (Vec3::from(m.translation), Quat::from_mat3a(&m.matrix3).normalize()))
            .collect();
        let rest: Vec<(Vec3, Quat)> = source.pose(None, 0.0).iter().map(turned).collect();
        let theirs = |one: &str, two: &str, side: usize| {
            let n = one.replace('#', [".L", ".R"][side]);
            source.find(&n).or_else(|| source.find(&two.replace('#', ["_l", "_r"][side])))
        };
        let must = |one: &str, two: &str, side: usize| {
            theirs(one, two, side).ok_or_else(|| Error::new(format!("the animation rig has no bone {one}")))
        };
        let ours = |name: &str, side: usize| s.bones.iter().position(|b| b.name == name.replace('#', ["_l", "_r"][side]));
        let partner = (0..source.nodes.len())
            .map(|i| {
                let n = &source.nodes[i].name;
                let other = [(".L", ".R"), (".R", ".L"), ("_l", "_r"), ("_r", "_l")]
                    .iter()
                    .find_map(|(a, b)| n.strip_suffix(a).map(|stem| format!("{stem}{b}")));
                other.and_then(|o| source.find(&o)).unwrap_or(i)
            })
            .collect();
        let mut map: Vec<Option<Mapped>> = (0..s.bones.len()).map(|_| None).collect();
        let hand_turn: Vec<Quat> = (0..2)
            .map(|side| {
                // The same frame on both hands: along the fingers, from the little finger to the index.
                let frame = |forward: Vec3, up: Vec3| {
                    let up = up.normalize();
                    let f = forward.reject_from(up).normalize();
                    Mat3::from_cols(f, up, f.cross(up))
                };
                let at = |one: &str, two: &str| must(one, two, side).map(|i| rest[i].0);
                let knuckles = [at("DEF-f_index.01#", "index_01#")?, at("DEF-f_middle.01#", "middle_01#")?, at("DEF-f_ring.01#", "ring_01#")?, at("DEF-f_pinky.01#", "pinky_01#")?];
                let wrist = at("DEF-hand#", "hand#")?;
                let their = frame(knuckles.iter().sum::<Vec3>() / 4.0 - wrist, knuckles[0] - knuckles[3]);
                let hand = h.hand(side == 1);
                let our = frame(hand.forward, hand.up);
                Ok(Quat::from_mat3(&(their * our.transpose())).normalize())
            })
            .collect::<Result<_>>()?;
        for (one, two, names, kind) in BONES {
            for side in 0..(if one.contains('#') { 2 } else { 1 }) {
                let Some(bone) = names.iter().find_map(|n| ours(n, side)) else { continue };
                let node = must(one, two, side)?;
                let name = s.bones[bone].name.as_str();
                let stance = if name.starts_with("hand") {
                    hand_turn[side]
                } else if *kind == Kind::Limb {
                    // Towards the next joint of the limb, which is not always the first child.
                    let next = |n: &str| ours(n, side).map(|i| bind[i].0);
                    let (to, their_to) = match name.split_at(name.len() - 2).0 {
                        "upper_arm" => (next("lower_arm#"), must("DEF-forearm#", "lowerarm#", side)?),
                        "lower_arm" => (next("hand#"), must("DEF-hand#", "hand#", side)?),
                        "upper_leg" => (next("lower_leg#"), must("DEF-shin#", "calf#", side)?),
                        _ => (next("foot#"), must("DEF-foot#", "foot#", side)?),
                    };
                    let to = to.ok_or_else(|| Error::new(format!("{}: no joint after {name}", s.name)))?;
                    swing(to - bind[bone].0, rest[their_to].0 - rest[node].0)
                } else if *kind == Kind::Leaf {
                    let parent = s.bones[bone].parent.and_then(|p| map[p].as_ref());
                    parent.map_or(Quat::IDENTITY, |m| m.stance)
                } else {
                    Quat::IDENTITY
                };
                map[bone] = Some(Mapped { node, spine: Vec::new(), stance });
            }
        }
        // Spines are cut differently: each of our stretches turns like theirs at the same height.
        let their_spine = [must("DEF-spine.001", "spine_01", 0)?, must("DEF-spine.002", "spine_02", 0)?, must("DEF-spine.003", "spine_03", 0)?, must("DEF-neck", "neck_01", 0)?];
        let mut our_spine: Vec<usize> = ["spine", "spine_b", "chest", "neck"].iter().filter_map(|n| ours(n, 0)).collect();
        if our_spine.len() >= 2 && our_spine.last() == ours("neck", 0).as_ref() {
            let stops = |joints: &[Vec3]| {
                let mut at = vec![0.0f32];
                for w in joints.windows(2) {
                    at.push(at[at.len() - 1] + w[0].distance(w[1]));
                }
                let total = at[at.len() - 1].max(1e-6);
                at.iter().map(|a| a / total).collect::<Vec<f32>>()
            };
            let theirs = stops(&their_spine.map(|i| rest[i].0));
            let mine = stops(&our_spine.iter().map(|&i| bind[i].0).collect::<Vec<_>>());
            our_spine.pop();
            for (k, &bone) in our_spine.iter().enumerate() {
                let shares = (0..3)
                    .map(|j| (their_spine[j], (mine[k + 1].min(theirs[j + 1]) - mine[k].max(theirs[j])).max(0.0)))
                    .filter(|s| s.1 > 1e-4)
                    .collect();
                if let Some(m) = &mut map[bone] {
                    m.spine = shares;
                }
            }
        }
        let need = |name: &str, side: usize| ours(name, side).ok_or_else(|| Error::new(format!("{} has no bone {name}", s.name)));
        let side = |i: usize| -> Result<Side> {
            let leg = [need("upper_leg#", i)?, need("lower_leg#", i)?, need("foot#", i)?];
            let arm = [need("upper_arm#", i)?, need("lower_arm#", i)?, need("hand#", i)?];
            let toe = need("toe#", i)?;
            let theirs = [
                must("DEF-thigh#", "thigh#", i)?,
                must("DEF-foot#", "foot#", i)?,
                must("DEF-toe#", "ball#", i)?,
                must("DEF-upper_arm#", "upperarm#", i)?,
                must("DEF-hand#", "hand#", i)?,
            ];
            let flat = |p: Vec3| Vec3::new(p.x, 0.0, p.z);
            let (ankle, ball) = (bind[leg[2]].0, bind[toe].0);
            // Where the body's own foot ends, front and back.
            let (lo, hi) = h.bounds_of(&[&s.bones[leg[2]].name, &s.bones[toe].name]);
            let sole = Sole {
                heel: Vec3::new(ankle.x, 0.0, hi.z - 0.012) - ankle,
                ball: flat(ball) - ankle,
                tip: Vec3::new(ball.x, 0.0, lo.z + 0.012) - ball,
            };
            let (ankle, ball) = (rest[theirs[1]].0, rest[theirs[2]].0);
            let their_sole = Sole {
                heel: Vec3::new(ankle.x, 0.0, ankle.z + 0.06) - ankle,
                ball: flat(ball) - ankle,
                tip: Vec3::new(ball.x, 0.0, ball.z - 0.079) - ball,
            };
            Ok(Side { leg, arm, toe, twist: ours("twist#", i), sole, theirs, their_sole })
        };
        let sides = [side(0)?, side(1)?];
        let length = |p: &[(Vec3, Quat)], ids: [usize; 3]| p[ids[0]].0.distance(p[ids[1]].0) + p[ids[1]].0.distance(p[ids[2]].0);
        let their_leg = [must("DEF-thigh#", "thigh#", 1)?, must("DEF-shin#", "calf#", 1)?, must("DEF-foot#", "foot#", 1)?];
        let their_arm = [must("DEF-upper_arm#", "upperarm#", 1)?, must("DEF-forearm#", "lowerarm#", 1)?, must("DEF-hand#", "hand#", 1)?];
        let scale = length(&bind, sides[1].leg) / length(&rest, their_leg);
        let reach = (length(&bind, sides[1].arm) + bind[sides[1].arm[0]].0.x.abs()) / (length(&rest, their_arm) + rest[their_arm[0]].0.x.abs());
        let chest = must("DEF-spine.003", "spine_03", 0)?;
        let under = |b: usize, root: Option<usize>| {
            let mut at = Some(b);
            while let Some(i) = at {
                if Some(i) == root {
                    return true;
                }
                at = s.bones[i].parent;
            }
            false
        };
        let arm_of = (0..s.bones.len()).map(|b| (0..2).find(|&i| under(b, Some(sides[i].arm[0])))).collect();
        let above = (0..s.bones.len())
            .map(|b| if under(b, ours("head", 0)) { 3 } else { u8::from(under(b, ours("spine", 0))) + u8::from(under(b, ours("chest", 0))) })
            .collect();
        let finger = (0..s.bones.len())
            .map(|b| !s.bones[b].name.starts_with("grip") && sides.iter().any(|side| b != side.arm[2] && under(b, Some(side.arm[2]))))
            .collect();
        Ok(Self { source, s, map, rest, partner, bind, sides, scale, reach, arm_of, above, finger, chest })
    }

    /// Their pose at a time, facing our way; nodes swapped and reflected for mirrored takes.
    fn theirs(&self, clip: &SourceClip, t: f32, mirror: bool, spin: Quat) -> Vec<(Vec3, Quat)> {
        let world: Vec<(Vec3, Quat)> = self.source.pose(Some(clip), t).iter().map(turned).collect();
        let world: Vec<(Vec3, Quat)> = if mirror { (0..world.len()).map(|i| mirrored(world[self.partner[i]])).collect() } else { world };
        world.iter().map(|k| (spin * k.0, (spin * k.1).normalize())).collect()
    }

    /// The turn about the vertical that makes their chest face ahead on average.
    fn facing(&self, clip: &SourceClip, times: &[f32], mirror: bool) -> Quat {
        let mut sum = Vec3::ZERO;
        for &t in times {
            let their = self.theirs(clip, t, mirror, Quat::IDENTITY);
            sum += (their[self.chest].1 * self.rest[self.chest].1.inverse()) * Vec3::NEG_Z;
        }
        Quat::from_rotation_y(-(-sum.x).atan2(-sum.z))
    }

    /// Model space turns and places of our bones for one of their poses.
    fn pose(&self, their: &[(Vec3, Quat)], take: &Take) -> Vec<Key> {
        let s = self.s;
        let n = s.bones.len();
        let mut rot = vec![Quat::IDENTITY; n];
        let mut pos = vec![Vec3::ZERO; n];
        // What their bone has turned since its rest pose.
        let delta = |node: usize| (their[node].1 * self.rest[node].1.inverse()).normalize();
        let blended = |m: &Mapped| {
            if m.spine.is_empty() {
                return delta(m.node);
            }
            let first = delta(m.spine[0].0);
            let sum = m.spine.iter().fold(Quat::from_xyzw(0.0, 0.0, 0.0, 0.0), |sum, &(node, share)| {
                let q = delta(node);
                sum + if q.dot(first) < 0.0 { -q } else { q } * share
            });
            sum.normalize()
        };
        // Hanging arms come closer to the body, level ones stay.
        let tuck = [0, 1].map(|i| {
            let upper = self.sides[i].arm[0];
            let Some(m) = &self.map[upper] else { return Quat::IDENTITY };
            let along = delta(m.node) * m.stance * (self.bind[self.sides[i].arm[1]].0 - self.bind[upper].0).normalize();
            let down = (-along.y).clamp(0.0, 1.0);
            Quat::from_rotation_z(take.tuck.to_radians() * down * down * if i == 0 { 1.0 } else { -1.0 })
        });
        let bend = |b: usize| match self.above[b] {
            0 => Quat::IDENTITY,
            3 => Quat::from_rotation_x(-take.lean.to_radians() * 0.5),
            n => Quat::from_rotation_x(-take.lean.to_radians() * 0.5 * f32::from(n)),
        };
        let turn = |b: usize, rot: &[Quat]| match (&self.map[b], s.bones[b].parent) {
            (Some(m), _) => {
                let q = blended(m) * m.stance * self.bind[b].1;
                (bend(b) * self.arm_of[b].map_or(q, |i| tuck[i] * q)).normalize()
            }
            (None, Some(p)) => (rot[p] * s.bones[b].rot).normalize(),
            (None, None) => self.bind[b].1,
        };
        let place = |b: usize, rot: &mut [Quat], pos: &mut [Vec3]| {
            rot[b] = turn(b, rot);
            if let Some(p) = s.bones[b].parent {
                pos[b] = pos[p] + rot[p] * s.bones[b].pos;
            }
        };
        // The hips ride as high over the ankles as theirs, measured in leg lengths.
        let k = self.scale;
        let [l, r] = &self.sides;
        let mid = |p: &dyn Fn(usize) -> Vec3, a: usize, b: usize| (p(a) + p(b)) * 0.5;
        let mut their_mid = mid(&|i| their[i].0, l.theirs[0], r.theirs[0]);
        let stand = mid(&|i| self.rest[i].0, l.theirs[0], r.theirs[0]).y;
        their_mid.y = stand + (their_mid.y - stand) * if their_mid.y < stand { take.sink } else { 1.0 };
        let (ankle, their_ankle) = (mid(&|i| self.bind[i].0, l.leg[2], r.leg[2]).y, mid(&|i| self.rest[i].0, l.theirs[1], r.theirs[1]).y);
        let travel = Quat::from_rotation_y(take.travel.0.to_radians());
        let goal = travel * Vec3::new(their_mid.x * k, ankle + (their_mid.y - their_ankle) * k + take.rise, their_mid.z * k * take.stride);
        rot[0] = turn(0, &rot);
        let hips_to_mid = (rot[0] * self.bind[0].1.inverse()) * (mid(&|i| self.bind[i].0, l.leg[0], r.leg[0]) - self.bind[0].0);
        pos[0] = goal - hips_to_mid;
        for b in 1..n {
            place(b, &mut rot, &mut pos);
        }
        // Feet: each sole point goes where theirs is, the lowest one counts most.
        let mut ankles = [Vec3::ZERO; 2];
        for (i, side) in self.sides.iter().enumerate() {
            let (foot, toe) = (side.leg[2], side.toe);
            let (their_foot, their_ball) = (side.theirs[1], side.theirs[2]);
            let (df, dt) = (delta(their_foot), delta(their_ball));
            let sideways = take.travel.0 != 0.0;
            if sideways {
                // Feet that go sideways do not roll from heel to toe.
                let flat = |q: Quat, b: usize| (Quat::IDENTITY.slerp(q * self.bind[b].1.inverse(), 1.0 - take.travel.1) * self.bind[b].1).normalize();
                rot[foot] = flat(rot[foot], foot);
                rot[toe] = flat(rot[toe], toe);
            }
            let their_points = [
                their[their_foot].0 + df * side.their_sole.heel,
                their[their_foot].0 + df * side.their_sole.ball,
                their[their_ball].0 + dt * side.their_sole.tip,
            ];
            // Ours, relative to the ankle
            let to_toe = rot[foot] * s.bones[toe].pos;
            let free = |q: Quat, b: usize| q * self.bind[b].1.inverse();
            let points = [
                free(rot[foot], foot) * side.sole.heel,
                free(rot[foot], foot) * side.sole.ball,
                to_toe + free(rot[toe], toe) * side.sole.tip,
            ];
            let (mut sum, mut total) = (Vec3::ZERO, 0.0);
            for (n, (theirs, ours)) in their_points.iter().zip(&points).enumerate() {
                // Sideways only the ball leads, whose track stays straight when it is turned.
                let w = if sideways { f32::from(u8::from(n == 1)) } else { (-theirs.y.max(0.0) / 0.02).exp() + 1e-4 };
                let apart = Vec3::new(theirs.x * k * take.stance.0 + if i == 0 { -take.stance.1 } else { take.stance.1 }, theirs.y * k, theirs.z * k * take.stride);
                sum += (travel * apart - *ours) * w;
                total += w;
            }
            let mut at = sum / total;
            // Nothing goes into the ground.
            let low = points.iter().map(|p| at.y + p.y).fold(f32::INFINITY, f32::min);
            at.y -= low.min(0.0);
            ankles[i] = at;
        }
        // Legs that cannot reach pull the hips along.
        for _ in 0..4 {
            for (i, side) in self.sides.iter().enumerate() {
                let length = (self.bind[side.leg[0]].0.distance(self.bind[side.leg[1]].0) + self.bind[side.leg[1]].0.distance(self.bind[side.leg[2]].0)) * 0.998;
                let to = ankles[i] - pos[side.leg[0]];
                if to.length() > length {
                    let pull = to.normalize() * (to.length() - length);
                    for p in &mut pos {
                        *p += pull;
                    }
                }
            }
        }
        for (i, side) in self.sides.iter().enumerate() {
            let ids = side.leg;
            // The knee keeps facing where their leg turns it.
            let knee = rot[ids[0]] * self.bind[ids[0]].1.inverse() * Vec3::NEG_Z + rot[ids[1]] * self.bind[ids[1]].1.inverse() * Vec3::NEG_Z;
            let limb = two_bone(ids.map(|b| self.bind[b].0), Vec3::NEG_Z, pos[ids[0]], ankles[i], knee);
            rot[ids[0]] = (limb.upper * self.bind[ids[0]].1).normalize();
            rot[ids[1]] = (limb.lower * self.bind[ids[1]].1).normalize();
            pos[ids[1]] = limb.joint;
            pos[ids[2]] = limb.end;
            pos[side.toe] = pos[ids[2]] + rot[ids[2]] * s.bones[side.toe].pos;
        }
        if take.hands > 0.0 {
            let (ours_mid, theirs_mid) = (mid(&|i| pos[i], l.arm[0], r.arm[0]), mid(&|i| their[i].0, l.theirs[3], r.theirs[3]));
            for side in &self.sides {
                let ids = side.arm;
                let wrist = ours_mid + (their[side.theirs[4]].0 - theirs_mid) * self.reach;
                let goal = pos[ids[2]].lerp(wrist, take.hands);
                let elbow = pos[ids[1]] - (pos[ids[0]] + pos[ids[2]]) * 0.5 + rot[ids[0]] * self.bind[ids[0]].1.inverse() * Vec3::Z * 0.02;
                let limb = two_bone(ids.map(|b| self.bind[b].0), Vec3::Z, pos[ids[0]], goal, elbow);
                rot[ids[0]] = (limb.upper * self.bind[ids[0]].1).normalize();
                rot[ids[1]] = (limb.lower * self.bind[ids[1]].1).normalize();
                pos[ids[1]] = limb.joint;
                pos[ids[2]] = limb.end;
            }
        }
        // Part of the wrist's turn about the forearm goes to the bone made for it, or to the forearm itself.
        for side in &self.sides {
            let [_, lower, hand] = side.arm;
            let free = |b: usize| rot[b] * self.bind[b].1.inverse();
            let axis = (self.bind[hand].0 - self.bind[lower].0).normalize();
            let relative = free(lower).inverse() * free(hand);
            let angle = 2.0 * relative.xyz().dot(axis).atan2(relative.w);
            let angle = (angle + PI).rem_euclid(TAU) - PI;
            match side.twist {
                // As `Animator::solve` spreads it
                Some(twist) => {
                    let base = free(lower);
                    rot[lower] = (base * Quat::from_axis_angle(axis, angle * 0.2) * self.bind[lower].1).normalize();
                    rot[twist] = (base * Quat::from_axis_angle(axis, angle * 0.65) * self.bind[twist].1).normalize();
                }
                None => rot[lower] = (free(lower) * Quat::from_axis_angle(axis, angle * 0.4) * self.bind[lower].1).normalize(),
            }
        }
        (0..n)
            .map(|b| match s.bones[b].parent {
                None => Key { pos: pos[b], rot: rot[b] },
                // Bone lengths stay ours.
                Some(p) => {
                    let turn = (rot[p].inverse() * rot[b]).normalize();
                    Key { pos: s.bones[b].pos, rot: if self.finger[b] { s.bones[b].rot.slerp(turn, take.grip) } else { turn } }
                }
            })
            .collect()
    }

    /// Our clip for a take, at our frame rate.
    pub fn clip(&self, take: &Take) -> Result<Clip> {
        let from = self.source.clip(take.from).ok_or_else(|| Error::new(format!("no clip {} in the animation library", take.from)))?;
        let start = from.start + take.cut.0;
        let end = if take.cut.1 > 0.0 { (from.start + take.cut.1).min(from.end) } else { from.end };
        let length = (end - start) / take.rate;
        if length < 1.5 / FPS {
            return Err(Error::new(format!("{}: nothing left of {}", take.name, take.from)));
        }
        let count = (length * FPS).round() as usize + usize::from(!take.looped);
        let at = |i: usize| {
            let t = i as f32 / FPS * take.rate;
            if take.reverse { end - t } else { start + t }
        };
        let spin = if take.face { self.facing(from, &(0..count).map(at).collect::<Vec<_>>(), take.mirror) } else { Quat::IDENTITY };
        let mut frames: Vec<Vec<Key>> = (0..count).map(|i| self.pose(&self.theirs(from, at(i), take.mirror, spin), take)).collect();
        if take.looped {
            // Their end should be their start again. Where it is not, the last third of a second gives way.
            let wrap = self.pose(&self.theirs(from, at(count), take.mirror, spin), take);
            let blend = ((0.35 * FPS) as usize).min(count / 2);
            let first = frames[0].clone();
            for i in 0..blend {
                let f = (i + 1) as f32 / (blend + 1) as f32;
                let f = f * f * (3.0 - 2.0 * f);
                let frame = &mut frames[count - blend + i];
                for b in 0..frame.len() {
                    // What the wrapped pose is off by, taken out bit by bit
                    let fix = first[b].rot * wrap[b].rot.inverse();
                    frame[b].rot = (Quat::IDENTITY.slerp(fix, f) * frame[b].rot).normalize();
                    frame[b].pos += (first[b].pos - wrap[b].pos) * f;
                }
            }
        }
        smooth_signs(&mut frames);
        Ok(Clip { name: take.name.into(), looped: take.looped, frames })
    }
}

/// Keeps each bone's quaternions on one side, so blending never goes the long way round.
pub fn smooth_signs(frames: &mut [Vec<Key>]) {
    for f in 1..frames.len() {
        let (before, after) = frames.split_at_mut(f);
        for (k, last) in after[0].iter_mut().zip(&before[f - 1]) {
            if k.rot.dot(last.rot) < 0.0 {
                k.rot = -k.rot;
            }
        }
    }
}

/// Frame by frame what the toes of a foot do while it is planted: (frame, metres per second).
/// Planted is heel and toes both down, as toes alone are also low in the middle of a step; a run
/// never has the heel down, there the toes alone say it.
pub fn planted(s: &Skeleton, clip: &Clip) -> Vec<(usize, Vec3)> {
    let find = |n: &str| s.bones.iter().position(|b| b.name == n);
    let (Some(fl), Some(fr), Some(tl), Some(tr)) = (find("foot_l"), find("foot_r"), find("toe_l"), find("toe_r")) else { return Vec::new() };
    let world: Vec<Vec<Vec3>> = clip.frames.iter().map(|f| s.world(f).iter().map(|m| Vec3::from(m.translation)).collect()).collect();
    let n = world.len();
    let low = |b: usize| world.iter().map(|w| w[b].y).fold(f32::INFINITY, f32::min);
    let steps = |flat: bool| {
        let mut out = Vec::new();
        for (foot, toe) in [(fl, tl), (fr, tr)] {
            let (heel_low, toe_low) = (low(foot), low(toe));
            for f in 0..if clip.looped { n } else { n - 1 } {
                let (a, b) = (&world[f], &world[(f + 1) % n]);
                if [a, b].iter().all(|w| (!flat || w[foot].y < heel_low + 0.012) && w[toe].y < toe_low + 0.012) {
                    out.push((f, (b[toe] - a[toe]) * FPS));
                }
            }
        }
        out
    };
    let flat = steps(true);
    if flat.len() >= 4 { flat } else { steps(false) }
}

/// The frame of a looped clip at which the left foot comes down for its longest stay.
pub fn lands(s: &Skeleton, clip: &Clip) -> usize {
    let find = |n: &str| s.bones.iter().position(|b| b.name == n);
    let (Some(foot), Some(toe)) = (find("foot_l"), find("toe_l")) else { return 0 };
    let at: Vec<(f32, f32)> = clip.frames.iter().map(|f| { let w = s.world(f); (w[foot].translation.y, w[toe].translation.y) }).collect();
    let n = at.len();
    let low = |pick: fn(&(f32, f32)) -> f32| at.iter().map(pick).fold(f32::INFINITY, f32::min);
    let (heel_low, toe_low) = (low(|a| a.0), low(|a| a.1));
    let down = |flat: bool| -> Vec<bool> { at.iter().map(|a| (!flat || a.0 < heel_low + 0.012) && a.1 < toe_low + 0.012).collect() };
    let mut on = down(true);
    if on.iter().filter(|d| **d).count() < 2 {
        on = down(false);
    }
    let mut best = (0, 0);
    for f in 0..n {
        if on[f] && !on[(f + n - 1) % n] {
            let stay = (0..n).take_while(|k| on[(f + k) % n]).count();
            if stay > best.1 {
                best = (f, stay);
            }
        }
    }
    best.0
}

/// Metres per second the ground must pass under a looped clip for its planted feet to stand still;
/// x to the body's right, z backwards. Zero for clips that stay on the spot.
pub fn ground_speed(s: &Skeleton, clip: &Clip) -> Vec3 {
    let steps = planted(s, clip);
    if !clip.looped || clip.frames.len() < 4 || steps.is_empty() {
        return Vec3::ZERO;
    }
    let sum: Vec3 = steps.iter().map(|p| p.1).sum();
    Vec3::new(sum.x, 0.0, sum.z) / steps.len() as f32
}

/// Quaternius' Universal Animation Library 1 and 2 (CC0), see assets/sources.txt.
pub fn library() -> &'static [Source; 2] {
    static LIBRARY: std::sync::OnceLock<[Source; 2]> = std::sync::OnceLock::new();
    LIBRARY.get_or_init(|| {
        let load = |path: &str| Source::load(&crate::tex::download(path)).unwrap_or_else(|e| panic!("{e}, run assets/fetch.sh"));
        [
            load("quaternius/ual1/Animation Library[Standard]/Godot/AnimationLibrary_Godot_Standard.glb"),
            load("quaternius/ual2/Universal Animation Library 2 [Standard]/Unreal-Godot/UAL2_Standard.glb"),
        ]
    })
}

/// The clip of a take from whichever library has it.
pub fn fitted(fits: &[Fit<'_>; 2], take: &Take) -> Clip {
    let fit = fits.iter().find(|f| f.source.clip(take.from).is_some()).unwrap_or_else(|| panic!("no clip {} in the animation library", take.from));
    fit.clip(take).unwrap_or_else(|e| panic!("{e}"))
}
