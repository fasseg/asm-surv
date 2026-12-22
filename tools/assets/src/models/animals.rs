//! Animals and drones. Bodies are blended ellipsoids turned into a surface, legs follow by
//! inverse kinematics.

use std::collections::BTreeMap;
use std::f32::consts::{PI, TAU};
use std::sync::LazyLock;

use glam::{IVec3, Quat, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::biped::euler;
use crate::mb::{B, MeshData, planar_uv, rx, ry, rz, t};
use crate::noise::fbm;
use crate::rig::{Bone, Clip, FPS, Key, Skeleton, skin_from, two_bone};
use crate::texgen::label;

/// Capsule with a radius at each end, belonging to a bone.
struct Blob {
    bone: usize,
    a: Vec3,
    b: Vec3,
    ra: f32,
    rb: f32,
    /// Squash of x around the axis, for deep chests.
    flat: f32,
}

impl Blob {
    fn distance(&self, p: Vec3) -> f32 {
        let scale = vec3(1.0 / self.flat, 1.0, 1.0);
        let (p, a, b) = ((p - self.a) * scale, Vec3::ZERO, (self.b - self.a) * scale);
        let ab = b - a;
        let f = (p.dot(ab) / ab.length_squared().max(1e-8)).clamp(0.0, 1.0);
        ((p - ab * f).length() - (self.ra + (self.rb - self.ra) * f)) * self.flat.min(1.0)
    }
}

struct Leg {
    /// Bone indices: upper, lower, foot.
    bones: [usize; 3],
    /// Phase of the walk and gallop cycles.
    walk: f32,
    run: f32,
    /// The middle joint points forwards (-1) or backwards (1).
    bend: f32,
    side: f32,
    spread: f32,
}

struct Beast {
    skeleton: Skeleton,
    bind: Vec<Vec3>,
    legs: Vec<Leg>,
    blobs: Vec<Blob>,
    /// Voxel size and blending radius
    cell: f32,
    blend: f32,
}

/// Bone name, parent, position. `_l`/`_r` legs are added by `legs`.
type Joint = (&'static str, &'static str, [f32; 3]);

struct Maker {
    beast: Beast,
}

impl Maker {
    fn new(name: &str, joints: &[Joint], cell: f32, blend: f32) -> Self {
        let mut m = Self {
            beast: Beast {
                skeleton: Skeleton { name: name.into(), bones: Vec::new(), clips: Vec::new() },
                bind: Vec::new(),
                legs: Vec::new(),
                blobs: Vec::new(),
                cell,
                blend,
            },
        };
        for (name, parent, at) in joints {
            m.bone(name, parent, Vec3::from(*at));
        }
        m
    }

    fn bone(&mut self, name: &str, parent: &str, at: Vec3) -> usize {
        let b = &mut self.beast;
        let parent = b.skeleton.bones.iter().position(|b| b.name == parent);
        let pos = parent.map_or(at, |p| at - b.bind[p]);
        b.skeleton.bones.push(Bone { name: name.into(), parent, pos, rot: Quat::IDENTITY });
        b.bind.push(at);
        b.bind.len() - 1
    }

    fn blob(&mut self, bone: &str, a: [f32; 3], b: [f32; 3], ra: f32, rb: f32, flat: f32) -> &mut Self {
        let bone = self.beast.skeleton.find(bone);
        self.beast.blobs.push(Blob { bone, a: a.into(), b: b.into(), ra, rb, flat });
        self
    }

    /// Both legs of a pair. `joints` are hip, knee, ankle and toe tip of the right one,
    /// `radii` the thickness at each.
    fn legs(&mut self, name: &str, parent: &str, joints: [[f32; 3]; 4], radii: [f32; 4], bend: f32, phases: [f32; 4]) -> &mut Self {
        for (i, (s, side)) in [("l", -1.0f32), ("r", 1.0)].iter().enumerate() {
            let at = joints.map(|j| Vec3::from(j) * vec3(*side, 1.0, 1.0));
            let upper = self.bone(&format!("{name}_upper_{s}"), parent, at[0]);
            let lower = self.bone(&format!("{name}_lower_{s}"), &format!("{name}_upper_{s}"), at[1]);
            let foot = self.bone(&format!("{name}_foot_{s}"), &format!("{name}_lower_{s}"), at[2]);
            for (k, bone) in [upper, lower, foot].into_iter().enumerate() {
                self.beast.blobs.push(Blob { bone, a: at[k], b: at[k + 1], ra: radii[k], rb: radii[k + 1], flat: if k == 0 { 0.8 } else { 1.0 } });
            }
            self.beast.legs.push(Leg {
                bones: [upper, lower, foot],
                walk: phases[i],
                run: phases[i + 2],
                bend,
                side: *side,
                spread: 0.0,
            });
        }
        self
    }
}

impl Beast {
    fn field(&self, p: Vec3) -> f32 {
        // Smooth minimum over all blobs, limited to related neighbours by distance only.
        let k = self.blend;
        let mut d = f32::INFINITY;
        for b in &self.blobs {
            let e = b.distance(p);
            let h = (k - (d - e).abs()).max(0.0) / k;
            d = if d.is_finite() { d.min(e) - h * h * k * 0.25 } else { e };
        }
        d
    }

    fn weights(&self, p: Vec3) -> Vec<(usize, f32)> {
        let mut near: BTreeMap<usize, f32> = BTreeMap::new();
        for b in &self.blobs {
            let d = b.distance(p);
            let e = near.entry(b.bone).or_insert(f32::INFINITY);
            *e = e.min(d);
        }
        let best = near.values().copied().fold(f32::INFINITY, f32::min);
        let mut w: Vec<(usize, f32)> = near
            .into_iter()
            .map(|(bone, d)| (bone, (1.0 - (d - best) / (self.blend * 1.1)).max(0.0).powi(2)))
            .filter(|w| w.1 > 0.01)
            .collect();
        w.sort_by_key(|w| w.0);
        w
    }

    /// Surface nets over the distance field; vertices carry skin weights and box-projected uvs.
    fn surface(&self, bumps: &(dyn Fn(Vec3) -> f32 + Sync)) -> MeshData {
        let grow = Vec3::splat(self.blend + self.cell * 2.0);
        let (lo, hi) = self.blobs.iter().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), b| {
            let r = Vec3::splat(b.ra.max(b.rb));
            (lo.min(b.a.min(b.b) - r), hi.max(b.a.max(b.b) + r))
        });
        let (lo, hi) = (lo - grow, hi + grow);
        let n = ((hi - lo) / self.cell).ceil().as_ivec3() + 1;
        let at = |i: IVec3| lo + i.as_vec3() * self.cell;
        let index = |i: IVec3| (i.z * n.y * n.x + i.y * n.x + i.x) as usize;
        let field = |p: Vec3| self.field(p) - bumps(p);
        let values: Vec<f32> = (0..n.z)
            .into_par_iter()
            .flat_map_iter(|z| {
                (0..n.y).flat_map(move |y| (0..n.x).map(move |x| IVec3::new(x, y, z))).map(|i| field(at(i))).collect::<Vec<_>>()
            })
            .collect();
        let corners: [IVec3; 8] = std::array::from_fn(|i| IVec3::new(i as i32 & 1, i as i32 >> 1 & 1, i as i32 >> 2));
        let mut vertex: std::collections::HashMap<IVec3, usize> = std::collections::HashMap::new();
        let mut points = Vec::new();
        for z in 0..n.z - 1 {
            for y in 0..n.y - 1 {
                for x in 0..n.x - 1 {
                    let c = IVec3::new(x, y, z);
                    let v = corners.map(|o| values[index(c + o)]);
                    let inside = v.iter().filter(|v| **v < 0.0).count();
                    if inside == 0 || inside == 8 {
                        continue;
                    }
                    let (mut sum, mut count) = (Vec3::ZERO, 0.0);
                    for i in 0..8 {
                        for axis in [1, 2, 4] {
                            let j = i | axis;
                            if j != i && (v[i] < 0.0) != (v[j] < 0.0) {
                                let f = v[i] / (v[i] - v[j]);
                                sum += at(c + corners[i]).lerp(at(c + corners[j]), f);
                                count += 1.0;
                            }
                        }
                    }
                    vertex.insert(c, points.len());
                    points.push(sum / count);
                }
            }
        }
        let e = self.cell * 0.4;
        let normals: Vec<Vec3> = points
            .par_iter()
            .map(|p| {
                let d = |v: Vec3| field(*p + v) - field(*p - v);
                vec3(d(Vec3::X * e), d(Vec3::Y * e), d(Vec3::Z * e)).normalize_or(Vec3::Y)
            })
            .collect();
        let skins: Vec<_> = points.par_iter().map(|p| skin_from(&self.weights(*p))).collect();
        let mut m = MeshData::default();
        // Vertices are shared per projection axis, which keeps the uvs consistent.
        let mut shared: BTreeMap<(usize, usize), u32> = BTreeMap::new();
        let mut tri = |v: [usize; 3]| {
            let n: Vec3 = v.iter().map(|&v| normals[v]).sum();
            let a = n.abs();
            let axis = if a.y >= a.x && a.y >= a.z { 1 } else if a.x >= a.z { 0 } else { 2 };
            for i in v {
                let id = *shared.entry((i, axis)).or_insert_with(|| {
                    m.skin.push(skins[i]);
                    let mut dir = Vec3::ZERO;
                    dir[axis] = 1.0;
                    m.push(points[i], normals[i], planar_uv(points[i], dir))
                });
                m.idx.push(id);
            }
        };
        for z in 1..n.z - 1 {
            for y in 1..n.y - 1 {
                for x in 1..n.x - 1 {
                    let c = IVec3::new(x, y, z);
                    for axis in 0..3 {
                        let mut step = IVec3::ZERO;
                        step[axis] = 1;
                        let (a, b) = (values[index(c)], values[index(c + step)]);
                        if (a < 0.0) == (b < 0.0) {
                            continue;
                        }
                        let (mut u, mut v) = (IVec3::ZERO, IVec3::ZERO);
                        u[(axis + 1) % 3] = 1;
                        v[(axis + 2) % 3] = 1;
                        let q = [c - u - v, c - v, c, c - u].map(|k| vertex[&k]);
                        let q = if a < 0.0 { q } else { [q[3], q[2], q[1], q[0]] };
                        tri([q[0], q[1], q[2]]);
                        tri([q[0], q[2], q[3]]);
                    }
                }
            }
        }
        m
    }
}

