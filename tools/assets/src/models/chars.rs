//! Two-legged characters.

use std::collections::BTreeSet;
use std::sync::LazyLock;

use glam::{Vec3, vec3};

use crate::biped::{Animator, Style};
use crate::fur::{self, Tuft};
use super::dress;
use crate::human::{FINGERS, Human, Lump};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::noise::Rng;
use crate::rig::Skeleton;
use crate::scan::{simplify, simplify_by};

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
pub const ARMS: usize = 3;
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
    let mut all: Vec<Skeleton> = [&CAST.survivor, &CAST.heavy, &CAST.mutant].map(|h| h.skeleton.clone()).into();
    let arms = super::arms::skeleton();
    let holds = super::arms::body_clips(&arms, &all[BIPED]);
    all[BIPED].clips.extend(holds);
    all.push(arms);
    all
}

const SYSTEM: &str = "makehuman_system";

/// A cloth, skin or hair texture of the MakeHuman pack.
fn file_mat(name: &str, base: &str, ops: &str, tint: [f32; 3], rough: f32, cutoff: f32) -> Mat {
    Mat {
        name: name.into(),
        base: Some(format!("file:{SYSTEM}/{base}#s1024{ops}")),
        tint,
        metallic: 0.0,
        rough,
        cutoff,
        double: cutoff > 0.0,
        ..Mat::default()
    }
}

/// The same with relief and shine read from the colours, see `texgen::relief`.
fn live_mat(kind: &str, name: &str, base: &str, ops: &str, tint: [f32; 3], cutoff: f32) -> Mat {
    let map = |m: &str| Some(format!("relief:{kind}:{SYSTEM}/{base}:{m}"));
    Mat { normal: map("nor").filter(|_| kind != "eye"), mr: map("mr"), ..file_mat(name, base, ops, tint, 1.0, cutoff) }
}

/// Mean of the painted hair, its tint makes the colour.
const HAIR_GREY: f32 = 0.35;
const HAIR_OPS: &str = "#h.35,.35,.35";

fn hair_tint(color: [f32; 3]) -> [f32; 3] {
    color.map(|c| c / HAIR_GREY)
}

fn plain_mat(name: &str, tint: [f32; 3], rough: f32) -> MatId {
    Mat::register(Mat { name: name.into(), tint, metallic: 0.0, rough, ..Mat::default() })
}

