//! Checks over the real models. They need the downloads, see assets/fetch.sh.

use std::sync::OnceLock;

use crate::mats::Mat;
use crate::models::{self, Set, arms, chars};
use crate::{defs, pack};

/// In this order, the game relies on it: hips first, the fingers between hand and grip.
const TRUNK: &[&str] =
    &["hips", "spine", "spine_b", "chest", "neck", "head", "jaw", "eye_l", "eye_r", "lid_l", "lid_r", "brow_l", "brow_r"];
const ARM: &[&str] = &[
    "shoulder", "upper_arm", "lower_arm", "twist", "hand", "thumb1", "thumb2", "thumb3", "index1", "index2", "index3",
    "middle1", "middle2", "middle3", "ring1", "ring2", "ring3", "little1", "little2", "little3", "grip",
];
const LEG: &[&str] = &["upper_leg", "lower_leg", "foot", "toe"];
const CLIPS: &[&str] = &["idle", "walk", "run", "attack", "hit", "die"];

fn set() -> &'static Set {
    static SET: OnceLock<Set> = OnceLock::new();
    SET.get_or_init(|| {
        crate::init().expect("run assets/fetch.sh first");
        let defs = defs::load().expect("models.def is valid");
        models::build_all(&defs.iter().map(|d| d.name.as_str()).collect::<Vec<_>>())
    })
}

#[test]
fn every_model_is_built() {
    assert!(set().missing.is_empty(), "no builder for {:?}", set().missing);
    for m in &set().models {
        assert!(!m.parts.is_empty(), "{} is empty", m.name);
    }
}

#[test]
fn meshes_are_sane() {
    for m in &set().models {
        assert!(m.triangles() < 60_000, "{}: {} triangles", m.name, m.triangles());
        for p in &m.parts {
            let mesh = &p.mesh;
            assert!(mesh.pos.iter().all(|v| v.is_finite()), "{}: position", m.name);
            assert!(mesh.uv.iter().all(|v| v.is_finite()), "{}: uv", m.name);
            assert!(mesh.nrm.iter().all(|v| v.is_finite()), "{}: normal", m.name);
            assert_eq!(mesh.pos.len(), mesh.nrm.len(), "{}", m.name);
            assert_eq!(mesh.pos.len(), mesh.uv.len(), "{}", m.name);
            assert!(mesh.idx.iter().all(|&i| (i as usize) < mesh.pos.len()), "{}: index", m.name);
        }
    }
}

#[test]
fn shapes_match_their_collision_boxes() {
    let defs = defs::load().unwrap();
    for w in defs::check_bounds(&defs, &set().models) {
        println!("warning: {w}");
    }
    // A warning is a matter of taste, a model that misses its box is a bug.
    for (def, model) in defs.iter().zip(&set().models).filter(|(d, _)| !d.boxes.is_empty()) {
        let (lo, hi) = model.bounds();
        for &(c, h) in &def.boxes {
            assert!((lo - 0.3).cmple(c + h).all() && (hi + 0.3).cmpge(c - h).all(), "{} misses its box", def.name);
        }
        let top = def.boxes.iter().map(|(c, h)| c.y + h.y).fold(0.0, f32::max);
        assert!(hi.y > top * 0.6 - 0.1 && hi.y < top * 1.4 + 0.5, "{}: height {} for {top}", def.name, hi.y);
    }
}

#[test]
fn skin_weights_are_valid() {
    for m in &set().models {
        let bones = m.skeleton.map(|s| set().skeletons[s].bones.len());
        for p in &m.parts {
            assert!(p.bone.is_none_or(|b| (b as usize) < bones.unwrap_or(0)), "{}: rigid part", m.name);
            assert!(p.mesh.skin.is_empty() || p.mesh.skin.len() == p.mesh.pos.len(), "{}: skin length", m.name);
            for s in &p.mesh.skin {
                assert_eq!(s.weights.iter().map(|&w| u32::from(w)).sum::<u32>(), 255, "{}", m.name);
                for (b, w) in s.bones.iter().zip(s.weights) {
                    assert!(w == 0 || usize::from(*b) < bones.expect("skinned models have a skeleton"), "{}", m.name);
                }
            }
        }
    }
}

#[test]
fn skeletons_and_clips_are_complete() {
    for s in &set().skeletons {
        for (i, b) in s.bones.iter().enumerate() {
            assert!(b.parent.is_none_or(|p| p < i), "{}: {} comes before its parent", s.name, b.name);
        }
        for c in &s.clips {
            assert!(c.frames.len() > 1, "{} {}", s.name, c.name);
            for f in &c.frames {
                assert_eq!(f.len(), s.bones.len(), "{} {}", s.name, c.name);
                assert!(f.iter().all(|k| k.pos.is_finite() && k.rot.is_normalized()), "{} {}", s.name, c.name);
            }
        }
    }
    for m in &set().models {
        let Some(s) = m.skeleton.map(|s| &set().skeletons[s]) else {
            assert!(!["char_", "wear_", "drone_", "arms_"].iter().any(|p| m.name.starts_with(p)), "{} has no skeleton", m.name);
            continue;
        };
        let has = |name: &str| s.clips.iter().any(|c| c.name == name);
        if m.name.starts_with("char_") {
            assert!(CLIPS.iter().all(|c| has(c)), "{} lacks a clip", m.name);
        }
        let player = m.name.starts_with("char_man_") || m.name.starts_with("char_woman_");
        if player {
            // human.c colours these by their place
            let first: Vec<&str> = m.parts.iter().take(3).map(|p| Mat::get(p.mat).name.trim_end_matches("_w")).collect();
            assert_eq!(first, ["0_shirt", "1_iris", "2_face_hair"], "{}", m.name);
        }
        if m.name.starts_with("hair_") {
            assert_eq!(m.parts.len(), 1, "{}", m.name);
        }
        if m.name == "char_survivor" || player {
            assert!(["jump", "swing", "aim", "shoot", "crouch"].iter().all(|c| has(c)));
        }
        if m.name.starts_with("wear_") {
            // The coat's skirt has bones of its own after the body's.
            let body = &set().skeletons[chars::BIPED].bones;
            assert!(s.bones.len() >= body.len() && s.bones.iter().zip(body).all(|(a, b)| a.name == b.name), "{}", m.name);
            let wearer = if m.name.ends_with("_w") { chars::WOMAN } else { chars::BIPED };
            assert!(m.name.starts_with("wear_coat") || m.skeleton == Some(wearer), "{}", m.name);
        }
    }
}