/// A pose of a four or six legged body.
#[derive(Clone)]
struct Pose {
    root: Vec3,
    root_rot: Quat,
    /// Local turns of named bones
    turns: Vec<(&'static str, Quat)>,
    /// Offset of each ankle and the foot's pitch in degrees.
    feet: Vec<(Vec3, f32)>,
    /// Feet move with the body instead of staying on the ground.
    floating: f32,
}

impl Beast {
    fn rest(&self) -> Pose {
        Pose {
            root: Vec3::ZERO,
            root_rot: Quat::IDENTITY,
            turns: Vec::new(),
            feet: self.legs.iter().map(|l| (Vec3::X * l.side * l.spread, 0.0)).collect(),
            floating: 0.0,
        }
    }

    fn solve(&self, p: &Pose) -> Vec<Key> {
        let bones = &self.skeleton.bones;
        let n = bones.len();
        let mut rot = vec![Quat::IDENTITY; n];
        let mut pos = vec![Vec3::ZERO; n];
        let leg_of: BTreeMap<usize, usize> =
            self.legs.iter().enumerate().map(|(i, l)| (l.bones[0], i)).collect();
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
            let leg = &self.legs[l];
            let bind = leg.bones.map(|b| self.bind[b]);
            let (offset, pitch) = p.feet[l];
            let ground = bind[2] + offset;
            let carried = pos[0] + rot[0] * (bind[2] - self.bind[0] + offset);
            let goal = ground.lerp(carried, p.floating);
            let base = Quat::IDENTITY.slerp(rot[0], p.floating);
            let pole = Vec3::Z * leg.bend;
            let limb = two_bone(bind, pole, pos[i], goal, base * pole);
            let [a, b, c] = leg.bones;
            rot[a] = limb.upper;
            pos[b] = limb.joint;
            rot[b] = limb.lower;
            pos[c] = limb.end;
            rot[c] = base * euler(pitch, 0.0, 0.0);
            solved[b] = true;
            solved[c] = true;
        }
        (0..n)
            .map(|i| match bones[i].parent {
                None => Key { pos: pos[i], rot: rot[i].normalize() },
                Some(q) => Key { pos: bones[i].pos, rot: (rot[q].inverse() * rot[i]).normalize() },
            })
            .collect()
    }

    fn mix(a: &Pose, b: &Pose, f: f32) -> Pose {
        let turns = |p: &Pose, name: &str| p.turns.iter().filter(|t| t.0 == name).map(|t| t.1).product::<Quat>();
        let mut names: Vec<&'static str> = a.turns.iter().chain(&b.turns).map(|t| t.0).collect();
        names.sort_unstable();
        names.dedup();
        Pose {
            root: a.root.lerp(b.root, f),
            root_rot: a.root_rot.slerp(b.root_rot, f),
            turns: names.into_iter().map(|n| (n, turns(a, n).slerp(turns(b, n), f))).collect(),
            feet: a.feet.iter().zip(&b.feet).map(|(a, b)| (a.0.lerp(b.0, f), a.1 + (b.1 - a.1) * f)).collect(),
            floating: a.floating + (b.floating - a.floating) * f,
        }
    }

    fn looped(&self, name: &str, seconds: f32, f: impl Fn(f32) -> Pose) -> Clip {
        let n = (seconds * FPS).round() as usize;
        Clip {
            name: name.into(),
            looped: true,
            frames: (0..n).map(|i| self.solve(&f(i as f32 / n as f32))).collect(),
        }
    }

