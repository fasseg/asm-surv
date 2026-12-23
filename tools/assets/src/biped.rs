//! Procedural clips for two-legged characters: poses are described by hands, feet and spine, the
//! limbs follow by inverse kinematics.

use std::f32::consts::{PI, TAU};

use glam::{Quat, Vec3, vec3};

use crate::human::{FACE, FINGERS, Hand, Human};
use crate::models::arms::curled;
use crate::rig::{Clip, FPS, Key, Skeleton, swing, two_bone};

#[derive(Clone, Copy, Debug)]
pub struct HandPose {
    /// Grip centre in the chest's turned frame, relative to the chest joint.
    pub at: Vec3,
    /// Directions of the held thing in the chest's frame.
    pub aim: Quat,
    /// Where the elbow points, in the chest's frame.
    pub elbow: Vec3,
    /// 0 open, 1 fist.
    pub curl: f32,
}

#[derive(Clone, Copy, Debug)]
pub struct FootPose {
    /// Ankle offset from the bind pose.
    pub at: Vec3,
    pub rot: Quat,
    /// Upward bend in degrees.
    pub toe: f32,
}

/// Everything in degrees or metres; index 0 is left.
#[derive(Clone, Copy, Debug)]
pub struct Pose {
    pub hips: Vec3,
    pub hips_rot: Quat,
    pub spine: Quat,
    pub chest: Quat,
    pub neck: Quat,
    pub head: Quat,
    pub hands: [HandPose; 2],
    pub feet: [FootPose; 2],
    /// Knees outwards
    pub knees: f32,
    /// More of it per leg
    pub knee: [f32; 2],
    /// Added to the curl of each hand's index finger: negative points with it out of a fist.
    pub index: [f32; 2],
    /// Shoulders pulled up, degrees
    pub shrug: f32,
}

/// Rotation from pitch (positive looks up), yaw (positive turns left) and roll in degrees.
pub fn euler(pitch: f32, yaw: f32, roll: f32) -> Quat {
    Quat::from_euler(glam::EulerRot::YXZ, yaw.to_radians(), pitch.to_radians(), roll.to_radians())
}

impl Pose {
    fn mix(&self, o: &Self, f: f32) -> Self {
        let q = |a: Quat, b: Quat| a.slerp(b, f);
        let hand = |i: usize| {
            let (a, b) = (&self.hands[i], &o.hands[i]);
            HandPose {
                at: a.at.lerp(b.at, f),
                aim: q(a.aim, b.aim),
                elbow: a.elbow.lerp(b.elbow, f),
                curl: a.curl + (b.curl - a.curl) * f,
            }
        };
        let foot = |i: usize| {
            let (a, b) = (&self.feet[i], &o.feet[i]);
            FootPose { at: a.at.lerp(b.at, f), rot: q(a.rot, b.rot), toe: a.toe + (b.toe - a.toe) * f }
        };
        Self {
            hips: self.hips.lerp(o.hips, f),
            hips_rot: q(self.hips_rot, o.hips_rot),
            spine: q(self.spine, o.spine),
            chest: q(self.chest, o.chest),
            neck: q(self.neck, o.neck),
            head: q(self.head, o.head),
            hands: [hand(0), hand(1)],
            feet: [foot(0), foot(1)],
            knees: self.knees + (o.knees - self.knees) * f,
            knee: [0, 1].map(|i| self.knee[i] + (o.knee[i] - self.knee[i]) * f),
            index: [0, 1].map(|i| self.index[i] + (o.index[i] - self.index[i]) * f),
            shrug: self.shrug + (o.shrug - self.shrug) * f,
        }
    }
}

/// How a character moves.
#[derive(Clone, Copy)]
pub struct Style {
    /// Leans forwards by this many degrees.
    pub hunch: f32,
    pub crouch: f32,
    pub stance: f32,
    pub claws: bool,
    /// Carries a long gun across the body.
    pub armed: bool,
    /// Longer cycles for heavier bodies.
    pub slow: f32,
    /// Metres per second the feet are made for
    pub walk: f32,
    pub run: f32,
}

pub struct Animator<'a> {
    h: &'a Human,
    s: &'a Skeleton,
    bind: Vec<Vec3>,
    hands: [Hand; 2],
    style: Style,
    leg: f32,
    arm: f32,
    /// How the body stands when it does nothing, if a clip from elsewhere says so.
    base: Option<Pose>,
    /// The twist of each forearm in the pose solved last, so that the next one does not flip over.
    twist: std::cell::Cell<[f32; 2]>,
}

impl<'a> Animator<'a> {
    pub fn new(h: &'a Human, style: Style) -> Self {
        let s = &h.skeleton;
        let bind: Vec<Vec3> = s.world(&s.bind()).iter().map(|m| m.translation.into()).collect();
        let at = |n: &str| bind[s.find(n)];
        let leg = at("upper_leg_r").distance(at("lower_leg_r")) + at("lower_leg_r").distance(at("foot_r"));
        let arm = at("upper_arm_r").distance(at("lower_arm_r")) + at("lower_arm_r").distance(at("hand_r"));
        Self { h, s, hands: [h.hand(false), h.hand(true)], bind, style, leg, arm, base: None, twist: std::cell::Cell::new([0.0; 2]) }
    }

    /// Turns a pose into local keys.
    pub fn solve(&self, p: &Pose) -> Vec<Key> {
        let s = self.s;
        let n = s.bones.len();
        let mut rot = vec![Quat::IDENTITY; n];
        let mut pos = vec![Vec3::ZERO; n];
        let find = |name: &str| s.find(name);
        let hips = find("hips");
        rot[hips] = p.hips_rot;
        pos[hips] = self.bind[hips] + p.hips;
        // Follows its parent rigidly, then turns by `q` in the parent's frame.
        let follow = |rot: &mut Vec<Quat>, pos: &mut Vec<Vec3>, i: usize, q: Quat| {
            let parent = s.bones[i].parent.expect("not the root");
            pos[i] = pos[parent] + rot[parent] * (self.bind[i] - self.bind[parent]);
            rot[i] = rot[parent] * q;
        };
        // The bone between spine and chest takes part in the bends of both.
        let share = |q: Quat, f: f32| Quat::IDENTITY.slerp(q, f);
        let middle = share(p.spine, 0.45) * share(p.chest, 0.35);
        for (name, q) in [("spine", share(p.spine, 0.55)), ("spine_b", middle), ("chest", share(p.chest, 0.65)), ("neck", p.neck), ("head", p.head)] {
            follow(&mut rot, &mut pos, find(name), q);
        }
        for name in &FACE[1..] {
            follow(&mut rot, &mut pos, find(name), Quat::IDENTITY);
        }
        let chest = find("chest");
        for (i, side) in ["l", "r"].iter().enumerate() {
            let bone = |b: &str| find(&format!("{b}_{side}"));
            let (hand, pose) = (&self.hands[i], &p.hands[i]);
            let ids = [bone("upper_arm"), bone("lower_arm"), bone("hand")];
            let hand_rot = rot[chest] * pose.aim * hand.grip.inverse();
            let grip = pos[chest] + rot[chest] * pose.at;
            let wrist = grip - hand_rot * (hand.centre - hand.wrist);
            // The collar bone gives in to far reaches.
            let shoulder = bone("shoulder");
            follow(&mut rot, &mut pos, shoulder, Quat::IDENTITY);
            let rest = rot[chest] * (self.bind[ids[2]] - self.bind[shoulder]);
            let give = swing(rest, wrist - pos[shoulder]);
            let raise = Quat::from_rotation_z(p.shrug.to_radians() * if i == 0 { -1.0 } else { 1.0 });
            rot[shoulder] = Quat::IDENTITY.slerp(give, 0.16) * rot[shoulder] * raise;
            follow(&mut rot, &mut pos, ids[0], Quat::IDENTITY);
            let elbow = rot[chest] * pose.elbow;
            let bind = ids.map(|b| self.bind[b]);
            let limb = two_bone(bind, Vec3::Z, pos[ids[0]], wrist, elbow);
            rot[ids[0]] = limb.upper;
            pos[ids[1]] = limb.joint;
            // The wrist's turn about the forearm is spread from the elbow to the hand.
            let axis = (bind[2] - bind[1]).normalize();
            let relative = limb.lower.inverse() * hand_rot;
            let twist = 2.0 * relative.xyz().dot(axis).atan2(relative.w);
            // The turn that is closest to the one before
            let mut last = self.twist.get();
            let twist = (last[i] + (twist - last[i] + PI).rem_euclid(TAU) - PI).clamp(-1.5 * PI, 1.5 * PI);
            last[i] = twist;
            self.twist.set(last);
            rot[ids[1]] = limb.lower * Quat::from_axis_angle(axis, twist * 0.2);
            follow(&mut rot, &mut pos, bone("twist"), Quat::from_axis_angle(axis, twist * 0.45));
            pos[ids[2]] = limb.end;
            rot[ids[2]] = hand_rot;
            let (all, pointing) = (curled(self.h, i == 1, pose.curl), curled(self.h, i == 1, pose.curl + p.index[i]));
            for (f, name) in FINGERS.iter().enumerate() {
                let turns = if f == 1 { pointing[f] } else { all[f] };
                for (k, q) in turns.into_iter().enumerate() {
                    follow(&mut rot, &mut pos, bone(&format!("{name}{}", k + 1)), q);
                }
            }
            follow(&mut rot, &mut pos, bone("grip"), hand.grip);
        }
        for (i, side) in ["l", "r"].iter().enumerate() {
            let bone = |b: &str| find(&format!("{b}_{side}"));
            let ids = [bone("upper_leg"), bone("lower_leg"), bone("foot")];
            let foot = &p.feet[i];
            follow(&mut rot, &mut pos, ids[0], Quat::IDENTITY);
            let ankle = self.bind[ids[2]] + foot.at;
            let out = if i == 0 { -p.knees - p.knee[0] } else { p.knees + p.knee[1] };
            let knee = rot[hips].slerp(foot.rot, 0.5) * vec3(out, 0.0, -1.0);
            let limb = two_bone(ids.map(|b| self.bind[b]), Vec3::NEG_Z, pos[ids[0]], ankle, knee);
            rot[ids[0]] = limb.upper;
            pos[ids[1]] = limb.joint;
            rot[ids[1]] = limb.lower;
            pos[ids[2]] = limb.end;
            rot[ids[2]] = foot.rot;
            follow(&mut rot, &mut pos, bone("toe"), Quat::from_rotation_x(foot.toe.to_radians()));
        }
        (0..n)
            .map(|i| match s.bones[i].parent {
                None => Key { pos: pos[i], rot: rot[i].normalize() },
                Some(q) => Key {
                    // Bone lengths stay as they are.
                    pos: s.bones[i].pos,
                    rot: (rot[q].inverse() * rot[i]).normalize(),
                },
            })
            .collect()
    }

    fn rest(&self) -> Pose {
        self.base.unwrap_or_else(|| self.stand())
    }

    /// Standing by the style alone, square to the front.
    fn stand(&self) -> Pose {
        let y = self.style;
        let foot = |s: f32| FootPose {
            at: vec3(s * y.stance, 0.0, s * 0.05),
            rot: euler(0.0, -s * 10.0, 0.0),
            toe: 0.0,
        };
        Pose {
            hips: vec3(0.0, -0.025 - y.crouch, 0.0),
            hips_rot: euler(-y.hunch * 0.35, 0.0, 0.0),
            spine: euler(-2.0 - y.hunch * 0.4, 0.0, 0.0),
            chest: euler(-y.hunch * 0.5, 0.0, 0.0),
            neck: euler(y.hunch * 0.3, 0.0, 0.0),
            head: euler(2.0 + y.hunch * 0.75, 0.0, 0.0),
            hands: [self.hang(0, 0.0), self.hang(1, 0.0)],
            feet: [foot(-1.0), foot(1.0)],
            knees: 0.18,
            knee: [0.0; 2],
            index: [0.0; 2],
            shrug: 0.0,
        }
    }

    /// Arm hanging at the side; `swing` moves it forwards (positive) or back.
    fn hang(&self, i: usize, swing: f32) -> HandPose {
        let s = if i == 0 { -1.0 } else { 1.0 };
        let shoulder = self.bind[self.s.find(if i == 0 { "upper_arm_l" } else { "upper_arm_r" })]
            - self.bind[self.s.find("chest")];
        let (sin, cos) = swing.sin_cos();
        // The grip lies a palm's length beyond the wrist.
        let reach = self.arm + 0.075;
        let bent = if self.style.claws { 0.86 } else { 0.965 };
        HandPose {
            at: shoulder + vec3(s * 0.075, -cos * reach * bent, -sin * reach * bent - 0.06),
            aim: euler(if i == 1 && !self.style.claws { -38.0 } else { -62.0 } + swing * 25.0, s * 12.0, s * -6.0),
            elbow: vec3(s * 0.25, 0.0, 1.0),
            curl: if self.style.claws { 0.38 } else if i == 1 { 0.85 } else { 0.4 },
        }
    }

