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

fn ready() {
    static READY: std::sync::Once = std::sync::Once::new();
    READY.call_once(|| crate::init().expect("run assets/fetch.sh first"));
}

fn set() -> &'static Set {
    static SET: OnceLock<Set> = OnceLock::new();
    SET.get_or_init(|| {
        ready();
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
            // human.c colours these and leaves them out by their place
            let first: Vec<&str> = m.parts.iter().take(8).map(|p| Mat::get(p.mat).name.trim_end_matches("_w")).collect();
            assert_eq!(first[..7], ["0_shirt", "1_iris", "2_face_hair", "eyes_white", "human_teeth", "human_tongue", "mouth"], "{}", m.name);
            // The boots of a made body are its own
            assert!(["shoes_1", "shoes_made"].contains(&first[7]), "{}: {first:?}", m.name);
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
fn styles_change_something() {
    for def in crate::defs::load().unwrap() {
        let name = def.name.strip_suffix("_w").unwrap_or(&def.name);
        let Some((base, _)) = name.split_once('-') else { continue };
        let style = crate::models::wear::style(&name.replacen("fold_", "wear_", 1));
        assert!(!style.is_empty(), "{name} looks like {base}");
        // Folded, too, its looks are of the old shape (`the_armour_is_what_it_says`)
        if base == "fold_leg_armor" && crate::made::has("wear_leg_armor") {
            continue;
        }
        let model = if base.starts_with("wpn_") || ["wear_coat", "wear_vest", "wear_trousers", "wear_boots", "wear_plate_armor", "wear_leg_armor", "wear_hood", "wear_hazmat", "wear_boots_sealed"].contains(&base) {
            // Looks of a weapon are made from its old shape, also when the weapon itself is from the made set.
            // So is a look of the coat, or it is the made coat dyed (`the_coat_and_its_looks_are_what_they_say`),
            // and a look of the vest, or it is a made vest of its own (`the_vests_are_what_they_say`)
            let mut b = crate::mb::B::new(base);
            assert!(models::wear::hand_built(&mut b, &chars::CAST.survivor, base), "{base} has no old shape");
            b.finish(base)
        } else if models::arms::own(name).is_some() {
            // In the cloth of its own figure
            assert_ne!(models::arms::coat_cloth(name), models::arms::coat_cloth(base), "{name} looks like {base}");
            continue;
        } else if matches!(base, "arms_sleeve_coat" | "fold_coat") && crate::made::has("wear_coat") {
            // These follow the made coat: a dyed look is built as it is, the fur one is the old shape
            if models::arms::coat_cloth(name).is_some() {
                continue;
            }
            models::raw(name)
        } else if matches!(base, "fold_boots" | "fold_boots_sealed") {
            // The pair worn in that look, made or hand-built, has other materials than the plain one
            let of = |name: &str| models::raw(name).parts.iter().map(|p| Mat::get(p.mat).name.clone()).collect::<Vec<_>>();
            assert_ne!(of(name), of(base), "{name} looks like {base}");
            continue;
        } else {
            models::raw(base)
        };
        let used: Vec<String> = model.parts.iter().map(|p| Mat::get(p.mat).name.clone()).collect();
        if name.starts_with("fold_") {
            // Not everything worn is seen on the pile
            assert!(style.iter().any(|s| used.iter().any(|u| u == s.0)), "{name} looks like {base}");
            continue;
        }
        for (from, _) in style {
            assert!(used.iter().any(|u| u == from), "{name}: {base} has no {from}, only {used:?}");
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

/// What the game may ask a person for by name; the first eleven are the ones it plays today.
const MOVES: &[&str] = &[
    "idle", "walk", "run", "attack", "hit", "die", "jump", "swing", "aim", "shoot", "crouch",
    "idle_2", "idle_3", "walk_back", "walk_left", "walk_right", "run_back", "sprint", "turn_left", "turn_right",
    "crouch_idle", "crouch_walk", "crouch_back", "jump_start", "fall", "land", "land_hard", "swim", "tread", "roll",
    "swing_1h_1", "swing_1h_2", "swing_1h_3", "swing_2h_1", "swing_2h_2", "stab", "punch_1", "punch_2", "punch_3", "block", "throw",
    "reload_mag", "reload_rounds", "reload_breech", "hit_head", "hit_front", "hit_back", "hit_left", "hit_right", "knockback", "die_2", "die_3",
    "pickup", "pickup_table", "eat", "drink", "interact", "open", "work", "kneel_in", "work_kneel", "kneel_out", "chop", "plant", "water", "push", "carry", "drive",
    "sit_in", "sit", "sit_talk", "sit_out", "sit_ground", "sit_ground_in", "sit_ground_out", "lie_in", "sleep", "sleep_ground", "lie_out",
    "bed_in", "bed_out", "bed_in_l", "bed_out_l", "roll_in", "roll_out", "roll_in_l", "roll_out_l", "bed_up", "bed_up_l", "roll_up", "roll_up_l",
    "wave_l", "point_l", "salute_l", "drink_l", "eat_l", "pickup_l", "clap_one", "clap_one_l",
    "wave", "point", "cheer", "clap", "shrug", "salute", "dance", "yes", "no", "talk", "fold_arms",
];

fn people() -> [&'static crate::rig::Skeleton; 4] {
    let all = &set().skeletons;
    [&all[chars::BIPED], &all[1], &all[2], &all[chars::WOMAN]]
}

fn joints(s: &crate::rig::Skeleton, frame: &[crate::rig::Key], names: &[&str]) -> Vec<glam::Vec3> {
    let world = s.world(frame);
    names.iter().map(|n| world[s.find(n)].translation.into()).collect()
}

#[test]
fn people_have_their_moves() {
    let [person, heavy, mutant, woman] = people();
    let lacks = |s: &crate::rig::Skeleton, names: &[&str]| names.iter().filter(|n| !s.clips.iter().any(|c| c.name == **n)).map(|n| n.to_string()).collect::<Vec<_>>();
    assert_eq!(lacks(person, MOVES), Vec::<String>::new());
    assert_eq!(lacks(woman, MOVES), Vec::<String>::new());
    assert_eq!(lacks(heavy, &["walk_back", "walk_left", "walk_right", "run_back", "hit_back", "hit_left", "hit_right", "die_2", "die_3"]), Vec::<String>::new());
    assert_eq!(lacks(mutant, &["scratch", "fight", "hit_back", "hit_left", "hit_right", "die_2", "die_3"]), Vec::<String>::new());
    for s in people() {
        assert_eq!(s.bones[0].name, "hips", "{}", s.name);
        for c in &s.clips {
            assert!(c.name.len() <= 23, "{} is too long a name for the pak", c.name);
            assert_eq!(s.clips.iter().filter(|o| o.name == c.name).count(), 1, "{} {} twice", s.name, c.name);
        }
    }
    // The game counts on this order.
    let first: Vec<&str> = person.clips.iter().take(11).map(|c| &*c.name).collect();
    assert_eq!(first, &MOVES[..11]);
}

#[test]
fn loops_close() {
    // How far a pose is from another: the widest turn of a bone in degrees, a metre of the hips counting as 100.
    let apart = |a: &[crate::rig::Key], b: &[crate::rig::Key]| {
        let turn = a.iter().zip(b).map(|(a, b)| a.rot.angle_between(b.rot).to_degrees()).fold(0.0, f32::max);
        turn.max(a[0].pos.distance(b[0].pos) * 100.0)
    };
    for s in people() {
        for c in s.clips.iter().filter(|c| c.looped) {
            let n = c.frames.len();
            let steps: Vec<f32> = (0..n - 1).map(|i| apart(&c.frames[i], &c.frames[i + 1])).collect();
            let widest = steps.iter().copied().fold(0.0, f32::max);
            // The step from the end back to the start is a step like the others.
            let wrap = apart(&c.frames[n - 1], &c.frames[0]);
            assert!(wrap <= widest * 1.6 + 1.0, "{} {}: {wrap:.1} from the end to the start, {widest:.1} at most within", s.name, c.name);
        }
    }
}

#[test]
fn feet_hold_the_ground() {
    let feet = ["foot_l", "foot_r", "toe_l", "toe_r"];
    for s in people() {
        let rest = joints(s, &s.bind(), &feet);
        for c in s.clips.iter().filter(|c| c.looped && (c.name.starts_with("walk") || c.name.starts_with("run") || c.name == "sprint" || c.name == "crouch_walk" || c.name == "crouch_back")) {
            // No joint of a foot is lower than where it is when the foot stands flat.
            for f in &c.frames {
                for (at, rest) in joints(s, f, &feet).iter().zip(&rest) {
                    assert!(at.y > rest.y - 0.01, "{} {}: a foot {:.3} m under the ground", s.name, c.name, rest.y - at.y);
                }
            }
            // Planted feet go back as fast as the body goes ahead.
            let speed = crate::retarget::ground_speed(s, c);
            assert!(speed.length() > 0.5, "{} {} goes nowhere", s.name, c.name);
            for (frame, toes) in crate::retarget::planted(s, c) {
                let slide = ((toes - speed) * glam::vec3(1.0, 0.0, 1.0)).length();
                // Who shambles after the player is looked at for long: their walk holds best of all.
                // The crouched steps are locked to the ground (lock_feet).
                let most = if s.name == "mutant" && c.name == "walk" { 0.15 } else if c.name.starts_with("crouch") { 0.05 } else { 0.15 * speed.length() + 0.25 };
                assert!(slide < most, "{} {} frame {frame}: a planted foot slides at {slide:.2} m/s", s.name, c.name);
            }
        }
    }
}

#[test]
fn left_handed_clips_mirror_the_right_handed() {
    let [person, _, _, woman] = people();
    for s in [person, woman] {
        for name in ["wave", "point", "salute", "drink", "eat", "pickup"] {
            let clip = |n: &str| s.clips.iter().find(|c| c.name == n).unwrap_or_else(|| panic!("{} has no {n}", s.name));
            let (right, left) = (clip(name), clip(&format!("{name}_l")));
            assert_eq!(right.frames.len(), left.frames.len());
            for (i, (r, l)) in right.frames.iter().zip(&left.frames).enumerate() {
                let (a, b) = (joints(s, r, &["hand_r", "hand_l", "head", "index3_r"]), joints(s, l, &["hand_l", "hand_r", "head", "index3_l"]));
                for (a, b) in a.iter().zip(&b) {
                    assert!(a.distance(*b * glam::vec3(-1.0, 1.0, 1.0)) < 0.002, "{} {name} frame {i}: {a} against {b}", s.name);
                }
            }
        }
        // The game gives picking up 0.9 s (doing_seconds in sim.c).
        let pickup = s.clips.iter().find(|c| c.name == "pickup").expect("listed");
        assert!((pickup.duration() - 0.9).abs() < 0.04, "{} picks up in {:.2} s", s.name, pickup.duration());
    }
}

#[test]
fn steps_start_as_the_left_foot_lands() {
    for s in people() {
        for c in s.clips.iter().filter(|c| c.looped && crate::moves::speed(s, c) > 0.05 && !c.name.starts_with("turn_")) {
            assert_eq!(crate::retarget::lands(s, c), 0, "{} {}", s.name, c.name);
        }
    }
}

#[test]
fn side_steps_do_not_cross() {
    for s in people() {
        for c in s.clips.iter().filter(|c| c.name == "walk_left" || c.name == "walk_right") {
            for (i, f) in c.frames.iter().enumerate() {
                let at = joints(s, f, &["foot_l", "foot_r"]);
                assert!(at[1].x - at[0].x > 0.12, "{} {} frame {i}: the feet are {:.2} m apart", s.name, c.name, at[1].x - at[0].x);
            }
        }
    }
}

#[test]
fn blows_say_when_they_land() {
    let [person, ..] = people();
    for c in person.clips.iter().filter(|c| c.name.starts_with("swing") || c.name.starts_with("punch") || c.name == "stab") {
        let at = crate::moves::mark(person, c);
        assert!(at > 0.1 && at < c.duration() * 0.6, "{} lands at {at:.2} s of {:.2}", c.name, c.duration());
    }
}

#[test]
fn steps_match_the_speeds_of_the_game() {
    let [person, heavy, mutant, woman] = people();
    // creatures.def and player.c: a person jogs at 4, sprints at 6.5 and sneaks at 2 m/s
    for (s, walk, run) in [(person, 1.6, 4.0), (woman, 1.6, 4.0), (heavy, 1.3, 3.9), (mutant, 1.5, 5.8)] {
        let more: &[(&str, f32)] = if s.name == "biped" || s.name == "biped_woman" { &[("sprint", 6.5), ("crouch_walk", 2.0), ("crouch_back", 2.0)] } else { &[] };
        for (name, want) in [("walk", walk), ("run", run)].into_iter().chain(more.iter().copied()) {
            let c = s.clips.iter().find(|c| c.name == name).unwrap();
            let made = crate::moves::speed(s, c);
            assert!((made / want - 1.0f32).abs() < 0.1, "{} {name} is made for {made:.2} m/s, the game moves it at {want}", s.name);
        }
    }
}

/// Four-legged animals of the made set, where they are there.
#[test]
fn made_animals_are_what_they_say() {
    use crate::beast::{KINDS, Paws, Size, back, get, paw_speed};
    use crate::rig::{FPS, Key};
    use glam::{Quat, Vec3};
    // Not a set of its own: rayon can hang if two build the same sculpted animal at once
    let all = set();
    let creatures = std::fs::read_to_string(crate::tex::root().join("common/data/creatures.def")).expect("it is part of the source");
    let said = |of: &str, what: &str| -> f32 {
        let own = creatures.split(&format!("creature {of} {{")).nth(1).and_then(|t| t.split('}').next()).expect("the creature is there");
        own.lines().find_map(|l| l.trim().strip_prefix(what)?.strip_prefix(' ')?.parse().ok()).expect("a number")
    };
    for kind in &KINDS {
        assert_eq!((kind.walk, kind.run), (said(kind.skeleton, "speed"), said(kind.skeleton, "run_speed")), "{}: creatures.def has other speeds", kind.id);
        let Some(a) = get(kind.id) else { continue };
        let m = all.models.iter().find(|m| m.name == kind.id).expect("listed");
        let s = &all.skeletons[m.skeleton.expect("animals have bones")];
        assert_eq!((m.parts.len(), &*s.name), (1, kind.skeleton), "{}: more than its own mesh, or on other bones", m.name);
        assert!(m.triangles() <= kind.triangles, "{}: {} triangles", m.name, m.triangles());
        let clip = |n: &str| s.clips.iter().find(|c| c.name == n).unwrap_or_else(|| panic!("{} has no {n}", m.name));
        assert!(s.bones[0].name == "root" && s.bones.len() <= 128, "{}: bones", m.name);
        let [hips, spine, chest, neck, head] = ["hips", "spine", "chest", "neck", "head"].map(|b| s.find(b));
        assert!(hips < spine && spine < chest && chest < neck && neck < head, "{}: order of its bones", m.name);

        let mesh = &m.parts[0].mesh;
        let bind = s.bind();
        let rest = s.world(&bind);
        let z = |b: usize| rest[b].translation.z;
        assert!(z(head) < z(neck) && z(neck) < z(chest) && z(chest) < z(hips) && z(head) < -0.2, "{}: its nose is not towards -z", m.name);
        let (lo, hi) = mesh.bounds();
        let (is, wants) = match kind.size {
            Size::Top(h) => (hi.y, h),
            Size::Back(h) => (back(mesh, Vec3::Z * kind.middle), h),
        };
        assert!((is / wants - 1.0).abs() < 0.1 && lo.y.abs() < 0.03, "{}: {is:.2} m high instead of {wants}", m.name);
        // A turn of the neck to the left turns the head there and does not tilt it
        let mut pose = bind.clone();
        pose[neck].rot *= Quat::from_rotation_y(0.5);
        let turned = s.world(&pose)[head];
        assert!(turned.translation.x - rest[head].translation.x < -0.02 && (turned.translation.y - rest[head].translation.y).abs() < 0.005, "{}: its neck turns about another axis", m.name);
        assert!(turned.transform_vector3(Vec3::Y).distance(Vec3::Y) < 0.01, "{}: its head tilts", m.name);

        let lowest = |pose: &[Key], of: &dyn Fn(usize) -> bool| {
            let mut posed = mesh.clone();
            s.deform(&mut posed, None, pose);
            posed.pos.iter().zip(&mesh.skin).filter(|(_, k)| of(usize::from(k.bones[0]))).map(|(p, _)| p.y).fold(f32::INFINITY, f32::min)
        };
        for name in ["idle", "walk", "threat", "hit"] {
            for (f, pose) in clip(name).frames.iter().enumerate() {
                let y = lowest(pose, &|_| true);
                assert!(y.abs() < 0.03, "{} {name} frame {f}: {y:.3} m off the ground", m.name);
            }
        }
        let run = clip("run").frames.iter().map(|p| lowest(p, &|_| true)).fold(f32::INFINITY, f32::min);
        assert!(run.abs() < 0.03, "{}: runs {run:.3} m off the ground", m.name);
        let dead = clip("die").frames.last().expect("frames");
        for part in [&[hips, spine, chest][..], &[neck, head]] {
            let y = lowest(dead, &|b| part.contains(&b));
            assert!(y.abs() < 0.03, "{}: lies {y:.3} m off the ground with {}", m.name, s.bones[part[0]].name);
        }
        assert!(lowest(dead, &|_| true) > -0.03, "{}: sinks into the ground", m.name);

        // As the game shows them: between the frames, too
        let paws = Paws::new(s, mesh);
        for (name, speed) in [("walk", kind.walk), ("run", kind.run)] {
            const FINE: usize = 8;
            let c = clip(name);
            let n = c.frames.len();
            let steps: Vec<_> = (0..n * FINE)
                .map(|i| {
                    let (p, q, f) = (&c.frames[i / FINE], &c.frames[(i / FINE + 1) % n], (i % FINE) as f32 / FINE as f32);
                    let pose: Vec<Key> = p.iter().zip(q).map(|(p, q)| Key { pos: p.pos.lerp(q.pos, f), rot: p.rot.slerp(q.rot, f) }).collect();
                    paws.at(s, &pose)
                })
                .collect();
            let made = paw_speed(&steps, 1.0 / (FPS * FINE as f32));
            println!("{} {name}: {:.2} s, planted paws go back at {made:.2} m/s, the game moves it at {speed}", m.name, c.duration());
            assert!((made / speed - 1.0).abs() < 0.15, "{} {name}: planted paws go back at {made:.2} m/s, the game moves it at {speed}", m.name);
            assert!(c.duration() > 0.19, "{} {name}: {:.2} s is too quick", m.name, c.duration());
        }
        assert!(!a.notes.is_empty() && s.clips.len() == 7 && clip("attack").duration() < 1.3, "{}: clips", m.name);
    }
}

/// Bodies of the made set (assets/MADE.md), where it is there: bound to all of their skeleton's rest pose.
#[test]
fn made_bodies_are_bound() {
    let all = set();
    for c in [false, true].into_iter().filter_map(chars::made_player) {
        // The game's tint can only darken, and must not be bent by a colour of the picture
        let (lo, hi) = (c.shirt_colour.min_element(), c.shirt_colour.max_element());
        assert!(lo > 0.45 && hi - lo < 0.12, "a made shirt is no light grey for the game's tint: {}", c.shirt_colour);
    }
    for m in &all.models {
        // A player's made body is several parts under the names the game knows, its trousers a model of their own
        let made: Vec<_> = m.parts.iter().filter(|p| Mat::get(p.mat).base.as_deref().is_some_and(|b| b.starts_with("made:char_"))).collect();
        // Animals are bound by localpipe, see above
        if made.is_empty() || crate::beast::get(&m.name).is_some() {
            continue;
        }
        let player = m.name.starts_with("char_man_") || m.name.starts_with("char_woman_");
        let s = &set().skeletons[m.skeleton.expect("a made body has a skeleton")];
        assert!(m.triangles() <= if player { 24_000 } else { 18_000 }, "{}: {} triangles", m.name, m.triangles());
        if player {
            let body = made.iter().map(|p| p.mesh.idx.len() / 3).sum::<usize>() + set().models.iter().find(|j| j.name == if m.name.contains("woman") { "wear_jeans_w" } else { "wear_jeans" }).map_or(0, |j| j.triangles());
            assert!(body <= 12_000, "{}: {body} triangles without head and hands", m.name);
        }
        for p in &made {
            assert_eq!(p.mesh.skin.len(), p.mesh.pos.len(), "{}: skin", m.name);
            // No arm or leg hangs on a bone of the other side: `_l` is at -x
            for (v, skin) in p.mesh.pos.iter().zip(&p.mesh.skin) {
                for (b, w) in skin.bones.iter().zip(skin.weights) {
                    let name = &s.bones[usize::from(*b)].name;
                    let other = (name.ends_with("_l") && v.x > 0.05) || (name.ends_with("_r") && v.x < -0.05);
                    assert!(w == 0 || !other, "{}: {name} moves a vertex at {v}", m.name);
                }
            }
        }
        // Where our own hands or head are on it, the made body ends at the seam
        let world = s.world(&s.bind());
        let joint = |n: &str| glam::Vec3::from(world[s.find(n)].translation);
        let past = |from: glam::Vec3, to: glam::Vec3| {
            let dir = (to - from).normalize();
            let all = made.iter().flat_map(|p| p.mesh.idx.iter().map(|&i| p.mesh.pos[i as usize] - to));
            all.filter(|q| (*q - dir * q.dot(dir)).length() < 0.12).map(|q| q.dot(dir)).fold(f32::MIN, f32::max)
        };
        if player || m.parts.iter().any(|p| Mat::get(p.mat).name.starts_with("own_mitts")) {
            for side in ["_l", "_r"] {
                let far = past(joint(&format!("lower_arm{side}")), joint(&format!("hand{side}")));
                assert!(far < 0.03, "{}: the made arm{side} goes on {far:.3} m past the wrist", m.name);
            }
        }
        if player || m.parts.iter().any(|p| Mat::get(p.mat).name.starts_with("own_skin_")) {
            let far = past(joint("neck"), joint("head"));
            assert!(far < 0.0, "{}: the made neck goes on {far:.3} m past our head joint", m.name);
        }
        if !m.name.starts_with("char_") {
            continue;
        }
        // It stands on the ground where the skeleton stands, at rest and in every step
        let ground = |pose: &[crate::rig::Key]| {
            let low = made.iter().map(|p| {
                let mut mesh = p.mesh.clone();
                s.deform(&mut mesh, None, pose);
                mesh.bounds().0.y
            });
            low.fold(f32::INFINITY, f32::min)
        };
        assert!(ground(&s.bind()).abs() < 0.015, "{}: rests {:.3} m off the ground", m.name, ground(&s.bind()));
        let walk = s.clips.iter().find(|c| c.name == "walk").expect("every body walks");
        for f in walk.frames.iter().step_by(4) {
            assert!(ground(f).abs() < 0.04, "{}: walks {:.3} m off the ground", m.name, ground(f));
        }
    }
}

#[test]
fn heads_end_at_the_neck_seam() {
    crate::init().expect("run assets/fetch.sh first");
    let bits = |p: glam::Vec3| p.to_array().map(f32::to_bits);
    for h in [&chars::CAST.survivor, chars::CAST.woman()] {
        let seam = h.neck_seam();
        assert_eq!(seam.len(), 48);
        let centre = seam.iter().sum::<glam::Vec3>() / 48.0;
        for i in 0..48 {
            assert!(seam[i].distance(seam[(i + 1) % 48]) < 0.03, "the seam is no loop at {i}");
        }
        let whole = h.skin(&Default::default());
        let (head, body) = crate::human::split_head(&whole);
        assert_eq!(head.idx.len() + body.idx.len(), whole.idx.len());
        assert_eq!(head.idx.len(), h.head().0.idx.len());
        let inside = |m: &crate::mb::MeshData| m.uv.iter().all(|uv| uv.min_element() >= 0.0 && uv.max_element() <= 1.0);
        assert!(inside(&head) && inside(&body), "uvs leave their texture");
        // Both sides have every point of the seam, and nothing lies on the wrong side of it
        for p in &seam {
            assert!(head.pos.contains(p) && body.pos.contains(p));
        }
        let off = |p: &&glam::Vec3| p.distance(centre) < 0.2 && seam.iter().all(|s| s.distance(**p) > 0.004);
        assert!(head.pos.iter().filter(off).all(|p| h.above_neck(*p)), "head below the seam");
        assert!(body.pos.iter().filter(off).all(|p| !h.above_neck(*p)), "body above the seam");
    }
    // Thinned out as one mesh, head and body still meet: the points both have are a closed loop of open edges
    // of the body. Below it the head goes on under the body's skin
    for name in ["char_man_0_0", "char_woman_3_2"] {
        let m = set().models.iter().find(|m| m.name == name).expect("a player");
        let part = |prefix: &str| &m.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(prefix)).expect("skin").mesh;
        let (head, body) = (part("skin_head_"), part(if name.contains("woman") { "skin_woman_" } else { "skin_man_" }));
        if chars::made_player(name.contains("woman")).is_some() {
            // On a made body the head meets no skin of ours: all around, it goes on into the made collar, and ends there
            let h = if name.contains("woman") { chars::CAST.woman() } else { &chars::CAST.survivor };
            let seam = crate::body::Seam::neck(h);
            let (x, z) = seam.dir.any_orthonormal_pair();
            let mut deep = [0.0f32; 16];
            for p in head.pos.iter().filter(|p| seam.beyond(**p) < 0.0) {
                let turn = (*p - seam.at).dot(x).atan2((*p - seam.at).dot(z)) / std::f32::consts::TAU + 0.5;
                let k = ((turn * 16.0) as usize).min(15);
                deep[k] = deep[k].min(seam.beyond(*p));
            }
            let (least, most) = deep.iter().fold((f32::MIN, f32::MAX), |(a, b), d| (a.max(*d), b.min(*d)));
            assert!(least < -0.5 * crate::body::LAP, "{name}: the head ends {:.3} m inside the made collar", -least);
            assert!(most > -crate::body::LAP - 0.03, "{name}: the head goes on {:.3} m below the made collar's rim", -most);
            continue;
        }
        let ours: std::collections::BTreeSet<[u32; 3]> = head.pos.iter().map(|p| bits(*p)).collect();
        let mut edges: std::collections::BTreeMap<[[u32; 3]; 2], u32> = Default::default();
        for t in body.idx.as_chunks::<3>().0 {
            for k in 0..3 {
                let (a, b) = (bits(body.pos[t[k] as usize]), bits(body.pos[t[(k + 1) % 3] as usize]));
                *edges.entry([a.min(b), a.max(b)]).or_default() += 1;
            }
        }
        let mut rim: std::collections::BTreeMap<[u32; 3], u32> = Default::default();
        for (e, _) in edges.iter().filter(|(e, n)| **n == 1 && e.iter().all(|p| ours.contains(p))) {
            e.iter().for_each(|p| *rim.entry(*p).or_default() += 1);
        }
        assert!(rim.len() >= 16, "{name}: head and body share no rim at the neck");
        assert!(rim.values().all(|n| *n == 2), "{name}: head and body part at the neck");
        let shared: std::collections::BTreeSet<[u32; 3]> = body.pos.iter().map(|p| bits(*p)).filter(|p| ours.contains(p)).collect();
        assert_eq!(shared.len(), rim.len(), "{name}: head and body share more than the rim");
        let under = |p: &[u32; 3]| {
            let p = glam::Vec3::from(p.map(f32::from_bits));
            head.pos.iter().any(|q| q.y < p.y - 0.006 && q.distance(p) < 0.016)
        };
        assert!(rim.keys().all(under), "{name}: nothing under the rim");
    }
}

/// On a made body (assets/MADE.md) what is worn over its clothes lies on them, on him and on her, and what comes
/// in place of its boots finds our own shins there.
#[test]
fn worn_pieces_lie_on_made_clothes() {
    // What is worn over the shirt as a whole. Gloves go into the sleeves, boots stand where the made ones stood,
    // trousers end on the made boots' shafts, straps and pads dip in at their ends: those are judged by pictures.
    // The rims of cloth are turned in, a coat's skirt has a lining: these may lie under what they are worn on
    let over = |name: &str| ["wear_vest", "wear_coat", "wear_plate_armor", "wear_hood"].iter().any(|n| name.starts_with(n));
    let sunk = set().models.iter().filter(|m| over(&m.name)).filter_map(|m| Some((m.name.as_str(), models::wear::sunk(m, 0.004)?)));
    let low: Vec<String> = sunk.filter(|s| s.1 >= 0.1).map(|(name, share)| format!("{name} {:.0} %", share * 100.0)).collect();
    assert!(low.is_empty(), "cloth under the made clothes it is worn on: {low:?}");
    for name in ["char_man_0_0", "char_woman_3_2"] {
        if chars::made_player(name.contains("woman")).is_none() {
            continue;
        }
        let m = set().models.iter().find(|m| m.name == name).expect("a player");
        let skin = &m.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(if name.contains("woman") { "skin_woman_" } else { "skin_man_" })).expect("skin").mesh;
        for y in [0.15, 0.25, 0.35] {
            for x in [-1.0, 1.0] {
                assert!(skin.pos.iter().any(|p| (p.y - y).abs() < 0.03 && p.x * x > 0.0), "{name}: no shin at {y} m");
            }
        }
        // And the shins stay inside the made trouser legs, between their few points too: seen from the middle of
        // the leg, cloth comes after every place on them
        use glam::Vec3;
        let legs = &chars::made_player(name.contains("woman")).expect("asked above").trousers;
        let high = |p: &Vec3| p.y > 0.3 && p.y < 0.36;
        for x in [-1.0, 1.0] {
            let (sum, n) = skin.pos.iter().filter(|p| high(p) && p.x * x > 0.0).fold((Vec3::ZERO, 0.0), |(s, n), p| (s + *p, n + 1.0));
            let middle = sum / n;
            let places = skin.idx.as_chunks::<3>().0.iter().map(|t| t.iter().map(|&i| skin.pos[i as usize]).sum::<Vec3>() / 3.0).filter(|p| high(p) && p.x * x > 0.0);
            let bare = places.filter(|p| crate::body::hit(legs, *p, (*p - middle).with_y(0.0).normalize_or(Vec3::X)).is_none()).count();
            assert_eq!(bare, 0, "{name}: shin outside the made trouser leg");
        }
    }
}

/// The made surfaces of the town exchange materials, never shapes: what players walk in stays where it was.
#[test]
fn town_keeps_its_shapes() {
    set();
    for name in crate::models::town::TOWN {
        let (new, old) = (crate::models::raw(name), crate::models::town::bare(name));
        // Tall concrete faces are cut where the picture turns back, wide level ones are parts of their own
        assert!((old.triangles()..=old.triangles() * 51 / 50).contains(&new.triangles()), "{name}: {} triangles instead of {}", new.triangles(), old.triangles());
        assert!(new.parts.len() <= old.parts.len() + 3, "{name} costs more draws");
        // The line in the picture of the concrete lies at 0.07 of its height
        for p in new.parts.iter().filter(|p| Mat::get(p.mat).base.as_deref() == Some("surf:town_concrete:diff")) {
            assert!(p.mesh.uv.iter().all(|uv| (0.08..1.065).contains(&uv.y)), "{name}: {} shows the line", Mat::get(p.mat).name);
        }
        let ((a, b), (c, d)) = (new.bounds(), old.bounds());
        assert!(a.distance(c) < 1e-4 && b.distance(d) < 1e-4, "{name}: {a} .. {b} instead of {c} .. {d}");
    }
}

/// Colours a table of human.c gives, linear.
fn tints(table: &str) -> Vec<glam::Vec3> {
    let line = include_str!("../../../client/linux-x86_64/app/human.c").lines().find(|l| l.contains(table)).unwrap_or_else(|| panic!("human.c has no {table}"));
    let values = line.split("0x").skip(1).map(|v| u32::from_str_radix(&v[..6], 16).expect("0xBBGGRR"));
    values.map(|v| glam::Vec3::from([v, v >> 8, v >> 16].map(|c| (c & 255) as f32 / 255.0))).collect()
}

/// Mean colour of what a model shows on the bones that `on` names and where `side` likes the normal: linear, by area.
fn shown(model: &str, mat: &str, on: &[&str], side: &dyn Fn(glam::Vec3, glam::Vec3) -> bool) -> glam::Vec3 {
    let m = set().models.iter().find(|m| m.name == model).unwrap_or_else(|| panic!("no {model}"));
    let bones = &set().skeletons[m.skeleton.expect("it has bones")].bones;
    let (mut sum, mut area) = (glam::Vec3::ZERO, 0.0);
    for p in m.parts.iter().filter(|p| Mat::get(p.mat).name.starts_with(mat)) {
        let look = Mat::get(p.mat);
        let picture = crate::tex::load(look.base.as_deref().expect("it has a picture")).expect("the picture is there");
        let texel = |uv: glam::Vec2| {
            let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
            let i = (at(uv.y, picture.height) * picture.width as usize + at(uv.x, picture.width)) * 4;
            glam::Vec3::from([0, 1, 2].map(|k| crate::tex::srgb_to_linear(f32::from(picture.pixels[i + k]) / 255.0)))
        };
        for t in p.mesh.idx.as_chunks::<3>().0 {
            let v = t.map(|i| i as usize);
            let there = |i: usize| {
                let s = &p.mesh.skin[i];
                let most = (0..4).max_by_key(|&k| s.weights[k]).expect("four");
                on.iter().any(|n| bones[usize::from(s.bones[most])].name.starts_with(n))
            };
            if !v.iter().all(|&i| there(i) && side(p.mesh.pos[i], p.mesh.nrm[i])) {
                continue;
            }
            let [a, b, c] = v.map(|i| p.mesh.pos[i]);
            let size = (b - a).cross(c - a).length();
            let [a, b, c] = v.map(|i| p.mesh.uv[i]);
            let middle = (a + b + c) / 3.0;
            sum += [middle, middle.lerp(a, 0.6), middle.lerp(b, 0.6), middle.lerp(c, 0.6)].map(texel).iter().sum::<glam::Vec3>() / 4.0 * size;
            area += size;
        }
        sum *= glam::Vec3::from(look.tint);
    }
    assert!(area > 0.0, "{model} has no {mat} on {on:?}");
    sum / area
}

/// What a player sees of himself is who the others see: the same skin and the same shirt after the game's tints.
#[test]
fn own_arms_are_the_bodys() {
    let hand = ["hand", "thumb", "index", "middle", "ring", "little"];
    let near = |a: glam::Vec3, b: glam::Vec3| (a / b).to_array().iter().all(|r| (0.93..1.07).contains(r));
    set();
    // The backs, which one has in view: palms differ less from tone to tone
    let palms = [false, true].map(|right| chars::CAST.survivor.hand(right).palm);
    let back = |p: glam::Vec3, n: glam::Vec3| n.dot(palms[usize::from(p.x > 0.0)]) < -0.3;
    let palm = |p: glam::Vec3, n: glam::Vec3| n.dot(palms[usize::from(p.x > 0.0)]) > 0.3;
    let own = |side: &dyn Fn(glam::Vec3, glam::Vec3) -> bool| shown("arms_first_person", "bake_arms_first_person", &hand, side);
    let (own, inside) = (own(&back), own(&palm));
    let skins = tints("u32 skin_tints[");
    let mut wrong = Vec::new();
    for (i, tint) in skins.iter().enumerate() {
        let (who, tone) = (["man", "woman"][i / 3], i % 3);
        let body = |side: &dyn Fn(glam::Vec3, glam::Vec3) -> bool| shown(&format!("char_{who}_0_{tone}"), &format!("skin_{who}_{tone}"), &hand, side);
        let (body, other) = (body(&back), body(&palm));
        println!("{who} {tone}: body {body:.3}, own {:.3}, right tint {:.3}; palms {other:.3}, own {:.3}", own * *tint, body / own, inside * *tint);
        if !near(own * *tint, body) {
            wrong.push(format!("{who} {tone}: {:.3} instead of {body:.3}", own * *tint));
        }
    }
    // By this the game knows whether hers are sleeves or skin, `bare_arms` in hands.c
    let far = |name: &str| set().models.iter().find(|m| m.name == name).expect("arms").bounds().1.x;
    assert_eq!(far("arms_bare") > far("arms_sleeve_shirt") - 0.02, chars::made_player(true).is_some(), "her sleeves end {} m off, his {}", far("arms_bare"), far("arms_sleeve_shirt"));
    let forearm = ["lower_arm", "twist"];
    for woman in [false, true] {
        if chars::made_player(woman).is_some() {
            let (name, own) = if woman { ("char_woman_0_0", "arms_bare") } else { ("char_man_0_0", "arms_sleeve_shirt") };
            let (body, sleeve) = (shown(name, "0_shirt", &forearm, &|_, _| true), shown(own, &format!("bake_{own}"), &forearm, &|_, _| true));
            println!("{name}: shirt {body:.3}, own sleeve {sleeve:.3}");
            if !near(sleeve, body) {
                wrong.push(format!("{name}'s sleeve: {sleeve:.3} instead of {body:.3}"));
            }
        }
    }
    // The made coat on him, and what lies folded: the same cloth in each of its looks. There is one sleeve for him
    // and her, and her coat is lighter
    // A coat with a figure of its own has another cloth than the short-sleeved one, whose picture sleeve and folded
    // coat are made of (`COAT` in arms.rs)
    let itself = |look: &str| crate::made::has(&if look.is_empty() { "wear_coat_long".into() } else { format!("wear_coat{look}") });
    for look in ["", "-rain", "-parka"].iter().filter(|look| crate::made::has("wear_coat") && !itself(look)) {
        let own = format!("arms_sleeve_coat{look}");
        let (body, sleeve) = (shown(&format!("wear_coat{look}"), "scan_wear_coat", &forearm, &|_, _| true), shown(&own, &format!("bake_{own}"), &forearm, &|_, _| true));
        let cloth = Mat::get(Mat::by_name(models::arms::coat_cloth(&own).expect("one of its looks")));
        let picture = crate::tex::load(cloth.base.as_deref().expect("it has a picture")).expect("the picture is there");
        let texels = picture.pixels.as_chunks::<4>().0;
        let folded = texels.iter().map(|p| glam::Vec3::from([p[0], p[1], p[2]].map(|v| crate::tex::srgb_to_linear(f32::from(v) / 255.0)))).sum::<glam::Vec3>() / texels.len() as f32 * glam::Vec3::from(cloth.tint);
        println!("coat{look}: body {body:.3}, own sleeve {sleeve:.3}, folded {folded:.3}");
        if crate::made::has("wear_coat_w") {
            println!("coat{look}: on her {:.3}", shown(&format!("wear_coat{look}_w"), "scan_wear_coat", &forearm, &|_, _| true));
        }
        for (what, c) in [("own sleeve", sleeve), ("folded", folded)] {
            if !near(c, body) {
                wrong.push(format!("coat{look}, {what}: {c:.3} instead of {body:.3}"));
            }
        }
    }
    // Garments with a figure of their own, the same way, and as wide as on him near the wrist
    for o in models::arms::OWN.iter().filter(|o| crate::made::has(o.file)) {
        let (worn, own) = (format!("wear_{}", o.of), format!("arms_sleeve_{}", o.of));
        let (body, sleeve) = (shown(&worn, &format!("scan_{worn}"), &forearm, &|_, _| true), shown(&own, &format!("bake_{own}"), &forearm, &|_, _| true));
        let cloth = Mat::get(Mat::by_name(models::arms::coat_cloth(&own).expect("its file is there")));
        let picture = crate::tex::load(cloth.base.as_deref().expect("it has a picture")).expect("the picture is there");
        let texels = picture.pixels.as_chunks::<4>().0;
        let folded = texels.iter().map(|p| glam::Vec3::from([p[0], p[1], p[2]].map(|v| crate::tex::srgb_to_linear(f32::from(v) / 255.0)))).sum::<glam::Vec3>() / texels.len() as f32 * glam::Vec3::from(cloth.tint);
        println!("{worn}: body {body:.3}, own sleeve {sleeve:.3}, folded {folded:.3}, right tint {:.3} {:.3}", body / sleeve, body / folded);
        if crate::made::has(&format!("{}_w", o.file)) {
            println!("{worn}: on her {:.3}", shown(&format!("{worn}_w"), &format!("scan_{}", o.file), &forearm, &|_, _| true));
        }
        for (what, c) in [("own sleeve", sleeve), ("folded", folded)] {
            if !near(c, body) {
                wrong.push(format!("{worn}, {what}: {c:.3} instead of {body:.3}"));
            }
        }
        let (body, sleeve) = (off_the_skin(&worn), off_the_skin(&own));
        println!("{worn}: mm off the skin at 0 to 14 cm above the wrist: body {body:.1?}, own sleeve {sleeve:.1?}");
    }
    assert!(wrong.is_empty(), "{wrong:#?}");
}

/// How many millimetres what he wears on his forearms stands off the skin: every 2 cm from the wrist on, the middle
/// one of 24 directions around both arms. Less than nothing where there is none.
fn off_the_skin(model: &str) -> [f32; 8] {
    const WAYS: usize = 12;
    let m = set().models.iter().find(|m| m.name == model).expect("a model");
    let far = |meshes: &[&crate::mb::MeshData]| {
        let mut far = [[0.0f32; WAYS * 2]; 8];
        for mesh in meshes {
            for t in mesh.idx.as_chunks::<3>().0 {
                let [a, b, c] = t.map(|i| mesh.pos[i as usize]);
                for (u, v) in (0..=6).flat_map(|i| (0..=6 - i).map(move |j| (i as f32 / 6.0, j as f32 / 6.0))) {
                    let p = a + (b - a) * u + (c - a) * v;
                    let map = models::arms::forearm(p.x > 0.0);
                    let r = (p - map.0).reject_from(map.1).length();
                    let (s, angle) = models::arms::sleeve_uv(p);
                    if (-0.01..0.15).contains(&s) && r < 0.12 {
                        let way = (angle / std::f32::consts::TAU * WAYS as f32).rem_euclid(WAYS as f32) as usize % WAYS + if p.x > 0.0 { WAYS } else { 0 };
                        let at = &mut far[((s + 0.01) / 0.02) as usize][way];
                        *at = at.max(r);
                    }
                }
            }
        }
        far
    };
    let skin = chars::CAST.survivor.arm_skin(0, &|_| true);
    let (cloth, skin) = (far(&m.parts.iter().map(|p| &p.mesh).collect::<Vec<_>>()), far(&[&skin]));
    std::array::from_fn(|k| {
        let mut off: Vec<f32> = cloth[k].iter().zip(&skin[k]).map(|(c, s)| (c - s) * 1000.0).collect();
        off.sort_by(f32::total_cmp);
        off[WAYS]
    })
}

/// Each eye of a player has a small light on it that the game's tint of the iris does not reach: of the
/// white's part, unshaded, in front of the iris and within it.
#[test]
fn eyes_have_a_catchlight() {
    let player = |m: &&crate::mb::Model| m.name.starts_with("char_man_") || m.name.starts_with("char_woman_");
    for m in set().models.iter().filter(player) {
        let part = |name: &str| m.parts.iter().find(|p| Mat::get(p.mat).name == name).unwrap_or_else(|| panic!("{}: no {name}", m.name)).mesh.clone();
        let (white, iris) = (part("eyes_white"), part("1_iris"));
        let light: Vec<glam::Vec3> = (0..white.pos.len()).filter(|&i| white.paint.get(i).is_some_and(|p| p.x == 0.0)).map(|i| white.pos[i]).collect();
        assert_eq!(light.len(), 14, "{}: two lights of six triangles", m.name);
        for p in &light {
            let near = iris.pos.iter().filter(|q| q.truncate().distance(p.truncate()) < 0.003);
            let front = near.map(|q| q.z).fold(f32::INFINITY, f32::min);
            assert!(p.z < front && front - p.z < 0.006, "{}: a light at {p}, the iris there at {front}", m.name);
        }
        println!("{}: {} triangles", m.name, m.triangles());
    }
}

/// The dark of a player's mouth, teeth and tongue stay behind the skin of the face, whatever the jaw does. Only of
/// the finest level and from the front.
#[test]
fn mouths_stay_behind_the_face() {
    // Every face once: a skin tone changes no shape
    let player = |m: &&crate::mb::Model| (m.name.starts_with("char_man_") || m.name.starts_with("char_woman_")) && m.name.ends_with("_0");
    let mut faces = 0;
    for m in set().models.iter().filter(player) {
        faces += 1;
        let s = &set().skeletons[m.skeleton.expect("a skeleton")];
        let eyes = ["lid_l", "lid_r"].map(|b| glam::Vec3::from(s.world(&s.bind())[s.find(b)].translation));
        let middle = (eyes[0] + eyes[1]) * 0.5;
        // The game opens the jaw by up to 12.8 degrees in a blow
        for jaw in [0.0f32, 6.4, 12.8] {
            let mut pose = s.bind();
            pose[s.find("jaw")].rot *= glam::Quat::from_rotation_x(-jaw.to_radians());
            let posed = |name: &str| {
                let part = m.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(name)).unwrap_or_else(|| panic!("{}: no {name}", m.name));
                let mut mesh = part.mesh.clone();
                s.deform(&mut mesh, part.bone, &pose);
                // Only what can be hit
                let near = |t: &&[u32; 3]| t.iter().any(|&i| (mesh.pos[i as usize] - middle - glam::vec3(0.0, -0.08, 0.0)).length() < 0.085);
                mesh.idx = mesh.idx.as_chunks::<3>().0.iter().filter(near).flatten().copied().collect();
                mesh
            };
            let skin = posed("skin_head_");
            for name in ["mouth", "human_teeth", "human_tongue"] {
                let inside = posed(name);
                let (mut out, mut least) = (0, f32::MAX);
                for (i, j) in (-12..=12).flat_map(|i| (0..35).map(move |j| (i, j))) {
                    let from = middle + glam::vec3(i as f32 * 0.0025, -0.05 - j as f32 * 0.0025, -0.12);
                    let first = |mesh: &crate::mb::MeshData| crate::body::hit(mesh, from, glam::Vec3::Z);
                    // Through the open mouth a ray meets skin only far behind
                    if let (Some(face), Some(dark)) = (first(&skin), first(&inside)) && face.z < dark.z + 0.02 {
                        out += usize::from(dark.z < face.z);
                        least = least.min(dark.z - face.z);
                    }
                }
                println!("{}: jaw {jaw}, {name}: {out} rays, nearest {:.2} mm", m.name, least * 1000.0);
                assert!(out == 0, "{}: jaw {jaw}, {name} in front of the skin at {out} places, by up to {} m", m.name, -least);
            }
        }
    }
    assert!(faces > 0, "no player's face looked at");
}

/// Lids that the game has shut hide the eye: seen from the front no eyeball shows between or through them at
/// the blink's angle, and the small light on the eye is behind the lid on all of its way down.
#[test]
fn shut_lids_hide_the_eyes() {
    let player = |m: &&crate::mb::Model| m.name.starts_with("char_man_") || m.name.starts_with("char_woman_");
    // The set first: it prepares what the cast is made from
    set();
    for (sex, people) in [("man", &chars::CAST.men), ("woman", &chars::CAST.women)] {
        for (i, h) in people.iter().enumerate() {
            println!("{sex} {i}: the upper lids rest {} degrees lower", chars::lid_rest(h));
        }
    }
    for m in set().models.iter().filter(player) {
        let s = &set().skeletons[m.skeleton.expect("a skeleton")];
        let part = |name: &str| m.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(name)).unwrap_or_else(|| panic!("{}: no {name}", m.name));
        let posed = |name: &str, degrees: f32| {
            let mut pose = s.bind();
            for lid in ["lid_l", "lid_r"] {
                pose[s.find(lid)].rot *= glam::Quat::from_rotation_x(-degrees.to_radians());
            }
            let (mut mesh, bone) = (part(name).mesh.clone(), part(name).bone);
            s.deform(&mut mesh, bone, &pose);
            mesh
        };
        let first = |mesh: &crate::mb::MeshData, from: glam::Vec3| crate::body::hit(mesh, from, glam::Vec3::Z).map(|p| p.z);
        let (white, iris) = (posed("eyes_white", 0.0), posed("1_iris", 0.0));
        let lights: Vec<glam::Vec3> = (0..white.pos.len()).filter(|&i| white.paint.get(i).is_some_and(|p| p.x == 0.0)).map(|i| white.pos[i]).collect();
        let shut = chars::BLINK[usize::from(m.name.starts_with("char_woman_"))];
        for degrees in [8.0, 14.0, 20.0, 28.0, shut] {
            let skin = posed("skin_head_", degrees);
            for p in &lights {
                let lid = first(&skin, p.with_z(p.z - 0.05));
                assert!(lid.is_none_or(|z| z < p.z || z > p.z + 0.003), "{}: lids at {degrees}, a light at {p}, the lid at {lid:?}", m.name);
            }
        }
        let skin = posed("skin_head_", shut);
        let (mut seen, mut corners) = (0, 0);
        for lid in ["lid_l", "lid_r"] {
            let c = glam::Vec3::from(s.world(&s.bind())[s.find(lid)].translation);
            for (i, j) in (-26..=26).flat_map(|i| (-12..=12).map(move |j| (i, j))) {
                let from = c + glam::vec3(i as f32 * 0.0005, j as f32 * 0.0005, -0.06);
                let ball = [&white, &iris].into_iter().filter_map(|eye| first(eye, from)).fold(f32::INFINITY, f32::min);
                let shows = usize::from(ball.is_finite() && first(&skin, from).is_none_or(|z| ball < z - 0.0001));
                // The corners, where the lids end, only count for the record
                if i32::abs(i) <= 14 { seen += shows } else { corners += shows }
            }
        }
        // For the record only: the game turns the lids of all faces by the same angle, and wide eyes need more
        // than that and than the lids were lowered for (`LID_REST` in chars.rs)
        println!("{}: {seen} of 1450 rays see an eye between or through shut lids, {corners} of 1200 in the corners", m.name);
    }
}

/// The coat (assets/MADE.md), for him and for her. Where its file is there it is made: one-sided cloth in one
/// draw, on the skirt's bones, no heavier than the hand-built coat; `-rain` and `-parka` are then that coat in
/// dyed cloth. Each look with a file of its own, and the plain one with `wear_coat_long`, is cut out of that one, of
/// at most 5,600 triangles. Without files all four are the hand-built coat with its baked picture, and so is `-fur`
/// without its own.
#[test]
fn the_coat_and_its_looks_are_what_they_say() {
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    let pictures = |name: &str| -> Vec<String> { model(name).parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect() };
    for (coat, sex, who, jeans) in [("wear_coat", "", "char_man_3_0", "wear_jeans"), ("wear_coat_w", "_w", "char_woman_0_0", "wear_jeans_w")] {
        let made = crate::made::has(coat);
        let plain = pictures(&format!("wear_coat{sex}"));
        for look in ["", "-fur", "-rain", "-parka"] {
            let m = model(&format!("wear_coat{look}{sex}"));
            let own = pictures(&m.name);
            let itself = if look.is_empty() { format!("wear_coat_long{sex}") } else { m.name.clone() };
            let (file, itself) = if crate::made::has(&itself) || look == "-fur" { (itself.as_str(), crate::made::has(&itself)) } else { (coat, false) };
            println!("{}: {} triangles, {} points (made: {}, of {file})", m.name, m.triangles(), m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>(), crate::made::has(file));
            assert!(!itself || m.triangles() <= 5600, "{}: {} triangles", m.name, m.triangles());
            if !crate::made::has(file) {
                // Hand-built: baked into a picture of its own, with its hems and its dirt
                assert!(own.iter().any(|key| key.starts_with(&format!("worn:wear_coat{look}:"))), "{}: {own:?}", m.name);
                assert!(own.iter().all(|key| !key.starts_with("made:")), "{}: {own:?}", m.name);
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{}: one draw", m.name);
            let (mat, mesh) = (Mat::get(m.parts[0].mat), &m.parts[0].mesh);
            assert!(own[0].starts_with(&format!("made:{file}:diff")), "{}: {own:?}", m.name);
            // Drawn from both sides it lies in its own shadow in patches
            assert!(!mat.double, "{}: cloth of two sides", m.name);
            assert!(m.triangles() <= 5900, "{}: {} triangles", m.name, m.triangles());
            assert_eq!(look.is_empty(), own == plain, "{}: {own:?}, the plain coat {plain:?}", m.name);
            // The parka's own figure is red as it is
            assert_eq!(look.is_empty() || (itself && look == "-parka"), mat.tint == [1.0; 3], "{}: {:?}", m.name, mat.tint);
            let s = &set().skeletons[m.skeleton.expect("a coat has bones")];
            let on_skirt = |v: &cooker::scene::Skin| v.bones.iter().zip(v.weights).filter(|b| s.bones[usize::from(*b.0)].name.starts_with("skirt_")).map(|b| u32::from(b.1)).sum::<u32>() > 127;
            let hangs = mesh.skin.iter().filter(|v| on_skirt(v)).count();
            // A coat of its own figure is shorter and has a built collar and cuffs, whose points do not hang there
            let share = if itself { 8 } else { 5 };
            assert!(hangs * share > mesh.pos.len(), "{}: {hangs} of {} points hang on the skirt's bones", m.name, mesh.pos.len());
        }
        let (body, legs, coat) = (model(who).triangles(), model(jeans).triangles(), model(&format!("wear_coat{sex}")).triangles());
        println!("{who}: {body} triangles, {jeans} {legs}, wear_coat{sex} {coat} (made: {made}), together {}", body + legs + coat);
    }
}

/// The vests (assets/MADE.md), for him and for her. Each look that the tool can make and whose figure is in the
/// made set is a garment of its own: one-sided cloth in one draw with the figure's picture, on the trunk's bones,
/// without sleeves, at most 4,000 triangles. Any other, and all of them without the files, is the hand-built vest
/// in that look's materials with its baked picture.
#[test]
fn the_vests_are_what_they_say() {
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    for (look, can) in [("", true), ("-fiber", true), ("-hide", true), ("-nano", false)] {
        for sex in ["", "_w"] {
            let file = format!("wear_vest{look}{sex}");
            let (m, made) = (model(&file), can && crate::made::has(&file));
            let own: Vec<String> = m.parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect();
            println!("{file}: {} triangles in {} draws (made: {made})", m.triangles(), m.parts.len());
            if !made {
                assert!(own.iter().any(|key| key.starts_with(&format!("worn:wear_vest{look}:"))), "{file}: {own:?}");
                assert!(own.iter().all(|key| !key.starts_with("made:")), "{file}: {own:?}");
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{file}: one draw");
            let (mat, mesh) = (Mat::get(m.parts[0].mat), &m.parts[0].mesh);
            assert!(own[0].starts_with(&format!("made:{file}:diff")), "{file}: {own:?}");
            // Drawn from both sides it lies in its own shadow in patches
            assert!(!mat.double, "{file}: cloth of two sides");
            assert!(m.triangles() <= 4000, "{file}: {} triangles", m.triangles());
            let s = &set().skeletons[m.skeleton.expect("a vest has bones")];
            let trunk = ["hips", "spine", "spine_b", "chest", "neck", "shoulder_l", "shoulder_r"];
            let on_trunk = |v: &cooker::scene::Skin| v.bones.iter().zip(v.weights).filter(|b| trunk.contains(&s.bones[usize::from(*b.0)].name.as_str())).map(|b| u32::from(b.1)).sum::<u32>() > 127;
            let held = mesh.skin.iter().filter(|v| on_trunk(v)).count();
            assert!(held * 4 > mesh.pos.len() * 3, "{file}: {held} of {} points are on the trunk's bones", mesh.pos.len());
            let shoulder = s.world(&s.bind())[s.find("upper_arm_r")].translation.x;
            let wide = mesh.pos.iter().map(|p| p.x.abs()).fold(0.0, f32::max);
            assert!(wide < shoulder + 0.1, "{file}: it has sleeves, {wide} m from the middle, the shoulder joint {shoulder}");
        }
    }
}

/// The trousers (assets/MADE.md), for him and for her. Each look whose figure is in the made set is cut out of
/// it: one-sided cloth in one draw with the figure's picture, at most 4,000 triangles, from above the hips down
/// onto the boots' shafts, thighs on the thighs' bones and shins on the shins'. Without its file a look is the
/// hand-built pair in that look's materials with its baked picture.
#[test]
fn the_trousers_are_what_they_say() {
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    for look in ["", "-fiber", "-hide"] {
        for sex in ["", "_w"] {
            let file = format!("wear_trousers{look}{sex}");
            let (m, made) = (model(&file), crate::made::has(&file));
            let own: Vec<String> = m.parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect();
            let points: usize = m.parts.iter().filter(|p| p.bone.is_none()).map(|p| p.mesh.pos.len()).sum();
            println!("{file}: {} triangles, {points} points on the skin, {} draws (made: {made})", m.triangles(), m.parts.len());
            if !made {
                assert!(own.iter().any(|key| key.starts_with(&format!("worn:wear_trousers{look}:"))), "{file}: {own:?}");
                assert!(own.iter().all(|key| !key.starts_with("made:")), "{file}: {own:?}");
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{file}: one draw");
            let (mat, mesh) = (Mat::get(m.parts[0].mat), &m.parts[0].mesh);
            assert!(own[0].starts_with(&format!("made:{file}:diff")), "{file}: {own:?}");
            assert!(!mat.double, "{file}: cloth of two sides");
            assert!(m.triangles() <= 4000, "{file}: {} triangles", m.triangles());
            let s = &set().skeletons[m.skeleton.expect("trousers have bones")];
            let at = |bone: &str| s.world(&s.bind())[s.find(bone)].translation.y;
            let (hips, knee, ankle) = (at("upper_leg_r"), at("lower_leg_r"), at("foot_r"));
            let (low, high) = mesh.pos.iter().fold((f32::INFINITY, 0.0), |(l, h): (f32, f32), p| (l.min(p.y), h.max(p.y)));
            assert!(low > ankle && low < ankle + 0.12 && high > hips + 0.05, "{file}: from {high} m down to {low}, hips at {hips}, ankles at {ankle}");
            // The legs bend where the body's do
            let on = |v: &cooker::scene::Skin, stem: &str| v.bones.iter().zip(v.weights).filter(|b| s.bones[usize::from(*b.0)].name.starts_with(stem)).map(|b| u32::from(b.1)).sum::<u32>() > 127;
            for (stem, from, to) in [("upper_leg_", knee + 0.1, hips - 0.1), ("lower_leg_", low + 0.05, knee - 0.1)] {
                let there: Vec<&cooker::scene::Skin> = mesh.pos.iter().zip(&mesh.skin).filter(|v| v.0.y > from && v.0.y < to).map(|v| v.1).collect();
                let held = there.iter().filter(|v| on(v, stem)).count();
                assert!(held * 10 > there.len() * 9, "{file}: {held} of {} points between {from} and {to} m are on {stem}", there.len());
            }
        }
    }
}

/// Hood and sandals that have a figure in the made set are cut out of that one, in one one-sided draw: the hood, in
/// fur too, with at most 3,000 triangles on head, neck, trunk and upper arms, the sandals with 2,000 on the feet.
/// In the sandals stand the bare feet of the player. Without the files both are hand-built.
#[test]
fn hood_and_sandals_are_what_they_say() {
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    for (piece, look, most, on) in [("wear_hood", "", 3000, &["head", "neck", "chest", "spine", "shoulder", "upper_arm"][..]), ("wear_hood", "-fur", 3000, &["head", "neck", "chest", "spine", "shoulder", "upper_arm"]), ("wear_sandals", "", 2000, &["foot", "toe", "lower_leg"])] {
        for sex in ["", "_w"] {
            let (m, made) = (model(&format!("{piece}{look}{sex}")), crate::made::has(&format!("{piece}{sex}")));
            println!("{}: {} triangles, {} vertices in {} draws (made: {made})", m.name, m.triangles(), m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>(), m.parts.len());
            let scan = m.parts.iter().any(|p| Mat::get(p.mat).name.starts_with("scan_"));
            assert_eq!(scan, made && look.is_empty(), "{}", m.name);
            if !made {
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{}: one draw", m.name);
            assert!(!Mat::get(m.parts[0].mat).double, "{}: cloth of two sides", m.name);
            assert!(m.triangles() <= most, "{}: {} triangles", m.name, m.triangles());
            let (s, mesh) = (&set().skeletons[m.skeleton.expect("it has bones")], &m.parts[0].mesh);
            for v in &mesh.skin {
                let right = v.bones.iter().zip(v.weights).filter(|b| on.iter().any(|n| s.bones[usize::from(*b.0)].name.starts_with(n))).map(|b| u32::from(b.1)).sum::<u32>();
                assert!(right > 200, "{}: it hangs on other bones, too", m.name);
            }
            // On the shirt alone nothing of it is seen between hood, folds and cape, from in front or from behind
            if let Some(clothes) = chars::made_player(!sex.is_empty()).filter(|_| piece == "wear_hood") {
                let (shirt, head) = (&clothes.shirt, s.world(&s.bind())[s.find("head")].translation);
                for (side, dir) in [("in front", glam::Vec3::NEG_Z), ("behind", glam::Vec3::Z)] {
                    // Below the hem it may be seen
                    let hem = |p: &glam::Vec3| mesh.pos.iter().filter(|q| (q.x - p.x).abs() < 0.03 && (**q - *p).dot(dir) > 0.0).map(|q| q.y).fold(f32::MAX, f32::min);
                    let near = |p: &glam::Vec3| p.x.abs() < 0.12 && (0.12..0.24).contains(&(head.y - p.y)) && p.y > hem(p) + 0.02;
                    let tris = shirt.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| shirt.pos[i as usize])).filter(|[a, b, c]| (*b - *a).cross(*c - *a).normalize_or_zero().dot(dir) > 0.1);
                    let places: Vec<glam::Vec3> = tris.flat_map(|[a, b, c]| [(a + b + c) / 3.0, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5]).filter(near).collect();
                    let bare = places.iter().filter(|p| !hidden(mesh, **p, dir)).count();
                    println!("{}: {bare} of {} places of the shirt bare {side}", m.name, places.len());
                    assert!(places.len() > 20 && bare * 33 < places.len(), "{}: {bare} of {} places of the shirt bare {side}", m.name, places.len());
                }
            }
            // The cape lies on every made coat he or she may wear under it: what of a coat's shoulders and collar is
            // over the cape instead shows as a patch in it. A few folds and the points of a torn collar may
            for coat in ["wear_coat-fur", "wear_coat-parka", "wear_coat"].iter().filter(|c| piece == "wear_hood" && crate::made::has(&format!("{c}{sex}"))) {
                let (under, head) = (&model(&format!("{coat}{sex}")).parts[0].mesh, s.world(&s.bind())[s.find("head")].translation.y);
                let (mut all, mut over) = (0, 0);
                for t in under.idx.as_chunks::<3>().0 {
                    let [a, b, c] = t.map(|i| under.pos[i as usize]);
                    let (p, n) = ((a + b + c) / 3.0, (b - a).cross(c - a).normalize_or_zero());
                    if p.y > head - 0.35 && n.y > 0.2 && hidden(mesh, p - n * 0.06, n) {
                        all += 1;
                        over += usize::from(!hidden(mesh, p, n));
                    }
                }
                println!("{}: {over} of {all} places of {coat}{sex} come through it", m.name);
                assert!(all > 50 && over * 20 < all, "{}: {over} of {all} places of {coat}{sex} come through it", m.name);
            }
            if piece == "wear_sandals" {
                let low = mesh.pos.iter().map(|p| p.y).fold(f32::MAX, f32::min);
                assert!(low.abs() < 0.01, "{}: the soles are {low} m above the ground", m.name);
                if chars::made_player(!sex.is_empty()).is_some() {
                    let body = model(if sex.is_empty() { "char_man_0_0" } else { "char_woman_0_0" });
                    let bare = body.parts.iter().filter(|p| Mat::get(p.mat).name.starts_with("skin_") && !Mat::get(p.mat).name.contains("head"));
                    let toes = bare.flat_map(|p| &p.mesh.pos).filter(|p| p.y < 0.04).count();
                    assert!(toes > 100, "{}: no foot stands in it", m.name);
                }
            }
        }
    }
}

/// A pair of boots that has a figure in the made set is cut out of that one: both boots in one one-sided draw, at
/// most 3,000 triangles, on the bones of foot and shin, with closed soles on the ground and shafts that reach above
/// the made body's own boots. Any other, and all of them without the files, is the hand-built pair.
#[test]
fn the_boots_are_what_they_say() {
    use glam::Vec3;
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    for look in ["", "-wool", "-combat"] {
        for sex in ["", "_w"] {
            let file = format!("wear_boots{look}{sex}");
            let (m, made) = (model(&file), crate::made::has(&file));
            let own: Vec<String> = m.parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect();
            println!("{file}: {} triangles, {} vertices in {} draws (made: {made})", m.triangles(), m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>(), m.parts.len());
            if !made {
                assert!(own.iter().any(|key| key.starts_with(&format!("worn:wear_boots{look}:"))), "{file}: {own:?}");
                assert!(own.iter().all(|key| !key.starts_with("made:")), "{file}: {own:?}");
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{file}: one draw");
            let (mat, mesh) = (Mat::get(m.parts[0].mat), &m.parts[0].mesh);
            assert!(own[0].starts_with(&format!("made:{file}:diff")), "{file}: {own:?}");
            assert!(!mat.double, "{file}: leather of two sides");
            assert!(m.triangles() <= 3000, "{file}: {} triangles", m.triangles());
            let s = &set().skeletons[m.skeleton.expect("boots have bones")];
            let legs = |v: &cooker::scene::Skin| v.bones.iter().zip(v.weights).filter(|b| ["lower_leg", "foot", "toe"].iter().any(|n| s.bones[usize::from(*b.0)].name.starts_with(n))).map(|b| u32::from(b.1)).sum::<u32>();
            assert!(mesh.skin.iter().all(|v| legs(v) > 200), "{file}: it hangs on more than feet and shins");
            let clothes = chars::made_player(!sex.is_empty());
            for side in [-1.0f32, 1.0] {
                let on = |p: &&Vec3| p.x * side > 0.0;
                let high = mesh.pos.iter().filter(on).map(|p| p.y).fold(f32::MIN, f32::max);
                let low = mesh.pos.iter().filter(on).map(|p| p.y).fold(f32::MAX, f32::min);
                assert!(low.abs() < 0.015, "{file}: the sole is {low} m above the ground");
                // The trouser legs of the made body begin inside the shafts, all around: no shin shows
                if let Some(c) = clothes {
                    let (sum, n) = c.boots.pos.iter().filter(on).filter(|p| p.y > 0.2).fold((Vec3::ZERO, 0.0), |(s, n), p| (s + *p, n + 1.0));
                    let middle = (sum / n).with_y(high - 0.002);
                    for k in 0..16 {
                        let out = glam::Quat::from_rotation_y(k as f32 / 16.0 * std::f32::consts::TAU) * Vec3::X;
                        assert!(crate::body::hit(&c.trousers, middle, out).is_some(), "{file}: no trousers inside the rim at {high} m");
                    }
                }
                // Looked at from below there is a sole over the middle of the foot, from heel to toe
                let foot: Vec<&Vec3> = mesh.pos.iter().filter(on).filter(|p| p.y < 0.03).collect();
                let (lo, hi) = foot.iter().fold((Vec3::MAX, Vec3::MIN), |b, p| (b.0.min(**p), b.1.max(**p)));
                for k in 1..10 {
                    let z = lo.z + (hi.z - lo.z) * k as f32 / 10.0;
                    let near: Vec<f32> = foot.iter().filter(|p| (p.z - z).abs() < 0.025).map(|p| p.x).collect();
                    let x = (near.iter().copied().fold(f32::MAX, f32::min) + near.iter().copied().fold(f32::MIN, f32::max)) * 0.5;
                    let sole = crate::body::hit(mesh, Vec3::new(x + 0.0007, -0.5, z), Vec3::Y);
                    assert!(sole.is_some_and(|p| p.y < 0.045), "{file}: a hole in the sole at {x:.3}, {z:.3}: {sole:?}");
                }
            }
        }
    }
}

/// The hazmat suit and the rubber boots (assets/MADE.md), for him and for her. With their figures in the made set
/// each is one one-sided draw off the figure within its triangles. The suit has no hole and carries the hand-built
/// gear on its cloth: three draws with it, two in the cooling look, which is the same in grey cloth without the
/// label. The exo look of the boots, and all without the files, is hand-built.
#[test]
fn the_hazmat_suit_and_the_rubber_boots_are_what_they_say() {
    use crate::body::Seam;
    ready();
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    let materials = |name: &str| -> Vec<String> { model(name).parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect() };
    let points = |m: &crate::mb::Model| m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>();
    for (piece, look, most) in [("wear_hazmat", "-cooling", 10_500),("wear_boots_sealed", "-exo", 3000)] {
        let mut b = crate::mb::B::new(piece);
        assert!(models::wear::hand_built(&mut b, &chars::CAST.survivor, piece));
        let old = b.finish(piece);
        println!("{piece}, hand-built: {} triangles, {} points in {} draws", old.triangles(), points(&old), old.parts.len());
        for woman in [false, true] {
            let sex = if woman { "_w" } else { "" };
            let (file, styled) = (format!("{piece}{sex}"), format!("{piece}{look}{sex}"));
            let (m, made) = (model(&file), crate::made::has(&file));
            println!("{file}: {} triangles, {} points in {} draws (made: {made})", m.triangles(), points(m), m.parts.len());
            if !made || piece == "wear_boots_sealed" {
                assert!(materials(&styled).iter().all(|key| !key.starts_with("made:")), "{styled} is hand-built");
            }
            if !made {
                assert!(materials(&file).iter().all(|key| !key.starts_with("made:")), "{file} is hand-built");
                continue;
            }
            let cloth = |m: &'static crate::mb::Model| {
                let made: Vec<_> = m.parts.iter().filter(|p| Mat::get(p.mat).base.as_deref().is_some_and(|key| key.starts_with(&format!("made:{file}:diff")))).collect();
                assert_eq!(made.len(), 1, "{}: one draw off the figure", m.name);
                made[0]
            };
            let (mat, mesh) = (Mat::get(cloth(m).mat), &cloth(m).mesh);
            assert!(!mat.double, "{file}: drawn from both sides");
            assert!(m.triangles() <= most, "{file}: {} triangles", m.triangles());
            let low = mesh.pos.iter().map(|p| p.y).fold(f32::MAX, f32::min);
            assert!(low.abs() < 0.015, "{file}: the soles are {low} m above the ground");
            if piece == "wear_boots_sealed" {
                assert_eq!(m.parts.len(), 1, "{file}: one draw");
                continue;
            }
            // Bottle, straps, hose and zip are painted into one picture, the label has another. The cooling suit has none
            let cool = model(&styled);
            assert!(Mat::get(cloth(cool).mat).base.as_deref().is_some_and(|key| key.ends_with("#d100")), "{styled}: {:?}", materials(&styled));
            for (m, draws) in [(m, 3), (cool, 2)] {
                let name = &m.name;
                assert_eq!(m.parts.len(), draws, "{name}: {:?}", materials(name));
                let gear = m.parts.iter().find(|p| Mat::get(p.mat).base.as_deref().is_some_and(|key| key.starts_with(&format!("worn:{name}:")))).unwrap_or_else(|| panic!("{name} carries nothing"));
                assert!(gear.mesh.skin.len() == gear.mesh.pos.len() && gear.mesh.idx.len() > 3000, "{name}: {} triangles of gear", gear.mesh.idx.len() / 3);
                // It lies on the cloth: nothing of it is under the cloth by more than a strap is thick. But the bottle
                // may sink into it, to stay inside of packs
                let sunk = gear.mesh.pos.iter().filter(|p| p.z < 0.0 || p.x.abs() > 0.066).filter(|p| {
                    let from = p.with_z(0.0);
                    let dir = if p.z < 0.0 { -glam::Vec3::Z } else { glam::Vec3::Z };
                    crate::body::outermost(mesh, from, dir).is_some_and(|c| (c.0 - **p).dot(dir) > 0.008)
                }).count();
                println!("{name}: {} triangles, {} points in {draws} draws, {sunk} of {} points of its gear under the cloth", m.triangles(), points(m), gear.mesh.pos.len());
                assert!(sunk * 50 < gear.mesh.pos.len(), "{name}: {sunk} points of its gear are sunk into the cloth");
            }
            // Open is only where the gloves begin, inside the cuffs
            let h = if woman { chars::CAST.woman() } else { &chars::CAST.survivor };
            for (a, _) in crate::body::rims(mesh) {
                let p = mesh.pos[a as usize];
                let far = Seam::wrist(h, false).beyond(p.with_x(p.x.abs()));
                assert!((-0.06..0.0).contains(&far), "{file}: a hole at {p:.3}");
            }
            if let Some(c) = chars::made_player(woman) {
                let under = [&c.shirt, &c.trousers, &c.boots].map(|m| m.idx.len() / 3);
                println!("{file}: in place of shirt, trousers and boots of {under:?} triangles");
                assert!(m.triangles() < old.triangles() + under.iter().sum::<usize>(), "{file}: heavier than what it replaces");
            }
        }
    }
}

/// The straps, the cross band and the zip of the made hazmat suit lie on its cloth: at rest their middle is not more
/// than 15 mm over it anywhere and 6 mm in the median, and nothing of them more than 8 mm under it. Says the same
/// numbers for what the body does. Builds these few models itself: so it can run alone in a minute.
#[test]
fn the_straps_of_the_hazmat_suit_lie_on_it() {
    use models::wear::hazmat::{Band, SUIT, made_suit};
    ready();
    let few = models::build_all(&["wear_hazmat", "wear_hazmat_w", "char_man_0_0", "char_woman_0_0", "wear_backpack_small-hide", "wear_backpack_small-basket", "wear_backpack_small-hide_w", "wear_backpack_small-basket_w"]);
    let model = |name: &str| few.models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    for (file, body, h) in [("wear_hazmat", "char_man_0_0", &chars::CAST.survivor), ("wear_hazmat_w", "char_woman_0_0", chars::CAST.woman())] {
        if !crate::made::has(file) {
            continue;
        }
        let s = &few.skeletons[model(body).skeleton.expect("a player has bones")];
        let cloth = &model(file).parts.iter().find(|p| Mat::get(p.mat).base.as_deref().is_some_and(|key| key.starts_with("made:"))).expect("cloth").mesh;
        let (mut b, mut old) = (crate::mb::B::new(SUIT), crate::mb::B::new(SUIT));
        let bands = made_suit(&mut b, h, file, false);
        for band in &bands {
            let inside: f32 = band.mesh.idx.as_chunks::<3>().0.iter().map(|t| { let [a, b, c] = t.map(|i| band.mesh.pos[i as usize]); a.dot(b.cross(c)) }).sum();
            assert!(inside > 0.0, "{file}: the faces of the {} look inwards", band.name);
        }
        // The bottle is no nearer to him who stands behind than the hand-built one, which packs cover
        assert!(models::wear::hand_built(&mut old, h, SUIT));
        let [new, old] = [b, old].map(|b| {
            let all: Vec<glam::Vec3> = b.finish(SUIT).parts.iter().filter(|p| ["paint_yellow", "steel_dark"].contains(&Mat::get(p.mat).name.as_str())).flat_map(|p| p.mesh.pos.clone()).filter(|p| p.z > 0.0).collect();
            all.iter().fold((glam::Vec3::MAX, glam::Vec3::MIN), |e, p| (e.0.min(*p), e.1.max(*p)))
        });
        println!("{file}: its bottle is in {:.3} to {:.3}, the hand-built one in {:.3} to {:.3}", new.0, new.1, old.0, old.1);
        assert!(new.1.cmple(old.1 + 0.001).all() && new.0.truncate().cmpge(old.0.truncate() - 0.001).all(), "{file}: its bottle stands out of packs");
        // Nor does one who stands behind see any of it above, beside or through the small packs
        let mut b = crate::mb::B::new(SUIT);
        made_suit(&mut b, h, file, false);
        let bottle: Vec<glam::Vec3> = b.finish(SUIT).parts.iter().filter(|p| ["paint_yellow", "steel_dark"].contains(&Mat::get(p.mat).name.as_str())).flat_map(|p| p.mesh.pos.clone()).filter(|p| p.z > 0.0 && p.x.abs() < 0.065).collect();
        // Its valve, where the hose begins, is out of the cloth
        let valve: Vec<glam::Vec3> = bottle.iter().copied().filter(|p| p.y > new.1.y - 0.02).collect();
        let middle = valve.iter().sum::<glam::Vec3>() / valve.len() as f32;
        let behind = crate::body::outermost(cloth, middle.with_z(0.0), glam::Vec3::Z).map_or(0.0, |c| c.0.z);
        println!("{file}: the middle of the valve is {:.0} mm out of the cloth", (middle.z - behind) * 1e3);
        assert!(middle.z > behind, "{file}: the valve is sunk into the cloth");
        for look in ["hide", "basket"] {
            let name = format!("wear_backpack_small-{look}{}", if file.ends_with("_w") { "_w" } else { "" });
            let mut pack = crate::mb::MeshData::default();
            model(&name).parts.iter().for_each(|p| pack.append(&p.mesh));
            let seen = [0.0f32, 15.0].map(|up| {
                let (sin, cos) = up.to_radians().sin_cos();
                bottle.iter().filter(|p| crate::body::hit(&pack, **p, glam::Vec3::new(0.0, sin, cos)).is_none()).count()
            });
            println!("{file}, {name}: from behind {} of {} places of the bottle are seen, {} from 15 degrees above", seen[0], bottle.len(), seen[1]);
            assert!(seen[0] == 0 || !crate::made::has(&format!("wear_backpack_small-{look}")), "{file}: its bottle shows behind {name}");
        }
        let mut poses = vec![("rest".to_string(), s.bind())];
        for (name, frames) in [("walk", 4), ("run", 4), ("crouch", 1), ("crouch_walk", 2)] {
            let c = s.clips.iter().find(|c| c.name == name).expect("every body has it");
            poses.extend((0..frames).map(|k| (format!("{name} {k}"), c.frames[c.frames.len() * k / frames].clone())));
        }
        let mut spread = s.bind();
        for (bone, roll) in [("upper_arm_l", -80.0), ("upper_arm_r", 80.0)] {
            spread[s.find(bone)].rot *= crate::biped::euler(0.0, 0.0, roll);
        }
        poses.push(("arms spread".to_string(), spread));
        for (pose_name, pose) in &poses {
            let mut cloth = cloth.clone();
            s.deform(&mut cloth, None, pose);
            for band in &bands {
                let mut under = band.under.clone();
                s.deform(&mut under, None, pose);
                let over: Vec<f32> = Band::over(&cloth, &under.pos).iter().map(|o| o * 1000.0).collect();
                let mut middle: Vec<f32> = over.iter().skip(1).step_by(3).copied().collect();
                middle.sort_by(f32::total_cmp);
                let (median, most) = (middle[middle.len() / 2], middle[middle.len() - 1]);
                let sunk = -over.iter().copied().fold(0.0, f32::min);
                println!("{file}, {pose_name}, {}: median {median:.1} mm over the cloth, at most {most:.1}, sunk at most {sunk:.1}", band.name);
                if pose_name == "rest" {
                    assert!(median <= 6.0 && most <= 15.0 && sunk <= 8.0, "{file}: the {} is not on the cloth", band.name);
                }
            }
        }
    }
}

/// Straps, belts and bands (`ribbon` in wear.rs) show their outer side: inside out one sees their back through them,
/// lit from the wrong side. A closed shape whose faces look outwards has a volume above nothing.
#[test]
fn straps_are_not_inside_out() {
    ready();
    for name in ["wear_backpack_small", "wear_backpack_large", "wear_jetpack_frame", "wear_trousers"] {
        let mut b = crate::mb::B::new(name);
        assert!(models::wear::hand_built(&mut b, &chars::CAST.survivor, name));
        let strap = if name == "wear_trousers" { "leather_dark" } else if name == "wear_jetpack_frame" { "canvas_grey" } else { "leather" };
        for p in b.finish(name).parts.iter().filter(|p| p.bone.is_none() && Mat::get(p.mat).name == strap) {
            let inside: f32 = p.mesh.idx.as_chunks::<3>().0.iter().map(|t| { let [a, b, c] = t.map(|i| p.mesh.pos[i as usize]); a.dot(b.cross(c)) / 6.0 }).sum();
            println!("{name}: {:.0} cm3 of straps", inside * 1e6);
            assert!(inside > 0.0, "{name}: its straps are inside out");
        }
    }
}

/// The exosuit (assets/MADE.md), for him and for her: with both figures in the made set it is cut out of them, one
/// draw of the figure and one of its lights, one-sided and within its triangles. Plates are hard: they hang on one
/// bone. It lies no deeper on the back than the hand-built one, which packs cover. Without the files, or with one of
/// them alone, both are hand-built.
#[test]
fn the_exosuit_is_what_it_says() {
    use glam::Vec3;
    use models::wear::exo::{MADE_SUIT, SUIT, can};
    ready();
    let few = models::build_all(&["wear_exosuit", "wear_exosuit_w", "char_man_0_0", "char_woman_0_0"]);
    let model = |name: &str| few.models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    let (mut bare, mut wrong) = (0, Vec::new());
    for (file, h) in [("wear_exosuit",&chars::CAST.survivor), ("wear_exosuit_w", chars::CAST.woman())] {
        let m = model(file);
        let bases: Vec<String> = m.parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect();
        println!("{file}: {} triangles, {} points in {} draws (made: {})", m.triangles(), m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>(), m.parts.len(), can());
        if !can() {
            assert!(bases.iter().all(|key| !key.starts_with("made:")), "{file} is hand-built");
            continue;
        }
        assert_eq!(m.parts.len(), 2, "{file}: {bases:?}");
        assert!(m.triangles() <= MADE_SUIT, "{file}: {} triangles", m.triangles());
        let suit = m.parts.iter().find(|p| Mat::get(p.mat).base.as_deref().is_some_and(|key| key.starts_with(&format!("made:{file}:diff")))).expect("one draw off the figure");
        assert!(!Mat::get(suit.mat).double, "{file}: drawn from both sides");
        assert!(m.parts.iter().any(|p| Mat::get(p.mat).name == "glow_cyan" && p.mesh.skin.iter().all(|s| s.weights[0] == 255)), "{file}: its lights are fixed to one bone each");
        let mesh = &suit.mesh;
        let low = mesh.pos.iter().map(|p| p.y).fold(f32::MAX, f32::min);
        assert!(low.abs() < 0.015, "{file}: the soles are {low} m above the ground");
        // By their colour. The boots bend, so what is above the ankles
        let picture = crate::made::image(&format!("{file}:diff")).expect("a picture");
        let light = |uv: glam::Vec2| {
            let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
            let i = (at(uv.y, picture.height) * picture.width as usize + at(uv.x, picture.width)) * 4;
            picture.pixels[i..i + 3].iter().all(|v| *v > 115)
        };
        // On one bone; divided between two, each corner on one of them; or bent
        let (mut hard, mut hinged, mut bent) = (0.0f32, 0.0f32, 0.0f32);
        let mut joints: std::collections::BTreeMap<String, f32> = std::collections::BTreeMap::new();
        for t in mesh.idx.as_chunks::<3>().0 {
            let ([a, b, c], uv) = (t.map(|i| mesh.pos[i as usize]), t.map(|i| mesh.uv[i as usize]));
            if a.y.min(b.y).min(c.y) < 0.2 || !uv.iter().chain([&((uv[0] + uv[1] + uv[2]) / 3.0)]).all(|uv| light(*uv)) {
                continue;
            }
            let area = (b - a).cross(c - a).length();
            let bone = |i: u32| { let s = mesh.skin[i as usize]; (0..4).find(|k| s.weights[*k] > 250).map(|k| s.bones[k]) };
            *match t.map(bone) {
                [Some(a), Some(b), Some(c)] if a == b && b == c => &mut hard,
                [Some(a), Some(b), Some(c)] => {
                    let of = |b: u8| few.skeletons[m.skeleton.expect("bones")].bones[usize::from(b)].name.as_str();
                    let mut both = [of(a), of(b), of(c)];
                    if area > 0.002 && std::env::var_os("ASSETS_COUNT").is_some() {
                        println!("  {file}: {:.0} cm2 {both:?} at {a:.2} {b:.2} {c:.2}", area * 5e3, a = mesh.pos[t[0] as usize], b = mesh.pos[t[1] as usize], c = mesh.pos[t[2] as usize]);
                    }
                    both.sort_unstable();
                    *joints.entry(format!("{} {}", both[0], both[2])).or_default() += area;
                    &mut hinged
                }
                _ => &mut bent,
            } += area;
        }
        let all = hard + hinged + bent;
        println!("{file}: {:.1} % of what is light hangs on one bone, {:.1} % hinges between two, {:.1} % bends", hard / all * 100.0, hinged / all * 100.0, bent / all * 100.0);
        joints.iter().filter(|j| *j.1 > all * 0.005).for_each(|(name, area)| println!("  {file}: {:.1} % between {name}", area / all * 100.0));
        if hard <= (hard + bent) * 0.9 || hinged >= all * 0.04 {
            wrong.push(format!("{file}: its plates bend"));
        }
        let body = model(if file.ends_with("_w") { "char_woman_0_0" } else { "char_man_0_0" });
        // No light of the picture is drawn out long as a joint bends
        let blue = |uv: glam::Vec2| {
            let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
            let i = (at(uv.y, picture.height) * picture.width as usize + at(uv.x, picture.width)) * 4;
            i32::from(picture.pixels[i + 2]) > i32::from(picture.pixels[i]) + 60
        };
        let lights: Vec<[usize; 3]> = mesh.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| i as usize)).filter(|t| {
            let uv = t.map(|i| mesh.uv[i]);
            let mid = (uv[0] + uv[1] + uv[2]) / 3.0;
            [mid, mid.lerp(uv[0], 0.7), mid.lerp(uv[1], 0.7), mid.lerp(uv[2], 0.7)].into_iter().any(blue)
        }).collect();
        let s = &few.skeletons[body.skeleton.expect("a player has bones")];
        for clip in ["crouch", "crouch_walk"] {
            let c = s.clips.iter().find(|c| c.name == clip).expect("every body has it");
            for k in 0..4 {
                let mut bent = mesh.clone();
                s.deform(&mut bent, suit.bone, &c.frames[c.frames.len() * k / 4]);
                let long = |m: &crate::mb::MeshData, t: &[usize; 3]| (0..3).map(|k| m.pos[t[k]].distance(m.pos[t[(k + 1) % 3]])).fold(0.0, f32::max);
                let most = lights.iter().map(|t| long(&bent, t) - long(mesh, t)).fold(0.0, f32::max);
                println!("{file}, {clip} {k}: the light that is drawn out most of {} is {:.1} mm longer", lights.len(), most * 1e3);
                if most > 0.012 {
                    wrong.push(format!("{file}: a light is drawn out by {:.0} mm in {clip}", most * 1e3));
                }
            }
        }
        // Our own shins are drawn under it: nobody sees them, standing or walking
        if let Some(skin) = body.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(if file.ends_with("_w") { "skin_woman_" } else { "skin_man_" })) {
            let s = &few.skeletons[body.skeleton.expect("a player has bones")];
            let walk = s.clips.iter().find(|c| c.name == "walk").expect("every body walks");
            for (name, pose) in [("rest", s.bind()), ("walk", walk.frames[walk.frames.len() / 4].clone())] {
                let mut leg = skin.mesh.clone();
                leg.idx = leg.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| (0.1..0.5).contains(&leg.pos[i as usize].y))).flatten().copied().collect();
                let mut over = mesh.clone();
                over.idx = over.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().any(|&i| over.pos[i as usize].y < 0.6)).flatten().copied().collect();
                s.deform(&mut leg, skin.bone, &pose);
                s.deform(&mut over, suit.bone, &pose);
                let seen: Vec<Vec3> = leg.idx.as_chunks::<3>().0.iter().filter_map(|t| {
                    let ([a, b, c], stood) = (t.map(|i| leg.pos[i as usize]), t.iter().map(|i| skin.mesh.pos[*i as usize]).sum::<Vec3>() / 3.0);
                    let n = (b - a).cross(c - a).normalize_or(Vec3::Y);
                    // Its middle, near its corners and all along its edges, where thin lines of it showed
                    let mid = (a + b + c) / 3.0;
                    let edges = [(a, b), (b, c), (c, a)].into_iter().flat_map(|(p, q)| [0.15, 0.32, 0.5, 0.68, 0.85].map(|f| mid.lerp(p.lerp(q, f), 0.97)));
                    let bare = [mid, mid.lerp(a, 0.8), mid.lerp(b, 0.8), mid.lerp(c, 0.8)].into_iter().chain(edges).find(|p| !hidden(&over, *p, n))?;
                    if std::env::var_os("ASSETS_COUNT").is_some() {
                        let deep = crate::body::hit(&over, bare, -n).map_or(-1.0, |q| q.distance(bare));
                        println!("  {file} shin in {name}: {bare:.3} is {:.1} mm out, looks {n:.1}, corners {a:.2} {b:.2} {c:.2}", deep * 1e3);
                    }
                    Some(stood)
                }).collect();
                println!("{file}: {} of {} triangles of the shins seen, {name}", seen.len(), leg.idx.len() / 3);
                bare += seen.len();
            }
        }
        // How far it stands out behind, at the height of the chest
        let mut b = crate::mb::B::new(SUIT);
        assert!(models::wear::hand_built(&mut b, h, SUIT));
        let old = b.finish(SUIT);
        let chest = models::wear::joint(h, "chest").y;
        let back = |m: &crate::mb::Model| m.parts.iter().flat_map(|p| &p.mesh.pos).filter(|p: &&Vec3| p.x.abs() < 0.16 && (p.y - chest - 0.08).abs() < 0.14).map(|p| p.z).fold(f32::MIN, f32::max);
        let (new, old) = (back(m), back(&old));
        println!("{file}: {:.0} mm behind the chest joint, the hand-built one {:.0}", new * 1e3, old * 1e3);
        if new > old + 0.001 {
            wrong.push(format!("{file}: its back unit stands out of packs"));
        }
    }
    assert!(wrong.is_empty() && bare == 0, "{wrong:?}, {bare} triangles of the shins seen");
}

