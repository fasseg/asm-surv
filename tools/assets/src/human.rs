//! MakeHuman's CC0 base mesh: morphing, clothes fitting and the reduction to the game's skeleton.

use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;
use std::sync::OnceLock;

use glam::{Quat, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::mb::MeshData;
use crate::rig::{Bone, Skeleton, skin_from};
use crate::tex::download;
use crate::{Error, Result};

type Weights = Vec<(usize, f32)>;

/// A polygon mesh: corner = (position, uv).
struct Obj {
    pos: Vec<Vec3>,
    uv: Vec<Vec2>,
    faces: Vec<(String, Vec<(usize, usize)>)>,
}

struct Base {
    obj: Obj,
    weights: Vec<Weights>,
    /// The same for the first person arms, by index into `arm_bones`.
    arm_weights: Vec<Weights>,
    /// Vertices whose centre is a joint, by name.
    joints: BTreeMap<String, Vec<usize>>,
    targets: BTreeMap<&'static str, Vec<(usize, Vec3)>>,
}

static BASE: OnceLock<Base> = OnceLock::new();

const TARGETS: &[&str] = &[
    "caucasian-male-young", "african-male-young", "caucasian-male-old",
    "universal-male-young-averagemuscle-averageweight", "universal-male-young-maxmuscle-averageweight",
    "universal-male-young-maxmuscle-maxweight", "universal-male-young-minmuscle-minweight",
    "universal-male-young-averagemuscle-minweight",
    "male-young-averagemuscle-averageweight-idealproportions",
    "male-young-minmuscle-minweight-uncommonproportions",
    "head-age-incr", "mouth-scale-horiz-incr", "forehead-trans-backward",
    "mouth-open", "mouth-retraction", "nose-compression", "eyebrows-left-down", "eyebrows-right-down",
    "eye-left-slit", "eye-right-slit", "head-square", "head-triangular", "head-fat-incr", "head-scale-vert-incr",
    "nose-hump-incr", "nose-scale-horiz-incr", "nose-volume-incr", "nose-trans-out", "nose-point-down",
    "chin-width-incr", "chin-prominent-incr", "chin-bones-incr", "l-cheek-bones-incr", "r-cheek-bones-incr",
    "l-cheek-volume-decr", "r-cheek-volume-decr", "l-cheek-volume-incr", "eyebrows-trans-forward", "neck-scale-horiz-incr",
    "asian-male-young", "caucasian-female-young", "african-female-young", "asian-female-young",
    "universal-female-young-averagemuscle-averageweight", "universal-female-young-averagemuscle-minweight",
    "female-young-averagemuscle-averageweight-idealproportions", "head-age-decr",
    "head-oval", "head-round", "head-rectangular", "head-invertedtriangular", "head-diamond",
    "nose-point-up", "nose-hump-decr", "nose-volume-decr", "nose-scale-horiz-decr", "nose-scale-vert-decr", "nose-width2-incr", "nose-nostrils-width-incr",
    "mouth-lowerlip-volume-incr", "mouth-upperlip-volume-incr", "mouth-lowerlip-volume-decr", "mouth-upperlip-volume-decr", "mouth-scale-horiz-decr", "mouth-laugh-lines-in",
    "chin-height-incr", "chin-height-decr", "chin-width-decr", "chin-prominent-decr", "chin-cleft-incr", "r-cheek-volume-incr",
    "eyebrows-angle-up", "eyebrows-angle-down", "l-eye-scale-incr", "r-eye-scale-incr", "l-eye-scale-decr", "r-eye-scale-decr",
    "l-eye-corner2-up", "r-eye-corner2-up", "l-eye-corner2-down", "r-eye-corner2-down", "l-eye-epicanthus-in", "r-eye-epicanthus-in",
    "l-eye-bag-incr", "r-eye-bag-incr", "l-eye-height2-incr", "r-eye-height2-incr",
];

/// Parent-first bone list; `_l` is the character's left. (name, parent, joint)
const TRUNK: &[(&str, &str, &str)] = &[
    ("hips", "", "root____head"),
    ("spine", "hips", "spine04____head"),
    ("spine_b", "spine", "spine03____head"),
    ("chest", "spine_b", "spine02____head"),
    ("neck", "chest", "neck01____head"),
    ("head", "neck", "head____head"),
    ("jaw", "head", "jaw____head"),
    ("eye_l", "head", "eye.L____head"),
    ("eye_r", "head", "eye.R____head"),
    // Lids slide over the eyeball.
    ("lid_l", "head", "eye.L____head"),
    ("lid_r", "head", "eye.R____head"),
    ("brow_l", "head", ""),
    ("brow_r", "head", ""),
];
const SHOULDER: &[(&str, &str, &str)] = &[("shoulder", "chest", "clavicle"), ("upper_arm", "shoulder", "upperarm01")];
/// The same for people and for the first person arms, the fingers come between hand and grip.
const FOREARM: &[(&str, &str, &str)] = &[("lower_arm", "upper_arm", "lowerarm01"), ("twist", "lower_arm", "lowerarm02"), ("hand", "twist", "wrist")];
const LEG: &[(&str, &str, &str)] = &[
    ("upper_leg", "hips", "upperleg01"),
    ("lower_leg", "upper_leg", "lowerleg01"),
    ("foot", "lower_leg", "foot"),
    ("toe", "foot", ""),
];
/// Everything on the skull
pub const FACE: &[&str] = &["head", "jaw", "eye_l", "eye_r", "lid_l", "lid_r", "brow_l", "brow_r"];
pub const FINGERS: [&str; 5] = ["thumb", "index", "middle", "ring", "little"];

type Named = (String, String, String);

/// Name of a finger bone for one of MakeHuman's.
fn finger_bone(name: &str) -> Option<String> {
    let mut n = name.strip_prefix("finger")?.split('-').filter_map(|v| v.parse::<usize>().ok());
    Some(format!("{}{}", FINGERS[n.next()? - 1], n.next()?))
}

/// Our bone for one of MakeHuman's.
fn target_bone(source: &str) -> String {
    let (name, side) = match source.rsplit_once('.') {
        Some((n, "L")) => (n, "_l"),
        Some((n, "R")) => (n, "_r"),
        _ => (source, ""),
    };
    let sided = |s: &str| format!("{s}{side}");
    let starts = |list: &[&str]| list.iter().any(|p| name.starts_with(p));
    if let Some(finger) = finger_bone(name) {
        sided(&finger)
    } else if starts(&["root", "pelvis"]) {
        "hips".into()
    } else if starts(&["spine05", "spine04"]) {
        "spine".into()
    } else if starts(&["spine03"]) {
        "spine_b".into()
    } else if starts(&["spine", "breast"]) {
        "chest".into()
    } else if starts(&["neck"]) {
        "neck".into()
    } else if starts(&["clavicle", "shoulder"]) {
        sided("shoulder")
    } else if starts(&["upperarm"]) {
        sided("upper_arm")
    } else if starts(&["lowerarm01"]) {
        sided("lower_arm")
    } else if starts(&["lowerarm02"]) {
        sided("twist")
    } else if starts(&["wrist", "metacarpal"]) {
        sided("hand")
    } else if starts(&["upperleg"]) {
        sided("upper_leg")
    } else if starts(&["lowerleg"]) {
        sided("lower_leg")
    } else if starts(&["foot"]) {
        sided("foot")
    } else if starts(&["toe"]) {
        sided("toe")
    } else if starts(&["jaw", "tongue", "special04", "oris01", "oris02", "oris06", "oris07"]) && source != "oris06" {
        "jaw".into()
    } else if starts(&["eye"]) {
        sided("eye")
    } else if starts(&["orbicularis03"]) {
        sided("lid")
    } else if starts(&["oculi"]) {
        sided("brow")
    } else {
        "head".into()
    }
}

/// Appends the bones of one side, `list` with joints without side.
fn add_side(out: &mut Vec<Named>, list: &[(&str, &str, &str)], s: &str, sided: impl Fn(&str) -> bool) {
    let mh = if s == "_l" { "L" } else { "R" };
    for (name, parent, joint) in list {
        let parent = if sided(parent) { format!("{parent}{s}") } else { (*parent).into() };
        out.push((format!("{name}{s}"), parent, if joint.is_empty() { String::new() } else { format!("{joint}.{mh}____head") }));
    }
}

fn add_hand(out: &mut Vec<Named>, s: &str) {
    for (i, f) in FINGERS.iter().enumerate() {
        for k in 1..=3 {
            let parent = if k == 1 { "hand".into() } else { format!("{f}{}", k - 1) };
            add_side(out, &[(&format!("{f}{k}"), &parent, &format!("finger{}-{k}", i + 1))], s, |_| true);
        }
    }
    add_side(out, &[("grip", "hand", "")], s, |_| true);
}

fn bone_names() -> Vec<Named> {
    let mut out: Vec<Named> = TRUNK.iter().map(|b| (b.0.into(), b.1.into(), b.2.into())).collect();
    for s in ["_l", "_r"] {
        add_side(&mut out, SHOULDER, s, |p| p != "chest");
        add_side(&mut out, FOREARM, s, |_| true);
        add_hand(&mut out, s);
    }
    for s in ["_l", "_r"] {
        add_side(&mut out, LEG, s, |p| p != "hips");
    }
    out
}

/// The first person arms, parents first.
fn arm_bones() -> Vec<Named> {
    let mut out = vec![("root".to_string(), String::new(), String::new())];
    for s in ["_l", "_r"] {
        add_side(&mut out, &[("upper_arm", "root", "upperarm01")], s, |_| false);
        add_side(&mut out, FOREARM, s, |_| true);
        add_hand(&mut out, s);
    }
    out
}

fn arm_target(source: &str) -> String {
    let bone = target_bone(source);
    let arm = ["upper_arm", "lower_arm", "twist", "hand"].iter().chain(&FINGERS).any(|n| bone.starts_with(n));
    if arm { bone } else { "root".into() }
}

/// The hand and its fingers on both sides.
pub fn hand_bones() -> Vec<String> {
    ["_l", "_r"]
        .iter()
        .flat_map(|s| std::iter::once(format!("hand{s}")).chain(FINGERS.iter().flat_map(move |f| (1..=3).map(move |k| format!("{f}{k}{s}")))))
        .collect()
}

fn read(path: &Path) -> Result<String> {
    std::fs::read_to_string(path)
        .map_err(|e| Error::new(format!("{}: {e}, run assets/fetch.sh", path.display())))
}

fn load_obj(path: &Path) -> Result<Obj> {
    let text = read(path)?;
    let bad = || Error::new(format!("{}: malformed", path.display()));
    let mut obj = Obj { pos: Vec::new(), uv: Vec::new(), faces: Vec::new() };
    let mut group = String::new();
    for line in text.lines() {
        let mut words = line.split_ascii_whitespace();
        match words.next() {
            Some("v") => obj.pos.push(vec3_of(words).ok_or_else(bad)?),
            Some("vt") => {
                let mut f = words.map_while(|w| w.parse::<f32>().ok());
                obj.uv.push(vec2(f.next().ok_or_else(bad)?, 1.0 - f.next().ok_or_else(bad)?));
            }
            Some("g") => group = words.next().unwrap_or("").into(),
            Some("f") => {
                let face = words
                    .map(|w| {
                        let mut i = w.split('/').map(|n| n.parse::<usize>().unwrap_or(1));
                        let v = i.next()?.checked_sub(1).filter(|&v| v < obj.pos.len())?;
                        let t = i.next().unwrap_or(1).checked_sub(1).filter(|&t| t < obj.uv.len())?;
                        Some((v, t))
                    })
                    .collect::<Option<Vec<_>>>()
                    .ok_or_else(bad)?;
                obj.faces.push((group.clone(), face));
            }
            _ => {}
        }
    }
    Ok(obj)
}

fn vec3_of<'a>(mut words: impl Iterator<Item = &'a str>) -> Option<Vec3> {
    let mut next = || words.next()?.parse::<f32>().ok();
    Some(vec3(next()?, next()?, next()?))
}

