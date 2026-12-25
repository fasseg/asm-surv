//! The first person arms: skin, sleeves, gloves and a clip for every way to hold something.

use std::cell::RefCell;
use std::collections::HashMap;
use std::f32::consts::{PI, TAU};
use std::sync::{Arc, LazyLock};

use glam::{Mat3, Quat, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use super::chars::{ARMS, CAST};
use crate::worn::{Paint, Touch, smooth};
use crate::human::{Hand, Human};
use crate::mats::Mat;
use crate::mb::{B, MeshData, cube_mesh, loft_mesh, spline};
use crate::noise::{fbm, noise, worley};
use crate::scan::simplify;
use crate::rig::{Clip, Key, Skeleton, skin_from};

/// Half the thickness of the palm and of the fingers' bones, metres.
const PALM: f32 = 0.0155;
const FINGER: [f32; 3] = [0.0092, 0.0084, 0.0076];

/// How the thumb goes: towards a point given from the item's centre in the hand's directions
/// (across the palm towards the fingers, away from the palm, towards the index).
#[derive(Clone, Copy)]
enum Thumb {
    To(f32, f32, f32),
    /// Across the bent fingers, as in a fist
    OverFingers,
}

#[derive(Clone, Copy)]
struct Hold {
    name: &'static str,
    /// Radius of what the fingers close around.
    radius: f32,
    /// Degrees by which the held axis leans towards the fingers on the index side.
    lean: f32,
    /// How the item's axes lie: degrees from "-z is the held axis" (haft) to "y is the held axis" (pistol).
    turn: f32,
    /// Moves the held thing along the palm towards the fingers and along its axis, metres.
    shift: Vec2,
    /// Fixed bend of a finger's joints in degrees instead of wrapping; index to little.
    fixed: [Option<[f32; 3]>; 4],
    thumb: Thumb,
}

impl Hold {
    /// The same for something round of another thickness.
    fn of(&self, name: &'static str, radius: f32) -> Self {
        Self { name, radius, ..*self }
    }
}

const WRAP: [Option<[f32; 3]>; 4] = [None; 4];

const HOLDS: &[Hold] = &[
    Hold { name: "grip_haft", radius: 0.0135, lean: 16.0, turn: 0.0, shift: vec2(0.0, 0.0), fixed: WRAP, thumb: Thumb::To(0.004, 0.036, 0.012) },
    Hold { name: "grip_thick", radius: 0.023, lean: 16.0, turn: 0.0, shift: vec2(0.0, 0.0), fixed: WRAP, thumb: Thumb::To(0.006, 0.042, 0.014) },
    Hold { name: "grip_pistol", radius: 0.015, lean: 12.0, turn: 108.0, shift: vec2(0.0, 0.03), fixed: [Some([38.0, 42.0, 22.0]), None, None, None], thumb: Thumb::To(0.054, 0.022, 0.03) },
    Hold { name: "grip_fore", radius: 0.026, lean: 30.0, turn: 0.0, shift: vec2(0.004, 0.0), fixed: WRAP, thumb: Thumb::To(-0.004, 0.02, 0.05) },
    Hold { name: "grip_bow", radius: 0.0155, lean: 4.0, turn: 90.0, shift: vec2(-0.004, 0.0), fixed: WRAP, thumb: Thumb::To(0.02, 0.026, 0.02) },
    Hold { name: "grip_string", radius: 0.003, lean: 0.0, turn: 90.0, shift: vec2(0.052, 0.0), fixed: [Some([20.0, 78.0, 38.0]), Some([22.0, 80.0, 38.0]), Some([26.0, 80.0, 36.0]), Some([40.0, 85.0, 40.0])], thumb: Thumb::To(-0.03, 0.018, 0.02) },
    Hold { name: "grip_wide", radius: 0.036, lean: 8.0, turn: 90.0, shift: vec2(0.012, 0.0), fixed: WRAP, thumb: Thumb::To(0.0, 0.05, 0.03) },
    Hold { name: "grip_fist", radius: 0.007, lean: 6.0, turn: 90.0, shift: vec2(0.0, 0.0), fixed: [Some([72.0, 90.0, 34.0]), Some([74.0, 92.0, 36.0]), Some([76.0, 92.0, 36.0]), Some([78.0, 90.0, 34.0])], thumb: Thumb::OverFingers },
    Hold { name: "grip_open", radius: 0.03, lean: 0.0, turn: 90.0, shift: vec2(0.02, 0.0), fixed: [Some([16.0, 20.0, 10.0]), Some([22.0, 25.0, 13.0]), Some([27.0, 29.0, 15.0]), Some([32.0, 32.0, 17.0])], thumb: Thumb::To(0.0, 0.04, 0.05) },
    Hold { name: "grip_palm", radius: 0.045, lean: 0.0, turn: 90.0, shift: vec2(0.02, 0.0), fixed: [Some([12.0, 26.0, 14.0]), Some([13.0, 28.0, 15.0]), Some([16.0, 29.0, 16.0]), Some([22.0, 30.0, 18.0])], thumb: Thumb::To(-0.005, 0.03, 0.062) },
];

/// Round things of any thickness, millimetres. `held.c` picks the closest for items without a grip of their own.
const STICKS: [(&str, f32); 6] =
    [("grip_stick_06", 6.0), ("grip_stick_10", 10.0), ("grip_stick_14", 14.0), ("grip_stick_18", 18.0), ("grip_stick_22", 22.0), ("grip_stick_26", 26.0)];
const CARRIED: [(&str, f32); 7] = [
    ("grip_carry_10", 10.0),
    ("grip_carry_16", 16.0),
    ("grip_carry_22", 22.0),
    ("grip_carry_28", 28.0),
    ("grip_carry_34", 34.0),
    ("grip_carry_40", 40.0),
    ("grip_carry_46", 46.0),
];

/// Something flat taken by its edge, half its thickness in millimetres. The grip is `EDGE` inside the edge and the
/// thing goes `ASIDE` from there, degrees from left to forward. The hand itself points down from it: the game holds the
/// thing upright, then the wrist is straight.
const FLAT: [(&str, f32); 5] = [("grip_flat_03", 3.0), ("grip_flat_08", 8.0), ("grip_flat_14", 14.0), ("grip_flat_20", 20.0), ("grip_flat_26", 26.0)];
const EDGE: f32 = 0.028;
const ASIDE: f32 = -55.0;

/// Where on an item a hand closes, metres, and how the hand is turned there, degrees as in `held.c`.
#[derive(Clone, Copy)]
pub struct Spot(pub &'static str, pub [f32; 3], pub [f32; 3]);

const NO_TURN: [f32; 3] = [0.0; 3];
/// A shaft along z, `y` above the item's origin.
const fn haft(y: f32) -> Spot {
    Spot("grip_haft", [0.0, y, 0.0], NO_TURN)
}
/// A pistol grip whose middle, between middle and ring finger, is here.
const fn grip(y: f32, z: f32) -> Spot {
    Spot("grip_pistol", [0.0, y, z], NO_TURN)
}
/// The wrist of a stock or a bar: held like a grip that is tipped forward.
const fn stock(y: f32, z: f32, tip: f32) -> Spot {
    Spot("grip_pistol", [0.0, y, z], [-tip, 0.0, 0.0])
}
/// The grip most of the guns share.
const GUN: Spot = grip(-0.038, 0.024);
const fn shaft(z: f32, roll: f32) -> Option<Spot> {
    Some(Spot("grip_haft", [0.0, 0.0, z], [0.0, 0.0, roll]))
}
const fn fore(y: f32, z: f32) -> Option<Spot> {
    Some(Spot("grip_fore", [0.0, y, z], [0.0, 0.0, 72.0]))
}
/// An upright grip under the barrel.
const fn post(y: f32, z: f32) -> Option<Spot> {
    Some(Spot("grip_haft", [0.0, y, z], [90.0, 0.0, 0.0]))
}

/// Items with a clip of their own, in which both hands close around the real shape: main hand, other hand.
/// A test compares the places of the other hand with those in `held.c`.
pub const ITEMS: &[(&str, Spot, Option<Spot>)] = &[
    ("tool_hatchet_stone", haft(0.0), None),
    ("tool_hatchet_metal", haft(0.032), None),
    ("tool_hammer", haft(-0.006), None),
    ("tool_hammer_stone", haft(0.0), None),
    ("tool_wrench", haft(0.021), None),
    ("tool_sickle", haft(0.0), None),
    ("tool_knife", haft(0.0), None),
    ("tool_knife_stone", haft(0.0), None),
    ("wpn_dagger_bone", haft(0.0), None),
    ("tool_pickaxe_stone", haft(0.004), shaft(-0.2, 0.0)),
    ("tool_pickaxe_metal", haft(-0.01), shaft(-0.22, 0.0)),
    ("tool_shovel", haft(0.006), shaft(-0.2, 0.0)),
    ("tool_shovel_wood", haft(0.0), shaft(-0.2, 0.0)),
    ("tool_torch", haft(0.0), None),
    ("tool_flashlight", Spot("grip_thick", [0.0, 0.003, 0.0], NO_TURN), None),
    ("tool_scanner", GUN, None),
    ("tool_drill", grip(0.002, 0.049), None),
    ("tool_chainsaw", stock(0.046, -0.005, 60.0), Some(Spot("grip_thick", [-0.094, 0.03, -0.2], [90.0, 0.0, 0.0]))),
    ("wpn_club", haft(0.0), None),
    ("wpn_mace", haft(0.0), None),
    ("wpn_sword", haft(-0.003), None),
    ("wpn_machete", haft(0.004), None),
    ("wpn_arc_blade", haft(0.0), None),
    ("wpn_spear_stone", haft(0.0), shaft(-0.26, 100.0)),
    ("wpn_spear_metal", haft(0.0), shaft(-0.26, 100.0)),
    ("wpn_sling", haft(0.0), None),
    ("wpn_grenade", Spot("grip_wide", [0.0, 0.0, 0.0], NO_TURN), None),
    ("wpn_molotov", Spot("grip_wide", [0.0, 0.0, -0.007], NO_TURN), None),
    // By the rim, like a plate
    ("wpn_mine", Spot("grip_wide", [0.064, 0.012, 0.092], [-90.0, ASIDE, 0.0]), None),
    ("wpn_bow", Spot("grip_bow", [0.0, 0.0, 0.0], NO_TURN), None),
    ("wpn_bow_compound", Spot("grip_bow", [0.0, -0.012, 0.008], NO_TURN), None),
    ("wpn_crossbow", GUN, fore(0.024, -0.26)),
    ("wpn_pipe_pistol", GUN, None),
    ("wpn_revolver", grip(-0.045, 0.028), None),
    ("wpn_pistol", grip(-0.018, 0.014), None),
    ("wpn_laser_pistol", GUN, None),
    ("wpn_smg", GUN, fore(0.045, -0.2)),
    ("wpn_rifle_auto", GUN, post(-0.002, -0.33)),
    ("wpn_rifle_bolt", stock(0.038, 0.057, 48.0), fore(0.07, -0.33)),
    ("wpn_sniper", stock(0.038, 0.057, 48.0), fore(0.065, -0.33)),
    ("wpn_shotgun", stock(0.014, 0.05, 46.0), fore(0.02, -0.36)),
    ("wpn_flamethrower", grip(-0.038, 0.084), Some(Spot("grip_haft", [0.0, -0.045, -0.327], [90.0, 0.0, -50.0]))),
    ("wpn_launcher", GUN, post(-0.018, -0.225)),
    ("wpn_coilgun", GUN, fore(0.055, -0.32)),
    ("wpn_laser_rifle", GUN, fore(0.055, -0.32)),
    ("wpn_plasma_rifle", GUN, fore(0.03, -0.28)),
    ("wpn_tesla", GUN, fore(0.067, -0.28)),
    ("wpn_railgun", GUN, fore(0.055, -0.34)),
];

impl Spot {
    fn turn(&self) -> Quat {
        crate::biped::euler(self.2[0], self.2[1], self.2[2])
    }
}

/// The shapes of `ITEMS` around the main hand and the other one, each as seen from its spot.
static SHAPES: LazyLock<Vec<[Vec<[Vec3; 3]>; 2]>> = LazyLock::new(|| {
    ITEMS
        .par_iter()
        .map(|&(name, main, other)| {
            let whole: Vec<[Vec3; 3]> = super::raw(name).parts.iter().flat_map(|p| triangles(&p.mesh)).collect();
            [main, other.unwrap_or(main)].map(|spot| seen_from(&spot, &whole))
        })
        .collect()
});

fn triangles(m: &MeshData) -> impl Iterator<Item = [Vec3; 3]> {
    m.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| m.pos[i as usize]))
}