#[test]
fn bipeds_share_one_layout() {
    let names = |i: usize| set().skeletons[i].bones.iter().map(|b| b.name.clone()).collect::<Vec<_>>();
    let first = names(chars::BIPED);
    let mut want: Vec<String> = TRUNK.iter().map(|b| b.to_string()).collect();
    for list in [ARM, LEG] {
        want.extend(["_l", "_r"].iter().flat_map(|s| list.iter().map(move |b| format!("{b}{s}"))));
    }
    assert_eq!(want.len(), 63);
    assert_eq!(first, want);
    // The first person arms have finger joints of their own.
    for i in (0..chars::COUNT).filter(|i| *i != chars::ARMS) {
        assert_eq!(first, names(i));
    }
}

#[test]
fn blob_matches_the_format() {
    let pick = ["char_survivor", "wear_helmet_scrap", "wpn_pistol", "drone_scout"];
    let chosen = Set {
        models: set().models.iter().filter(|m| pick.contains(&m.name.as_str())).cloned().collect(),
        skeletons: set().skeletons.clone(),
        missing: Vec::new(),
    };
    let bytes = pack::game(&chosen).unwrap();
    // The blob is the last thing in the pak and starts with its magic.
    let start = bytes.windows(8).rposition(|w| w == b"SURV\x01\0\0\0").expect("blob");
    let blob = &bytes[start..];
    let word = |at: usize| u32::from_le_bytes(blob[at..at + 4].try_into().unwrap());
    let count = |i: usize| word(8 + i * 4) as usize;
    let offset = |i: usize| word(48 + i * 4) as usize;
    // Record sizes as documented in assets/FORMAT.md
    let sizes = [96usize, 16, 56, 40, 116, 32, 8, 16, 44, 40];
    for (i, size) in sizes.iter().enumerate() {
        assert_eq!(offset(i) % 16, 0);
        let end = offset(i) + count(i) * size;
        let next = if i + 1 < sizes.len() { offset(i + 1) } else { blob.len() };
        assert!(end <= next && next < end + 16, "table {i} has other records than documented");
    }
    assert_eq!(count(0), chosen.models.len());
    assert_eq!(count(2), chosen.skeletons.len());
    // Skin records follow the vertices of the parts that have them.
    let mut expected = 0;
    for p in 0..count(1) {
        let at = offset(1) + p * 16;
        if word(at + 4) != u32::MAX {
            assert_eq!(word(at + 4), expected);
            expected += word(at + 8);
        }
    }
    assert_eq!(expected as usize, count(6));
    for s in blob[offset(6)..offset(6) + count(6) * 8].as_chunks::<8>().0 {
        assert_eq!(s[4..].iter().map(|&w| u32::from(w)).sum::<u32>(), 255);
    }
}

#[test]
fn bad_definitions_are_refused() {
    assert_eq!(defs::parse("model a {\n lies\n box 0 1 0 1 1 1 # x\n}\nmodel b {}").unwrap().len(), 2);
    for bad in ["box 0 0 0 1 1 1", "lies", "model a {}\nmodel a {}", "model a { }\nbox 1 2 3", "model a {}\nbox 1 2 3 4 5 x", "mesh a"] {
        assert!(defs::parse(bad).is_err(), "{bad}");
    }
}

/// The game moves the second hand, the clips close it: both need to know where.
#[test]
fn second_hands_agree_with_the_game() {
    let held = include_str!("../../../client/linux-x86_64/app/held.c");
    for (name, main, other) in arms::ITEMS {
        let (_, line) = held.split_once(&format!("{{ \"{name}\", ")).unwrap_or_else(|| panic!("held.c does not know {name}"));
        let line = line.split('\n').next().and_then(|l| l.split("{ \"").next()).unwrap_or(line);
        let vector = |text: &str| -> Vec<f32> { text.split(',').filter_map(|v| v.trim().trim_end_matches('f').parse().ok()).collect() };
        // The places come before the first named field
        let plain = line.split(", .").next().unwrap_or(line);
        let mut found = plain.split('{').skip(1).map(|v| vector(v.split('}').next().unwrap_or(v)));
        let Some(other) = other else {
            assert!(main.0 == "grip_bow" || found.next().is_none(), "{name} has a second hand in held.c");
            continue;
        };
        assert_eq!(found.next(), Some(other.1.to_vec()), "{name}: where");
        assert_eq!(found.next().unwrap_or(vec![0.0; 3]), other.2.to_vec(), "{name}: how turned");
    }
}
