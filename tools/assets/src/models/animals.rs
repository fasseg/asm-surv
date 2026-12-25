//! Animals: sculpted from muscle and bone shapes, with a painted coat and tufts of hair.

use std::f32::consts::TAU;
use std::sync::{LazyLock, OnceLock};

use cooker::scene::Image;
use glam::{Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use super::drones;
use crate::beast;
use crate::biped::euler;
use crate::fur::{self, Tuft, clumps, strands};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData, spline};
use crate::noise::{Rng, fbm, noise, worley};
use crate::quad::{Attack, Foot, Gait, Moves, Rig, galloping, quadruped, trotting, walking};
use crate::rig::Skeleton;
use crate::scan::simplify;
use crate::sculpt::{Lips, Painted, Point, Sculpture, Shape, Texel, paint, s, unwrap};
use crate::{Error, Result};

const TEXTURE: u32 = 2048;

struct Eye {
    at: Vec3,
    /// Direction it looks, for the right one
    gaze: Vec3,
    r: f32,
}

struct Beast {
    rig: Rig,
    body: Sculpture,
    /// Voxel size of the surface and the triangles that are kept
    cell: f32,
    triangles: usize,
    cards: usize,
    eye: Eye,
    /// Middle and half size of the gap between the lips
    mouth: (Vec3, Vec3),
    nose: (Vec3, f32),
    kind: usize,
}

type Joint = (&'static str, &'static str, [f32; 3]);

fn rig(name: &str, joints: &[Joint]) -> Rig {
    let mut r = Rig::new(name);
    for (name, parent, at) in joints {
        r.bone(name, parent, Vec3::from(*at));
    }
    r
}

pub fn smooth(lo: f32, hi: f32, v: f32) -> f32 {
    let f = ((v - lo) / (hi - lo)).clamp(0.0, 1.0);
    f * f * (3.0 - 2.0 * f)
}

fn sculpture(r: &Rig, shapes: &[Shape], soft: f32) -> Sculpture {
    let mut b = Sculpture::new(shapes, r.skeleton.bones.len(), |n| r.skeleton.find(n), soft);
    for (i, bone) in r.skeleton.bones.iter().enumerate() {
        b.soft[i] = match bone.name.as_str() {
            "jaw" => soft * 0.22,
            n if n.starts_with("ear") => soft * 0.45,
            n if n.contains("toe") || n.contains("foot") => soft * 0.5,
            _ => soft,
        };
    }
    // The flat cut of the mouth
    b.lips = shapes.iter().find(|s| s.cut && s.scale.y < 0.1).map(|s| Lips { head: r.skeleton.find("head"), jaw: r.skeleton.find("jaw"), line: (s.a, s.b), width: s.ra.max(s.rb), corner: s.b.z + s.rb });
    b
}

/// Eyelids and socket: a bulge with an almond-shaped opening.
fn lids(eye: &Eye, shapes: &mut Vec<Shape>) {
    let (c, r) = (eye.at, eye.r);
    let out = c + eye.gaze * r * 0.95;
    // The opening lies along the head, slightly slanted.
    let along = vec3(-eye.gaze.z, 0.28, eye.gaze.x).normalize() * vec3(-1.0, 1.0, -1.0) * r * 0.55;
    shapes.push(s("head", c.into(), c.into(), r * 1.22, r * 1.22).k(r * 0.9).pair());
    shapes.push(s("head", (out - along).into(), (out + along).into(), r * 0.44, r * 0.5).k(r * 0.3).cut().pair());
}

fn wolf() -> Beast {
    let mut r = rig("wolf", &[
        ("root", "", [0.0, 0.64, 0.0]), ("hips", "root", [0.0, 0.67, 0.27]), ("spine", "root", [0.0, 0.66, 0.05]), ("chest", "spine", [0.0, 0.65, -0.12]),
        ("neck", "chest", [0.0, 0.72, -0.33]), ("head", "neck", [0.0, 0.855, -0.545]), ("jaw", "head", [0.0, 0.828, -0.605]),
        ("ear_l", "head", [-0.042, 0.915, -0.55]), ("ear_r", "head", [0.042, 0.915, -0.55]), ("tail", "hips", [0.0, 0.69, 0.42]), ("tail_tip", "tail", [0.0, 0.47, 0.56]),
    ]);
    r.legs("front", "chest", &[[0.075, 0.64, -0.235], [0.085, 0.435, -0.165], [0.082, 0.135, -0.205], [0.084, 0.034, -0.24]], 1.0);
    r.legs("back", "hips", &[[0.07, 0.63, 0.3], [0.088, 0.445, 0.205], [0.085, 0.2, 0.385], [0.087, 0.034, 0.335]], -1.0);
    let eye = Eye { at: vec3(0.0345, 0.881, -0.6455), gaze: vec3(0.6, 0.12, -0.79).normalize(), r: 0.0118 };
    let mut v = vec![
        // Trunk
        s("chest", [0.0, 0.6, -0.27], [0.0, 0.615, 0.02], 0.15, 0.142).sq(0.72, 1.0, 1.0),
        s("chest", [0.0, 0.575, -0.34], [0.0, 0.525, -0.12], 0.085, 0.082).sq(0.8, 1.0, 1.0).k(0.08),
        s("chest", [0.0, 0.725, -0.26], [0.0, 0.7, 0.0], 0.062, 0.055).sq(0.95, 1.0, 1.0).k(0.07),
        s("spine", [0.0, 0.625, 0.0], [0.0, 0.655, 0.2], 0.128, 0.1).sq(0.8, 1.0, 1.0).k(0.06),
        s("spine", [0.0, 0.7, 0.0], [0.0, 0.705, 0.18], 0.045, 0.045).k(0.06),
        s("hips", [0.0, 0.665, 0.18], [0.0, 0.645, 0.385], 0.1, 0.086).sq(0.95, 1.0, 1.0).k(0.05),
        // Shoulder blade and muscles
        s("chest", [0.05, 0.735, -0.2], [0.085, 0.57, -0.3], 0.052, 0.054).sq(0.72, 1.0, 1.1).k(0.05).pair(),
        s("front_upper_r", [0.08, 0.58, -0.29], [0.088, 0.44, -0.175], 0.052, 0.038).sq(0.85, 1.0, 1.0).k(0.05).pair(),
        s("front_upper_r", [0.075, 0.6, -0.17], [0.086, 0.455, -0.155], 0.05, 0.026).sq(0.62, 1.0, 1.0).k(0.05).pair(),
        // Haunch: thigh, hamstring
        s("back_upper_r", [0.062, 0.63, 0.28], [0.085, 0.47, 0.225], 0.102, 0.057).sq(0.7, 1.0, 1.0).k(0.07).pair(),
        s("back_upper_r", [0.055, 0.62, 0.38], [0.082, 0.46, 0.3], 0.062, 0.039).sq(0.75, 1.0, 1.0).k(0.05).pair(),
        // Neck with its ruff
        s("neck", [0.0, 0.835, -0.5], [0.0, 0.68, -0.26], 0.072, 0.125).sq(0.86, 1.0, 1.0).k(0.07),
        s("neck", [0.0, 0.765, -0.5], [0.0, 0.58, -0.32], 0.058, 0.09).sq(0.95, 1.0, 1.0).k(0.06),
        // Skull, brow, cheeks
        s("head", [0.0, 0.89, -0.605], [0.0, 0.88, -0.53], 0.05, 0.073).sq(1.1, 1.0, 1.0).k(0.04),
        s("head", [0.038, 0.842, -0.63], [0.064, 0.838, -0.545], 0.03, 0.048).k(0.035).pair(),
        s("head", [0.021, 0.8925, -0.656], [0.044, 0.9025, -0.622], 0.0115, 0.013).k(0.018).pair(),
        // Muzzle: bridge, lips, nose
        s("head", [0.0, 0.852, -0.7692], [0.0, 0.866, -0.655], 0.024, 0.034).k(0.022),
        s("head", [0.0145, 0.8395, -0.7692], [0.03, 0.838, -0.6684], 0.0195, 0.028).k(0.02).pair(),
        s("head", [0.0, 0.858, -0.7868], [0.0, 0.855, -0.7751], 0.0165, 0.017).sq(1.1, 0.95, 0.9).k(0.008),
        s("jaw", [0.0, 0.807, -0.7507], [0.0, 0.808, -0.655], 0.0185, 0.026).sq(1.25, 0.9, 1.0).k(0.02),
        s("jaw", [0.02, 0.815, -0.6768], [0.034, 0.812, -0.585], 0.014, 0.024).k(0.025).pair(),
        // Ears: a cone, hollow in front
        s("ear_r", [0.05, 0.922, -0.545], [0.07, 0.982, -0.55], 0.036, 0.011).sq(1.0, 1.0, 0.85).k(0.022).pair(),
        s("ear_r", [0.0525, 0.928, -0.572], [0.071, 0.97, -0.565], 0.025, 0.006).sq(1.0, 1.0, 0.9).k(0.006).cut().pair(),
        // Tail
        s("tail", [0.0, 0.7, 0.42], [0.0, 0.49, 0.555], 0.038, 0.045).k(0.08),
        s("tail_tip", [0.0, 0.49, 0.555], [0.0, 0.29, 0.61], 0.043, 0.014).k(0.03),
        // Nostrils and the line of the mouth
        s("head", [0.0085, 0.859, -0.8028], [0.0145, 0.8585, -0.7927], 0.0035, 0.003).k(0.003).cut().pair(),
        s("head", [0.0, 0.8235, -0.784], [0.0, 0.8205, -0.675], 0.034, 0.022).sq(2.6, 0.08, 1.0).k(0.002).cut(),
    ];
    canine_legs(&mut v);
    lids(&eye, &mut v);
    let body = sculpture(&r, &v, 0.075);
    r.hull = hull(&body, 0.02);
    quadruped(&mut r, &Moves {
        walk: Gait { period: 0.64, speed: 1.8, duty: 0.52, lift: 0.085, fold: 62.0, phases: trotting() },
        run: Gait { period: 0.42, speed: 7.4, duty: 0.22, lift: 0.17, fold: 92.0, phases: galloping() },
        flex: 11.0, bounce: 0.035, attack: Attack::Bite, lie: 0.115,
    });
    Beast { rig: r, body, cell: 0.0028, triangles: 11000, cards: 3200, eye, mouth: (vec3(0.0, 0.823, -0.719), vec3(0.036, 0.003, 0.115)), nose: (vec3(0.0, 0.8595, -0.7927), 0.019), kind: 0 }
}

/// Lower legs and paws of a wolf.
fn canine_legs(v: &mut Vec<Shape>) {
    v.extend([
        s("front_lower_r", [0.086, 0.45, -0.17], [0.083, 0.17, -0.2], 0.043, 0.0255).sq(0.82, 1.0, 1.1).k(0.03).group(1).pair(),
        s("front_lower_r", [0.083, 0.16, -0.205], [0.082, 0.13, -0.205], 0.0265, 0.0255).k(0.018).group(1).pair(),
        s("front_foot_r", [0.082, 0.13, -0.205], [0.084, 0.055, -0.228], 0.024, 0.024).k(0.015).group(1).pair(),
        s("front_toe_r", [0.084, 0.034, -0.232], [0.085, 0.03, -0.262], 0.027, 0.022).sq(1.05, 0.85, 1.0).k(0.015).group(1).pair(),
        s("back_lower_r", [0.088, 0.46, 0.215], [0.085, 0.25, 0.355], 0.053, 0.0265).sq(0.75, 1.0, 1.0).k(0.045).group(2).pair(),
        s("back_lower_r", [0.085, 0.26, 0.36], [0.085, 0.212, 0.398], 0.0185, 0.0195).k(0.018).group(2).pair(),
        s("back_foot_r", [0.085, 0.2, 0.388], [0.087, 0.055, 0.342], 0.0235, 0.023).k(0.015).group(2).pair(),
        s("back_toe_r", [0.087, 0.034, 0.335], [0.087, 0.03, 0.305], 0.0255, 0.021).sq(1.05, 0.85, 1.0).k(0.015).group(2).pair(),
    ]);
    for (leg, g, x, z) in [("front", 1, 0.085, -0.262), ("back", 2, 0.087, 0.305)] {
        for (dx, dz) in [(-0.0235f32, 0.012f32), (-0.0085, -0.006), (0.0085, -0.006), (0.0235, 0.012)] {
            v.push(s(&format!("{leg}_toe_r"), [x + dx * 0.8, 0.03, z + dz + 0.012], [x + dx, 0.0165, z + dz - 0.02], 0.0125, 0.0115).k(0.005).group(g).pair());
        }
    }
}