/// The part of a shape that a hand at the spot can reach.
fn seen_from(spot: &Spot, whole: &[[Vec3; 3]]) -> Vec<[Vec3; 3]> {
    let here = whole.iter().map(|t| t.map(|p| spot.turn().inverse() * (p - Vec3::from(spot.1))));
    here.filter(|t| t[0].min(t[1]).min(t[2]).max(-t[0].max(t[1]).max(t[2])).max_element() < REACH).collect()
}

/// Farther than this from its middle no finger gets, metres.
const REACH: f32 = 0.11;

/// Distance to the surface of something up to `NEAR`, worked out on a grid as far as it is asked for.
struct Solid {
    triangles: Vec<[Vec3; 3]>,
    /// Those near each cube of side `NEAR`
    close: HashMap<[i32; 3], Vec<u32>>,
    middle: Vec3,
    known: RefCell<HashMap<[i32; 3], f32>>,
}

impl Solid {
    const CELL: f32 = 0.002;
    const NEAR: f32 = 0.014;

    fn new(triangles: Vec<[Vec3; 3]>, middle: Vec3) -> Self {
        let mut close: HashMap<[i32; 3], Vec<u32>> = HashMap::new();
        for (i, t) in triangles.iter().enumerate() {
            let cube = |p: Vec3| ((p - middle).clamp(Vec3::splat(-REACH), Vec3::splat(REACH)) / Self::NEAR).floor().to_array().map(|v| v as i32);
            let lo = cube(t[0].min(t[1]).min(t[2]) - Self::NEAR);
            let hi = cube(t[0].max(t[1]).max(t[2]) + Self::NEAR);
            for x in lo[0]..=hi[0] {
                for y in lo[1]..=hi[1] {
                    for z in lo[2]..=hi[2] {
                        close.entry([x, y, z]).or_default().push(i as u32);
                    }
                }
            }
        }
        Self { triangles, close, middle, known: RefCell::default() }
    }

    fn node(&self, at: [i32; 3]) -> f32 {
        *self.known.borrow_mut().entry(at).or_insert_with(|| {
            let q = Vec3::from(at.map(|v| v as f32)) * Self::CELL;
            let near = self.close.get(&(q / Self::NEAR).floor().to_array().map(|v| v as i32));
            near.into_iter().flatten().map(|&i| to_triangle(self.middle + q, &self.triangles[i as usize])).fold(Self::NEAR.powi(2), f32::min).sqrt()
        })
    }

    fn distance(&self, p: Vec3) -> f32 {
        let q = (p - self.middle) / Self::CELL;
        let (low, f) = (q.floor(), q - q.floor());
        let i = low.to_array().map(|v| v as i32);
        (0..8)
            .map(|c| {
                let d = [c & 1, c >> 1 & 1, c >> 2];
                let w = (0..3).map(|k| if d[k] == 1 { f[k] } else { 1.0 - f[k] }).product::<f32>();
                if w < 1e-4 { 0.0 } else { w * self.node([i[0] + d[0], i[1] + d[1], i[2] + d[2]]) }
            })
            .sum()
    }

    /// How close a bone comes, from `from` on.
    fn gap(&self, a: Vec3, b: Vec3, from: f32) -> f32 {
        (0..=8).map(|i| self.distance(a.lerp(b, from + (1.0 - from) * i as f32 / 8.0))).fold(f32::INFINITY, f32::min)
    }

    /// Where a ray meets the surface first.
    fn hit(&self, from: Vec3, dir: Vec3) -> Option<f32> {
        let one = |t: &[Vec3; 3]| {
            let (e1, e2) = (t[1] - t[0], t[2] - t[0]);
            let p = dir.cross(e2);
            let det = e1.dot(p);
            if det.abs() < 1e-14 {
                return None;
            }
            let s = from - t[0];
            let u = s.dot(p) / det;
            let q = s.cross(e1);
            let v = dir.dot(q) / det;
            let far = e2.dot(q) / det;
            (u >= 0.0 && v >= 0.0 && u + v <= 1.0 && far > 0.0).then_some(far)
        };
        self.triangles.iter().filter_map(one).min_by(f32::total_cmp)
    }
}

/// Squared distance between a point and a triangle.
fn to_triangle(p: Vec3, t: &[Vec3; 3]) -> f32 {
    let edge = |a: Vec3, b: Vec3| {
        let d = b - a;
        p.distance_squared(a + d * ((p - a).dot(d) / d.length_squared().max(1e-14)).clamp(0.0, 1.0))
    };
    let n = (t[1] - t[0]).cross(t[2] - t[0]);
    let inside = (0..3).all(|i| (t[(i + 1) % 3] - t[i]).cross(p - t[i]).dot(n) >= 0.0);
    if inside && n.length_squared() > 1e-18 {
        return (p - t[0]).dot(n).powi(2) / n.length_squared();
    }
    edge(t[0], t[1]).min(edge(t[1], t[2])).min(edge(t[2], t[0]))
}

/// Clips of the arms: `idle` and `aim` as rough poses of the whole arm, then the holds.
pub fn skeleton() -> Skeleton {
    let mut s = holds(&CAST.survivor);
    for (name, from) in [("idle", "grip_open"), ("aim", "grip_pistol")] {
        let frames = s.clips.iter().find(|c| c.name == from).expect("listed above").frames.clone();
        s.clips.push(Clip { name: name.into(), looped: true, frames });
    }
    s
}