/// Leg armour, boots and gauntlets of the exo set are hand-built. Beside the made exosuit their plates have the colour
/// of its plates, its roughness and its metal, and what glows on them is its cyan. Without it they stay as they were.
#[test]
fn the_exo_pieces_have_the_colours_of_the_exosuit() {
    use glam::{Vec2, Vec3};
    ready();
    const PIECES: [&str; 3] = ["wear_leg_armor", "wear_boots_sealed", "wear_gauntlets"];
    const LOOKS: [&str; 3] = ["wear_leg_armor-exo", "wear_boots_sealed-exo", "wear_gauntlets-power"];
    let made = models::wear::exo::can();
    let names: Vec<String> = LOOKS.iter().flat_map(|n| [n.to_string(), format!("{n}_w")]).chain(["wear_exosuit", "wear_exosuit_w"].map(String::from)).collect();
    let few = models::build_all(&names.iter().map(String::as_str).collect::<Vec<_>>());
    let model = |name: &str| few.models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    // Colour, roughness and metal by area: linear, as the game multiplies them
    let mean = |mat: &Mat, m: &crate::mb::MeshData, which: &dyn Fn(&[u32; 3], &dyn Fn(Vec2) -> Vec3) -> bool| -> (Vec3, f32, f32) {
        let load = |key: &Option<String>| crate::tex::load(key.as_deref().expect("it has pictures")).expect("the picture is there");
        let (base, arm) = (load(&mat.base), load(&mat.mr));
        let texel = |of: &cooker::scene::Image, uv: Vec2| {
            let at = |v: f32, n: u32| ((v - v.floor()) * n as f32).min(n as f32 - 1.0) as usize;
            let i = (at(uv.y, of.height) * of.width as usize + at(uv.x, of.width)) * 4;
            Vec3::from([0, 1, 2].map(|k| f32::from(of.pixels[i + k]) / 255.0))
        };
        let (mut colour, mut other, mut all) = (Vec3::ZERO, Vec3::ZERO, 0.0);
        for t in m.idx.as_chunks::<3>().0.iter().filter(|t| which(t, &|uv| texel(&base, uv))) {
            let ([a, b, c], uv) = (t.map(|i| m.pos[i as usize]), t.map(|i| m.uv[i as usize]));
            let (area, mid) = ((b - a).cross(c - a).length(), (uv[0] + uv[1] + uv[2]) / 3.0);
            for at in [mid, mid.lerp(uv[0], 0.6), mid.lerp(uv[1], 0.6), mid.lerp(uv[2], 0.6)] {
                colour += Vec3::from(texel(&base, at).to_array().map(crate::tex::srgb_to_linear)) * area;
                other += texel(&arm, at) * area;
                all += area;
            }
        }
        assert!(all > 0.0, "{}: no plates", mat.name);
        (colour / all * Vec3::from(mat.tint), other.y / all * mat.rough, other.z / all * mat.metallic)
    };
    let suits: Vec<(Vec3, f32, f32)> = ["wear_exosuit", "wear_exosuit_w"].iter().filter(|_| made).map(|name| {
        let p = model(name).parts.iter().find(|p| Mat::get(p.mat).name.starts_with("scan_")).expect("the suit");
        // Its plates above the boots, by their colour as in `the_exosuit_is_what_it_says`
        let of = mean(Mat::get(p.mat), &p.mesh, &|t, picture| t.iter().all(|i| p.mesh.pos[*i as usize].y > 0.2 && picture(p.mesh.uv[*i as usize]).min_element() > 115.0 / 255.0));
        println!("{name}: plates {:.3}, rough {:.2}, metal {:.2}", of.0, of.1, of.2);
        of
    }).collect();
    for (base, look) in PIECES.into_iter().zip(LOOKS) {
        let (his, hers) = (model(look), model(&format!("{look}_w")));
        // What of the bare shape is plate, by the places of its triangles. Hers has the same triangles elsewhere
        let mut b = crate::mb::B::new(base);
        assert!(models::wear::hand_built(&mut b, &chars::CAST.survivor, base));
        let style = models::wear::style(look);
        let bits = |p: Vec3| p.to_array().map(f32::to_bits);
        let plates: std::collections::HashSet<[[u32; 3]; 3]> = b.finish(base).parts.iter().filter(|p| {
            let to = style.iter().find(|s| s.0 == Mat::get(p.mat).name).map(|s| s.1);
            to.is_some_and(|to| to.starts_with("composite") || (to == "titanium" && base == "wear_gauntlets"))
        }).flat_map(|p| p.mesh.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| bits(p.mesh.pos[i as usize]))).collect::<Vec<_>>()).collect();
        // Where they are in the picture: hers are his moved, and of her gauntlets some are left out (`for_her`)
        let spot = |m: &crate::mb::MeshData, t: &[u32; 3]| {
            let mut uv = t.map(|i| m.uv[i as usize].to_array().map(f32::to_bits));
            uv.sort_unstable();
            uv
        };
        let worn = |mat: crate::mats::MatId| Mat::get(mat).base.as_deref().is_some_and(|key| key.starts_with("worn:"));
        let painted: std::collections::HashSet<[[u32; 2]; 3]> = his.parts.iter().filter(|q| worn(q.mat)).flat_map(|q| {
            q.mesh.idx.as_chunks::<3>().0.iter().filter(|t| plates.contains(&t.map(|i| bits(q.mesh.pos[i as usize])))).map(|t| spot(&q.mesh, t)).collect::<Vec<_>>()
        }).collect();
        for (sex, m) in [his, hers].into_iter().enumerate() {
            let own = if made && sex == 1 { format!("worn:{look}_w:") } else { format!("worn:{look}:") };
            let (mut colour, mut rough, mut metal, mut count) = (Vec3::ZERO, 0.0, 0.0, 0.0);
            assert_eq!(m.parts.len(), his.parts.len(), "{}: its draws", m.name);
            for p in m.parts.iter().filter(|p| worn(p.mat)) {
                assert!(Mat::get(p.mat).base.as_deref().is_some_and(|key| key.starts_with(&own)), "{}: another's picture", m.name);
                let which = |t: &[u32; 3]| painted.contains(&spot(&p.mesh, t));
                let area: f32 = p.mesh.idx.as_chunks::<3>().0.iter().filter(|t| which(t)).map(|t| { let [a, b, c] = t.map(|i| p.mesh.pos[i as usize]); (b - a).cross(c - a).length() }).sum();
                if area > 0.0 {
                    let of = mean(Mat::get(p.mat), &p.mesh, &|t, _| which(t));
                    (colour, rough, metal, count) = (colour + of.0 * area, rough + of.1 * area, metal + of.2 * area, count + area);
                }
            }
            let (colour, rough, metal) = (colour / count, rough / count, metal / count);
            println!("{}: plates {colour:.3}, rough {rough:.2}, metal {metal:.2}", m.name);
            assert!(m.parts.iter().map(|p| Mat::get(p.mat)).all(|m| m.emissive == [0.0; 3] || m.name == "glow_cyan"), "{}: another light than the suit's", m.name);
            if let Some(suit) = suits.get(sex) {
                let off = ((colour - suit.0) / suit.0).abs().max_element();
                assert!(off < 0.07, "{}: {:.0} % off the colour of the suit's plates", m.name, off * 100.0);
                assert!((rough - suit.1).abs() < 0.05 && (metal - suit.2).abs() < 0.05, "{}: another gloss than the suit's plates", m.name);
            }
        }
    }
}