    /// Two-handed firing position; `kick` 0..1 is the recoil, `low` drops the muzzle.
    fn aiming(&self, kick: f32, low: f32) -> Pose {
        let mut p = self.rest();
        let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
        let up = vec3(0.09, shoulder.y - 0.005, -0.36 + kick * 0.06);
        let down = vec3(0.12, shoulder.y - 0.3, -0.3);
        let grip = up.lerp(down, low);
        // The chest turns away, the gun and the eyes stay on the target.
        let (turn, pitch) = (-24.0, -32.0 * low + kick * 7.0);
        let aim = euler(0.0, -turn, 0.0) * euler(pitch, 0.0, 0.0);
        p.chest = euler(-3.0 + kick * 4.0, turn * 0.6, 0.0) * p.chest;
        p.spine *= euler(0.0, turn * 0.4, 0.0);
        p.neck = euler(0.0, -turn * 0.35, 0.0);
        p.head = euler(-4.0 * (1.0 - low), -turn * 0.55, -4.0 * (1.0 - low));
        p.hands[1] = HandPose { at: grip, aim, elbow: vec3(0.9, -0.8, 0.35), curl: 0.95 };
        // The left hand sits under the fore-end, palm up.
        p.hands[0] = HandPose {
            at: grip + aim * vec3(-0.012, -0.01, -0.25),
            aim: aim * euler(6.0, -28.0, 38.0),
            elbow: vec3(-0.55, -1.0, 0.1),
            curl: 0.72,
        };
        p.feet[0].at += vec3(0.0, 0.0, -0.13);
        p.feet[1].at += vec3(0.02, 0.0, 0.14);
        p.feet[1].rot = euler(0.0, -28.0, 0.0);
        p.hips.y -= 0.035;
        p
    }

    fn frames(&self, name: &str, looped: bool, count: usize, f: impl Fn(f32) -> Pose) -> Clip {
        self.twist.set([0.0; 2]);
        let frames = (0..count)
            .map(|i| self.solve(&f(i as f32 / if looped { count } else { count - 1 } as f32)))
            .collect();
        Clip { name: name.into(), looped, frames }
    }

    /// One-shot through key poses (time in seconds, pose).
    fn keyed(&self, name: &str, keys: &[(f32, Pose)]) -> Clip {
        let end = keys[keys.len() - 1].0;
        self.frames(name, false, (end * FPS).round() as usize + 1, |f| {
            let t = f * end;
            let i = keys.iter().rposition(|k| k.0 <= t + 1e-5).unwrap_or(0).min(keys.len() - 2);
            let (a, b) = (&keys[i], &keys[i + 1]);
            let f = ((t - a.0) / (b.0 - a.0)).clamp(0.0, 1.0);
            a.1.mix(&b.1, f * f * (3.0 - 2.0 * f))
        })
    }

    fn stride(&self, name: &str, period: f32, g: Gait) -> Clip {
        let count = (period * self.style.slow * FPS).round() as usize;
        // The planted foot moves as fast as the ground.
        let half = g.speed * count as f32 / FPS * g.contact * 0.5;
        let limp = self.style.claws;
        let ready = self.style.armed.then(|| self.aiming(0.0, 0.85));
        self.frames(name, true, count, |phase| {
            // A bad leg is hurried over.
            let phase = if limp { phase + 0.035 * (phase * TAU).sin() } else { phase };
            let mut p = self.rest();
            let wave = (phase * TAU).sin();
            for i in 0..2 {
                let s = if i == 0 { -1.0 } else { 1.0 };
                // Left leads by half a cycle.
                let t = (phase + if i == 0 { 0.5 } else { 0.0 }).fract();
                let a = half;
                let drag = if limp && i == 0 { 0.45 } else { 1.0 };
                let (z, y, pitch, toe);
                if t < g.contact {
                    let u = t / g.contact;
                    z = a * (2.0 * u - 1.0);
                    let off = ((u - 0.6) / 0.4).max(0.0);
                    pitch = g.strike * (1.0 - u / 0.2).max(0.0) - g.push * off * off;
                    toe = g.push * off * off;
                    y = 0.085 * off * off * g.push / 35.0;
                } else {
                    let u = (t - g.contact) / (1.0 - g.contact);
                    let e = u * u * (3.0 - 2.0 * u);
                    z = a * (1.0 - 2.0 * e);
                    y = drag * g.lift * (PI * u.powf(0.75)).sin() + 0.085 * (1.0 - u).powi(3) * g.push / 35.0;
                    pitch = -g.push * (1.0 - u).powi(2) * 1.3 + g.strike * u.powi(3);
                    toe = g.push * (1.0 - u).powi(4);
                }
                p.feet[i].at = vec3(-s * g.narrow + p.feet[i].at.x, y, z);
                p.feet[i].rot = euler(pitch, -s * if drag < 1.0 { 24.0 } else { 5.0 }, 0.0);
                p.feet[i].toe = toe;
                // Arms swing against the leg of their side.
                let forward = (phase * TAU + if i == 0 { 0.0 } else { PI }).cos() * -g.arm;
                p.hands[i] = self.hang(i, forward + g.arm * 0.25);
                p.hands[i].at.y += g.elbow * self.arm;
                p.hands[i].at.z -= g.elbow * self.arm * 0.75;
                p.hands[i].at.x -= s * g.elbow * 0.14;
                p.hands[i].aim = euler(g.elbow * 60.0, s * g.elbow * 30.0, 0.0) * p.hands[i].aim;
            }
            if limp {
                // The good arm is held up, the heavy one drags behind.
                p.hands[1].at += vec3(-0.06, 0.2 + 0.02 * wave, -0.16);
                p.hands[0].at += vec3(-0.03, -0.02, 0.05 * wave);
            }
            if let Some(ready) = &ready {
                p.hands = ready.hands;
                for h in &mut p.hands {
                    h.at += vec3(0.012 * wave, 0.012 * (phase * 2.0 * TAU).sin(), 0.0);
                }
                p.chest = euler(0.0, -9.0, 0.0) * p.chest;
                p.head = euler(0.0, 9.0, 0.0) * p.head;
            }
            let bounce = (phase * 2.0 * TAU + g.bounce_phase).cos();
            let turn = (phase * TAU).cos() * g.twist * if ready.is_some() { 0.5 } else { 1.0 };
            p.hips += vec3(-wave * g.sway, -g.drop + bounce * g.bounce, 0.0);
            p.hips_rot = euler(-g.lean * 0.4, turn, -wave * if limp { 6.0 } else { 3.0 }) * p.hips_rot;
            p.spine = euler(-g.lean * 0.35, -turn, wave * 1.5) * p.spine;
            p.chest = euler(-g.lean * 0.25, -turn, wave) * p.chest;
            p.neck = euler(g.lean * 0.3, turn * 0.5, 0.0) * p.neck;
            p.head = euler(g.lean * 0.6, turn * 0.5, 0.0) * p.head;
            p.knees = 0.08;
            p
        })
    }

    fn walk(&self) -> Clip {
        self.stride("walk", 0.98, Gait {
            speed: self.style.walk, contact: 0.61, lift: 0.07, strike: 18.0, push: 32.0, arm: 0.36, elbow: 0.07,
            drop: 0.055, bounce: 0.02, bounce_phase: 2.51, twist: 6.0, sway: 0.026, lean: 3.0, narrow: 0.03,
        })
    }

    fn run(&self) -> Clip {
        self.stride("run", 0.66, Gait {
            speed: self.style.run, contact: 0.3, lift: 0.26, strike: 8.0, push: 40.0, arm: 0.7, elbow: 0.36,
            drop: 0.07, bounce: 0.038, bounce_phase: 1.26, twist: 10.0, sway: 0.012, lean: 14.0, narrow: 0.05,
        })
    }

    /// Breathing, shifting weight and looking around for six seconds.
    fn idle(&self) -> Clip {
        let ready = self.style.armed.then(|| self.aiming(0.0, 0.95));
        self.frames("idle", true, 180, |t| {
            let breath = (t * TAU * 2.0).sin();
            let shift = (t * TAU).sin();
            let glance = |at: f32, w: f32| {
                let f = (1.0 - ((t - at) / w).abs()).clamp(0.0, 1.0) * 1.8;
                let f = f.min(1.0);
                f * f * (3.0 - 2.0 * f)
            };
            let look = 26.0 * glance(0.3, 0.13) - 21.0 * glance(0.7, 0.12);
            let mut p = self.rest();
            if let Some(ready) = &ready {
                p.hands = ready.hands;
                (p.chest, p.spine) = (ready.chest, ready.spine);
                p.head = euler(0.0, 12.0, 0.0) * p.head;
            }
            p.hips += vec3(0.018 * shift, -0.006 - 0.004 * shift.abs(), 0.0);
            p.hips_rot = euler(0.0, 2.0 * shift, -1.8 * shift) * p.hips_rot;
            p.spine = euler(-0.5 * breath, look * 0.08, 1.3 * shift) * p.spine;
            p.chest = euler(1.4 * breath, look * 0.12, 0.8 * shift) * p.chest;
            p.neck = euler(0.0, look * 0.3, 0.0) * p.neck;
            p.head = euler(-1.0 * breath - 0.1 * look.abs(), look * 0.6, 0.06 * look) * p.head;
            for (i, h) in p.hands.iter_mut().enumerate() {
                h.at.y += 0.005 * breath;
                h.at.z += 0.012 * shift * if i == 0 { 1.0 } else { -1.0 };
            }
            if self.style.claws {
                // Tremors
                let jerk = glance(0.18, 0.02) + glance(0.52, 0.015) - glance(0.55, 0.02) + glance(0.86, 0.02);
                p.head = euler(5.0 * jerk, 9.0 * jerk, 16.0 * jerk) * p.head;
                p.chest = euler(3.0 * breath, 3.0 * jerk, 0.0) * p.chest;
                p.hands[1].at += vec3(-0.05, 0.16 + 0.03 * jerk, -0.13);
                p.hands[1].curl = 0.45 + 0.25 * jerk.abs().min(1.0);
            }
            p
        })
    }

    /// Both hands on a handgun; `kick` 0..1 is the recoil, `up` how far it is raised.
    fn pistol(&self, kick: f32, up: f32) -> Pose {
        let mut p = self.rest();
        let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
        let grip = vec3(0.07, shoulder.y - 0.26, -0.3).lerp(vec3(0.035, shoulder.y + 0.045 + 0.025 * kick, -0.5 + 0.05 * kick), up);
        let aim = euler(-28.0 * (1.0 - up) + 11.0 * kick, 0.0, 0.0);
        p.hands[1] = HandPose { at: grip, aim, elbow: vec3(0.75, -1.0, 0.2), curl: 0.95 };
        p.hands[0] = HandPose { at: grip + aim * vec3(-0.03, -0.022, -0.012), aim: aim * euler(-8.0, -22.0, 10.0), elbow: vec3(-0.75, -1.0, 0.2), curl: 0.85 };
        p.spine = euler(-4.0, 0.0, 0.0) * p.spine;
        p.chest = euler(-3.0 + 3.5 * kick, 0.0, 0.0) * p.chest;
        p.head = euler(2.0, -3.0, -2.0) * p.head;
        p.hips.y -= 0.04;
        p.feet[0].at += vec3(0.0, 0.0, -0.12);
        p.feet[1].at += vec3(0.01, 0.0, 0.12);
        p.feet[1].rot = euler(0.0, -22.0, 0.0);
        p
    }

    /// Aim of a hand whose fingers and palm point along these directions of the chest.
    fn flat_hand(&self, i: usize, fingers: Vec3, palm: Vec3) -> Quat {
        let hand = &self.hands[i];
        let frame = |f: Vec3, p: Vec3| {
            let f = f.normalize();
            let p = p.reject_from(f).normalize();
            glam::Mat3::from_cols(f, p, f.cross(p))
        };
        Quat::from_mat3(&(frame(fingers, palm) * frame(hand.forward, hand.palm).transpose())) * hand.grip
    }

