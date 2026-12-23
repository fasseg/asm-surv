//! Procedural clips for bodies on four or more legs. Poses are given by the paws, the limbs
//! follow by inverse kinematics.

use std::collections::BTreeMap;
use std::f32::consts::{PI, TAU};

use glam::{Quat, Vec3, vec3};

use crate::biped::euler;
use crate::mb::MeshData;
use crate::rig::{Bone, Clip, FPS, Key, Skeleton, two_bone};

pub struct Leg {
    /// Bone indices: upper, lower, foot, toe. Without toes the foot is the last one.
    pub bones: [usize; 4],
    /// The middle joint points forwards (-1) or backwards (1), 0 upwards.
    pub bend: f32,
    pub side: f32,
    pub front: bool,
}

pub struct Rig {
    pub skeleton: Skeleton,
    pub bind: Vec<Vec3>,
    pub legs: Vec<Leg>,
    /// Coarse skinned body, to put a pose on the ground.
    pub hull: MeshData,
}

#[derive(Clone, Copy, Debug, Default)]
pub struct Foot {
    /// Offset of the toe joint
    pub at: Vec3,
    /// Pitch of the metapodium in degrees, negative leans its upper end forwards.
    pub heel: f32,
    /// Pitch of the toes
    pub toe: f32,
}

#[derive(Clone)]
pub struct Pose {
    pub root: Vec3,
    pub root_rot: Quat,
    /// Local turns of named bones
    pub turns: Vec<(&'static str, Quat)>,
    pub feet: Vec<Foot>,
    /// Feet move with the body instead of staying on the ground.
    pub floating: f32,
}

pub struct Gait {
    pub period: f32,
    /// Metres per second at which the feet don't slide
    pub speed: f32,
    /// Share of the cycle on the ground
    pub duty: f32,
    pub lift: f32,
    /// How far the paws fold in the air, degrees
    pub fold: f32,
    /// Touchdown of each leg in the cycle
    pub phases: Vec<f32>,
}

impl Gait {
    fn foot(&self, leg: usize, front: bool, t: f32) -> Foot {
        let t = (t - self.phases[leg]).rem_euclid(1.0);
        let reach = self.speed * self.duty * self.period * 0.5;
        let push = if front { -38.0 } else { -48.0 };
        let land = 9.0;
        if t < self.duty {
            let u = t / self.duty;
            let e = u * u * (3.0 - 2.0 * u);
            return Foot { at: vec3(0.0, 0.0, reach * (2.0 * u - 1.0)), heel: land + (push - land) * e, toe: push * 0.25 * ((u - 0.8) / 0.2).max(0.0) };
        }
        let v = (t - self.duty) / (1.0 - self.duty);
        // Leaves and meets the ground at its speed.
        let m = (2.0 * reach * (1.0 - self.duty) / self.duty).min(reach * 2.2);
        let (v2, v3) = (v * v, v * v * v);
        let z = reach * (2.0 * v3 - 3.0 * v2 + 1.0) - reach * (3.0 * v2 - 2.0 * v3) + m * ((v3 - 2.0 * v2 + v) + (v3 - v2));
        let fold = -self.fold * if front { 1.0 } else { 0.8 };
        let bump = |peak: f32, a: f32, top: f32, b: f32| {
            if v < peak {
                let e = v / peak;
                a + (top - a) * e * e * (3.0 - 2.0 * e)
            } else {
                let e = (v - peak) / (1.0 - peak);
                top + (b - top) * e * e * (3.0 - 2.0 * e)
            }
        };
        Foot {
            at: vec3(0.0, self.lift * (PI * v.powf(0.8)).sin().max(0.0), z),
            heel: bump(0.35, push, fold, land),
            toe: bump(0.35, push * 0.25, fold * 0.95, 0.0),
        }
    }
}

impl Rig {
    pub fn new(name: &str) -> Self {
        Self {
            skeleton: Skeleton { name: name.into(), bones: Vec::new(), clips: Vec::new() },
            bind: Vec::new(),
            legs: Vec::new(),
            hull: MeshData::default(),
        }
    }