/// Whether a surface of `m` with its face to somebody out there in that direction lies between him and the place.
fn hidden(m: &crate::mb::MeshData, from: glam::Vec3, dir: glam::Vec3) -> bool {
    m.idx.as_chunks::<3>().0.iter().any(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let (e, f, s) = (b - a, c - a, from - a);
        let (p, q) = (dir.cross(f), s.cross(e));
        let det = e.dot(p);
        let (u, v, far) = (s.dot(p) / det, dir.dot(q) / det, f.dot(q) / det);
        det < -1e-12 && u >= 0.0 && v >= 0.0 && u + v <= 1.0 && far > 1e-4
    })
}

/// The armour (assets/MADE.md), for him and for her. With its figure in the made set it is plates of that figure:
/// one draw, one-sided, within its triangles, and hard: every point off the trunk hangs on one bone alone, and
/// what is on the trunk on two that follow each other. Its looks, and all of it without the files, are hand-built.
#[test]
fn the_armour_is_what_it_says() {
    let model = |name: &str| set().models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
    let materials = |name: &str| -> Vec<String> { model(name).parts.iter().filter_map(|p| Mat::get(p.mat).base.clone()).collect() };
    for look in ["-combat", "-exo"] {
        let own = materials(&format!("fold_leg_armor{look}"));
        assert!(own.iter().all(|key| !key.starts_with("made:")), "fold_leg_armor{look}: {own:?}");
    }
    for (piece, most, looks) in [("wear_plate_armor", 5000, &["-composite"][..]), ("wear_leg_armor", 3000, &["-combat", "-exo"][..])] {
        for sex in ["", "_w"] {
            let file = format!("{piece}{sex}");
            let (m, made) = (model(&file), crate::made::has(&file));
            println!("{file}: {} triangles, {} points in {} draws (made: {made})", m.triangles(), m.parts.iter().map(|p| p.mesh.pos.len()).sum::<usize>(), m.parts.len());
            for look in looks {
                let own = materials(&format!("{piece}{look}{sex}"));
                assert!(own.iter().all(|key| !key.starts_with("made:")), "{piece}{look}{sex}: {own:?}");
            }
            if !made {
                assert!(materials(&file).iter().all(|key| !key.starts_with("made:")), "{file} is hand-built");
                continue;
            }
            assert_eq!(m.parts.len(), 1, "{file}: one draw");
            let (mat, mesh) = (Mat::get(m.parts[0].mat), &m.parts[0].mesh);
            assert!(mat.base.as_deref().is_some_and(|key| key.starts_with(&format!("made:{file}:diff"))), "{file}: {:?}", mat.base);
            assert!(!mat.double, "{file}: drawn from both sides");
            assert!(m.triangles() <= most, "{file}: {} triangles", m.triangles());
            let s = &set().skeletons[m.skeleton.expect("armour has bones")];
            let trunk = ["hips", "spine", "spine_b", "chest"];
            for v in &mesh.skin {
                let on: Vec<&str> = v.bones.iter().zip(v.weights).filter(|b| b.1 > 0).map(|b| s.bones[usize::from(*b.0)].name.as_str()).collect();
                let near = |a: &str, b: &str| trunk.iter().position(|n| *n == a).zip(trunk.iter().position(|n| *n == b)).is_some_and(|(a, b)| a.abs_diff(b) == 1);
                assert!(on.len() == 1 || (on.len() == 2 && near(on[0], on[1])), "{file}: a plate bends between {on:?}");
            }
        }
    }
}