fn load_base() -> Result<Base> {
    let dir = download("makehuman");
    let obj = load_obj(&dir.join("base.obj"))?;
    let bad = |what: &str| Error::new(format!("makehuman: bad {what}"));
    let json = |name: &str| -> Result<serde_json::Value> {
        serde_json::from_str(&read(&dir.join(name))?).map_err(|e| Error::new(format!("{name}: {e}")))
    };
    let file = json("default_weights.mhw")?;
    let list = file["weights"].as_object().ok_or_else(|| bad("weights"))?;
    let load = |names: Vec<(String, String, String)>, target: &dyn Fn(&str) -> String| -> Result<Vec<Weights>> {
        let index: BTreeMap<String, usize> = names.into_iter().enumerate().map(|(i, b)| (b.0, i)).collect();
        let mut weights: Vec<Weights> = vec![Vec::new(); obj.pos.len()];
        for (name, list) in list {
            let bone = index[&target(name)];
            for entry in list.as_array().ok_or_else(|| bad("weights"))? {
                let (v, w) = (entry[0].as_u64(), entry[1].as_f64());
                let (Some(v), Some(w)) = (v, w) else { return Err(bad("weight")) };
                let of = weights.get_mut(v as usize).ok_or_else(|| bad("weight index"))?;
                match of.iter_mut().find(|e| e.0 == bone) {
                    Some(e) => e.1 += w as f32,
                    None => of.push((bone, w as f32)),
                }
            }
        }
        Ok(weights)
    };
    let weights = load(bone_names(), &target_bone)?;
    let arm_weights = load(arm_bones(), &arm_target)?;
    let file = json("default.mhskel")?;
    let mut joints = BTreeMap::new();
    for (name, list) in file["joints"].as_object().ok_or_else(|| bad("joints"))? {
        let verts: Vec<usize> = list
            .as_array()
            .into_iter()
            .flatten()
            .filter_map(|v| v.as_u64().map(|v| v as usize))
            .filter(|&v| v < obj.pos.len())
            .collect();
        joints.insert(name.clone(), verts);
    }
    let mut targets = BTreeMap::new();
    for &name in TARGETS {
        let text = read(&dir.join(format!("{name}.target")))?;
        let mut moves = Vec::new();
        for line in text.lines().filter(|l| !l.starts_with('#') && !l.trim().is_empty()) {
            let (v, rest) = line.trim().split_once(' ').ok_or_else(|| bad(name))?;
            let v = v.parse::<usize>().ok().filter(|&v| v < obj.pos.len()).ok_or_else(|| bad(name))?;
            moves.push((v, vec3_of(rest.split_ascii_whitespace()).ok_or_else(|| bad(name))?));
        }
        targets.insert(name, moves);
    }
    Ok(Base { obj, weights, arm_weights, joints, targets })
}

pub fn init() -> Result<()> {
    if BASE.get().is_none() {
        let _ = BASE.set(load_base()?);
    }
    Ok(())
}

fn base() -> &'static Base {
    BASE.get().expect("human::init ran")
}

/// Rings of faces below MakeHuman's own head island that go with the head: the seam lies low on the neck,
/// where a collar or a scarf covers it.
const NECK_RINGS: u32 = 4;
/// `Human::skin` moves the uvs of the head this far to the right, to tell them from the body's.
const HEAD_U: f32 = 2.0;
/// The red of the lips in the rings of `Human::head`: from where they meet to their rim.
pub const LIPS: (f32, f32) = (13.0, 18.0);
/// Rings of faces between where the inside of the mouth begins and the rim of the red of the lips, which
/// is the ridge on both lips.
const LIP_RIM: f32 = 7.5;
/// Where the face lies in MakeHuman's head island, as shares of its width (crown to throat) and its
/// height (ear to ear). The head's own layout gives it more room than the scalp and the ears.
const FACE_SPAN: [(f32, f32); 2] = [(0.4, 0.95), (0.33, 0.67)];
/// The head's texture: the skull's island, then the strip of the neck and the eye sockets and the mouth, (min, max).
const SKULL_BOX: (Vec2, Vec2) = (vec2(0.004, 0.004), vec2(0.832, 0.996));
const NECK_BOX: (Vec2, Vec2) = (vec2(0.842, 0.004), vec2(0.942, 0.996));
const SMALL_BOX: (Vec2, Vec2) = (vec2(0.952, 0.004), vec2(0.996, 0.25));

/// A vertex at the very back of the mouth.
const THROAT: usize = 693;

/// How far down the neck a place in the head's texture is: 0 above the neck, 1 on the seam.
pub fn down_the_neck(uv: Vec2) -> f32 {
    if uv.x > (NECK_BOX.1.x + SMALL_BOX.0.x) * 0.5 {
        return 0.0;
    }
    ((uv.x - NECK_BOX.0.x) / (NECK_BOX.1.x - NECK_BOX.0.x)).clamp(0.0, 1.0)
}

/// The vertices of the mouth, out to that ring of `Human::head`.
pub fn mouth_within(ring: f32) -> BTreeSet<usize> {
    let rings = &head().rings;
    (0..rings.len()).filter(|&v| rings[v] <= ring).collect()
}

/// The head as a part of its own, cut off at the neck seam.
struct Head {
    /// Faces of the body group above the seam with their uvs in the head's own texture, one per corner.
    faces: BTreeMap<usize, Vec<Vec2>>,
    /// The seam's vertices in order around the neck.
    seam: Vec<usize>,
    /// Rings of faces between a vertex and the back of the mouth, see `Human::head`.
    rings: Vec<f32>,
    /// Faces of the inside of the lids
    lids: BTreeSet<usize>,
    /// Rings of faces between a vertex and the line where the lips meet, and whose it is: 1 the upper lip's,
    /// -1 the lower one's, 0 nobody's.
    lips: Vec<(f32, i8)>,
}

static HEAD: OnceLock<Head> = OnceLock::new();

fn head() -> &'static Head {
    HEAD.get_or_init(|| Head::new(base()))
}

/// Stretches the span between `lo` and `hi` of 0..1 and squeezes the rest to half its length.
fn stretch(t: f32, (lo, hi): (f32, f32)) -> f32 {
    const SOFT: f32 = 0.06;
    // Density 1 outside and `more` inside, with linear ramps: its integral, by hand
    let ramp = |a: f32, x: f32| {
        let f = ((x - a) / SOFT).clamp(0.0, 1.0);
        SOFT * f * f * 0.5 + (x - a - SOFT).max(0.0)
    };
    let inside = |x: f32| ramp(lo - SOFT, x) - ramp(hi, x);
    let more = 1.0 / inside(1.0);
    (t + more * inside(t)) / 2.0
}

