//! Arranges models on a wall for the engine demo's camera at (0, 3, 14) looking down -z.

use cooker::math::Placement;
use glam::{Quat, Vec3, vec3};

use crate::defs;
use crate::mb::B;
use crate::models;
use crate::{Error, Result};

/// Visible size at the wall.
const WALL: (f32, f32) = (28.0, 15.5);

pub fn build(args: &[&str]) -> Result<(String, Vec<u8>)> {
    let (mut yaw, mut tilt, mut real, mut words) = (35.0f32, 15.0f32, false, Vec::new());
    let mut origin = false;
    let mut it = args.iter();
    while let Some(&a) = it.next() {
        match a {
            "--yaw" => {
                let v = it.next().and_then(|v| v.parse().ok());
                yaw = v.ok_or_else(|| Error::new("--yaw needs degrees"))?;
            }
            "--tilt" => {
                let v = it.next().and_then(|v| v.parse().ok());
                tilt = v.ok_or_else(|| Error::new("--tilt needs degrees"))?;
            }
            "--real" => real = true,
            // Unmoved, to look at the inside of buildings
            "--origin" => origin = true,
            _ => words.push(a),
        }
    }
    let out = words.pop().ok_or_else(|| Error::new("no output file"))?;
    let defs = defs::load()?;
    let mut names: Vec<(&str, Option<(&str, f32)>)> = Vec::new();
    // `model^40` turns this one by 40 degrees more.
    let mut turns: Vec<f32> = Vec::new();
    for w in &words {
        let (w, turn) = match w.rsplit_once('^') {
            Some((w, t)) => (w, t.parse().map_err(|_| Error::new("bad angle"))?),
            None => (*w, 0.0),
        };
        turns.resize(names.len(), 0.0);
        let (pattern, pose) = match w.split_once('@') {
            Some((name, clip)) => {
                let (clip, time) = clip.split_once(':').unwrap_or((clip, "0"));
                (name, Some((clip, time.parse().map_err(|_| Error::new("bad time"))?)))
            }
            None => (w, None),
        };
        if pattern.starts_with("scan:") || pattern.contains('+') {
            names.push((pattern, pose));
            turns.push(turn);
            continue;
        }
        let before = names.len();
        for d in &defs {
            let hit = match pattern.strip_suffix('*') {
                Some(p) => d.name.starts_with(p),
                None => d.name == pattern,
            };
            if hit {
                names.push((&d.name, pose));
            }
        }
        turns.resize(before, 0.0);
        turns.resize(names.len(), turn);
        if names.len() == before {
            return Err(Error::new(format!("no model matches '{pattern}'")));
        }
    }
    let mut set = models::build_all(&names.iter().flat_map(|n| n.0.split('+')).collect::<Vec<_>>());
    // `a+b` shows b worn by a or in its right hand.
    let mut rest = std::mem::take(&mut set.models).into_iter();
    for (name, _) in &names {
        let mut whole = rest.next().expect("one per name");
        for _ in 1..name.split('+').count() {
            let mut other = rest.next().expect("one per name");
            if let (None, Some(s)) = (other.skeleton, whole.skeleton) {
                let s = &set.skeletons[s];
                let grip = s.find("grip_r");
                for part in &mut other.parts {
                    part.mesh.transform(&s.world(&s.bind())[grip]);
                    part.bone = Some(grip as u32);
                }
            }
            whole.parts.extend(other.parts);
        }
        set.models.push(whole);
    }
    for (model, (_, pose)) in set.models.iter_mut().zip(&names) {
        if let (Some((clip, time)), Some(s)) = (pose, model.skeleton) {
            let skeleton = &set.skeletons[s];
            let clip = skeleton
                .clips
                .iter()
                .find(|c| c.name == *clip)
                .ok_or_else(|| Error::new(format!("no clip '{clip}'")))?;
            let frame = (time * crate::rig::FPS) as usize % clip.frames.len();
            for part in &mut model.parts {
                skeleton.deform(&mut part.mesh, part.bone, &clip.frames[frame]);
            }
        }
    }
    let bounds: Vec<_> = set.models.iter().map(crate::mb::Model::bounds).collect();
    let mut places = layout(&bounds, &turns, yaw, tilt, real);
    if origin {
        for (_, p) in &mut places {
            (p.translation, p.scale, p.rotation) = ([0.0; 3], 1.0, [0.0, 0.0, 0.0, 1.0]);
        }
    }
    Ok((out.to_string(), crate::pack::placed(&set, &places)?))
}

fn layout(bounds: &[(Vec3, Vec3)], turns: &[f32], yaw: f32, tilt: f32, real: bool) -> Vec<(usize, Placement)> {
    let n = bounds.len();
    // The grid with the largest cells.
    let cell = |cols: usize| (WALL.0 / cols as f32).min(WALL.1 / n.div_ceil(cols) as f32);
    let cols = (1..=n).max_by(|&a, &b| cell(a).total_cmp(&cell(b))).unwrap_or(1);
    let (size, rows) = (cell(cols), n.div_ceil(cols));
    let largest = bounds.iter().map(|(lo, hi)| (*hi - *lo).length()).fold(0.0, f32::max);
    bounds
        .iter()
        .enumerate()
        .map(|(i, (lo, hi))| {
            let (c, r) = (i % cols, i / cols);
            // Lean each row towards the camera's height, so all are seen at the same angle.
            let height = ((rows as f32 - 1.0) / 2.0 - r as f32) * size;
            let rot = Quat::from_rotation_x(tilt.to_radians() + (height / 14.0).atan())
                * Quat::from_rotation_y((yaw + turns[i]).to_radians());
            let extent = if real { largest } else { turned_extent(*hi - *lo, rot) };
            let scale = size * 0.92 / extent;
            let at = vec3(
                (c as f32 - (cols as f32 - 1.0) / 2.0) * size,
                3.0 + height,
                0.0,
            );
            let translation = at - rot * ((*lo + *hi) * 0.5 * scale);
            let placement = Placement {
                translation: translation.to_array(),
                rotation: rot.normalize().to_array(),
                scale,
            };
            (i, placement)
        })
        .collect()
}

fn turned_extent(size: Vec3, rot: Quat) -> f32 {
    let axes = [rot * Vec3::X, rot * Vec3::Y, rot * Vec3::Z];
    let along = |axis: usize| (0..3).map(|i| axes[i][axis].abs() * size[i]).sum::<f32>();
    along(0).max(along(1))
}

/// Kept for models that want a neutral stand-in while they are being written.
pub fn stand_in(b: &mut B, boxes: &[(Vec3, Vec3)]) {
    b.mat("concrete");
    if boxes.is_empty() {
        b.cube(Vec3::ZERO, Vec3::splat(0.12), 0.01);
    }
    for (c, h) in boxes {
        b.cube(*c, *h, 0.02);
    }
}