/// The holds of somebody's hands.
pub fn holds(h: &Human) -> Skeleton {
    let mut s = h.arm_skeleton();
    let bind = s.bind();
    let find = |name: &str| HOLDS.iter().find(|h| h.name == name).expect("listed above");
    // Fingers are never quite still.
    let clip = |name: &str, pose: Vec<Key>| Clip { name: name.into(), looped: true, frames: vec![pose; 2] };
    let round = STICKS.iter().map(|&(n, r)| find("grip_haft").of(n, r * 0.001)).chain(CARRIED.iter().map(|&(n, r)| find("grip_wide").of(n, r * 0.001)));
    let mut clips: Vec<Clip> = HOLDS
        .iter()
        .copied()
        .chain(round)
        .map(|hold| {
            let mut pose = bind.clone();
            for right in [false, true] {
                close(&s, h, right, &hold, None, &mut pose);
            }
            clip(hold.name, pose)
        })
        .collect();
    let around = |name: &str, main: &Spot, other: &Option<Spot>, shape: &[Vec<[Vec3; 3]>; 2]| {
        let mut pose = bind.clone();
        // A bow is in the left hand
        let left = main.0 == "grip_bow";
        // The place counts, not where the usual grip would be
        let hold = |spot: &Spot| Hold { shift: vec2(find(spot.0).shift.x, 0.0), ..*find(spot.0) };
        close(&s, h, !left, &hold(main), Some(&shape[0]), &mut pose);
        // The grip bone of the main hand is where the item's origin goes
        let k = &mut pose[s.find(if left { "grip_l" } else { "grip_r" })];
        k.rot = (k.rot * main.turn().inverse()).normalize();
        k.pos -= k.rot * Vec3::from(main.1);
        close(&s, h, left, &hold(&other.unwrap_or(*main)), Some(&shape[1]), &mut pose);
        clip(name, pose)
    };
    clips.par_extend(ITEMS.par_iter().zip(&*SHAPES).map(|((name, main, other), shape)| around(name, main, other, shape)));
    clips.par_extend(FLAT.par_iter().map(|&(name, half)| {
        let spot = Spot("grip_wide", [0.0; 3], [-90.0, 0.0, 0.0]);
        let slab = cube_mesh(vec3(EDGE - 0.1, 0.0, 0.0), vec3(0.1, half * 0.001, 0.12), 0.0, None);
        let slab = seen_from(&spot, &triangles(&slab).collect::<Vec<_>>());
        around(name, &Spot(spot.0, spot.1, [-90.0, ASIDE, 0.0]), &None, &[slab.clone(), slab])
    }));
    s.clips = clips;
    s
}

/// The same holds for bodies, `arms` is `holds` or `skeleton`.
pub fn body_clips(arms: &Skeleton, body: &Skeleton) -> Vec<Clip> {
    let hands: Vec<(usize, usize)> =
        ["l", "r"].iter().flat_map(|s| (body.find(&format!("thumb1_{s}"))..=body.find(&format!("grip_{s}"))).map(|i| (i, arms.find(&body.bones[i].name)))).collect();
    let holds = arms.clips.iter().filter(|c| c.name != "idle" && c.name != "aim");
    holds
        .map(|hold| {
            let mut pose = body.bind();
            hands.iter().for_each(|&(to, at)| pose[to] = hold.frames[0][at]);
            Clip { name: hold.name.clone(), looped: true, frames: vec![pose; 2] }
        })
        .collect()
}

/// Turns of the finger joints of an empty hand, thumb first, each in the frame of the bone before.
/// 0 is relaxed, 1 a fist.
pub fn curled(h: &Human, right: bool, curl: f32) -> [[Quat; 3]; 5] {
    let hand = h.hand(right);
    std::array::from_fn(|f| {
        let j = h.finger(right, f);
        if f == 0 {
            // The turns that `thumb` finds for a fist
            let hinge = (j[2] - j[1]).normalize().cross((-hand.up + hand.palm * 0.35).normalize()).normalize();
            let twist = (j[1] - j[0]).normalize();
            let lift = hinge.cross(twist).normalize();
            let (c, s) = (curl, if right { curl } else { -curl });
            return [turned(lift, 18.0 * s) * turned(hinge, 6.0 + 18.0 * c) * turned(twist, -30.0 * s), turned(hinge, 6.0 + 32.0 * c), turned(hinge, 8.0 + 14.0 * c)];
        }
        let dir = (j[1] - j[0]).normalize();
        let fan = turned(dir.cross(hand.up), dir.dot(hand.up).asin().to_degrees() * -0.75 * (0.35 + curl).min(1.0));
        let hinge = (fan * dir).cross(hand.palm).normalize();
        // At rest the little finger is bent the most.
        let lazy = 1.0 + (f as f32 - 2.0) * 0.2 * (1.0 - curl);
        let bend = [6.0 + 66.0 * curl, 10.0 + 86.0 * curl, 6.0 + 46.0 * curl].map(|a| turned(hinge, a * lazy));
        [bend[0] * fan, bend[1], bend[2]]
    })
}

/// Turns a vector around an axis by degrees.
fn turned(axis: Vec3, degrees: f32) -> Quat {
    Quat::from_axis_angle(axis.normalize_or(Vec3::Y), degrees.to_radians())
}

/// Distance between a bone and the held axis at its closest, from `from` on.
fn gap(a: Vec3, b: Vec3, at: Vec3, axis: Vec3, from: f32) -> f32 {
    (0..=8)
        .map(|i| a.lerp(b, from + (1.0 - from) * i as f32 / 8.0))
        .map(|p| (p - at).reject_from(axis).length())
        .fold(f32::INFINITY, f32::min)
}

/// Lays the fingers of a hand around the held thing and puts the grip where the item goes. Without a `shape` it is round.
fn close(s: &Skeleton, h: &Human, right: bool, hold: &Hold, shape: Option<&[[Vec3; 3]]>, pose: &mut [Key]) {
    let side = if right { "_r" } else { "_l" };
    let hand: Hand = h.hand(right);
    let lean = hold.lean.to_radians();
    let axis = (hand.up * lean.cos() + hand.forward * lean.sin()).normalize();
    let across = hand.forward.reject_from(axis).normalize();
    let touch = hand.knuckles - hand.forward * 0.012 + hand.palm * PALM + across * hold.shift.x;
    let turn = grip_turn(hold, axis, across);
    // The palm lies on it, wherever its surface is on that side
    let mut thick = hold.radius;
    let solid = shape.map(|shape| {
        let lay = |at: Vec3| shape.iter().map(|t| t.map(|p| at + axis * hold.shift.y + turn * p)).collect::<Vec<_>>();
        let probe = Solid::new(lay(Vec3::ZERO), Vec3::ZERO);
        let rays = (-3..=3).flat_map(|i| (-2..=2).map(move |k| axis * (i as f32 * 0.01) + across * (k as f32 * 0.005)));
        let mut depth: Vec<f32> = rays.filter_map(|o| probe.hit(o - hand.palm * REACH, hand.palm)).map(|d| REACH - d).collect();
        depth.sort_by(f32::total_cmp);
        if let Some(d) = depth.get(depth.len() * 4 / 5) {
            thick = d.clamp(-0.02, 0.06);
        }
        let centre = touch + hand.palm * thick;
        Solid::new(lay(centre), centre)
    });
    let centre = touch + hand.palm * thick;
    let hold = &Hold { radius: thick.max(0.006), ..*hold };
    let mut segments: Vec<(Vec3, Vec3, f32)> = Vec::new();
    for f in 1..5 {
        let j = h.finger(right, f);
        let dir = (j[1] - j[0]).normalize();
        // Fingers close up when they bend.
        let spread = dir.dot(hand.up).asin();
        let fan = Quat::from_axis_angle(dir.cross(hand.up).normalize(), -spread * 0.75);
        let dir = fan * dir;
        let hinge = dir.cross(hand.palm).normalize();
        let mut world = fan;
        let mut from = j[0];
        // A finger that would miss it, past the end of a handle, bends as if it went on
        let mut real = solid.as_ref();
        if let Some(solid) = real {
            let (mut q, mut at, mut near) = (fan, j[0], f32::INFINITY);
            for k in 0..3 {
                let bone = j[k + 1] - j[k];
                for a in 0..=[88, 104, 62][k] / 4 {
                    near = near.min(solid.gap(at, at + turned(hinge, a as f32 * 4.0) * q * bone, 0.2) - FINGER[k]);
                }
                q = turned(hinge, [50.0, 60.0, 30.0][k]) * q;
                at += q * bone;
            }
            if near > 0.0 {
                real = None;
            }
        }
        for k in 0..3 {
            let bone = j[k + 1] - j[k];
            let limit = [88.0f32, 104.0, 62.0][k];
            let angle = hold.fixed[f - 1].map_or_else(
                || {
                    let mut a: f32 = if k == 0 { -8.0 } else { 4.0 };
                    while a < limit {
                        let end = from + turned(hinge, a + 1.5) * world * bone;
                        let start = if k == 0 { 0.45 } else { 0.2 };
                        let free = real.map_or_else(|| gap(from, end, centre, axis, start) - hold.radius, |s| s.gap(from, end, start));
                        if free < FINGER[k] - 0.002 {
                            break;
                        }
                        a += 1.5;
                    }
                    a
                },
                |fixed| fixed[k],
            );
            let before = world;
            world = turned(hinge, angle) * world;
            let id = s.find(&format!("{}{}{side}", ["index", "middle", "ring", "little"][f - 1], k + 1));
            // The first joint also takes the fan.
            pose[id].rot = if k == 0 { world } else { before.inverse() * world }.normalize();
            let to = from + world * bone;
            segments.push((from, to, FINGER[k]));
            from = to;
        }
    }
    thumb(s, h, right, hold, (centre, axis, across), solid.as_ref(), &segments, pose);

    let id = s.find(&format!("grip{side}"));
    let wrist = h.arm_skeleton().world(&s.bind())[s.find(&format!("hand{side}"))].translation;
    pose[id] = Key { pos: centre + axis * hold.shift.y - Vec3::from(wrist), rot: turn };
}

/// How the item's axes lie in the hand.
fn grip_turn(hold: &Hold, axis: Vec3, across: Vec3) -> Quat {
    // For a haft -z runs along the axis and -y towards the fingers, a pistol is turned from there.
    let (y, z) = (-across, -axis);
    (Quat::from_mat3(&Mat3::from_cols(y.cross(z), y, z)) * Quat::from_rotation_x(-hold.turn.to_radians())).normalize()
}