impl Head {
    fn new(base: &Base) -> Self {
        let obj = &base.obj;
        let corners = |faces: &[usize]| faces.iter().flat_map(|&i| obj.faces[i].1.iter().copied()).collect::<Vec<_>>();
        // Islands of MakeHuman's layout
        let mut island: Vec<usize> = (0..obj.uv.len()).collect();
        fn root(of: &mut [usize], mut i: usize) -> usize {
            while of[i] != i {
                of[i] = of[of[i]];
                i = of[i];
            }
            i
        }
        let body: Vec<usize> = (0..obj.faces.len()).filter(|&i| obj.faces[i].0 == "body").collect();
        for &i in &body {
            let f = &obj.faces[i].1;
            for c in &f[1..] {
                let (a, b) = (root(&mut island, f[0].1), root(&mut island, c.1));
                island[a] = b;
            }
        }
        let mut islands: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
        for &i in &body {
            islands.entry(root(&mut island, obj.faces[i].1[0].1)).or_default().push(i);
        }
        let islands: Vec<Vec<usize>> = islands.into_values().collect();
        let height = |faces: &[usize]| corners(faces).iter().fold((f32::INFINITY, f32::NEG_INFINITY), |(lo, hi), c| (lo.min(obj.pos[c.0].y), hi.max(obj.pos[c.0].y)));
        // The skull is the highest island, the trunk the largest
        let skull = islands.iter().max_by(|a, b| height(a).1.total_cmp(&height(b).1)).expect("a body");
        let trunk = islands.iter().max_by_key(|f| f.len()).expect("a body");
        // Down the neck, a ring of faces at a time
        let mut ring: BTreeMap<usize, u32> = corners(skull).iter().map(|c| (c.0, 0)).collect();
        let mut strip: Vec<usize> = Vec::new();
        let mut left: Vec<usize> = trunk.clone();
        for k in 1..=NECK_RINGS {
            let (next, rest): (Vec<usize>, Vec<usize>) = left.iter().partition(|&&i| obj.faces[i].1.iter().any(|c| ring.contains_key(&c.0)));
            for c in corners(&next) {
                ring.entry(c.0).or_insert(k);
            }
            strip.extend(next);
            left = rest;
        }
        let mut seam: Vec<usize> = ring.iter().filter(|r| *r.1 == NECK_RINGS).map(|r| *r.0).collect();
        let axis = seam.iter().map(|&v| obj.pos[v]).sum::<Vec3>() / seam.len() as f32;
        let around = |p: Vec3| (p.x - axis.x).atan2(p.z - axis.z);
        seam.sort_by(|&a, &b| around(obj.pos[a]).total_cmp(&around(obj.pos[b])));
        let top = seam.iter().map(|&v| obj.pos[v].y).fold(f32::NEG_INFINITY, f32::max);

        let bounds = |faces: &[usize]| corners(faces).iter().fold((Vec2::INFINITY, Vec2::NEG_INFINITY), |(lo, hi), c| (lo.min(obj.uv[c.1]), hi.max(obj.uv[c.1])));
        let into = |(lo, hi): (Vec2, Vec2), share: Vec2| lo + (hi - lo) * share;
        let mut faces: BTreeMap<usize, Vec<Vec2>> = BTreeMap::new();
        let (lo, hi) = bounds(skull);
        for &i in skull {
            let uv = |c: &(usize, usize)| {
                let share = (obj.uv[c.1] - lo) / (hi - lo);
                into(SKULL_BOX, vec2(stretch(share.x, FACE_SPAN[0]), stretch(share.y, FACE_SPAN[1])))
            };
            faces.insert(i, obj.faces[i].1.iter().map(uv).collect());
        }
        // The neck is rolled out: around it along v, cut open at the back
        for &i in &strip {
            let f = &obj.faces[i].1;
            let middle = around(f.iter().map(|c| obj.pos[c.0]).sum::<Vec3>() / f.len() as f32);
            let uv = |c: &(usize, usize)| {
                let turn = around(obj.pos[c.0]);
                let turn = turn - ((turn - middle) / std::f32::consts::TAU).round() * std::f32::consts::TAU;
                into(NECK_BOX, vec2(ring[&c.0] as f32 / NECK_RINGS as f32, turn / std::f32::consts::TAU + 0.5))
            };
            faces.insert(i, f.iter().map(uv).collect());
        }
        // Out of the mouth, as `Human::mouth` goes
        let mut rings = vec![f32::MAX; obj.pos.len()];
        rings[THROAT] = 0.0;
        for k in 1..40 {
            let next: Vec<usize> = body.iter().map(|&i| &obj.faces[i].1).filter(|f| f.iter().any(|c| rings[c.0] < k as f32)).flatten().map(|c| c.0).collect();
            next.into_iter().for_each(|v| rings[v] = rings[v].min(k as f32));
        }
        // Eye sockets and the inside of the mouth, one below the other
        let small: Vec<&Vec<usize>> = islands.iter().filter(|f| f.len() < skull.len() && height(f).0 > top).collect();
        let lids = small.iter().filter(|f| corners(f).iter().all(|c| c.0 != THROAT)).flat_map(|f| f.iter().copied()).collect();
        // On the face the rings are counted from where the inside of the mouth begins in MakeHuman's layout,
        // behind where the lips meet: from the throat they come around the corners of the closed mouth first and
        // reach the middle of the upper lip late
        let inside: BTreeSet<usize> = small.iter().filter(|f| corners(f).iter().any(|c| c.0 == THROAT)).flat_map(|f| corners(f)).map(|c| c.0).collect();
        let mut out = vec![f32::MAX; obj.pos.len()];
        corners(skull).iter().filter(|c| inside.contains(&c.0)).for_each(|c| out[c.0] = 0.0);
        for k in 1..30 {
            let next: Vec<usize> = skull.iter().map(|&i| &obj.faces[i].1).filter(|f| f.iter().any(|c| out[c.0] < k as f32)).flatten().map(|c| c.0).collect();
            next.into_iter().for_each(|v| out[v] = out[v].min(k as f32));
        }
        (0..out.len()).filter(|&v| out[v] < f32::MAX).for_each(|v| rings[v] = out[v] + LIPS.1 - LIP_RIM);
        // Which lip a vertex is of. The line where the inside begins runs around the opening: from one corner
        // of the mouth to the other the upper way and the lower way. Outwards a ring at a time
        let line: BTreeSet<usize> = (0..out.len()).filter(|&v| out[v] == 0.0).collect();
        let mut beside: BTreeMap<usize, BTreeSet<usize>> = BTreeMap::new();
        for f in skull.iter().map(|&i| &obj.faces[i].1) {
            for (k, c) in f.iter().enumerate() {
                let d = f[(k + 1) % f.len()].0;
                if line.contains(&c.0) && line.contains(&d) {
                    beside.entry(c.0).or_default().insert(d);
                    beside.entry(d).or_default().insert(c.0);
                }
            }
        }
        let by_x = |a: &&usize, b: &&usize| obj.pos[**a].x.total_cmp(&obj.pos[**b].x);
        let (left, right) = (*line.iter().min_by(by_x).expect("lips"), *line.iter().max_by(by_x).expect("lips"));
        let ways: Vec<Vec<usize>> = beside[&left].iter().map(|&first| {
            let mut way = vec![left, first];
            while way[way.len() - 1] != right && way.len() <= line.len() {
                let (before, at) = (way[way.len() - 2], way[way.len() - 1]);
                way.push(*beside[&at].iter().find(|v| **v != before).expect("the lips' line is closed"));
            }
            way[1..way.len() - 1].to_vec()
        }).collect();
        assert!(ways.len() == 2 && ways[0].len() + ways[1].len() + 2 == line.len(), "the lips' line has two ways");
        let high = |way: &[usize]| way.iter().map(|&v| obj.pos[v].y).sum::<f32>() / way.len() as f32;
        let upper = usize::from(high(&ways[1]) > high(&ways[0]));
        let mut lips: Vec<(f32, i8)> = out.iter().map(|o| (*o, 0)).collect();
        ways[upper].iter().for_each(|&v| lips[v].1 = 1);
        ways[1 - upper].iter().for_each(|&v| lips[v].1 = -1);
        for k in 1..=LIP_RIM as usize + 2 {
            for f in skull.iter().map(|&i| &obj.faces[i].1) {
                if let Some(side) = f.iter().filter(|c| out[c.0] == (k - 1) as f32).map(|c| lips[c.0].1).find(|s| *s != 0) {
                    for c in f.iter().filter(|c| out[c.0] == k as f32) {
                        if lips[c.0].1 == 0 {
                            lips[c.0].1 = side;
                        }
                    }
                }
            }
        }
        for (k, of) in small.iter().enumerate() {
            let (lo, hi) = bounds(of);
            let cell = vec2(1.0, 1.0 / small.len() as f32);
            for &i in *of {
                let uv = |c: &(usize, usize)| into(SMALL_BOX, (vec2(0.0, k as f32) + 0.02 + (obj.uv[c.1] - lo) / (hi - lo) * 0.96) * cell);
                faces.insert(i, obj.faces[i].1.iter().map(uv).collect());
            }
        }
        Self { faces, seam, rings, lids, lips }
    }
}

/// Closes the lips of a body at rest, in MakeHuman's space: its mouth is a little open, which shows as a dark
/// gap with teeth in it. Each lip goes half of the way and a little more, all of it where they meet, nothing at
/// its rim. The bones are where they were: the jaw opens the mouth as before.
fn close_lips(source: &mut [Vec3]) {
    let lips = &head().lips;
    // The rings of each lip near the line as curves over x: the mouth is not level, so heights are compared
    // at the same x
    let curve = |side: i8, ring: f32| {
        let mut c: Vec<(f32, f32)> = (0..lips.len()).filter(|&v| lips[v] == (ring, side)).map(|v| (source[v].x, source[v].y)).collect();
        c.sort_by(|a, b| a.0.total_cmp(&b.0));
        c
    };
    let curves: [Vec<Vec<(f32, f32)>>; 2] = [1, -1].map(|side| (0..=3).map(|ring| curve(side, ring as f32)).collect());
    let wide = curves[0][0].last().expect("lips").0 - curves[0][0][0].0;
    let at = |c: &[(f32, f32)], x: f32| {
        let k = c.partition_point(|p| p.0 < x);
        (k > 0 && k < c.len()).then(|| c[k - 1].1 + (c[k].1 - c[k - 1].1) * (x - c[k - 1].0) / (c[k].0 - c[k - 1].0).max(1e-6))
    };
    // From the lowest of the upper lip at x to the highest of the lower one
    let gap = |x: f32| {
        let upper = curves[0].iter().filter_map(|c| at(c, x)).fold(f32::MAX, f32::min);
        upper - curves[1].iter().filter_map(|c| at(c, x)).fold(f32::MIN, f32::max)
    };
    for v in 0..lips.len() {
        let (ring, side) = lips[v];
        if side != 0 && ring < LIP_RIM + 1.5 {
            let open = gap(source[v].x);
            if open > 0.0 && open < 0.2 * wide {
                source[v].y -= f32::from(side) * (open * 0.5 + 0.01 * wide) * fade(LIP_RIM + 1.5, 3.0, ring);
            }
        }
    }
}

/// A morphed body in game space: metres, feet on the ground, facing -z.
#[derive(Clone)]
pub struct Human {
    /// In MakeHuman's space, which clothes are fitted in.
    source: Vec<Vec3>,
    pub pos: Vec<Vec3>,
    pub nrm: Vec<Vec3>,
    scale: f32,
    ground: f32,
    lumps: Vec<Lump>,
    /// Bone weights for skin and clothes, softer than MakeHuman's where limbs meet the trunk.
    cloth: Vec<Weights>,
    /// Bind pose without clips.
    pub skeleton: Skeleton,
}

/// A deformation of the body.
#[derive(Clone, Copy, Debug)]
pub enum Lump {
    /// Moves what is closer than `r` to `at`.
    Bump { at: Vec3, r: f32, push: Vec3 },
    /// Thickens around the line from `a` to `b`, fading out at the ends.
    Limb { a: Vec3, b: Vec3, r: f32, scale: f32 },
}

impl Lump {
    fn push(&self, p: Vec3) -> Vec3 {
        let fade = |f: f32| {
            let f = f.clamp(0.0, 1.0);
            f * f * (3.0 - 2.0 * f)
        };
        match *self {
            Self::Bump { at, r, push } => p + push * fade(1.0 - p.distance(at) / r),
            Self::Limb { a, b, r, scale } => {
                let ab = b - a;
                let f = (p - a).dot(ab) / ab.length_squared();
                let on = a + ab * f;
                let w = fade((f + 0.25) * 4.0) * fade((1.25 - f) * 4.0) * fade((1.6 - p.distance(on) / r) * 2.0);
                p + (p - on) * (scale - 1.0) * w
            }
        }
    }
}

/// What to keep of a mesh part.
pub type Keep<'a> = &'a dyn Fn(Vec3, usize) -> bool;

impl Human {
    pub fn new(name: &str, morph: &[(&str, f32)], height: f32) -> Self {
        let base = base();
        let mut source = base.obj.pos.clone();
        for (target, amount) in morph {
            for (v, d) in &base.targets[target] {
                source[*v] += *d * *amount;
            }
        }
        let body: Vec<usize> = (0..13380).collect();
        let (lo, hi) = body.iter().fold((f32::INFINITY, f32::NEG_INFINITY), |(lo, hi), &v| {
            (lo.min(source[v].y), hi.max(source[v].y))
        });
        close_lips(&mut source);
        let scale = height / (hi - lo);
        let mut h = Self {
            source,
            pos: Vec::new(),
            nrm: Vec::new(),
            scale,
            ground: lo,
            lumps: Vec::new(),
            cloth: Vec::new(),
            skeleton: Skeleton { name: name.into(), bones: Vec::new(), clips: Vec::new() },
        };
        h.pos = h.source.iter().map(|p| h.place(*p)).collect();
        h.nrm = normals(&h.pos, &base.obj);
        h.skeleton.bones = h.bones();
        h.cloth = h.soft_weights();
        h
    }