    fn die(&self) -> Clip {
        let start = self.rest();
        let mut buckle = start;
        buckle.hips = vec3(0.04, -0.4, 0.05);
        buckle.hips_rot = euler(12.0, 14.0, 6.0);
        buckle.spine = euler(-22.0, 6.0, 5.0);
        buckle.head = euler(-24.0, 0.0, 8.0);
        buckle.feet[1].at += vec3(0.05, 0.03, 0.15);
        buckle.feet[1].rot = euler(-32.0, -20.0, 0.0);
        buckle.feet[1].toe = 30.0;
        for (i, s) in [(0, -1.0f32), (1, 1.0)] {
            buckle.hands[i].at += vec3(s * 0.1, 0.12, -0.12);
            buckle.hands[i].curl = 0.3;
        }
        let mut reel = start;
        reel.hips += vec3(-0.02, -0.06, 0.1);
        reel.spine = euler(14.0, -10.0, 0.0) * reel.spine;
        reel.chest = euler(12.0, -14.0, -6.0) * reel.chest;
        reel.head = euler(-22.0, 10.0, 0.0) * reel.head;
        for (i, s) in [(0, -1.0f32), (1, 1.0)] {
            reel.hands[i].at += vec3(s * 0.12, 0.16, -0.16);
            reel.hands[i].curl = 0.25;
        }
        let hips = self.bind[self.s.find("hips")].y;
        let flat = |low: f32| {
            let mut p = start;
            // Face down, whatever is on the back stays clear of the ground
            p.hips = vec3(0.03, -hips + 0.125 + low, -0.1);
            p.hips_rot = euler(-87.0, 0.0, 0.0) * euler(0.0, 5.0, 0.0);
            p.spine = euler(0.0, 0.0, 5.0);
            p.chest = euler(-4.0, -4.0, 3.0);
            p.neck = euler(2.0, 26.0, 0.0);
            p.head = euler(4.0, 38.0, 4.0);
            let ankle = self.bind[self.s.find("foot_r")];
            for (i, s) in [(0, -1.0f32), (1, 1.0)] {
                let bent = if i == 0 { 0.12 } else { 0.02 };
                p.feet[i].at = vec3(s * (0.05 + bent * 1.2), 0.08 - ankle.y, self.leg * (0.99 - bent) - 0.1 - ankle.z);
                p.feet[i].rot = euler(0.0, s * 28.0, 0.0) * euler(-128.0, 0.0, 0.0);
                p.feet[i].toe = 8.0;
                let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
                p.hands[i] = HandPose {
                    at: vec3(s * (shoulder.x + self.arm * if i == 0 { 0.36 } else { 0.4 }), shoulder.y + self.arm * if i == 0 { 0.5 } else { -0.72 }, -0.1),
                    aim: self.flat_hand(i, vec3(s * 0.3, if i == 0 { 1.0 } else { -1.0 }, 0.0), vec3(0.0, if i == 0 { 0.0 } else { 0.25 }, -1.0)),
                    elbow: vec3(s, if i == 0 { -0.4 } else { 0.1 }, 0.25),
                    curl: 0.35,
                };
            }
            p.knees = 5.0;
            p
        };
        self.keyed("die", &[(0.0, start), (0.12, reel), (0.45, buckle), (0.86, flat(0.0)), (0.95, flat(0.035)), (1.08, flat(0.0)), (1.3, flat(0.0))])
    }

    fn hit(&self) -> Clip {
        let start = self.rest();
        let jolt = |f: f32| {
            let mut p = start;
            p.hips += vec3(0.02 * f, -0.045 * f.abs(), 0.075 * f);
            p.hips_rot = euler(3.0 * f, -7.0 * f, 0.0) * p.hips_rot;
            p.spine = euler(9.0 * f, 12.0 * f, 4.0 * f) * p.spine;
            p.chest = euler(10.0 * f, 18.0 * f, 5.0 * f) * p.chest;
            p.neck = euler(-6.0 * f, 0.0, 0.0) * p.neck;
            p.head = euler(-15.0 * f, -14.0 * f, 8.0 * f) * p.head;
            for (i, s) in [(0, -1.0f32), (1, 1.0)] {
                p.hands[i].at += vec3(s * 0.07, 0.13, -0.12 - 0.05 * s) * f.max(0.0);
                p.hands[i].curl = p.hands[i].curl.max(0.5);
            }
            p.feet[0].at.z += 0.05 * f.max(0.0);
            p
        };
        self.keyed("hit", &[(0.0, start), (0.08, jolt(1.0)), (0.24, jolt(0.45)), (0.36, jolt(-0.12)), (0.55, start)])
    }

    /// Overhead blow with the right hand.
    fn swing(&self) -> Clip {
        let start = self.rest();
        let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
        let mut raised = start;
        raised.spine = euler(5.0, -10.0, 0.0) * raised.spine;
        raised.chest = euler(6.0, -22.0, 0.0) * raised.chest;
        raised.head = euler(-6.0, 26.0, 0.0) * raised.head;
        raised.hands[1] = HandPose {
            at: shoulder + vec3(0.1, 0.24, 0.02),
            aim: euler(100.0, 0.0, 0.0),
            elbow: vec3(1.0, -0.2, 0.3),
            curl: 1.0,
        };
        raised.hands[0] = HandPose { at: vec3(-0.18, shoulder.y - 0.16, -0.3), aim: euler(20.0, -30.0, 0.0), elbow: vec3(-1.0, -0.8, 0.0), curl: 0.5 };
        let mut struck = start;
        struck.hips += vec3(0.0, -0.06, -0.06);
        struck.spine = euler(-16.0, 10.0, 0.0) * struck.spine;
        struck.chest = euler(-14.0, 20.0, 0.0) * struck.chest;
        struck.head = euler(18.0, -20.0, 0.0) * struck.head;
        struck.hands[1] = HandPose {
            at: shoulder + vec3(-0.16, -0.2, -0.46),
            aim: euler(-30.0, 14.0, 0.0),
            elbow: vec3(0.8, -0.6, 0.4),
            curl: 1.0,
        };
        struck.hands[0] = HandPose { at: vec3(-0.25, shoulder.y - 0.38, 0.0), aim: euler(-40.0, 0.0, 0.0), elbow: vec3(-0.6, 0.0, 1.0), curl: 0.5 };
        for p in [&mut raised, &mut struck] {
            p.feet[0].at += vec3(0.0, 0.0, -0.18);
            p.feet[1].at += vec3(0.0, 0.0, 0.14);
        }
        self.keyed("swing", &[(0.0, start), (0.1, raised), (0.23, struck), (0.3, struck), (0.5, start)])
    }

    fn claw(&self) -> Clip {
        let start = self.rest();
        let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
        let strike = |i: usize, wind: f32| {
            let s = if i == 0 { -1.0 } else { 1.0 };
            let mut p = start;
            let turn = s * (44.0 * wind - 18.0);
            p.hips += vec3(0.0, -0.05, -0.16 + 0.12 * wind);
            p.spine = euler(-10.0, turn * 0.4, 0.0) * p.spine;
            p.chest = euler(-8.0 + 14.0 * wind, turn * 0.7, 0.0) * p.chest;
            p.head = euler(12.0, -turn, 0.0) * p.head;
            p.feet[i].at += vec3(0.0, 0.0, 0.12);
            p.feet[1 - i].at += vec3(0.0, 0.0, -0.3);
            let high = vec3(s * (shoulder.x + 0.3), shoulder.y + 0.28, 0.02);
            let low = vec3(-s * 0.18, shoulder.y - 0.32, -0.55);
            p.hands[i] = HandPose {
                at: low.lerp(high, wind),
                aim: euler(-35.0 + 100.0 * wind, s * 25.0, s * -50.0),
                elbow: vec3(s, -0.4, 0.4),
                curl: 0.3,
            };
            p
        };
        self.keyed("attack", &[(0.0, start), (0.16, strike(1, 1.0)), (0.3, strike(1, 0.0)), (0.48, strike(0, 1.0)), (0.62, strike(0, 0.0)), (1.0, start)])
    }

    /// Squared up to what it is about to strike: low and leaning in, the claws up in front of the chest. `sway` -1..1 has
    /// the weight on the left or the right foot, `bob` -1..1 is the knees giving, `paw` what each claw works by itself.
    fn fight_pose(&self, sway: f32, bob: f32, paw: [f32; 2]) -> Pose {
        let shoulder = self.bind[self.s.find("upper_arm_r")] - self.bind[self.s.find("chest")];
        let mut p = self.stand();
        p.hips += vec3(0.085 * sway, -0.09 + 0.035 * bob, 0.02);
        p.hips_rot = euler(-3.0, 6.0 * sway, 3.5 * sway) * p.hips_rot;
        p.spine = euler(-2.0, -2.0 * sway, 0.0) * p.spine;
        p.chest = euler(-2.0 + 3.0 * bob, -5.0 * sway, -3.0 * sway) * p.chest;
        p.neck = euler(6.0, 0.0, 0.0) * p.neck;
        p.head = euler(9.0 - 2.0 * bob, 1.5 * sway, 2.0 * sway) * p.head;
        p.feet[0].at += vec3(-0.02, 0.0, -0.15);
        p.feet[1].at += vec3(0.03, 0.0, 0.12);
        p.feet[1].rot = euler(0.0, -20.0, 0.0);
        p.knees = 0.3;
        p.shrug = 6.0;
        for i in 0..2 {
            let s = if i == 0 { -1.0 } else { 1.0 };
            let w = paw[i];
            p.hands[i] = HandPose {
                at: vec3(s * (shoulder.x.abs() + 0.03 + 0.03 * w), shoulder.y + 0.04 + 0.1 * w, -0.4 - 0.1 * w),
                aim: euler(40.0 + 16.0 * w, s * 22.0, s * -42.0),
                elbow: vec3(s, -1.0, 0.2),
                curl: 0.3 + 0.1 * w,
            };
        }
        p
    }

    /// Between two blows: it shifts from foot to foot and its claws work, each in its turn.
    pub fn fight(&self) -> Clip {
        self.frames("fight", true, (1.6 * FPS) as usize, |t| {
            let a = t * TAU;
            self.fight_pose(a.sin(), (2.0 * a).cos(), [(a + 0.9).sin(), (a + 0.9 + PI).sin()])
        })
    }

    /// Its own clips start from that stance and come back to it.
    pub fn squared(mut self) -> Self {
        let stance = self.fight_pose(0.0, 0.0, [0.0; 2]);
        self.base = Some(stance);
        self
    }

    fn shot(&self, name: &str, tail: f32) -> Clip {
        let calm = self.aiming(0.0, 0.0);
        self.keyed(name, &[(0.0, calm), (0.05, self.aiming(1.0, 0.0)), (0.25, calm), (tail, calm)])
    }

    fn jump(&self) -> Clip {
        let start = self.rest();
        let mut push = start;
        push.hips.y -= 0.12;
        push.spine = euler(-12.0, 0.0, 0.0) * push.spine;
        let mut air = start;
        air.hips.y += 0.02;
        air.spine = euler(-6.0, 0.0, 0.0) * air.spine;
        for (i, s) in [(0, -1.0f32), (1, 1.0)] {
            air.hands[i].at += vec3(s * 0.14, 0.2, -0.1);
            air.feet[i].at += vec3(0.0, if i == 0 { 0.26 } else { 0.1 }, if i == 0 { -0.12 } else { 0.16 });
            air.feet[i].rot = euler(if i == 0 { -12.0 } else { -38.0 }, -s * 8.0, 0.0);
        }
        self.keyed("jump", &[(0.0, push), (0.14, air), (0.5, air)])
    }

    fn crouch(&self) -> Clip {
        self.frames("crouch", true, 60, |t| {
            let mut p = self.rest();
            p.hips = vec3(0.0, -0.36 + 0.003 * (t * TAU).sin(), 0.06);
            p.hips_rot = euler(-16.0, 0.0, 0.0);
            p.spine = euler(-18.0, 0.0, 0.0);
            p.chest = euler(-8.0, 0.0, 0.0);
            p.neck = euler(12.0, 0.0, 0.0);
            p.head = euler(22.0, 0.0, 0.0);
            p.feet[0].at += vec3(-0.03, 0.0, -0.22);
            p.feet[1].at += vec3(0.03, 0.06, 0.2);
            p.feet[1].rot = euler(-30.0, -14.0, 0.0);
            p.feet[1].toe = 30.0;
            for (i, s) in [(0, -1.0f32), (1, 1.0)] {
                p.hands[i].at += vec3(-s * 0.04, 0.2, -0.24);
                p.hands[i].aim = euler(30.0, 0.0, 0.0) * p.hands[i].aim;
            }
            p.knees = 0.35;
            p
        })
    }

    pub fn clips(&self) -> Vec<Clip> {
        let attack = if self.style.claws {
            self.claw()
        } else if self.style.armed {
            self.shot("attack", 0.7)
        } else {
            let calm = self.pistol(0.0, 1.0);
            self.keyed("attack", &[(0.0, calm), (0.05, self.pistol(1.0, 1.0)), (0.2, self.pistol(-0.08, 1.0)), (0.3, calm), (0.7, calm)])
        };
        vec![
            self.idle(), self.walk(), self.run(), attack, self.hit(), self.die(), self.jump(), self.swing(),
            self.frames("aim", true, 60, |t| {
                let mut p = self.aiming(0.0, 0.0);
                p.hips.y += 0.003 * (t * TAU).sin();
                p.hands[1].at.y += 0.002 * (t * TAU).cos();
                p.hands[0].at.y += 0.002 * (t * TAU).cos();
                p
            }),
            self.shot("shoot", 0.3),
            self.crouch(),
        ]
    }
}

struct Gait {
    /// Metres per second
    speed: f32,
    /// Part of the cycle on the ground.
    contact: f32,
    lift: f32,
    strike: f32,
    push: f32,
    arm: f32,
    elbow: f32,
    drop: f32,
    bounce: f32,
    bounce_phase: f32,
    twist: f32,
    sway: f32,
    lean: f32,
    narrow: f32,
}

/// 0 before `a`, 1 after `b`, smooth between.
fn ease(t: f32, a: f32, b: f32) -> f32 {
    let f = ((t - a) / (b - a)).clamp(0.0, 1.0);
    f * f * (3.0 - 2.0 * f)
}