fn boar() -> Beast {
    let mut r = rig("boar", &[
        ("root", "", [0.0, 0.54, 0.0]), ("hips", "root", [0.0, 0.55, 0.28]), ("spine", "root", [0.0, 0.57, 0.05]), ("chest", "spine", [0.0, 0.59, -0.15]),
        ("neck", "chest", [0.0, 0.62, -0.36]), ("head", "neck", [0.0, 0.6, -0.54]), ("jaw", "head", [0.0, 0.51, -0.6]),
        ("ear_l", "head", [-0.07, 0.695, -0.53]), ("ear_r", "head", [0.07, 0.695, -0.53]), ("tail", "hips", [0.0, 0.6, 0.485]),
    ]);
    r.legs("front", "chest", &[[0.1, 0.52, -0.25], [0.112, 0.31, -0.185], [0.108, 0.115, -0.21], [0.11, 0.045, -0.225]], 1.0);
    r.legs("back", "hips", &[[0.09, 0.52, 0.3], [0.115, 0.34, 0.22], [0.105, 0.17, 0.375], [0.107, 0.045, 0.335]], -1.0);
    let eye = Eye { at: vec3(0.055, 0.607, -0.655), gaze: vec3(0.86, 0.22, -0.46).normalize(), r: 0.0115 };
    let mut v = vec![
        s("chest", [0.0, 0.55, -0.3], [0.0, 0.54, 0.0], 0.185, 0.19).sq(0.72, 1.0, 1.0),
        s("chest", [0.0, 0.73, -0.3], [0.0, 0.69, 0.02], 0.085, 0.075).sq(0.8, 1.0, 1.0).k(0.09),
        s("spine", [0.0, 0.535, -0.02], [0.0, 0.54, 0.2], 0.19, 0.155).sq(0.78, 1.0, 1.0).k(0.08),
        s("spine", [0.0, 0.66, 0.02], [0.0, 0.62, 0.22], 0.07, 0.06).k(0.08),
        s("hips", [0.0, 0.56, 0.18], [0.0, 0.54, 0.4], 0.145, 0.105).sq(0.85, 1.0, 1.0).k(0.07),
        s("chest", [0.07, 0.68, -0.2], [0.115, 0.5, -0.28], 0.075, 0.075).sq(0.7, 1.0, 1.1).k(0.07).pair(),
        s("front_upper_r", [0.1, 0.5, -0.26], [0.113, 0.33, -0.19], 0.075, 0.047).sq(0.75, 1.0, 1.0).k(0.06).pair(),
        s("back_upper_r", [0.075, 0.53, 0.28], [0.11, 0.37, 0.235], 0.12, 0.062).sq(0.72, 1.0, 1.0).k(0.07).pair(),
        s("back_upper_r", [0.07, 0.52, 0.38], [0.108, 0.35, 0.3], 0.07, 0.042).sq(0.75, 1.0, 1.0).k(0.06).pair(),
        s("neck", [0.0, 0.625, -0.5], [0.0, 0.61, -0.3], 0.125, 0.17).sq(0.8, 1.0, 1.0).k(0.08),
        s("neck", [0.0, 0.53, -0.52], [0.0, 0.47, -0.34], 0.085, 0.11).sq(0.85, 1.0, 1.0).k(0.08),
        // A long wedge of a head
        s("head", [0.0, 0.625, -0.62], [0.0, 0.64, -0.52], 0.066, 0.092).sq(1.0, 1.0, 1.0).k(0.05),
        s("head", [0.0, 0.525, -0.84], [0.0, 0.575, -0.64], 0.037, 0.062).sq(0.92, 1.0, 1.0).k(0.04),
        s("head", [0.046, 0.555, -0.68], [0.068, 0.555, -0.57], 0.035, 0.055).k(0.05).pair(),
        s("head", [0.034, 0.633, -0.67], [0.05, 0.645, -0.62], 0.013, 0.015).k(0.03).pair(),
        s("head", [0.0, 0.503, -0.905], [0.0, 0.52, -0.83], 0.031, 0.034).k(0.025),
        // Snout disc
        s("head", [0.0, 0.503, -0.922], [0.0, 0.503, -0.912], 0.036, 0.034).sq(1.08, 0.98, 0.35).k(0.008),
        // Lips pushed up by the tusks
        s("head", [0.034, 0.497, -0.83], [0.043, 0.51, -0.75], 0.018, 0.02).k(0.02).pair(),
        s("jaw", [0.0, 0.4555, -0.86], [0.0, 0.468, -0.67], 0.0235, 0.041).sq(1.1, 0.95, 1.0).k(0.03),
        s("jaw", [0.03, 0.47, -0.72], [0.056, 0.5, -0.59], 0.026, 0.05).k(0.04).pair(),
        s("ear_r", [0.072, 0.695, -0.53], [0.118, 0.775, -0.53], 0.04, 0.02).sq(1.1, 1.0, 0.55).k(0.02).pair(),
        s("ear_r", [0.077, 0.708, -0.558], [0.118, 0.77, -0.55], 0.029, 0.011).sq(1.1, 1.0, 0.65).k(0.006).cut().pair(),
        s("tail", [0.0, 0.61, 0.48], [0.0, 0.4, 0.54], 0.017, 0.008).k(0.03),
        s("head", [0.0135, 0.505, -0.945], [0.0145, 0.505, -0.925], 0.007, 0.006).sq(1.0, 1.25, 1.0).k(0.004).cut().pair(),
        s("head", [0.0, 0.4745, -0.87], [0.0, 0.487, -0.72], 0.048, 0.06).sq(1.0, 0.06, 1.0).k(0.003).cut(),
        // Legs
        s("front_lower_r", [0.113, 0.33, -0.19], [0.109, 0.145, -0.207], 0.043, 0.026).sq(0.85, 1.0, 1.0).k(0.03).group(1).pair(),
        s("front_foot_r", [0.108, 0.13, -0.21], [0.11, 0.06, -0.222], 0.0265, 0.025).k(0.015).group(1).pair(),
        s("front_toe_r", [0.11, 0.05, -0.226], [0.11, 0.035, -0.238], 0.026, 0.026).k(0.012).group(1).pair(),
        s("back_lower_r", [0.114, 0.36, 0.23], [0.106, 0.2, 0.355], 0.057, 0.028).sq(0.78, 1.0, 1.0).k(0.045).group(2).pair(),
        s("back_foot_r", [0.105, 0.175, 0.378], [0.107, 0.06, 0.34], 0.0265, 0.0235).k(0.018).group(2).pair(),
        s("back_toe_r", [0.107, 0.05, 0.335], [0.107, 0.035, 0.322], 0.025, 0.025).k(0.012).group(2).pair(),
    ];
    // Dew claws
    for (leg, g, x, y, z) in [("front", 1, 0.11, 0.06, -0.195), ("back", 2, 0.107, 0.06, 0.365)] {
        for dx in [-0.017f32, 0.017] {
            v.push(s(&format!("{leg}_foot_r"), [x + dx, y + 0.012, z], [x + dx * 1.2, y - 0.012, z + 0.008], 0.009, 0.005).k(0.006).group(g).pair());
        }
    }
    lids(&eye, &mut v);
    let body = sculpture(&r, &v, 0.085);
    r.hull = hull(&body, 0.02);
    quadruped(&mut r, &Moves {
        walk: Gait { period: 0.72, speed: 1.4, duty: 0.58, lift: 0.055, fold: 48.0, phases: walking() },
        run: Gait { period: 0.4, speed: 6.2, duty: 0.2, lift: 0.12, fold: 78.0, phases: galloping() },
        flex: 5.0, bounce: 0.032, attack: Attack::Gore, lie: 0.15,
    });
    Beast { rig: r, body, cell: 0.0031, triangles: 10500, cards: 2700, eye, mouth: (vec3(0.0, 0.487, -0.79), vec3(0.058, 0.0035, 0.15)), nose: (vec3(0.0, 0.503, -0.93), 0.034), kind: 1 }
}