    /// The same body on the same skeleton with another face. The skull stays, so that hair and hats fit everybody.
    pub fn with_face(&self, morph: &[(&str, f32)]) -> Self {
        let base = base();
        let eye = (self.eye(true) + self.eye(false)) * 0.5;
        let mut h = self.clone();
        for (target, amount) in morph {
            for (v, d) in &base.targets[target] {
                h.source[*v] += *d * *amount;
            }
        }
        // Another people's face comes with another height and size: laid back on this skull
        let skull: Vec<usize> = (0..13380).filter(|&v| self.pos[v].y > eye.y + 0.03 || (self.pos[v].z > eye.z + 0.08 && self.pos[v].y > eye.y - 0.05)).collect();
        let n = skull.len() as f32;
        let middle = |of: &[Vec3]| skull.iter().map(|&v| of[v]).sum::<Vec3>() / n;
        let (from, to) = (middle(&h.source), middle(&self.source));
        let size = |of: &[Vec3], c: Vec3| skull.iter().map(|&v| of[v].distance(c)).sum::<f32>();
        let scale = size(&self.source, to) / size(&h.source, from);
        for (v, p) in h.source.iter_mut().enumerate() {
            let q = self.pos[v] - eye;
            let share = fade(-0.17, -0.12, q.y) * fade(0.085, 0.04, q.y) * fade(0.1, 0.07, q.z);
            *p = self.source[v].lerp(to + (*p - from) * scale, share);
        }
        close_lips(&mut h.source);
        h.pos = h.source.iter().map(|p| h.place(*p)).collect();
        h.nrm = normals(&h.pos, &base.obj);
        h
    }

    /// Presses a mesh onto the skin, `high` above it at most.
    pub fn press(&self, m: &mut MeshData, high: f32) {
        for p in &mut m.pos {
            let v = (0..13380).min_by(|&a, &b| self.pos[a].distance_squared(*p).total_cmp(&self.pos[b].distance_squared(*p))).unwrap_or(0);
            let n = self.nrm[v].normalize_or(Vec3::Y);
            let up = (*p - self.pos[v]).dot(n);
            *p += n * (up.clamp(high * 0.5, high) - up);
        }
    }

    /// Carries things made for this body over to another one: moves them as the skin nearby moves.
    /// `soft` is how far away skin still counts, `snug` how much closer loose things sit, metres.
    pub fn refit(&self, to: &Self, m: &mut MeshData, soft: f32, snug: f32) {
        let joint = |name: &str| self.skeleton.world(&self.skeleton.bind())[self.skeleton.find(name)].translation;
        let (neck, shoulder) = (joint("neck").y, joint("upper_arm_r").x);
        let moved = |p: Vec3| {
            let near = (0..13380).map(|v| self.pos[v].distance_squared(p)).fold(f32::INFINITY, f32::min).sqrt();
            let h = soft.max(near * 0.3);
            let (mut sum, mut skin, mut weight) = (Vec3::ZERO, Vec3::ZERO, 0.0f32);
            for v in 0..13380 {
                let d2 = self.pos[v].distance_squared(p);
                if d2 < (near + 4.0 * h).powi(2) {
                    let w = (-(d2.sqrt() - near) / h).exp();
                    sum += (to.pos[v] - self.pos[v]) * w;
                    skin += to.pos[v] * w;
                    weight += w;
                }
            }
            let q = p + sum / weight.max(1e-9);
            // Below the head it sits closer: her clothes underneath are thinner than his
            let off = q - skin / weight.max(1e-9);
            let far = off.length();
            // Bare arms leave the most room, but some of it stays
            let arm = fade(shoulder + 0.02, shoulder + 0.1, p.x.abs());
            let much = snug * fade(0.01, 0.05, far) * (1.0 + 1.6 * arm);
            q - off.normalize_or_zero() * (much.min(0.55 * far) * fade(neck, neck - 0.04, p.y))
        };
        let done: Vec<(Vec3, Vec3)> = m
            .pos
            .par_iter()
            .zip(&m.nrm)
            .map(|(&p, &n)| {
                let (x, y) = n.normalize_or(Vec3::Y).any_orthonormal_pair();
                let q = moved(p);
                let turned = (moved(p + x * 0.004) - q).cross(moved(p + y * 0.004) - q).normalize_or(n);
                (q, if turned.dot(n) < 0.0 { -turned } else { turned })
            })
            .collect();
        (m.pos, m.nrm) = done.into_iter().unzip();
    }

    /// Spreads the weights around armpits, seat and groin and in the corners of the mouth, which would crease sharply.
    fn soft_weights(&self) -> Vec<Weights> {
        let base = base();
        let world = self.skeleton.world(&self.skeleton.bind());
        let joints = ["upper_arm_l", "upper_arm_r", "upper_leg_l", "upper_leg_r"].map(|b| Vec3::from(world[self.skeleton.find(b)].translation));
        let mut around: Vec<Vec<usize>> = vec![Vec::new(); self.pos.len()];
        for (_, f) in &base.obj.faces {
            for i in 0..f.len() {
                let (a, b) = (f[i].0, f[(i + 1) % f.len()].0);
                around[a].push(b);
                around[b].push(a);
            }
        }
        let lips = ["L", "R"].map(|s| self.mean(&[format!("oris03.{s}____tail"), format!("oris07.{s}____tail")]));
        let near: Vec<(usize, f32)> = (0..self.pos.len())
            .filter_map(|v| {
                let reach = |of: &[Vec3]| of.iter().map(|j| j.distance(self.pos[v])).fold(f32::INFINITY, f32::min);
                let limbs = ((0.19 - reach(&joints)) / 0.09).clamp(0.0, 1.0) * 0.65;
                let share = limbs.max(((0.021 - reach(&lips)) / 0.012).clamp(0.0, 1.0) * 0.6);
                (share > 0.0 && !around[v].is_empty()).then_some((v, share))
            })
            .collect();
        let mut out = base.weights.clone();
        for _ in 0..14 {
            let next: Vec<Weights> = near
                .iter()
                .map(|&(v, share)| {
                    let mut mix: BTreeMap<usize, f32> = BTreeMap::new();
                    out[v].iter().for_each(|w| *mix.entry(w.0).or_default() += w.1 * (1.0 - share));
                    let part = share / around[v].len() as f32;
                    around[v].iter().flat_map(|n| &out[*n]).for_each(|w| *mix.entry(w.0).or_default() += w.1 * part);
                    mix.into_iter().filter(|w| w.1 > 0.004).collect()
                })
                .collect();
            near.iter().zip(next).for_each(|(n, w)| out[n.0] = w);
        }
        out
    }

    fn place(&self, p: Vec3) -> Vec3 {
        let p = vec3(-p.x, p.y - self.ground, -p.z) * self.scale;
        self.lumps.iter().fold(p, |p, l| l.push(p))
    }

    /// Deforms the body and whatever it wears, the bones stay.
    pub fn grow(&mut self, lumps: Vec<Lump>) {
        self.lumps = lumps;
        self.pos = self.source.iter().map(|p| self.place(*p)).collect();
        self.nrm = normals(&self.pos, &base().obj);
    }

    fn joint(&self, name: &str) -> Vec3 {
        let v = &base().joints[name];
        v.iter().map(|&v| self.pos[v]).sum::<Vec3>() / v.len() as f32
    }

    fn mean(&self, joints: &[String]) -> Vec3 {
        joints.iter().map(|j| self.joint(j)).sum::<Vec3>() / joints.len() as f32
    }

    fn bones(&self) -> Vec<Bone> {
        let mut world: Vec<Vec3> = Vec::new();
        let mut out: Vec<Bone> = Vec::new();
        for (name, parent, joint) in bone_names() {
            let right = name.ends_with("_r");
            let s = if right { "R" } else { "L" };
            let mut rot = Quat::IDENTITY;
            let pos = match name.trim_end_matches(['l', 'r']) {
                "toe_" => self.mean(&(1..=5).map(|t| format!("toe{t}-1.{s}____head")).collect::<Vec<_>>()),
                // Far behind the brow, so that a nod of it slides the skin up the forehead.
                "brow_" => self.joint(&format!("oculi01.{s}____head")).with_z(self.joint("head____head").z),
                "grip_" => {
                    let hand = self.hand(right);
                    rot = hand.grip;
                    hand.centre
                }
                _ => self.joint(&joint),
            };
            let parent = out.iter().position(|b| b.name == parent);
            // Only grips are turned and they have no children.
            out.push(Bone { name, parent, pos: parent.map_or(pos, |p| pos - world[p]), rot });
            world.push(pos);
        }
        out
    }

    /// Directions of a hand in the bind pose.
    pub fn hand(&self, right: bool) -> Hand {
        let s = if right { "R" } else { "L" };
        let j = |n: &str| self.joint(&format!("{n}.{s}____head"));
        let knuckles = self.mean(&(2..=5).map(|f| format!("finger{f}-1.{s}____head")).collect::<Vec<_>>());
        let wrist = j("wrist");
        // From the little finger to the index
        let up = (j("finger2-1") - j("finger5-1")).normalize();
        let forward = (knuckles - wrist).reject_from(up).normalize();
        let mut palm = forward.cross(up);
        if palm.dot(j("finger1-3") - wrist) < 0.0 {
            palm = -palm;
        }
        // A fist holds things tilted forwards, between a pistol's grip and an axe's haft.
        let tilt = 32f32.to_radians();
        let grip_up = glam::Mat3::from_cols(if right { -palm } else { palm }, up, -forward);
        let grip = Quat::from_mat3(&grip_up) * Quat::from_rotation_x(tilt);
        Hand { wrist, knuckles, up, forward, palm, grip, centre: knuckles + palm * 0.034 - forward * 0.012 }
    }

    /// Bind pose of the first person arms, unturned except for the grips.
    pub fn arm_skeleton(&self) -> Skeleton {
        let mut world: Vec<Vec3> = Vec::new();
        let mut bones: Vec<Bone> = Vec::new();
        for (name, parent, joint) in arm_bones() {
            let grip = name.starts_with("grip").then(|| self.hand(name.ends_with("_r")));
            let pos = match &grip {
                Some(h) => h.centre,
                None if joint.is_empty() => Vec3::ZERO,
                None => self.joint(&joint),
            };
            let parent = bones.iter().position(|b| b.name == parent);
            bones.push(Bone { name, parent, pos: parent.map_or(pos, |p| pos - world[p]), rot: grip.map_or(Quat::IDENTITY, |h| h.grip) });
            world.push(pos);
        }
        Skeleton { name: "arms".into(), bones, clips: Vec::new() }
    }

    /// Joints of a finger from its root to its tip, 0 is the thumb.
    pub fn finger(&self, right: bool, finger: usize) -> [Vec3; 4] {
        let s = if right { "R" } else { "L" };
        let j = |k: usize, end: &str| self.joint(&format!("finger{}-{k}.{s}____{end}", finger + 1));
        [j(1, "head"), j(2, "head"), j(3, "head"), j(3, "tail")]
    }

    /// Smoothly subdivided skin of the arms, weighted for `arm_skeleton`.
    pub fn arm_skin(&self, rounds: usize, keep: &dyn Fn(Vec3) -> bool) -> MeshData {
        let base = base();
        let faces = base.obj.faces.iter().filter(|(g, f)| {
            g == "body"
                && f.iter().all(|c| base.arm_weights[c.0].iter().any(|w| w.0 != 0))
                && keep(f.iter().map(|c| self.pos[c.0]).sum::<Vec3>() / f.len() as f32)
        });
        // Only what is used, so that the rim is known
        let mut ids: BTreeMap<usize, usize> = BTreeMap::new();
        let mut m = Smooth::default();
        for (_, f) in faces {
            let face = f.iter().map(|&(v, t)| {
                let id = *ids.entry(v).or_insert_with(|| {
                    m.pos.push(self.pos[v]);
                    m.weights.push(base.arm_weights[v].iter().copied().collect());
                    m.pos.len() - 1
                });
                (id, base.obj.uv[t])
            });
            let face = face.collect();
            m.faces.push(face);
        }
        for _ in 0..rounds {
            m = m.subdivide();
        }
        m.mesh()
    }

