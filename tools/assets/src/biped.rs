//! Procedural clips for two-legged characters: poses are described by hands, feet and spine, the
//! limbs follow by inverse kinematics.

use std::f32::consts::{PI, TAU};

use glam::{Quat, Vec3, vec3};

use crate::human::{Hand, Human};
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
    s: &'a Skeleton,
    bind: Vec<Vec3>,
    hands: [Hand; 2],
    style: Style,
    leg: f32,
    arm: f32,
}

impl<'a> Animator<'a> {
    pub fn new(h: &'a Human, style: Style) -> Self {
        let s = &h.skeleton;
        let bind: Vec<Vec3> = s.world(&s.bind()).iter().map(|m| m.translation.into()).collect();
        let at = |n: &str| bind[s.find(n)];
        let leg = at("upper_leg_r").distance(at("lower_leg_r")) + at("lower_leg_r").distance(at("foot_r"));
        let arm = at("upper_arm_r").distance(at("lower_arm_r")) + at("lower_arm_r").distance(at("hand_r"));
        Self { s, hands: [h.hand(false), h.hand(true)], bind, style, leg, arm }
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
        for (name, q) in [("spine", p.spine), ("chest", p.chest), ("neck", p.neck), ("head", p.head)] {
            follow(&mut rot, &mut pos, find(name), q);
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
            rot[shoulder] = Quat::IDENTITY.slerp(give, 0.16) * rot[shoulder];
            follow(&mut rot, &mut pos, ids[0], Quat::IDENTITY);
            let elbow = rot[chest] * pose.elbow;
            let bind = ids.map(|b| self.bind[b]);
            let limb = two_bone(bind, Vec3::Z, pos[ids[0]], wrist, elbow);
            rot[ids[0]] = limb.upper;
            pos[ids[1]] = limb.joint;
            // Half of the wrist's twist belongs to the forearm.
            let axis = (bind[2] - bind[1]).normalize();
            let relative = limb.lower.inverse() * hand_rot;
            let twist = 2.0 * relative.xyz().dot(axis).atan2(relative.w);
            let twist = (twist + PI).rem_euclid(TAU) - PI;
            rot[ids[1]] = limb.lower * Quat::from_axis_angle(axis, twist * 0.55);
            pos[ids[2]] = limb.end;
            rot[ids[2]] = hand_rot;
            let curl = hand.forward.cross(hand.palm).normalize();
            let c = pose.curl;
            follow(&mut rot, &mut pos, bone("fingers_a"), Quat::from_axis_angle(curl, (0.12 + c * 1.1).min(1.3)));
            follow(&mut rot, &mut pos, bone("fingers_b"), Quat::from_axis_angle(curl, 0.2 + c * 1.55));
            let oppose = Quat::from_axis_angle(curl, c * 0.45) * Quat::from_axis_angle(hand.up, if i == 1 { c * 0.25 } else { -c * 0.25 });
            follow(&mut rot, &mut pos, bone("thumb"), oppose);
            follow(&mut rot, &mut pos, bone("grip"), hand.grip);
        }
        for (i, side) in ["l", "r"].iter().enumerate() {
            let bone = |b: &str| find(&format!("{b}_{side}"));
            let ids = [bone("upper_leg"), bone("lower_leg"), bone("foot")];
            let foot = &p.feet[i];
            follow(&mut rot, &mut pos, ids[0], Quat::IDENTITY);
            let ankle = self.bind[ids[2]] + foot.at;
            let out = if i == 0 { -p.knees } else { p.knees };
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
        self.keyed("attack", &[(0.0, start), (0.2, strike(1, 1.0)), (0.36, strike(1, 0.0)), (0.55, strike(0, 1.0)), (0.7, strike(0, 0.0)), (1.0, start)])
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

    /// Poses for the arms-only model: the right grip is upright, the eye would be at head height.
    pub fn first_person(&self) -> Vec<Clip> {
        let chest = self.bind[self.s.find("chest")];
        let eye = vec3(0.0, self.bind[self.s.find("head")].y + 0.09, -0.08) - chest;
        let pose = |both: bool, t: f32| {
            let mut p = self.rest();
            (p.hips, p.hips_rot, p.spine, p.chest) = (Vec3::ZERO, Quat::IDENTITY, Quat::IDENTITY, Quat::IDENTITY);
            let breath = 0.003 * (t * TAU).sin();
            let grip = eye + vec3(0.2, -0.21, -0.42);
            p.hands[1] = HandPose { at: grip, aim: Quat::IDENTITY, elbow: vec3(0.7, -1.0, 0.2), curl: 1.0 };
            p.hands[0] = if both {
                HandPose { at: grip + vec3(-0.012, -0.012, -0.27), aim: euler(6.0, -30.0, 40.0), elbow: vec3(-0.6, -1.0, 0.1), curl: 0.72 }
            } else {
                HandPose { at: eye + vec3(-0.21, -0.29 + breath, -0.36), aim: euler(24.0, -28.0, -12.0), elbow: vec3(-0.7, -1.0, 0.2), curl: 0.62 }
            };
            p
        };
        vec![self.frames("idle", true, 90, |t| pose(false, t)), self.frames("aim", true, 90, |t| pose(true, t))]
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