/// Searches the bend of the thumb that brings its tip to the target without cutting through anything.
fn thumb(s: &Skeleton, h: &Human, right: bool, hold: &Hold, (centre, axis, across): (Vec3, Vec3, Vec3), solid: Option<&Solid>, fingers: &[(Vec3, Vec3, f32)], pose: &mut [Key]) {
    let side = if right { "_r" } else { "_l" };
    let hand = h.hand(right);
    let j = h.finger(right, 0);
    let target = match hold.thumb {
        Thumb::To(x, y, z) => centre + across * x + hand.palm * y + axis * z,
        Thumb::OverFingers => {
            // Halfway down the middle bones of index and middle finger, on their outside
            let on = |f: usize| fingers[f * 3 + 1].0.lerp(fingers[f * 3 + 1].1, 0.55);
            on(0).lerp(on(1), 1.35) + hand.palm * (FINGER[1] + 0.0085)
        }
    };
    let dir = (j[2] - j[1]).normalize();
    // The thumb bends towards the little finger.
    let hinge = dir.cross((-hand.up + hand.palm * 0.35).normalize()).normalize();
    let twist = (j[1] - j[0]).normalize();
    let lift = hinge.cross(twist).normalize();
    let solve = |a: [f32; 5]| {
        let q1 = turned(lift, a[0]) * turned(hinge, a[1]) * turned(twist, a[2]);
        let q2 = q1 * turned(hinge, a[3]);
        let q3 = q2 * turned(hinge, a[4]);
        let p1 = j[0] + q1 * (j[1] - j[0]);
        let p2 = p1 + q2 * (j[2] - j[1]);
        (q1, q2, q3, [j[0], p1, p2, p2 + q3 * (j[3] - j[2])])
    };
    let cost = |a: [f32; 5]| {
        let (.., p) = solve(a);
        let mut c = p[3].distance_squared(target) * 4e4;
        for k in 1..3 {
            let r = [0.0, 0.0105, 0.0095][k];
            let free = solid.map_or_else(|| gap(p[k], p[k + 1], centre, axis, 0.0) - hold.radius, |s| s.gap(p[k], p[k + 1], 0.0));
            let deep = (r - free).max(0.0);
            c += deep * deep * 4e5;
            for f in fingers {
                for i in 0..=4 {
                    let q = p[k].lerp(p[k + 1], i as f32 / 4.0);
                    let near = (0..=6).map(|n| f.0.lerp(f.1, n as f32 / 6.0).distance(q)).fold(f32::INFINITY, f32::min);
                    let deep = (f.2 + r - near).max(0.0);
                    c += deep * deep * 1.5e5;
                }
            }
        }
        c + a.iter().zip([26.0f32, 26.0, 20.0, 40.0, 50.0]).map(|(a, w)| (a / w).powi(2)).sum::<f32>() * 0.12
    };
    let (lo, hi) = ([-60.0f32, -30.0, -60.0, -5.0, -8.0], [60.0f32, 60.0, 60.0, 60.0, 80.0]);
    // From several poses, as it can get stuck behind a finger
    let search = |start: [f32; 5]| {
        let mut best = (start, cost(start));
        let mut step = 24.0f32;
        while step > 0.4 {
            let mut better = false;
            for i in 0..5 {
                for d in [-step, step] {
                    let mut a = best.0;
                    a[i] = (a[i] + d).clamp(lo[i], hi[i]);
                    let c = cost(a);
                    if c < best.1 - 1e-5 {
                        best = (a, c);
                        better = true;
                    }
                }
            }
            if !better {
                step *= 0.6;
            }
        }
        best
    };
    let starts = [-30.0f32, 0.0, 30.0].into_iter().flat_map(|a| [-20.0f32, 10.0, 40.0].map(|b| [a, b, 0.0, 15.0, 15.0]));
    let best = starts.map(search).min_by(|a, b| a.1.total_cmp(&b.1)).expect("nine starts");
    let (q1, q2, q3, _) = solve(best.0);
    for (k, q) in [q1, q1.inverse() * q2, q2.inverse() * q3].into_iter().enumerate() {
        pose[s.find(&format!("thumb{}{side}", k + 1))].rot = q.normalize();
    }
}

/// Everything a paint needs to know about one hand.
struct Map {
    fingers: [[Vec3; 4]; 5],
    wrist: Vec3,
    elbow: Vec3,
    palm: Vec3,
    up: Vec3,
    forward: Vec3,
}

static HANDS: LazyLock<[Map; 2]> = LazyLock::new(|| {
    let h = &CAST.survivor;
    [false, true].map(|right| {
        let hand = h.hand(right);
        let s = h.arm_skeleton();
        let world = s.world(&s.bind());
        let elbow = world[s.find(if right { "lower_arm_r" } else { "lower_arm_l" })].translation.into();
        Map { fingers: std::array::from_fn(|f| h.finger(right, f)), wrist: hand.wrist, elbow, palm: hand.palm, up: hand.up, forward: hand.forward }
    })
});

fn bump(d: f32, width: f32) -> f32 {
    (-(d / width).powi(2)).exp()
}

/// Distance to a line and how far along it, 0 to 1.
fn along(p: Vec3, a: Vec3, b: Vec3) -> (f32, f32) {
    let d = b - a;
    let t = ((p - a).dot(d) / d.length_squared()).clamp(0.0, 1.0);
    (p.distance(a + d * t), t)
}

/// The direction the back of a finger faces.
fn back(m: &Map, f: usize) -> Vec3 {
    let j = &m.fingers[f];
    let dir = (j[3] - j[2]).normalize();
    let away = if f == 0 { m.up * 0.75 - m.palm * 0.65 - m.forward * 0.1 } else { -m.palm };
    away.reject_from(dir).normalize()
}