    /// Triangles of a base mesh group. `keep` sees the face's centre and its strongest bone.
    pub fn part(&self, group: &str, hidden: &BTreeSet<usize>, keep: Keep<'_>) -> MeshData {
        let base = base();
        let faces = base.obj.faces.iter().filter(|(g, f)| {
            g == group && !f.iter().all(|c| hidden.contains(&c.0)) && {
                let centre = f.iter().map(|c| self.pos[c.0]).sum::<Vec3>() / f.len() as f32;
                keep(centre, strongest(&base.weights[f[0].0]))
            }
        });
        weld(faces.map(|f| &f.1), |v| (self.pos[v], self.nrm[v], skin_from(&self.cloth[v])), &base.obj.uv)
    }

    /// The whole skin as `part` gives it, but what lies above the neck seam has the uvs of the head's own
    /// texture, see `split_head`.
    pub fn skin(&self, hidden: &BTreeSet<usize>) -> MeshData {
        self.skin_with(hidden, false).0
    }

    /// The skin as `skin` gives it, but with the head divided once into smaller faces on a smooth surface: its
    /// outline is round in a close look. The seam's points stay where they are, so head and body still meet,
    /// and the bones' weights are those of the corners around.
    pub fn skin_fine(&self, hidden: &BTreeSet<usize>) -> MeshData {
        let (base, head) = (base(), head());
        let (_, mut m) = split_head(&self.skin(hidden));
        let seam: BTreeSet<usize> = head.seam.iter().copied().collect();
        let mut ids: BTreeMap<usize, usize> = BTreeMap::new();
        let mut from: Vec<usize> = Vec::new();
        let mut cage = Smooth::default();
        for (&i, uvs) in &head.faces {
            let f = &base.obj.faces[i].1;
            if f.iter().all(|c| hidden.contains(&c.0)) {
                continue;
            }
            let face = f.iter().zip(uvs).map(|(&(v, _), uv)| {
                let id = *ids.entry(v).or_insert_with(|| {
                    cage.pos.push(self.pos[v]);
                    cage.weights.push(self.cloth[v].iter().copied().collect());
                    from.push(v);
                    from.len() - 1
                });
                (id, *uv + vec2(HEAD_U, 0.0))
            });
            let face = face.collect();
            cage.faces.push(face);
        }
        let mut sides: BTreeMap<(usize, usize), u32> = BTreeMap::new();
        for f in &cage.faces {
            for k in 0..f.len() {
                let (a, b) = (f[k].0, f[(k + 1) % f.len()].0);
                *sides.entry((a.min(b), a.max(b))).or_default() += 1;
            }
        }
        let mut fine = cage.subdivide();
        // Around the eyes the faces are small already and the lids must go on fitting the eyeballs: there the
        // new points lie on the old faces. They come as `subdivide` makes them: corners, faces, sides in order
        let flat = cage.pos.iter().copied();
        let flat = flat.chain(cage.faces.iter().map(|f| f.iter().map(|c| cage.pos[c.0]).sum::<Vec3>() / f.len() as f32));
        let flat: Vec<Vec3> = flat.chain(sides.keys().map(|&(a, b)| (cage.pos[a] + cage.pos[b]) * 0.5)).collect();
        assert_eq!(flat.len(), fine.pos.len());
        let eyes = [self.eye(false), self.eye(true)];
        for (p, q) in fine.pos.iter_mut().zip(flat) {
            let d = eyes.iter().map(|e| e.distance(q)).fold(f32::INFINITY, f32::min);
            let t = ((d - 0.018) / 0.01).clamp(0.0, 1.0);
            *p = q.lerp(*p, t * t * (3.0 - 2.0 * t));
        }
        // The rim on the seam is the body's rim: its points stay, and the new ones between them go again.
        // A corner's faces are [it, next side's middle, the face's middle, last side's middle]
        let mut at = 0;
        let mut gone = Vec::new();
        for f in &cage.faces {
            let n = f.len();
            for k in 0..n {
                let (a, b) = (f[k].0, f[(k + 1) % n].0);
                if seam.contains(&from[a]) && seam.contains(&from[b]) && sides[&(a.min(b), a.max(b))] == 1 {
                    fine.faces[at + (k + 1) % n][3] = f[k];
                    gone.push(at + k);
                }
            }
            at += n;
        }
        for i in gone {
            fine.faces[i].remove(1);
        }
        for (id, v) in from.iter().enumerate().filter(|v| seam.contains(v.1)) {
            fine.pos[id] = self.pos[*v];
        }
        let fine = fine.mesh();
        let bits = |p: Vec3| p.to_array().map(f32::to_bits);
        let theirs: BTreeMap<[u32; 3], Vec3> = seam.iter().map(|&v| (bits(self.pos[v]), self.nrm[v])).collect();
        let first = m.pos.len() as u32;
        for i in 0..fine.pos.len() {
            m.push(fine.pos[i], theirs.get(&bits(fine.pos[i])).copied().unwrap_or(fine.nrm[i]), fine.uv[i]);
            m.skin.push(fine.skin[i]);
        }
        m.idx.extend(fine.idx.iter().map(|i| i + first));
        m
    }

    /// The skin above the neck seam with the uvs of the head's own texture, and for every vertex in x and y
    /// where it lies in MakeHuman's layout, which the skin pictures of the pack have. z says where on the
    /// face it is, by the rings of faces around the mouth: `LIPS` are the red of the lips, less is inside the
    /// mouth. -1 is the inside of the lids.
    pub fn head(&self) -> (MeshData, Vec<Vec3>) {
        let (mut m, theirs) = self.skin_with(&BTreeSet::new(), true);
        m.uv.iter_mut().for_each(|uv| uv.x -= HEAD_U);
        (m, theirs)
    }

    fn skin_with(&self, hidden: &BTreeSet<usize>, only_head: bool) -> (MeshData, Vec<Vec3>) {
        let (base, head) = (base(), head());
        let mut m = MeshData::default();
        let mut theirs = Vec::new();
        let mut seen = BTreeMap::new();
        for (i, (group, f)) in base.obj.faces.iter().enumerate() {
            let own = head.faces.get(&i);
            if group != "body" || f.iter().all(|c| hidden.contains(&c.0)) || (only_head && own.is_none()) {
                continue;
            }
            let ids: Vec<u32> = f
                .iter()
                .enumerate()
                .map(|(k, &(v, t))| {
                    let uv = own.map_or(base.obj.uv[t], |uv| uv[k] + vec2(HEAD_U, 0.0));
                    *seen.entry((v, uv.to_array().map(f32::to_bits))).or_insert_with(|| {
                        m.skin.push(skin_from(&self.cloth[v]));
                        theirs.push(base.obj.uv[t].extend(if head.lids.contains(&i) { -1.0 } else { head.rings[v] }));
                        m.push(self.pos[v], self.nrm[v], uv)
                    })
                })
                .collect();
            for k in 1..ids.len() - 1 {
                m.idx.extend([ids[0], ids[k], ids[k + 1]]);
            }
        }
        (m, theirs)
    }

    /// The seam between head and body: a closed loop low around the neck, in order. The head's skin ends
    /// here, and whatever body it sits on begins here.
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn neck_seam(&self) -> Vec<Vec3> {
        head().seam.iter().map(|&v| self.pos[v]).collect()
    }

    /// On which side of the neck seam a point lies: true for the head. The seam is not flat, so this asks
    /// for its height on the side of the neck the point is on. For meshes that were not made from this one.
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn above_neck(&self, p: Vec3) -> bool {
        let seam = self.neck_seam();
        let n = seam.len();
        let centre = seam.iter().sum::<Vec3>() / n as f32;
        // Newell's normal of the loop, turned upwards
        let up = (0..n).map(|i| (seam[i] - centre).cross(seam[(i + 1) % n] - centre)).sum::<Vec3>().normalize_or(Vec3::Y);
        let up = if up.y < 0.0 { -up } else { up };
        let (x, z) = up.any_orthonormal_pair();
        let around = |q: Vec3| (q - centre).dot(x).atan2((q - centre).dot(z));
        let turn = around(p);
        let wrap = |a: f32| a - (a / std::f32::consts::TAU).round() * std::f32::consts::TAU;
        for i in 0..n {
            let (a, b) = (seam[i], seam[(i + 1) % n]);
            let (from, step) = (wrap(turn - around(a)), wrap(around(b) - around(a)));
            if step != 0.0 && (0.0..=1.0).contains(&(from / step)) {
                return (p - a.lerp(b, from / step)).dot(up) > 0.0;
            }
        }
        (p - centre).dot(up) > 0.0
    }

    /// The lining of the mouth, behind the lips. Returns its mesh and its vertices.
    /// An empty one is `tight`, as it would pierce the cheeks of a gaunt face.
    pub fn mouth(&self, tight: bool) -> (MeshData, BTreeSet<usize>) {
        let base = base();
        // Nine rings of faces around a vertex at the very back, the lips come after them
        let mut lining = BTreeSet::from([THROAT]);
        let mut deep = lining.clone();
        for i in 0..9 {
            if i == 8 {
                deep = lining.clone();
            }
            let ring = base.obj.faces.iter().filter(|(g, f)| g == "body" && f.iter().any(|c| lining.contains(&c.0)));
            let ring: Vec<usize> = ring.flat_map(|(_, f)| f.iter().map(|c| c.0)).collect();
            lining.extend(ring);
        }
        let faces = base.obj.faces.iter().filter(|(g, f)| g == "body" && f.iter().all(|c| lining.contains(&c.0)));
        let centre = deep.iter().map(|&v| self.pos[v]).sum::<Vec3>() / deep.len() as f32;
        let at = |v: usize| if tight && deep.contains(&v) { self.pos[v].lerp(centre, 0.22) } else { self.pos[v] };
        let m = weld(faces.map(|f| &f.1), |v| (at(v), self.nrm[v], skin_from(&self.cloth[v])), &base.obj.uv);
        (m, lining)
    }

