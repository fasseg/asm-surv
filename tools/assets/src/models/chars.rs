//! Two-legged characters and the first person arms.

use std::collections::BTreeSet;
use std::sync::LazyLock;

use glam::{Vec3, vec3};

use crate::biped::{Animator, Style};
use crate::human::Human;
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::rig::Skeleton;
use crate::scan::simplify;

pub struct Cast {
    pub survivor: Human,
    pub heavy: Human,
    pub mutant: Human,
}

/// Skeleton indices, in the order of `skeletons`.
pub const BIPED: usize = 0;
const HEAVY: usize = 1;
const MUTANT: usize = 2;
const ARMS: usize = 3;
pub const COUNT: usize = 4;

const CALM: Style = Style { hunch: 0.0, crouch: 0.0, stance: 0.03, claws: false, slow: 1.0 };

pub static CAST: LazyLock<Cast> = LazyLock::new(|| {
    let average = "universal-male-young-averagemuscle-averageweight";
    let ideal = "male-young-averagemuscle-averageweight-idealproportions";
    let mut c = Cast {
        survivor: Human::new("biped", &[("caucasian-male-young", 1.0), (average, 0.55), ("universal-male-young-averagemuscle-minweight", 0.45), (ideal, 0.5)], 1.78),
        heavy: Human::new("biped_heavy", &[("african-male-young", 1.0), ("universal-male-young-maxmuscle-maxweight", 0.6), ("universal-male-young-maxmuscle-averageweight", 0.4), (ideal, 0.3)], 1.92),
        mutant: Human::new(
            "mutant",
            &[("caucasian-male-old", 1.0), ("universal-male-young-minmuscle-minweight", 0.75), ("universal-male-young-maxmuscle-averageweight", 0.4), ("male-young-minmuscle-minweight-uncommonproportions", 0.5), ("head-age-incr", 1.0), ("mouth-scale-horiz-incr", 0.7), ("forehead-trans-backward", 1.0)],
            2.0,
        ),
    };
    c.survivor.skeleton.clips = Animator::new(&c.survivor, CALM).clips();
    c.heavy.skeleton.clips = Animator::new(&c.heavy, Style { hunch: 6.0, stance: 0.06, slow: 1.12, ..CALM }).clips();
    c.mutant.skeleton.clips =
        Animator::new(&c.mutant, Style { hunch: 34.0, crouch: 0.13, stance: 0.07, claws: true, slow: 1.05 }).clips();
    c
});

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

    fn skin(&self, b: &mut B, mat: MatId, triangles: usize) {
        let body = self.human.part("body", &self.hidden, &|_, _| true);
        b.mat_id(mat);
        b.add_raw(simplify(&body, triangles));
    }
}