    fn keyed(&self, name: &str, keys: &[(f32, Pose)]) -> Clip {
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

    /// One foot's path: offset and pitch at a phase.
    fn step(phase: f32, reach: f32, contact: f32, lift: f32, curl: f32) -> (Vec3, f32) {
        let t = phase.rem_euclid(1.0);
        if t < contact {
            let u = t / contact;
            (vec3(0.0, 0.0, reach * (2.0 * u - 1.0)), -curl * 0.4 * (u - 0.7).max(0.0) / 0.3)
        } else {
            let u = (t - contact) / (1.0 - contact);
            let e = u * u * (3.0 - 2.0 * u);
            (vec3(0.0, lift * (PI * u).sin(), reach * (1.0 - 2.0 * e)), -curl * (PI * u.sqrt()).sin())
        }
    }
}

/// How a four-legged animal moves.
struct Moves {
    walk: (f32, f32),
    run: (f32, f32),
    lift: f32,
    /// How much the spine works in a gallop
    flex: f32,
    die: f32,
    attack: Attack,
}

enum Attack {
    Bite,
    /// Lowers the head and tosses it.
    Gore,
    /// Rears up and strikes with a paw.
    Maul,
}

fn quadruped(b: &mut Beast, m: &Moves) {
    let idle = b.looped("idle", 3.2, |t| {
        let (a, c) = ((t * TAU).sin(), (t * TAU * 2.0).sin());
        let mut p = b.rest();
        p.root.y = 0.004 * a;
        p.turns = vec![
            ("chest", euler(0.8 * a, 0.0, 0.0)), ("neck", euler(-2.0 + 2.0 * a, 5.0 * (t * TAU).cos(), 0.0)),
            ("head", euler(-a, 7.0 * (t * TAU + 0.6).cos(), 0.0)), ("tail", euler(0.0, 9.0 * c, 0.0)), ("ear_l", euler(0.0, 8.0 * c.max(0.0), 0.0)),
        ];
        p
    });
    let walk = b.looped("walk", m.walk.0, |t| {
        let mut p = b.rest();
        for (i, l) in b.legs.iter().enumerate() {
            let (o, pitch) = Beast::step(t + l.walk, m.walk.1, 0.62, m.lift * 0.45, 35.0);
            p.feet[i] = (o + p.feet[i].0, pitch);
        }
        p.root.y = -0.012 + 0.01 * (t * TAU * 2.0).cos();
        let s = (t * TAU).sin();
        p.turns = vec![
            ("hips", euler(0.0, 2.5 * s, 2.0 * s)), ("chest", euler(0.0, -4.0 * s, -2.0 * s)), ("neck", euler(-6.0 + 3.0 * (t * TAU * 2.0).cos(), 2.0 * s, 0.0)),
            ("head", euler(3.0, 0.0, 0.0)), ("tail", euler(4.0, 8.0 * s, 0.0)),
        ];
        p
    });
    let run = b.looped("run", m.run.0, |t| {
        let mut p = b.rest();
        for (i, l) in b.legs.iter().enumerate() {
            let (o, pitch) = Beast::step(t + l.run, m.run.1, 0.38, m.lift, 65.0);
            p.feet[i] = (o + p.feet[i].0, pitch);
        }
        let (s, c) = (t * TAU).sin_cos();
        p.root = vec3(0.0, -0.04 + 0.045 * c, 0.0);
        p.root_rot = euler(4.5 * s, 0.0, 0.0);
        let f = m.flex;
        p.turns = vec![
            ("spine", euler(f * c, 0.0, 0.0)), ("chest", euler(f * c * 0.7, 0.0, 0.0)), ("neck", euler(-14.0 - f * c * 0.8, 0.0, 0.0)),
            ("head", euler(10.0 - 4.0 * s, 0.0, 0.0)), ("tail", euler(-22.0 + 12.0 * s, 0.0, 0.0)),
        ];
        p
    });
    let rest = b.rest();
    let shifted = |z: f32, y: f32, pitch: f32, turns: Vec<(&'static str, Quat)>| {
        let mut p = b.rest();
        p.root = vec3(0.0, y, z);
        p.root_rot = euler(pitch, 0.0, 0.0);
        p.turns = turns;
        p
    };
    let attack = match m.attack {
        Attack::Bite => b.keyed("attack", &[
            (0.0, rest.clone()),
            (0.22, shifted(0.16, -0.09, 3.0, vec![("neck", euler(14.0, 0.0, 0.0)), ("head", euler(-6.0, 0.0, 0.0)), ("jaw", euler(-8.0, 0.0, 0.0))])),
            (0.38, shifted(-0.24, 0.0, 6.0, vec![("neck", euler(-10.0, 0.0, 0.0)), ("head", euler(14.0, 0.0, 0.0)), ("jaw", euler(-34.0, 0.0, 0.0))])),
            (0.48, shifted(-0.26, -0.03, 2.0, vec![("neck", euler(-24.0, 6.0, 0.0)), ("head", euler(-4.0, 8.0, 14.0)), ("jaw", euler(0.0, 0.0, 0.0))])),
            (0.85, rest.clone()),
        ]),
        Attack::Gore => b.keyed("attack", &[
            (0.0, rest.clone()),
            (0.25, shifted(0.14, -0.05, -3.0, vec![("neck", euler(-26.0, 0.0, 0.0)), ("head", euler(-18.0, 0.0, 0.0))])),
            (0.42, shifted(-0.22, -0.02, -2.0, vec![("neck", euler(-20.0, 0.0, 0.0)), ("head", euler(-6.0, 0.0, 0.0))])),
            (0.56, shifted(-0.2, 0.02, 7.0, vec![("neck", euler(22.0, 10.0, 0.0)), ("head", euler(20.0, 10.0, 16.0))])),
            (1.0, rest.clone()),
        ]),
        Attack::Maul => {
            let paws = |reach: f32, height: f32, side: f32| {
                let mut p = shifted(0.12, 0.02, 34.0, vec![("neck", euler(-12.0, 0.0, 0.0)), ("head", euler(-14.0, 0.0, 0.0)), ("jaw", euler(-24.0, 0.0, 0.0)), ("chest", euler(6.0, side * 14.0, 0.0))]);
                for (i, l) in b.legs.iter().enumerate().take(2) {
                    let mine = if l.side == side { 1.0 } else { 0.55 };
                    p.feet[i] = (vec3(-l.side * 0.05, height * mine, -reach * mine), -40.0 * mine);
                }
                p
            };
            b.keyed("attack", &[
                (0.0, rest.clone()), (0.35, paws(0.1, 1.05, 1.0)), (0.55, paws(0.75, 0.6, 1.0)), (0.75, paws(0.4, 0.35, -1.0)), (1.2, rest.clone()),
            ])
        }
    };
    let hit = b.keyed("hit", &[
        (0.0, rest.clone()),
        (0.09, shifted(0.07, -0.05, 3.0, vec![("spine", euler(0.0, 9.0, 5.0)), ("neck", euler(12.0, -14.0, 0.0)), ("head", euler(8.0, -12.0, 8.0))])),
        (0.42, rest.clone()),
    ]);
    // Collapses onto its left side.
    let drop = m.die;
    let mut kneel = shifted(-0.05, -drop * 0.55, -8.0, vec![("neck", euler(-20.0, 0.0, 0.0)), ("head", euler(-10.0, 0.0, 0.0))]);
    kneel.root_rot = euler(-6.0, 0.0, 18.0);
    let side = |extra: f32| {
        let mut p = b.rest();
        p.root = vec3(-0.12, -drop + extra, 0.0);
        p.root_rot = euler(0.0, 0.0, 84.0);
        p.floating = 1.0;
        for (i, l) in b.legs.iter().enumerate() {
            let front = if i < 2 { -1.0 } else { 1.0 };
            p.feet[i] = (vec3(if l.side > 0.0 { -0.08 } else { 0.05 }, 0.08 + 0.05 * l.side, front * 0.12), -20.0);
        }
        p.turns = vec![("neck", euler(-6.0, 0.0, 8.0)), ("head", euler(8.0, 0.0, 4.0)), ("jaw", euler(-12.0, 0.0, 0.0)), ("tail", euler(10.0, 12.0, 0.0))];
        p
    };
    let die = b.keyed("die", &[(0.0, rest), (0.35, kneel), (0.75, side(0.0)), (0.85, side(0.015)), (1.0, side(0.0)), (1.1, side(0.0))]);
    b.skeleton.clips = vec![idle, walk, run, attack, hit, die];
}

const TROT: [f32; 4] = [0.0, 0.5, 0.0, 0.12];
const TROT_BACK: [f32; 4] = [0.75, 0.25, 0.5, 0.62];

fn wolf() -> Beast {
    let mut m = Maker::new("wolf", &[
        ("root", "", [0.0, 0.62, 0.0]), ("hips", "root", [0.0, 0.64, 0.3]), ("spine", "root", [0.0, 0.64, 0.05]), ("chest", "spine", [0.0, 0.63, -0.2]),
        ("neck", "chest", [0.0, 0.7, -0.38]), ("head", "neck", [0.0, 0.84, -0.56]), ("jaw", "head", [0.0, 0.795, -0.6]),
        ("ear_l", "head", [-0.045, 0.92, -0.56]), ("ear_r", "head", [0.045, 0.92, -0.56]), ("tail", "hips", [0.0, 0.67, 0.44]), ("tail_tip", "tail", [0.0, 0.5, 0.62]),
    ], 0.0125, 0.055);
    m.blob("hips", [0.0, 0.64, 0.34], [0.0, 0.65, 0.18], 0.105, 0.105, 0.85)
        .blob("spine", [0.0, 0.645, 0.16], [0.0, 0.635, -0.02], 0.1, 0.125, 0.8)
        .blob("chest", [0.0, 0.615, -0.05], [0.0, 0.62, -0.27], 0.14, 0.145, 0.78)
        .blob("chest", [0.0, 0.71, -0.16], [0.0, 0.74, -0.3], 0.08, 0.09, 0.9)
        .blob("neck", [0.0, 0.68, -0.34], [0.0, 0.8, -0.5], 0.125, 0.095, 0.88)
        .blob("neck", [0.0, 0.58, -0.36], [0.0, 0.7, -0.48], 0.08, 0.075, 0.9)
        .blob("head", [0.0, 0.845, -0.53], [0.0, 0.85, -0.6], 0.076, 0.068, 1.0)
        .blob("head", [0.0, 0.835, -0.63], [0.0, 0.815, -0.79], 0.043, 0.027, 0.95)
        .blob("jaw", [0.0, 0.793, -0.62], [0.0, 0.783, -0.76], 0.026, 0.017, 1.1)
        .blob("tail", [0.0, 0.67, 0.43], [0.0, 0.52, 0.6], 0.036, 0.052, 1.0)
        .blob("tail_tip", [0.0, 0.52, 0.6], [0.0, 0.36, 0.7], 0.052, 0.018, 1.0);
    m.legs("front", "chest", [[0.085, 0.57, -0.24], [0.09, 0.37, -0.2], [0.09, 0.075, -0.23], [0.09, 0.028, -0.29]], [0.062, 0.036, 0.026, 0.03], 1.0, TROT);
    m.legs("back", "hips", [[0.08, 0.58, 0.32], [0.09, 0.36, 0.24], [0.09, 0.09, 0.4], [0.09, 0.028, 0.34]], [0.088, 0.044, 0.025, 0.03], -1.0, TROT_BACK);
    let mut b = m.beast;
    quadruped(&mut b, &Moves { walk: (0.85, 0.24), run: (0.46, 0.46), lift: 0.2, flex: 10.0, die: 0.48, attack: Attack::Bite });
    b
}

fn boar() -> Beast {
    let mut m = Maker::new("boar", &[
        ("root", "", [0.0, 0.58, 0.0]), ("hips", "root", [0.0, 0.56, 0.32]), ("spine", "root", [0.0, 0.58, 0.05]), ("chest", "spine", [0.0, 0.6, -0.2]),
        ("neck", "chest", [0.0, 0.62, -0.4]), ("head", "neck", [0.0, 0.58, -0.56]), ("jaw", "head", [0.0, 0.51, -0.6]),
        ("ear_l", "head", [-0.08, 0.7, -0.54]), ("ear_r", "head", [0.08, 0.7, -0.54]), ("tail", "hips", [0.0, 0.62, 0.52]),
    ], 0.014, 0.07);
    m.blob("hips", [0.0, 0.56, 0.38], [0.0, 0.57, 0.2], 0.16, 0.18, 0.85)
        .blob("spine", [0.0, 0.57, 0.18], [0.0, 0.57, -0.02], 0.185, 0.21, 0.82)
        .blob("chest", [0.0, 0.57, -0.04], [0.0, 0.6, -0.26], 0.215, 0.2, 0.78)
        .blob("chest", [0.0, 0.74, -0.08], [0.0, 0.76, -0.26], 0.09, 0.1, 0.7)
        .blob("neck", [0.0, 0.62, -0.34], [0.0, 0.6, -0.52], 0.175, 0.14, 0.82)
        .blob("head", [0.0, 0.59, -0.54], [0.0, 0.53, -0.7], 0.115, 0.075, 0.9)
        .blob("head", [0.0, 0.525, -0.7], [0.0, 0.485, -0.86], 0.068, 0.05, 0.95)
        .blob("jaw", [0.0, 0.485, -0.62], [0.0, 0.445, -0.8], 0.05, 0.03, 1.0)
        .blob("tail", [0.0, 0.62, 0.52], [0.0, 0.42, 0.58], 0.018, 0.012, 1.0);
    m.legs("front", "chest", [[0.115, 0.48, -0.24], [0.12, 0.28, -0.2], [0.12, 0.07, -0.24], [0.12, 0.028, -0.28]], [0.095, 0.05, 0.03, 0.03], 1.0, TROT);
    m.legs("back", "hips", [[0.11, 0.48, 0.34], [0.12, 0.28, 0.28], [0.12, 0.085, 0.4], [0.12, 0.028, 0.36]], [0.125, 0.056, 0.03, 0.03], -1.0, TROT_BACK);
    let mut b = m.beast;
    quadruped(&mut b, &Moves { walk: (0.8, 0.17), run: (0.44, 0.33), lift: 0.14, flex: 5.0, die: 0.37, attack: Attack::Gore });
    b
}

fn deer() -> Beast {
    let mut m = Maker::new("deer", &[
        ("root", "", [0.0, 0.98, 0.0]), ("hips", "root", [0.0, 0.99, 0.34]), ("spine", "root", [0.0, 0.98, 0.05]), ("chest", "spine", [0.0, 0.97, -0.22]),
        ("neck", "chest", [0.0, 1.06, -0.4]), ("head", "neck", [0.0, 1.42, -0.62]), ("jaw", "head", [0.0, 1.38, -0.66]),
        ("ear_l", "head", [-0.05, 1.49, -0.6]), ("ear_r", "head", [0.05, 1.49, -0.6]), ("tail", "hips", [0.0, 1.06, 0.52]),
    ], 0.0145, 0.06);
    m.blob("hips", [0.0, 0.98, 0.4], [0.0, 0.99, 0.2], 0.135, 0.145, 0.85)
        .blob("spine", [0.0, 0.97, 0.18], [0.0, 0.955, -0.04], 0.15, 0.165, 0.82)
        .blob("chest", [0.0, 0.95, -0.06], [0.0, 0.97, -0.28], 0.175, 0.155, 0.76)
        .blob("neck", [0.0, 1.03, -0.34], [0.0, 1.24, -0.5], 0.115, 0.075, 0.85)
        .blob("neck", [0.0, 1.24, -0.5], [0.0, 1.41, -0.6], 0.074, 0.062, 0.9)
        .blob("head", [0.0, 1.43, -0.6], [0.0, 1.42, -0.68], 0.068, 0.056, 0.95)
        .blob("head", [0.0, 1.415, -0.7], [0.0, 1.355, -0.86], 0.043, 0.03, 0.95)
        .blob("jaw", [0.0, 1.375, -0.68], [0.0, 1.335, -0.82], 0.024, 0.016, 1.1)
        .blob("tail", [0.0, 1.07, 0.52], [0.0, 0.93, 0.59], 0.032, 0.014, 1.0);
    m.legs("front", "chest", [[0.09, 0.86, -0.26], [0.095, 0.52, -0.22], [0.095, 0.1, -0.25], [0.095, 0.024, -0.29]], [0.078, 0.036, 0.021, 0.024], 1.0, TROT);
    m.legs("back", "hips", [[0.09, 0.88, 0.36], [0.1, 0.6, 0.27], [0.1, 0.13, 0.44], [0.1, 0.024, 0.39]], [0.12, 0.046, 0.022, 0.024], -1.0, TROT_BACK);
    let mut b = m.beast;
    quadruped(&mut b, &Moves { walk: (1.0, 0.3), run: (0.5, 0.62), lift: 0.3, flex: 7.0, die: 0.82, attack: Attack::Gore });
    b
}

fn bear() -> Beast {
    let mut m = Maker::new("bear", &[
        ("root", "", [0.0, 0.92, 0.0]), ("hips", "root", [0.0, 0.88, 0.5]), ("spine", "root", [0.0, 0.92, 0.1]), ("chest", "spine", [0.0, 0.95, -0.3]),
        ("neck", "chest", [0.0, 1.02, -0.62]), ("head", "neck", [0.0, 1.08, -0.86]), ("jaw", "head", [0.0, 1.0, -0.92]),
        ("ear_l", "head", [-0.11, 1.24, -0.86]), ("ear_r", "head", [0.11, 1.24, -0.86]), ("tail", "hips", [0.0, 0.95, 0.82]),
    ], 0.022, 0.12);
    m.blob("hips", [0.0, 0.88, 0.58], [0.0, 0.92, 0.32], 0.29, 0.31, 0.92)
        .blob("spine", [0.0, 0.91, 0.28], [0.0, 0.9, -0.05], 0.31, 0.335, 0.92)
        .blob("chest", [0.0, 0.9, -0.1], [0.0, 0.93, -0.42], 0.34, 0.3, 0.88)
        .blob("chest", [0.0, 1.16, -0.22], [0.0, 1.16, -0.42], 0.16, 0.16, 0.95)
        .blob("neck", [0.0, 1.0, -0.52], [0.0, 1.07, -0.78], 0.23, 0.175, 0.95)
        .blob("head", [0.0, 1.1, -0.84], [0.0, 1.09, -0.94], 0.158, 0.13, 1.0)
        .blob("head", [0.0, 1.06, -0.98], [0.0, 1.03, -1.14], 0.077, 0.056, 0.95)
        .blob("jaw", [0.0, 0.99, -0.94], [0.0, 0.965, -1.09], 0.05, 0.034, 1.1)
        .blob("tail", [0.0, 0.96, 0.82], [0.0, 0.9, 0.89], 0.05, 0.035, 1.0);
    m.legs("front", "chest", [[0.22, 0.82, -0.36], [0.23, 0.45, -0.3], [0.22, 0.1, -0.36], [0.22, 0.05, -0.49]], [0.165, 0.11, 0.08, 0.062], 1.0, TROT);
    m.legs("back", "hips", [[0.2, 0.8, 0.52], [0.23, 0.45, 0.4], [0.22, 0.1, 0.56], [0.22, 0.05, 0.4]], [0.2, 0.125, 0.082, 0.062], -1.0, TROT_BACK);
    let mut b = m.beast;
    quadruped(&mut b, &Moves { walk: (1.15, 0.32), run: (0.58, 0.55), lift: 0.24, flex: 8.0, die: 0.6, attack: Attack::Maul });
    b
}

fn crawler() -> Beast {
    // A low six-legged thing with a split maw
    let mut m = Maker::new("crawler", &[
        ("root", "", [0.0, 0.42, 0.0]), ("hips", "root", [0.0, 0.42, 0.24]), ("spine", "root", [0.0, 0.42, 0.0]), ("chest", "spine", [0.0, 0.42, -0.2]),
        ("neck", "chest", [0.0, 0.43, -0.38]), ("head", "neck", [0.0, 0.43, -0.5]), ("jaw", "head", [0.0, 0.38, -0.54]),
        ("tail", "hips", [0.0, 0.42, 0.42]), ("tail_tip", "tail", [0.0, 0.42, 0.72]),
    ], 0.0135, 0.055);
    m.blob("hips", [0.0, 0.42, 0.34], [0.0, 0.43, 0.16], 0.11, 0.14, 1.25)
        .blob("spine", [0.0, 0.43, 0.12], [0.0, 0.44, -0.08], 0.13, 0.15, 1.3)
        .blob("chest", [0.0, 0.44, -0.12], [0.0, 0.44, -0.28], 0.165, 0.15, 1.3)
        .blob("neck", [0.0, 0.43, -0.32], [0.0, 0.43, -0.46], 0.12, 0.105, 1.2)
        .blob("head", [0.0, 0.45, -0.48], [0.0, 0.425, -0.72], 0.1, 0.045, 1.35)
        .blob("jaw", [0.0, 0.375, -0.52], [0.0, 0.365, -0.7], 0.05, 0.03, 1.6)
        .blob("tail", [0.0, 0.42, 0.42], [0.0, 0.42, 0.72], 0.085, 0.045, 1.0)
        .blob("tail_tip", [0.0, 0.42, 0.72], [0.0, 0.46, 1.02], 0.045, 0.01, 1.0);
    for (name, parent, z, reach, a, c) in [
        ("front", "chest", -0.26f32, -0.18f32, 0.0f32, 0.5f32), ("mid", "spine", 0.0, 0.0, 0.5, 0.0), ("back", "hips", 0.26, 0.2, 0.0, 0.5),
    ] {
        m.legs(name, parent, [[0.15, 0.43, z], [0.4, 0.58, z + reach * 0.6], [0.5, 0.075, z + reach], [0.54, 0.02, z + reach - 0.07]], [0.06, 0.036, 0.022, 0.012], 0.0, [a, c, a, c]);
    }
    let mut b = m.beast;
    for l in &mut b.legs {
        l.bend = 0.0;
    }
    let cycle = |b: &Beast, name: &str, seconds: f32, reach: f32, lift: f32, wag: f32| {
        b.looped(name, seconds, |t| {
            let mut p = b.rest();
            for (i, l) in b.legs.iter().enumerate() {
                p.feet[i] = Beast::step(t + l.walk, reach, 0.55, lift, 10.0);
            }
            let s = (t * TAU).sin();
            p.root.y = -0.01 + 0.012 * (t * TAU * 2.0).cos();
            p.turns = vec![
                ("hips", euler(0.0, wag * s, 0.0)), ("chest", euler(0.0, -wag * s, 0.0)), ("head", euler(0.0, wag * s, 0.0)),
                ("tail", euler(4.0, wag * 2.0 * (t * TAU - 0.8).sin(), 0.0)), ("tail_tip", euler(6.0, wag * 2.5 * (t * TAU - 1.6).sin(), 0.0)),
            ];
            p
        })
    };
    let idle = b.looped("idle", 2.6, |t| {
        let (s, c) = (t * TAU).sin_cos();
        let mut p = b.rest();
        p.root.y = 0.01 * s;
        p.turns = vec![
            ("head", euler(3.0 * s, 9.0 * c, 0.0)), ("jaw", euler(-6.0 - 5.0 * (t * TAU * 3.0).sin().max(0.0), 0.0, 0.0)),
            ("tail", euler(6.0, 12.0 * s, 0.0)), ("tail_tip", euler(10.0, 16.0 * c, 0.0)),
        ];
        p
    });
    let (walk, run) = (cycle(&b, "walk", 0.7, 0.14, 0.09, 6.0), cycle(&b, "run", 0.36, 0.22, 0.13, 9.0));
    let rest = b.rest();
    let pose = |root: Vec3, pitch: f32, turns: Vec<(&'static str, Quat)>| {
        let mut p = b.rest();
        (p.root, p.root_rot, p.turns) = (root, euler(pitch, 0.0, 0.0), turns);
        p
    };
    let attack = b.keyed("attack", &[
        (0.0, rest.clone()),
        (0.2, pose(vec3(0.0, -0.1, 0.16), 8.0, vec![("head", euler(10.0, 0.0, 0.0)), ("jaw", euler(-30.0, 0.0, 0.0)), ("tail", euler(24.0, 0.0, 0.0))])),
        (0.34, pose(vec3(0.0, 0.08, -0.3), 4.0, vec![("head", euler(6.0, 0.0, 0.0)), ("jaw", euler(-44.0, 0.0, 0.0)), ("tail", euler(-10.0, 0.0, 0.0))])),
        (0.44, pose(vec3(0.0, 0.0, -0.3), -4.0, vec![("head", euler(-10.0, 10.0, 12.0)), ("jaw", euler(2.0, 0.0, 0.0))])),
        (0.8, rest.clone()),
    ]);
    let hit = b.keyed("hit", &[
        (0.0, rest.clone()),
        (0.08, pose(vec3(0.03, -0.1, 0.08), 5.0, vec![("spine", euler(0.0, 12.0, 0.0)), ("head", euler(12.0, 16.0, 0.0)), ("jaw", euler(-20.0, 0.0, 0.0))])),
        (0.4, rest.clone()),
    ]);
    // Rolls over, legs folded in
    let over = |curl: f32| {
        let mut p = pose(vec3(0.05, -0.22, 0.0), 0.0, vec![("head", euler(-12.0, 14.0, 0.0)), ("jaw", euler(-26.0, 0.0, 0.0)), ("tail", euler(-14.0, 30.0, 0.0)), ("tail_tip", euler(0.0, 40.0, 0.0))]);
        p.root_rot = euler(0.0, 0.0, 172.0);
        p.floating = 1.0;
        for (i, l) in b.legs.iter().enumerate() {
            p.feet[i] = (vec3(-l.side * 0.3 * curl, 0.05 - 0.06 * curl, 0.0), 0.0);
        }
        p
    };
    let mut jump = pose(vec3(0.0, 0.1, 0.0), 0.0, vec![]);
    jump.root_rot = euler(0.0, 0.0, 70.0);
    jump.floating = 0.7;
    let die = b.keyed("die", &[(0.0, rest), (0.22, jump), (0.45, over(0.2)), (0.9, over(1.0)), (1.1, over(1.0))]);
    b.skeleton.clips = vec![idle, walk, run, attack, hit, die];
    b
}

static BEASTS: LazyLock<Vec<Beast>> = LazyLock::new(|| {
    let make: [fn() -> Beast; 5] = [wolf, boar, deer, bear, crawler];
    make.par_iter().map(|f| f()).collect()
});

/// First index is `chars::skeletons().len()`, in this order. Drones follow.
const NAMES: [&str; 5] = ["char_wolf", "char_boar", "char_deer", "char_bear", "char_crawler"];
const DRONES: [&str; 2] = ["drone_scout", "drone_assault"];

pub fn skeletons() -> Vec<Skeleton> {
    let mut all: Vec<Skeleton> = BEASTS.iter().map(|b| b.skeleton.clone()).collect();
    all.extend(DRONES.map(drone_rig));
    all
}

pub fn build(b: &mut B, name: &str) -> bool {
    let first = super::chars::COUNT;
    if let Some(i) = DRONES.iter().position(|n| *n == name) {
        b.skeleton = Some(first + NAMES.len() + i);
        drone(b, i);
        return true;
    }
    let Some(i) = NAMES.iter().position(|n| *n == name) else { return false };
    b.skeleton = Some(first + i);
    let beast = &BEASTS[i];
    let (fur, amount) = [("fur_grey", 0.005), ("fur_dark", 0.006), ("fur_deer", 0.002), ("fur_brown", 0.009), ("hide", 0.0)][i];
    let shaggy = |p: Vec3| {
        if i == 4 {
            // Ridged plates along the back
            let ridge = ((p.z * 48.0).sin() * 0.5 + 0.5).powi(3) * 0.012;
            return if p.y > 0.46 && p.x.abs() < 0.2 { ridge } else { 0.0 } + fbm(p * 22.0, 3, 512, 3) * 0.006;
        }
        let legs = ((p.y - beast.bind[0].y * 0.45) / (beast.bind[0].y * 0.4)).clamp(0.15, 1.0);
        fbm(p * vec3(30.0, 30.0, 14.0), 3, 512, 3) * amount * 2.0 * legs
    };
    let mesh = crate::scan::simplify(&beast.surface(&shaggy), 9000);
    // Lighter belly and darker feet by splitting the surface
    let under = |p: Vec3, n: Vec3| n.y < -0.35 && p.y > beast.bind[0].y * 0.55;
    let light = ["fur_light", "fur_dark", "fur_light", "fur_brown", "hide_belly"][i];
    let mut parts = [mesh.clone(), mesh.clone()];
    parts.iter_mut().for_each(|p| p.idx.clear());
    for t in mesh.idx.as_chunks::<3>().0 {
        let c = t.iter().map(|&v| mesh.pos[v as usize]).sum::<Vec3>() / 3.0;
        let n = t.iter().map(|&v| mesh.nrm[v as usize]).sum::<Vec3>() / 3.0;
        parts[usize::from(under(c, n))].idx.extend(t);
    }
    b.mat(fur).add(parts[0].clone());
    b.mat(light).add(parts[1].clone());
    let bone = |n: &str| Some(beast.skeleton.find(n) as u32);
    match i {
        0 => {
            face(b, beast, vec3(0.043, 0.866, -0.625), 0.0115, "eye_amber", vec3(0.0, 0.822, -0.813), 0.017);
            ears(b, beast, vec3(0.048, 0.9, -0.545), 0.085, 0.036, fur);
            fangs(b, beast, vec3(0.017, 0.795, -0.77), 0.024);
            for l in &beast.legs {
                claws(b, beast, l, 0.012, 0.016, 0.026);
            }
        }
        1 => {
            face(b, beast, vec3(0.078, 0.6, -0.655), 0.011, "eye_dark", vec3(0.0, 0.485, -0.9), 0.044);
            ears(b, beast, vec3(0.075, 0.68, -0.53), 0.11, 0.045, fur);
            for s in [1.0f32, -1.0] {
                b.bone(bone("jaw"));
                b.mat("tooth").tube_r(&[vec3(s * 0.035, 0.455, -0.76), vec3(s * 0.062, 0.475, -0.8), vec3(s * 0.078, 0.52, -0.815), vec3(s * 0.076, 0.565, -0.8)], &[0.013, 0.011, 0.008, 0.001], 8);
            }
            // Bristles along the back
            b.mat("fur_dark");
            for k in 0..60 {
                let f = k as f32 / 60.0;
                let z = -0.52 + f * 0.75;
                let y = beast_top(beast, z);
                let lean = b.rng.range(-0.3, 0.3);
                b.bone(bone(if z < -0.33 { "neck" } else if z < -0.04 { "chest" } else { "spine" }));
                let l = 0.075 * (1.0 - f * 0.6) * b.rng.range(0.7, 1.2);
                b.cyl(vec3(lean * 0.05, y - 0.02, z), vec3(lean * 0.16, y + l, z + 0.05), 0.008, 0.0008, 4);
            }
            hooves(b, beast, 0.034, 0.05);
        }
        2 => {
            face(b, beast, vec3(0.05, 1.45, -0.68), 0.0125, "eye_dark", vec3(0.0, 1.355, -0.886), 0.018);
            ears(b, beast, vec3(0.052, 1.475, -0.585), 0.13, 0.036, fur);
            b.bone(bone("head"));
            b.mat("bone");
            for s in [1.0f32, -1.0] {
                let main = [vec3(s * 0.034, 1.48, -0.6), vec3(s * 0.09, 1.6, -0.54), vec3(s * 0.2, 1.74, -0.5), vec3(s * 0.24, 1.9, -0.58), vec3(s * 0.2, 2.0, -0.68)];
                let path = crate::mb::spline(&main, 4);
                let radii: Vec<f32> = (0..path.len()).map(|i| 0.0165 - 0.013 * i as f32 / path.len() as f32).collect();
                b.tube_r(&path, &radii, 8);
                for (at, dir, l) in [(3usize, vec3(s * 0.1, 0.35, -0.9), 0.13), (7, vec3(s * 0.5, 0.8, -0.5), 0.16), (11, vec3(s * 0.3, 0.9, 0.3), 0.14)] {
                    let (p, d) = (path[at], dir.normalize());
                    b.tube_r(&[p, p + d * l * 0.5 + Vec3::Y * 0.012, p + d * l + Vec3::Y * 0.04], &[0.0105, 0.008, 0.0015], 7);
                }
            }
            hooves(b, beast, 0.027, 0.055);
        }
        3 => {
            face(b, beast, vec3(0.085, 1.135, -0.985), 0.0145, "eye_dark", vec3(0.0, 1.05, -1.19), 0.034);
            for s in [1.0f32, -1.0] {
                b.bone(bone(if s < 0.0 { "ear_l" } else { "ear_r" }));
                b.mat(fur).sphere(vec3(s * 0.115, 1.235, -0.85), vec3(0.05, 0.055, 0.026), 14);
                b.mat("nose").sphere(vec3(s * 0.116, 1.235, -0.866), vec3(0.03, 0.034, 0.015), 12);
            }
            fangs(b, beast, vec3(0.036, 0.995, -1.12), 0.04);
            for l in &beast.legs {
                claws(b, beast, l, 0.034, 0.034, 0.075);
            }
        }
        _ => {
            b.bone(bone("head"));
            for (k, (x, y, z)) in [(0.065f32, 0.505f32, -0.59f32), (0.095, 0.48, -0.55), (0.05, 0.49, -0.65)].iter().enumerate() {
                for s in [1.0f32, -1.0] {
                    b.mat("glow_green").sphere(vec3(s * x, *y, *z), Vec3::splat(0.012 - 0.002 * k as f32), 10);
                }
            }
            b.mat("tooth");
            for s in [1.0f32, -1.0] {
                for k in 0..7 {
                    let f = k as f32 / 6.0;
                    let p = vec3(s * (0.1 - f * 0.065), 0.0, -0.56 - f * 0.16);
                    b.bone(bone("head"));
                    b.cyl(p + Vec3::Y * 0.405, p + vec3(0.0, 0.365, -0.006), 0.007, 0.001, 6);
                    b.bone(bone("jaw"));
                    b.cyl(p + vec3(s * -0.006, 0.37, -0.01), p + vec3(s * -0.004, 0.412, -0.016), 0.006, 0.001, 6);
                }
                b.bone(bone("head"));
                b.cable(&[vec3(s * 0.09, 0.42, -0.62), vec3(s * 0.15, 0.4, -0.72), vec3(s * 0.06, 0.385, -0.84)], 0.012, 7);
            }
            // Tail and back spikes
            for k in 0..9 {
                let z = -0.3 + 0.075 * k as f32;
                b.bone(bone(if z < -0.1 { "chest" } else if z < 0.14 { "spine" } else { "hips" }));
                for s in [1.0f32, -1.0] {
                    let y = beast_top(beast, z);
                    b.mat("bone").cyl(vec3(s * 0.05, y - 0.03, z), vec3(s * 0.085, y + 0.055, z + 0.045), 0.012, 0.001, 7);
                }
            }
        }
    }
    b.bone(None);
    true
}

/// Highest surface point of the middle line.
fn beast_top(b: &Beast, z: f32) -> f32 {
    let mut y = 2.2;
    while y > 0.1 && b.field(vec3(0.0, y, z)) > 0.0 {
        y -= 0.004;
    }
    y
}

/// Projects a point onto the surface along the field's slope.
fn snap(b: &Beast, mut p: Vec3) -> (Vec3, Vec3) {
    let e = 0.004;
    let mut n = Vec3::Y;
    for _ in 0..12 {
        let d = |v: Vec3| b.field(p + v) - b.field(p - v);
        n = vec3(d(Vec3::X * e), d(Vec3::Y * e), d(Vec3::Z * e)).normalize_or(Vec3::Y);
        p -= n * b.field(p);
    }
    (p, n)
}

fn face(b: &mut B, beast: &Beast, eye: Vec3, r: f32, mat: &str, nose: Vec3, nose_r: f32) {
    b.bone(Some(beast.skeleton.find("head") as u32));
    for s in [1.0f32, -1.0] {
        let (p, n) = snap(beast, eye * vec3(s, 1.0, 1.0));
        b.mat("nose").sphere(p - n * r * 0.55, Vec3::splat(r * 1.35), 14);
        b.mat(mat).sphere(p + n * r * 0.05, Vec3::splat(r), 14);
        b.mat("eye_dark").sphere(p + n * r * 0.55, Vec3::splat(r * 0.6), 10);
    }
    let (p, n) = snap(beast, nose);
    b.mat("nose").sphere(p - n * nose_r * 0.4, vec3(nose_r * 1.1, nose_r * 0.9, nose_r * 0.8), 14);
}

fn ears(b: &mut B, beast: &Beast, at: Vec3, l: f32, w: f32, fur: &str) {
    for (s, bone) in [(-1.0f32, "ear_l"), (1.0, "ear_r")] {
        b.bone(Some(beast.skeleton.find(bone) as u32));
        let p = at * vec3(s, 1.0, 1.0);
        for (mat, depth, k) in [(fur, 0.0f32, 1.0f32), ("nose", -0.004, 0.78)] {
            let rings: Vec<Vec<Vec3>> = (0..=7)
                .map(|i| {
                    let f = i as f32 / 7.0;
                    let r = w * k * ((1.0 - f).powf(0.7) * (0.75 + f * 0.9)).max(0.02);
                    (0..10)
                        .map(|j| {
                            let a = -(j as f32) / 10.0 * TAU;
                            let q = vec3(a.cos() * r, f * l * (0.9 + 0.1 * k), a.sin() * r * 0.32 + depth * 1.6);
                            p + rz(-s * 22.0).transform_vector3(ry(-s * 24.0).transform_vector3(q))
                        })
                        .collect()
                })
                .collect();
            b.mat(mat).loft(&rings, true, true, 70.0);
        }
    }
}

fn fangs(b: &mut B, beast: &Beast, at: Vec3, l: f32) {
    b.mat("tooth");
    for s in [1.0f32, -1.0] {
        let p = at * vec3(s, 1.0, 1.0);
        b.bone(Some(beast.skeleton.find("head") as u32));
        b.cyl(p + Vec3::Y * l * 0.5, p - Vec3::Y * l * 0.6, l * 0.2, l * 0.03, 7);
        b.bone(Some(beast.skeleton.find("jaw") as u32));
        b.cyl(p + vec3(0.0, -l * 0.6, l * 0.4), p + vec3(0.0, l * 0.3, l * 0.35), l * 0.16, l * 0.02, 7);
    }
}

fn claws(b: &mut B, beast: &Beast, l: &Leg, gap: f32, size: f32, forward: f32) {
    let foot = l.bones[2];
    let toe = beast.blobs.iter().find(|k| k.bone == foot).map_or(Vec3::ZERO, |k| k.b);
    b.bone(Some(foot as u32));
    b.mat("hoof");
    for k in 0..4 {
        let x = (k as f32 - 1.5) * gap;
        let p = vec3(toe.x + x, toe.y - size * 0.2, toe.z - forward + (k as f32 - 1.5).abs() * gap * 0.3);
        b.tube_r(&[p + vec3(0.0, size * 0.35, size * 0.9), p + vec3(0.0, size * 0.35, 0.0), p + vec3(0.0, -size * 0.35, -size * 0.9)], &[size * 0.3, size * 0.25, size * 0.05], 6);
    }
}

fn hooves(b: &mut B, beast: &Beast, r: f32, h: f32) {
    for l in &beast.legs {
        let foot = l.bones[2];
        let toe = beast.blobs.iter().find(|k| k.bone == foot).map_or(Vec3::ZERO, |k| k.b);
        b.bone(Some(foot as u32));
        b.mat("hoof");
        for s in [1.0f32, -1.0] {
            let c = vec3(toe.x + s * r * 0.52, 0.0, toe.z);
            let poly: Vec<Vec2> = (0..10)
                .map(|i| {
                    let a = i as f32 / 10.0 * TAU;
                    vec2(a.cos() * r * 0.5, a.sin() * r * if a.sin() > 0.0 { 1.3 } else { 0.8 })
                })
                .collect();
            b.at(t(c.x, h * 0.45, c.z) * rx(-90.0), |b| {
                b.extrude(&poly, h * 0.9, r * 0.2);
            });
        }
    }
}

/// Rotors turn with the body bobbing; index 0 is the small one.
fn drone_rig(name: &str) -> Skeleton {
    let big = name.ends_with("assault");
    let mut m = Maker::new(name, &[("root", "", [0.0, 0.0, 0.0]), ("body", "root", [0.0, 0.0, 0.0]), ("gun", "body", [0.0, if big { -0.16 } else { -0.08 }, -0.05])], 1.0, 1.0);
    for (i, c) in rotors(big).iter().enumerate() {
        m.bone(&format!("rotor_{i}"), "body", *c);
    }
    let b = m.beast;
    let mut s = b.skeleton;
    let n = s.bones.len();
    let bind = s.bind();
    let pose = |spin: f32, at: Vec3, tilt: Quat, gun: Quat| -> Vec<Key> {
        let mut k = bind.clone();
        k[1].pos += at;
        k[1].rot = tilt;
        k[2].rot = gun;
        for (i, k) in k.iter_mut().enumerate().take(n).skip(3) {
            k.rot = Quat::from_rotation_y(spin * TAU * if i % 2 == 0 { 1.0 } else { -1.0 });
        }
        k
    };
    let looped = |name: &str, frames: usize, bob: f32, pitch: f32| Clip {
        name: name.into(),
        looped: true,
        frames: (0..frames)
            .map(|i| {
                let f = i as f32 / frames as f32;
                let (a, c) = (f * TAU).sin_cos();
                // 7 frames a turn, so blades look like they spin
                pose(i as f32 * 3.0 / 20.0, vec3(0.01 * c, bob * a, 0.0), euler(pitch + a, 0.0, 1.6 * c), Quat::IDENTITY)
            })
            .collect(),
    };
    let once = |name: &str, frames: usize, f: &dyn Fn(f32) -> (Vec3, Quat, Quat, f32)| Clip {
        name: name.into(),
        looped: false,
        frames: (0..frames)
            .map(|i| {
                let (at, tilt, gun, spin) = f(i as f32 / (frames - 1) as f32);
                pose(spin, at, tilt, gun)
            })
            .collect(),
    };
    let r = Quat::IDENTITY;
    s.clips = vec![
        looped("idle", 60, 0.03, 0.0),
        looped("walk", 60, 0.025, -8.0),
        looped("run", 60, 0.02, -18.0),
        once("attack", 13, &|f| (vec3(0.0, 0.0, 0.05 * (f * PI).sin()), euler(5.0 * (f * PI).sin(), 0.0, 0.0), euler(4.0 * (f * PI).sin(), 0.0, 0.0), f * 2.0)),
        once("hit", 13, &|f| {
            let k = (1.0 - f) * (f * 14.0).sin();
            (vec3(0.05 * k, -0.04 * k, 0.03 * k), euler(10.0 * k, 0.0, 20.0 * k), r, f * 2.0)
        }),
        once("die", 34, &|f| {
            let e = f * f;
            (vec3(0.0, -0.06 * e, 0.0), euler(-16.0 * e, 200.0 * f * (1.0 - f * 0.4), 27.0 * e), euler(-30.0 * e, 14.0 * e, 0.0), 3.0 * (1.0 - (1.0 - f).powi(2)))
        }),
    ];
    s
}

fn rotors(big: bool) -> [Vec3; 4] {
    let (x, y, z) = if big { (0.46, 0.1, 0.42) } else { (0.225, 0.045, 0.2) };
    [vec3(-x, y, -z), vec3(x, y, -z), vec3(-x, y, z), vec3(x, y, z)]
}

fn drone(b: &mut B, kind: usize) {
    let big = kind == 1;
    let k = if big { 2.0f32 } else { 1.0 };
    let r = if big { 0.23 } else { 0.115 };
    b.bone(Some(1));
    let side = |b: &mut B, poly: &[(f32, f32)], w: f32, bevel: f32| {
        let poly: Vec<Vec2> = poly.iter().map(|p| vec2(p.0, p.1) * k).collect();
        b.at(ry(90.0), |b| {
            b.extrude(&poly, w * k, bevel * k);
        });
    };
    // Hull
    b.mat(if big { "paint_grey" } else { "composite_white" }).vary();
    side(b, &[(-0.15, -0.02), (-0.1, -0.05), (0.09, -0.05), (0.16, -0.015), (0.15, 0.02), (0.06, 0.055), (-0.1, 0.06), (-0.16, 0.02)], 0.13, 0.014);
    b.mat("composite_dark");
    side(b, &[(-0.12, -0.03), (0.1, -0.032), (0.12, 0.005), (0.05, 0.035), (-0.12, 0.036)], 0.17, 0.012);
    for c in rotors(big) {
        // Arm, motor and guard
        b.mat("composite_dark").cyl(vec3(c.x * 0.25, 0.0, c.z * 0.3), vec3(c.x, c.y - 0.035 * k, c.z), 0.013 * k, 0.01 * k, 10);
        b.mat("steel_dark").cyl(vec3(c.x, c.y - 0.045 * k, c.z), vec3(c.x, c.y - 0.004 * k, c.z), 0.019 * k, 0.017 * k, 16);
        b.mat("composite_dark").at(t(c.x, c.y, c.z), |b| {
            b.lathe(&[(r * 1.06, -0.016 * k), (r * 1.13, -0.012 * k), (r * 1.13, 0.012 * k), (r * 1.06, 0.016 * k), (r * 1.06, -0.016 * k)], 34, TAU);
            for i in 0..3 {
                let a = i as f32 * TAU / 3.0 + 0.4;
                b.cyl(vec3(0.0, -0.025 * k, 0.0), vec3(a.cos() * r * 1.08, -0.01 * k, a.sin() * r * 1.08), 0.004 * k, 0.003 * k, 6);
            }
        });
        let red = c.z < 0.0;
        b.mat(if red { "glow_red" } else { "glow_white" }).sphere(vec3(c.x * (1.0 + r * 1.1 / c.x.abs()), c.y, c.z), Vec3::splat(0.008 * k), 8);
    }
    for (i, c) in rotors(big).iter().enumerate() {
        b.bone(Some(3 + i as u32));
        b.mat("plastic_black").cyl(*c - Vec3::Y * 0.006 * k, *c + Vec3::Y * 0.012 * k, 0.011 * k, 0.007 * k, 12);
        for h in 0..3 {
            b.at(t(c.x, c.y + 0.004 * k, c.z) * ry(120.0 * h as f32) * rx(9.0), |b| {
                b.at(rx(-90.0), |b| {
                    b.extrude(&[vec2(0.006 * k, -0.007 * k), vec2(r * 0.45, -0.015 * k), vec2(r * 0.98, -0.007 * k), vec2(r * 0.98, 0.006 * k), vec2(r * 0.4, 0.013 * k), vec2(0.006 * k, 0.007 * k)], 0.0022 * k, 0.0006);
                });
            });
        }
    }
    b.bone(Some(1));
    // Eye
    let e = vec3(0.0, 0.0, -0.155 * k);
    b.mat("steel_dark").cyl(e, e - Vec3::Z * 0.02 * k, 0.034 * k, 0.031 * k, 24);
    b.mat("lens").sphere(e - Vec3::Z * 0.014 * k, Vec3::splat(0.026 * k), 18);
    b.mat("glow_red").sphere(e - Vec3::Z * 0.034 * k, Vec3::splat(0.009 * k), 12);
    b.mat("label").at(t(0.0, 0.0615 * k, 0.03 * k) * rx(-90.0), |b| {
        b.decal(Vec3::ZERO, vec3(0.03 * k, 0.0, 0.0), vec3(0.0, 0.0075 * k, 0.0), label(if big { "hazard" } else { "atlas" }));
    });
    b.mat("plastic_black").cyl(vec3(0.04 * k, 0.05 * k, 0.1 * k), vec3(0.05 * k, 0.15 * k, 0.13 * k), 0.003 * k, 0.002 * k, 6);
    b.bone(Some(2));
    let gun = vec3(0.0, if big { -0.16 } else { -0.08 }, -0.05);
    if big {
        b.mat("steel_dark").sphere(gun + Vec3::Y * 0.04, vec3(0.07, 0.06, 0.07), 18);
        for s in [1.0f32, -1.0] {
            let p = gun + vec3(s * 0.085, 0.0, 0.0);
            b.mat("paint_grey").cube(p, vec3(0.036, 0.045, 0.13), 0.01);
            b.mat("gunmetal").pipe(p - Vec3::Z * 0.12, p - Vec3::Z * 0.34, 0.017, 0.006, 16);
            for i in 0..4 {
                b.torus(p - Vec3::Z * (0.17 + 0.04 * i as f32), Vec3::Z, 0.018, 0.005, 16, 6);
            }
            b.mat("glow_red").cyl(p - Vec3::Z * 0.31, p - Vec3::Z * 0.315, 0.011, 0.011, 12);
            b.mat("rubber").cable(&[p + Vec3::Z * 0.12, p + vec3(0.0, 0.06, 0.18), p + vec3(-s * 0.05, 0.12, 0.12)], 0.009, 7);
        }
        b.mat("steel_dark").cyl(gun - Vec3::X * 0.09, gun + Vec3::X * 0.09, 0.02, 0.02, 14);
    } else {
        b.mat("steel_dark").sphere(gun + Vec3::Y * 0.02, Vec3::splat(0.03), 16);
        b.mat("gunmetal").pipe(gun, gun - Vec3::Z * 0.1, 0.012, 0.004, 14);
        b.mat("glow_red").cyl(gun - Vec3::Z * 0.085, gun - Vec3::Z * 0.088, 0.008, 0.008, 12);
    }
    b.bone(Some(1));
    // Skids
    b.mat("steel_dark");
    for s in [1.0f32, -1.0] {
        let (x, y) = (s * 0.075 * k, if big { -0.27 } else { -0.115 });
        b.cable(&[vec3(x, y + 0.012 * k, -0.12 * k), vec3(x, y, -0.09 * k), vec3(x, y, 0.09 * k), vec3(x, y + 0.012 * k, 0.12 * k)], 0.005 * k, 7);
        for z in [-0.06f32, 0.06] {
            b.cyl(vec3(x * 0.6, -0.04 * k, z * k), vec3(x, y, z * k), 0.004 * k, 0.004 * k, 7);
        }
    }
    b.bone(None);
}
