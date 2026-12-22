//! Two-legged characters and the first person arms.

use std::collections::BTreeSet;
use std::sync::LazyLock;

use glam::{Vec3, vec3};

use crate::biped::{Animator, Style};
use super::dress;
use crate::human::{Human, Lump};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::rig::Skeleton;
use crate::scan::simplify;

pub struct Cast {
    pub survivor: Human,
    /// The survivor's body with another face, on the same skeleton
    pub raider: Human,
    pub heavy: Human,
    pub mutant: Human,
}

/// Skeleton indices, in the order of `skeletons`.
pub const BIPED: usize = 0;
const HEAVY: usize = 1;
const MUTANT: usize = 2;
const ARMS: usize = 3;
pub const COUNT: usize = 4;

const CALM: Style = Style { hunch: 0.0, crouch: 0.0, stance: 0.03, claws: false, armed: false, slow: 1.0, walk: 1.6, run: 5.0 };

pub static CAST: LazyLock<Cast> = LazyLock::new(|| {
    let average = "universal-male-young-averagemuscle-averageweight";
    let ideal = "male-young-averagemuscle-averageweight-idealproportions";
    let body = [("caucasian-male-young", 1.0), (average, 0.55), ("universal-male-young-averagemuscle-minweight", 0.45), (ideal, 0.5)];
    let with = |face: &[(&'static str, f32)]| [&body, face].concat();
    let survivor = with(&[
        ("nose-hump-incr", 0.35), ("chin-width-incr", 0.25), ("l-cheek-bones-incr", 0.4), ("r-cheek-bones-incr", 0.35), ("eyebrows-trans-forward", 0.35),
        ("eyebrows-left-down", 0.25), ("eyebrows-right-down", 0.3), ("l-cheek-volume-decr", 0.35), ("r-cheek-volume-decr", 0.4), ("head-age-incr", 0.3),
    ]);
    let raider = with(&[
        ("nose-hump-incr", 0.8), ("nose-trans-out", 0.35), ("nose-scale-horiz-incr", 0.4), ("head-square", 0.5), ("chin-prominent-incr", 0.4), ("eyebrows-trans-forward", 0.8),
        ("eyebrows-left-down", 0.7), ("eyebrows-right-down", 0.6), ("eye-left-slit", 0.25), ("eye-right-slit", 0.2), ("l-cheek-volume-decr", 0.8), ("r-cheek-volume-decr", 0.7), ("head-age-incr", 0.7),
    ]);
    let mut c = Cast {
        survivor: Human::new("biped", &survivor, 1.78),
        raider: Human::new("biped", &raider, 1.78),
        heavy: Human::new("biped_heavy", &[
            ("african-male-young", 1.0), ("universal-male-young-maxmuscle-maxweight", 0.6), ("universal-male-young-maxmuscle-averageweight", 0.4), (ideal, 0.3),
            ("eyebrows-trans-forward", 0.6), ("eyebrows-left-down", 0.5), ("eyebrows-right-down", 0.5), ("nose-volume-incr", 0.4), ("chin-width-incr", 0.5), ("neck-scale-horiz-incr", 0.6), ("head-age-incr", 0.4),
        ], 1.92),
        mutant: Human::new(
            "mutant",
            &[
                ("caucasian-male-old", 1.0), ("universal-male-young-minmuscle-minweight", 0.75), ("universal-male-young-maxmuscle-averageweight", 0.4), ("male-young-minmuscle-minweight-uncommonproportions", 0.5),
                ("head-age-incr", 1.0), ("mouth-scale-horiz-incr", 0.7), ("forehead-trans-backward", 1.0), ("mouth-open", 1.0), ("mouth-retraction", 0.7), ("nose-compression", 1.0),
                ("l-cheek-volume-decr", 1.0), ("r-cheek-volume-decr", 1.0), ("eye-left-slit", 0.6), ("eyebrows-trans-forward", 1.0), ("head-triangular", 0.6),
            ],
            2.0,
        ),
    };
    let lumps = deformity(&c.mutant);
    c.mutant.grow(lumps);
    c.survivor.skeleton.clips = Animator::new(&c.survivor, CALM).clips();
    c.heavy.skeleton.clips = Animator::new(&c.heavy, Style { hunch: 6.0, stance: 0.06, armed: true, slow: 1.12, walk: 1.3, run: 3.9, ..CALM }).clips();
    c.mutant.skeleton.clips =
        Animator::new(&c.mutant, Style { hunch: 34.0, crouch: 0.1, stance: 0.07, claws: true, armed: false, slow: 1.0, walk: 1.5, run: 5.8 }).clips();
    c
});

/// One arm overgrown, a swollen shoulder and skull, the belly fallen in.
fn deformity(h: &Human) -> Vec<Lump> {
    let world = h.skeleton.world(&h.skeleton.bind());
    let at = |n: &str| Vec3::from(world[h.skeleton.find(n)].translation);
    let (upper, lower, hand) = (at("upper_arm_l"), at("lower_arm_l"), at("hand_l"));
    let (eye, chest, spine) = (h.eye(false), at("chest"), at("spine"));
    vec![
        Lump::Limb { a: upper, b: lower, r: 0.075, scale: 1.45 },
        Lump::Limb { a: lower, b: hand, r: 0.065, scale: 1.7 },
        Lump::Bump { at: upper + vec3(0.0, 0.05, 0.04), r: 0.17, push: vec3(-0.02, 0.05, 0.03) },
        Lump::Bump { at: chest + vec3(-0.03, 0.2, 0.12), r: 0.24, push: vec3(-0.01, 0.045, 0.07) },
        Lump::Bump { at: eye + vec3(-0.04, 0.08, 0.05), r: 0.085, push: vec3(-0.026, 0.02, 0.012) },
        Lump::Bump { at: eye + vec3(-0.025, -0.03, 0.01), r: 0.04, push: vec3(-0.008, -0.01, -0.006) },
        Lump::Bump { at: spine + vec3(0.0, 0.03, -0.12), r: 0.17, push: vec3(0.0, 0.0, 0.045) },
        Lump::Bump { at: at("neck") + vec3(-0.06, 0.02, -0.01), r: 0.08, push: vec3(-0.028, 0.0, -0.008) },
    ]
}

pub fn skeletons() -> Vec<Skeleton> {
    let mut arms = CAST.survivor.skeleton.clone();
    arms.name = "arms".into();
    arms.clips = Animator::new(&CAST.survivor, CALM).first_person();
    let mut all: Vec<Skeleton> = [&CAST.survivor, &CAST.heavy, &CAST.mutant].map(|h| h.skeleton.clone()).into();
    all.push(arms);
    all
}

const SYSTEM: &str = "makehuman_system";

/// A cloth, skin or hair texture of the MakeHuman pack.
fn file_mat(name: &str, base: &str, ops: &str, normal: Option<&str>, tint: [f32; 3], rough: f32, cutoff: f32) -> MatId {
    Mat::register(Mat {
        name: name.into(),
        base: Some(format!("file:{SYSTEM}/{base}#s1024{ops}")),
        normal: normal.map(|n| format!("file:{SYSTEM}/{n}#s1024")),
        tint,
        metallic: 0.0,
        rough,
        cutoff,
        double: cutoff > 0.0,
        ..Mat::default()
    })
}

struct Outfit<'a> {
    human: &'a Human,
    hidden: BTreeSet<usize>,
}

impl Outfit<'_> {
    /// Puts on a clothing item, thinned out to `triangles`.
    fn add(&mut self, b: &mut B, item: &str, mat: MatId, triangles: usize) {
        let (mesh, hidden) = self
            .human
            .wear(&format!("{SYSTEM}/{item}.mhclo"))
            .unwrap_or_else(|e| panic!("{item}: {e}"));
        self.hidden.extend(hidden);
        b.mat_id(mat);
        b.add_raw(simplify(&mesh, triangles));
    }

    /// Wears a garment that has its own texture.
    fn dress(&mut self, b: &mut B, item: &str, piece: &str, triangles: usize) {
        let (mesh, hidden) = self.human.wear(&format!("{SYSTEM}/clothes/{item}/{item}.mhclo")).unwrap_or_else(|e| panic!("{item}: {e}"));
        self.hidden.extend(hidden);
        b.mat_id(dress::material(piece));
        b.add_raw(simplify(&mesh, triangles));
    }

    fn brows(&mut self, b: &mut B, n: u32, tint: [f32; 3]) {
        let mat = file_mat(&format!("brow_{n}"), &format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}.png"), "#s256", None, tint, 0.8, 0.25);
        self.add(b, &format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}"), mat, 400);
        let mat = file_mat("lashes", "eyelashes/eyelashes01/eyelashes01.png", "#s256", None, [0.1; 3], 0.8, 0.25);
        self.add(b, "eyelashes/eyelashes01/eyelashes01", mat, 400);
    }

    fn skin(&self, b: &mut B, mat: MatId, triangles: usize) {
        let body = self.human.part("body", &self.hidden, &|_, _| true);
        b.mat_id(mat);
        b.add_raw(simplify(&body, triangles));
    }
}