fn deer() -> Beast {
    let mut r = rig("deer", &[
        ("root", "", [0.0, 0.96, 0.0]), ("hips", "root", [0.0, 0.99, 0.31]), ("spine", "root", [0.0, 0.98, 0.05]), ("chest", "spine", [0.0, 0.97, -0.17]),
        ("neck", "chest", [0.0, 1.04, -0.37]), ("head", "neck", [0.0, 1.41, -0.585]), ("jaw", "head", [0.0, 1.372, -0.635]),
        ("ear_l", "head", [-0.043, 1.47, -0.575]), ("ear_r", "head", [0.043, 1.47, -0.575]), ("tail", "hips", [0.0, 1.04, 0.5]),
    ]);
    r.legs("front", "chest", &[[0.085, 0.93, -0.27], [0.095, 0.66, -0.215], [0.092, 0.355, -0.235], [0.092, 0.085, -0.24]], 1.0);
    r.legs("back", "hips", &[[0.085, 0.94, 0.33], [0.105, 0.7, 0.225], [0.095, 0.43, 0.435], [0.095, 0.085, 0.4]], -1.0);
    let eye = Eye { at: vec3(0.042, 1.425, -0.665), gaze: vec3(0.86, 0.15, -0.48).normalize(), r: 0.0165 };
    let mut v = vec![
        s("chest", [0.0, 0.93, -0.29], [0.0, 0.925, 0.02], 0.172, 0.172).sq(0.7, 1.0, 1.0),
        s("chest", [0.0, 0.86, -0.33], [0.0, 0.82, -0.12], 0.075, 0.08).sq(0.8, 1.0, 1.0).k(0.08),
        s("chest", [0.0, 1.08, -0.25], [0.0, 1.06, 0.02], 0.055, 0.045).k(0.08),
        s("spine", [0.0, 0.935, 0.0], [0.0, 0.965, 0.2], 0.155, 0.125).sq(0.8, 1.0, 1.0).k(0.07),
        s("spine", [0.0, 1.06, 0.0], [0.0, 1.075, 0.2], 0.04, 0.04).k(0.08),
        s("hips", [0.0, 1.0, 0.2], [0.0, 0.99, 0.42], 0.125, 0.095).sq(0.88, 1.0, 1.0).k(0.06),
        s("chest", [0.055, 1.05, -0.2], [0.095, 0.87, -0.32], 0.058, 0.06).sq(0.72, 1.0, 1.1).k(0.06).pair(),
        s("front_upper_r", [0.09, 0.88, -0.31], [0.097, 0.68, -0.225], 0.06, 0.038).sq(0.78, 1.0, 1.0).k(0.05).pair(),
        s("front_upper_r", [0.085, 0.9, -0.2], [0.096, 0.7, -0.205], 0.06, 0.03).sq(0.6, 1.0, 1.0).k(0.05).pair(),
        s("back_upper_r", [0.07, 0.96, 0.31], [0.103, 0.74, 0.245], 0.128, 0.066).sq(0.7, 1.0, 1.0).k(0.07).pair(),
        s("back_upper_r", [0.065, 0.96, 0.42], [0.1, 0.74, 0.31], 0.07, 0.042).sq(0.75, 1.0, 1.0).k(0.06).pair(),
        // The neck widens into the chest
        s("neck", [0.0, 1.38, -0.565], [0.0, 1.2, -0.47], 0.056, 0.074).sq(0.86, 1.0, 1.0).k(0.05),
        s("neck", [0.0, 1.2, -0.47], [0.0, 1.0, -0.3], 0.074, 0.125).sq(0.8, 1.0, 1.0).k(0.06),
        s("neck", [0.0, 1.3, -0.56], [0.0, 1.0, -0.42], 0.04, 0.07).sq(0.85, 1.0, 1.0).k(0.06),
        s("head", [0.0, 1.437, -0.645], [0.0, 1.432, -0.57], 0.05, 0.057).sq(0.98, 1.0, 1.0).k(0.04),
        s("head", [0.0, 1.385, -0.83], [0.0, 1.425, -0.65], 0.026, 0.04).sq(0.9, 1.0, 1.0).k(0.035),
        s("head", [0.026, 1.39, -0.7], [0.035, 1.393, -0.59], 0.022, 0.034).k(0.05).pair(),
        s("head", [0.033, 1.452, -0.675], [0.038, 1.457, -0.63], 0.011, 0.012).k(0.024).pair(),
        s("head", [0.0, 1.366, -0.875], [0.0, 1.38, -0.82], 0.0235, 0.026).sq(1.05, 1.0, 1.0).k(0.02),
        s("jaw", [0.0, 1.3355, -0.855], [0.0, 1.353, -0.68], 0.018, 0.026).sq(1.1, 0.95, 1.0).k(0.02),
        s("jaw", [0.018, 1.35, -0.69], [0.028, 1.368, -0.6], 0.015, 0.027).k(0.03).pair(),
        s("ear_r", [0.044, 1.475, -0.575], [0.155, 1.56, -0.555], 0.0165, 0.034).sq(1.0, 1.0, 0.55).k(0.015).pair(),
        s("ear_r", [0.155, 1.56, -0.555], [0.205, 1.6, -0.55], 0.034, 0.004).sq(1.0, 1.0, 0.55).k(0.02).pair(),
        s("ear_r", [0.075, 1.5, -0.588], [0.195, 1.592, -0.574], 0.012, 0.026).sq(1.0, 1.0, 0.7).k(0.006).cut().pair(),
        // Antler roots
        s("head", [0.031, 1.47, -0.6], [0.038, 1.5, -0.592], 0.019, 0.0175).k(0.015).pair(),
        s("tail", [0.0, 1.05, 0.49], [0.0, 0.9, 0.55], 0.03, 0.013).sq(1.1, 1.0, 1.0).k(0.03),
        s("head", [0.0125, 1.374, -0.9], [0.0195, 1.373, -0.888], 0.0045, 0.004).k(0.004).cut().pair(),
        s("head", [0.0, 1.3505, -0.876], [0.0, 1.358, -0.755], 0.038, 0.022).sq(2.6, 0.08, 1.0).k(0.003).cut(),
        // Thin legs with knobby joints
        s("front_lower_r", [0.096, 0.69, -0.215], [0.092, 0.39, -0.232], 0.038, 0.0195).sq(0.82, 1.0, 1.0).k(0.035).group(1).pair(),
        s("front_lower_r", [0.092, 0.385, -0.236], [0.092, 0.345, -0.236], 0.0225, 0.021).k(0.04).group(1).pair(),
        s("front_foot_r", [0.092, 0.34, -0.235], [0.092, 0.12, -0.235], 0.0165, 0.0155).k(0.018).group(1).pair(),
        s("front_foot_r", [0.092, 0.115, -0.235], [0.092, 0.095, -0.237], 0.0195, 0.0195).k(0.026).group(1).pair(),
        s("front_toe_r", [0.092, 0.09, -0.24], [0.092, 0.045, -0.262], 0.019, 0.022).k(0.01).group(1).pair(),
        s("back_lower_r", [0.104, 0.72, 0.235], [0.096, 0.47, 0.405], 0.055, 0.021).sq(0.72, 1.0, 1.0).k(0.05).group(2).pair(),
        s("back_lower_r", [0.096, 0.49, 0.42], [0.095, 0.445, 0.452], 0.017, 0.0195).k(0.03).group(2).pair(),
        s("back_foot_r", [0.095, 0.42, 0.436], [0.095, 0.12, 0.402], 0.0205, 0.0165).k(0.018).group(2).pair(),
        s("back_foot_r", [0.095, 0.115, 0.402], [0.095, 0.095, 0.4], 0.0195, 0.0195).k(0.026).group(2).pair(),
        s("back_toe_r", [0.095, 0.09, 0.397], [0.095, 0.045, 0.376], 0.019, 0.022).k(0.01).group(2).pair(),
    ];
    lids(&eye, &mut v);
    let body = sculpture(&r, &v, 0.08);
    r.hull = hull(&body, 0.02);
    quadruped(&mut r, &Moves {
        walk: Gait { period: 1.0, speed: 1.6, duty: 0.6, lift: 0.1, fold: 58.0, phases: walking() },
        run: Gait { period: 0.46, speed: 9.0, duty: 0.2, lift: 0.26, fold: 100.0, phases: galloping() },
        flex: 8.0, bounce: 0.055, attack: Attack::Gore, lie: 0.13,
    });
    Beast { rig: r, body, cell: 0.0033, triangles: 10600, cards: 2600, eye, mouth: (vec3(0.0, 1.356, -0.8), vec3(0.032, 0.003, 0.13)), nose: (vec3(0.0, 1.376, -0.895), 0.021), kind: 2 }
}

fn bear() -> Beast {
    let mut r = rig("bear", &[
        ("root", "", [0.0, 0.86, 0.0]), ("hips", "root", [0.0, 0.87, 0.48]), ("spine", "root", [0.0, 0.9, 0.12]), ("chest", "spine", [0.0, 0.93, -0.24]),
        ("neck", "chest", [0.0, 0.98, -0.55]), ("head", "neck", [0.0, 1.05, -0.83]), ("jaw", "head", [0.0, 0.965, -0.95]),
        ("ear_l", "head", [-0.14, 1.165, -0.875]), ("ear_r", "head", [0.14, 1.165, -0.875]), ("tail", "hips", [0.0, 0.93, 0.8]),
    ]);
    r.legs("front", "chest", &[[0.19, 0.86, -0.4], [0.215, 0.5, -0.27], [0.205, 0.125, -0.35], [0.208, 0.06, -0.44]], 1.0);
    r.legs("back", "hips", &[[0.17, 0.82, 0.5], [0.215, 0.48, 0.36], [0.205, 0.14, 0.545], [0.208, 0.06, 0.43]], -1.0);
    let eye = Eye { at: vec3(0.0615, 1.106, -1.097), gaze: vec3(0.62, 0.12, -0.78).normalize(), r: 0.0135 };
    let mut v = vec![
        s("chest", [0.0, 0.85, -0.42], [0.0, 0.83, -0.05], 0.3, 0.3).sq(0.84, 1.0, 1.0).k(0.1),
        // The hump stands well above the rump
        s("chest", [0.0, 1.21, -0.43], [0.0, 1.13, -0.2], 0.15, 0.13).sq(1.15, 1.0, 1.0).k(0.11),
        s("spine", [0.0, 0.82, 0.0], [0.0, 0.83, 0.34], 0.285, 0.27).sq(0.95, 1.0, 1.0).k(0.12),
        s("hips", [0.0, 0.86, 0.34], [0.0, 0.83, 0.6], 0.265, 0.22).sq(1.0, 1.0, 1.0).k(0.1),
        s("chest", [0.14, 1.05, -0.34], [0.22, 0.78, -0.45], 0.15, 0.155).sq(0.76, 1.0, 1.1).k(0.09).pair(),
        s("front_upper_r", [0.2, 0.8, -0.42], [0.22, 0.53, -0.29], 0.16, 0.12).sq(0.8, 1.0, 1.0).k(0.09).pair(),
        s("back_upper_r", [0.16, 0.81, 0.46], [0.215, 0.52, 0.38], 0.225, 0.14).sq(0.78, 1.0, 1.0).k(0.1).pair(),
        s("back_upper_r", [0.15, 0.78, 0.62], [0.21, 0.5, 0.48], 0.13, 0.1).sq(0.85, 1.0, 1.0).k(0.09).pair(),
        s("neck", [0.0, 1.05, -0.82], [0.0, 0.99, -0.5], 0.165, 0.265).sq(1.08, 1.0, 1.0).k(0.08),
        s("neck", [0.0, 0.92, -0.82], [0.0, 0.79, -0.56], 0.135, 0.2).sq(1.08, 1.0, 1.0).k(0.09),
        // Broad skull with heavy jaw muscles, a dished profile and a long deep muzzle
        s("head", [0.0, 1.092, -1.0], [0.0, 1.09, -0.86], 0.108, 0.15).sq(1.15, 1.0, 1.0).k(0.05),
        s("head", [0.09, 1.035, -1.0], [0.135, 1.025, -0.87], 0.062, 0.1).k(0.05).pair(),
        s("head", [0.036, 1.134, -1.082], [0.078, 1.138, -1.02], 0.022, 0.03).k(0.06).pair(),
        s("head", [0.0, 1.034, -1.285], [0.0, 1.035, -1.05], 0.057, 0.086).sq(1.08, 1.0, 1.0).k(0.05),
        s("head", [0.032, 1.0, -1.29], [0.056, 0.998, -1.08], 0.041, 0.056).k(0.03).pair(),
        s("head", [0.0, 1.059, -1.342], [0.0, 1.054, -1.31], 0.035, 0.04).sq(1.15, 0.95, 0.85).k(0.014),
        s("jaw", [0.0, 0.932, -1.262], [0.0, 0.92, -1.0], 0.039, 0.068).sq(1.2, 0.95, 1.0).k(0.04),
        s("jaw", [0.05, 0.94, -1.05], [0.095, 0.95, -0.9], 0.042, 0.075).k(0.05).pair(),
        // Small ears on the back corners of the skull
        s("ear_r", [0.135, 1.155, -0.875], [0.168, 1.198, -0.872], 0.046, 0.042).sq(1.0, 1.0, 0.6).k(0.03).pair(),
        s("ear_r", [0.148, 1.178, -0.912], [0.172, 1.204, -0.902], 0.026, 0.027).sq(1.0, 1.0, 0.6).k(0.012).cut().pair(),
        s("tail", [0.0, 0.95, 0.79], [0.0, 0.86, 0.86], 0.05, 0.035).k(0.05),
        s("head", [0.016, 1.062, -1.376], [0.026, 1.061, -1.359], 0.0085, 0.007).k(0.006).cut().pair(),
        s("head", [0.0, 0.972, -1.36], [0.0, 0.962, -1.1], 0.078, 0.09).sq(1.0, 0.07, 1.0).k(0.004).cut(),
        // Pillar legs with broad flat paws
        s("front_lower_r", [0.22, 0.53, -0.285], [0.207, 0.17, -0.34], 0.122, 0.092).sq(0.92, 1.0, 1.0).k(0.07).group(1).pair(),
        s("front_foot_r", [0.205, 0.13, -0.35], [0.207, 0.085, -0.42], 0.088, 0.078).k(0.04).group(1).pair(),
        s("front_toe_r", [0.208, 0.062, -0.43], [0.208, 0.054, -0.49], 0.084, 0.072).sq(1.15, 0.74, 1.0).k(0.03).group(1).pair(),
        s("back_lower_r", [0.215, 0.51, 0.375], [0.207, 0.19, 0.51], 0.132, 0.088).sq(0.88, 1.0, 1.0).k(0.08).group(2).pair(),
        s("back_foot_r", [0.205, 0.105, 0.56], [0.207, 0.078, 0.45], 0.084, 0.076).sq(0.98, 0.95, 1.0).k(0.05).group(2).pair(),
        s("back_toe_r", [0.208, 0.06, 0.43], [0.208, 0.052, 0.375], 0.08, 0.07).sq(1.12, 0.74, 1.0).k(0.03).group(2).pair(),
    ];
    for (leg, g, z) in [("front", 1, -0.535f32), ("back", 2, 0.33)] {
        for i in 0..5 {
            let dx = (i as f32 - 2.0) * 0.035;
            let dz = dx.abs() * 0.4;
            v.push(s(&format!("{leg}_toe_r"), [0.208 + dx, 0.052, z + dz + 0.03], [0.208 + dx * 1.05, 0.034, z + dz - 0.015], 0.028, 0.024).k(0.01).group(g).pair());
        }
    }
    lids(&eye, &mut v);
    let body = sculpture(&r, &v, 0.15);
    r.hull = hull(&body, 0.035);
    quadruped(&mut r, &Moves {
        walk: Gait { period: 1.12, speed: 1.5, duty: 0.63, lift: 0.1, fold: 55.0, phases: vec![0.2, 0.7, 0.0, 0.5] },
        run: Gait { period: 0.55, speed: 7.0, duty: 0.24, lift: 0.2, fold: 85.0, phases: galloping() },
        flex: 8.0, bounce: 0.06, attack: Attack::Maul, lie: 0.27,
    });
    Beast { rig: r, body, cell: 0.0052, triangles: 11000, cards: 3400, eye, mouth: (vec3(0.0, 0.969, -1.23), vec3(0.082, 0.0055, 0.21)), nose: (vec3(0.0, 1.061, -1.352), 0.042), kind: 3 }
}