/// Up between `a` and `b`, down again between `c` and `d`.
fn held(t: f32, a: f32, b: f32, c: f32, d: f32) -> f32 {
    ease(t, a, b) * (1.0 - ease(t, c, d))
}

/// What is left of a sudden stop at `at`: swings `rate` times a second and dies away.
fn settle(t: f32, at: f32, rate: f32, decay: f32) -> f32 {
    let u = t - at;
    if u < 0.0 { 0.0 } else { (u * rate * TAU).sin() * (-u * decay).exp() }
}

fn between(a: &HandPose, b: &HandPose, f: f32) -> HandPose {
    HandPose { at: a.at.lerp(b.at, f), aim: a.aim.slerp(b.aim, f), elbow: a.elbow.lerp(b.elbow, f), curl: a.curl + (b.curl - a.curl) * f }
}

/// Clips made on top of poses that come from the animation library (see moves.rs), so that both kinds
/// start from the same way of standing.
impl<'a> Animator<'a> {
    /// Stands as these keys do from now on.
    pub fn based(mut self, keys: &[Key]) -> Self {
        self.base = Some(self.pose_of(keys));
        self
    }

    /// The pose that `solve` turns into these keys, as far as a pose can say it.
    pub fn pose_of(&self, keys: &[Key]) -> Pose {
        let s = self.s;
        let world = s.world(keys);
        let at = |b: usize| Vec3::from(world[b].translation);
        let rot = |b: usize| Quat::from_mat3a(&world[b].matrix3).normalize();
        let find = |name: &str| s.find(name);
        let (hips, chest) = (find("hips"), find("chest"));
        let local = |name: &str| {
            let b = find(name);
            rot(s.bones[b].parent.expect("not the root")).inverse() * rot(b)
        };
        let angle = |q: Quat, axis: Vec3| {
            let a = 2.0 * q.xyz().dot(axis).atan2(q.w);
            (a + PI).rem_euclid(TAU) - PI
        };
        let spine = Quat::IDENTITY.slerp(local("spine"), 1.0 / 0.55);
        // How far `curled` was to bend the first joint of the middle finger this much
        let fist = |degrees: f32| (0..=20).map(|i| i as f32 / 20.0).min_by(|a, b| ((6.0 + 66.0 * a) - degrees).abs().total_cmp(&((6.0 + 66.0 * b) - degrees).abs())).unwrap_or(0.0);
        let to_chest = rot(chest).inverse();
        let hand = |i: usize| {
            let side = if i == 0 { "l" } else { "r" };
            let bone = |b: &str| find(&format!("{b}_{side}"));
            let h = &self.hands[i];
            let (upper, lower, wrist) = (at(bone("upper_arm")), at(bone("lower_arm")), at(bone("hand")));
            let turn = rot(bone("hand"));
            let pole = lower - (upper + wrist) * 0.5;
            let curl = h.forward.cross(h.palm).normalize();
            HandPose {
                at: to_chest * (wrist + turn * (h.centre - h.wrist) - at(chest)),
                aim: to_chest * turn * h.grip,
                elbow: if pole.length() > 0.01 { to_chest * pole.normalize() } else { vec3(if i == 0 { -0.25 } else { 0.25 }, 0.0, 1.0) },
                curl: fist(angle(local(&format!("middle1_{side}")), curl).to_degrees()),
            }
        };
        let mut knee = [0.0; 2];
        let foot = |i: usize, knee: &mut [f32; 2]| {
            let side = if i == 0 { "l" } else { "r" };
            let bone = |b: &str| find(&format!("{b}_{side}"));
            let (upper, lower, foot) = (bone("upper_leg"), bone("lower_leg"), bone("foot"));
            // Where the knee points, seen as `solve` sees it
            let pole = rot(hips).slerp(rot(foot), 0.5).inverse() * (at(lower) - (at(upper) + at(foot)) * 0.5);
            let out = if pole.z < -0.005 { (pole.x / -pole.z).clamp(-3.0, 3.0) } else { 0.0 };
            knee[i] = if i == 0 { -out } else { out };
            FootPose { at: at(foot) - self.bind[foot], rot: rot(foot), toe: angle(local(&format!("toe_{side}")), Vec3::X).to_degrees() }
        };
        let feet = [foot(0, &mut knee), foot(1, &mut knee)];
        Pose {
            hips: at(hips) - self.bind[hips],
            hips_rot: rot(hips),
            // `solve` spreads both over three bones; the chest ends up turned as it is here.
            spine,
            chest: (rot(hips) * spine).inverse() * rot(chest),
            neck: local("neck"),
            head: local("head"),
            hands: [hand(0), hand(1)],
            feet,
            knees: 0.0,
            knee,
            index: [0.0; 2],
            shrug: 0.0,
        }
    }

    /// A hand whose palm is at `at` from the chest joint, its fingers and its palm facing as told.
    fn palm(&self, i: usize, at: Vec3, fingers: Vec3, palm: Vec3, elbow: Vec3, curl: f32) -> HandPose {
        let h = &self.hands[i];
        let frame = |f: Vec3, p: Vec3| {
            let f = f.normalize();
            let p = p.reject_from(f).normalize();
            glam::Mat3::from_cols(f, p, f.cross(p))
        };
        let turn = Quat::from_mat3(&(frame(fingers, palm) * frame(h.forward, h.palm).transpose()));
        HandPose { at, aim: (turn * h.grip).normalize(), elbow, curl }
    }

    fn shoulder(&self, i: usize) -> Vec3 {
        self.bind[self.s.find(if i == 0 { "upper_arm_l" } else { "upper_arm_r" })] - self.bind[self.s.find("chest")]
    }

    /// Where the head's joint is from the chest's.
    fn head(&self) -> Vec3 {
        self.bind[self.s.find("head")] - self.bind[self.s.find("chest")]
    }

    /// A clip that goes on over another one, which keeps breathing underneath; time in seconds.
    fn over(&self, name: &str, under: &Clip, looped: bool, seconds: f32, f: impl Fn(f32, Pose) -> Pose) -> Clip {
        let n = under.frames.len();
        // Loops last whole rounds of what is underneath, or they would not close.
        let count = if looped { ((seconds * FPS / n as f32).round().max(1.0) as usize) * n } else { (seconds * FPS).round() as usize + 1 };
        self.twist.set([0.0; 2]);
        let frames = (0..count).map(|i| self.solve(&f(i as f32 / FPS, self.pose_of(&under.frames[i % n])))).collect();
        Clip { name: name.into(), looped, frames }
    }

    /// Applause with one hand, for whoever has the other one full: it slaps the thigh.
    fn clap_one(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("clap_one", idle, false, 2.5, |t, mut p| {
            let on = held(t, 0.0, 0.32, 2.05, 2.45);
            let beat = 0.5 - 0.5 * (TAU * 3.3 * (t - 0.4)).cos();
            // Off the leg between the beats
            let off = a * 0.26 * (1.0 - beat).powf(0.7) * held(t, 0.25, 0.4, 1.95, 2.1) + 0.01;
            let at = self.shoulder(1) + vec3(-0.02 + off * 0.5, -a * 0.9 + off * 0.3, -0.13 - off);
            let slaps = self.palm(1, at, vec3(0.0, -1.0, -0.3), vec3(-0.3, 0.0, 1.0), vec3(1.0, 0.1, 0.7), -0.04);
            p.hands[1] = between(&p.hands[1], &slaps, on);
            p.hips.y -= 0.004 * beat * on;
            p.chest = euler(-2.0 * on + 0.8 * beat * on, -3.0 * on, 0.0) * p.chest;
            p.head = euler(-3.0 * on + 1.6 * beat * on, 0.0, 2.0 * on) * p.head;
            p
        })
    }

    /// The same clip with a long gun carried across the body.
    pub fn carrying(&self, clip: &Clip, low: f32) -> Clip {
        let ready = self.aiming(0.0, low);
        let n = clip.frames.len() as f32;
        self.twist.set([0.0; 2]);
        let frames = (0..clip.frames.len())
            .map(|i| {
                let mut p = self.pose_of(&clip.frames[i]);
                let phase = i as f32 / n * TAU;
                p.hands = ready.hands;
                for h in &mut p.hands {
                    h.at += vec3(0.01 * phase.sin(), 0.01 * (phase * 2.0).sin(), 0.0);
                }
                p.chest = euler(0.0, -9.0, 0.0) * p.chest;
                p.head = euler(0.0, 9.0, 0.0) * p.head;
                self.solve(&p)
            })
            .collect();
        Clip { name: clip.name.clone(), looped: clip.looped, frames }
    }

    fn wave(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("wave", idle, false, 2.5, |t, mut p| {
            let up = held(t, 0.0, 0.5, 1.85, 2.4);
            // The forearm swings, the hand follows a moment later.
            let swing = |t: f32| (TAU * 2.3 * (t - 0.5)).sin() * held(t, 0.45, 0.7, 1.6, 1.95);
            let (arm, wrist) = (swing(t), swing(t - 0.07));
            let top = self.palm(
                1,
                self.shoulder(1) + vec3(a * (0.36 + 0.2 * arm), a * 0.52, -a * 0.26),
                vec3(0.15 + 0.55 * wrist, 1.0, -0.1),
                vec3(0.0, 0.0, -1.0),
                vec3(1.0, -0.7, 0.3),
                -0.05,
            );
            let mut hand = between(&p.hands[1], &top, up);
            // Out and around, not through the hip
            hand.at += vec3(a * 0.2, 0.0, -a * 0.25) * (up * PI).sin();
            p.hands[1] = hand;
            p.hands[0].at += vec3(-0.015, 0.0, 0.02) * up;
            p.hips += vec3(-0.014, -0.003, 0.0) * up;
            p.spine = euler(0.0, 2.0 * up, -1.5 * up) * p.spine;
            p.chest = euler(1.5 * up, 5.0 * up, -3.0 * up + 1.2 * arm) * p.chest;
            p.head = euler(3.0 * up, -3.0 * up, 4.0 * up - 1.5 * wrist) * p.head;
            p
        })
    }

    fn point(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("point", idle, false, 1.9, |t, mut p| {
            let out = held(t, 0.0, 0.36, 1.2, 1.75);
            let jab = settle(t, 0.36, 3.2, 7.0);
            let far = self.palm(
                1,
                self.shoulder(1) + vec3(-a * 0.08, a * (0.02 + 0.03 * jab), -(a + 0.07) * 0.985),
                vec3(-0.06, 0.02, -1.0),
                vec3(-0.75, -0.65, 0.0),
                vec3(0.7, -1.0, 0.0),
                // Less than none: the fingers of the body at rest are bent.
                0.9,
            );
            let mut hand = between(&p.hands[1], &far, out);
            hand.at += vec3(a * 0.1, a * 0.1, 0.0) * (out * PI).sin();
            p.hands[1] = hand;
            p.index[1] = -0.98 * out;
            p.hands[0].at += vec3(-0.02, 0.01, 0.05) * out;
            p.hips += vec3(-0.01, -0.004, -0.015) * out;
            p.spine = euler(-2.0 * out, 5.0 * out, 0.0) * p.spine;
            p.chest = euler(-2.0 * out, 11.0 * out + 1.5 * jab, 1.5 * out) * p.chest;
            p.neck = euler(0.0, -5.0 * out, 0.0) * p.neck;
            p.head = euler(-2.0 * out, -9.0 * out, 0.0) * p.head;
            p
        })
    }

    fn cheer(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("cheer", idle, false, 2.3, |t, mut p| {
            let dip = held(t, 0.0, 0.2, 0.22, 0.45);
            let up = held(t, 0.2, 0.48, 1.55, 2.1);
            let pump = |t: f32| (0.5 - 0.5 * (TAU * 2.1 * (t - 0.48)).cos()) * held(t, 0.48, 0.6, 1.4, 1.6);
            let fist = |i: usize, s: f32, t: f32, high: f32, wide: f32| {
                self.palm(
                    i,
                    self.shoulder(i) + vec3(s * a * wide, a * (high + 0.14 * pump(t)), -a * 0.12),
                    vec3(s * 0.1, 1.0, -0.15),
                    vec3(-s, 0.0, -0.3),
                    vec3(s, -0.2, 0.5),
                    0.95,
                )
            };
            // The right one goes first and higher.
            let (right, left) = (fist(1, 1.0, t, 1.02, 0.22), fist(0, -1.0, t - 0.09, 0.88, 0.3));
            let rise = |i: usize, to: &HandPose, f: f32, s: f32| {
                let mut h = between(&p.hands[i], to, f);
                h.at += vec3(s * a * 0.3, 0.0, -a * 0.3) * (f * PI).sin();
                h
            };
            p.hands = [rise(0, &left, held(t, 0.26, 0.56, 1.6, 2.15), -1.0), rise(1, &right, up, 1.0)];
            p.hips += vec3(0.0, -0.07 * dip + 0.012 * up * pump(t), -0.02 * up);
            p.spine = euler(-6.0 * dip + 3.0 * up, 0.0, 0.0) * p.spine;
            p.chest = euler(-5.0 * dip + 5.0 * up, -3.0 * up, 0.0) * p.chest;
            p.head = euler(-4.0 * dip + 12.0 * up, 4.0 * up, 0.0) * p.head;
            p
        })
    }