struct Outfit<'a> {
    human: &'a Human,
    hidden: BTreeSet<usize>,
    teeth: bool,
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

    /// The survivor's shirt or jeans, which are one mesh.
    fn suit(&mut self, b: &mut B, jeans: bool) {
        let (mesh, hidden) = self.human.wear(&format!("{SYSTEM}/clothes/male_casualsuit01/male_casualsuit01.mhclo")).unwrap_or_else(|e| panic!("suit: {e}"));
        self.hidden.extend(hidden);
        let mut m = simplify(&mesh, 6500);
        let waist = self.human.skeleton.bones[0].pos.y + 0.03;
        let legs = |t: &[u32; 3]| {
            let c = t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0;
            c.y < waist && t.iter().all(|&i| !self.arm(&m.skin[i as usize]))
        };
        let idx: Vec<u32> = m.idx.as_chunks::<3>().0.iter().filter(|t| legs(t) == jeans).flatten().copied().collect();
        // Only what is left
        let mut place = vec![u32::MAX; m.pos.len()];
        let mut used = Vec::new();
        m.idx = idx
            .iter()
            .map(|&i| {
                if place[i as usize] == u32::MAX {
                    place[i as usize] = used.len() as u32;
                    used.push(i as usize);
                }
                place[i as usize]
            })
            .collect();
        m = MeshData {
            pos: used.iter().map(|&i| m.pos[i]).collect(),
            nrm: used.iter().map(|&i| m.nrm[i]).collect(),
            uv: used.iter().map(|&i| m.uv[i]).collect(),
            skin: used.iter().map(|&i| m.skin[i]).collect(),
            idx: m.idx,
            ..MeshData::default()
        };
        b.mat_id(dress::material("suit_shirt"));
        b.add_raw(m);
    }

    /// Whether an arm moves this vertex most.
    fn arm(&self, s: &cooker::scene::Skin) -> bool {
        let name = &self.human.skeleton.bones[s.bones[0] as usize].name;
        ["upper_arm", "lower_arm", "twist", "hand"].iter().chain(&FINGERS).any(|n| name.starts_with(n))
    }

    fn brows(&mut self, b: &mut B, n: u32, color: [f32; 3]) {
        let [r, g, _] = color.map(|c| (c * 1000.0) as u32);
        let base = format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}.png");
        let mat = live_mat("hair", &format!("brow_{n}_{r}_{g}"), &base, HAIR_OPS, hair_tint(color), 0.34);
        self.add(b, &format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}"), Mat::register(mat), 400);
        let mat = live_mat("hair", "lashes", "eyelashes/eyelashes01/eyelashes01.png", HAIR_OPS, hair_tint([0.012, 0.009, 0.007]), 0.4);
        self.add(b, "eyelashes/eyelashes01/eyelashes01", Mat::register(mat), 400);
    }

    /// Face and hands lose the fewest triangles.
    fn skin(&mut self, b: &mut B, mat: MatId, triangles: usize) {
        let (lining, inside) = self.human.mouth(!self.teeth);
        self.hidden.extend(inside);
        let body = self.human.part("body", &self.hidden, &|_, _| true);
        let (eye, wrist) = (self.human.eye(true), self.human.hand(true).wrist);
        let weight = |p: Vec3| {
            let face = p.y > eye.y - 0.13 && p.z < eye.z + 0.075;
            let hand = p.x.abs() > wrist.x.abs() - 0.02 && (p.y - wrist.y).abs() < 0.25;
            if face { 5.0 } else if hand { 3.0 } else { 1.0 }
        };
        b.mat_id(mat);
        b.add_raw(simplify_by(&body, triangles, &weight));
        // Dark, as no light finds its way in
        b.mat_id(plain_mat("mouth", [0.05, 0.011, 0.01], 0.9));
        b.add_raw(simplify(&lining, 500));
    }

    /// Both rows of teeth and the tongue, the lower ones follow the jaw.
    fn teeth(&mut self, b: &mut B) {
        self.teeth = true;
        let mut piece = |item: &str, mat: MatId, size: Vec3, triangles: usize| {
            let (mut m, _) = self.human.wear(&format!("{SYSTEM}/{item}.mhclo")).unwrap_or_else(|e| panic!("{item}: {e}"));
            // Shrunk towards the throat, they would stick out of the lips and fill the open mouth
            let root = m.pos.iter().fold(vec3(0.0, f32::INFINITY, f32::NEG_INFINITY), |r, p| vec3(0.0, r.y.min(p.y), r.z.max(p.z)));
            m.pos.iter_mut().for_each(|p| *p = root + (*p - root) * size);
            b.mat_id(mat);
            b.add_raw(simplify(&m, triangles));
        };
        let mat = Mat::register(file_mat("human_teeth", "teeth/teeth_base/teeth.png", "#s512", [0.62, 0.56, 0.48], 0.3, 0.0));
        piece("teeth/teeth_base/teeth_base", mat, vec3(0.94, 1.0, 0.97), 1400);
        let mat = Mat::register(file_mat("human_tongue", "tongue/tongue01/tongue01_diffuse.png", "#s256", [0.3, 0.17, 0.16], 0.65, 0.0));
        piece("tongue/tongue01/tongue01", mat, vec3(0.78, 0.55, 0.8), 300);
    }
}