/// A low six-legged thing: pale flesh under overlapping plates, a split maw and far too many eyes.
fn crawler() -> Beast {
    let mut r = rig("crawler", &[
        ("root", "", [0.0, 0.42, 0.0]), ("hips", "root", [0.0, 0.42, 0.22]), ("spine", "root", [0.0, 0.43, 0.02]), ("chest", "spine", [0.0, 0.43, -0.16]),
        ("neck", "chest", [0.0, 0.42, -0.34]), ("head", "neck", [0.0, 0.42, -0.45]), ("jaw", "head", [0.0, 0.375, -0.5]),
        ("tail", "hips", [0.0, 0.41, 0.4]), ("tail_tip", "tail", [0.0, 0.43, 0.7]),
    ]);
    let mut v = vec![
        s("chest", [0.0, 0.4, -0.3], [0.0, 0.41, -0.08], 0.105, 0.125).sq(1.25, 0.95, 1.0),
        s("spine", [0.0, 0.4, -0.08], [0.0, 0.405, 0.12], 0.115, 0.12).sq(1.25, 1.0, 1.0).k(0.05),
        s("hips", [0.0, 0.405, 0.14], [0.0, 0.41, 0.36], 0.13, 0.095).sq(1.2, 1.0, 1.0).k(0.05),
        s("neck", [0.0, 0.42, -0.44], [0.0, 0.41, -0.3], 0.08, 0.1).sq(1.15, 1.0, 1.0).k(0.05),
        // Flat skull
        s("head", [0.0, 0.425, -0.68], [0.0, 0.435, -0.48], 0.045, 0.083).sq(1.35, 0.85, 1.0).k(0.04),
        s("head", [0.05, 0.445, -0.62], [0.075, 0.45, -0.52], 0.026, 0.034).k(0.03).pair(),
        s("head", [0.0, 0.475, -0.64], [0.0, 0.495, -0.47], 0.016, 0.026).k(0.03),
        // Two half jaws
        s("jaw", [0.022, 0.363, -0.71], [0.05, 0.372, -0.53], 0.018, 0.034).sq(1.1, 0.9, 1.0).k(0.014).pair(),
        s("jaw", [0.05, 0.375, -0.55], [0.065, 0.39, -0.49], 0.03, 0.035).k(0.03).pair(),
        s("tail", [0.0, 0.41, 0.38], [0.0, 0.42, 0.7], 0.085, 0.045).k(0.05),
        s("tail_tip", [0.0, 0.42, 0.7], [0.0, 0.48, 1.02], 0.045, 0.007).k(0.03),
        s("head", [0.0, 0.3965, -0.73], [0.0, 0.4, -0.56], 0.06, 0.08).sq(1.1, 0.09, 1.0).k(0.004).cut(),
    ];
    // Plates along the back, each over the next
    for i in 0..8 {
        let f = i as f32 / 7.0;
        let z = -0.37 + 0.115 * i as f32;
        let bone = if z < -0.3 { "neck" } else if z < -0.05 { "chest" } else if z < 0.15 { "spine" } else if z < 0.38 { "hips" } else { "tail" };
        let r = 0.125 * (1.0 - (f * 2.0 - 0.72).powi(2) * 0.34);
        v.push(s(bone, [0.0, 0.43 + 0.012 * (1.0 - f), z - 0.04], [0.0, 0.45, z + 0.055], r * 0.86, r).sq(1.3, 0.78, 0.5).k(0.01).group(5 + i % 4));
    }
    for (name, parent, z, reach) in [("front", "chest", -0.24f32, -0.2f32), ("mid", "spine", 0.0, 0.0), ("back", "hips", 0.24, 0.22)] {
        let at = [[0.14, 0.4, z], [0.36, 0.57, z + reach * 0.55], [0.49, 0.2, z + reach * 0.95]];
        r.legs(name, parent, &at, 0.0);
        let tip = [0.525, 0.0, z + reach * 1.15 - 0.02];
        let b = |n: &str| format!("{name}_{n}_r");
        let mid = |a: [f32; 3], b: [f32; 3], f: f32, up: f32| (Vec3::from(a).lerp(b.into(), f) + Vec3::Y * up).to_array();
        let g = match name { "front" => 1, "mid" => 2, _ => 3 };
        v.extend([
            s(&b("upper"), [0.1, 0.4, z], mid(at[0], at[1], 0.35, 0.0), 0.062, 0.042).k(0.05).pair(),
            s(&b("upper"), mid(at[0], at[1], 0.25, 0.0), mid(at[0], at[1], 0.94, 0.0), 0.043, 0.025).k(0.03).group(g).pair(),
            s(&b("upper"), mid(at[0], at[1], 0.95, 0.0), at[1], 0.029, 0.031).k(0.012).group(g).pair(),
            s(&b("lower"), mid(at[1], at[2], 0.05, 0.0), mid(at[1], at[2], 0.55, 0.01), 0.026, 0.03).k(0.012).group(g).pair(),
            s(&b("lower"), mid(at[1], at[2], 0.5, 0.008), at[2], 0.029, 0.0155).k(0.02).group(g).pair(),
            s(&b("foot"), at[2], mid(at[2], tip, 0.3, 0.0), 0.0195, 0.0165).k(0.01).group(g).pair(),
            s(&b("foot"), mid(at[2], tip, 0.3, 0.0), tip, 0.0165, 0.003).k(0.01).group(g).pair(),
        ]);
    }
    let eye = Eye { at: vec3(0.062, 0.478, -0.6), gaze: vec3(0.55, 0.62, -0.56).normalize(), r: 0.0125 };
    for (at, r) in crawler_eyes() {
        v.push(s("head", at.into(), at.into(), r * 1.25, r * 1.25).k(r).pair());
    }
    let mut body = sculpture(&r, &v, 0.07);
    body.crease = 0.006;
    r.hull = hull(&body, 0.02);
    crawler_clips(&mut r);
    Beast { rig: r, body, cell: 0.0033, triangles: 14000, cards: 0, eye, mouth: (vec3(0.0, 0.398, -0.66), vec3(0.095, 0.008, 0.16)), nose: (vec3(0.0, -9.0, 0.0), 0.01), kind: 4 }
}

fn crawler_eyes() -> [(Vec3, f32); 5] {
    [(vec3(0.062, 0.478, -0.6), 0.0135), (vec3(0.086, 0.466, -0.567), 0.0095), (vec3(0.044, 0.476, -0.642), 0.0085), (vec3(0.036, 0.498, -0.6), 0.006), (vec3(0.098, 0.452, -0.6), 0.006)]
}

fn crawler_clips(b: &mut Rig) {
    let gait = |period: f32, speed: f32, lift: f32| Gait { period, speed, duty: 0.55, lift, fold: 12.0, phases: vec![0.0, 0.5, 0.5, 0.0, 0.0, 0.5] };
    let cycle = |b: &Rig, name: &str, g: &Gait, wag: f32| {
        b.stride(name, g, |t, p| {
            for f in &mut p.feet {
                (f.heel, f.toe) = (f.heel * 0.25, 0.0);
            }
            let s = (t * TAU).sin();
            p.root = vec3(0.012 * s, -0.012 + 0.012 * (t * TAU * 2.0).cos(), 0.0);
            p.root_rot = euler(0.0, 0.0, 2.0 * s);
            p.turns = vec![
                ("hips", euler(0.0, wag * s, 0.0)), ("chest", euler(0.0, -wag * s, 0.0)), ("neck", euler(-4.0, wag * 0.5 * s, 0.0)), ("head", euler(4.0, wag * 0.7 * s, 0.0)),
                ("jaw", euler(-7.0 - 4.0 * (t * TAU * 2.0).sin(), 0.0, 0.0)),
                ("tail", euler(8.0, wag * 2.0 * (t * TAU - 0.8).sin(), 0.0)), ("tail_tip", euler(14.0, wag * 2.5 * (t * TAU - 1.6).sin(), 0.0)),
            ];
        })
    };
    let blip = |t: f32, at: f32, w: f32| (1.0 - ((t - at) / w).abs()).max(0.0);
    let idle = b.looped("idle", 5.0, |t| {
        let (s, c) = (t * TAU).sin_cos();
        let quick = (t * TAU * 5.0).sin();
        let mut p = b.rest();
        p.root = vec3(0.0, 0.008 * (t * TAU * 2.0).sin(), 0.01 * s);
        // One leg feels the ground now and then.
        p.feet[1].at = vec3(0.02, 0.1, -0.06) * blip(t, 0.3, 0.06);
        p.feet[4].at = vec3(-0.02, 0.08, 0.05) * blip(t, 0.72, 0.06);
        p.turns = vec![
            ("neck", euler(2.0 * s, 8.0 * c, 0.0)), ("head", euler(4.0 * s, 10.0 * (blip(t, 0.2, 0.1) - blip(t, 0.6, 0.1)) + 5.0 * c, 7.0 * blip(t, 0.45, 0.08))),
            ("jaw", euler(-6.0 - 5.0 * quick.max(0.0) - 14.0 * blip(t, 0.5, 0.06), 0.0, 0.0)), ("tail", euler(10.0, 12.0 * s, 0.0)), ("tail_tip", euler(18.0, 18.0 * c, 0.0)),
        ];
        p
    });
    // Between two blows: reared a little, the front legs up and feeling for the prey, the jaws working
    let threat = b.looped("threat", 1.2, |t| {
        let a = t * TAU;
        let (s, c, quick) = (a.sin(), a.cos(), (3.0 * a).sin());
        let mut p = b.rest();
        p.root = vec3(0.04 * s, 0.03 + 0.02 * (2.0 * a).sin(), 0.05 + 0.03 * c);
        p.root_rot = euler(8.0 + 3.0 * c, 6.0 * s, 4.0 * s);
        p.feet[0].at = vec3(0.04, 0.22 + 0.12 * s, -0.12 - 0.08 * c);
        p.feet[1].at = vec3(-0.04, 0.22 - 0.12 * s, -0.12 + 0.08 * c);
        p.turns = vec![
            ("neck", euler(4.0, 9.0 * s, 0.0)), ("head", euler(8.0 + 4.0 * quick, 10.0 * s, 8.0 * c)),
            ("jaw", euler(-24.0 - 18.0 * quick.max(0.0), 0.0, 0.0)), ("tail", euler(24.0, 18.0 * s, 0.0)), ("tail_tip", euler(26.0, 26.0 * c, 0.0)),
        ];
        p
    });
    let (walk, run) = (cycle(b, "walk", &gait(0.5, 1.6, 0.09), 5.0), cycle(b, "run", &gait(0.24, 5.4, 0.12), 8.0));
    let rest = b.rest();
    let pose = |root: Vec3, pitch: f32, turns: Vec<(&'static str, glam::Quat)>| {
        let mut p = b.rest();
        (p.root, p.root_rot, p.turns) = (root, euler(pitch, 0.0, 0.0), turns);
        p
    };
    // It springs at whoever it strikes: reared on its hind legs, the other four and the open jaws in his face.
    let leap = |root: Vec3, pitch: f32, grasp: f32, turns: Vec<(&'static str, glam::Quat)>| {
        let mut p = pose(root, pitch, turns);
        for i in 0..4 {
            let side = if i % 2 == 0 { 1.0 } else { -1.0 };
            p.feet[i].at = b.lifted(&p, i, if i < 2 { vec3(side * 0.1 * grasp, 0.12, -0.16 * grasp) } else { vec3(0.0, 0.05, -0.05) });
        }
        (p.feet[4].at, p.feet[5].at) = (vec3(0.0, 0.0, -0.16), vec3(0.0, 0.0, -0.12));
        p
    };
    let attack = b.keyed("attack", &[
        (0.0, rest.clone()),
        (0.15, pose(vec3(0.0, -0.12, 0.14), 8.0, vec![("neck", euler(8.0, 0.0, 0.0)), ("head", euler(10.0, 0.0, 0.0)), ("jaw", euler(-34.0, 0.0, 0.0)), ("tail", euler(30.0, 0.0, 0.0)), ("tail_tip", euler(30.0, 0.0, 0.0))])),
        (0.26, leap(vec3(0.0, 0.36, -0.14), 50.0, 1.0, vec![("neck", euler(-8.0, 0.0, 0.0)), ("head", euler(-6.0, 0.0, 0.0)), ("jaw", euler(-54.0, 0.0, 0.0)), ("tail", euler(-16.0, 0.0, 0.0)), ("tail_tip", euler(-12.0, 0.0, 0.0))])),
        (0.33, leap(vec3(0.0, 0.38, -0.18), 52.0, 0.3, vec![("neck", euler(-12.0, 6.0, 0.0)), ("head", euler(-14.0, 12.0, 16.0)), ("jaw", euler(2.0, 0.0, 0.0)), ("tail", euler(-10.0, 8.0, 0.0))])),
        (0.48, leap(vec3(0.02, 0.2, -0.14), 28.0, 0.6, vec![("neck", euler(-6.0, -12.0, 0.0)), ("head", euler(-8.0, -14.0, -18.0)), ("tail", euler(4.0, -10.0, 0.0))])),
        (0.62, pose(vec3(0.0, -0.07, -0.06), -3.0, vec![("neck", euler(2.0, -4.0, 0.0)), ("jaw", euler(-16.0, 0.0, 0.0)), ("tail", euler(14.0, 0.0, 0.0))])),
        (0.9, rest.clone()),
    ]);
    let hit = b.keyed("hit", &[
        (0.0, rest.clone()),
        (0.07, pose(vec3(0.03, -0.13, 0.08), 5.0, vec![("spine", euler(0.0, 12.0, 6.0)), ("head", euler(12.0, 16.0, 0.0)), ("jaw", euler(-30.0, 0.0, 0.0)), ("tail", euler(20.0, -20.0, 0.0))])),
        (0.22, pose(vec3(-0.02, -0.04, 0.05), -2.0, vec![("spine", euler(0.0, -6.0, -3.0)), ("head", euler(-4.0, -9.0, 0.0))])),
        (0.42, rest.clone()),
    ]);
    // Flips over, the legs cramp shut
    let over = |curl: f32, lift: f32| {
        let mut p = pose(Vec3::ZERO, 0.0, vec![("neck", euler(-8.0, 6.0, 0.0)), ("head", euler(-14.0, 14.0, 0.0)), ("jaw", euler(-30.0, 0.0, 0.0)), ("tail", euler(-14.0, 30.0, 0.0)), ("tail_tip", euler(-10.0, 40.0, 0.0))]);
        p.root_rot = euler(0.0, 14.0 * curl, 172.0);
        p.floating = 1.0;
        for (i, l) in b.legs.iter().enumerate() {
            let own = 1.0 + (i as f32 * 2.4).sin() * 0.12;
            p.feet[i] = Foot { at: vec3(-l.side * 0.36 * curl * own, (0.16 - 0.34 * curl) * own, 0.0), heel: 0.0, toe: 0.0 };
        }
        let mut p = b.settle(p);
        p.root.y += lift;
        p
    };
    let mut jump = pose(vec3(0.0, 0.14, 0.0), 0.0, vec![("jaw", euler(-40.0, 0.0, 0.0))]);
    jump.root_rot = euler(0.0, 0.0, 75.0);
    jump.floating = 0.8;
    let die = b.keyed("die", &[(0.0, rest), (0.2, jump), (0.42, over(0.1, 0.0)), (0.6, over(0.75, 0.0)), (0.72, over(0.55, 0.0)), (1.05, over(1.0, 0.0)), (1.3, over(1.0, 0.0))]);
    b.skeleton.clips = vec![idle, walk, run, attack, hit, die, threat];
}