    pub fn bone(&mut self, name: &str, parent: &str, at: Vec3) -> usize {
        let parent = self.skeleton.bones.iter().position(|b| b.name == parent);
        let pos = parent.map_or(at, |p| at - self.bind[p]);
        self.skeleton.bones.push(Bone { name: name.into(), parent, pos, rot: Quat::IDENTITY });
        self.bind.push(at);
        self.bind.len() - 1
    }

    /// Both legs of a pair. `joints` of the right one: hip, knee, ankle and toe joint.
    pub fn legs(&mut self, name: &str, parent: &str, joints: &[[f32; 3]], bend: f32) {
        for (s, side) in [("l", -1.0f32), ("r", 1.0)] {
            let at = |i: usize| Vec3::from(joints[i]) * vec3(side, 1.0, 1.0);
            let upper = self.bone(&format!("{name}_upper_{s}"), parent, at(0));
            let lower = self.bone(&format!("{name}_lower_{s}"), &format!("{name}_upper_{s}"), at(1));
            let foot = self.bone(&format!("{name}_foot_{s}"), &format!("{name}_lower_{s}"), at(2));
            let toe = if joints.len() > 3 { self.bone(&format!("{name}_toe_{s}"), &format!("{name}_foot_{s}"), at(3)) } else { foot };
            self.legs.push(Leg { bones: [upper, lower, foot, toe], bend, side, front: name == "front" });
        }
    }

    pub fn rest(&self) -> Pose {
        Pose { root: Vec3::ZERO, root_rot: Quat::IDENTITY, turns: Vec::new(), feet: vec![Foot::default(); self.legs.len()], floating: 0.0 }
    }

    /// Offset with which a foot leaves the ground with the body of a pose, `tuck` from where the body carries it.
    pub fn lifted(&self, p: &Pose, leg: usize, tuck: Vec3) -> Vec3 {
        let toe = self.bind[self.legs[leg].bones[3]];
        p.root + p.root_rot * (toe + tuck - self.bind[0]) + self.bind[0] - toe
    }

    pub fn solve(&self, p: &Pose) -> Vec<Key> {
        let bones = &self.skeleton.bones;
        let n = bones.len();
        let mut rot = vec![Quat::IDENTITY; n];
        let mut pos = vec![Vec3::ZERO; n];
        let leg_of: BTreeMap<usize, usize> = self.legs.iter().enumerate().map(|(i, l)| (l.bones[0], i)).collect();
        let mut solved = vec![false; n];
        for i in 0..n {
            if solved[i] {
                continue;
            }
            let turn: Quat = p.turns.iter().filter(|t| t.0 == bones[i].name).map(|t| t.1).product();
            match bones[i].parent {
                None => (pos[i], rot[i]) = (self.bind[i] + p.root, p.root_rot * turn),
                Some(q) => {
                    pos[i] = pos[q] + rot[q] * bones[i].pos;
                    rot[i] = rot[q] * turn;
                }
            }
            let Some(&l) = leg_of.get(&i) else { continue };
            let (leg, f) = (&self.legs[l], p.feet[l]);
            let [a, b, c, d] = leg.bones;
            let bind = [a, b, c].map(|b| self.bind[b]);
            let toe = self.bind[d] + f.at;
            let carried = pos[0] + rot[0] * (toe - self.bind[0]);
            let base = Quat::IDENTITY.slerp(rot[0], p.floating);
            let heel = base * euler(f.heel, 0.0, 0.0);
            let goal = toe.lerp(carried, p.floating) - heel * (self.bind[d] - self.bind[c]);
            if leg.front && leg.bend != 0.0 {
                // The shoulder blade glides over the ribs.
                pos[i] += rot[0] * vec3(0.0, f.at.y * 0.12, f.at.z * 0.22);
            }
            let pole = if leg.bend == 0.0 { vec3(leg.side, 1.0, 0.0) } else { Vec3::Z * leg.bend };
            let limb = two_bone(bind, pole, pos[i], goal, base * pole);
            rot[a] = limb.upper;
            (pos[b], rot[b]) = (limb.joint, limb.lower);
            (pos[c], rot[c]) = (limb.end, heel);
            (solved[b], solved[c]) = (true, true);
            if d != c {
                pos[d] = pos[c] + rot[c] * bones[d].pos;
                rot[d] = base * euler(f.toe, 0.0, 0.0);
                solved[d] = true;
            }
        }
        (0..n)
            .map(|i| match bones[i].parent {
                None => Key { pos: pos[i], rot: rot[i].normalize() },
                Some(q) => Key { pos: rot[q].inverse() * (pos[i] - pos[q]), rot: (rot[q].inverse() * rot[i]).normalize() },
            })
            .collect()
    }