pub fn skin_light() -> MatId {
    // Full size, the hands are close to the camera
    Mat::register(Mat {
        name: "skin_light".into(),
        base: Some(format!("file:{SYSTEM}/skins/young_caucasian_male/young_lightskinned_male_diffuse.png")),
        tint: [0.8, 0.74, 0.7],
        metallic: 0.0,
        rough: 0.55,
        ..Mat::default()
    })
}

pub fn shirt() -> MatId {
    suit(1, "suit_denim", "#d35", [0.85, 0.8, 0.72])
}

fn suit(n: u32, name: &str, ops: &str, tint: [f32; 3]) -> MatId {
    let base = format!("clothes/male_casualsuit0{n}/male_casualsuit0{n}");
    file_mat(name, &format!("{base}_diffuse.png"), ops, Some(&format!("{base}_normal.png")), tint, 0.92, 0.0)
}

fn boots(o: &mut Outfit<'_>, b: &mut B, n: u32, ops: &str, tint: [f32; 3]) {
    let mat = file_mat(&format!("shoes_{n}"), &format!("clothes/shoes0{n}/shoes0{n}_diffuse.png"), ops, None, tint, 0.75, 0.0);
    o.add(b, &format!("clothes/shoes0{n}/shoes0{n}"), mat, 1400);
}