fn hull(body: &Sculpture, cell: f32) -> MeshData {
    let mut m = body.surface(cell);
    body.skin(&mut m);
    m
}

/// First index is `chars::skeletons().len()`, in this order. Drones follow.
const NAMES: [&str; 5] = ["char_wolf", "char_boar", "char_deer", "char_bear", "char_crawler"];
pub const COUNT: usize = NAMES.len() + DRONES.len();
const DRONES: [&str; 2] = ["drone_scout", "drone_assault"];

/// Each is only sculpted when it is asked for: a made animal (`beast.rs`) takes its place.
static BEASTS: [LazyLock<Beast>; 5] =
    [LazyLock::new(|| shut(wolf())), LazyLock::new(|| shut(boar())), LazyLock::new(|| shut(deer())), LazyLock::new(|| shut(bear())), LazyLock::new(|| shut(crawler()))];

fn shut(mut b: Beast) -> Beast {
    // The jaws are sculpted a little open.
    let jaw = b.rig.skeleton.find("jaw");
    for key in b.rig.skeleton.clips.iter_mut().flat_map(|c| &mut c.frames) {
        key[jaw].rot *= euler([4.6, 3.6, 4.8, 5.6, 0.0][b.kind], 0.0, 0.0);
    }
    b
}

/// Surface with uvs, hair direction and tufts, made once.
struct Skin {
    mesh: MeshData,
    flow: Vec<Vec3>,
    cards: MeshData,
    palette: Vec<Vec3>,
}

static SKINS: [OnceLock<Skin>; 5] = [const { OnceLock::new() }; 5];
static PAINT: [OnceLock<Painted>; 5] = [const { OnceLock::new() }; 5];

fn skin(i: usize) -> &'static Skin {
    SKINS[i].get_or_init(|| {
        let b = &BEASTS[i];
        let mut mesh = simplify(&b.body.surface(b.cell), b.triangles);
        b.body.skin(&mut mesh);
        let (eye, reach) = (b.eye.at, b.eye.r * 9.0);
        unwrap(&mut mesh, TEXTURE, &|p| 1.0 + 0.7 * (1.0 - smooth(reach, reach * 2.6, vec3(p.x.abs(), p.y, p.z).distance(eye))));
        let flow = mesh.pos.par_iter().zip(&mesh.nrm).map(|(p, n)| b.body.flow(*p, *n)).collect();
        let mut rng = Rng::from_name(NAMES[i]);
        let (cards, palette) = fur::cards(&mesh, &|p, n| b.body.flow(p, n), &mut rng, b.cards, &|p, n| tuft(b, p, n));
        Skin { mesh, flow, cards, palette }
    })
}

/// `<model>:<base|nor|mr>`, `cards_<model>:base`, `eye_<kind>:base`
pub fn baked(key: &str) -> Result<Image> {
    let bad = || Error::new(format!("no painter for '{key}'"));
    let (name, map) = key.split_once(':').ok_or_else(bad)?;
    let index = |n: &str| NAMES.iter().position(|k| *k == n).ok_or_else(bad);
    if let Some(name) = name.strip_prefix("cards_") {
        if let Some(image) = super::dress::beard_atlas(name) {
            return Ok(image);
        }
        return Ok(fur::card_atlas(&skin(index(name)?).palette, 5));
    }
    if let Some(kind) = name.strip_prefix("eye_") {
        return Ok(iris(kind));
    }
    if let Some(image) = super::dress::baked(name, map) {
        return Ok(image);
    }
    let i = index(name)?;
    let p = PAINT[i].get_or_init(|| {
        let (b, s) = (&BEASTS[i], skin(i));
        paint(&s.mesh, &s.flow, TEXTURE, &|p| coat(b, p))
    });
    Ok(match map {
        "nor" => p.normal.clone(),
        "mr" => p.mr.clone(),
        _ => p.base.clone(),
    })
}