    fn clap(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("clap", idle, false, 2.5, |t, mut p| {
            let front = held(t, 0.0, 0.38, 2.0, 2.45);
            let beat = 0.5 - 0.5 * (TAU * 3.3 * (t - 0.42)).cos();
            // Apart between the beats, together on them
            let gap = a * 0.2 * (1.0 - beat).powf(0.7) * held(t, 0.3, 0.45, 1.9, 2.05) + a * 0.012;
            let hand = |i: usize, s: f32, share: f32, drop: f32| {
                self.palm(
                    i,
                    vec3(s * gap * share + 0.01, a * (0.2 - drop), -a * 0.78),
                    vec3(-s * 0.22, 0.5, -0.84),
                    vec3(-s, 0.0, 0.1),
                    vec3(s * 0.8, -1.0, 0.3),
                    -0.06,
                )
            };
            // The right hand does most of the way.
            p.hands = [between(&p.hands[0], &hand(0, -1.0, 0.7, 0.02), front), between(&p.hands[1], &hand(1, 1.0, 1.3, 0.0), front)];
            p.hips.y -= 0.004 * beat * front;
            p.chest = euler(-2.0 * front + 0.8 * beat * front, 0.0, 0.0) * p.chest;
            p.head = euler(-3.0 * front + 1.6 * beat * front, 0.0, 2.0 * front) * p.head;
            p
        })
    }

    fn shrug(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        self.over("shrug", idle, false, 1.8, |t, mut p| {
            let up = held(t, 0.0, 0.3, 0.95, 1.5);
            let late = held(t, 0.06, 0.38, 1.0, 1.6);
            let open = |i: usize, s: f32, drop: f32| {
                self.palm(
                    i,
                    self.shoulder(i) + vec3(s * a * 0.36, -a * (0.4 + drop), -a * 0.56),
                    vec3(s * 0.55, 0.12, -0.8),
                    vec3(-s * 0.15, 1.0, 0.1),
                    vec3(s * 0.25, -1.0, 0.45),
                    0.12,
                )
            };
            p.hands = [between(&p.hands[0], &open(0, -1.0, 0.05), late), between(&p.hands[1], &open(1, 1.0, 0.0), up)];
            p.shrug = 15.0 * up;
            p.chest = euler(2.0 * up, 0.0, 0.0) * p.chest;
            p.neck = euler(-3.0 * up, 0.0, 0.0) * p.neck;
            p.head = euler(-2.0 * up, 4.0 * up, 8.0 * late) * p.head;
            p
        })
    }

    fn salute(&self, idle: &Clip) -> Clip {
        self.over("salute", idle, false, 2.0, |t, mut p| {
            let up = held(t, 0.0, 0.26, 1.3, 1.52);
            let snap = settle(t, 0.26, 4.0, 9.0);
            let brow = self.palm(
                1,
                self.head() + vec3(0.155, 0.085 + 0.01 * snap, -0.075),
                vec3(-0.86, 0.3, -0.2),
                vec3(0.1, -0.9, -0.4),
                vec3(1.0, -0.15, -0.1),
                -0.07,
            );
            let mut hand = between(&p.hands[1], &brow, up);
            hand.at += vec3(0.12, 0.0, -0.14) * (up * PI).sin();
            p.hands[1] = hand;
            // Stands straight for it.
            p.spine = euler(2.0 * up, 0.0, 0.0) * p.spine;
            p.chest = euler(2.5 * up, 0.0, 0.0) * p.chest;
            p.head = euler(2.0 * up, 0.0, 0.0) * p.head;
            p.hands[0].at += vec3(0.02, -0.01, 0.02) * up;
            p
        })
    }

    fn drink(&self, idle: &Clip) -> Clip {
        self.over("drink", idle, false, 3.0, |t, mut p| {
            let up = held(t, 0.0, 0.6, 2.25, 2.9);
            let tip = held(t, 0.55, 0.95, 1.9, 2.25);
            let gulp = (TAU * 2.2 * (t - 0.95)).sin().max(0.0) * held(t, 0.95, 1.0, 1.8, 1.9);
            let mouth = HandPose {
                at: self.head() + vec3(0.035, -0.1 + 0.05 * tip, -0.165 + 0.015 * tip),
                aim: euler(8.0 + 62.0 * tip, 0.0, 0.0) * euler(0.0, 75.0, 0.0),
                elbow: vec3(0.6, -1.0 + 0.45 * tip, -0.2),
                curl: 0.8,
            };
            let mut hand = between(&p.hands[1], &mouth, up);
            hand.at += vec3(0.05, 0.0, -0.12) * (up * PI).sin();
            p.hands[1] = hand;
            p.chest = euler(3.0 * tip, 0.0, 0.0) * p.chest;
            p.neck = euler(5.0 * tip, 0.0, 0.0) * p.neck;
            p.head = euler(13.0 * tip + 1.5 * gulp, -2.0 * up, 0.0) * p.head;
            p
        })
    }

    /// Bends down, takes something off the ground in front and is up again in the 0.9 s the game gives it.
    fn pickup(&self, idle: &Clip) -> Clip {
        let s = self.s;
        let chest = s.find("chest");
        self.over("pickup", idle, false, 0.9, |t, mut p| {
            let down = held(t, 0.0, 0.36, 0.5, 0.9);
            let grab = ease(t, 0.36, 0.48);
            let stood = p.hands[1];
            p.hips += vec3(0.0, -0.36, 0.14) * down;
            p.hips_rot = euler(-30.0 * down, -5.0 * down, 0.0) * p.hips_rot;
            p.spine = euler(-26.0 * down, -6.0 * down, 0.0) * p.spine;
            p.chest = euler(-18.0 * down, -6.0 * down, 0.0) * p.chest;
            p.neck = euler(8.0 * down, 0.0, 0.0) * p.neck;
            p.head = euler(12.0 * down, 0.0, 0.0) * p.head;
            // Where the chest has got to says where the ground and the other knee are from it.
            let world = s.world(&self.solve(&p));
            let to_chest = Quat::from_mat3a(&world[chest].matrix3).normalize().inverse();
            let knee = Vec3::from(world[s.find("lower_leg_l")].translation) + vec3(-0.02, 0.06, -0.05);
            let rests = self.palm(0, to_chest * (knee - Vec3::from(world[chest].translation)), to_chest * vec3(0.2, -0.7, -0.7), to_chest * vec3(0.0, -0.7, 0.7), vec3(-1.0, 0.3, 0.2), 0.3);
            p.hands[0] = between(&p.hands[0], &rests, down);
            let ground = to_chest * (vec3(0.14, 0.08, -0.44) - Vec3::from(world[chest].translation));
            let reach = self.palm(1, ground, to_chest * vec3(0.0, -0.75, -0.65), to_chest * vec3(0.0, -0.65, 0.75), vec3(1.0, 0.2, 0.3), 0.2 + 0.6 * grab);
            let mut hand = between(&stood, &reach, down);
            hand.curl = stood.curl + (0.2 + 0.6 * grab - stood.curl) * ease(t, 0.0, 0.3);
            p.hands[1] = hand;
            p
        })
    }

    /// Asleep on the ground, from how the library lies in a bed: a knee up, an arm beside the body, the head to one side.
    pub fn sleep_ground(&self, lay: &[Key]) -> Clip {
        let s = self.s;
        let world = s.world(lay);
        let at = |n: &str| Vec3::from(world[s.find(n)].translation);
        let flat = |v: Vec3| vec3(v.x, 0.0, v.z);
        // From the head to the feet, over the ground
        let along = flat((at("foot_l") + at("foot_r")) * 0.5 - at("head")).normalize();
        let foot = s.find("foot_r");
        let stands = Quat::from_mat3a(&s.world(&s.bind())[foot].matrix3).normalize();
        let hip = at("upper_leg_r");
        let mut still = self.pose_of(lay);
        let out = at("foot_r") - at("foot_l");
        let ankle = vec3(hip.x, self.bind[foot].y, hip.z) + along * 0.42 + flat(out).normalize_or_zero() * 0.05;
        still.feet[1] = FootPose { at: ankle - self.bind[foot], rot: Quat::from_rotation_arc(Vec3::NEG_Z, along) * stands, toe: 0.0 };
        still.knee = [0.0; 2];
        // In the chest's frame the head is up and the sky in front.
        still.hands[1] = self.palm(1, self.shoulder(1) + vec3(0.13, -0.5, -0.05), vec3(0.1, -1.0, 0.0), vec3(0.0, 0.0, 1.0), vec3(1.0, 0.0, -0.2), 0.15);
        still.head = euler(0.0, 16.0, 0.0) * still.head;
        self.frames("sleep_ground", true, 120, |phase| {
            let breath = (phase * TAU).sin();
            let mut p = still;
            p.spine = euler(-0.5 * breath, 0.0, 0.0) * p.spine;
            p.chest = euler(1.3 * breath, 0.0, 0.0) * p.chest;
            p.neck = euler(-0.4 * breath, 0.0, 0.0) * p.neck;
            p
        })
    }

    /// The same steps with the feet held to the ground: while a foot is down it goes back at `speed` m/s
    /// (negative: forwards, for going backwards) and nowhere else, and in the air it makes up for it.
    pub fn lock_feet(&self, clip: &Clip, speed: f32) -> Clip {
        let s = self.s;
        let n = clip.frames.len();
        let mut poses: Vec<Pose> = clip.frames.iter().map(|k| self.pose_of(k)).collect();
        let world: Vec<Vec<Vec3>> = clip.frames.iter().map(|f| s.world(f).iter().map(|m| Vec3::from(m.translation)).collect()).collect();
        let low = |b: usize| world.iter().map(|w| w[b].y).fold(f32::INFINITY, f32::min);
        let sides = [("foot_l", "toe_l"), ("foot_r", "toe_r")].map(|(f, t)| (s.find(f), s.find(t)));
        // As retarget::planted sees it: heel and toes down, or the toes alone where no heel comes down
        let down = |flat: bool| sides.map(|(foot, toe)| world.iter().map(|w| (!flat || w[foot].y < low(foot) + 0.012) && w[toe].y < low(toe) + 0.012).collect::<Vec<bool>>());
        let stays = |on: &[Vec<bool>; 2]| on.iter().map(|o| (0..n).filter(|f| o[*f] && o[(f + 1) % n]).count()).sum::<usize>();
        let mut on = down(true);
        if stays(&on) < 4 {
            on = down(false);
        }
        for (i, on) in on.iter().enumerate() {
            let Some(start) = (0..n).find(|f| !on[*f] && on[(f + 1) % n]) else { continue };
            // The toes are what stays where it is; the ankle goes over them
            let at: Vec<Vec3> = world.iter().map(|w| w[sides[i].1]).collect();
            let mut shift = vec![Vec3::ZERO; n];
            // Stays on the ground, each with where it ends
            let mut runs: Vec<(usize, usize)> = Vec::new();
            let mut k = 1;
            while k <= n {
                if on[(start + k) % n] {
                    let len = (0..n).take_while(|j| on[(start + k + j) % n]).count();
                    runs.push((start + k, len));
                    k += len;
                } else {
                    k += 1;
                }
            }
            for &(first, len) in &runs {
                let mid = first + len / 2;
                for j in 0..len {
                    let f = (first + j) % n;
                    let want = at[mid % n] + vec3(0.0, 0.0, speed * (first + j) as f32 / FPS - speed * mid as f32 / FPS);
                    shift[f] = vec3(want.x - at[f].x, 0.0, want.z - at[f].z);
                }
            }
            for (r, &(first, len)) in runs.iter().enumerate() {
                let (next, _) = runs[(r + 1) % runs.len()];
                let (from, to) = (first + len - 1, if next > first { next } else { next + n });
                for g in from + 1..to {
                    let u = ease((g - from) as f32 / (to - from) as f32, 0.0, 1.0);
                    shift[g % n] = shift[from % n].lerp(shift[to % n], u);
                }
            }
            for (p, d) in poses.iter_mut().zip(&shift) {
                p.feet[i].at += *d;
            }
        }
        self.twist.set([0.0; 2]);
        Clip { name: clip.name.clone(), looped: clip.looped, frames: poses.iter().map(|p| self.solve(p)).collect() }
    }