    /// Height of the lowest part of the body, ignoring a small share that sinks in.
    pub fn lowest(&self, keys: &[Key]) -> f32 {
        let mut m = self.hull.clone();
        self.skeleton.deform(&mut m, None, keys);
        let mut y: Vec<f32> = m.pos.iter().map(|p| p.y).collect();
        y.sort_by(f32::total_cmp);
        y[y.len() / 40]
    }

    /// Lowers or lifts a pose until the body lies on the ground.
    pub fn settle(&self, mut p: Pose) -> Pose {
        for _ in 0..2 {
            p.root.y -= self.lowest(&self.solve(&p));
        }
        p
    }

    fn mix(a: &Pose, b: &Pose, f: f32) -> Pose {
        let turns = |p: &Pose, name: &str| p.turns.iter().filter(|t| t.0 == name).map(|t| t.1).product::<Quat>();
        let mut names: Vec<&'static str> = a.turns.iter().chain(&b.turns).map(|t| t.0).collect();
        names.sort_unstable();
        names.dedup();
        let num = |a: f32, b: f32| a + (b - a) * f;
        Pose {
            root: a.root.lerp(b.root, f),
            root_rot: a.root_rot.slerp(b.root_rot, f),
            turns: names.into_iter().map(|n| (n, turns(a, n).slerp(turns(b, n), f))).collect(),
            feet: a
                .feet
                .iter()
                .zip(&b.feet)
                .map(|(a, b)| Foot { at: a.at.lerp(b.at, f), heel: num(a.heel, b.heel), toe: num(a.toe, b.toe) })
                .collect(),
            floating: num(a.floating, b.floating),
        }
    }

    pub fn looped(&self, name: &str, seconds: f32, f: impl Fn(f32) -> Pose) -> Clip {
        let n = (seconds * FPS).round() as usize;
        Clip { name: name.into(), looped: true, frames: (0..n).map(|i| self.solve(&f(i as f32 / n as f32))).collect() }
    }

    pub fn keyed(&self, name: &str, keys: &[(f32, Pose)]) -> Clip {
        let end = keys[keys.len() - 1].0;
        let n = (end * FPS).round() as usize;
        let frames = (0..=n)
            .map(|k| {
                let time = end * k as f32 / n as f32;
                let i = keys.iter().rposition(|k| k.0 <= time + 1e-5).unwrap_or(0).min(keys.len() - 2);
                let f = ((time - keys[i].0) / (keys[i + 1].0 - keys[i].0)).clamp(0.0, 1.0);
                self.solve(&Self::mix(&keys[i].1, &keys[i + 1].1, f * f * (3.0 - 2.0 * f)))
            })
            .collect();
        Clip { name: name.into(), looped: false, frames }
    }