/// Pores, wrinkles, veins, nails and the dirt of somebody who sleeps outside.
fn skin_paint(p: Vec3, n: Vec3) -> Touch {
    let m = &HANDS[usize::from(p.x > 0.0)];
    let mut height = 0.0;
    let mut tint = Vec3::ONE;
    let mut rough = 0.0;
    let mut groove: f32 = 0.0;
    // Fine diamond pattern, coarser on the arm
    let (a, b) = worley(p * vec3(1500.0, 1500.0, 1500.0), 0, 3);
    height -= (1.0 - smooth(0.0, 0.32, b - a)) * 0.000_028;
    let (a, b) = worley(p * 620.0, 0, 4);
    height -= (1.0 - smooth(0.0, 0.2, b - a)) * 0.000_035;
    let blotch = fbm(p * 60.0, 3, 0, 21);
    tint *= Vec3::ONE + vec3(0.07, -0.09, -0.11) * blotch;
    tint *= 1.0 + fbm(p * 260.0, 3, 0, 22) * 0.1;

    let finger = (0..5)
        .map(|f| {
            let j = &m.fingers[f];
            let from = usize::from(f == 0);
            let d = (from..3).map(|k| along(p, j[k], j[k + 1]).0).fold(f32::INFINITY, f32::min);
            (f, d)
        })
        .min_by(|a, b| a.1.total_cmp(&b.1))
        .expect("five fingers");
    if finger.1 < 0.017 {
        let f = finger.0;
        let j = &m.fingers[f];
        let out = back(m, f);
        let top = smooth(-0.1, 0.6, n.dot(out));
        let under = smooth(0.1, 0.7, -n.dot(out));
        for k in usize::from(f == 0)..3 {
            let dir = (j[k + 1] - j[k]).normalize();
            let s = (p - j[k]).dot(dir);
            let size = [1.0, 1.0, 0.62][k];
            let warp = noise(p * 260.0, 0, 31) * 0.0011;
            // Folds of loose skin over the joint
            let loose = bump(s, 0.0062 * size) * top;
            let fold = ((s + warp) / (0.0019 * size) * PI).sin().abs();
            let deep = (1.0 - fold).powi(2) * loose;
            height -= deep * 0.000_34 * size;
            groove = groove.max(deep * 0.7);
            tint *= Vec3::ONE.lerp(vec3(1.03, 0.84, 0.79), loose * 0.7 + bump(s, 0.012) * top * 0.25);
            if k > 0 {
                for o in if k == 1 { [-0.0012, 0.0014] } else { [0.0, 0.004] } {
                    let line = bump(s + warp * 0.5 - o, 0.000_65) * under;
                    height -= line * 0.000_42;
                    groove = groove.max(line * 0.6);
                }
            }
        }
        // Blood shows at the tips.
        let dir = (j[3] - j[2]).normalize();
        let s = (j[3] - p).dot(dir);
        tint *= Vec3::ONE.lerp(vec3(1.05, 0.87, 0.83), smooth(0.02, 0.004, s) * (0.4 + 0.6 * under));
        // Ridges of the fingerprint
        let ring = (p - j[3] + dir * 0.008).length();
        height += (ring * TAU / 0.000_62).sin() * 0.000_012 * under * smooth(0.024, 0.014, s);
        // Nail
        let wide = [0.0072f32, 0.0056, 0.006, 0.0056, 0.0046][f];
        let long = [0.0135f32, 0.011, 0.0118, 0.0112, 0.0092][f];
        let cross = dir.cross(out).normalize();
        let (u, v) = ((p - j[3]).dot(cross) / wide, (s - long * 0.42) / (long * 0.56));
        let shape = (u.abs().powf(2.6) + v.abs().powf(2.6)).powf(1.0 / 2.6);
        let nail = smooth(1.04, 0.96, shape) * smooth(0.25, 0.5, n.dot(out));
        let rim = bump(shape - 1.06, 0.07) * smooth(0.2, 0.5, n.dot(out));
        height -= rim * 0.000_3;
        height += nail * (0.000_1 + (u * 40.0).sin() * 0.000_004);
        groove = groove.max(rim * 0.85);
        let edge = nail * smooth(-0.72, -0.86, v);
        let moon = nail * smooth(0.55, 0.75, v + u * u * 0.3);
        let plate = vec3(1.12, 0.98, 0.95).lerp(vec3(1.25, 1.3, 1.32), moon * 0.6).lerp(vec3(1.0, 0.98, 0.85), edge);
        tint = tint.lerp(plate, nail);
        rough -= nail * 0.24;
        groove *= 1.0 - nail * 0.9;
        groove = groove.max(edge * 0.5 * smooth(-0.2, 0.5, noise(p * 700.0, 0, 5)));
        height *= 1.0 - nail * 0.6;
    } else {
        let forearm = (p - m.wrist).dot((m.elbow - m.wrist).normalize());
        let rear = smooth(-0.1, 0.5, -n.dot(m.palm));
        let front = smooth(0.1, 0.6, n.dot(m.palm));
        if forearm < 0.01 {
            // Tendons and veins on the back of the hand
            for f in 1..5 {
                let (d, t) = along(p + m.palm * (p - m.wrist).dot(-m.palm), m.wrist, m.fingers[f][0]);
                let flat = (p - m.wrist).reject_from(m.palm).distance((m.fingers[f][0] - m.wrist).reject_from(m.palm) * t);
                let _ = d;
                height += bump(flat, 0.0021) * 0.000_5 * rear * smooth(0.25, 0.55, t) * smooth(1.0, 0.85, t);
            }
            // Lines of the palm
            let (x, y) = ((p - m.wrist).dot(m.forward), (p - m.wrist).dot(m.up));
            let bend = noise(p * 90.0, 0, 8) * 0.002;
            for line in [
                y - 0.02 + (x - 0.03).powi(2) * 9.0 + bend,
                x - 0.066 + y * 0.35 + bend,
                x - 0.082 - y * 0.2 + y * y * 6.0 + bend,
            ] {
                let l = bump(line, 0.0008) * front * smooth(0.012, 0.03, x);
                height -= l * 0.000_4;
                groove = groove.max(l * 0.6);
            }
            tint *= Vec3::ONE.lerp(vec3(1.06, 0.92, 0.88), front * 0.6);
        }
        // Wrinkles around the wrist
        for o in [-0.004f32, 0.001, 0.007] {
            let l = bump(forearm - o + noise(p * 120.0, 0, 9) * 0.0016, 0.0007) * (0.35 + 0.65 * front);
            height -= l * 0.000_28;
            groove = groove.max(l * 0.35);
        }
        // Veins wander from between the knuckles up the arm.
        let dir = (m.elbow - m.wrist).normalize();
        let along_arm = (p - m.wrist).dot(if forearm < 0.0 { -m.forward } else { dir });
        for (i, y0) in [-0.016f32, 0.001, 0.017].into_iter().enumerate() {
            let wander = noise(vec3(along_arm * 28.0, i as f32 * 9.0, p.x.signum()), 0, 12) * 0.011;
            let y = (p - m.wrist).dot(m.up) * if forearm < 0.0 { 1.0 - along_arm * 4.0 } else { 1.0 };
            let v = bump(y - y0 - wander, 0.0019) * rear * smooth(-0.075, -0.055, along_arm);
            height += v * 0.000_42;
            tint *= Vec3::ONE.lerp(vec3(0.86, 0.97, 1.03), v * 0.55);
        }
        // Hair
        if forearm > 0.0 {
            let q = vec2(p.dot(m.up), p.dot(dir));
            let hair = noise(vec3(q.x * 1500.0 + q.y * 500.0, q.y * 160.0, p.dot(m.palm) * 300.0), 0, 14);
            tint *= 1.0 - smooth(0.5, 0.72, hair) * 0.3 * rear;
        }
    }
    // Dirt sits in the folds and where hands touch the ground, no more than on the hands others see
    let grime = smooth(-0.02, 0.62, fbm(p * 38.0, 4, 0, 41) + fbm(p * 210.0, 3, 0, 42) * 0.45);
    let dirty = (groove * 0.6 + grime * 0.16).min(0.7);
    tint *= Vec3::ONE.lerp(vec3(0.4, 0.31, 0.24), dirty);
    rough += grime * 0.14 - (1.0 - grime) * 0.05 * smooth(-0.3, 0.4, blotch);
    // A few healed scratches
    let cut = noise(vec3(p.dot(m.up) * 90.0, p.dot(m.forward) * 700.0, p.dot(m.palm) * 40.0), 0, 51);
    let cut = smooth(0.66, 0.74, cut) * smooth(0.1, 0.35, noise(p * 30.0, 0, 52));
    tint *= Vec3::ONE.lerp(vec3(0.86, 0.45, 0.4), cut * 0.7);
    height += cut * 0.000_08;
    Touch { height, tint, rough }
}

pub fn paint(name: &str) -> Option<(Paint, u64)> {
    let paint: Paint = match name {
        n if long_sleeves(n) => {
            let hem = if n == "arms_bare" { HER_HEM } else { HIS_CUFF };
            Arc::new(move |p, _| jersey_paint(p, hem))
        }
        "arms_first_person" | "arms_bare" => Arc::new(skin_paint),
        "arms_gloves" => Arc::new(|p, n| glove_paint(p, n, false)),
        "arms_gauntlets" => Arc::new(|p, n| glove_paint(p, n, true)),
        n if n.starts_with("arms_sleeve_") && own(n).is_some() => {
            let o = own(n).expect("just seen");
            Arc::new(move |p, _| own_paint(p, o))
        }
        n if n.starts_with("arms_sleeve_") && coat_cloth(n).is_some() => {
            let oiled = n.ends_with("-rain");
            Arc::new(move |p, _| coat_paint(p, oiled))
        }
        n if n.starts_with("arms_sleeve_") => Arc::new(sleeve_paint),
        _ => return None,
    };
    // Apart from the others', so that they stay as they are when `own_paint` changes
    Some((paint, if own(name).is_some() { 101 } else { 4 }))
}

/// Seams between the fingers, padded knuckles and creases.
fn glove_paint(p: Vec3, n: Vec3, padded: bool) -> Touch {
    let m = &HANDS[usize::from(p.x > 0.0)];
    let mut t = Touch { height: fbm(p * 90.0, 3, 0, 61) * 0.000_25, tint: Vec3::splat(1.0 + 0.25 * fbm(p * 40.0, 3, 0, 62)), rough: 0.0 };
    for f in 0..5 {
        let j = &m.fingers[f];
        let out = back(m, f);
        let d = (usize::from(f == 0)..3).map(|k| along(p, j[k], j[k + 1]).0).fold(f32::INFINITY, f32::min);
        if d > 0.017 {
            continue;
        }
        let dir = (j[2] - j[1]).normalize();
        let sideways = n.dot(dir.cross(out).normalize()).abs();
        // The seam runs along the side of each finger.
        let seam = bump(n.dot(out) - 0.05, 0.09) * smooth(0.5, 0.8, sideways);
        let stitch = ((p.dot(dir) * TAU / 0.0032).sin() * 0.5 + 0.5) * bump(n.dot(out) - 0.35, 0.07) * smooth(0.5, 0.8, sideways);
        t.height += seam * 0.000_5 + stitch * 0.000_25;
        t.tint *= 1.0 - 0.35 * seam;
        for k in 1..3 {
            let s = (p - j[k]).dot((j[k + 1] - j[k]).normalize());
            let fold = (((s + noise(p * 200.0, 0, 63) * 0.001) / 0.0034 * PI).sin().abs()).powf(0.6);
            t.height -= (1.0 - fold) * bump(s, 0.009) * 0.000_6;
            t.tint *= 1.0 - (1.0 - fold) * bump(s, 0.009) * 0.3;
        }
        if padded {
            let s = (p - j[0]).dot((j[1] - j[0]).normalize());
            t.height += smooth(0.012, 0.009, s.abs()) * smooth(0.3, 0.6, n.dot(out)) * 0.0011;
        }
    }
    t
}

/// Directions around an arm: distance along it from the wrist to the elbow and angle.
pub fn sleeve_uv(p: Vec3) -> (f32, f32) {
    let m = &HANDS[usize::from(p.x > 0.0)];
    let dir = (m.elbow - m.wrist).normalize();
    let x = m.up.reject_from(dir).normalize();
    let y = dir.cross(x);
    let q = p - m.wrist;
    (q.dot(dir), q.dot(y).atan2(q.dot(x)))
}

/// The wrist and the direction from there to the elbow.
#[cfg(test)]
pub fn forearm(right: bool) -> (Vec3, Vec3) {
    let m = &HANDS[usize::from(right)];
    (m.wrist, (m.elbow - m.wrist).normalize())
}

/// Fine knit, plain and hardly used, with the hem sewn once around.
fn jersey_paint(p: Vec3, hem: (f32, f32)) -> Touch {
    let (s, a) = sleeve_uv(p);
    let mut t = Touch { height: fbm(p * 60.0, 3, 0, 71) * 0.000_35, tint: Vec3::ONE, rough: 0.0 };
    // Rows of loops along the arm, each a small V
    let row = a * 0.045 / 0.0016;
    let half = (row - row.floor() - 0.5).abs();
    let loops = ((s / 0.0013 + half * 1.2) * TAU).sin() * 0.5 + 0.5;
    let knit = (1.0 - (half * 2.0).powi(4)) * (0.55 + 0.45 * loops);
    t.height += knit * 0.000_04;
    t.tint *= 0.96 + 0.06 * knit;
    let thread = bump(s - hem.1 + 0.003, 0.000_6) * smooth(-0.2, 0.2, (a * 0.045 * TAU / 0.0034).sin());
    t.height += thread * 0.000_2 - bump(s - hem.1 + 0.003, 0.0014) * 0.000_25;
    // A little dirt where the sleeve rubs
    let grime = smooth(0.1, 0.6, fbm(p * 24.0, 4, 0, 72)) * 0.1 + smooth(0.05, hem.0, s) * 0.07;
    t.tint *= Vec3::ONE.lerp(vec3(0.6, 0.53, 0.46), grime);
    t
}