/// Colour of the coat, how shaggy it is, and how much bare skin shows.
fn pattern(b: &Beast, p: Vec3, n: Vec3) -> (Vec3, f32, f32) {
    let blur = fbm(p * 9.0, 3, 0, 31) * 0.05;
    let ax = p.x.abs();
    match b.kind {
        0 => {
            let (back, flank, belly) = (vec3(0.11, 0.095, 0.08), vec3(0.23, 0.185, 0.14), vec3(0.42, 0.365, 0.295));
            let mut c = belly.lerp(flank, smooth(0.5, 0.6, p.y + n.y * 0.05 + blur));
            c = c.lerp(back, smooth(0.66, 0.76, p.y + n.y * 0.03 + blur * 1.4) * smooth(-0.62, -0.45, p.z) * 0.9);
            // Legs in ochre, with a dark stripe in front
            let leg = 1.0 - smooth(0.42, 0.54, p.y);
            c = c.lerp(vec3(0.27, 0.2, 0.135), leg * 0.85);
            let throat = smooth(0.3, 0.7, -n.y) * smooth(-0.35, -0.5, p.z);
            c = c.lerp(vec3(0.5, 0.45, 0.37), throat * 0.8);
            if p.z < -0.52 {
                let face = smooth(-0.52, -0.6, p.z);
                let top = smooth(0.835, 0.872, p.y + n.y * 0.012);
                let mask = vec3(0.45, 0.4, 0.33).lerp(vec3(0.15, 0.115, 0.085), top);
                c = c.lerp(mask, face * 0.9);
                // Grizzled forehead, dark cheek stripe
                c = c.lerp(vec3(0.1, 0.082, 0.066), 0.6 * smooth(0.885, 0.91, p.y) * smooth(0.02, 0.0, (ax - 0.012).abs() - 0.012));
                c = c.lerp(vec3(0.12, 0.092, 0.07), 0.7 * smooth(0.012, 0.0, (p.y - 0.862 + (p.z + 0.64) * 0.35).abs()) * smooth(-0.66, -0.63, p.z) * smooth(0.025, 0.035, ax));
                // Pale brows, dark line from the eye
                c = c.lerp(vec3(0.45, 0.39, 0.3), 0.7 * (1.0 - smooth(0.004, 0.014, vec3(ax, p.y, p.z).distance(vec3(0.028, 0.906, -0.635)))));
            }
            if p.y > 0.915 && p.z < -0.45 {
                c = c.lerp(vec3(0.17, 0.115, 0.075), smooth(0.93, 0.96, p.y));
            }
            let tail = smooth(0.4, 0.46, p.z) * smooth(0.0, 0.05, 0.75 - p.y) * smooth(0.06, 0.03, ax);
            c = c.lerp(back.lerp(flank, 0.4), tail * 0.7);
            c = c.lerp(vec3(0.03, 0.027, 0.025), tail * smooth(0.36, 0.3, p.y));
            let shag = (smooth(0.2, 0.6, p.y) * (1.0 - 0.75 * smooth(-0.56, -0.64, p.z))).max(tail).max(0.4 * smooth(0.2, 0.3, p.z) * smooth(0.3, 0.45, p.y));
            let mange = 0.8 * smooth(0.3, 0.55, fbm(p * 11.0 + 3.0, 4, 0, 77)) * smooth(0.35, 0.5, p.y) * smooth(-0.5, -0.3, p.z);
            (c, shag, mange)
        }
        1 => {
            let hair = strands(p, b.body.flow(p, n), 0.006, 0.05, 34) * 0.5 + 0.5;
            let mut c = vec3(0.075, 0.052, 0.036).lerp(vec3(0.19, 0.115, 0.062), smooth(-0.3, 0.45, fbm(p * 5.0, 3, 0, 41)));
            // Grey-tipped shoulders and flanks, dark rump and crest
            let grey = smooth(0.38, 0.52, p.y + blur) * smooth(0.76, 0.66, p.y) * smooth(0.3, 0.05, p.z);
            c = c.lerp(vec3(0.31, 0.255, 0.19), grey * (0.1 + 0.75 * hair * hair));
            c = c.lerp(vec3(0.03, 0.023, 0.02), smooth(0.69, 0.79, p.y + n.y * 0.05 + blur) * 0.9);
            c = c.lerp(vec3(0.022, 0.018, 0.016), 1.0 - smooth(0.2, 0.42, p.y + blur));
            // A light stripe from the mouth to the cheek
            c = c.lerp(vec3(0.36, 0.3, 0.22), 0.65 * smooth(0.07, 0.03, (p.y - 0.5 - (p.z + 0.75) * 0.25).abs()) * smooth(-0.47, -0.56, p.z) * smooth(-0.86, -0.76, p.z));
            // Grizzled cheeks and snout
            c = c.lerp(vec3(0.27, 0.215, 0.16), smooth(-0.66, -0.78, p.z) * 0.55 * smooth(0.45, 0.52, p.y));
            let shag = smooth(0.25, 0.45, p.y) * (1.0 - 0.8 * smooth(-0.6, -0.72, p.z));
            let mange = 0.8 * smooth(0.3, 0.52, fbm(p * 9.0 + 8.0, 4, 0, 78)) * smooth(0.3, 0.45, p.y);
            (c, shag, mange)
        }
        2 => {
            let (red, belly) = (vec3(0.2, 0.118, 0.066), vec3(0.33, 0.25, 0.175));
            let mut c = belly.lerp(red, smooth(0.7, 0.93, p.y + n.y * 0.1 + blur * 1.5));
            c = c.lerp(vec3(0.15, 0.085, 0.05), smooth(1.05, 1.13, p.y + n.y * 0.03) * smooth(-0.42, -0.3, p.z) * 0.7);
            c = c.lerp(vec3(0.2, 0.125, 0.08), 1.0 - smooth(0.55, 0.78, p.y));
            // Greyer neck, white rump and throat patch
            c = c.lerp(vec3(0.2, 0.135, 0.09), smooth(-0.35, -0.45, p.z) * 0.6);
            c = c.lerp(vec3(0.5, 0.42, 0.32), smooth(0.43, 0.5, p.z) * smooth(0.13, 0.06, ax) * smooth(0.75, 0.86, p.y));
            c = c.lerp(vec3(0.55, 0.47, 0.37), smooth(0.35, 0.7, -n.y) * smooth(-0.52, -0.6, p.z) * 0.8);
            if p.z < -0.62 && p.y > 1.3 {
                let muzzle = smooth(-0.74, -0.84, p.z);
                c = c.lerp(vec3(0.1, 0.07, 0.05), muzzle * 0.7);
                let ring = vec3(ax, p.y, p.z).distance(b.eye.at);
                c = c.lerp(vec3(0.42, 0.33, 0.23), smooth(0.034, 0.024, ring) * 0.7);
            }
            let mange = 0.5 * smooth(0.4, 0.6, fbm(p * 8.0 + 5.0, 4, 0, 79)) * smooth(0.7, 0.85, p.y) * smooth(1.35, 1.2, p.y);
            (c, 0.35 + 0.5 * smooth(-0.3, -0.42, p.z) * smooth(1.36, 1.24, p.y), mange)
        }
        3 => {
            // Dark brown, lighter and grizzled on the back and hump
            let grey = strands(p, b.body.flow(p, n), 0.011, 0.09, 33) * 0.5 + 0.5;
            let mut c = vec3(0.05, 0.03, 0.018).lerp(vec3(0.105, 0.064, 0.036), smooth(0.65, 1.0, p.y + n.y * 0.12 + blur * 2.0));
            let tips = smooth(0.92, 1.18, p.y + n.y * 0.05 + blur * 2.0) * smooth(-0.86, -0.7, p.z);
            c = c.lerp(vec3(0.25, 0.18, 0.11), tips * (0.25 + 0.6 * grey));
            c = c.lerp(vec3(0.02, 0.013, 0.009), 1.0 - smooth(0.38, 0.72, p.y + blur));
            // Pale muzzle, dark brow and ears
            c = c.lerp(vec3(0.11, 0.068, 0.04), smooth(-0.8, -0.95, p.z) * 0.8);
            c = c.lerp(vec3(0.165, 0.112, 0.07), smooth(-1.13, -1.24, p.z) * 0.8 * smooth(1.085, 1.05, p.y));
            c = c.lerp(vec3(0.045, 0.028, 0.018), smooth(0.05, 0.02, vec3(ax, p.y, p.z).distance(b.eye.at)) * 0.7);
            c = c.lerp(vec3(0.03, 0.02, 0.013), smooth(0.945, 0.925, p.y) * smooth(-1.05, -1.15, p.z) * 0.8);
            c = c.lerp(vec3(0.035, 0.022, 0.014), smooth(1.165, 1.195, p.y) * smooth(0.12, 0.14, ax) * smooth(-0.8, -0.84, p.z));
            let shag = smooth(0.12, 0.4, p.y) * (1.0 - 0.8 * smooth(-1.0, -1.1, p.z));
            let mange = 0.8 * smooth(0.32, 0.52, fbm(p * 5.0 + 2.0, 4, 0, 80)) * smooth(0.5, 0.7, p.y) * smooth(-0.8, -0.5, p.z);
            (c, shag, mange)
        }
        _ => (Vec3::splat(0.2), 0.0, 0.0),
    }
}

fn tuft(b: &Beast, p: Vec3, n: Vec3) -> Option<Tuft> {
    let (color, shag, mange) = pattern(b, p, n);
    if shag < 0.25 || mange > 0.45 {
        return None;
    }
    let ax = p.x.abs();
    let mut dense = 1.0;
    let (length, lift) = match b.kind {
        0 => {
            if p.z < -0.6 || (p.y > 0.9 && p.z < -0.5) {
                return None;
            }
            let tail = smooth(0.43, 0.48, p.z) * smooth(0.055, 0.045, ax);
            let ruff = smooth(-0.2, -0.36, p.z) * smooth(0.45, 0.6, p.y) * smooth(-0.6, -0.52, p.z).max(0.35);
            let mane = smooth(0.7, 0.76, p.y) * smooth(0.1, -0.1, p.z);
            dense += 0.8 * ruff;
            (0.036 + 0.036 * ruff + 0.018 * mane + 0.045 * tail, 15.0 + 13.0 * ruff + 10.0 * mane + 14.0 * tail)
        }
        1 => {
            if p.z < -0.62 || p.y > 0.86 || (p.y > 0.7 && p.z < -0.5 && ax > 0.05) {
                return None;
            }
            let crest = smooth(0.06, 0.02, ax) * smooth(0.2, -0.1, p.z) * smooth(0.6, 0.72, p.y);
            dense += 3.0 * crest;
            (0.042 + 0.05 * crest, 14.0 + 42.0 * crest)
        }
        2 => {
            if p.z < -0.55 || p.y < 0.72 {
                return None;
            }
            let neck = smooth(-0.3, -0.42, p.z) * smooth(-0.1, 0.5, -n.z) * smooth(1.36, 1.24, p.y);
            let tail = smooth(0.46, 0.5, p.z) * smooth(0.05, 0.03, ax);
            dense += 0.8 * neck;
            (0.022 + 0.05 * neck + 0.025 * tail, 10.0 + 14.0 * neck)
        }
        _ => {
            if p.z < -1.0 || (p.y > 1.14 && ax > 0.115 && p.z < -0.82) || p.y < 0.16 {
                return None;
            }
            let hump = smooth(1.02, 1.2, p.y) * smooth(0.2, -0.1, p.z);
            let under = smooth(0.2, 0.7, -n.y);
            let head = smooth(-0.8, -0.9, p.z);
            (0.095 + 0.035 * hump + 0.035 * under - 0.045 * head, (17.0 + 10.0 * hump) * (1.0 - 0.8 * smooth(0.2, 0.6, -n.z)))
        }
    };
    let length = length * (0.55 + 0.45 * shag);
    let width = (length * 0.75).max(0.02);
    Some(Tuft { length, width, lift, density: 1.9 * dense / (length * width), color: color * (0.92 + 0.16 * (noise(p * 23.0, 0, 3) * 0.5 + 0.5)) })
}

/// Distance to a scratch from `a` to `b`.
pub fn scratch(p: Vec3, a: Vec3, b: Vec3) -> f32 {
    let ab = b - a;
    let f = ((p - a).dot(ab) / ab.length_squared()).clamp(0.0, 1.0);
    p.distance(a + ab * f) + noise(p * 90.0, 0, 6) * 0.002 + (f * 2.0 - 1.0).abs().powi(4) * 0.006
}

/// The whole surface of an animal: hair, skin, scars, mud, nose, lids and mouth.
fn coat(b: &Beast, at: &Point) -> Texel {
    let p = at.pos;
    let normal = b.body.normal(p, b.cell * 0.6);
    if b.kind == 4 {
        return chitin(b, at, normal);
    }
    let flow = at.flow.reject_from(at.nrm).normalize_or(Vec3::Z);
    let size = [1.0f32, 1.1, 0.8, 1.9][b.kind];
    let (color, shag, mange) = pattern(b, p, at.nrm);
    let fine = strands(p, flow, 0.0019 * size, 0.026 * size * (0.5 + 0.5 * shag), 11);
    let lock = clumps(p, flow, 0.0085 * size, 12);
    // Hairs of different colour in one coat
    let agouti = strands(p, flow, 0.0032 * size, 0.018 * size, 14);
    let mut c = color * (1.0 + 0.3 * fine + 0.2 * lock * shag + 0.3 * agouti * shag);
    let mut height = (fine * 0.00055 + lock * 0.0022 * shag) * size;
    let mut rough = 0.86 - 0.08 * fine;
    // Mange: grey, scaly skin with a few hairs left
    let pores = worley(p * 260.0 / size, 0, 5).0;
    let hide = vec3(0.13, 0.093, 0.076) * (0.8 + 0.35 * fbm(p * 40.0, 3, 0, 8)) * (0.75 + 0.4 * pores);
    let bald = (mange * 1.3 - 0.25 * (fine + 1.0) * (1.0 - mange)).clamp(0.0, 1.0);
    c = c.lerp(hide, bald * 0.85);
    height = height * (1.0 - bald * 0.8) + pores * 0.0003 * bald;
    rough = rough + (0.62 - rough) * bald;
    // Old wounds
    for (a, e, w) in scars(b.kind) {
        let d = scratch(p, a, e) / (w * size);
        let open = smooth(1.0, 0.35, d);
        c = c.lerp(vec3(0.27, 0.12, 0.095), open * 0.85).lerp(vec3(0.05, 0.015, 0.012), smooth(0.3, 0.1, d) * 0.7);
        height -= open * 0.0012 * size;
        rough -= open * 0.25;
    }
    // Mud creeps up the legs and under the belly.
    let top = b.rig.bind[0].y;
    let mud = smooth(0.42, 0.0, p.y / top + fbm(p * 14.0, 4, 0, 21) * 0.3) * 0.8 + smooth(0.5, 1.0, -at.nrm.y) * 0.25 * smooth(0.0, 0.4, fbm(p * 9.0, 3, 0, 22));
    let mud = (mud + 0.2 * lock * mud).clamp(0.0, 0.9);
    c = c.lerp(vec3(0.075, 0.055, 0.039) * (1.0 + 0.4 * fine), mud);
    // Face: eye rims, nose, lips, the inside of the ears and the mouth
    let q = vec3(p.x.abs(), p.y, p.z);
    let r = b.eye.r;
    let rim = q.distance(b.eye.at + b.eye.gaze * r * 0.7) / r;
    let black = vec3(0.012, 0.01, 0.0095);
    let near = smooth(1.5, 1.05, rim);
    c = c.lerp(black, near * 0.93);
    height *= 1.0 - near;
    rough += (0.5 - rough) * near;
    let tear = scratch(q, b.eye.at + vec3(-0.5, -0.3, -0.75) * r, b.eye.at + vec3(-0.75, -1.2, -2.8) * r) / r;
    c = c.lerp(black, smooth(0.5, 0.15, tear) * 0.7);
    let nose = q.distance(b.nose.0) / b.nose.1;
    let wet = smooth(1.06, 0.92, nose + noise(p * 200.0, 0, 9) * 0.04);
    if wet > 0.0 {
        let (d1, d2) = worley(p * 700.0 / size, 0, 15);
        let leather = if b.kind == 1 { vec3(0.13, 0.07, 0.06) } else { vec3(0.016, 0.014, 0.0135) };
        c = c.lerp(leather * (0.7 + 0.5 * (d2 - d1)), wet);
        height = height * (1.0 - wet) + (d2 - d1).min(0.35) * 0.0009 * wet;
        rough += (0.27 - rough) * wet;
    }
    let (mc, mh) = b.mouth;
    let (line, corner) = b.body.lips.as_ref().map_or((mc.y, mc.z), |l| (l.height(p.z), l.corner));
    let off = p.y - line;
    let along = smooth(corner + r * 0.5, corner - r * 0.5, p.z);
    let dark = along * smooth(mh.y + r * 0.35, mh.y + r * 0.12, off.abs());
    c = c.lerp(vec3(0.016, 0.011, 0.01), dark * 0.95);
    height *= 1.0 - dark;
    rough += (0.55 - rough) * dark;
    // Inside: palate and gums
    let facing = -normal.y * off.signum();
    // The lips stay dark
    let gums = mh.x * (0.89 + 0.27 * ((p.z - mc.z) / mh.z).clamp(-1.0, 1.0));
    let inside = smooth(1.0, 0.9, p.x.abs() / gums) * along * smooth(r * 0.8, r * 0.5, off.abs()) * smooth(0.45, 0.75, facing);
    let gum = if matches!(b.kind, 1 | 2) { vec3(0.07, 0.024, 0.022) } else { vec3(0.24, 0.06, 0.052) };
    c = c.lerp(gum * (0.8 + 0.3 * fbm(p * 120.0, 2, 0, 3)), inside);
    rough += (0.45 - rough) * inside;
    // Hollow of the ear: thin hair over skin
    if let Some(e) = ear_depth(b, q, normal) {
        // Full of hair, only a deer's shows some skin
        let hollow = [vec3(0.2, 0.155, 0.115), vec3(0.06, 0.044, 0.035), vec3(0.25, 0.175, 0.13), vec3(0.05, 0.032, 0.022), Vec3::splat(0.1)][b.kind];
        c = c.lerp(hollow * (0.9 + 0.4 * fine), e * 0.8);
    }
    Texel { color: c.max(Vec3::splat(0.004)), rough: rough.clamp(0.15, 1.0), height, normal, metal: 0.0 }
}