/// The bare feet that the skin of a player has for sandals stay inside everything else that comes in place of the
/// made boots, and inside these: standing, walking, running and with bent toes. Straight out from every place on a
/// foot the first thing is the inside of footwear. Builds these few models itself: so it can run alone in a minute.
#[test]
fn bare_feet_stay_in_footwear() {
    use glam::{Quat, Vec3};
    use rayon::prelude::*;
    ready();
    const SHOES: [&str; 7] = ["wear_boots", "wear_boots-wool", "wear_boots-combat", "wear_boots_sealed", "wear_boots_sealed-exo", "wear_hazmat", "wear_exosuit"];
    let names: Vec<String> = ["", "_w"].iter().flat_map(|end| SHOES.iter().map(move |n| format!("{n}{end}"))).chain(["char_man_0_0", "char_woman_0_0"].map(String::from)).collect();
    let few = models::build_all(&names.iter().map(String::as_str).collect::<Vec<_>>());
    let mut bare = Vec::new();
    for woman in [false, true] {
        if chars::made_player(woman).is_none() {
            continue;
        }
        let model = |name: &str| few.models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
        let (body, end) = if woman { ("char_woman", "_w") } else { ("char_man", "") };
        let s = &few.skeletons[model(&format!("{body}_0_0")).skeleton.expect("a player has bones")];
        let mut poses = vec![("rest".to_string(), s.bind())];
        for toe in [-20.0f32, 30.0] {
            let mut pose = s.bind();
            for side in ["toe_l", "toe_r"] {
                pose[s.find(side)].rot *= Quat::from_rotation_x(toe.to_radians());
            }
            poses.push((format!("toes {toe}"), pose));
        }
        for (name, frames) in [("idle", 1), ("walk", 4), ("run", 4), ("crouch_walk", 2)] {
            let c = s.clips.iter().find(|c| c.name == name).expect("every body has it");
            poses.extend((0..frames).map(|k| (format!("{name} {k}"), c.frames[c.frames.len() * k / frames].clone())));
        }
        let mut shoes: Vec<(String, Vec<&crate::mb::Part>)> = Vec::new();
        for name in SHOES {
            shoes.push((format!("{name}{end}"), model(&format!("{name}{end}")).parts.iter().collect()));
        }
        {
            let player = model(&format!("{body}_0_0"));
            let skin = player.parts.iter().find(|p| Mat::get(p.mat).name.starts_with(if woman { "skin_woman_" } else { "skin_man_" })).expect("skin");
            let mut foot = skin.mesh.clone();
            foot.idx = foot.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| foot.pos[i as usize].y < 0.1)).flatten().copied().collect();
            assert!(!foot.idx.is_empty(), "{}: no feet", player.name);
            let own = player.parts.iter().filter(|p| Mat::get(p.mat).name.starts_with("shoes_made")).collect();
            for (name, parts) in shoes.iter().chain([&("its own boots".to_string(), own)]) {
                let worst = poses.par_iter().map(|(pose_name, pose)| {
                    let mut foot = foot.clone();
                    s.deform(&mut foot, skin.bone, pose);
                    let mut shoe = crate::mb::MeshData::default();
                    for p in parts {
                        let mut m = p.mesh.clone();
                        m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().any(|&i| m.pos[i as usize].y < 0.2)).flatten().copied().collect();
                        s.deform(&mut m, p.bone, pose);
                        shoe.append(&m);
                    }
                    shoe.append(&foot);
                    let turned = ["foot_l", "foot_r"].map(|f| (s.world(pose)[s.find(f)] * s.world(&s.bind())[s.find(f)].inverse()).matrix3);
                    let bind = &skin.mesh.pos;
                    let around: Vec<[Vec3; 2]> = [-0.8f32, -0.35, 0.0, 0.35].iter().flat_map(|y| (0..8).map(move |k| {
                        let (sin, cos) = (k as f32 * std::f32::consts::TAU / 8.0 + y).sin_cos();
                        Vec3::new(sin * (1.0 - y * y).sqrt(), *y, cos * (1.0 - y * y).sqrt())
                    })).map(|d| turned.map(|t| t * d)).collect();
                    let out = foot.idx.as_chunks::<3>().0.iter().filter_map(|t| {
                        let [a, b, c] = t.map(|i| foot.pos[i as usize]);
                        let (at, n) = ((a + b + c) / 3.0, (b - a).cross(c - a).normalize_or(Vec3::Y));
                        // From in front of it, not from above: that is the shaft, and the leg in it
                        // From one or two sides: that is through a crack
                        let seen = around.iter().map(|d| &d[usize::from(bind[t[0] as usize].x > 0.0)]).filter(|d| d.dot(n) > 0.25).filter(|d| !hidden(&shoe, at, **d)).count() > 2;
                        if seen && std::env::var_os("ASSETS_COUNT").is_some() {
                            let stood = t.iter().map(|i| bind[*i as usize]).sum::<Vec3>() / 3.0;
                            println!("  {name} in {pose_name}: {stood:.3} at rest, looks {n:.2}");
                        }
                        seen.then_some(at)
                    }).count();
                    (out, pose_name)
                }).max_by_key(|w| w.0).expect("poses");
                println!("{}: {name}: {} of {} triangles seen at worst, in {}", player.name, worst.0, foot.idx.len() / 3, worst.1);
                // In a deep crouch, with the toes bent, three small ones look out at the arch of his own boots
                if worst.0 > if name == "its own boots" { 3 } else { 0 } {
                    bare.push(format!("{} in {name} ({}): {}", player.name, worst.1, worst.0));
                }
            }
        }
    }
    assert!(bare.is_empty(), "skin outside of footwear: {bare:#?}");
}