/// The made coat's cloth: a fine twill that its picture is too coarse for, one seam below and a hem. Oilcloth is smooth.
fn coat_paint(p: Vec3, smooth_cloth: bool) -> Touch {
    let (s, a) = sleeve_uv(p);
    let mut t = Touch { height: fbm(p * 55.0, 4, 0, 71) * 0.000_6, tint: Vec3::ONE, rough: 0.0 };
    let around = (a + 2.2) * 0.05;
    if !smooth_cloth {
        let twill = ((around / 0.0011 + s / 0.0016) * TAU).sin() * 0.5 + 0.5;
        t.height += twill * 0.000_035;
        t.tint *= 0.95 + 0.08 * twill;
    }
    t.height -= bump(around, 0.0012) * 0.000_7 + bump(s - COAT_HEM.1, 0.0014) * 0.000_4;
    t.tint *= (1.0 - 0.35 * bump(around, 0.0013)) * (1.0 - 0.25 * bump(s - COAT_HEM.1, 0.0016));
    let thread = bump(around - 0.005, 0.000_6) * smooth(-0.2, 0.2, (s * TAU / 0.0036).sin()) + bump(s - COAT_HEM.1 + 0.004, 0.000_6) * smooth(-0.2, 0.2, (a * 0.05 * TAU / 0.0036).sin());
    t.height += thread * 0.000_25;
    let grime = smooth(0.05, 0.55, fbm(p * 24.0, 4, 0, 72)) * 0.18 + smooth(COAT_HEM.1 + 0.02, COAT_HEM.0, s) * 0.15;
    t.tint *= Vec3::ONE.lerp(vec3(0.5, 0.42, 0.33), grime);
    t
}

/// The made garments of `OWN`: what is seen from close up and their pictures are too coarse for.
fn own_paint(p: Vec3, o: &Own) -> Touch {
    let (s, a) = sleeve_uv(p);
    let mut t = Touch { height: fbm(p * 55.0, 4, 0, 71) * 0.000_6, tint: Vec3::ONE, rough: 0.0 };
    let around = (a + 2.2) * 0.05;
    if o.of == "coat-fur" {
        // Hairs that lie towards the hand, in tufts
        let lie = a + 0.12 * noise(vec3(a.cos() * 3.0, a.sin() * 3.0, s * 40.0), 0, 74);
        let hair = |fine: f32, long: f32, seed: u32| noise(vec3(lie.cos() * fine, lie.sin() * fine, s * long), 0, seed);
        let (tuft, hairs) = (hair(14.0, 60.0, 75), hair(60.0, 130.0, 76));
        t.height += tuft * 0.000_5 + hairs * 0.000_25;
        t.tint *= 1.0 + 0.12 * tuft + 0.16 * hairs;
        return t;
    }
    if o.of == "coat-parka" {
        // A fine weave
        let weave = ((around / 0.0012 * TAU).sin() * (s / 0.0012 * TAU).sin()) * 0.5 + 0.5;
        t.height += weave * 0.000_03;
        t.tint *= 0.97 + 0.06 * weave;
    }
    // The seam where the cuff begins
    t.height -= bump(s - o.hem.1, 0.0014) * 0.000_5;
    t.tint *= 1.0 - 0.3 * bump(s - o.hem.1, 0.0016);
    let thread = bump(s - o.hem.1 + 0.004, 0.000_6) * smooth(-0.2, 0.2, (around * TAU / 0.0036).sin());
    t.height += thread * 0.000_25;
    let grime = smooth(0.05, 0.55, fbm(p * 24.0, 4, 0, 72)) * 0.12 + smooth(o.hem.0 + 0.03, o.hem.0, s) * 0.12;
    t.tint *= Vec3::ONE.lerp(vec3(0.5, 0.42, 0.33), grime);
    t
}

/// Seams with stitches and small wrinkles.
fn sleeve_paint(p: Vec3, n: Vec3) -> Touch {
    let (s, a) = sleeve_uv(p);
    let mut t = Touch { height: 0.0, tint: Vec3::ONE, rough: 0.0 };
    t.height += fbm(p * vec3(70.0, 70.0, 70.0), 4, 0, 71) * 0.000_7;
    let around = (a + 2.2) * 0.045;
    // The long seam on the underside, a double row of thread beside it
    t.height -= bump(around, 0.0009) * 0.0008;
    t.tint *= 1.0 - 0.45 * bump(around, 0.0011);
    for o in [0.004f32, 0.0085] {
        let thread = bump(around - o, 0.000_55) * smooth(-0.2, 0.2, (s * TAU / 0.0036).sin());
        t.height += thread * 0.000_35;
        t.tint *= 1.0 + 0.5 * thread;
    }
    for edge in [CUFF.0 + 0.0045, CUFF.1 - 0.0045] {
        let thread = bump(s - edge, 0.000_55) * smooth(-0.2, 0.2, (a * 0.045 * TAU / 0.0036).sin());
        t.height += thread * 0.000_35 - bump(s - edge, 0.0016) * 0.000_3;
        t.tint *= 1.0 + 0.4 * thread;
    }
    let grime = smooth(0.0, 0.5, fbm(p * 24.0, 4, 0, 72)) * 0.3 + smooth(CUFF.1 + 0.02, CUFF.0, s) * 0.28;
    t.tint *= Vec3::ONE.lerp(vec3(0.5, 0.42, 0.33), grime) * (1.0 + 0.1 * fbm(p * 300.0, 2, 0, 73));
    let _ = n;
    t
}

/// Where the cuff starts and ends, metres from the wrist.
const CUFF: (f32, f32) = (0.035, 0.078);
/// The made shirts go on to the wrist: his has a cuff there, hers a narrow hem.
const HIS_CUFF: (f32, f32) = (0.004, 0.044);
const HER_HEM: (f32, f32) = (0.004, 0.018);
/// The made coat's sleeves end in a plain hem.
const COAT_HEM: (f32, f32) = (0.036, 0.056);
/// Points around a sleeve, and rings to each of the four stretches of an arm.
const FINE: (usize, usize) = (44, 19);

/// Whether these are the sleeves of a made body: hers takes the place of the bare arms.
fn long_sleeves(name: &str) -> bool {
    match name {
        "arms_sleeve_shirt" => crate::made::has("char_man"),
        "arms_bare" => crate::made::has("char_woman"),
        _ => false,
    }
}
/// Where arms and sleeves end, as part of the way from elbow to shoulder. More would get before the eye.
const SLEEVE: f32 = 0.55;

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        // The made bodies wear long sleeves, she too. The game sees by its length that hers is one
        "arms_sleeve_shirt" if long_sleeves(name) => sleeves(b, jersey(false), 0.0062, 0.0066, 0.62, HIS_CUFF, FINE),
        // 4000 triangles, as many as her bare arms have
        "arms_bare" if long_sleeves(name) => sleeves(b, jersey(true), 0.0068, 0.0066, 0.62, HER_HEM, (25, 9)),
        "arms_first_person" | "arms_bare" => {
            b.skeleton = Some(ARMS);
            let id = Mat::register(Mat {
                name: "skin_arms".into(),
                base: Some("file:makehuman_system/skins/young_caucasian_male/young_lightskinned_male_diffuse.png".into()),
                // As light as the lightest hands there are, his and hers: the game's tints only darken
                tint: [0.85, 0.8, 0.861],
                metallic: 0.0,
                rough: 0.74,
                ..Mat::default()
            });
            b.mat_id(id);
            baked(name, cooker::pak::FLAG_SKIN);
            if name == "arms_first_person" {
                b.add_raw(simplify(&CAST.survivor.arm_skin(1, &|p| sleeve_uv(p).0 < CUFF.1 + 0.045), 14000));
            } else {
                // The rest of an arm without a sleeve, reaching a bit under the skin of the hand
                let s = CAST.survivor.arm_skeleton();
                let world = s.world(&s.bind());
                let shoulders = ["upper_arm_l", "upper_arm_r"].map(|n| Vec3::from(world[s.find(n)].translation));
                let mut m = CAST.survivor.arm_skin(1, &|p| {
                    let (right, elbow) = (usize::from(p.x > 0.0), HANDS[usize::from(p.x > 0.0)].elbow);
                    let up = shoulders[right] - elbow;
                    sleeve_uv(p).0 > CUFF.1 + 0.02 && (p - elbow).dot(up) < SLEEVE * up.length_squared()
                });
                m.pos.iter_mut().zip(&m.nrm).for_each(|(p, n)| *p -= *n * 0.0004);
                b.add_raw(simplify(&m, 4000));
            }
        }
        "arms_gloves" | "arms_gauntlets" => {
            b.skeleton = Some(ARMS);
            let heavy = name == "arms_gauntlets";
            b.mat(if heavy { "leather_dark" } else { "leather" });
            let mut m = CAST.survivor.arm_skin(1, &|p| sleeve_uv(p).0 < 0.03);
            for i in 0..m.pos.len() {
                let s = sleeve_uv(m.pos[i]).0;
                // Wider at the wrist, with a hem
                let loose = smooth(-0.02, 0.03, s) * 0.004 + bump(s - 0.027, 0.004) * 0.002;
                m.pos[i] += m.nrm[i] * (if heavy { 0.0026 } else { 0.0016 } + loose);
            }
            let bind = m.pos.clone();
            // Grain and stitches as small as on the gloves others see
            m.uv = bind.iter().zip(&m.nrm).map(|(p, n)| crate::mb::planar_uv(*p, *n) * 1.9).collect();
            b.add_raw(simplify(&m, 13000));
            if heavy {
                plates(b);
                guards(b);
            }
        }
        "arms_sleeve_shirt" => sleeves(b, "cotton_plain", 0.0055, 0.0062, 1.0, CUFF, FINE),
        n if n.starts_with("arms_sleeve_") && own(n).is_some() => {
            let o = own(n).expect("just seen");
            belled(b, coat_cloth(n).expect("it has a cloth"), o.gap, o.fold, o.turns, o.hem, FINE);
        }
        // Wide and without a turned up cuff, as the made coat's are
        "arms_sleeve_coat" | "arms_sleeve_coat-rain" | "arms_sleeve_coat-parka" if crate::made::has("wear_coat") => {
            sleeves(b, coat_cloth(name).expect("one of its looks"), 0.0155, 0.0085, 0.6, COAT_HEM, FINE);
        }
        "arms_sleeve_coat" | "arms_sleeve_coat-fur" => sleeves(b, "leather_tan", 0.0105, 0.0085, 0.75, CUFF, FINE),
        "arms_sleeve_hazmat" => sleeves(b, "hazmat", 0.012, 0.0095, 0.6, CUFF, FINE),
        "arms_sleeve_exo" => {
            sleeves(b, "neoprene", 0.005, 0.0012, 1.4, CUFF, FINE);
            bracers(b);
        }
        _ => return false,
    }
    true
}