    pub fn stride(&self, name: &str, g: &Gait, body: impl Fn(f32, &mut Pose)) -> Clip {
        self.looped(name, g.period, |t| {
            let mut p = self.rest();
            for (i, l) in self.legs.iter().enumerate() {
                p.feet[i] = g.foot(i, l.front, t);
            }
            body(t, &mut p);
            p
        })
    }
}

/// How a four-legged animal moves.
pub struct Moves {
    pub walk: Gait,
    pub run: Gait,
    /// How much the spine works in a gallop
    pub flex: f32,
    pub bounce: f32,
    pub attack: Attack,
    /// Half the width of the belly, the height of the spine when it lies.
    pub lie: f32,
}

pub enum Attack {
    Bite,
    /// Lowers the head and tosses it.
    Gore,
    /// Rears up and strikes with a paw.
    Maul,
}

/// Legs in the order front left, front right, back left, back right.
pub fn walking() -> Vec<f32> {
    vec![0.25, 0.75, 0.0, 0.5]
}
pub fn trotting() -> Vec<f32> {
    vec![0.03, 0.53, 0.5, 0.0]
}
pub fn galloping() -> Vec<f32> {
    vec![0.52, 0.4, 0.0, 0.1]
}

/// A short bump around `at` in a cycle.
fn blip(t: f32, at: f32, width: f32) -> f32 {
    let d = ((t - at + 0.5).rem_euclid(1.0) - 0.5) / width;
    if d.abs() < 1.0 { (d * PI * 0.5).cos().powi(2) } else { 0.0 }
}

pub fn quadruped(b: &mut Rig, m: &Moves) {
    let has_tip = b.skeleton.bones.iter().any(|b| b.name == "tail_tip");
    // Seven seconds: breathes, shifts its weight, looks around and flicks its ears.
    let idle = b.looped("idle", 7.0, |t| {
        let breath = (t * TAU * 3.0).sin();
        let shift = (t * TAU).sin();
        let look = 24.0 * (blip(t, 0.25, 0.17) - blip(t, 0.62, 0.15));
        let sniff = blip(t, 0.88, 0.1);
        let mut p = b.rest();
        p.root = vec3(0.008 * shift, -0.006 + 0.003 * breath, 0.004 * shift);
        p.root_rot = euler(0.0, 0.0, 0.8 * shift);
        p.turns = vec![
            ("chest", euler(0.9 * breath, 0.0, 0.0)),
            ("neck", euler(-2.0 + 1.2 * breath - 14.0 * sniff, look * 0.5, 0.0)),
            ("head", euler(-1.0 - 6.0 * sniff + 1.5 * (t * TAU * 21.0).sin() * sniff, look * 0.7, look * 0.12)),
            ("jaw", euler(-2.0 - 1.5 * breath, 0.0, 0.0)),
            ("tail", euler(0.0, 8.0 * (t * TAU * 2.0).sin() + 10.0 * blip(t, 0.45, 0.06), 0.0)),
            ("ear_l", euler(0.0, 26.0 * blip(t, 0.13, 0.025) + 18.0 * blip(t, 0.55, 0.05), 8.0 * blip(t, 0.13, 0.025))),
            ("ear_r", euler(0.0, -24.0 * blip(t, 0.36, 0.03) - 14.0 * blip(t, 0.8, 0.05), -8.0 * blip(t, 0.36, 0.03))),
        ];
        if has_tip {
            p.turns.push(("tail_tip", euler(0.0, 10.0 * (t * TAU * 2.0 - 0.9).sin(), 0.0)));
        }
        p
    });
    let walk = b.stride("walk", &m.walk, |t, p| {
        let (s, c2) = ((t * TAU).sin(), (t * TAU * 2.0 - 0.6).cos());
        p.root = vec3(0.008 * s, -m.bounce * 0.35 + m.bounce * 0.3 * c2, 0.0);
        p.root_rot = euler(0.6 * c2, 0.0, 1.4 * s);
        p.turns = vec![
            ("hips", euler(0.0, 3.0 * s, 2.4 * s)),
            ("spine", euler(0.0, -1.5 * s, -1.2 * s)),
            ("chest", euler(0.0, -2.5 * s, -1.6 * s)),
            ("neck", euler(-7.0 + 2.8 * (t * TAU * 2.0 - 1.4).cos(), 2.0 * s, 0.0)),
            ("head", euler(5.0 - 2.2 * (t * TAU * 2.0 - 1.7).cos(), 1.5 * s, 0.0)),
            ("tail", euler(4.0 + 2.0 * c2, 7.0 * (t * TAU - 0.5).sin(), 0.0)),
        ];
        if has_tip {
            p.turns.push(("tail_tip", euler(2.0, 9.0 * (t * TAU - 1.3).sin(), 0.0)));
        }
    });
    let run = b.stride("run", &m.run, |t, p| {
        // Gathered after the front legs' push, stretched after the hind legs'.
        let gather = ((t - 0.87) * TAU).cos();
        let pitch = ((t - 0.17) * TAU).cos();
        p.root = vec3(0.0, -m.bounce + m.bounce * (((t - 0.85) * TAU).cos() + 0.35 * ((t - 0.35) * 2.0 * TAU).cos()), 0.0);
        p.root_rot = euler(4.0 * pitch, 0.0, 1.5 * (t * TAU).sin());
        let f = m.flex;
        p.turns = vec![
            ("hips", euler(f * 1.1 * gather, 0.0, 0.0)),
            ("spine", euler(-f * 0.5 * gather, 0.0, 0.0)),
            ("chest", euler(-f * 0.7 * gather, 0.0, 0.0)),
            ("neck", euler(-13.0 + f * 0.8 * gather - 3.0 * pitch, 0.0, 0.0)),
            ("head", euler(10.0 + f * 0.3 * gather - 2.0 * pitch, 0.0, 0.0)),
            ("jaw", euler(-7.0 - 3.0 * gather, 0.0, 0.0)),
            ("tail", euler(20.0 - 9.0 * ((t - 0.1) * TAU).cos(), 3.0 * (t * TAU).sin(), 0.0)),
            ("ear_l", euler(-24.0, 0.0, 0.0)),
            ("ear_r", euler(-24.0, 0.0, 0.0)),
        ];
        if has_tip {
            p.turns.push(("tail_tip", euler(12.0 - 14.0 * ((t - 0.25) * TAU).cos(), 0.0, 0.0)));
        }
    });
    let rest = b.rest();
    let shifted = |z: f32, y: f32, pitch: f32, turns: Vec<(&'static str, Quat)>| {
        let mut p = b.rest();
        p.root = vec3(0.0, y, z);
        p.root_rot = euler(pitch, 0.0, 0.0);
        p.turns = turns;
        p
    };
    let back = [("ear_l", euler(-30.0, 0.0, 0.0)), ("ear_r", euler(-30.0, 0.0, 0.0))];
    let with_ears = |mut v: Vec<(&'static str, Quat)>| {
        v.extend(back);
        v
    };
    // The game lands the blow after 0.3 seconds.
    let attack = match m.attack {
        Attack::Bite => {
            // It jumps at what it bites: whoever is bitten sees the open jaws come up at him, not the back of a wolf at his feet.
            let leap = |z: f32, y: f32, pitch: f32, paws: Vec3, off: f32, turns: Vec<(&'static str, Quat)>| {
                let mut p = shifted(z, y, pitch, with_ears(turns));
                (p.feet[0], p.feet[1]) = (Foot { at: paws, heel: 40.0, toe: 30.0 }, Foot { at: paws + vec3(0.0, -0.06, 0.05), heel: 34.0, toe: 26.0 });
                (p.feet[2], p.feet[3]) = (Foot { at: vec3(0.0, off, 0.0), heel: -30.0, toe: 0.0 }, Foot { at: vec3(0.0, off * 0.6, 0.04), heel: -36.0, toe: 0.0 });
                p
            };
            let up = leap(-0.2, 0.3, 40.0, vec3(0.0, 0.62, -0.2), 0.1, vec![("neck", euler(-12.0, 0.0, 0.0)), ("head", euler(-8.0, 0.0, 0.0)), ("jaw", euler(-44.0, 0.0, 0.0)), ("tail", euler(30.0, 0.0, 0.0))]);
            let shut = leap(-0.26, 0.33, 43.0, vec3(0.0, 0.66, -0.24), 0.14, vec![("neck", euler(-12.0, 6.0, 0.0)), ("head", euler(-8.0, 8.0, 18.0)), ("jaw", euler(-3.0, 0.0, 0.0)), ("tail", euler(22.0, 0.0, 0.0))]);
            let tear = leap(-0.2, 0.2, 30.0, vec3(0.0, 0.42, -0.2), 0.03, vec![("neck", euler(-12.0, -12.0, 0.0)), ("head", euler(-6.0, -14.0, -20.0)), ("jaw", euler(-3.0, 0.0, 0.0)), ("tail", euler(14.0, 10.0, 0.0))]);
            let mut down = shifted(-0.08, -0.05, -3.0, with_ears(vec![("neck", euler(-8.0, 8.0, 0.0)), ("head", euler(6.0, 6.0, 8.0)), ("jaw", euler(-12.0, 0.0, 0.0)), ("tail", euler(6.0, -6.0, 0.0))]));
            (down.feet[0].at, down.feet[1].at) = (vec3(0.0, 0.0, -0.14), vec3(0.0, 0.0, -0.08));
            b.keyed("attack", &[
                (0.0, rest.clone()),
                (0.13, shifted(0.12, -0.13, 7.0, with_ears(vec![("neck", euler(14.0, 0.0, 0.0)), ("head", euler(-6.0, 0.0, 0.0)), ("jaw", euler(-14.0, 0.0, 0.0)), ("tail", euler(-8.0, 0.0, 0.0))]))),
                (0.25, up), (0.31, shut), (0.46, tear), (0.62, down), (0.9, rest.clone()),
            ])
        }
        Attack::Gore => {
            // The tusks come from below: with the hook it throws its front off the ground and its head up at whoever it gores.
            let toss = |z: f32, y: f32, pitch: f32, turns: Vec<(&'static str, Quat)>| {
                let mut p = shifted(z, y, pitch, with_ears(turns));
                for i in 0..2 {
                    p.feet[i] = Foot { at: b.lifted(&p, i, vec3(0.0, 0.05, 0.04 + 0.04 * i as f32)), heel: 34.0, toe: 24.0 };
                }
                (p.feet[2], p.feet[3]) = (Foot { at: vec3(0.0, 0.0, -0.12), heel: -24.0, toe: 0.0 }, Foot { at: vec3(0.0, 0.0, -0.08), heel: -30.0, toe: 0.0 });
                p
            };
            let hook = toss(-0.1, 0.14, 26.0, vec![("neck", euler(14.0, 10.0, 0.0)), ("head", euler(12.0, 10.0, 16.0)), ("chest", euler(4.0, 6.0, 0.0)), ("jaw", euler(-22.0, 0.0, 0.0))]);
            let top = toss(-0.14, 0.19, 34.0, vec![("neck", euler(26.0, -6.0, 0.0)), ("head", euler(24.0, -8.0, -14.0)), ("chest", euler(6.0, -4.0, 0.0)), ("jaw", euler(-10.0, 0.0, 0.0))]);
            let mut down = shifted(-0.1, -0.05, -4.0, with_ears(vec![("neck", euler(-12.0, 0.0, 0.0)), ("head", euler(-6.0, 0.0, 0.0))]));
            (down.feet[0].at, down.feet[1].at) = (vec3(0.0, 0.0, -0.16), vec3(0.0, 0.0, -0.1));
            (down.feet[2].at, down.feet[3].at) = (vec3(0.0, 0.0, -0.1), vec3(0.0, 0.0, -0.06));
            b.keyed("attack", &[
                (0.0, rest.clone()),
                (0.14, shifted(0.14, -0.07, -5.0, with_ears(vec![("neck", euler(-30.0, 0.0, 0.0)), ("head", euler(-22.0, 0.0, 0.0))]))),
                (0.26, hook), (0.34, top), (0.54, down), (1.0, rest.clone()),
            ])
        }
        Attack::Maul => {
            let paws = |reach: f32, height: f32, side: f32, pitch: f32| {
                let mut p = shifted(0.12, 0.02, pitch, vec![("neck", euler(-12.0, side * -6.0, 0.0)), ("head", euler(-pitch * 0.4, 0.0, 0.0)), ("jaw", euler(-28.0, 0.0, 0.0)), ("chest", euler(6.0, side * 14.0, side * 6.0)), ("ear_l", euler(-30.0, 0.0, 0.0)), ("ear_r", euler(-30.0, 0.0, 0.0))]);
                for (i, l) in b.legs.iter().enumerate().take(2) {
                    let mine = if l.side == side { 1.0 } else { 0.55 };
                    p.feet[i] = Foot { at: vec3(-l.side * 0.08 * mine, height * mine, -reach * mine), heel: 30.0 * mine, toe: 34.0 * mine };
                }
                p
            };
            b.keyed("attack", &[
                (0.0, rest.clone()), (0.08, shifted(0.1, -0.07, -3.0, vec![("neck", euler(-8.0, 0.0, 0.0))])), (0.21, paws(0.15, 1.1, 1.0, 36.0)), (0.32, paws(0.8, 0.62, 1.0, 26.0)),
                (0.54, paws(0.45, 0.35, -1.0, 14.0)), (1.2, rest.clone()),
            ])
        }
    };
    // Between two blows: low in front, the weight rocking, eyes on what it is after. Wolves snarl and feint, what gores
    // lowers its head and paws the ground, a bear sways and swings its head.
    let threat = b.looped("threat", 1.6, |t| {
        let a = t * TAU;
        let (s, c, quick) = (a.sin(), a.cos(), (2.0 * a).sin());
        let mut p = b.rest();
        match m.attack {
            Attack::Bite => {
                // Feints: twice a round it starts forwards and snaps
                let feint = blip(t, 0.3, 0.12) + blip(t, 0.8, 0.12);
                p.root = vec3(0.05 * s, -0.07 + 0.015 * quick, 0.04 + 0.03 * c - 0.09 * feint);
                p.root_rot = euler(-5.0 + 1.5 * c, 5.0 * s, 2.5 * s);
                p.turns = with_ears(vec![
                    ("chest", euler(1.5 * quick, 5.0 * s, 0.0)),
                    ("neck", euler(-12.0 + 3.0 * c + 6.0 * feint, -9.0 * s, 0.0)),
                    ("head", euler(14.0 + 5.0 * feint, -9.0 * s, 9.0 * s)),
                    ("jaw", euler(-20.0 - 8.0 * (3.0 * a).sin().max(0.0) + 18.0 * (blip(t, 0.36, 0.05) + blip(t, 0.86, 0.05)), 0.0, 0.0)),
                    ("tail", euler(16.0, 7.0 * quick, 0.0)),
                ]);
                // A front paw comes down again a little further on
                p.feet[0].at = vec3(0.0, 0.08, -0.07) * blip(t, 0.3, 0.1);
                p.feet[1].at = vec3(0.0, 0.08, -0.07) * blip(t, 0.8, 0.1);
            }
            Attack::Gore => {
                // The head is up where the tusks show; now and then it dips and hooks upwards
                let (scrape, dip, toss) = (blip(t, 0.3, 0.16), blip(t, 0.66, 0.1), blip(t, 0.8, 0.1));
                p.root = vec3(0.04 * s, -0.035 + 0.012 * quick, 0.03 + 0.03 * c);
                p.root_rot = euler(-2.0 + c - 3.0 * dip + 4.0 * toss, 3.0 * s, 2.5 * s);
                p.turns = with_ears(vec![
                    ("chest", euler(1.2 * quick, 4.0 * s, 0.0)),
                    ("neck", euler(-2.0 + 3.0 * c - 16.0 * dip + 12.0 * toss, -10.0 * s, 0.0)),
                    ("head", euler(12.0 - 12.0 * dip + 12.0 * toss, -10.0 * s, 9.0 * s)),
                    ("jaw", euler(-8.0 - 5.0 * quick.max(0.0) - 12.0 * toss, 0.0, 0.0)),
                    ("tail", euler(14.0, 14.0 * quick, 0.0)),
                ]);
                // It paws the ground
                p.feet[0] = Foot { at: vec3(0.0, 0.11 * (scrape * PI).sin(), -0.08 + 0.24 * scrape), heel: 0.0, toe: -18.0 * scrape };
            }
            Attack::Maul => {
                let huff = blip(t, 0.25, 0.14) + blip(t, 0.75, 0.14);
                p.root = vec3(0.09 * s, -0.04 + 0.02 * quick, 0.03 * c);
                p.root_rot = euler(-2.0 + 2.0 * huff, 4.0 * s, 5.0 * s);
                p.turns = vec![
                    ("chest", euler(2.0 * quick, 5.0 * s, 0.0)),
                    ("neck", euler(-12.0 + 3.0 * quick + 8.0 * huff, -17.0 * s, 0.0)),
                    ("head", euler(8.0 + 6.0 * huff, -14.0 * (a - 0.5).sin(), 10.0 * s)),
                    ("jaw", euler(-14.0 - 20.0 * huff, 0.0, 0.0)),
                    ("ear_l", euler(-20.0, 0.0, 0.0)), ("ear_r", euler(-20.0, 0.0, 0.0)),
                ];
                // The paw on the side it leans away from comes off the ground and claws at the air
                p.feet[0] = Foot { at: vec3(0.0, 0.16, -0.12) * blip(t, 0.25, 0.14), heel: 0.0, toe: -25.0 * blip(t, 0.25, 0.14) };
                p.feet[1] = Foot { at: vec3(0.0, 0.16, -0.12) * blip(t, 0.75, 0.14), heel: 0.0, toe: -25.0 * blip(t, 0.75, 0.14) };
            }
        }
        p
    });
    let mut flinch = shifted(0.07, -0.06, 3.0, with_ears(vec![("spine", euler(0.0, 9.0, 5.0)), ("neck", euler(12.0, -16.0, 0.0)), ("head", euler(8.0, -12.0, 10.0)), ("jaw", euler(-18.0, 0.0, 0.0)), ("tail", euler(-14.0, 0.0, 0.0))]));
    flinch.root_rot = euler(3.0, 5.0, 4.0);
    let mut sway = shifted(0.04, -0.03, -1.0, with_ears(vec![("spine", euler(0.0, -4.0, -2.0)), ("neck", euler(-6.0, 6.0, 0.0)), ("head", euler(-4.0, 5.0, -4.0))]));
    sway.root_rot = euler(-1.0, -2.0, -2.0);
    let hit = b.keyed("hit", &[(0.0, rest.clone()), (0.08, flinch), (0.24, sway), (0.45, rest.clone())]);

    // The front gives way first, then it rolls onto its left side and goes limp.
    let height = b.bind[0].y;
    let mut kneel = shifted(-0.08, -height * 0.34, -13.0, vec![("neck", euler(-16.0, 8.0, 0.0)), ("head", euler(-12.0, 0.0, 6.0)), ("jaw", euler(-10.0, 0.0, 0.0))]);
    kneel.root_rot = euler(-13.0, 4.0, 14.0);
    for f in &mut kneel.feet[..2] {
        *f = Foot { at: vec3(0.0, 0.01, 0.1), heel: -78.0, toe: -30.0 };
    }
    let side = |roll: f32, limp: f32, lift: f32| {
        let mut p = b.rest();
        p.root = vec3(-0.14, -height + m.lie, 0.02);
        p.root_rot = euler(0.0, 6.0, roll);
        p.floating = 1.0;
        for (i, l) in b.legs.iter().enumerate() {
            let forward = if l.front { -1.0 } else { 1.0 };
            // The upper legs sink down to the lower ones.
            let up = if l.side > 0.0 { -m.lie * 0.75 * limp } else { m.lie * 0.1 };
            p.feet[i] = Foot { at: vec3(up, height * (0.1 + 0.05 * l.side), forward * height * (0.16 + 0.07 * l.side)), heel: -24.0, toe: -34.0 };
        }
        p.turns = vec![
            ("neck", euler(-12.0 + 8.0 * limp, 0.0, 10.0 * limp)), ("head", euler(6.0, 0.0, 8.0 * limp)), ("jaw", euler(-15.0 * limp, 0.0, 0.0)),
            ("tail", euler(8.0, 10.0, 0.0)), ("chest", euler(0.0, 0.0, 4.0 * limp)),
        ];
        let mut p = b.settle(p);
        p.root.y += lift;
        p
    };
    let flat = side(86.0, 1.0, -0.012);
    let die = b.keyed("die", &[
        (0.0, rest), (0.3, kneel), (0.62, side(76.0, 0.2, 0.0)), (0.74, side(89.0, 0.7, 0.02)), (0.9, side(86.0, 0.95, -0.006)), (1.25, flat.clone()), (1.4, flat),
    ]);
    b.skeleton.clips = vec![idle, walk, run, attack, hit, die, threat];
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn feet_keep_up_with_the_ground() {
        let g = Gait { period: 0.8, speed: 1.5, duty: 0.6, lift: 0.1, fold: 60.0, phases: walking() };
        for leg in 0..4 {
            for k in 0..100 {
                let (t, dt) = (k as f32 / 100.0, 1e-3);
                let (a, b) = (g.foot(leg, true, t), g.foot(leg, true, t + dt));
                assert!((b.at - a.at).length() < 0.02, "leg {leg} jumps at {t}");
                assert!((b.heel - a.heel).abs() < 3.0, "leg {leg} snaps at {t}");
                if a.at.y == 0.0 && b.at.y == 0.0 {
                    let speed = (b.at.z - a.at.z) / (dt * g.period);
                    assert!((speed - g.speed).abs() < 0.05, "leg {leg} slides at {t}: {speed}");
                }
            }
        }
    }
}