fn boots(o: &mut Outfit<'_>, b: &mut B, n: u32, ops: &str, tint: [f32; 3]) {
    let mat = Mat {
        normal: Some(format!("file:{SYSTEM}/clothes/shoes0{n}/shoes0{n}_normal.png#s1024")),
        ..live_mat("leather", &format!("shoes_{n}"), &format!("clothes/shoes0{n}/shoes0{n}_diffuse.png"), ops, tint, 0.0)
    };
    o.add(b, &format!("clothes/shoes0{n}/shoes0{n}"), Mat::register(mat), 1400);
}

fn hair(o: &mut Outfit<'_>, b: &mut B, n: u32, color: [f32; 3]) {
    let mat = live_mat("hair", &format!("hair_{n}"), &format!("hair/short0{n}/short0{n}_diffuse.png"), HAIR_OPS, hair_tint(color), 0.35);
    let (mut mesh, hidden) = o.human.wear(&format!("{SYSTEM}/hair/short0{n}/short0{n}.mhclo")).unwrap_or_else(|e| panic!("hair {n}: {e}"));
    o.hidden.extend(hidden);
    // A little off the scalp, which the thinned out mesh would cut
    let centre = (o.human.eye(false) + o.human.eye(true)) * 0.5 + vec3(0.0, 0.02, 0.09);
    mesh.pos.iter_mut().for_each(|p| *p += (*p - centre).normalize_or_zero() * 0.005);
    o.human.still(&mut mesh);
    b.mat_id(Mat::register(mat));
    b.add_raw(simplify(&mesh, 2200));
    // Loose locks break up the outline. They grow away from the crown and only where hair is drawn.
    let picture = crate::tex::read_image(&crate::tex::download(&format!("{SYSTEM}/hair/short0{n}/short0{n}_diffuse.png"))).unwrap_or_else(|e| panic!("hair {n}: {e}"));
    let drawn = |i: u32| {
        let at = |v: f32, size: u32| ((v.rem_euclid(1.0) * size as f32) as u32).min(size - 1);
        let uv = mesh.uv[i as usize];
        picture.pixels[((at(uv.y, picture.height) * picture.width + at(uv.x, picture.width)) * 4 + 3) as usize] > 170
    };
    let idx = mesh.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().filter(|&&i| drawn(i)).count() > 1).flatten().copied().collect();
    let scalp = MeshData { idx, ..mesh.clone() };
    let crown = centre + vec3(0.012, 0.11, 0.055);
    let flow = |p: Vec3, n: Vec3| (p - crown).reject_from(n).normalize_or(Vec3::NEG_Y);
    let lock = |p: Vec3, _: Vec3| {
        let tone = 1.25 + 0.4 * crate::noise::noise(p * 70.0, 0, 61);
        let length = if p.z < o.human.eye(true).z + 0.03 { 0.023 } else { 0.032 };
        (p.y < crown.y - 0.025).then(|| Tuft { length, width: 0.013, lift: 17.0, density: 9000.0, color: Vec3::splat(HAIR_GREY * tone) })
    };
    let (locks, _) = fur::cards(&scalp, &flow, &mut Rng::from_name("hair"), 700, &lock);
    let base = Some("body:cards_hair:base".into());
    b.mat_id(Mat::register(Mat { name: format!("hair_locks_{n}"), base, tint: hair_tint(color), metallic: 0.0, rough: 0.52, cutoff: 0.4, ..Mat::default() }));
    b.add_raw(locks);
}