/// Under the plate and the knuckles of the gauntlets the glove is open (`worn::bake`). On her they sank into it, and
/// her skin looked out: they have to lie on the glove as on him, and no hand shows, at rest and in `aim`.
#[test]
fn hands_stay_in_the_gauntlets() {
    use crate::mb::MeshData;
    use glam::Vec3;
    ready();
    let few = models::build_all(&["char_man_0_0", "char_woman_0_0", "wear_gauntlets", "wear_gauntlets_w", "wear_gauntlets-power", "wear_gauntlets-power_w"]);
    let middles = |m: &MeshData| -> Vec<(Vec3, Vec3)> {
        let of = |t: &[u32; 3]| { let [a, b, c] = t.map(|i| m.pos[i as usize]); ((a + b + c) / 3.0, (b - a).cross(c - a).normalize_or_zero()) };
        m.idx.as_chunks::<3>().0.iter().map(of).collect()
    };
    let mut on_top = Vec::new();
    for (body, name) in [("char_man_0_0", "wear_gauntlets"), ("char_woman_0_0", "wear_gauntlets_w"), ("char_man_0_0", "wear_gauntlets-power"), ("char_woman_0_0", "wear_gauntlets-power_w")] {
        let model = |name: &str| few.models.iter().find(|m| m.name == name).unwrap_or_else(|| panic!("no {name}"));
        let (body, worn) = (model(body), model(name));
        let s = &few.skeletons[worn.skeleton.expect("gauntlets have bones")];
        let hands = ["hand_l", "hand_r"].map(|b| s.find(b));
        let joints = |pose: &[crate::rig::Key]| hands.map(|b| Vec3::from(s.world(pose)[b].translation));
        let skin = body.parts.iter().find(|p| Mat::get(p.mat).name.starts_with("skin_man") || Mat::get(p.mat).name.starts_with("skin_woman")).expect("skin");
        let mut hand = skin.mesh.clone();
        let at = joints(&s.bind());
        // Out from the wrist, where the arms hang down a little
        hand.idx = hand.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| {
            let p = hand.pos[i as usize];
            at.iter().any(|j| p.distance(*j) < 0.22 && p.x.abs() > j.x.abs() + 0.005)
        })).flatten().copied().collect();
        for (pose_name, pose) in [("rest", s.bind()), ("aim", s.clips.iter().find(|c| c.name == "aim").expect("every body has it").frames[0].clone())] {
            let posed = |m: &MeshData, bone: Option<u32>| { let mut m = m.clone(); s.deform(&mut m, bone, &pose); m };
            let (mut all, mut glove, mut steel) = (MeshData::default(), MeshData::default(), MeshData::default());
            for p in &worn.parts {
                let m = posed(&p.mesh, p.bone);
                all.append(&m);
                match p.bone { None => glove.append(&m), Some(b) if hands.contains(&(b as usize)) => steel.append(&m), _ => {} }
            }
            let skin = middles(&posed(&hand, skin.bone));
            let shown = skin.iter().filter(|(p, n)| crate::body::hit(&all, *p - *n * 0.0005, *n).is_none_or(|q| q.distance(*p) > 0.03)).count();
            let steel: Vec<_> = middles(&steel);
            let free = steel.iter().filter(|(p, n)| crate::body::hit(&glove, *p + *n * 0.0002, *n).is_none_or(|q| q.distance(*p) > 0.03)).count();
            println!("{name}, {pose_name}: {shown} of {} places of the hands to be seen, {free} of {} of the steel on them", skin.len(), steel.len());
            assert!(!skin.is_empty() && !steel.is_empty(), "{name}: no hands");
            on_top.push((shown as f32 / skin.len() as f32, free as f32 / steel.len() as f32));
        }
    }
    for (his, hers) in [(0, 2), (1, 3), (4, 6), (5, 7)] {
        assert!(on_top[hers].0 < on_top[his].0 + 0.003, "her hands show through: {on_top:.3?}, him and her in turn");
        assert!(on_top[hers].1 > on_top[his].1 - 0.05, "her plates lie in the glove: {on_top:.3?}, him and her in turn");
    }
}

