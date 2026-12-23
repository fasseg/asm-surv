//! The first person arms: skin, sleeves, gloves and a clip for every way to hold something.

use std::f32::consts::{PI, TAU};
use std::sync::{Arc, LazyLock};

use glam::{Mat3, Quat, Vec2, Vec3, vec2, vec3};

use super::chars::{ARMS, CAST};
use crate::worn::{Paint, Touch, smooth};
use crate::human::{Hand, Human};
use crate::mats::Mat;
use crate::mb::{B, MeshData, loft_mesh, spline};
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
    s.clips = HOLDS
        .iter()
        .map(|hold| {
            let mut pose = bind.clone();
            for right in [false, true] {
                close(&s, h, right, hold, &mut pose);
            }
            // Fingers are never quite still.
            let frames = (0..2).map(|_| pose.clone()).collect();
            Clip { name: hold.name.into(), looped: true, frames }
        })
        .collect();
    s
}

/// The same holds for bodies, `arms` is `holds` or `skeleton`.
pub fn body_clips(arms: &Skeleton, body: &Skeleton) -> Vec<Clip> {
    let hands: Vec<(usize, usize)> =
        ["l", "r"].iter().flat_map(|s| (body.find(&format!("thumb1_{s}"))..=body.find(&format!("grip_{s}"))).map(|i| (i, arms.find(&body.bones[i].name)))).collect();
    HOLDS
        .iter()
        .map(|hold| {
            let from = &arms.clips.iter().find(|c| c.name == hold.name).expect("made from the same list").frames[0];
            let mut pose = body.bind();
            hands.iter().for_each(|&(to, at)| pose[to] = from[at]);
            Clip { name: hold.name.into(), looped: true, frames: vec![pose; 2] }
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

/// Lays the fingers of a hand around the held thing and puts the grip where the item goes.
fn close(s: &Skeleton, h: &Human, right: bool, hold: &Hold, pose: &mut [Key]) {
    let side = if right { "_r" } else { "_l" };
    let hand: Hand = h.hand(right);
    let lean = hold.lean.to_radians();
    let axis = (hand.up * lean.cos() + hand.forward * lean.sin()).normalize();
    let across = hand.forward.reject_from(axis).normalize();
    let centre = hand.knuckles - hand.forward * 0.012 + hand.palm * (PALM + hold.radius) + across * hold.shift.x;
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
        for k in 0..3 {
            let bone = j[k + 1] - j[k];
            let limit = [88.0f32, 104.0, 62.0][k];
            let angle = hold.fixed[f - 1].map_or_else(
                || {
                    let mut a: f32 = if k == 0 { -8.0 } else { 4.0 };
                    while a < limit {
                        let end = from + turned(hinge, a + 1.5) * world * bone;
                        if gap(from, end, centre, axis, if k == 0 { 0.45 } else { 0.2 }) < hold.radius + FINGER[k] - 0.003 {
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
    thumb(s, h, right, hold, (centre, axis, across), &segments, pose);

    let turn = hold.turn.to_radians();
    // For a haft -z runs along the axis and -y towards the fingers, a pistol is turned from there.
    let (y, z) = (-across, -axis);
    let q = Mat3::from_cols(y.cross(z), y, z);
    let q = Quat::from_mat3(&q) * Quat::from_rotation_x(-turn);
    let id = s.find(&format!("grip{side}"));
    let wrist = h.arm_skeleton().world(&s.bind())[s.find(&format!("hand{side}"))].translation;
    pose[id] = Key { pos: centre + axis * hold.shift.y - Vec3::from(wrist), rot: q.normalize() };
}

/// Searches the bend of the thumb that brings its tip to the target without cutting through anything.
fn thumb(s: &Skeleton, h: &Human, right: bool, hold: &Hold, (centre, axis, across): (Vec3, Vec3, Vec3), fingers: &[(Vec3, Vec3, f32)], pose: &mut [Key]) {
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
            let deep = (hold.radius + r - gap(p[k], p[k + 1], centre, axis, 0.0)).max(0.0);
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
    // Dirt sits in the folds and where hands touch the ground.
    let grime = smooth(-0.02, 0.62, fbm(p * 38.0, 4, 0, 41) + fbm(p * 210.0, 3, 0, 42) * 0.45);
    let dirty = (groove * 0.85 + grime * 0.42).min(0.88);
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
        "arms_first_person" | "arms_bare" => Arc::new(skin_paint),
        "arms_gloves" => Arc::new(|p, n| glove_paint(p, n, false)),
        "arms_gauntlets" => Arc::new(|p, n| glove_paint(p, n, true)),
        n if n.starts_with("arms_sleeve_") => Arc::new(sleeve_paint),
        _ => return None,
    };
    Some((paint, 3))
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
fn sleeve_uv(p: Vec3) -> (f32, f32) {
    let m = &HANDS[usize::from(p.x > 0.0)];
    let dir = (m.elbow - m.wrist).normalize();
    let x = m.up.reject_from(dir).normalize();
    let y = dir.cross(x);
    let q = p - m.wrist;
    (q.dot(dir), q.dot(y).atan2(q.dot(x)))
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

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "arms_first_person" | "arms_bare" => {
            b.skeleton = Some(ARMS);
            let id = Mat::register(Mat {
                name: "skin_arms".into(),
                base: Some("file:makehuman_system/skins/young_caucasian_male/young_lightskinned_male_diffuse.png".into()),
                tint: [0.62, 0.575, 0.54],
                metallic: 0.0,
                rough: 0.56,
                ..Mat::default()
            });
            b.mat_id(id);
            if name == "arms_first_person" {
                b.add_raw(simplify(&CAST.survivor.arm_skin(1, &|p| sleeve_uv(p).0 < CUFF.1 + 0.045), 14000));
            } else {
                // The rest of an arm without a sleeve, reaching a bit under the skin of the hand
                let mut m = CAST.survivor.arm_skin(1, &|p| sleeve_uv(p).0 > CUFF.1 + 0.02);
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
            m.uv = bind.iter().zip(&m.nrm).map(|(p, n)| crate::mb::planar_uv(*p, *n)).collect();
            b.add_raw(simplify(&m, 13000));
            if heavy {
                plates(b);
            }
        }
        "arms_sleeve_shirt" => sleeves(b, "cotton_plain", 0.0055, 0.0062, 1.0),
        "arms_sleeve_coat" => sleeves(b, "canvas_olive", 0.0105, 0.0085, 0.75),
        "arms_sleeve_hazmat" => sleeves(b, "hazmat", 0.012, 0.0095, 0.6),
        "arms_sleeve_exo" => {
            sleeves(b, "neoprene", 0.005, 0.0012, 1.4);
            bracers(b);
        }
        _ => return false,
    }
    true
}

/// Metal over the back of the hand and the first finger bones.
fn plates(b: &mut B) {
    let s = CAST.survivor.arm_skeleton();
    for (right, side) in [(false, "_l"), (true, "_r")] {
        let m = &HANDS[usize::from(right)];
        b.mat("gunmetal");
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
                (0..=14).map(|i| (i as f32 / 14.0 - 0.5) * 3.5).map(|a| vec3(a.sin() * r * 1.05, a.cos() * r, z)).collect()
            };
            let inner = |z: f32, r: f32| ring(z, r).into_iter().rev().collect::<Vec<_>>();
            let shell: Vec<Vec<Vec3>> = [(-0.07, 0.041, 0.037), (-0.064, 0.045, 0.037), (0.06, 0.056, 0.047), (0.066, 0.053, 0.047)]
                .iter()
                .map(|&(z, a, i)| ring(z, a).into_iter().chain(inner(z, i)).collect())
                .collect();
            b.mat("composite").loft(&shell, true, true, 30.0);
            b.mat("gunmetal").cube(vec3(0.0, 0.0515, 0.0), vec3(0.014, 0.0035, 0.045), 0.002);
            b.mat("glow_cyan").cube(vec3(0.0, 0.0553, 0.0), vec3(0.0022, 0.0006, 0.034), 0.0003);
        });
        b.bone(None);
    }
}

/// Cloth from above the elbow to a folded cuff, with creases where it is pushed together.
fn sleeves(b: &mut B, mat: &str, gap: f32, fold: f32, turns: f32) {
    b.skeleton = Some(ARMS);
    b.mat(mat);
    let h = &CAST.survivor;
    let s = h.arm_skeleton();
    let world = s.world(&s.bind());
    let skin = h.arm_skin(0, &|_| true);
    for (right, side) in [(false, "_l"), (true, "_r")] {
        let m = &HANDS[usize::from(right)];
        let shoulder = Vec3::from(world[s.find(&format!("upper_arm{side}"))].translation);
        let path = spline(&[m.elbow.lerp(shoulder, 0.55), m.elbow.lerp(shoulder, 0.22), m.elbow.lerp(m.wrist, 0.1), m.elbow.lerp(m.wrist, 0.5), m.wrist + (m.elbow - m.wrist).normalize() * CUFF.0], 19);
        let total: f32 = path.windows(2).map(|w| w[0].distance(w[1])).sum();
        let seg = 44;
        // Skin radius by station and angle
        let frame = |i: usize| {
            let dir = (path[(i + 1).min(path.len() - 1)] - path[i.saturating_sub(1)]).normalize();
            let x = m.up.reject_from(dir).normalize();
            (dir, x, dir.cross(x))
        };
        let near: Vec<Vec3> = skin.pos.iter().copied().filter(|p| (p.x > 0.0) == right).collect();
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
        let length = CUFF.1 - CUFF.0;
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
                let r = at(i, k) + gap + fold * (crease * 0.9 + noise(q * 0.5, 0, 85) * 0.8) * bunch * (1.0 - cuff * 0.75) + cuff * 0.0055;
                path[i] + (x * a.cos() + y * a.sin()) * r
            });
            rings.push(ring.collect());
        }
        // Turned in at the end
        let last = rings.len() - 1;
        let (dir, ..) = frame(last);
        let c = path[last];
        for (k, back) in [(0.97, -0.0014), (0.9, -0.0005), (0.86, 0.006), (0.84, 0.03)] {
            let ring = rings[last].iter().map(|p| c + (*p - c) * k - dir * back).collect();
            rings.push(ring);
        }
        let mut cloth: MeshData = loft_mesh(&rings, true, false, 75.0);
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