fn ear_depth(b: &Beast, q: Vec3, n: Vec3) -> Option<f32> {
    let ear = b.rig.bind[b.rig.skeleton.bones.iter().position(|b| b.name == "ear_r")?];
    let near = smooth(0.0, 0.012, q.y - ear.y) * smooth(0.02, -0.01, ear.x - 0.03 - q.x);
    (n.z < 0.1 && q.z < ear.z + 0.02 && q.z > ear.z - 0.06).then_some(near * smooth(0.1, -0.5, n.z))
}

fn scars(kind: usize) -> Vec<(Vec3, Vec3, f32)> {
    match kind {
        0 => vec![
            (vec3(-0.018, 0.872, -0.69), vec3(0.016, 0.862, -0.74), 0.0035),
            (vec3(0.13, 0.66, -0.12), vec3(0.13, 0.57, -0.02), 0.007), (vec3(0.13, 0.67, -0.08), vec3(0.13, 0.58, 0.02), 0.006),
        ],
        1 => vec![(vec3(-0.15, 0.62, -0.1), vec3(-0.15, 0.5, 0.05), 0.009), (vec3(0.05, 0.6, -0.72), vec3(0.03, 0.545, -0.8), 0.004)],
        2 => vec![(vec3(-0.11, 0.98, 0.0), vec3(-0.125, 0.88, 0.1), 0.007)],
        3 => vec![
            (vec3(0.27, 1.02, -0.35), vec3(0.3, 0.76, -0.2), 0.008), (vec3(0.27, 1.0, -0.28), vec3(0.3, 0.74, -0.13), 0.008), (vec3(0.27, 0.97, -0.21), vec3(0.3, 0.74, -0.06), 0.007),
            (vec3(-0.012, 1.175, -1.08), vec3(-0.034, 1.1, -1.17), 0.004),
        ],
        _ => Vec::new(),
    }
}

/// Plates of dark horn, translucent wet flesh between them.
fn chitin(b: &Beast, at: &Point, normal: Vec3) -> Texel {
    let p = at.pos;
    let ax = p.x.abs();
    let plate = smooth(0.415, 0.45, p.y + (1.0 - (ax / 0.2).min(1.0)) * 0.012 + fbm(p * 30.0, 3, 0, 51) * 0.012);
    let limb = smooth(0.15, 0.24, ax);
    let horn = plate.max(limb * smooth(-0.2, 0.25, normal.y + 0.35)).max(smooth(0.2, 0.12, p.y));
    let (d1, d2) = worley(p * vec3(75.0, 75.0, 48.0), 0, 52);
    let cells = ((d2 - d1) * 3.0).min(1.0);
    let ridge = (p.z * 260.0 + noise(p * 40.0, 0, 53) * 2.5).sin();
    let blotch = fbm(p * 11.0, 4, 0, 54) * 0.5 + 0.5;
    let shell = vec3(0.028, 0.023, 0.02).lerp(vec3(0.115, 0.062, 0.035), blotch * blotch) * (0.55 + 0.5 * cells);
    // Paler, worn edges on the ridges
    let worn = smooth(0.3, 0.75, fbm(p * 38.0, 4, 0, 55) + 0.25 * normal.y);
    let shell = shell.lerp(vec3(0.22, 0.16, 0.1), worn * 0.35);
    let vein = 1.0 - smooth(0.0, 0.16, (fbm(p * 22.0, 3, 0, 56)).abs());
    let flesh = vec3(0.42, 0.25, 0.2).lerp(vec3(0.3, 0.115, 0.1), smooth(0.35, 0.75, blotch)).lerp(vec3(0.11, 0.045, 0.07), vein * 0.65);
    let wrinkle = strands(p, Vec3::X, 0.004, 0.05, 57);
    let mut c = (flesh * (1.0 + 0.2 * wrinkle)).lerp(shell, horn);
    let mut rough = 0.3 + (0.4 + 0.18 * worn - 0.3) * horn;
    let mut height = (wrinkle * 0.0011 + vein * 0.0006) * (1.0 - horn) + (cells * 0.0008 + ridge * 0.00022) * horn;
    // Pale bone of the joints and claws
    let tip = smooth(0.09, 0.0, p.y);
    c = c.lerp(vec3(0.045, 0.035, 0.028), tip);
    let (mc, mh) = b.mouth;
    let inside = smooth(1.05, 0.93, ((p - mc) / mh).length());
    c = c.lerp(vec3(0.21, 0.035, 0.04), inside);
    rough += (0.16 - rough) * inside;
    height *= 1.0 - inside;
    let mud = smooth(0.3, 0.6, fbm(p * 13.0, 4, 0, 58) + smooth(0.3, 0.0, p.y) * 0.4);
    c = c.lerp(vec3(0.06, 0.05, 0.034), mud * 0.55);
    rough += (0.75 - rough) * mud * 0.5;
    Texel { color: c, rough, height, normal, metal: 0.0 }
}

/// Iris seen from the front.
fn iris(kind: &str) -> Image {
    let n = 256u32;
    let (color, edge, pupil): (Vec3, Vec3, Vec2) = match kind {
        "wolf" => (vec3(0.46, 0.275, 0.07), vec3(0.15, 0.07, 0.02), vec2(0.32, 0.32)),
        "deer" => (vec3(0.05, 0.028, 0.014), vec3(0.02, 0.011, 0.006), vec2(0.42, 0.2)),
        "boar" => (vec3(0.1, 0.05, 0.02), vec3(0.03, 0.014, 0.007), vec2(0.28, 0.24)),
        "bear" => (vec3(0.115, 0.055, 0.02), vec3(0.03, 0.014, 0.007), vec2(0.24, 0.24)),
        _ => (vec3(0.52, 0.42, 0.08), vec3(0.2, 0.04, 0.02), vec2(0.07, 0.4)),
    };
    let pixels = (0..n * n)
        .flat_map(|i| {
            let q = (vec2((i % n) as f32, (i / n) as f32) + 0.5) / n as f32 * 2.0 - 1.0;
            let (r, a) = (q.length(), q.y.atan2(q.x));
            let fibre = noise(vec3(a.cos() * 9.0, a.sin() * 9.0, r * 1.6), 0, 4) * 0.5 + noise(vec3(a.cos() * 26.0, a.sin() * 26.0, r * 3.0), 0, 5) * 0.4;
            let mut c = color.lerp(edge, smooth(0.35, 0.8, r)) * (1.0 + 0.55 * fibre);
            c = c.lerp(Vec3::splat(0.006), smooth(0.7, 0.82, r));
            // Little white shows, reddened towards the lid
            if kind != "deer" {
                c = c.lerp(vec3(0.16, 0.085, 0.065), smooth(0.86, 0.95, r));
            }
            c = c.lerp(Vec3::splat(0.0025), smooth(1.06, 0.92, (q / pupil).length()));
            crate::sculpt::srgb(c)
        })
        .collect();
    Image { width: n, height: n, pixels }
}

pub fn painted(name: &str, base: String, mr: Option<String>, nor: Option<String>, rough: f32, cutoff: f32) -> MatId {
    Mat::register(Mat { name: name.into(), base: Some(base), mr, normal: nor, metallic: 0.0, rough, cutoff, ..Mat::default() })
}

/// Behind one lock, taken outside of rayon's threads: one of those must never wait for a beast that another makes.
static BONES: LazyLock<Vec<Skeleton>> = LazyLock::new(|| {
    let made = NAMES.map(beast::get);
    made.par_iter().zip(&BEASTS).map(|(m, b)| m.map_or_else(|| b.rig.skeleton.clone(), |m| m.skeleton.clone())).collect()
});

pub fn skeletons() -> Vec<Skeleton> {
    let mut all = BONES.clone();
    all.extend(DRONES.map(drones::drone_rig));
    all
}

pub fn build(b: &mut B, name: &str) -> bool {
    let first = super::chars::COUNT;
    if let Some(i) = DRONES.iter().position(|n| *n == name) {
        b.skeleton = Some(first + NAMES.len() + i);
        drones::drone(b, i);
        return true;
    }
    let Some(i) = NAMES.iter().position(|n| *n == name) else { return false };
    b.skeleton = Some(first + i);
    // Eyes, teeth, claws and hair are in its own mesh and picture
    if let Some(made) = beast::get(name) {
        b.bone(None).mat(&format!("made_{name}"));
        b.add_raw(made.mesh.clone());
        return true;
    }
    let (beast, skin) = (&BEASTS[i], skin(i));
    let key = |map: &str| format!("body:{name}:{map}");
    b.mat_id(painted(&format!("coat_{name}"), key("base"), Some(key("mr")), Some(key("nor")), 1.0, 0.0));
    b.add_raw(skin.mesh.clone());
    if !skin.cards.idx.is_empty() {
        b.mat_id(painted(&format!("hair_{name}"), format!("body:cards_{name}:base"), None, None, 0.82, 0.42));
        b.add_raw(skin.cards.clone());
    }
    let kind = ["wolf", "boar", "deer", "bear", "crawler"][i];
    let eye = painted(&format!("iris_{kind}"), format!("body:eye_{kind}:base"), None, None, 0.06, 0.0);
    let bone = |n: &str| Some(beast.rig.skeleton.find(n) as u32);
    b.bone(bone("head"));
    b.mat_id(eye);
    let eyes = if i == 4 { crawler_eyes().to_vec() } else { vec![(beast.eye.at, beast.eye.r)] };
    for (at, r) in eyes {
        let gaze = if i == 4 { beast.body.normal(at, 0.004) } else { beast.eye.gaze };
        for side in [1.0f32, -1.0] {
            let m = vec3(side, 1.0, 1.0);
            b.add_raw(eyeball(at * m, gaze * m, r));
        }
    }
    match i {
        0 => {
            teeth(b, beast, &[(0.0165, -0.7625, 0.017, 0.0038)], &[(0.0135, -0.7507, 0.013, 0.0034)], (0.014, 0.024, -0.7398, -0.67, 6, 0.007));
            claws(b, beast, &[-0.0235, -0.0085, 0.0085, 0.0235], 0.0035, 0.014, -0.0195);
            tongue(b, beast, 0.0125);
        }
        1 => {
            for side in [1.0f32, -1.0] {
                b.bone(bone("jaw"));
                let tusk = [vec3(side * 0.03, 0.462, -0.8), vec3(side * 0.05, 0.482, -0.825), vec3(side * 0.066, 0.515, -0.832), vec3(side * 0.066, 0.555, -0.815)];
                b.mat("tooth").tube_r(&spline(&tusk, 4), &taper(13, 0.0105, 0.001), 9);
                b.bone(bone("head"));
                let upper = [vec3(side * 0.036, 0.5, -0.785), vec3(side * 0.057, 0.497, -0.792), vec3(side * 0.066, 0.516, -0.795)];
                b.mat("tooth").tube_r(&spline(&upper, 4), &taper(9, 0.0095, 0.002), 8);
            }
            hooves(b, beast, 0.031, 0.05);
        }
        2 => {
            antlers(b, bone("head"));
            tongue(b, beast, 0.02);
            hooves(b, beast, 0.027, 0.062);
        }
        3 => {
            teeth(b, beast, &[(0.03, -1.285, 0.038, 0.0085)], &[(0.028, -1.265, 0.03, 0.0075)], (0.028, 0.05, -1.24, -1.09, 6, 0.013));
            claws(b, beast, &[-0.054, -0.027, 0.0, 0.027, 0.054], 0.0075, 0.058, -0.03);
            tongue(b, beast, 0.024);
        }
        _ => crawler_mouth(b, beast),
    }
    b.bone(None);
    true
}