/// Names the material that `worn::bake` paints for this model before it does: the first to take a name keeps
/// it, and only so it gets flags, like the one that lights it as skin.
fn baked(name: &str, flags: u32) {
    let key = |map: &str| Some(format!("worn:{name}:{map}"));
    Mat::register(Mat { name: format!("bake_{name}"), base: key("diff"), mr: key("arm"), normal: key("nor"), plant: flags, ..Mat::default() });
}

/// The shirt the made players wear, in a light grey for the game's tint: his is warm, hers lighter and cool.
fn jersey(woman: bool) -> &'static str {
    let (name, tint) = if woman { ("cotton_jersey_w", [0.58, 0.58, 0.62]) } else { ("cotton_jersey", [0.405, 0.367, 0.367]) };
    Mat::register(Mat { name: name.into(), tint, metallic: 0.0, rough: 0.9, ..Mat::default() });
    name
}

/// The looks of the made coat that are its own cloth, in its colour or dyed: tint, roughness and relief. The tints
/// are those of `DYED` in wear.rs times 0.87: this patch of its picture is lighter than its sleeves are.
/// `own_arms_are_the_bodys` compares them.
const COAT: [(&str, &str, [f32; 3], f32, f32); 3] =
    [("", "coat_cloth", [0.87, 0.865, 0.86], 0.91, 0.5), ("-rain", "coat_cloth_rain", [1.99, 1.34, 0.121], 0.455, 0.25), ("-parka", "coat_cloth_parka", [1.09, 0.148, 0.113], 0.91, 0.5)];

/// A made garment with a figure of its own, and how one sees it on oneself.
pub struct Own {
    /// After `arms_sleeve_` and `fold_`, and its file
    pub of: &'static str,
    pub file: &'static str,
    mat: &'static str,
    /// The patch of its picture: corner, side, points to the metre, and what else is done to the colours
    patch: (u32, u32, u32),
    dense: f32,
    ops: &'static str,
    tint: [f32; 3],
    rough: f32,
    metallic: f32,
    /// The sleeve off the skin above the elbow, where it is close to the eye, and at the hand; how deep its folds are
    /// and how many, and the hem or cuff
    gap: (f32, f32),
    fold: f32,
    turns: f32,
    hem: (f32, f32),
}

/// Sizes are those of his sleeves near the wrist, roughness and metal those of the file; the tints are what
/// `made_suit` and `coat::Kind` give the picture, corrected until `own_arms_are_the_bodys` passes.
pub const OWN: [Own; 4] = [
    // Four squares of its quilting, cut in the middle between its seams
    Own { of: "coat-parka", file: "wear_coat-parka", mat: "coat_cloth_quilted", patch: (43, 1407, 112), dense: 818.0, ops: "", tint: [1.0; 3], rough: 0.9, metallic: 0.0, gap: (0.022, 0.028), fold: 0.013, turns: 0.6, hem: (0.004, 0.044) },
    // Plain fur without the pale seams between its pelts. All of its file is metal, which makes it as dark as it is
    Own { of: "coat-fur", file: "wear_coat-fur", mat: "coat_cloth_fur", patch: (172, 1660, 96), dense: 778.0, ops: "", tint: [1.415, 1.33, 1.255], rough: 1.0, metallic: 1.0, gap: (0.022, 0.046), fold: 0.008, turns: 0.5, hem: (0.045, 0.055) },
    Own { of: "hazmat", file: "wear_hazmat", mat: "coat_cloth_suit", patch: (1632, 116, 160), dense: 869.0, ops: "#i2", tint: [1.05, 0.805, 0.57], rough: 0.78, metallic: 0.09, gap: (0.0075, 0.0075), fold: 0.007, turns: 0.6, hem: (0.004, 0.02) },
    // The same suit in grey times a pale blue
    Own { of: "hazmat-cooling", file: "wear_hazmat", mat: "coat_cloth_cooling", patch: (1632, 116, 160), dense: 869.0, ops: "#d100", tint: [2.2, 2.325, 2.45], rough: 0.78, metallic: 0.09, gap: (0.0075, 0.0075), fold: 0.007, turns: 0.6, hem: (0.004, 0.02) },
];

/// The one of `OWN` that a sleeve or a folded piece of this name is, if its file is there.
pub fn own(name: &str) -> Option<&'static Own> {
    let of = name.strip_prefix("arms_sleeve_").or_else(|| name.strip_prefix("fold_"))?;
    OWN.iter().find(|o| o.of == of && crate::made::has(o.file))
}

/// The light fur of the parka's hood, for the collar of the folded one.
pub fn light_fur() -> &'static str {
    let key = |map: &str| Some(format!("made:wear_coat-parka:{map}712,292,40"));
    Mat::register(Mat { name: "coat_cloth_light".into(), base: key("diff#t"), normal: key("nor#n"), rough: 0.9, metallic: 0.0, tile: 80.0 / 818.0, ..Mat::default() });
    "coat_cloth_light"
}

/// The material for sleeves or a folded coat of this name: a patch of the made garment's picture as large as on the
/// body, for the dust coat and its dyed looks one without seams and creases. None without its file.
pub fn coat_cloth(name: &str) -> Option<&'static str> {
    if let Some(o) = own(name) {
        let ((x, y, side), id) = (o.patch, o.file);
        Mat::register(Mat {
            name: o.mat.into(),
            base: Some(format!("made:{id}:diff{}#t{x},{y},{side}", o.ops)),
            normal: Some(format!("made:{id}:nor#n{x},{y},{side}")),
            tint: o.tint,
            rough: o.rough,
            metallic: o.metallic,
            tile: (side * 2) as f32 / o.dense,
            ..Mat::default()
        });
        return Some(o.mat);
    }
    let look = name.strip_prefix("arms_sleeve_coat").or_else(|| name.strip_prefix("fold_coat"))?;
    let &(look, mat, tint, rough, normal_scale) = COAT.iter().find(|c| c.0 == look && crate::made::has("wear_coat"))?;
    Mat::register(Mat {
        name: mat.into(),
        base: Some(format!("made:wear_coat:diff#t96,1152,128{}", if look.is_empty() { "" } else { "#d100" })),
        normal: Some("ph:rough_linen:nor".into()),
        tint,
        rough,
        // As in its file, on all of its cloth
        metallic: 0.4,
        normal_scale,
        // Its picture has 706 texels to the metre
        tile: 256.0 / 706.0,
        ..Mat::default()
    });
    Some(mat)
}

/// Metal over the back of the hand and the first finger bones.
fn plates(b: &mut B) {
    let s = CAST.survivor.arm_skeleton();
    for (right, side) in [(false, "_l"), (true, "_r")] {
        let m = &HANDS[usize::from(right)];
        b.mat("sheet").vary();
        for f in 1..5 {
            let j = &m.fingers[f];
            for k in 0..2 {
                let (a, c) = (j[k], j[k + 1]);
                let dir = (c - a).normalize();
                let x = dir.cross(-m.palm).normalize();
                let q = glam::Affine3A::from_mat3_translation(Mat3::from_cols(x, x.cross(dir).normalize() * -1.0, dir), a.lerp(c, 0.52) - m.palm * 0.0125);
                b.bone(Some(s.find(&format!("{}{}{side}", ["index", "middle", "ring", "little"][f - 1], k + 1)) as u32));
                b.at(q, |b| {
                    b.cube(Vec3::ZERO, vec3(0.0068, 0.0014, a.distance(c) * 0.36), 0.001);
                });
            }
        }
        let c = m.wrist.lerp(m.fingers[2][0], 0.55) - m.palm * 0.0205;
        let q = glam::Affine3A::from_mat3_translation(Mat3::from_cols(m.up, -m.palm, m.up.cross(-m.palm)), c);
        b.bone(Some(s.find(&format!("hand{side}")) as u32));
        b.at(q, |b| {
            b.cube(Vec3::ZERO, vec3(0.029, 0.0018, 0.024), 0.0016);
            for x in [-0.024, 0.024] {
                for z in [-0.019, 0.019] {
                    b.bolt(vec3(x, 0.0018, z), Vec3::Y, 0.0028);
                }
            }
        });
        b.bone(None);
    }
}

