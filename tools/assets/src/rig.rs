//! Skeletons, clips and helpers to pose them.

use cooker::scene::Skin;
use glam::{Affine3A, Mat3, Quat, Vec3};

use crate::mb::MeshData;

pub const FPS: f32 = 30.0;

#[derive(Clone, Debug)]
pub struct Bone {
    pub name: String,
    pub parent: Option<usize>,
    /// Relative to the parent.
    pub pos: Vec3,
    pub rot: Quat,
}

#[derive(Clone, Copy, Debug)]
pub struct Key {
    pub pos: Vec3,
    pub rot: Quat,
}

#[derive(Clone, Debug)]
pub struct Clip {
    pub name: String,
    pub looped: bool,
    /// One key per bone and frame.
    pub frames: Vec<Vec<Key>>,
}

#[derive(Clone, Debug)]
pub struct Skeleton {
    pub name: String,
    pub bones: Vec<Bone>,
    pub clips: Vec<Clip>,
}

impl Clip {
    /// Looped clips wrap from the last frame to the first one after another 1/30 s.
    pub fn duration(&self) -> f32 {
        let n = self.frames.len() - usize::from(!self.looped);
        n as f32 / FPS
    }
}

impl Skeleton {
    pub fn find(&self, name: &str) -> usize {
        self.bones
            .iter()
            .position(|b| b.name == name)
            .unwrap_or_else(|| panic!("{} has no bone {name}", self.name))
    }

    pub fn bind(&self) -> Vec<Key> {
        self.bones.iter().map(|b| Key { pos: b.pos, rot: b.rot }).collect()
    }

    /// Model space transforms of a pose.
    pub fn world(&self, pose: &[Key]) -> Vec<Affine3A> {
        let mut out: Vec<Affine3A> = Vec::with_capacity(pose.len());
        for (bone, key) in self.bones.iter().zip(pose) {
            let local = Affine3A::from_rotation_translation(key.rot, key.pos);
            out.push(bone.parent.map_or(local, |p| out[p] * local));
        }
        out
    }

    /// Applies a pose to a skinned mesh, for previews.
    pub fn deform(&self, mesh: &mut MeshData, bone: Option<u32>, pose: &[Key]) {
        let bind = self.world(&self.bind());
        let posed: Vec<Affine3A> =
            self.world(pose).iter().zip(&bind).map(|(w, b)| *w * b.inverse()).collect();
        for i in 0..mesh.pos.len() {
            let rigid = Skin { bones: [bone.unwrap_or(0) as u8, 0, 0, 0], weights: [255, 0, 0, 0] };
            let skin = mesh.skin.get(i).copied().unwrap_or(rigid);
            let (mut p, mut n) = (Vec3::ZERO, Vec3::ZERO);
            for k in 0..4 {
                let w = f32::from(skin.weights[k]) / 255.0;
                if w > 0.0 {
                    let m = &posed[usize::from(skin.bones[k])];
                    p += m.transform_point3(mesh.pos[i]) * w;
                    n += m.transform_vector3(mesh.nrm[i]) * w;
                }
            }
            mesh.pos[i] = p;
            mesh.nrm[i] = n.normalize_or(Vec3::Y);
        }
        mesh.skin.clear();
    }
}

/// Shortest turn from one direction to another.
pub fn swing(from: Vec3, to: Vec3) -> Quat {
    Quat::from_rotation_arc(from.normalize_or(Vec3::Y), to.normalize_or(Vec3::Y))
}

pub struct Limb {
    pub upper: Quat,
    pub lower: Quat,
    pub joint: Vec3,
    pub end: Vec3,
}

/// Bends a two-bone limb so that its end reaches `goal`, with the middle joint towards `pole`.
/// `bind` holds the three joints of the rest pose, `bind_pole` the side its middle joint points to.
/// The rotations are in model space, relative to the rest pose.
pub fn two_bone(bind: [Vec3; 3], bind_pole: Vec3, root: Vec3, goal: Vec3, pole: Vec3) -> Limb {
    let (a, b) = (bind[1].distance(bind[0]), bind[2].distance(bind[1]));
    let d = goal.distance(root).clamp((a - b).abs() + 1e-3, (a + b) * 0.9995);
    let dir = (goal - root).normalize_or(Vec3::NEG_Y);
    let along = (a * a + d * d - b * b) / (2.0 * d);
    let out = (a * a - along * along).max(0.0).sqrt();
    let side = pole.reject_from(dir).normalize_or(dir.any_orthonormal_vector());
    let joint = root + dir * along + side * out;
    let end = root + dir * d;
    // x along the bone, z along the hinge
    let basis = |x: Vec3, hinge: Vec3| {
        let x = x.normalize_or(Vec3::X);
        let z = hinge.reject_from(x).normalize_or(x.any_orthonormal_vector());
        Mat3::from_cols(x, z.cross(x), z)
    };
    let rest_hinge = (bind[2] - bind[0]).cross(bind_pole);
    let hinge = dir.cross(side);
    let turn = |from: Vec3, to: Vec3| {
        Quat::from_mat3(&(basis(to, hinge) * basis(from, rest_hinge).transpose())).normalize()
    };
    Limb { upper: turn(bind[1] - bind[0], joint - root), lower: turn(bind[2] - bind[1], end - joint), joint, end }
}

/// Quantizes weights to four bones that sum up to 255.
pub fn skin_from(weights: &[(usize, f32)]) -> Skin {
    let mut w: Vec<(usize, f32)> = weights.iter().copied().filter(|w| w.1 > 0.0).collect();
    w.sort_by(|a, b| b.1.total_cmp(&a.1).then(a.0.cmp(&b.0)));
    w.truncate(4);
    let total: f32 = w.iter().map(|w| w.1).sum();
    let mut skin = Skin::default();
    if total <= 0.0 {
        skin.weights[0] = 255;
        return skin;
    }
    let mut left = 255;
    for (i, (bone, weight)) in w.iter().enumerate().skip(1) {
        let q = (weight / total * 255.0).round() as i32;
        skin.bones[i] = *bone as u8;
        skin.weights[i] = q as u8;
        left -= q;
    }
    // The strongest influence takes the rounding error.
    skin.bones[0] = w[0].0 as u8;
    skin.weights[0] = left as u8;
    skin
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn weights_sum_to_255() {
        for w in [vec![], vec![(3, 0.2)], vec![(1, 0.333), (2, 0.333), (3, 0.334)], vec![(0, 0.1), (1, 0.2), (2, 0.3), (3, 0.4), (4, 0.5)]] {
            let s = skin_from(&w);
            assert_eq!(s.weights.iter().map(|&w| u32::from(w)).sum::<u32>(), 255);
            assert!(s.weights[0] >= s.weights[1]);
        }
    }

    #[test]
    fn limbs_reach_their_goal() {
        let bind = [Vec3::ZERO, Vec3::new(0.1, -1.0, 0.0), Vec3::new(0.0, -2.0, 0.1)];
        let goal = Vec3::new(0.7, -1.0, 0.6);
        let l = two_bone(bind, Vec3::Z, Vec3::ZERO, goal, Vec3::X);
        let joint = l.upper * (bind[1] - bind[0]);
        let end = joint + l.lower * (bind[2] - bind[1]);
        assert!(joint.distance(l.joint) < 1e-4 && end.distance(goal) < 1e-4);
    }
}