    /// Steps to the side without the feet crossing: the leading foot steps out, the other closes.
    /// `sign` -1 goes to the body's left.
    pub fn side_step(&self, name: &str, sign: f32, speed: f32) -> Clip {
        // Feet that never pass each other only get so far in a step, so the steps are quick.
        let (wide, reach, start) = (0.2, 0.15, self.rest());
        let count = 2 * (reach / (0.58 * speed) * FPS).round() as usize;
        // Feet leave and meet the ground on a frame
        let swing = (0.42 * count as f32).round() / count as f32;
        self.frames(name, true, count, |phase| {
            let mut p = start;
            let lead = if sign < 0.0 { 0 } else { 1 };
            let mut weight = 0.0;
            for (i, late) in [(lead, 0.0), (1 - lead, 0.5)] {
                let u = (phase - late).rem_euclid(1.0);
                let out = if i == 0 { -wide } else { wide };
                let (along, lift) = if u < swing {
                    let f = ease(u / swing, 0.0, 1.0);
                    (2.0 * f - 1.0, (u / swing * PI).sin().powf(0.6))
                } else {
                    (1.0 - 2.0 * (u - swing) / (1.0 - swing), 0.0)
                };
                p.feet[i].at += vec3(out + sign * reach * along, 0.075 * lift, 0.0);
                p.feet[i].toe = -14.0 * lift;
                // The foot in the air carries nothing.
                weight += if i == lead { -lift } else { lift };
            }
            let bob = (2.0 * TAU * (phase - 0.08)).cos();
            p.hips += vec3(sign * 0.028 * weight, -0.06 + 0.014 * bob, 0.0);
            p.hips_rot = euler(-2.0, 0.0, -sign * 2.5 - 1.5 * weight * sign) * p.hips_rot;
            p.chest = euler(0.0, 0.0, sign * 2.0 + 1.5 * weight * sign) * p.chest;
            for (i, h) in p.hands.iter_mut().enumerate() {
                let s = if i == 0 { -1.0 } else { 1.0 };
                h.at += vec3(0.0, 0.02 + 0.012 * bob, -0.03) + vec3(0.0, 0.0, s * sign * 0.025 * weight);
            }
            p.knees += 0.1;
            p
        })
    }

    /// Sits on the ground, knees up and the arms lying on them.
    pub fn sit_ground(&self) -> Clip {
        let seat = self.ground_seat();
        self.frames("sit_ground", true, 90, |phase| {
            let breath = (phase * TAU).sin();
            let mut p = seat;
            p.chest = euler(0.9 * breath, 0.0, 0.0) * p.chest;
            p.head = euler(-0.5 * breath, 1.5 * (phase * TAU * 0.5).sin(), 0.0) * p.head;
            p
        })
    }

    /// Sitting on the ground, the knees up and the arms on them.
    fn ground_seat(&self) -> Pose {
        let s = self.s;
        let find = |n: &str| s.find(n);
        let mut seat = self.rest();
        seat.hips = vec3(0.0, 0.105 - self.bind[find("hips")].y, 0.14);
        seat.hips_rot = euler(14.0, 0.0, 0.0);
        seat.spine = euler(-24.0, 0.0, 0.0);
        seat.chest = euler(-14.0, 0.0, 0.0);
        seat.neck = euler(8.0, 0.0, 0.0);
        seat.head = euler(14.0, 0.0, 0.0);
        seat.knees = 0.1;
        seat.knee = [0.0; 2];
        for (i, f) in seat.feet.iter_mut().enumerate() {
            let side = if i == 0 { -1.0 } else { 1.0 };
            *f = FootPose { at: vec3(side * 0.07, 0.0, -0.3), rot: euler(0.0, -side * 8.0, 0.0), toe: 0.0 };
        }
        // The hands go where the knees turn out to be.
        let world = s.world(&self.solve(&seat));
        let chest = find("chest");
        let to_chest = Quat::from_mat3a(&world[chest].matrix3).normalize().inverse();
        let at = |b: usize| Vec3::from(world[b].translation);
        for (i, side) in ["l", "r"].iter().enumerate() {
            let knee = at(find(&format!("lower_leg_{side}")));
            let out = if i == 0 { -1.0 } else { 1.0 };
            // The forearms lie across the knees, the hands hang before the shins.
            let lies = to_chest * (knee + vec3(-out * 0.03, 0.03, -0.2) - at(chest));
            seat.hands[i] = self.palm(i, lies, to_chest * vec3(-out * 0.45, -0.25, -1.0), to_chest * vec3(0.0, -1.0, 0.2), vec3(out, -0.6, 0.1), 0.18);
        }
        seat
    }

    /// Hand `i` of a pose with its palm on a place of the body's own space; the elbow as the chest sees it.
    fn hand_on(&self, p: &Pose, i: usize, at: Vec3, fingers: Vec3, palm: Vec3, elbow: Vec3, curl: f32) -> HandPose {
        let s = self.s;
        let world = s.world(&self.solve(p));
        let chest = s.find("chest");
        let to_chest = Quat::from_mat3a(&world[chest].matrix3).normalize().inverse();
        self.palm(i, to_chest * (at - Vec3::from(world[chest].translation)), to_chest * fingers, to_chest * palm, elbow, curl)
    }

    /// Down on the heels, leaning forwards: what is between standing and anything on the ground.
    fn squat(&self) -> Pose {
        let mut p = self.rest();
        p.hips = vec3(0.0, 0.42 - self.bind[self.s.find("hips")].y, 0.07);
        p.hips_rot = euler(-28.0, 0.0, 0.0);
        p.spine = euler(-16.0, 0.0, 0.0);
        p.chest = euler(-8.0, 0.0, 0.0);
        p.neck = euler(12.0, 0.0, 0.0);
        p.head = euler(20.0, 0.0, 0.0);
        p.knees = 0.32;
        for h in &mut p.hands {
            h.at += vec3(0.0, 0.12, -0.2);
        }
        p
    }

    /// Sitting down on the ground and getting up from it: through the squat, a hand behind takes the weight.
    pub fn sit_ground_moves(&self) -> [Clip; 2] {
        let (stand, squat, seat) = (self.rest(), self.squat(), self.ground_seat());
        let propped = |f: f32| {
            let mut p = squat.mix(&seat, f);
            p.hands[1] = self.hand_on(&p, 1, vec3(0.27, 0.03, 0.46), vec3(0.5, 0.0, 1.0), Vec3::NEG_Y, vec3(1.0, 0.2, 0.9), 0.05);
            p
        };
        [
            self.keyed("sit_ground_in", &[(0.0, stand), (0.5, squat), (0.85, propped(0.7)), (1.2, seat)]),
            self.keyed("sit_ground_out", &[(0.0, seat), (0.32, propped(0.75)), (0.72, squat), (1.2, stand)]),
        ]
    }

    /// Into a bed from beside it and out of it again: he sits down on its edge with the back to it, swings the legs up to
    /// his left and lies down as `lay` lies. The clips' own place is where he stands beside the bed. `height`: what he lies
    /// on above the floor, `half`: half the width of the bed.
    pub fn bed_moves(&self, names: [&str; 3], lay: &[Key], height: f32, half: f32) -> [Clip; 3] {
        let s = self.s;
        let find = |n: &str| s.find(n);
        let low = height < 0.3;
        let stand = self.rest();
        let hips = self.bind[find("hips")];
        let middle = half + 0.15;
        let pick = |high: f32, on_ground: f32| if low { on_ground } else { high };
        let mut seat = stand;
        seat.hips = vec3(0.0, height + 0.1 - hips.y, 0.28);
        seat.hips_rot = euler(pick(4.0, 14.0), 0.0, 0.0);
        seat.spine = euler(pick(-8.0, -24.0), 0.0, 0.0);
        seat.chest = euler(pick(-4.0, -14.0), 0.0, 0.0);
        seat.neck = euler(pick(2.0, 8.0), 0.0, 0.0);
        seat.head = euler(pick(6.0, 14.0), 0.0, 0.0);
        seat.knees = 0.1;
        seat.knee = [0.0; 2];
        for (i, f) in seat.feet.iter_mut().enumerate() {
            let side = if i == 0 { -1.0 } else { 1.0 };
            *f = FootPose { at: vec3(side * 0.06, 0.0, 0.28 - pick(0.4, 0.5)), rot: euler(0.0, -side * 8.0, 0.0), toe: 0.0 };
        }
        // The hands beside him on what he sits on
        let rests = |p: &Pose, i: usize, x: f32, z: f32| {
            let out = if i == 0 { -1.0 } else { 1.0 };
            self.hand_on(p, i, vec3(x, height + 0.035, z), vec3(out * 0.4, 0.0, -1.0), Vec3::NEG_Y, vec3(out, 0.1, 0.9), 0.08)
        };
        seat.hands = [rests(&seat, 0, -0.25, 0.36), rests(&seat, 1, 0.25, 0.36)];
        // On the way down the body leans forwards
        let mut down = if low { self.squat() } else { stand.mix(&seat, 0.5) };
        if low {
            down.hips.z += 0.08;
        } else {
            down.hips_rot = euler(-20.0, 0.0, 0.0);
            down.spine = euler(-14.0, 0.0, 0.0);
            down.head = euler(14.0, 0.0, 0.0);
            for h in &mut down.hands {
                h.at += vec3(0.0, 0.05, -0.1);
            }
        }
        // Lying, turned so that the feet are to his left and the hips in the middle of the bed
        let lies = self.pose_of(lay);
        let world = s.world(lay);
        let at = |n: &str| Vec3::from(world[find(n)].translation);
        let flat = |v: Vec3| vec3(v.x, 0.0, v.z);
        let turn = Quat::from_rotation_arc(flat((at("foot_l") + at("foot_r")) * 0.5 - at("head")).normalize(), Vec3::NEG_X);
        let (was, now) = (hips + lies.hips, vec3(0.0, hips.y + lies.hips.y + height, middle));
        let mut lie = lies;
        lie.hips = now - hips;
        lie.hips_rot = turn * lies.hips_rot;
        for (i, side) in ["l", "r"].iter().enumerate() {
            let ankle = self.bind[find(&format!("foot_{side}"))];
            lie.feet[i].at = turn * (ankle + lies.feet[i].at - was) + now - ankle;
            lie.feet[i].rot = turn * lies.feet[i].rot;
        }
        // Half way the legs are over the edge, the arm on the side of the head props him up
        let mut swing = seat.mix(&lie, 0.5);
        for (i, side) in ["l", "r"].iter().enumerate() {
            swing.feet[i].at.y = height + 0.26 - self.bind[find(&format!("foot_{side}"))].y;
        }
        swing.hips.y += 0.02;
        swing.hands[1] = self.hand_on(&swing, 1, vec3(0.46, height + 0.035, middle - 0.12), vec3(1.0, 0.0, -0.4), Vec3::NEG_Y, vec3(0.6, 0.2, 1.0), 0.08);
        // Who jumps up throws himself forwards off the edge
        let mut off = down;
        off.hips += vec3(0.0, 0.04, -0.1);
        off.hips_rot = euler(-8.0, 0.0, 0.0) * off.hips_rot;
        off.chest = euler(-8.0, 0.0, 0.0) * off.chest;
        off.head = euler(10.0, 0.0, 0.0) * off.head;
        [
            self.keyed(names[0], &[(0.0, stand), (0.5, down), (0.95, seat), (1.08, seat), (1.7, swing), (2.3, lie)]),
            self.keyed(names[1], &[(0.0, lie), (0.65, swing), (1.25, seat), (1.38, seat), (1.82, down), (2.3, stand)]),
            // In a hurry: one move, no sitting, and up into the first step
            self.keyed(names[2], &[(0.0, lie), (0.36, swing), (0.7, seat.mix(&down, 0.35)), (0.96, off), (1.25, stand)]),
        ]
    }

    /// A nod: one clear one, a smaller one after it.
    fn nod(&self, idle: &Clip) -> Clip {
        self.over("yes", idle, false, 1.5, |t, mut p| {
            let down = held(t, 0.1, 0.32, 0.36, 0.62) + 0.55 * held(t, 0.68, 0.86, 0.9, 1.15);
            let back = 0.2 * held(t, 0.0, 0.12, 0.14, 0.3);
            p.chest = euler(-1.5 * down, 0.0, 0.0) * p.chest;
            p.neck = euler(-6.0 * (down - back), 0.0, 0.0) * p.neck;
            p.head = euler(-11.0 * (down - back), 0.0, 0.0) * p.head;
            p
        })
    }

    /// The head is shaken, each turn a little smaller than the one before.
    fn shake(&self, idle: &Clip) -> Clip {
        self.over("no", idle, false, 1.9, |t, mut p| {
            let on = held(t, 0.1, 0.3, 1.3, 1.75);
            let turn = (TAU * 1.45 * (t - 0.1)).sin() * on * (1.0 - 0.3 * ease(t, 0.4, 1.6));
            p.chest = euler(0.0, 2.0 * turn, 0.0) * p.chest;
            p.neck = euler(-2.0 * on, 9.0 * turn, 0.0) * p.neck;
            p.head = euler(-2.0 * on, 15.0 * turn, -2.0 * turn) * p.head;
            p
        })
    }