/// Composite shells with a light strip on the forearm.
fn bracers(b: &mut B) {
    shells(b, "composite", |b| {
        b.mat("gunmetal").cube(vec3(0.0, 0.0515, 0.0), vec3(0.014, 0.0035, 0.045), 0.002);
        b.mat("glow_cyan").cube(vec3(0.0, 0.0553, 0.0), vec3(0.0022, 0.0006, 0.034), 0.0003);
    });
}

/// The sheet guard of the gauntlets with its row of bolts, as others see it.
fn guards(b: &mut B) {
    shells(b, "rust_light", |b| {
        b.mat("iron_raw");
        for z in [-0.045, -0.012, 0.021, 0.05] {
            b.bolt(vec3(0.0, 0.0452 + (z + 0.064) * 0.0887, z), Vec3::Y, 0.006);
        }
    });
}

/// A shell over the back of each forearm; `more` adds to it in its frame (y outwards, z towards the elbow).
fn shells(b: &mut B, mat: &str, more: impl Fn(&mut B)) {
    let s = CAST.survivor.arm_skeleton();
    for (right, side) in [(false, "_l"), (true, "_r")] {
        let m = &HANDS[usize::from(right)];
        let dir = (m.elbow - m.wrist).normalize();
        let out = (-m.palm).reject_from(dir).normalize();
        let x = out.cross(dir).normalize();
        let q = glam::Affine3A::from_mat3_translation(Mat3::from_cols(x, out, x.cross(out)), m.wrist + dir * 0.13);
        b.bone(Some(s.find(&format!("twist{side}")) as u32));
        b.at(q, |b| {
            let ring = |z: f32, r: f32| -> Vec<Vec3> {
                // This way round the faces look outwards
                (0..=14).map(|i| (0.5 - i as f32 / 14.0) * 3.5).map(|a| vec3(a.sin() * r * 1.05, a.cos() * r, z)).collect()
            };
            let inner = |z: f32, r: f32| ring(z, r).into_iter().rev().collect::<Vec<_>>();
            let shell: Vec<Vec<Vec3>> = [(-0.07, 0.041, 0.037), (-0.064, 0.045, 0.037), (0.06, 0.056, 0.047), (0.066, 0.053, 0.047)]
                .iter()
                .map(|&(z, a, i)| ring(z, a).into_iter().chain(inner(z, i)).collect())
                .collect();
            b.mat(mat).vary().loft(&shell, true, true, 30.0);
            more(b);
        });
        b.bone(None);
    }
}

/// Cloth from above the elbow to a folded cuff, with creases where it is pushed together.
fn sleeves(b: &mut B, mat: &str, gap: f32, fold: f32, turns: f32, hem: (f32, f32), fine: (usize, usize)) {
    belled(b, mat, (gap, gap), fold, turns, hem, fine);
}

/// The same, with `gap` off the skin at its upper end and at the hand.
fn belled(b: &mut B, mat: &str, gap: (f32, f32), fold: f32, turns: f32, hem: (f32, f32), (seg, steps): (usize, usize)) {
    b.skeleton = Some(ARMS);
    b.mat(mat);
    let h = &CAST.survivor;
    let s = h.arm_skeleton();
    let world = s.world(&s.bind());
    let skin = h.arm_skin(0, &|_| true);
    for (right, side) in [(false, "_l"), (true, "_r")] {
        let m = &HANDS[usize::from(right)];
        let shoulder = Vec3::from(world[s.find(&format!("upper_arm{side}"))].translation);
        let path = spline(&[m.elbow.lerp(shoulder, SLEEVE), m.elbow.lerp(shoulder, 0.22), m.elbow.lerp(m.wrist, 0.1), m.elbow.lerp(m.wrist, 0.5), m.wrist + (m.elbow - m.wrist).normalize() * hem.0], steps as u32);
        let total: f32 = path.windows(2).map(|w| w[0].distance(w[1])).sum();
        // Skin radius by station and angle
        let frame = |i: usize| {
            let dir = (path[(i + 1).min(path.len() - 1)] - path[i.saturating_sub(1)]).normalize();
            let x = m.up.reject_from(dir).normalize();
            (dir, x, dir.cross(x))
        };
        // Without the hand: its thumb would hold the end of a sleeve wide open
        let near: Vec<Vec3> = skin.pos.iter().copied().filter(|p| (p.x > 0.0) == right && sleeve_uv(*p).0 > 0.0).collect();
        let radius = |i: usize, a: f32| {
            let (dir, x, y) = frame(i);
            let way = x * a.cos() + y * a.sin();
            near.iter()
                .map(|p| *p - path[i])
                .filter(|q| q.dot(dir).abs() < 0.03)
                .filter(|q| q.reject_from(dir).normalize_or(Vec3::ZERO).dot(way) > 0.9)
                .map(|q| q.reject_from(dir).length())
                .fold(0.02f32, f32::max)
        };
        let length = hem.1 - hem.0;
        // How much the doubled cloth stands out
        let thick = length * 0.128;
        let mut rings: Vec<Vec<Vec3>> = Vec::new();
        let mut done = 0.0;
        let coarse: Vec<Vec<f32>> = (0..path.len()).map(|i| (0..seg).map(|k| radius(i, k as f32 / seg as f32 * TAU)).collect()).collect();
        let at = |i: usize, k: usize| {
            // Cloth hangs evenly, not like skin.
            let mut sum = 0.0;
            for di in -2i32..=2 {
                for dk in -4i32..=4 {
                    sum += coarse[(i as i32 + di).clamp(0, path.len() as i32 - 1) as usize][(k as i32 + dk).rem_euclid(seg as i32) as usize];
                }
            }
            sum / 45.0
        };
        for i in 0..path.len() {
            if i > 0 {
                done += path[i].distance(path[i - 1]);
            }
            let left = total - done;
            let (_, x, y) = frame(i);
            let cuff = smooth(length + 0.002, length - 0.002, left);
            let bunch = bump(left - length - 0.03, 0.035) + 0.8 * bump((path[i] - m.elbow).length(), 0.05) + 0.35;
            let ring = (0..seg).map(|k| {
                let a = k as f32 / seg as f32 * TAU;
                let q = vec3(a.cos() * 0.9, a.sin() * 0.9, left * 34.0 * turns);
                let skew = noise(vec3(a.cos(), a.sin(), left * 9.0), 0, 81 + u32::from(right)) * 1.6;
                // Sharp crests, round valleys
                let crease = (1.0 - noise(q + vec3(0.0, 0.0, skew + a.sin() * 0.7), 0, 83 + u32::from(right)).abs() * 1.9).max(-0.4);
                let crease = crease * crease.abs();
                let r = at(i, k) + (gap.0 + (gap.1 - gap.0) * done / total) + fold * (crease * 0.9 + noise(q * 0.5, 0, 85) * 0.8) * bunch * (1.0 - cuff * 0.75) + cuff * thick;
                path[i] + (x * a.cos() + y * a.sin()) * r
            });
            rings.push(ring.collect());
        }
        // Turned in at the end
        let last = rings.len() - 1;
        let (dir, ..) = frame(last);
        let c = path[last];
        if hem.0 < CUFF.0 {
            // Around the wrist one sees far into it: the inside follows the outside and closes on the arm
            for (i, thin, out) in [(last, 0.0008, 0.0008), (last, 0.0024, 0.0002), (last - steps / 9, 0.003, 0.0)] {
                let ring = rings[i].iter().map(|p| *p - (*p - path[i]).normalize_or(Vec3::ZERO) * thin + dir * out).collect();
                rings.push(ring);
            }
            let i = last - steps / 9 * 2;
            let ring = (0..seg).map(|k| path[i] + (rings[i][k] - path[i]).normalize_or(Vec3::ZERO) * (at(i, k) - 0.005)).collect();
            rings.push(ring);
        } else {
            for (k, back) in [(0.97, -0.0014), (0.9, -0.0005), (0.86, 0.006), (0.84, 0.03)] {
                let ring = rings[last].iter().map(|p| c + (*p - c) * k - dir * back).collect();
                rings.push(ring);
            }
        }
        let mut cloth: MeshData = loft_mesh(&rings, true, false, 75.0);
        if mat.starts_with("coat_cloth") {
            // A picture, so as large as it is. The other cloths are stretched to a metre
            let tile = Mat::get(Mat::by_name(mat)).tile;
            cloth.uv.iter_mut().for_each(|uv| *uv /= tile);
            if OWN.iter().any(|o| o.mat == mat) {
                // Whole repeats around the arm: one would see where quilting or streaks of fur do not meet
                let around = cloth.uv.iter().map(|uv| uv.x).fold(0.0, f32::max);
                cloth.uv.iter_mut().for_each(|uv| uv.x *= around.round().max(1.0) / around);
            }
        }
        let outward = (cloth.pos[0] - path[0]).dot(cloth.nrm[0]) > 0.0;
        if !outward {
            cloth.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
            cloth.nrm.iter_mut().for_each(|n| *n = -*n);
        }
        let bones = ["upper_arm", "lower_arm", "twist"].map(|n| s.find(&format!("{n}{side}")));
        cloth.skin = cloth
            .pos
            .iter()
            .map(|p| {
                let down = (m.elbow - *p).dot((m.elbow - m.wrist).normalize());
                let bend = smooth(-0.045, 0.045, down);
                let reach = m.elbow.distance(m.wrist);
                let turn = smooth(reach * 0.3, reach * 0.75, down);
                skin_from(&[(bones[0], 1.0 - bend), (bones[1], bend * (1.0 - turn)), (bones[2], bend * turn)])
            })
            .collect();
        b.add_raw(cloth);
    }
}