fn skin_mat(name: &str, file: &str, ops: &str, tint: [f32; 3], rough: f32) -> MatId {
    file_mat(name, &format!("skins/{file}"), ops, None, tint, rough, 0.0)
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
    match name {
        "char_survivor" => {
            let h = &CAST.survivor;
            b.skeleton = Some(BIPED);
            let mut o = Outfit { human: h, hidden: BTreeSet::new() };
            o.add(b, "clothes/male_casualsuit01/male_casualsuit01", shirt(), 5200);
            boots(&mut o, b, 1, "#d30", [0.5, 0.45, 0.4]);
            hair(&mut o, b, 2, [0.55, 0.45, 0.38]);
            eyes(&mut o, b, "brown");
            o.skin(b, skin_light(), 7000);
        }
        "char_scavenger" => {
            let h = &CAST.survivor;
            b.skeleton = Some(BIPED);
            let mut o = Outfit { human: h, hidden: BTreeSet::new() };
            o.add(b, "clothes/male_casualsuit05/male_casualsuit05", suit(5, "suit_jacket", "#d45", [0.75, 0.68, 0.55]), 5200);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "grey");
            o.skin(b, skin_mat("skin_worn", "middleage_caucasian_male/middleage_lightskinned_male_diffuse.png", "#d15", [0.66, 0.58, 0.52], 0.6), 6500);
            super::wear::scavenger_gear(b, h);
        }
        "char_scavenger_heavy" => {
            let h = &CAST.heavy;
            b.skeleton = Some(HEAVY);
            let mut o = Outfit { human: h, hidden: BTreeSet::new() };
            o.add(b, "clothes/male_casualsuit05/male_casualsuit05", suit(5, "suit_jacket", "#d45", [0.75, 0.68, 0.55]), 5200);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            o.skin(b, skin_mat("skin_dark", "middleage_african_male/middleage_darkskinned_male_diffuse.png", "", [0.85; 3], 0.55), 6000);
            super::wear::heavy_gear(b, h);
        }
        "char_mutant" => {
            let h = &CAST.mutant;
            b.skeleton = Some(MUTANT);
            let mut o = Outfit { human: h, hidden: BTreeSet::new() };
            let trousers = suit(1, "suit_denim", "#d35", [0.85, 0.8, 0.72]);
            // Rags: only the trousers' upper part
            let (mesh, _) = h.wear(&format!("{SYSTEM}/clothes/male_casualsuit01/male_casualsuit01.mhclo")).expect("checked by the survivor");
            let waist = h.skeleton.world(&h.skeleton.bind())[0].translation.y;
            b.mat_id(trousers);
            b.add_raw(simplify(&torn(&mesh, waist * 0.56, waist * 1.03), 2200));
            eyes(&mut o, b, "ice");
            o.skin(b, skin_mat("skin_mutant", "old_caucasian_male/old_lightskinned_male_diffuse.png", "#d62", [0.3, 0.32, 0.25], 0.5), 10000);
            growths(b, h);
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

/// Bone spurs and boils
fn growths(b: &mut B, h: &Human) {
    let s = &h.skeleton;
    let world = s.world(&s.bind());
    let body = h.part("body", &BTreeSet::new(), &|_, _| true);
    let surface = |from: Vec3, dir: Vec3| {
        (0..body.pos.len())
            .filter(|&i| body.pos[i].distance(from) < 0.2)
            .max_by(|&i, &j| {
                let score = |i: usize| (body.pos[i] - from).dot(dir) - (body.pos[i] - from).reject_from(dir).length() * 2.5;
                score(i).total_cmp(&score(j))
            })
            .map(|i| (body.pos[i], body.nrm[i]))
            .expect("not empty")
    };
    let at = |bone: &str| Vec3::from(world[s.find(bone)].translation);
    for (bone, along) in [
        ("spine", 0.0), ("spine", 0.08), ("chest", 0.0), ("chest", 0.08), ("chest", 0.15), ("chest", 0.22), ("neck", 0.02),
    ] {
        let (p, n) = surface(at(bone) + Vec3::Y * along, Vec3::Z);
        let l = b.rng.range(0.045, 0.085);
        on_bone(b, h, bone, |b| {
            b.mat("bone").cable(&[p - n * 0.01, p + n * l * 0.5 + Vec3::Y * 0.012, p + n * l - Vec3::Y * 0.01], 0.008, 6);
            b.mat("bone").cyl(p - n * 0.012, p + n * l * 0.9, 0.015, 0.002, 7);
        });
    }
    for (bone, dir, r) in [("upper_arm_l", vec3(-1.0, 0.5, 0.2), 0.03), ("shoulder_l", vec3(-0.3, 1.0, 0.3), 0.04), ("chest", vec3(0.7, 0.2, 0.9), 0.045), ("upper_leg_r", vec3(1.0, 0.0, -0.4), 0.035)] {
        let dir = dir.normalize();
        for k in 0..4 {
            let j = b.rng.dir() * 0.05;
            let (p, _) = surface(at(bone) + j - Vec3::Y * 0.05, dir);
            let r = r * b.rng.range(0.4, 0.9) / (1.0 + k as f32 * 0.2);
            on_bone(b, h, bone, |b| {
                b.mat("boil").sphere(p, Vec3::splat(r), 10);
            });
        }
    }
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