    /// The dark behind the lips of a mouth with teeth: a bag around both rows of teeth, well inside the face.
    /// MakeHuman's own lining lies 0 to 6 mm under the skin and takes 500 triangles. This one takes 58, too few to
    /// get coarser levels that could cross the skin (`MIN_TRIANGLES` in the cooker's mesh.rs), and looks the same
    /// in a mouth. The black strokes on chins that it was made for were not the lining's: the indoor light drew
    /// them on enlarged previews, see `preview::warn`.
    ///
    /// Also returns the vertices of the skin that it stands for: fewer than the lining has, as the lips have to
    /// reach in behind the bag's rim, or one looks past it out of the head from the side.
    pub fn mouth_bag(&self) -> (MeshData, BTreeSet<usize>) {
        const HALF: usize = 6;
        // How far it keeps from the face. Found in pictures that had the indoor light's marks: nearer may do as well
        const FAR: f32 = 0.011;
        let base = base();
        let (_, lining) = self.mouth(false);
        let rings = &head().rings;
        let inside: BTreeSet<usize> = lining.iter().copied().filter(|&v| rings[v] <= 8.0).collect();
        // Where the skin of the lips ends: the sides that only one face of the lining has
        let mut sides: BTreeMap<(usize, usize), u32> = BTreeMap::new();
        for (_, f) in base.obj.faces.iter().filter(|(g, f)| g == "body" && f.iter().all(|c| inside.contains(&c.0))) {
            for k in 0..f.len() {
                let (a, b) = (f[k].0, f[(k + 1) % f.len()].0);
                *sides.entry((a.min(b), a.max(b))).or_default() += 1;
            }
        }
        let mut beside: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
        for (a, b) in sides.iter().filter(|s| *s.1 == 1).map(|s| *s.0) {
            beside.entry(a).or_default().push(b);
            beside.entry(b).or_default().push(a);
        }
        let by_x = |a: &&usize, b: &&usize| self.pos[**a].x.total_cmp(&self.pos[**b].x);
        let (first, last) = (*beside.keys().min_by(by_x).expect("a mouth"), *beside.keys().max_by(by_x).expect("a mouth"));
        // From one corner to the other, by the upper lip and by the lower one
        let mut ways: Vec<Vec<usize>> = beside[&first].iter().map(|&second| {
            let mut way = vec![first, second];
            while way[way.len() - 1] != last {
                let (before, at) = (way[way.len() - 2], way[way.len() - 1]);
                way.push(*beside[&at].iter().find(|v| **v != before).expect("the rim of the mouth is closed"));
            }
            way
        }).collect();
        let high = |way: &Vec<usize>| way.iter().map(|&v| self.pos[v].y).sum::<f32>() / way.len() as f32;
        ways.sort_by(|a, b| high(b).total_cmp(&high(a)));
        assert!(ways.len() == 2, "a mouth has two lips");
        let along = |way: &[usize], t: f32| {
            let length: f32 = way.windows(2).map(|w| self.pos[w[0]].distance(self.pos[w[1]])).sum();
            let mut left = length * t;
            for w in way.windows(2) {
                let d = self.pos[w[0]].distance(self.pos[w[1]]);
                if left <= d {
                    return self.pos[w[0]].lerp(self.pos[w[1]], left / d.max(1e-6));
                }
                left -= d;
            }
            self.pos[last]
        };
        let skin = self.head().0;
        // Behind the face by at least that much, seen from the front
        let behind = |p: Vec3, by: f32| {
            let face = crate::body::hit(&skin, p.with_z(p.z - 0.1), Vec3::Z).map_or(p.z, |q| q.z);
            p.with_z(p.z.max(face + by))
        };
        let (lo, hi) = lining.iter().map(|&v| self.pos[v]).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| (lo.min(p), hi.max(p)));
        let middle = (self.pos[first] + self.pos[last]) * 0.5;
        let mut rings: [Vec<Vec3>; 3] = Default::default();
        for k in 0..2 * HALF {
            let t = (k % HALF) as f32 / HALF as f32;
            // Over the upper lip and back under the lower one
            let (way, t, up) = if k < HALF { (&ways[0], t, 1.0) } else { (&ways[1], 1.0 - t, -1.0) };
            let out = vec3(-(t * std::f32::consts::PI).cos(), up * (t * std::f32::consts::PI).sin(), 0.0);
            // It begins behind the lips, wider than where their skin ends. Close to it at the corners, where one
            // looks past the rim from the side
            rings[0].push(behind(along(way, t) + out * vec3(0.004, 0.003, 0.0) + Vec3::Z * 0.001, 0.002 + (FAR - 0.002) * out.y * out.y));
            let reach = vec3(out.x * (hi.x - lo.x) * 0.5, out.y * if up > 0.0 { hi.y - middle.y } else { middle.y - lo.y }, 0.0);
            // As wide as the cheeks let it
            let wide = |z: f32| {
                let axis = middle.with_z(z);
                let most = crate::body::hit(&skin, axis, reach.normalize()).map_or(f32::INFINITY, |q| q.distance(axis) - FAR);
                axis + reach.normalize() * (reach.length() * 1.12).min(most)
            };
            rings[1].push(behind(wide(middle.z + 0.01 + 0.009 * out.x * out.x), FAR));
            rings[2].push(behind(wide(middle.z + (hi.z - middle.z) * 0.8), FAR));
        }
        let mut m = MeshData::default();
        let near = |p: Vec3| *lining.iter().min_by(|a, b| self.pos[**a].distance_squared(p).total_cmp(&self.pos[**b].distance_squared(p))).expect("a mouth");
        let centre = middle.with_z(middle.z + (hi.z - middle.z) * 0.4);
        for p in rings.iter().flatten() {
            // It has no picture; spread out all the same, so that tangents can be made
            m.push(*p, (centre - *p).normalize_or(Vec3::NEG_Z), (p.truncate() - middle.truncate()) * (4.0 + 40.0 * (p.z - lo.z)));
            m.skin.push(skin_from(&self.cloth[near(*p)]));
        }
        let n = 2 * HALF as u32;
        for ring in 0..2 {
            for k in 0..n {
                let (a, b) = (ring * n + k, ring * n + (k + 1) % n);
                m.idx.extend([a, b, a + n, b, b + n, a + n]);
            }
        }
        for k in 1..n - 1 {
            m.idx.extend([2 * n, 2 * n + k, 2 * n + k + 1]);
        }
        // Seen from inside
        for t in m.idx.as_chunks_mut::<3>().0 {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            if (b - a).cross(c - a).dot(centre - a) < 0.0 {
                t.swap(1, 2);
            }
        }
        (m, inside)
    }

    /// Cloth around a part of the body: smoothed, moved outwards by `offset` and with a turned-in rim.
    pub fn shell(&self, group: &str, keep: Keep<'_>, offset: &dyn Fn(Vec3) -> f32, smooth: usize) -> MeshData {
        let base = base();
        let mut faces: Vec<Vec<usize>> = Vec::new();
        for (g, f) in &base.obj.faces {
            let centre = f.iter().map(|c| self.pos[c.0]).sum::<Vec3>() / f.len() as f32;
            // By majority, so that edges follow the topology
            let mut bones: BTreeMap<usize, f32> = BTreeMap::new();
            f.iter().flat_map(|c| &base.weights[c.0]).for_each(|w| *bones.entry(w.0).or_default() += w.1);
            let bone = strongest(&bones.into_iter().collect::<Vec<_>>());
            if g == group && keep(centre, bone) {
                faces.push(f.iter().map(|c| c.0).collect());
            }
        }
        // Edges used once are the rim.
        let mut edges: BTreeMap<(usize, usize), i32> = BTreeMap::new();
        let mut around: BTreeMap<usize, BTreeSet<usize>> = BTreeMap::new();
        for f in &faces {
            for i in 0..f.len() {
                let (a, b) = (f[i], f[(i + 1) % f.len()]);
                *edges.entry((a.min(b), a.max(b))).or_default() += 1;
                around.entry(a).or_default().insert(b);
                around.entry(b).or_default().insert(a);
            }
        }
        let rim: BTreeSet<usize> =
            edges.iter().filter(|e| *e.1 == 1).flat_map(|e| [e.0.0, e.0.1]).collect();
        let mut order: Vec<usize> = around.keys().copied().collect();
        order.sort_unstable();
        let mut at: BTreeMap<usize, Vec3> = order.iter().map(|&v| (v, self.pos[v])).collect();
        for _ in 0..smooth {
            let next = order.iter().map(|v| {
                let ring: Vec<Vec3> = around[v]
                    .iter()
                    .filter(|n| !rim.contains(v) || rim.contains(n))
                    .map(|n| at[n])
                    .collect();
                let mean = ring.iter().sum::<Vec3>() / ring.len().max(1) as f32;
                (*v, at[v].lerp(if ring.is_empty() { at[v] } else { mean }, 0.5))
            });
            at = next.collect();
        }
        let face_normals = |at: &BTreeMap<usize, Vec3>| {
            let mut n: BTreeMap<usize, Vec3> = BTreeMap::new();
            for f in &faces {
                for i in 1..f.len() - 1 {
                    let t = [f[0], f[i], f[i + 1]];
                    let c = (at[&t[1]] - at[&t[0]]).cross(at[&t[2]] - at[&t[0]]);
                    t.iter().for_each(|v| *n.entry(*v).or_default() += c);
                }
            }
            n
        };
        let n = face_normals(&at);
        let inner: BTreeMap<usize, Vec3> =
            order.iter().map(|v| (*v, at[v] - n[v].normalize_or(Vec3::Y) * 0.004)).collect();
        // Smoothing shrinks, never go below the skin.
        let mut out: BTreeMap<usize, f32> = order
            .iter()
            .map(|v| (*v, offset(self.pos[*v]) + (self.pos[*v] - at[v]).dot(n[v].normalize_or(Vec3::Y)).max(0.0)))
            .collect();
        // No spikes and no holes between neighbours
        for _ in 0..2 {
            let next = order.iter().map(|v| {
                let mean = around[v].iter().map(|n| out[n]).sum::<f32>() / around[v].len().max(1) as f32;
                (*v, out[v].max(mean))
            });
            out = next.collect();
        }
        for v in &order {
            *at.get_mut(v).expect("same keys") += n[v].normalize_or(Vec3::Y) * out[v];
        }
        // Loose cloth spans hollows instead of following them.
        for _ in 0..if smooth > 2 { 12 } else { 0 } {
            let n = face_normals(&at);
            let next = order.iter().map(|v| {
                let (p, dir) = (at[v], n[v].normalize_or(Vec3::Y));
                let mean = around[v].iter().map(|n| at[n]).sum::<Vec3>() / around[v].len().max(1) as f32;
                let deep = (mean - p).dot(dir) - 0.0015;
                (*v, if rim.contains(v) || deep <= 0.0 { p } else { p + dir * deep })
            });
            at = next.collect();
        }
        let world = self.skeleton.world(&self.skeleton.bind());
        // Pushed outwards it crumples in the armpits,
        let shoulders = ["upper_arm_l", "upper_arm_r"].map(|b| Vec3::from(world[self.skeleton.find(b)].translation));
        for _ in 0..if smooth > 2 { 8 } else { 0 } {
            let next = order.iter().map(|v| {
                let d = shoulders.iter().map(|s| s.distance(self.pos[*v])).fold(f32::INFINITY, f32::min);
                let mean = around[v].iter().map(|n| at[n]).sum::<Vec3>() / around[v].len().max(1) as f32;
                let share = ((0.16 - d) / 0.06).clamp(0.0, 1.0);
                if rim.contains(v) || share <= 0.0 {
                    return (*v, at[v]);
                }
                // but stays clear of the sleeve below
                let (p, q, dir) = (at[v].lerp(mean, 0.5 * share), self.pos[*v], self.nrm[*v].normalize_or(Vec3::Y));
                (*v, p + dir * (offset(q) - 0.01 - (p - q).dot(dir)).clamp(0.0, 0.03) * share)
            });
            at = next.collect();
        }
        // Nor does it follow the cleft between the legs.
        let (hips, middle) = (world[self.skeleton.find("hips")].translation.y, world[self.skeleton.find("hips")].translation.z);
        for _ in 0..if smooth > 2 { 30 } else { 0 } {
            let next = order.iter().map(|v| {
                let q = self.pos[*v];
                let mean = around[v].iter().map(|n| at[n]).sum::<Vec3>() / around[v].len().max(1) as f32;
                (*v, if q.x.abs() > 0.035 || q.y > hips || rim.contains(v) { at[v] } else { mean })
            });
            at = next.collect();
        }
        for v in &order {
            let mut p = at[v];
            // Still outside of what is below in front
            let (q, dir) = (self.pos[*v], self.nrm[*v]);
            if smooth > 2 && q.x.abs() < 0.035 && q.y < hips && q.z < middle && (dir.y < -0.5 || dir.z < -0.3) {
                p += dir * (offset(q) - (p - q).dot(dir)).clamp(0.0, 0.028);
            }
            // The legs don't go through each other.
            let x = self.pos[*v].x;
            if p.x * x <= 0.0 {
                p.x = if x.abs() < 0.001 { 0.0 } else { x.signum() * x.abs().min(0.002) };
            }
            at.insert(*v, p);
        }
        let n = face_normals(&at);
        let mut m = MeshData::default();
        let mut tri = |v: [usize; 3], p: [Vec3; 3], n: [Vec3; 3]| {
            let c = (p[1] - p[0]).cross(p[2] - p[0]).normalize_or(Vec3::Y);
            for i in 0..3 {
                m.skin.push(skin_from(&self.cloth[v[i]]));
                let at = m.push(p[i], n[i].normalize_or(c), crate::mb::planar_uv(p[i], c));
                m.idx.push(at);
            }
        };
        for f in &faces {
            for i in 1..f.len() - 1 {
                let v = [f[0], f[i], f[i + 1]];
                tri(v, v.map(|v| at[&v]), v.map(|v| n[&v]));
            }
            for i in 0..f.len() {
                let (a, b) = (f[i], f[(i + 1) % f.len()]);
                if edges[&(a.min(b), a.max(b))] == 1 {
                    let q = [at[&a], inner[&a], inner[&b], at[&b]];
                    let out = (q[1] - q[0]).cross(q[3] - q[0]);
                    tri([a, a, b], [q[0], q[1], q[2]], [out; 3]);
                    tri([a, b, b], [q[0], q[2], q[3]], [out; 3]);
                }
            }
        }
        self.still(&mut m);
        m
    }

    /// Takes a mesh off the bones that play the face, for what only lies on it.
    pub fn still(&self, m: &mut MeshData) {
        let head = self.skeleton.find("head") as u8;
        let still = |b: u8| ["eye_", "lid_", "brow_"].iter().any(|n| self.skeleton.bones[usize::from(b)].name.starts_with(n));
        m.skin.iter_mut().flat_map(|s| &mut s.bones).filter(|b| still(**b)).for_each(|b| *b = head);
    }

    /// Copies the weights of the closest body vertices.
    pub fn attach(&self, m: &mut MeshData) {
        let weights = &self.cloth;
        m.skin = m
            .pos
            .iter()
            .map(|p| {
                let near = (0..13380)
                    .min_by(|&a, &b| self.pos[a].distance_squared(*p).total_cmp(&self.pos[b].distance_squared(*p)))
                    .unwrap_or(0);
                skin_from(&weights[near])
            })
            .collect();
        self.still(m);
    }

    /// Points all over the skin with the bones that move them, to carry the weights over to another mesh:
    /// every vertex of the body and the middle of every face.
    pub fn samples(&self) -> Vec<Sample> {
        let base = base();
        let mut used = BTreeSet::new();
        let mut out = Vec::new();
        for (_, f) in base.obj.faces.iter().filter(|(g, _)| g == "body") {
            let share = 1.0 / f.len() as f32;
            let mut mix: BTreeMap<usize, f32> = BTreeMap::new();
            for c in f {
                self.cloth[c.0].iter().for_each(|w| *mix.entry(w.0).or_default() += w.1 * share);
                if used.insert(c.0) {
                    out.push(Sample { pos: self.pos[c.0], nrm: self.nrm[c.0], weights: self.cloth[c.0].clone() });
                }
            }
            let mean = |of: &[Vec3]| f.iter().map(|c| of[c.0]).sum::<Vec3>() * share;
            out.push(Sample { pos: mean(&self.pos), nrm: mean(&self.nrm).normalize_or(Vec3::Y), weights: mix.into_iter().collect() });
        }
        out
    }

    /// The outermost point of a base mesh group in a direction, among those `near` accepts.
    pub fn support(&self, dir: Vec3, near: &dyn Fn(Vec3) -> bool) -> Vec3 {
        (0..13380)
            .map(|v| self.pos[v])
            .filter(|p| near(*p))
            .max_by(|a, b| a.dot(dir).total_cmp(&b.dot(dir)))
            .unwrap_or(Vec3::ZERO)
    }

    /// Bounds of the vertices whose main bone is in the list.
    pub fn bounds_of(&self, bones: &[&str]) -> (Vec3, Vec3) {
        let ids: Vec<usize> = bones.iter().map(|b| self.skeleton.find(b)).collect();
        (0..13380).filter(|&v| ids.contains(&strongest(&base().weights[v]))).fold(
            (Vec3::INFINITY, Vec3::NEG_INFINITY),
            |(lo, hi), v| (lo.min(self.pos[v]), hi.max(self.pos[v])),
        )
    }

    pub fn eye(&self, right: bool) -> Vec3 {
        self.joint(if right { "eye.R____head" } else { "eye.L____head" })
    }

    /// Fits a clothing item. Returns its mesh and the body vertices it hides.
    pub fn wear(&self, path: &str) -> Result<(MeshData, BTreeSet<usize>)> {
        let path = download(path);
        let fit = Fit::load(&path)?;
        let obj = load_obj(&path.with_extension("obj"))?;
        if obj.pos.len() != fit.anchors.len() {
            return Err(Error::new(format!("{}: vertex counts differ", path.display())));
        }
        let weights = &self.cloth;
        let scale = Vec3::from(fit.scale.map(|(a, b, axis, size)| {
            (self.source[a][axis] - self.source[b][axis]).abs() / size
        }));
        let mut pos = Vec::new();
        let mut skins = Vec::new();
        for (v, w, offset) in &fit.anchors {
            let p: Vec3 = (0..3).map(|i| self.source[v[i]] * w[i]).sum::<Vec3>() + *offset * scale;
            pos.push(self.place(p));
            let mut mix: BTreeMap<usize, f32> = BTreeMap::new();
            for i in 0..3 {
                for (bone, weight) in &weights[v[i]] {
                    *mix.entry(*bone).or_default() += weight * w[i].max(0.0);
                }
            }
            skins.push(skin_from(&mix.into_iter().collect::<Vec<_>>()));
        }
        let nrm = normals(&pos, &obj);
        let mesh = weld(obj.faces.iter().map(|f| &f.1), |v| (pos[v], nrm[v], skins[v]), &obj.uv);
        Ok((mesh, fit.hidden))
    }
}

