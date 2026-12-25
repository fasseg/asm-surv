//! Arranges models on a wall for the engine demo's camera at (0, 3, 14) looking down -z.

use cooker::math::Placement;
use glam::{Quat, Vec3, vec3};

use crate::defs;
use crate::mats::Mat;
use crate::mb::B;
use crate::models;
use crate::{Error, Result};

/// Visible size at the wall.
const WALL: (f32, f32) = (28.0, 15.5);

pub fn build(args: &[&str]) -> Result<(String, Vec<u8>)> {
    let (mut yaw, mut tilt, mut real, mut words) = (35.0f32, 15.0f32, false, Vec::new());
    let (mut origin, mut looks) = (false, false);
    let mut close: Option<(&str, f32)> = None;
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
            // Only what is near a bone: `head` or `hand_r:0.12` with a radius in metres
            "--close" => {
                let v = it.next().ok_or_else(|| Error::new("--close needs a bone"))?;
                let (bone, r) = v.split_once(':').unwrap_or((v, "0.15"));
                close = Some((bone, r.parse().map_err(|_| Error::new("bad radius"))?));
            }
            // Unmoved, to look at the inside of buildings
            "--origin" => origin = true,
            // Players in some of the colours the game may give them
            "--looks" => looks = true,
            _ => words.push(a),
        }
    }
    let out = words.pop().ok_or_else(|| Error::new("no output file"))?;
    let defs = defs::load()?;
    let mut names: Vec<(&str, Option<Look>)> = Vec::new();
    // `model^40` turns this one by 40 degrees more.
    let mut turns: Vec<f32> = Vec::new();
    for w in &words {
        let (w, turn) = match w.rsplit_once('^') {
            Some((w, t)) => (w, t.parse().map_err(|_| Error::new("bad angle"))?),
            None => (*w, 0.0),
        };
        turns.resize(names.len(), 0.0);
        let (pattern, pose) = match w.split_once('@') {
            Some((name, look)) => (name, Some(Look::parse(look)?)),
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
                names.push((&d.name, pose.clone()));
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
    let mut wearers = Vec::new();
    for (name, _) in &names {
        let mut whole = rest.next().expect("one per name");
        wearers.push(whole.skeleton);
        // What the game leaves out of a player under what is worn (`leave_out` in human.c)
        let wears = |what: &[&str]| name.split('+').skip(1).any(|n| what.iter().any(|w| n.starts_with(w)));
        let suit = wears(&["wear_hazmat", "wear_exosuit"]);
        let shod = suit || wears(&["wear_sandals", "wear_boots"]);
        whole.parts.retain(|p| match Mat::get(p.mat).name.as_str() {
            "0_shirt" | "0_shirt_w" => !suit,
            "shoes_1" | "shoes_made" | "shoes_made_w" => !shod,
            _ => true,
        });
        for _ in 1..name.split('+').count() {
            let mut other = rest.next().expect("one per name");
            // Weapons with moving parts stay as they are at rest
            if other.skeleton.is_some_and(|s| set.skeletons[s].name == "held") {
                other.skeleton = None;
            }
            if let (None, Some(s)) = (other.skeleton, whole.skeleton) {
                let s = &set.skeletons[s];
                let grip = s.find("grip_r");
                for part in &mut other.parts {
                    part.mesh.transform(&s.world(&s.bind())[grip]);
                    part.bone = Some(grip as u32);
                }
            }
            // The coat has bones after the body's.
            let bones = |s: Option<usize>| s.map_or(0, |s| set.skeletons[s].bones.len());
            if other.skeleton.is_some() && bones(other.skeleton) > bones(whole.skeleton) {
                whole.skeleton = other.skeleton;
            }
            whole.parts.extend(other.parts);
        }
        set.models.push(whole);
    }
    if looks {
        set.models.iter_mut().enumerate().for_each(|(i, m)| tint(m, i));
    }
    let mut bounds = Vec::new();
    for ((model, (_, look)), wearer) in set.models.iter_mut().zip(&names).zip(wearers) {
        let skeleton = model.skeleton.map(|s| &set.skeletons[s]);
        let mut pose = skeleton.map(crate::rig::Skeleton::bind).unwrap_or_default();
        if let (Some(look), Some(skeleton)) = (look, skeleton) {
            let own = look.pose(&set.skeletons[wearer.unwrap_or(0)])?;
            pose[..own.len()].copy_from_slice(&own);
            look.worn_turns(skeleton, &mut pose);
            for part in &mut model.parts {
                skeleton.deform(&mut part.mesh, part.bone, &pose);
            }
        }
        let Some((bone, r)) = close else {
            bounds.push(model.bounds());
            continue;
        };
        let skeleton = skeleton.ok_or_else(|| Error::new("--close needs a skeleton"))?;
        let bone = skeleton.bones.iter().position(|b| b.name == bone).ok_or_else(|| Error::new(format!("no bone '{bone}'")))?;
        let c = Vec3::from(skeleton.world(&pose)[bone].translation);
        for part in &mut model.parts {
            let pos = &part.mesh.pos;
            let near = |t: &&[u32; 3]| t.iter().any(|&i| pos[i as usize].distance(c) < r * 1.15);
            part.mesh.idx = part.mesh.idx.as_chunks::<3>().0.iter().filter(near).flatten().copied().collect();
        }
        model.parts.retain(|p| !p.mesh.idx.is_empty());
        bounds.push((c - r * 0.6, c + r * 0.6));
    }
    let mut places = layout(&bounds, &turns, yaw, tilt, real);
    warn(places.iter().map(|p| p.1.scale).fold(0.0, f32::max), close.is_some() && !origin);
    if origin {
        for (_, p) in &mut places {
            (p.translation, p.scale, p.rotation) = ([0.0; 3], 1.0, [0.0, 0.0, 0.0, 1.0]);
        }
    }
    Ok((out.to_string(), crate::pack::placed(&set, &places)?))
}

/// Says what a picture of this preview shows that the game never does. Both were taken for faults of faces.
/// - Enlarged, a model is a wall to the engine's indoor light: a mesh of the pak counts from 0.75 m on, and a head
///   shown 18 times its size is one. Where its parts lie close to each other the light is shut out, in black
///   strokes with sharp edges that move with the place on the wall. In the game a player is skinned and small.
/// - A crop is open where it was cut. A sun behind it shines in and lights what faces backwards inside, the
///   lining of a mouth for one.
fn warn(scale: f32, cropped: bool) {
    if scale > 1.0 {
        println!("note: shown up to {scale:.0} times its size. Shoot with demo_c --indoor 0, or the indoor light draws black marks");
    }
    if cropped {
        println!("note: a crop is open behind. Keep the sun on the camera's side (demo_c --sun 0..90 or 270..360), or it shines in from the back");
    }
}

/// Colours for the grey parts of a player. The game has its own list.
fn tint(m: &mut crate::mb::Model, i: usize) {
    const HAIR: [[f32; 3]; 6] = [[0.03, 0.026, 0.024], [0.09, 0.055, 0.035], [0.22, 0.125, 0.07], [0.75, 0.52, 0.27], [0.42, 0.13, 0.05], [0.62, 0.6, 0.57]];
    const IRIS: [[f32; 3]; 4] = [[0.1, 0.045, 0.022], [0.22, 0.105, 0.045], [0.24, 0.21, 0.1], [0.22, 0.28, 0.33]];
    const SHIRT: [[f32; 3]; 8] =
        [[0.1, 0.12, 0.17], [0.35, 0.33, 0.28], [0.3, 0.09, 0.07], [0.12, 0.16, 0.09], [0.45, 0.33, 0.18], [0.09, 0.09, 0.09], [0.1, 0.2, 0.22], [0.24, 0.15, 0.1]];
    // Which of them come with light, medium and dark skin
    const HAIR_OF: [[usize; 6]; 3] = [[0, 1, 2, 3, 4, 5], [0, 1, 0, 2, 1, 5], [0, 1, 0, 0, 1, 5]];
    const IRIS_OF: [[usize; 4]; 3] = [[1, 3, 2, 0], [0, 1, 0, 2], [0, 0, 1, 0]];
    let skin = m.parts.iter().find_map(|p| Mat::get(p.mat).name.strip_prefix("skin_")?.rsplit_once('_')?.1.parse::<usize>().ok()).unwrap_or(0).min(2);
    for p in &mut m.parts {
        let old = Mat::get(p.mat).clone();
        let color = match old.name.as_str() {
            "0_shirt" | "0_shirt_w" => SHIRT[i % 8],
            "1_iris" => IRIS[IRIS_OF[skin][i % 4]],
            n if n == "2_face_hair" || n.starts_with("look_hair") => HAIR[HAIR_OF[skin][i % 6]],
            _ => continue,
        };
        p.mat = Mat::register(Mat { name: format!("{}_{i}", old.name), tint: color, ..old });
    }
}

/// How a model stands: `clip:seconds/bone=pitch,yaw,roll/...`, the clip may be missing, `!bone` forgets it.
#[derive(Clone)]
struct Look<'a> {
    clip: &'a str,
    time: f32,
    turns: Vec<(&'a str, Quat)>,
}

impl<'a> Look<'a> {
    fn parse(text: &'a str) -> Result<Self> {
        let mut parts = text.split('/');
        let clip = parts.next().unwrap_or("");
        let (clip, time) = clip.split_once(':').unwrap_or((clip, "0"));
        let turns = parts.map(|p| {
            let (bone, angles) = p.split_once('=')?;
            let mut a = angles.split(',').map(|v| v.parse::<f32>().ok());
            let mut next = || a.next().unwrap_or(Some(0.0));
            Some((bone, crate::biped::euler(next()?, next()?, next()?)))
        });
        Ok(Self {
            clip,
            time: time.parse().map_err(|_| Error::new("bad time"))?,
            turns: turns.collect::<Option<_>>().ok_or_else(|| Error::new("a turn is bone=pitch,yaw,roll"))?,
        })
    }

    fn pose(&self, s: &crate::rig::Skeleton) -> Result<Vec<crate::rig::Key>> {
        let mut pose = s.bind();
        if !self.clip.is_empty() {
            let clip = s.clips.iter().find(|c| c.name == self.clip).ok_or_else(|| Error::new(format!("no clip '{}'", self.clip)))?;
            pose = clip.frames[(self.time * crate::rig::FPS) as usize % clip.frames.len()].clone();
        }
        for (bone, q) in &self.turns {
            let (bone, fresh) = bone.strip_prefix('!').map_or((*bone, false), |b| (b, true));
            // What is worn may have bones of its own, see `worn_turns`
            if bone.starts_with("skirt_") {
                continue;
            }
            let i = s.bones.iter().position(|b| b.name == bone).ok_or_else(|| Error::new(format!("no bone '{bone}'")))?;
            pose[i].rot = if fresh { s.bind()[i].rot * *q } else { pose[i].rot * *q };
        }
        Ok(pose)
    }

    /// Turns the bones that a worn coat has after the body's: the game moves its skirt with the legs, a preview
    /// shows it as it hangs unless its bones are turned by hand (`skirt_fl=30,0,0`).
    fn worn_turns(&self, s: &crate::rig::Skeleton, pose: &mut [crate::rig::Key]) {
        for (bone, q) in self.turns.iter().filter(|t| t.0.starts_with("skirt_")) {
            if let Some(i) = s.bones.iter().position(|b| b.name == *bone) {
                pose[i].rot *= *q;
            }
        }
    }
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
            let aside = (c as f32 - (cols as f32 - 1.0) / 2.0) * size;
            let rot = Quat::from_rotation_x(tilt.to_radians() + (height / 14.0).atan())
                * Quat::from_rotation_y((yaw + turns[i]).to_radians() - (aside / 14.0).atan());
            let extent = if real { largest } else { turned_extent(*hi - *lo, rot) };
            let scale = size * 0.92 / extent;
            let at = vec3(
                aside,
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