    /// Two bites of something in the right hand, chewed with the hand waiting before the chest.
    fn eat(&self, idle: &Clip) -> Clip {
        self.over("eat", idle, false, 3.4, |t, mut p| {
            let up = held(t, 0.0, 0.5, 2.75, 3.4);
            let bite = held(t, 0.2, 0.58, 0.82, 1.2) + held(t, 1.55, 1.9, 2.1, 2.5);
            let chew = (TAU * 2.4 * t).sin().max(0.0) * (held(t, 0.85, 0.95, 1.5, 1.6) + held(t, 2.12, 2.2, 3.0, 3.2));
            let wait = HandPose { at: self.head() + vec3(0.09, -0.34, -0.23), aim: euler(-12.0, 0.0, 0.0) * euler(0.0, 62.0, 0.0), elbow: vec3(0.6, -1.0, -0.1), curl: 0.75 };
            let mouth = HandPose { at: self.head() + vec3(0.025, -0.105, -0.16), aim: euler(24.0, 0.0, 0.0) * euler(0.0, 78.0, 0.0), elbow: vec3(0.7, -0.75, -0.2), curl: 0.75 };
            let mut hand = between(&p.hands[1], &between(&wait, &mouth, bite), up);
            hand.at += vec3(0.05, 0.0, -0.1) * (up * PI).sin();
            p.hands[1] = hand;
            p.neck = euler(-3.0 * bite, 0.0, 0.0) * p.neck;
            p.head = euler(-6.0 * bite + 1.6 * chew, -3.0 * up, 0.0) * p.head;
            p
        })
    }

    /// Hands busy on a bench in front.
    fn work(&self, idle: &Clip) -> Clip {
        let a = self.arm;
        let length = idle.frames.len() as f32 / FPS;
        self.over("work", idle, true, length, |t, mut p| {
            let u = t / length;
            // Three taps, then a look at it
            let tap = |at: f32| held(u, at - 0.09, at - 0.03, at - 0.025, at);
            let lift = tap(0.14) + 0.8 * tap(0.3) + 1.1 * tap(0.5);
            let reach = held(u, 0.58, 0.72, 0.8, 0.95);
            let right = self.palm(
                1,
                vec3(a * (0.2 + 0.3 * reach), a * (-0.06 + 0.22 * lift), -a * (0.88 - 0.12 * reach)),
                vec3(-0.25, -0.25 + 0.5 * lift, -1.0),
                vec3(-1.0, 0.0, 0.1),
                vec3(1.0, -0.6, 0.3),
                0.9,
            );
            let left = self.palm(
                0,
                vec3(-a * 0.24 + 0.008 * (u * TAU).sin(), -a * 0.16, -a * 0.86),
                vec3(0.35, -0.1, -0.95),
                vec3(0.1, -1.0, 0.0),
                vec3(-1.0, -0.8, 0.3),
                0.45,
            );
            p.hands = [left, right];
            p.hips += vec3(0.008 * (u * TAU).sin(), -0.01, 0.03);
            p.spine = euler(-5.0, 2.0 * reach, 0.0) * p.spine;
            p.chest = euler(-4.0 - 1.5 * lift, -3.0 * reach, 0.0) * p.chest;
            p.neck = euler(-7.0, 0.0, 0.0) * p.neck;
            p.head = euler(-11.0 + 2.0 * lift, -10.0 * reach, 0.0) * p.head;
            p
        })
    }

    /// Steps on the spot while the game turns the body, `sign` 1 to the left. A round of it is
    /// made for a quarter turn.
    fn turn(&self, name: &str, sign: f32) -> Clip {
        let base = self.rest();
        let count = (TURN_SECONDS * FPS).round() as usize;
        self.frames(name, true, count, |phase| {
            let mut p = base;
            for i in 0..2 {
                let side = if i == 0 { -1.0 } else { 1.0 };
                // The foot on the inside of the turn goes first.
                let at = (phase + if (side < 0.0) == (sign > 0.0) { 0.0 } else { 0.5 }).fract();
                let planted = 0.6;
                let (angle, lift) = if at < planted {
                    (0.5 - at / planted, 0.0)
                } else {
                    let u = (at - planted) / (1.0 - planted);
                    (ease(u, 0.0, 1.0) - 0.5, (u * PI).sin().powi(2))
                };
                // The ground turns away under a planted foot.
                let turn = Quat::from_rotation_y(sign * angle * planted * TURN_DEGREES.to_radians());
                let rest = self.bind[self.s.find(if i == 0 { "foot_l" } else { "foot_r" })];
                let ankle = rest + base.feet[i].at;
                p.feet[i].at = turn * vec3(ankle.x, 0.0, ankle.z) + vec3(0.0, ankle.y + 0.045 * lift, 0.0) - rest;
                p.feet[i].rot = turn * euler(-9.0 * lift, 0.0, 0.0) * base.feet[i].rot;
                p.hips += vec3(-side * 0.014 * lift, -0.006 * lift, 0.0);
            }
            let lead = (phase * TAU * 2.0).sin();
            p.hips_rot = euler(0.0, sign * 1.5 * lead, 0.0) * p.hips_rot;
            p.chest = euler(0.0, sign * (4.0 + 1.5 * lead), 0.0) * p.chest;
            p.head = euler(0.0, sign * 7.0, 0.0) * p.head;
            p
        })
    }

    /// Thrust with the right hand.
    fn stab(&self) -> Clip {
        let (start, a) = (self.rest(), self.arm);
        let mut back = start;
        back.hands[1] = self.palm(1, self.shoulder(1) + vec3(0.07, -a * 0.6, a * 0.2), vec3(0.0, 0.0, -1.0), vec3(-1.0, 0.0, 0.0), vec3(0.5, 0.0, 1.0), 1.0);
        back.hands[0] = self.palm(0, self.shoulder(0) + vec3(0.02, -a * 0.35, -a * 0.6), vec3(0.3, 0.3, -1.0), vec3(1.0, 0.0, 0.0), vec3(-1.0, -0.8, 0.0), 0.4);
        back.hips += vec3(0.0, -0.03, 0.03);
        back.spine = euler(0.0, -8.0, 0.0) * back.spine;
        back.chest = euler(2.0, -16.0, 0.0) * back.chest;
        back.head = euler(0.0, 18.0, 0.0) * back.head;
        let mut out = start;
        out.hands[1] = self.palm(1, self.shoulder(1) + vec3(-a * 0.25, a * 0.02, -(a + 0.05)), vec3(-0.1, 0.05, -1.0), vec3(-1.0, 0.0, 0.0), vec3(0.6, -1.0, 0.0), 1.0);
        out.hands[0] = start.hands[0];
        out.hands[0].at += vec3(-0.05, 0.05, 0.12);
        out.hips += vec3(0.0, -0.06, -0.09);
        out.spine = euler(-5.0, 9.0, 0.0) * out.spine;
        out.chest = euler(-3.0, 20.0, 0.0) * out.chest;
        out.head = euler(9.0, -22.0, 0.0) * out.head;
        for (p, step) in [(&mut back, 0.4), (&mut out, 1.0)] {
            p.feet[0].at += vec3(0.0, 0.0, -0.2 * step);
            p.feet[1].at += vec3(0.01, 0.0, 0.1 * step);
        }
        let mut over = out;
        over.hands[1].at.z -= 0.03;
        over.hips.z -= 0.015;
        self.keyed("stab", &[(0.0, start), (0.12, back), (0.22, over), (0.3, out), (0.36, out), (0.62, start)])
    }

    /// A cut with one hand from over the shoulder down across the body, with a short step into it.
    fn slash(&self) -> Clip {
        let (start, a) = (self.rest(), self.arm);
        let mut back = start;
        back.hands[1] = self.palm(1, self.shoulder(1) + vec3(0.1, a * 0.38, a * 0.12), vec3(0.2, 1.0, 0.4), vec3(-1.0, 0.0, 0.0), vec3(1.0, -0.4, 0.2), 1.0);
        back.hands[0] = start.hands[0];
        back.hands[0].at += vec3(-0.03, 0.1, -0.12);
        back.hips += vec3(0.0, -0.02, 0.03);
        back.spine = euler(3.0, -10.0, 0.0) * back.spine;
        back.chest = euler(4.0, -20.0, 0.0) * back.chest;
        back.head = euler(0.0, 24.0, 0.0) * back.head;
        let mut hit = start;
        hit.hands[1] = self.palm(1, self.shoulder(1) + vec3(-a * 0.3, -a * 0.08, -a * 0.95), vec3(-0.3, -0.25, -1.0), vec3(-0.7, -0.7, 0.0), vec3(0.6, -1.0, 0.0), 1.0);
        hit.hands[0] = start.hands[0];
        hit.hands[0].at += vec3(-0.06, 0.04, 0.08);
        hit.hips += vec3(0.0, -0.05, -0.05);
        hit.spine = euler(-6.0, 6.0, 0.0) * hit.spine;
        hit.chest = euler(-6.0, 14.0, 0.0) * hit.chest;
        hit.head = euler(6.0, -16.0, 0.0) * hit.head;
        let mut through = hit;
        through.hands[1] = self.palm(1, self.shoulder(1) + vec3(-a * 0.8, -a * 0.72, -a * 0.3), vec3(-1.0, -0.6, -0.1), vec3(-0.3, -1.0, 0.3), vec3(0.3, -1.0, 0.4), 1.0);
        through.hips += vec3(0.0, -0.02, -0.01);
        through.spine = euler(-9.0, 12.0, 0.0) * start.spine;
        through.chest = euler(-8.0, 26.0, 0.0) * start.chest;
        through.head = euler(8.0, -28.0, 0.0) * start.head;
        for (p, step) in [(&mut back, 0.3), (&mut hit, 1.0), (&mut through, 1.0)] {
            p.feet[0].at += vec3(0.0, 0.0, -0.17 * step);
            p.feet[1].at += vec3(0.01, 0.0, 0.07 * step);
        }
        self.keyed("swing_1h_1", &[(0.0, start), (0.14, back), (0.18, back), (0.26, hit), (0.33, through), (0.42, through), (0.8, start)])
    }

    /// Forearms up in front of the head, and a blow taken on them.
    fn guard(&self) -> Clip {
        let (start, head) = (self.rest(), self.head());
        let mut up = start;
        up.hands[1] = self.palm(1, head + vec3(0.09, -0.03, -0.25), vec3(0.0, 1.0, -0.15), vec3(-0.3, 0.0, 1.0), vec3(0.5, -1.0, 0.1), 1.0);
        up.hands[0] = self.palm(0, head + vec3(-0.1, -0.12, -0.2), vec3(0.0, 1.0, -0.15), vec3(0.3, 0.0, 1.0), vec3(-0.5, -1.0, 0.1), 1.0);
        up.hips += vec3(0.0, -0.07, 0.04);
        up.spine = euler(-7.0, 4.0, 0.0) * up.spine;
        up.chest = euler(-8.0, 6.0, 0.0) * up.chest;
        up.head = euler(6.0, -8.0, 0.0) * up.head;
        up.feet[0].at += vec3(-0.02, 0.0, -0.15);
        up.feet[1].at += vec3(0.03, 0.0, 0.11);
        let mut struck = up;
        struck.hips += vec3(0.0, -0.03, 0.05);
        struck.chest = euler(4.0, 0.0, 0.0) * struck.chest;
        for h in &mut struck.hands {
            h.at += vec3(0.0, -0.02, 0.06);
        }
        self.keyed("block", &[(0.0, start), (0.17, up), (0.42, up), (0.48, struck), (0.66, up), (0.85, up), (1.2, start)])
    }

    /// Both hands on a haft that points along `tool` from the fists: the right one at `at`, the left
    /// one `along` from it, the palms facing each other and turned up by `roll`.
    fn both(&self, at: Vec3, tool: Vec3, along: Vec3, roll: f32, elbow: Vec3) -> [HandPose; 2] {
        let (left, right) = (vec3(1.0, roll, 0.0), vec3(-1.0, -roll, 0.0));
        [
            self.palm(0, at + along, tool.cross(left), left, elbow * vec3(-1.0, 1.0, 1.0), 1.0),
            self.palm(1, at, right.cross(tool), right, elbow, 1.0),
        ]
    }

    /// Both hands swing something across from the right shoulder to the left hip.
    fn sweep(&self) -> Clip {
        let (start, a) = (self.rest(), self.arm);
        let mut wound = start;
        wound.hands = self.both(self.shoulder(1) + vec3(0.07, 0.05, -a * 0.42), vec3(0.3, 0.75, 0.55), vec3(-0.06, -0.1, -0.02), 0.0, vec3(1.0, -0.5, 0.3));
        wound.hips += vec3(0.02, -0.03, 0.03);
        wound.hips_rot = euler(0.0, -9.0, 0.0) * wound.hips_rot;
        wound.spine = euler(2.0, -12.0, 0.0) * wound.spine;
        wound.chest = euler(3.0, -20.0, 0.0) * wound.chest;
        wound.head = euler(0.0, 26.0, 0.0) * wound.head;
        let mut swept = start;
        swept.hands = self.both(vec3(-a * 0.3, -a * 0.25, -a * 0.9), vec3(-0.6, 0.1, -0.8), vec3(0.03, -0.09, 0.06), 0.5, vec3(1.0, -0.5, 0.3));
        swept.hips += vec3(-0.02, -0.08, -0.05);
        swept.hips_rot = euler(-4.0, 10.0, 0.0) * swept.hips_rot;
        swept.spine = euler(-8.0, 12.0, 0.0) * swept.spine;
        swept.chest = euler(-6.0, 22.0, 0.0) * swept.chest;
        swept.head = euler(6.0, -26.0, 0.0) * swept.head;
        for p in [&mut wound, &mut swept] {
            p.feet[0].at += vec3(-0.03, 0.0, -0.16);
            p.feet[1].at += vec3(0.03, 0.0, 0.1);
        }
        let mut through = swept;
        through.hands = self.both(vec3(-a * 0.6, -a * 0.2, -a * 0.7), vec3(-0.9, 0.2, -0.3), vec3(0.05, -0.09, 0.04), 0.7, vec3(1.0, -0.5, 0.3));
        through.chest = euler(-5.0, 30.0, 0.0) * start.chest;
        self.keyed("swing_2h_1", &[(0.0, start), (0.22, wound), (0.28, wound), (0.4, swept), (0.48, through), (0.58, through), (0.98, start)])
    }