/// A point on the skin and the bones that move it.
pub struct Sample {
    pub pos: Vec3,
    pub nrm: Vec3,
    pub weights: Vec<(usize, f32)>,
}

pub struct Hand {
    pub wrist: Vec3,
    pub knuckles: Vec3,
    pub up: Vec3,
    pub forward: Vec3,
    pub palm: Vec3,
    pub grip: Quat,
    pub centre: Vec3,
}

/// Head and body of `Human::skin`, each with its own uvs. Also after thinning out: the seam stays closed
/// as long as both were thinned out as one mesh.
pub fn split_head(m: &MeshData) -> (MeshData, MeshData) {
    let side = |head: bool| {
        let mut place = vec![u32::MAX; m.pos.len()];
        let mut out = MeshData::default();
        for t in m.idx.as_chunks::<3>().0 {
            // A triangle across the seam goes where most of it is
            if (t.iter().filter(|&&i| m.uv[i as usize].x > HEAD_U - 0.5).count() >= 2) != head {
                continue;
            }
            for &i in t {
                let i = i as usize;
                if place[i] == u32::MAX {
                    let uv = m.uv[i] - vec2(if m.uv[i].x > HEAD_U - 0.5 { HEAD_U } else { 0.0 }, 0.0);
                    place[i] = out.push(m.pos[i], m.nrm[i], uv);
                    out.skin.extend(m.skin.get(i).copied());
                }
                out.idx.push(place[i]);
            }
        }
        out
    };
    (side(true), side(false))
}

/// One side of `split_head` thinned out to `target` triangles, more of them staying where `weight` is higher.
/// Its points on the seam stay, which are those the `other` side has too.
pub fn thin_side(m: &MeshData, other: &MeshData, target: usize, weight: &dyn Fn(Vec3) -> f32) -> MeshData {
    if m.idx.len() / 3 <= target {
        return m.clone();
    }
    let bits = |p: Vec3| p.to_array().map(f32::to_bits);
    let theirs: BTreeSet<[u32; 3]> = other.pos.iter().map(|p| bits(*p)).collect();
    let locks: Vec<bool> = m.pos.iter().map(|p| theirs.contains(&bits(*p))).collect();
    let positions: Vec<[f32; 3]> = m.pos.iter().map(|p| p.to_array()).collect();
    let attributes: Vec<f32> = (0..m.pos.len()).flat_map(|i| [m.nrm[i].x, m.nrm[i].y, m.nrm[i].z, m.uv[i].x, m.uv[i].y].map(|a| a * weight(m.pos[i]))).collect();
    let idx = meshopt::simplify_with_attributes_and_locks_decoder(&m.idx, &positions, &attributes, &[0.4, 0.4, 0.4, 1.0, 1.0], 5 * size_of::<f32>(), &locks, target * 3, 0.5, meshopt::SimplifyOptions::Prune, None);
    let mut place = vec![u32::MAX; m.pos.len()];
    let mut out = MeshData::default();
    for i in idx {
        let v = i as usize;
        if place[v] == u32::MAX {
            place[v] = out.push(m.pos[v], m.nrm[v], m.uv[v]);
            out.skin.extend(m.skin.get(v).copied());
        }
        out.idx.push(place[v]);
    }
    out
}