fn hair(o: &mut Outfit<'_>, b: &mut B, n: u32, tint: [f32; 3]) {
    let mat = file_mat(&format!("hair_{n}"), &format!("hair/short0{n}/short0{n}_diffuse.png"), "", None, tint, 0.7, 0.35);
    o.add(b, &format!("hair/short0{n}/short0{n}"), mat, 1800);
}

fn eyes(o: &mut Outfit<'_>, b: &mut B, color: &str) {
    let mat = file_mat(&format!("eyes_{color}"), &format!("eyes/materials/{color}_eye.png"), "", None, [0.85; 3], 0.12, 0.5);
    o.add(b, "eyes/low-poly/low-poly", mat, 400);
}

/// Adds rigid gear in model space that follows a bone.
pub fn on_bone(b: &mut B, h: &Human, bone: &str, f: impl FnOnce(&mut B)) {
    b.bone(Some(h.skeleton.find(bone) as u32));
    f(b);
    b.bone(None);
}

pub fn build(b: &mut B, name: &str) -> bool {
    let mut outfit = |human: &'static Human, skeleton: usize| {
        b.skeleton = Some(skeleton);
        Outfit { human, hidden: BTreeSet::new() }
    };
    match name {
        "char_survivor" => {
            let mut o = outfit(&CAST.survivor, BIPED);
            o.dress(b, "male_casualsuit01", "suit_shirt", 6500);
            boots(&mut o, b, 1, "#d60", [0.3, 0.27, 0.24]);
            hair(&mut o, b, 2, [0.4, 0.33, 0.28]);
            eyes(&mut o, b, "brown");
            o.brows(b, 1, [0.5; 3]);
            o.skin(b, dress::material("skin_survivor"), 8000);
        }
        "char_scavenger" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_casualsuit05", "suit_jacket", 4600);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "grey");
            o.brows(b, 1, [0.35, 0.28, 0.24]);
            o.skin(b, dress::material("skin_raider"), 5500);
            dress::put(b, "hood", 4200);
            dress::put(b, "gloves", 1500);
            dress::put(b, "bag", 2600);
            dress::respirator(b, h);
            dress::bag_straps(b, h, 0.032);
            dress::belt(b, h, 0.045);
        }
        "char_scavenger_b" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_casualsuit02", "suit_wool", 4200);
            boots(&mut o, b, 1, "#d60", [0.3, 0.27, 0.24]);
            eyes(&mut o, b, "brown");
            o.brows(b, 1, [0.35, 0.28, 0.24]);
            o.skin(b, dress::material("skin_raider"), 6000);
            dress::put(b, "beanie", 3800);
            dress::put(b, "rig", 4200);
            dress::put(b, "gloves", 1500);
            dress::beard(b);
            dress::goggles(b, h);
            dress::belt(b, h, 0.022);
        }
        "char_scavenger_c" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_worksuit01", "suit_overall", 5000);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "ice");
            o.brows(b, 1, [0.35, 0.28, 0.24]);
            o.skin(b, dress::material("skin_raider"), 5500);
            dress::put(b, "knit_mask", 2600);
            dress::put(b, "wraps", 3600);
            dress::put_at(b, "bag", 2600, vec3(0.0, 0.0, -0.028));
            dress::put(b, "gloves", 1500);
            dress::bag_straps(b, h, 0.02);
            dress::belt(b, h, 0.03);
        }
        "char_scavenger_heavy" | "char_scavenger_heavy_b" => {
            let h = &CAST.heavy;
            let mut o = outfit(h, HEAVY);
            o.dress(b, "male_casualsuit05", "suit_jacket", 4200);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "brown");
            o.skin(b, dress::material("skin_heavy"), 5500);
            dress::put(b, "armor_heavy", 6200);
            if name.ends_with("_b") {
                o.brows(b, 1, [0.3; 3]);
                dress::respirator(b, h);
            } else {
                dress::put(b, "helmet_heavy", 4200);
            }
            dress::hoses(b, h);
            dress::rivets(b, h);
            dress::belt(b, h, 0.045);
        }
        "char_mutant" => {
            let h = &CAST.mutant;
            let mut o = outfit(h, MUTANT);
            // Rags: only the trousers' upper part
            let (mesh, _) = h.wear(&format!("{SYSTEM}/clothes/male_casualsuit01/male_casualsuit01.mhclo")).expect("checked by the survivor");
            let waist = h.skeleton.world(&h.skeleton.bind())[0].translation.y;
            b.mat_id(dress::material("suit_rags"));
            b.add_raw(simplify(&torn(&mesh, waist * 0.56, waist * 1.03), 2200));
            eyes(&mut o, b, "ice");
            o.skin(b, dress::material("skin_mutant"), 11000);
            dress::put(b, "growths", 3600);
            dress::fangs(b, h);
        }
        "arms_first_person" => arms(b),
        _ => return false,
    }
    true
}