    /// Both hands bring something down from over the head.
    fn smash(&self) -> Clip {
        let (start, a, head) = (self.rest(), self.arm, self.head());
        let mut high = start;
        high.hands = self.both(head + vec3(0.04, 0.26, 0.02), vec3(0.0, 0.5, 0.85), vec3(-0.04, -0.07, -0.02), 0.0, vec3(0.75, 0.15, -0.65));
        high.hips += vec3(0.0, 0.0, -0.03);
        high.spine = euler(6.0, 0.0, 0.0) * high.spine;
        high.chest = euler(9.0, -4.0, 0.0) * high.chest;
        high.head = euler(-6.0, 0.0, 0.0) * high.head;
        let mut down = start;
        down.hands = self.both(vec3(0.03, -a * 0.5, -a * 0.9), vec3(0.0, -0.45, -0.9), vec3(-0.04, -0.03, 0.09), 0.0, vec3(1.0, 0.1, 0.4));
        down.hips += vec3(0.0, -0.13, 0.03);
        down.hips_rot = euler(-8.0, 0.0, 0.0) * down.hips_rot;
        down.spine = euler(-16.0, 2.0, 0.0) * down.spine;
        down.chest = euler(-12.0, 4.0, 0.0) * down.chest;
        down.head = euler(14.0, 0.0, 0.0) * down.head;
        for p in [&mut high, &mut down] {
            p.feet[0].at += vec3(-0.03, 0.0, -0.14);
            p.feet[1].at += vec3(0.03, 0.0, 0.1);
        }
        let mut deep = down;
        deep.hips.y -= 0.03;
        for h in &mut deep.hands {
            h.at.y -= 0.04;
        }
        let seconds = 1.0;
        self.frames("swing_2h_2", false, (seconds * FPS).round() as usize + 1, |f| {
            let t = f * seconds;
            if t < 0.3 {
                // Up in front of the body, not through the shoulders.
                let up = ease(t, 0.0, 0.27);
                let mut p = start.mix(&high, up);
                for h in &mut p.hands {
                    h.at += vec3(0.0, 0.0, -0.3) * (up * PI).sin();
                }
                p
            } else if t < 0.6 {
                let fall = ease(t, 0.3, 0.43);
                let mut p = high.mix(&deep, fall * fall).mix(&down, ease(t, 0.43, 0.52));
                p.hips.y += 0.012 * settle(t, 0.43, 5.0, 9.0);
                p
            } else {
                down.mix(&start, ease(t, 0.6, 1.0))
            }
        })
    }

    /// A blow that throws the body along `push` (x to the right, z backwards).
    fn struck(&self, name: &str, push: Vec3) -> Clip {
        let start = self.rest();
        // The foot on the far side catches it: a step that way and back
        let far = usize::from(push.x > 0.0 || (push.x == 0.0 && push.z < 0.0));
        let jolt = |f: f32, lean: f32, head: f32, step: f32, lift: f32| {
            let mut p = start;
            p.hips += vec3(0.17 * push.x * f, -0.06 * f.abs() - 0.03 * lean.abs(), 0.17 * push.z * f);
            p.hips_rot = euler(5.0 * push.z * lean, -8.0 * push.x * lean, -7.0 * push.x * lean) * p.hips_rot;
            p.spine = euler(15.0 * push.z * lean, 6.0 * push.x * lean, -14.0 * push.x * lean) * p.spine;
            p.chest = euler(18.0 * push.z * lean, 8.0 * push.x * lean, -15.0 * push.x * lean) * p.chest;
            // The head stays behind at first.
            p.neck = euler(-9.0 * push.z * head, 0.0, 8.0 * push.x * head) * p.neck;
            p.head = euler(-18.0 * push.z * head, 0.0, 15.0 * push.x * head) * p.head;
            // So do the arms; the one on the far side goes out for balance
            for (i, s) in [(0, -1.0f32), (1, 1.0)] {
                let out = if i == far && push.x != 0.0 { 0.2 } else { 0.07 };
                p.hands[i].at += (vec3(s * out, 0.1 + out * 0.5, -0.06) - push * 0.16) * lean.max(0.0);
                p.hands[i].curl = p.hands[i].curl.max(0.45);
            }
            p.feet[far].at += vec3(0.3 * push.x * step, lift, 0.3 * push.z * step);
            p.feet[far].toe = 60.0 * lift;
            p
        };
        self.keyed(
            name,
            &[(0.0, start), (0.08, jolt(0.4, 1.0, 1.0, 0.45, 0.07)), (0.22, jolt(1.0, 0.75, -0.4, 1.0, 0.0)), (0.42, jolt(0.8, 0.25, 0.1, 1.0, 0.0)), (0.58, jolt(0.3, -0.06, 0.0, 0.4, 0.05)), (0.73, start)],
        )
    }

    /// Looks around and shifts the weight, twice as long as the plain standing it lies over.
    fn look_around(&self, idle: &Clip) -> Clip {
        let length = 2.0 * idle.frames.len() as f32 / FPS;
        self.over("idle_2", idle, true, length, |t, mut p| {
            let u = t / length;
            let (left, right) = (held(u, 0.1, 0.2, 0.34, 0.44), held(u, 0.5, 0.58, 0.7, 0.82));
            let look = 24.0 * left - 17.0 * right;
            let lean = held(u, 0.38, 0.52, 0.86, 0.98);
            p.hips += vec3(-0.03 * lean, -0.008 * lean, 0.0);
            p.hips_rot = euler(0.0, 0.0, 2.5 * lean) * p.hips_rot;
            p.spine = euler(0.0, look * 0.1, -2.5 * lean) * p.spine;
            p.chest = euler(0.0, look * 0.16, -1.0 * lean) * p.chest;
            p.neck = euler(-2.0 * right, look * 0.3, 0.0) * p.neck;
            p.head = euler(2.0 * left - 3.0 * right, look * 0.44, 1.5 * lean) * p.head;
            p.feet[1].toe += 4.0 * lean;
            p
        })
    }

    /// Rubs the neck and rolls the shoulders.
    fn rub_neck(&self, idle: &Clip) -> Clip {
        let length = 2.0 * idle.frames.len() as f32 / FPS;
        self.over("idle_3", idle, true, length, |t, mut p| {
            let u = t / length;
            let up = held(u, 0.08, 0.22, 0.56, 0.72);
            let rub = (TAU * 1.4 * t).sin() * held(u, 0.22, 0.28, 0.5, 0.56);
            // From the side with the elbow in front: the forearm need not twist for it.
            let neck = self.palm(
                1,
                self.head() + vec3(0.09, -0.07 + 0.016 * rub, 0.04 + 0.012 * rub),
                vec3(-0.25, 0.45, 0.85),
                vec3(-1.0, 0.0, 0.15),
                vec3(0.8, -0.7, -0.5),
                0.3,
            );
            let mut hand = between(&p.hands[1], &neck, up);
            // The elbow comes up last, or the forearm dangles from it on the way.
            hand.elbow = p.hands[1].elbow.lerp(neck.elbow, up * up * up);
            hand.at += vec3(0.12, 0.0, -0.14) * (up * PI).sin();
            p.hands[1] = hand;
            let roll = held(u, 0.74, 0.8, 0.86, 0.94);
            p.shrug = 7.0 * roll;
            p.hips += vec3(0.02 * up, -0.004 * up, 0.0);
            p.chest = euler(-2.0 * up + 2.0 * roll, -3.0 * up, 1.5 * up) * p.chest;
            p.neck = euler(-6.0 * up, 0.0, 0.0) * p.neck;
            p.head = euler(-9.0 * up + 4.0 * roll, 5.0 * up, -6.0 * up + 3.0 * rub * up) * p.head;
            p
        })
    }

    /// Rounds pushed into a long gun one by one.
    fn reload_rounds(&self) -> Clip {
        let ready = self.aiming(0.0, 0.7);
        let count = (2.4 * FPS) as usize + 1;
        self.frames("reload_rounds", false, count, |f| {
            let t = f * 2.4;
            let mut p = ready;
            let turned = held(t, 0.0, 0.25, 2.05, 2.35);
            // Three trips from the belt to the gun
            let trip = |at: f32| held(t, at, at + 0.2, at + 0.26, at + 0.5);
            let belt = (trip(0.25) + trip(0.85) + trip(1.45)).min(1.0);
            let gun = ready.hands[1];
            p.hands[1].aim = gun.aim * euler(0.0, 0.0, -32.0 * turned);
            p.hands[1].at += vec3(0.0, 0.03 * turned, 0.02 * turned);
            let port = HandPose { at: gun.at + gun.aim * vec3(-0.04, -0.01, -0.1), aim: gun.aim * euler(10.0, -40.0, 60.0), elbow: vec3(-0.6, -1.0, 0.1), curl: 0.6 };
            let pouch = HandPose { at: vec3(-0.2, -0.36, -0.06), aim: euler(-60.0, 20.0, 0.0), elbow: vec3(-1.0, 0.0, 0.8), curl: 0.7 };
            p.hands[0] = between(&ready.hands[0], &between(&port, &pouch, belt), turned);
            p.head = euler(-9.0 * turned, -6.0 * turned, 0.0) * p.head;
            p.chest = euler(-3.0 * turned, 0.0, 0.0) * p.chest;
            p
        })
    }

    /// A gun broken open, emptied, fed and snapped shut.
    fn reload_breech(&self) -> Clip {
        let ready = self.aiming(0.0, 0.7);
        let count = (2.1 * FPS) as usize + 1;
        self.frames("reload_breech", false, count, |f| {
            let t = f * 2.1;
            let mut p = ready;
            let open = held(t, 0.0, 0.22, 1.55, 1.72);
            let snap = settle(t, 1.72, 3.5, 8.0);
            let belt = held(t, 0.5, 0.75, 0.85, 1.15);
            let feed = held(t, 0.3, 0.5, 1.4, 1.6);
            let gun = ready.hands[1];
            p.hands[1].aim = gun.aim * euler(-30.0 * open + 5.0 * snap, 0.0, -10.0 * open);
            p.hands[1].at += vec3(0.0, -0.03 * open + 0.012 * snap, 0.03 * open);
            let breech = HandPose { at: p.hands[1].at + gun.aim * vec3(-0.03, 0.05, -0.05), aim: gun.aim * euler(-20.0, -50.0, 70.0), elbow: vec3(-0.6, -1.0, 0.1), curl: 0.6 };
            let pouch = HandPose { at: vec3(-0.2, -0.36, -0.06), aim: euler(-60.0, 20.0, 0.0), elbow: vec3(-1.0, 0.0, 0.8), curl: 0.7 };
            let mut fore = ready.hands[0];
            fore.at += vec3(0.0, -0.07 * open, 0.02 * open);
            p.hands[0] = between(&fore, &between(&breech, &pouch, belt), feed);
            p.head = euler(-10.0 * open, -5.0 * open, 0.0) * p.head;
            p.chest = euler(-3.0 * open + 1.0 * snap, 0.0, 0.0) * p.chest;
            p
        })
    }

    /// What the library has nothing for, on top of its way of standing.
    pub fn extras(&self, idle: &Clip) -> Vec<Clip> {
        let named = |mut c: Clip, name: &str| {
            c.name = name.into();
            c
        };
        vec![
            self.look_around(idle), self.rub_neck(idle),
            self.wave(idle), self.point(idle), self.cheer(idle), self.clap(idle), self.clap_one(idle), self.shrug(idle), self.salute(idle),
            self.drink(idle), self.eat(idle), self.work(idle), self.nod(idle), self.shake(idle), self.pickup(idle),
            self.turn("turn_left", 1.0), self.turn("turn_right", -1.0),
            self.stab(), self.slash(), self.sweep(), self.smash(), self.guard(),
            self.struck("hit_front", vec3(0.0, 0.0, 1.0)), self.struck("hit_back", vec3(0.0, 0.0, -1.0)), self.struck("hit_left", vec3(1.0, 0.0, 0.0)), self.struck("hit_right", vec3(-1.0, 0.0, 0.0)),
            named(self.die(), "die_2"),
            self.reload_rounds(), self.reload_breech(),
        ]
    }
}

/// A round of `turn_left` and `turn_right` and the turn it is made for.
pub const TURN_SECONDS: f32 = 0.8;
pub const TURN_DEGREES: f32 = 90.0;