pub fn taper(n: usize, a: f32, b: f32) -> Vec<f32> {
    (0..n).map(|i| a + (b - a) * (i as f32 / (n - 1) as f32).powf(1.3)).collect()
}

/// A sphere whose texture faces along `gaze`.
pub fn eyeball(at: Vec3, gaze: Vec3, r: f32) -> MeshData {
    let mut m = MeshData::default();
    let side = gaze.cross(Vec3::Y).normalize_or(Vec3::X);
    let up = side.cross(gaze);
    let (rings, seg) = (8u32, 16u32);
    for i in 0..=rings {
        let a = i as f32 / rings as f32 * 1.75;
        for k in 0..=seg {
            let (sin, cos) = (k as f32 / seg as f32 * TAU).sin_cos();
            // The cornea bulges a little.
            let bulge = 1.0 + 0.06 * (1.0 - a / 0.6).max(0.0);
            let n = gaze * a.cos() + (side * cos + up * sin) * a.sin();
            let flat = (a.sin() * 0.5 * 0.96).min(0.49);
            m.push(at + n * r * bulge, n, vec2(0.5 + cos * flat, 0.5 - sin * flat));
        }
    }
    for i in 0..rings {
        for k in 0..seg {
            let q = i * (seg + 1) + k;
            m.idx.extend([q, q + seg + 2, q + seg + 1, q, q + 1, q + seg + 2]);
        }
    }
    m
}

/// Canines as (x, z, length, radius) and rows of molars (x at the front, x at the back, z range, count, height).
fn teeth(b: &mut B, beast: &Beast, upper: &[(f32, f32, f32, f32)], lower: &[(f32, f32, f32, f32)], row: (f32, f32, f32, f32, usize, f32)) {
    let y = beast.mouth.0.y;
    let bone = |n: &str| Some(beast.rig.skeleton.find(n) as u32);
    b.mat("tooth");
    for side in [1.0f32, -1.0] {
        for (list, name, up) in [(upper, "head", 1.0f32), (lower, "jaw", -1.0)] {
            b.bone(bone(name));
            for &(x, z, l, r) in list {
                let p = vec3(side * x, y + up * l * 0.35, z);
                b.tube_r(&[p, p + vec3(side * 0.05 * l, -up * l * 0.55, 0.02 * l), p + vec3(0.0, -up * l, 0.2 * l)], &[r, r * 0.75, r * 0.08], 8);
            }
            let (xa, xb, za, zb, n, h) = row;
            for k in 0..n {
                let f = k as f32 / (n - 1) as f32;
                let p = vec3(side * (xa + (xb - xa) * f), y + up * h * 0.45, za + (zb - za) * f + if up > 0.0 { 0.0 } else { h * 0.5 });
                b.cyl(p, p - Vec3::Y * up * h * (0.8 + 0.3 * f), h * 0.42, h * 0.1, 6);
            }
        }
    }
}

/// Flat, with a furrow, from the throat to behind the lower front teeth.
fn tongue(b: &mut B, beast: &Beast, w: f32) {
    let (c, h) = beast.mouth;
    b.bone(Some(beast.rig.skeleton.find("jaw") as u32));
    let rings: Vec<Vec<Vec3>> = (0..9)
        .map(|i| {
            let f = i as f32 / 8.0;
            let half = w * 0.78 * (1.0 - (f * 2.0 - 0.9).max(0.0).powi(3) * 0.75);
            (0..12)
                .map(|k| {
                    let (sin, cos) = (k as f32 / 12.0 * TAU).sin_cos();
                    let furrow = if sin > 0.0 { 0.12 * (1.0 - cos.abs()) } else { 0.0 };
                    c + vec3(cos * half, -h.y * 0.5 + (sin * 0.35 - furrow) * half, h.z * (0.6 - 0.98 * f))
                })
                .collect()
        })
        .collect();
    b.mat("tongue").loft(&rings, true, true, 60.0);
}

fn claws(b: &mut B, beast: &Beast, toes: &[f32], r: f32, l: f32, forward: f32) {
    for leg in &beast.rig.legs {
        let toe = beast.rig.bind[leg.bones[3]];
        b.bone(Some(leg.bones[3] as u32));
        b.mat("hoof");
        for &dx in toes {
            let start = beast.body.snap(vec3(toe.x + dx, toe.y * 0.62, toe.z + forward * 3.2 + dx.abs() * 0.4)).0;
            let p = start + vec3(0.0, 0.0, r * 1.5);
            b.tube_r(&[p, p + vec3(0.0, r * 0.4, -l * 0.5), p + vec3(0.0, -r * 1.2, -l)], &[r, r * 0.8, r * 0.12], 7);
        }
    }
}

/// Cloven hooves: two rounded, slanting halves.
fn hooves(b: &mut B, beast: &Beast, r: f32, h: f32) {
    for leg in &beast.rig.legs {
        let toe = beast.rig.bind[leg.bones[3]];
        b.bone(Some(leg.bones[3] as u32));
        b.mat("hoof");
        for side in [1.0f32, -1.0] {
            let rings: Vec<Vec<Vec3>> = (0..=5)
                .map(|i| {
                    let f = i as f32 / 5.0;
                    let grow = 1.0 - 0.32 * f;
                    (0..12)
                        .map(|k| {
                            let (sin, cos) = (k as f32 / 12.0 * TAU).sin_cos();
                            // Flat towards the cleft, pointed in front
                            let x = if cos < 0.0 { cos * 0.32 } else { cos * 0.62 };
                            let z = if sin > 0.0 { -sin * 1.45 } else { -sin * 0.75 };
                            vec3(toe.x + side * (r * 0.4 + x * r * grow), f * h, toe.z - r * 0.55 + z * r * grow + f * r * 0.35)
                        })
                        .collect()
                })
                .map(|ring: Vec<Vec3>| if side > 0.0 { ring } else { ring.into_iter().rev().collect() })
                .collect();
            b.loft(&rings, true, true, 50.0);
        }
    }
}

fn antlers(b: &mut B, head: Option<u32>) {
    b.bone(head);
    b.mat("antler");
    for side in [1.0f32, -1.0] {
        // The left one is broken off.
        let whole = side > 0.0;
        let main = [
            vec3(0.037, 1.49, -0.594), vec3(0.075, 1.575, -0.55), vec3(0.15, 1.69, -0.49), vec3(0.215, 1.81, -0.5), vec3(0.235, 1.93, -0.57), vec3(0.2, 2.03, -0.66),
        ];
        let m = vec3(side, 1.0, 1.0);
        let points: Vec<Vec3> = main[..if whole { 6 } else { 4 }].iter().map(|p| *p * m).collect();
        let path = spline(&points, 5);
        let n = path.len();
        let radius = |i: usize| 0.0175 - 0.0125 * i as f32 / 25.0 + 0.0014 * (i as f32 * 2.7).sin();
        let radii: Vec<f32> = (0..n).map(|i| if whole && i + 1 == n { 0.002 } else { radius(i) }).collect();
        b.tube_r(&path, &radii, 10);
        // Burr at the root
        b.tube_r(&[path[0], path[0].lerp(path[1], 0.35)], &[0.025, 0.021], 11);
        for (at, dir, l) in [(1usize, vec3(0.25, 0.25, -1.0), 0.2), (4, vec3(0.45, 0.35, -0.9), 0.15), (10, vec3(0.55, 0.55, -0.75), 0.18), (16, vec3(0.75, 0.75, 0.15), 0.15), (21, vec3(-0.3, 0.9, 0.45), 0.13)] {
            if at + 1 >= n {
                continue;
            }
            let (p, d) = (path[at], (dir * m).normalize());
            let tine = [p - d * 0.006, p + d * l * 0.35 - Vec3::Y * 0.006, p + d * l * 0.7 + Vec3::Y * 0.012, p + d * l + Vec3::Y * 0.05];
            let fine = spline(&tine, 3);
            b.tube_r(&fine, &taper(fine.len(), radius(at) * 0.82, 0.0014), 8);
        }
    }
}

fn crawler_mouth(b: &mut B, beast: &Beast) {
    let bone = |n: &str| Some(beast.rig.skeleton.find(n) as u32);
    let y = beast.mouth.0.y;
    for side in [1.0f32, -1.0] {
        for k in 0..11 {
            let f = k as f32 / 10.0;
            let jitter = b.rng.range(0.75, 1.3);
            let p = vec3(side * (0.066 - 0.052 * f * f), y, -0.56 - f * 0.155);
            b.bone(bone("head"));
            b.mat("tooth").tube_r(&[p + Vec3::Y * 0.01, p + vec3(side * 0.003, -0.01 * jitter, 0.002), p + vec3(0.0, -0.026 * jitter, 0.008)], &[0.0042, 0.0034, 0.0005], 6);
            b.bone(bone("jaw"));
            let q = p + vec3(-side * 0.006, 0.0, 0.007);
            b.tube_r(&[q - Vec3::Y * 0.01, q + vec3(0.0, 0.008 * jitter, 0.0), q + vec3(0.0, 0.021 * jitter, 0.006)], &[0.0038, 0.003, 0.0005], 6);
        }
        // Feelers beside the maw
        b.bone(bone("head"));
        for (x, l) in [(0.075f32, 0.15f32), (0.055, 0.1)] {
            let p = vec3(side * x, 0.408, -0.62);
            let path = spline(&[p, p + vec3(side * 0.045, -0.02, -0.4 * l), p + vec3(side * 0.04, -0.045, -l), p + vec3(side * 0.01, -0.03, -1.35 * l)], 4);
            b.mat("horn").tube_r(&path, &taper(path.len(), 0.0095, 0.001), 7);
        }
    }
    // Spines between the plates
    b.mat("horn");
    for k in 0..7 {
        let z = -0.27 + 0.115 * k as f32;
        b.bone(bone(if z < -0.05 { "chest" } else if z < 0.15 { "spine" } else { "hips" }));
        for side in [1.0f32, -1.0] {
            let (p, n) = beast.body.snap(vec3(side * (0.07 + 0.01 * (k % 2) as f32), 0.56, z));
            let l = b.rng.range(0.035, 0.075);
            b.tube_r(&[p - n * 0.01, p + n * l * 0.5 + Vec3::Z * l * 0.15, p + n * l * 0.85 + Vec3::Z * l * 0.6], &[0.0095, 0.006, 0.0006], 7);
        }
    }
}