/// The game's files say what the plan says, and the rock one sees in reach stands where its boxes are.
#[test]
fn caves_are_what_the_game_has() {
    use models::cave_plan::{CAVES, CELL, Cell, Grid, LAYERS, boxes, print_boxes, print_shapes};
    let read = |p: &str| std::fs::read_to_string(crate::tex::root().join(p)).unwrap();
    assert!(read("common/data/models.def").contains(&print_boxes()), "take the output of `assets caves boxes`");
    assert_eq!(read("common/world/cave_shapes.c"), print_shapes(), "take the output of `assets caves shapes`");
    ready();
    let caves = models::build_all(&CAVES.map(|d| d.name));
    for d in &CAVES {
        let model = caves.models.iter().find(|m| m.name == d.name).unwrap();
        let (g, boxes) = (Grid::new(d), boxes(d));
        let off = |p: glam::Vec3, lo: glam::Vec3, hi: glam::Vec3| (lo - p).max(p - hi).max(glam::Vec3::ZERO).length();
        let mut away: Vec<f32> = Vec::new();
        for p in model.parts.iter().filter(|p| ["cave_rock", "cave_bed", "cave_floor"].contains(&Mat::get(p.mat).name.as_str())) {
            // The lining against the sun is plain faces inside of the rock, along the axes to the last bit: nobody sees it
            let rock = p.mesh.pos.iter().zip(&p.mesh.nrm).filter(|(_, n)| n.abs().max_element() < 1.0).map(|(v, _)| v);
            for &v in rock.filter(|v| v.y > -0.2 && v.y < 2.2 && v.z < -0.2) {
                let c = Grid::cell_of(v);
                let around = (-2..=2).flat_map(|x| (-1..=1).flat_map(move |y| (-2..=2).map(move |z| c + glam::ivec3(x, y, z))));
                let air = around.filter(|c| g.at(*c) == Cell::Air).map(|c| {
                    let lo = glam::vec3(c.x as f32 * CELL, LAYERS[c.y as usize], c.z as f32 * CELL);
                    off(v, lo, glam::vec3(lo.x + CELL, LAYERS[c.y as usize + 1], lo.z + CELL))
                });
                // Behind its boxes, or in front of them. What is far from the air is the outside
                let behind = air.fold(1.0, f32::min);
                if behind < 0.35 {
                    away.push(behind.max(boxes.iter().map(|(lo, hi)| off(v, *lo, *hi)).fold(1.0, f32::min)));
                }
            }
        }
        away.sort_by(f32::total_cmp);
        let at = |share: f32| away[((away.len() - 1) as f32 * share) as usize];
        println!("{}: {} triangles, half of the rock within {:.3} m of its boxes, 95 % {:.3}, all {:.3}", d.name, model.triangles(), at(0.5), at(0.95), at(1.0));
        assert!(at(0.95) < 0.16 && at(1.0) < 0.22 && model.triangles() < 60_000, "{}", d.name);
    }
}