fn eyes(o: &mut Outfit<'_>, b: &mut B, color: &str, triangles: usize) {
    let mat = live_mat("eye", &format!("eyes_{color}"), &format!("eyes/materials/{color}_eye.png"), if color == "brown" { "#i2.6#d40" } else { "" }, [0.95; 3], 0.0);
    let (mut m, _) = o.human.wear(&format!("{SYSTEM}/eyes/high-poly/high-poly.mhclo")).unwrap_or_else(|e| panic!("eyes: {e}"));
    // The clear shell in front can't be drawn, its curve lives on in the normals of the iris
    let clear = |i: u32| m.uv[i as usize].x > 0.87 && m.uv[i as usize].y > 0.87;
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().all(|&i| clear(i))).flatten().copied().collect();
    let centres = [false, true].map(|right| o.human.eye(right));
    for (p, n) in m.pos.iter().zip(&mut m.nrm) {
        let d = *p - centres[(p.distance(centres[1]) < p.distance(centres[0])) as usize];
        let flat = vec3(d.x, d.y, 0.0) / 0.0078;
        let bulge = vec3(flat.x, flat.y, -(1.0 - flat.length_squared()).max(0.05).sqrt());
        *n = n.lerp(bulge, ((0.0068 - d.truncate().length()) / 0.0012).clamp(0.0, 1.0)).normalize_or(*n);
    }
    b.mat_id(Mat::register(mat));
    b.add_raw(simplify(&m, triangles));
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
        Outfit { human, hidden: BTreeSet::new(), teeth: false }
    };
    match name {
        "char_survivor" => {
            let mut o = outfit(&CAST.survivor, BIPED);
            o.suit(b, false);
            boots(&mut o, b, 1, "#d60", [0.3, 0.27, 0.24]);
            hair(&mut o, b, 2, [0.06, 0.038, 0.023]);
            eyes(&mut o, b, "brown", 1100);
            o.brows(b, 1, [0.06, 0.038, 0.023]);
            o.teeth(b);
            o.skin(b, dress::material("skin_survivor"), 14000);
        }
        // Drawn only as long as nothing else covers the legs
        "wear_jeans" => outfit(&CAST.survivor, BIPED).suit(b, true),
        "char_scavenger" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_casualsuit05", "suit_jacket", 4600);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "grey", 500);
            o.brows(b, 1, [0.04, 0.028, 0.019]);
            o.skin(b, dress::material("skin_raider"), 5500);
            dress::put(b, "hood", 4200);
            dress::put(b, "gloves", 1200);
            dress::put(b, "bag", 2600);
            dress::respirator(b, h);
            dress::bag_straps(b, h, 0.032);
            dress::belt(b, h, 0.045);
        }
        "char_scavenger_b" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_casualsuit02", "suit_wool", 4000);
            boots(&mut o, b, 1, "#d60", [0.3, 0.27, 0.24]);
            eyes(&mut o, b, "brown", 500);
            o.brows(b, 1, [0.04, 0.028, 0.019]);
            o.skin(b, dress::material("skin_raider"), 5200);
            dress::put(b, "beanie", 2400);
            dress::put(b, "rig", 3000);
            dress::put(b, "gloves", 1200);
            dress::beard(b);
            dress::goggles(b, h);
            dress::belt(b, h, 0.022);
        }
        "char_scavenger_c" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_worksuit01", "suit_overall", 5000);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "ice", 500);
            o.brows(b, 1, [0.04, 0.028, 0.019]);
            o.skin(b, dress::material("skin_raider"), 5500);
            dress::put(b, "knit_mask", 2600);
            dress::put(b, "wraps", 3600);
            dress::put_at(b, "bag", 2600, vec3(0.0, 0.0, -0.028));
            dress::put(b, "gloves", 1200);
            dress::bag_straps(b, h, 0.02);
            dress::belt(b, h, 0.03);
        }
        "char_scavenger_heavy" | "char_scavenger_heavy_b" => {
            let h = &CAST.heavy;
            let mut o = outfit(h, HEAVY);
            o.dress(b, "male_casualsuit05", "suit_jacket", 4200);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "brown", 500);
            o.skin(b, dress::material("skin_heavy"), 5500);
            dress::put(b, "armor_heavy", 6200);
            if name.ends_with("_b") {
                o.brows(b, 1, [0.02, 0.015, 0.012]);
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
            eyes(&mut o, b, "ice", 500);
            o.skin(b, dress::material("skin_mutant"), 11000);
            dress::put(b, "growths", 3600);
            dress::fangs(b, h);
        }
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