/// A strip under the rim of the head's neck, just inside the body's. The engine thins out head and body each
/// on its own for its far levels and their rims part: then this shows, and not what is behind the neck.
pub fn neck_skirt(head: &mut MeshData, body: &MeshData) {
    const DOWN: f32 = 0.012;
    const IN: f32 = 0.004;
    let bits = |p: Vec3| p.to_array().map(f32::to_bits);
    let theirs: BTreeSet<[u32; 3]> = body.pos.iter().map(|p| bits(*p)).collect();
    // Edges of one triangle only, in its direction, between points the body has too
    let mut open: BTreeMap<(u32, u32), bool> = BTreeMap::new();
    for t in head.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (t[k], t[(k + 1) % 3]);
            if open.remove(&(b, a)).is_none() {
                open.insert((a, b), true);
            }
        }
    }
    let rim: Vec<(u32, u32)> = open.into_keys().filter(|(a, b)| [a, b].iter().all(|i| theirs.contains(&bits(head.pos[**i as usize])))).collect();
    if rim.is_empty() {
        return;
    }
    let middle = |of: &mut dyn Iterator<Item = Vec3>| {
        let (sum, n) = of.fold((Vec3::ZERO, 0.0), |(s, n), p| (s + p, n + 1.0));
        sum / n
    };
    let centre = middle(&mut rim.iter().map(|e| head.pos[e.0 as usize]));
    let down = (centre - middle(&mut head.pos.iter().copied())).normalize_or(Vec3::NEG_Y);
    let painted = head.paint.len() == head.pos.len();
    let mut under: BTreeMap<u32, u32> = BTreeMap::new();
    let mut lower = |head: &mut MeshData, i: u32| {
        *under.entry(i).or_insert_with(|| {
            let (p, i) = (head.pos[i as usize], i as usize);
            let to = centre - p;
            let inward = (to - down * to.dot(down)).normalize_or_zero();
            let at = head.push(p + down * DOWN + inward * IN, head.nrm[i], head.uv[i]);
            if let Some(s) = head.skin.get(i).copied() {
                head.skin.push(s);
            }
            if painted {
                head.paint.push(head.paint[i]);
            }
            at
        })
    };
    for (a, b) in rim {
        let (la, lb) = (lower(head, a), lower(head, b));
        head.idx.extend([b, a, la, b, la, lb]);
    }
}

fn strongest(w: &Weights) -> usize {
    w.iter().max_by(|a, b| a.1.total_cmp(&b.1)).map_or(0, |w| w.0)
}

fn normals(pos: &[Vec3], obj: &Obj) -> Vec<Vec3> {
    let mut n = vec![Vec3::ZERO; pos.len()];
    for (_, f) in &obj.faces {
        for i in 1..f.len() - 1 {
            let t = [f[0].0, f[i].0, f[i + 1].0];
            let c = (pos[t[1]] - pos[t[0]]).cross(pos[t[2]] - pos[t[0]]);
            t.iter().for_each(|&v| n[v] += c);
        }
    }
    n.into_iter().map(|n| n.normalize_or(Vec3::Y)).collect()
}

fn weld<'a>(
    faces: impl Iterator<Item = &'a Vec<(usize, usize)>>,
    vertex: impl Fn(usize) -> (Vec3, Vec3, cooker::scene::Skin),
    uv: &[Vec2],
) -> MeshData {
    let mut m = MeshData::default();
    let mut seen = BTreeMap::new();
    for f in faces {
        let ids: Vec<u32> = f
            .iter()
            .map(|&(v, t)| {
                *seen.entry((v, t)).or_insert_with(|| {
                    let (p, n, s) = vertex(v);
                    m.skin.push(s);
                    m.push(p, n, uv[t])
                })
            })
            .collect();
        for i in 1..ids.len() - 1 {
            m.idx.extend([ids[0], ids[i], ids[i + 1]]);
        }
    }
    m
}

/// A polygon mesh for Catmull-Clark subdivision with a uv per corner.
#[derive(Default)]
struct Smooth {
    pos: Vec<Vec3>,
    weights: Vec<BTreeMap<usize, f32>>,
    faces: Vec<Vec<(usize, Vec2)>>,
}

impl Smooth {
    fn mix(&self, of: &[(usize, f32)]) -> (Vec3, BTreeMap<usize, f32>) {
        let mut w: BTreeMap<usize, f32> = BTreeMap::new();
        for &(v, a) in of {
            self.weights[v].iter().for_each(|(b, x)| *w.entry(*b).or_default() += x * a);
        }
        (of.iter().map(|&(v, a)| self.pos[v] * a).sum(), w)
    }

    fn subdivide(&self) -> Self {
        let mut out = Self::default();
        let mut push = |(p, w): (Vec3, BTreeMap<usize, f32>)| {
            out.pos.push(p);
            out.weights.push(w);
            out.pos.len() - 1
        };
        let count = self.pos.len();
        for v in 0..count {
            push(self.mix(&[(v, 1.0)]));
        }
        let centre = |f: &[(usize, Vec2)]| f.iter().map(|c| (c.0, 1.0 / f.len() as f32)).collect::<Vec<_>>();
        let faces: Vec<usize> = self.faces.iter().map(|f| push(self.mix(&centre(f)))).collect();
        let mut edges: BTreeMap<(usize, usize), Vec<usize>> = BTreeMap::new();
        for (i, f) in self.faces.iter().enumerate() {
            for k in 0..f.len() {
                let (a, b) = (f[k].0, f[(k + 1) % f.len()].0);
                edges.entry((a.min(b), a.max(b))).or_default().push(i);
            }
        }
        let mut mid: BTreeMap<(usize, usize), usize> = BTreeMap::new();
        for (&(a, b), of) in &edges {
            let mut e = vec![(a, 0.5), (b, 0.5)];
            if let [f, g] = of[..] {
                e = vec![(a, 0.25), (b, 0.25)];
                for h in [f, g] {
                    e.extend(centre(&self.faces[h]).iter().map(|c| (c.0, c.1 * 0.25)));
                }
            }
            mid.insert((a, b), push(self.mix(&e)));
        }
        // Old vertices: (faces + 2 edges + (n - 3) own) / n, on the rim from the rim only
        let mut sums = vec![(Vec3::ZERO, Vec3::ZERO, 0.0f32); count];
        let mut rim: BTreeMap<usize, Vec<Vec3>> = BTreeMap::new();
        for (&(a, b), of) in &edges {
            let m = (self.pos[a] + self.pos[b]) * 0.5;
            for v in [a, b] {
                sums[v].1 += m;
                sums[v].2 += 1.0;
                if of.len() == 1 {
                    rim.entry(v).or_default().push(m);
                }
            }
        }
        for (f, c) in self.faces.iter().zip(&faces) {
            f.iter().for_each(|v| sums[v.0].0 += out.pos[*c]);
        }
        for v in 0..count {
            let (f, e, n) = sums[v];
            out.pos[v] = match rim.get(&v) {
                Some(m) => self.pos[v] * 0.5 + m.iter().sum::<Vec3>() / m.len() as f32 * 0.5,
                None if n > 0.0 => (f / n + e / n * 2.0 + self.pos[v] * (n - 3.0)) / n,
                None => self.pos[v],
            };
        }
        for (f, c) in self.faces.iter().zip(&faces) {
            let n = f.len();
            let mean = f.iter().map(|c| c.1).sum::<Vec2>() / n as f32;
            let half = |k: usize| {
                let ((a, s), (b, t)) = (f[k % n], f[(k + 1) % n]);
                (mid[&(a.min(b), a.max(b))], (s + t) * 0.5)
            };
            for k in 0..n {
                out.faces.push(vec![f[k], half(k), (*c, mean), half(k + n - 1)]);
            }
        }
        out
    }

    fn mesh(&self) -> MeshData {
        let mut n = vec![Vec3::ZERO; self.pos.len()];
        for f in &self.faces {
            for i in 1..f.len() - 1 {
                let t = [f[0].0, f[i].0, f[i + 1].0];
                let c = (self.pos[t[1]] - self.pos[t[0]]).cross(self.pos[t[2]] - self.pos[t[0]]);
                t.iter().for_each(|&v| n[v] += c);
            }
        }
        let mut m = MeshData::default();
        let mut seen = BTreeMap::new();
        for f in &self.faces {
            let ids: Vec<u32> = f
                .iter()
                .map(|&(v, uv)| {
                    *seen.entry((v, uv.to_array().map(f32::to_bits))).or_insert_with(|| {
                        m.skin.push(skin_from(&self.weights[v].iter().map(|(b, w)| (*b, *w)).collect::<Vec<_>>()));
                        m.push(self.pos[v], n[v].normalize_or(Vec3::Y), uv)
                    })
                })
                .collect();
            for i in 1..ids.len() - 1 {
                m.idx.extend([ids[0], ids[i], ids[i + 1]]);
            }
        }
        m
    }
}

type Anchor = ([usize; 3], [f32; 3], Vec3);

struct Fit {
    anchors: Vec<Anchor>,
    /// Two vertices, axis and their distance in the original, per axis.
    scale: [(usize, usize, usize, f32); 3],
    hidden: BTreeSet<usize>,
}

/// Smooth step from 0 at `lo` to 1 at `hi`, which may be the lower one.
fn fade(lo: f32, hi: f32, v: f32) -> f32 {
    let f = ((v - lo) / (hi - lo)).clamp(0.0, 1.0);
    f * f * (3.0 - 2.0 * f)
}

impl Fit {
    fn load(path: &Path) -> Result<Self> {
        let text = read(path)?;
        let bad = || Error::new(format!("{}: malformed", path.display()));
        let count = base().obj.pos.len();
        let vertex = |w: &str| w.parse::<usize>().ok().filter(|&v| v < count);
        let mut fit = Self { anchors: Vec::new(), scale: [(0, 0, 0, 1.0); 3], hidden: BTreeSet::new() };
        let mut mode = "";
        for line in text.lines() {
            let words: Vec<&str> = line.split_ascii_whitespace().collect();
            let Some(&first) = words.first() else { continue };
            if !first.starts_with(|c: char| c.is_ascii_digit()) {
                mode = match first {
                    "verts" => "verts",
                    "delete_verts" => "delete",
                    // Some name it only after the start of the list
                    "material" => mode,
                    _ => "",
                };
                if let Some(axis) = ["x_scale", "y_scale", "z_scale"].iter().position(|s| *s == first)
                    && let [_, a, b, size] = words[..]
                {
                    let size = size.parse::<f32>().ok().filter(|s| *s > 0.0).ok_or_else(bad)?;
                    fit.scale[axis] = (vertex(a).ok_or_else(bad)?, vertex(b).ok_or_else(bad)?, axis, size);
                }
                continue;
            }
            if mode == "verts" {
                let v = |i: usize| words.get(i).and_then(|w| vertex(w)).ok_or_else(bad);
                let f = |i: usize| words.get(i).and_then(|w| w.parse::<f32>().ok()).ok_or_else(bad);
                fit.anchors.push(if words.len() == 1 {
                    ([v(0)?; 3], [1.0, 0.0, 0.0], Vec3::ZERO)
                } else {
                    let offset = if words.len() >= 9 { vec3(f(6)?, f(7)?, f(8)?) } else { Vec3::ZERO };
                    ([v(0)?, v(1)?, v(2)?], [f(3)?, f(4)?, f(5)?], offset)
                });
            } else if mode == "delete" {
                let mut i = 0;
                while i < words.len() {
                    let a = vertex(words[i]).ok_or_else(bad)?;
                    if words.get(i + 1) == Some(&"-") {
                        let b = words.get(i + 2).and_then(|w| vertex(w)).ok_or_else(bad)?;
                        fit.hidden.extend(a..=b);
                        i += 3;
                    } else {
                        fit.hidden.insert(a);
                        i += 1;
                    }
                }
            }
        }
        Ok(fit)
    }
}