/// Keeps the triangles between two heights, with a ragged edge.
fn torn(m: &MeshData, lo: f32, hi: f32) -> MeshData {
    let mut out = m.clone();
    out.idx.clear();
    for tri in m.idx.as_chunks::<3>().0 {
        let c = tri.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
        let rag = crate::noise::noise(c * 28.0, 256, 5) * 0.06;
        if c.y > lo + rag && c.y < hi && c.x.abs() < 0.32 {
            out.idx.extend(tri);
        }
    }
    out
}

fn arms(b: &mut B) {
    b.skeleton = Some(ARMS);
    let h = &CAST.survivor;
    let bone = |n: &str| h.skeleton.find(n);
    let bare: Vec<usize> = ["hand", "fingers_a", "fingers_b", "thumb", "lower_arm"]
        .iter()
        .flat_map(|n| [bone(&format!("{n}_l")), bone(&format!("{n}_r"))])
        .collect();
    let (sleeves, hidden) = h
        .wear(&format!("{SYSTEM}/clothes/male_casualsuit01/male_casualsuit01.mhclo"))
        .expect("checked by the survivor");
    b.mat_id(skin_light());
    b.add_raw(h.part("body", &hidden, &|_, i| bare.contains(&i)));
    let elbow = h.skeleton.world(&h.skeleton.bind())[bone("lower_arm_r")].translation.x;
    let mut cut = sleeves.clone();
    cut.idx.clear();
    for tri in sleeves.idx.as_chunks::<3>().0 {
        // Up to the middle of the upper arm
        if tri.iter().all(|&i| sleeves.pos[i as usize].x.abs() > elbow * 0.72 && sleeves.pos[i as usize].y > 0.9) {
            cut.idx.extend(tri);
        }
    }
    b.mat_id(shirt());
    b.add_raw(simplify(&cut, usize::MAX));
}
