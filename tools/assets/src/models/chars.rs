//! Two-legged characters.

use std::collections::BTreeSet;
use std::sync::{LazyLock, OnceLock};

use glam::{Vec2, Vec3, vec2, vec3};

use crate::strand;
use crate::biped::Style;
use crate::body;
use crate::made::has as made;
use crate::moves;
use super::{dress, hairline};
use crate::human::{FACE, Human, Lump};
use cooker::scene::Paint;

use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::rig::Skeleton;
use crate::scan::{simplify, simplify_by};

pub struct Cast {
    pub survivor: Human,
    /// The survivor's body with another face, on the same skeleton
    pub raider: Human,
    pub heavy: Human,
    pub mutant: Human,
    /// Players: the faces on the survivor's body and on hers
    pub men: Vec<Human>,
    pub women: Vec<Human>,
}

impl Cast {
    pub fn woman(&self) -> &Human {
        &self.women[0]
    }
}

/// Skeleton indices, in the order of `skeletons`.
pub const BIPED: usize = 0;
const HEAVY: usize = 1;
const MUTANT: usize = 2;
pub const ARMS: usize = 3;
pub const WOMAN: usize = 4;
pub const COUNT: usize = 5;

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
    let man = Human::new("biped", &survivor, 1.78);
    // What makes the survivor's face goes, another one comes
    let instead = |face: &[(&'static str, f32)]| man.with_face(&survivor[body.len()..].iter().map(|&(n, v)| (n, -v)).chain(face.iter().copied()).collect::<Vec<_>>());
    let both = |name: [&'static str; 2], v: f32| name.map(|n| (n, v));
    let men = vec![
        man.clone(),
        instead(&[
            &[("caucasian-male-young", -0.85), ("asian-male-young", 0.85), ("head-round", 0.5), ("nose-scale-horiz-incr", 0.2), ("mouth-lowerlip-volume-incr", 0.25), ("head-age-incr", 0.55)][..],
            &both(["l-cheek-volume-incr", "r-cheek-volume-incr"], 0.25),
            &both(["l-eye-epicanthus-in", "r-eye-epicanthus-in"], 0.6),
        ].concat()),
        instead(&[
            &[("caucasian-male-young", -0.9), ("african-male-young", 0.9), ("head-rectangular", 0.5), ("nose-volume-incr", 0.2), ("chin-width-incr", 0.4), ("chin-prominent-incr", 0.3), ("mouth-lowerlip-volume-incr", 0.3), ("mouth-upperlip-volume-incr", 0.3), ("head-age-incr", 0.2)][..],
            &both(["l-cheek-bones-incr", "r-cheek-bones-incr"], 0.5),
        ].concat()),
        instead(&[
            &[("caucasian-male-young", -0.6), ("caucasian-male-old", 0.6), ("head-age-incr", 0.9), ("head-oval", 0.4), ("nose-hump-incr", 0.5), ("nose-point-down", 0.4), ("nose-width2-incr", 0.4), ("chin-cleft-incr", 0.5), ("eyebrows-trans-forward", 0.25), ("eyebrows-angle-down", 0.3), ("mouth-laugh-lines-in", 0.6), ("mouth-upperlip-volume-decr", 0.5)][..],
            &both(["l-eye-bag-incr", "r-eye-bag-incr"], 0.6),
            &both(["l-cheek-volume-decr", "r-cheek-volume-decr"], 0.5),
            &both(["l-eye-corner2-down", "r-eye-corner2-down"], 0.5),
        ].concat()),
    ];
    let hers = [
        ("caucasian-female-young", 1.0), ("universal-female-young-averagemuscle-averageweight", 0.6), ("universal-female-young-averagemuscle-minweight", 0.4),
        ("female-young-averagemuscle-averageweight-idealproportions", 0.4),
    ];
    let woman_face = [("head-oval", 0.4), ("l-cheek-bones-incr", 0.35), ("r-cheek-bones-incr", 0.35), ("nose-hump-incr", 0.15), ("head-age-incr", 0.15), ("mouth-lowerlip-volume-incr", 0.2)];
    let woman = Human::new("biped_woman", &[&hers[..], &woman_face[..]].concat(), 1.68);
    let instead = |face: &[(&'static str, f32)]| woman.with_face(&woman_face.iter().map(|&(n, v)| (n, -v)).chain(face.iter().copied()).collect::<Vec<_>>());
    let women = vec![
        woman.clone(),
        instead(&[
            &[("caucasian-female-young", -0.85), ("asian-female-young", 0.85), ("head-round", 0.45), ("chin-height-decr", 0.3), ("mouth-scale-horiz-decr", 0.25), ("mouth-upperlip-volume-incr", 0.2)][..],
            &both(["l-eye-epicanthus-in", "r-eye-epicanthus-in"], 0.5),
            &both(["l-cheek-volume-incr", "r-cheek-volume-incr"], 0.3),
        ].concat()),
        instead(&[
            &[("caucasian-female-young", -0.9), ("african-female-young", 0.9), ("head-diamond", 0.4), ("mouth-lowerlip-volume-incr", 0.35), ("mouth-upperlip-volume-incr", 0.3), ("eyebrows-angle-up", 0.3)][..],
            &both(["l-cheek-bones-incr", "r-cheek-bones-incr"], 0.5),
            &both(["l-eye-corner2-up", "r-eye-corner2-up"], 0.4),
        ].concat()),
        instead(&[
            &[("head-age-incr", 0.9), ("head-rectangular", 0.35), ("nose-hump-incr", 0.4), ("nose-point-down", 0.25), ("chin-width-incr", 0.3), ("mouth-laugh-lines-in", 0.6), ("mouth-upperlip-volume-decr", 0.4), ("eyebrows-angle-down", 0.3)][..],
            &both(["l-eye-bag-incr", "r-eye-bag-incr"], 0.5),
            &both(["l-cheek-volume-decr", "r-cheek-volume-decr"], 0.4),
            &both(["l-eye-corner2-down", "r-eye-corner2-down"], 0.35),
        ].concat()),
    ];
    let mut c = Cast {
        men,
        women,
        survivor: man,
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
    c.survivor.skeleton.clips = moves::clips(&c.survivor, CALM, moves::Cast::Person);
    c.women[0].skeleton.clips = moves::clips(&c.women[0], CALM, moves::Cast::Person);
    c.heavy.skeleton.clips = moves::clips(&c.heavy, Style { hunch: 6.0, stance: 0.06, armed: true, slow: 1.12, walk: 1.3, run: 3.9, ..CALM }, moves::Cast::Heavy);
    c.mutant.skeleton.clips =
        moves::clips(&c.mutant, Style { hunch: 34.0, crouch: 0.1, stance: 0.07, claws: true, armed: false, slow: 1.0, walk: 1.5, run: 5.8 }, moves::Cast::Mutant);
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
    let mut woman = CAST.woman().skeleton.clone();
    // Her hands are smaller
    woman.clips.extend(super::arms::body_clips(&super::arms::holds(CAST.woman()), &woman));
    all.extend([arms, woman]);
    all
}

const SYSTEM: &str = "makehuman_system";
const HIS_SUIT: &str = "male_casualsuit01";
const HER_SUIT: &str = "female_casualsuit01";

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

/// Some of the triangles with their vertices.
fn only(m: &MeshData, keep: impl Fn(&[u32; 3]) -> bool) -> MeshData {
    let mut place = vec![u32::MAX; m.pos.len()];
    let mut used = Vec::new();
    let idx = m.idx.as_chunks::<3>().0.iter().filter(|t| keep(t)).flatten().map(|&i| {
        if place[i as usize] == u32::MAX {
            place[i as usize] = used.len() as u32;
            used.push(i as usize);
        }
        place[i as usize]
    });
    let idx = idx.collect();
    MeshData {
        pos: used.iter().map(|&i| m.pos[i]).collect(),
        nrm: used.iter().map(|&i| m.nrm[i]).collect(),
        uv: used.iter().map(|&i| m.uv[i]).collect(),
        skin: used.iter().map(|&i| m.skin[i]).collect(),
        idx,
        ..MeshData::default()
    }
}

struct Outfit<'a> {
    human: &'a Human,
    hidden: BTreeSet<usize>,
    teeth: bool,
    /// What may cover the scalp.
    hair: &'a [MeshData],
    /// Shirt or jeans.
    cloth: Vec<MeshData>,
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

    /// Shirt or jeans of an outfit that has both.
    fn suit(&mut self, b: &mut B, item: &str, jeans: bool, mat: MatId) {
        let (mesh, hidden) = self.human.wear(&format!("{SYSTEM}/clothes/{item}/{item}.mhclo")).unwrap_or_else(|e| panic!("{item}: {e}"));
        self.hidden.extend(hidden);
        let m = simplify(&mesh, 6500);
        // Every piece of cloth is an island of its own
        let mut island: Vec<u32> = (0..m.pos.len() as u32).collect();
        fn root(of: &mut [u32], mut i: u32) -> u32 {
            while of[i as usize] != i {
                of[i as usize] = of[of[i as usize] as usize];
                i = of[i as usize];
            }
            i
        }
        for t in m.idx.as_chunks::<3>().0 {
            for k in 1..3 {
                let (a, b) = (root(&mut island, t[0]), root(&mut island, t[k]));
                island[a as usize] = b;
            }
        }
        let waist = self.human.skeleton.bones[0].pos.y;
        let mut top = vec![f32::NEG_INFINITY; m.pos.len()];
        let mut low = vec![f32::INFINITY; m.pos.len()];
        let of: Vec<usize> = (0..m.pos.len() as u32).map(|i| root(&mut island, i) as usize).collect();
        for (p, &i) in m.pos.iter().zip(&of) {
            (low[i], top[i]) = (low[i].min(p.y), top[i].max(p.y));
        }
        b.mat_id(mat);
        let m = only(&m, |t| {
            let i = of[t[0] as usize];
            ((low[i] + top[i]) * 0.5 < waist + 0.02) == jeans
        });
        self.cloth.push(m.clone());
        b.add_raw(m);
    }

    fn brows(&mut self, b: &mut B, n: u32, color: [f32; 3]) {
        let [r, g, _] = color.map(|c| (c * 1000.0) as u32);
        let base = format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}.png");
        // Skin shows between the hairs, which are too fine for the texture
        let thin = std::array::from_fn(|i| color[i] * 0.8 + [0.15, 0.09, 0.062][i]);
        let mat = file_mat(&format!("brow_{n}_{r}_{g}"), &base, &format!("{HAIR_OPS}#c65"), hair_tint(thin), 0.8, 0.45);
        self.add(b, &format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}"), Mat::register(mat), 400);
        let mat = live_mat("hair", "lashes", "eyelashes/eyelashes01/eyelashes01.png", HAIR_OPS, hair_tint([0.012, 0.009, 0.007]), 0.4);
        self.add(b, "eyelashes/eyelashes01/eyelashes01", Mat::register(mat), 400);
    }

    fn skin(&mut self, b: &mut B, mat: MatId, triangles: usize) {
        self.skin_with(b, mat, None, triangles);
    }

    /// More triangles stay on face and hands than elsewhere.
    fn close(&self) -> impl Fn(Vec3) -> f32 + use<> {
        let (eye, wrist) = (self.human.eye(true), self.human.hand(true).wrist);
        move |p: Vec3| {
            let face = p.y > eye.y - 0.13 && p.z < eye.z + 0.075;
            let hand = p.x.abs() > wrist.x.abs() - 0.02 && (p.y - wrist.y).abs() < 0.25;
            if face { 5.0 } else if hand { 3.0 } else { 1.0 }
        }
    }

    /// Head and body of a fine skin, each side thinned out on its own with the seam's points kept: the head has
    /// its own share for a close look, the body what it had of `triangles` when the head was thinned out with it.
    fn halves(&self, skin: &MeshData, triangles: usize) -> (MeshData, MeshData) {
        let weight = self.close();
        let (above, below) = crate::human::split_head(skin);
        // Most stay around the eyes, where the skin is thin and folded, then on the face
        let (eye, other) = (self.human.eye(true), self.human.eye(false));
        let fine = crate::human::thin_side(&above, &below, HEAD_TRIANGLES - 2 * NECK_SIDES, &|p| if p.distance(eye).min(p.distance(other)) < 0.024 { 4.0 } else if weight(p) > 1.0 { 2.0 } else { 1.0 });
        let below = crate::human::thin_side(&below, &above, triangles * BODY_SHARE / 100, &weight);
        (fine, below)
    }

    /// Face and hands lose the fewest triangles. With `head` the skin above the neck seam is a part of its own.
    fn skin_with(&mut self, b: &mut B, mat: MatId, head: Option<MatId>, triangles: usize) {
        let (lining, inside) = self.mouth();
        self.hidden.extend(inside);
        let mut body = if head.is_some() { self.human.skin_fine(&self.hidden) } else { self.human.part("body", &self.hidden, &|_, _| true) };
        if !self.hair.is_empty() {
            hairline::sink(self.human, &mut body, self.hair);
        }
        self.cloth.iter().for_each(|m| hairline::sink_under(&mut body, m));
        let weight = self.close();
        let body = if let Some(head) = head {
            let (mut fine, below) = self.halves(&body, triangles);
            crate::human::neck_skirt(&mut fine, &below);
            lower_lids(self.human, &mut fine, lid_rest(self.human));
            b.mat_id(head);
            b.add_raw(fine);
            below
        } else {
            simplify_by(&body, triangles, &weight)
        };
        b.mat_id(mat);
        b.add_raw(body);
        // Dark, as no light finds its way in
        b.mat_id(plain_mat("mouth", [0.05, 0.011, 0.01], 0.9));
        b.add_raw(lining);
    }

    /// The dark of the mouth and the vertices of the skin it stands for.
    fn mouth(&self) -> (MeshData, BTreeSet<usize>) {
        if self.teeth {
            return self.human.mouth_bag();
        }
        let (lining, inside) = self.human.mouth(true);
        (simplify(&lining, 500), inside)
    }

    /// Only our head, down into the collar of a made body that ends at the neck (`body::headless`).
    fn head(&mut self, b: &mut B, mat: MatId, triangles: usize) {
        let (lining, inside) = self.human.mouth(!self.teeth);
        self.hidden.extend(inside);
        let seam = body::Seam::neck(self.human);
        let bones: Vec<usize> = FACE.iter().chain(&["neck"]).map(|n| self.human.skeleton.find(n)).collect();
        let head = self.human.part("body", &self.hidden, &|p, bone| bones.contains(&bone) && seam.beyond(p) > -body::LAP);
        b.mat_id(mat);
        b.add_raw(simplify(&head, triangles));
        b.mat_id(plain_mat("mouth", [0.05, 0.011, 0.01], 0.9));
        b.add_raw(simplify(&lining, 300));
    }

    /// Only what a made body leaves to us (`body::clothes`): the head as a part of its own, as fine as on our own
    /// body, and of the rest the hands, each from a little before its seam on, inside the made collar or sleeve.
    fn ends(&mut self, b: &mut B, mat: MatId, head: MatId, triangles: usize, made: &body::Clothes) {
        let h = self.human;
        let (lining, inside) = self.mouth();
        self.hidden.extend(inside);
        let mut skin = h.skin_fine(&self.hidden);
        if !self.hair.is_empty() {
            hairline::sink(h, &mut skin, self.hair);
        }
        let (mut above, below) = self.halves(&skin, triangles);
        crate::human::neck_skirt(&mut above, &below);
        let (neck, wrists) = (body::Seam::neck(h), [true, false].map(|left| body::Seam::wrist(h, left)));
        let reach = |s: &body::Seam, c: Vec3| (s.beyond(c), (c - s.at).reject_from(s.dir).length());
        let ours = |m: &MeshData, keep: &dyn Fn(Vec3) -> bool| only(m, |t| keep(t.iter().map(|&i| m.pos[i as usize]).sum::<Vec3>() / 3.0));
        // The head's own skin ends low on the neck: all of it down to where it is well inside the collar
        let mut above = ours(&above, &|c| neck.beyond(c) > -body::LAP);
        // A straight end: the collar is only widened for our neck down to there
        for p in &mut above.pos {
            *p -= neck.dir * (neck.beyond(*p) + body::LAP).min(0.0);
        }
        lower_lids(h, &mut above, lid_rest(h));
        b.mat_id(head);
        b.add_raw(above);
        // Of the body the hands, and the neck where the head's skin ends before the collar hides it. And the shins,
        // inside the made boots and trouser legs: worn footwear comes in place of the boots and may end lower
        let shin = |c: Vec3| c.y > SHIN.0 && c.y < SHIN.1;
        let left = ours(&below, &|c| {
            let (up, off) = reach(&neck, c);
            (up > -body::LAP && off < 0.09) || wrists.iter().map(|s| reach(s, c)).any(|(out, off)| out > -body::LAP && off < 0.12) || shin(c) || (c.y <= SHIN.0 && c.y > -0.05)
        });
        // Nobody sees the soles
        let mut left = only(&left, |t| { let [a, b, c] = t.map(|i| left.pos[i as usize]); a.y.max(b.y).max(c.y) > 0.02 || (b - a).cross(c - a).normalize_or_zero().y > -0.6 });
        barefoot(&mut left, &made.boots);
        // Made legs are not ours: where our shin comes near the made boot or trouser leg, or through it, it goes
        // 6 mm inside. Seen from the middle of the made leg at that height: it may be thinner than ours by more than
        // any margin, and it does not hang around our bone everywhere
        const STEP: f32 = 0.02;
        let low = |p: Vec3| p.y > SHIN.0 && p.y < SHIN.1 + 0.05;
        let lower = [&made.trousers, &made.boots].map(|m| only(m, |t| t.iter().any(|&i| low(m.pos[i as usize]))));
        let middles: Vec<[Vec3; 2]> = (0..((SHIN.1 + 0.1) / STEP) as usize)
            .map(|i| {
                [-1.0f32, 1.0].map(|side| {
                    let slab = |p: &&Vec3| p.x * side > 0.0 && (p.y - i as f32 * STEP).abs() < STEP;
                    let (sum, n) = made.trousers.pos.iter().chain(&made.boots.pos).filter(slab).fold((Vec3::ZERO, 0.0f32), |(s, n), p| (s + *p, n + 1.0));
                    sum / n.max(1.0)
                })
            })
            .collect();
        let middle = |p: Vec3| middles[((p.y / STEP).round().max(0.0) as usize).min(middles.len() - 1)][(p.x > 0.0) as usize].with_y(p.y);
        // How far a point is out of the made leg, or nearer to it than those 6 mm
        let out_by = |p: Vec3, of: &[MeshData]| {
            let from = middle(p);
            let out = (p - from).normalize_or_zero();
            let near = of.iter().filter_map(|m| body::hit(m, from, out)).map(|q| (q - from).dot(out)).fold(f32::INFINITY, f32::min);
            ((p - from).length() + 0.006 - near).max(0.0)
        };
        let pulled = |p: Vec3, by: f32| {
            let (from, far) = (middle(p), (p - middle(p)).length());
            if far > 1e-5 { from + (p - from) * ((far - by).max(0.0) / far) } else { p }
        };
        for p in left.pos.iter_mut().filter(|p| low(**p)) {
            *p = pulled(*p, out_by(*p, &lower));
        }
        // And what lies between its points: our shin has few and long triangles, a made trouser leg is gathered
        // into its boot where they go straight. Not for the boots: under sandals the shin would be a stick
        for _ in 0..4 {
            let mut by = vec![0.0f32; left.pos.len()];
            for t in left.idx.as_chunks::<3>().0 {
                let [a, b, c] = t.map(|i| left.pos[i as usize]);
                if [a, b, c].into_iter().all(low) {
                    let most = [(a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5, (a + b + c) / 3.0].into_iter().map(|p| out_by(p, &lower[..1])).fold(0.0, f32::max);
                    t.iter().for_each(|&i| by[i as usize] = by[i as usize].max(most));
                }
            }
            if by.iter().all(|by| *by <= 0.0) {
                break;
            }
            left.pos.iter_mut().zip(&by).for_each(|(p, by)| *p = pulled(*p, *by));
        }
        b.mat_id(mat);
        b.add_raw(left);
        b.mat_id(plain_mat("mouth", [0.05, 0.011, 0.01], 0.9));
        b.add_raw(lining);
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
        // Ivory and not too smooth: darker and shinier they mirrored the sky and read as grey metal in an open mouth.
        // The back teeth end in the dark, see `face::teeth`
        let mat = Mat::register(Mat { base: Some("body:head_teeth:base".into()), ..file_mat("human_teeth", "teeth/teeth_base/teeth.png", "", [0.86, 0.8, 0.68], 0.55, 0.0) });
        piece("teeth/teeth_base/teeth_base", mat, vec3(0.94, 1.0, 0.94), 1400);
        let mat = Mat::register(file_mat("human_tongue", "tongue/tongue01/tongue01_diffuse.png", "#s256", [0.17, 0.085, 0.08], 0.75, 0.0));
        piece("tongue/tongue01/tongue01", mat, vec3(0.78, 0.55, 0.8), 300);
    }
}

fn boots(o: &mut Outfit<'_>, b: &mut B, n: u32, ops: &str, tint: [f32; 3]) {
    let mat = Mat {
        normal: Some(format!("file:{SYSTEM}/clothes/shoes0{n}/shoes0{n}_normal.png#s1024")),
        ..live_mat("leather", &format!("shoes_{n}"), &format!("clothes/shoes0{n}/shoes0{n}_diffuse.png"), ops, tint, 0.0)
    };
    let (mesh, hidden) = o.human.wear(&format!("{SYSTEM}/clothes/shoes0{n}/shoes0{n}.mhclo")).unwrap_or_else(|e| panic!("shoes {n}: {e}"));
    o.hidden.extend(hidden);
    b.mat_id(Mat::register(mat));
    // Trousers hide most of the socks, which would come through
    b.add_raw(simplify(&only(&mesh, |t| t.iter().any(|&i| mesh.pos[i as usize].y < 0.15)), 1400));
}

fn hair(o: &mut Outfit<'_>, b: &mut B, n: u32, color: [f32; 3]) {
    let mat = live_mat("hair", &format!("hair_{n}"), &format!("hair/short0{n}/short0{n}_diffuse.png"), HAIR_OPS, hair_tint(color), 0.35);
    hair_on(o, b, &format!("short0{n}"), Mat::register(mat), None, 2200, &[], true);
}

/// Below this the picture of the afro shows curls in a row, their roots at the bottom.
pub const CURLS: f32 = 0.66;

fn hair_picture(item: &str) -> String {
    format!("{SYSTEM}/hair/{item}/{}_diffuse.png", if item == "afro01" { "afro" } else { item })
}

/// Hair of the pack. As a `cap` it lies on the scalp, no higher than this.
fn worn_hair(h: &Human, item: &str, cap: Option<f32>) -> (MeshData, BTreeSet<usize>) {
    let (mut mesh, hidden) = h.wear(&format!("{SYSTEM}/hair/{item}/{item}.mhclo")).unwrap_or_else(|e| panic!("hair {item}: {e}"));
    if let Some(high) = cap {
        h.press(&mut mesh, high);
    } else {
        // A little off the scalp, which the thinned out mesh would cut
        let centre = (h.eye(false) + h.eye(true)) * 0.5 + vec3(0.0, 0.02, 0.09);
        mesh.pos.iter_mut().for_each(|p| *p += (*p - centre).normalize_or_zero() * 0.005);
    }
    (mesh, hidden)
}

fn hair_on(o: &mut Outfit<'_>, b: &mut B, item: &str, mat: MatId, cap: Option<f32>, triangles: usize, heads: &[Human], under_hat: bool) {
    let (mut mesh, hidden) = worn_hair(o.human, item, cap);
    if item == "afro01" {
        // Its curls stand upright, half of them with their dark side to you. Tufts take their place
        let kept = only(&mesh, |t| t.iter().all(|&i| mesh.uv[i as usize].y < CURLS));
        mesh = kept;
    }
    o.hidden.extend(hidden);
    b.mat_id(mat);
    if !heads.is_empty() {
        hairline::clear_eyes(o.human, &mut mesh);
        let mut strands = hairline::strands(heads, &mut mesh, matches!(item, "short01" | "short02" | "short04" | "ponytail01"));
        o.human.still(&mut strands);
        b.add_raw(simplify_by(&strands, 500, &|_| 3.0));
        if !under_hat {
            hairline::rough_up(o.human, &mut mesh, item);
        }
        let mut tufts = MeshData::default();
        if !under_hat {
            let field = strand::field(&hair_picture(item)).unwrap_or_else(|e| panic!("hair {item}: {e}"));
            tufts = hairline::tufts(o.human, &mesh, &field, item);
        }
        hairline::squeeze(&mut mesh);
        o.human.still(&mut tufts);
        b.add_raw(tufts);
    }
    o.human.still(&mut mesh);
    b.add_raw(simplify(&mesh, triangles));
}

/// The players' hair styles, his and hers. The last ones are what fits under a hat.
const HIS_HAIR: [(&str, Option<f32>); 7] =
    [("short02", None), ("short01", None), ("short04", None), ("short03", None), ("afro01", None), ("short01", Some(0.005)), ("short02", Some(0.004))];
const HER_HAIR: [(&str, Option<f32>); 7] =
    [("ponytail01", None), ("bob01", None), ("long01", None), ("braid01", None), ("bob02", None), ("afro01", None), ("short04", Some(0.004))];

/// All of his and hers, worn.
static HAIR: LazyLock<[Vec<MeshData>; 2]> = LazyLock::new(|| {
    [(&CAST.men[0], HIS_HAIR), (&CAST.women[0], HER_HAIR)].map(|(h, styles)| {
        let worn = |(item, cap)| {
            let mut m = worn_hair(h, item, cap).0;
            hairline::clear_eyes(h, &mut m);
            m
        };
        styles.into_iter().map(worn).collect()
    })
});

/// Triangles of a player's head at the nearest level, the strip under its rim included, which has two for
/// each of the neck seam's sides.
const HEAD_TRIANGLES: usize = 12000;
const NECK_SIDES: usize = 48;
/// What the body below the neck had of the skin's triangles when the head was thinned out with it, in percent.
const BODY_SHARE: usize = 48;

/// From where to where above the ground a player on a made body has shins of our own skin: from inside the lowest
/// worn footwear, the cloth of the sandals, up into the made trouser legs.
const SHIN: (f32, f32) = (0.12, 0.37);

/// Grey hair for a tint of the instance, which can only darken.
fn player_hair(o: &mut Outfit<'_>, b: &mut B, (item, cap): (&str, Option<f32>), heads: &[Human], under_hat: bool) {
    let map = |m: &str| Some(format!("strand:{}:{m}", hair_picture(item)));
    let mat = Mat { name: format!("look_hair_{item}"), base: map("base"), normal: map("nor"), mr: map("mr"), metallic: 0.0, rough: 1.0, cutoff: 0.35, double: true, ..Mat::default() };
    hair_on(o, b, item, Mat::register(mat), cap, 2600, heads, under_hat);
}

/// A place on the skin of a foot, raised by what a sole is thick: in made footwear our foot does not stand on the
/// ground but in it.
pub fn raised(p: Vec3) -> Vec3 {
    const SOLE: f32 = 0.01;
    const HIGH: f32 = 0.05;
    if p.y < HIGH { p.with_y(SOLE + p.y.max(0.0) * (HIGH - SOLE) / HIGH) } else { p }
}

/// The bare feet of a player as they stand in footwear, a skin of points with bones: what a boot has to go around.
pub fn bare_foot(h: &Human, woman: bool) -> MeshData {
    let mut m = MeshData::default();
    for (p, n) in h.pos[..13380].iter().zip(&h.nrm).filter(|p| p.0.y < 0.14) {
        m.push(*p, n.normalize_or(Vec3::Y), glam::Vec2::ZERO);
    }
    h.attach(&mut m);
    if let Some(c) = made_player(woman) {
        barefoot(&mut m, &c.boots);
    }
    m
}

/// Our own feet stand in the made boots, and sandals show them in the tone of the skin: no nearer to the boots'
/// outside than 4 mm.
fn barefoot(m: &mut MeshData, boots: &MeshData) {
    let around: Vec<(Vec3, Vec3)> = boots.idx.as_chunks::<3>().0.iter().flat_map(|t| {
        let [a, b, c] = t.map(|i| boots.pos[i as usize]);
        let n = (b - a).cross(c - a).normalize_or(Vec3::Y);
        [(a + b + c) / 3.0, a, b, c, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5].map(|p| (p, n))
    }).filter(|p| p.0.y < SHIN.0 + 0.04).collect();
    let (mut most, mut moved) = (0.0f32, 0);
    for p in m.pos.iter_mut().filter(|p| p.y < SHIN.0 + 0.01) {
        *p = raised(*p);
        for _ in 0..2 {
            let (q, n) = around.iter().min_by(|a, b| a.0.distance_squared(*p).total_cmp(&b.0.distance_squared(*p))).expect("boots");
            let by = ((*p - *q).dot(*n) + 0.004).clamp(0.0, 0.03);
            most = most.max(by);
            moved += (by > 0.0) as u32;
            *p -= *n * by;
        }
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("bare feet: {moved} places went into the made boots, by up to {:.0} mm", most * 1000.0);
    }
}

/// A player: face, skin tone. Shirt, iris and hair of the face are parts of their own and come first by name:
/// the game tints them, see `dress` in human.c.
fn player(o: &mut Outfit<'_>, b: &mut B, woman: bool, face: usize, tone: usize) {
    // A name of her own: the first one to take a name keeps it
    let (name, piece) = if woman { ("0_shirt_w", "suit_woman") } else { ("0_shirt", "suit_shirt") };
    let own = made_player(woman);
    if let Some(c) = own {
        // Shirt and boots of the made body, under the names the game knows them by. Its trousers are `wear_jeans`
        let part = |name: &str| Mat::register(Mat { name: name.into(), ..Mat::get(c.mat).clone() });
        b.mat_id(part(name)).add_raw(c.shirt.clone());
        b.mat_id(part(if woman { "shoes_made_w" } else { "shoes_made" })).add_raw(c.boots.clone());
    } else {
        let shirt = dress::shared(name, piece, [1.0; 3]);
        if woman {
            o.suit(b, HER_SUIT, false, shirt);
        } else {
            o.suit(b, HIS_SUIT, false, shirt);
        }
        boots(o, b, 1, "#d60", [0.3, 0.27, 0.24]);
    }
    // The rim of the painted iris is on it, dark as it is on any eye
    let white = live_mat("eye", "eyes_white", "eyes/materials/grey_eye.png", "#i0.2#d80", [0.56, 0.53, 0.5], 0.0);
    // Bright enough for any colour of the iris
    let iris = live_mat("eye", "1_iris", "eyes/materials/grey_eye.png", "#d100#i1.0", [1.0; 3], 0.0);
    // The lids keep most of the sky off
    let shade = Some(Paint { edge: [0.0; 3], edge_is_metal: false, dirt: [0.0; 3] });
    // Both with a dark ring around the iris
    let eye = |m: Mat, name: &str| Mat::register(Mat { paint: shade, base: Some(format!("body:head_{name}:base")), ..m });
    // The clear shell over the iris is wet: a small sharp light
    let (iris, white) = (eye(Mat { rough: 0.7, ..iris }, "iris"), eye(white, "white"));
    let (m, shell) = eye_parts(o.human);
    let shaded = |mut m: MeshData| {
        // Darkest in a band under the upper lid
        let under = |p: &Vec3| (((p.y - o.human.eye(p.x > 0.0).y) / 0.006 + 0.2) / 1.2).clamp(0.0, 1.0);
        m.paint = m.pos.iter().map(under).map(|s| vec3(0.3 + 0.6 * s * s * (3.0 - 2.0 * s), 0.0, 0.0)).collect();
        m
    };
    let coloured = |i: u32| {
        let p = m.pos[i as usize];
        let c = o.human.eye(p.x > 0.0);
        p.z < c.z && p.truncate().distance(c.truncate()) < 0.0083
    };
    b.mat_id(iris).add_raw(shaded(simplify(&only(&m, |t| t.iter().all(|&i| coloured(i))), 160)));
    b.mat_id(white).add_raw(shaded(simplify(&only(&m, |t| !t.iter().all(|&i| coloured(i))), 600 - 2 * GLINT)));
    b.add_raw(glints(o.human, &m, &shell));
    dress::face_hair(o.human, b, woman, face);
    o.teeth(b);
    if let Some(made) = own {
        o.ends(b, dress::skin_of(woman, tone), crate::face::material(woman, tone), 12000, made);
    } else {
        o.skin_with(b, dress::skin_of(woman, tone), Some(crate::face::material(woman, tone)), 12000);
    }
}

/// The players' bodies in the made set, his and hers.
const MADE_PLAYERS: [&str; 2] = ["char_man", "char_woman"];

/// A player's made body by its clothes, where the made set has it: one for all faces and skins of a sex. Made
/// once, and not from within the thread pool: `dress::prepare` asks first.
pub fn made_player(woman: bool) -> Option<&'static body::Clothes> {
    static BODIES: [OnceLock<body::Clothes>; 2] = [OnceLock::new(), OnceLock::new()];
    let id = MADE_PLAYERS[woman as usize];
    // With the head's 12,000, the beard of one of his faces and our own shins, the whole player stays within 24,000
    let triangles = if woman { 10_450 } else { 8_250 };
    made(id).then(|| BODIES[woman as usize].get_or_init(|| body::clothes(id, if woman { &CAST.women[0] } else { &CAST.men[0] }, triangles)))
}

/// The trousers of a player's made body: drawn as long as nothing else covers the legs, as the jeans are.
fn made_trousers(b: &mut B, woman: bool) {
    let c = made_player(woman).expect("asked for before");
    b.skeleton = Some(if woman { WOMAN } else { BIPED });
    b.mat_id(c.mat).add_raw(c.trousers.clone());
}

/// How far the game turns the upper lids to shut them, in a blink and on the dead (`face` in person.c), in degrees:
/// his, and hers, whose eyes are wider.
pub const BLINK: [f32; 2] = [28.0, 35.0];

pub fn blink(h: &Human) -> f32 {
    BLINK[usize::from(h.skeleton.name == "biped_woman")]
}

/// The most that upper lids rest lower than MakeHuman has them, in degrees: a millimetre at the rim. What a face
/// needs beyond that is left open as a slit when the game shuts its lids.
const LID_REST: f32 = 4.0;

/// What of a mesh lies around an eye.
fn around(m: &MeshData, c: Vec3) -> MeshData {
    only(m, |t| t.iter().any(|&i| m.pos[i as usize].distance(c) < 0.03))
}

/// The bone of each upper lid and the middle of its eye, which it turns about.
fn lids(h: &Human) -> [(u8, Vec3); 2] {
    [false, true].map(|right| (h.skeleton.find(if right { "lid_r" } else { "lid_l" }) as u8, h.eye(right)))
}

/// Turns the upper lids of a skinned mesh down, each point as much as it follows its lid: what the game does.
pub fn lower_lids(h: &Human, m: &mut MeshData, degrees: f32) {
    let turn = glam::Quat::from_rotation_x(-degrees.to_radians());
    for (bone, c) in lids(h) {
        for i in 0..m.skin.len() {
            let s = m.skin[i];
            let w: f32 = (0..4).filter(|&k| s.bones[k] == bone).map(|k| f32::from(s.weights[k]) / 255.0).sum();
            if w > 0.0 {
                m.pos[i] = c + (m.pos[i] - c).lerp(turn * (m.pos[i] - c), w);
                m.nrm[i] = m.nrm[i].lerp(turn * m.nrm[i], w).normalize_or(m.nrm[i]);
            }
        }
    }
}

/// How much lower than MakeHuman has them the upper lids of a face rest, in degrees: the blink's turn alone
/// leaves a slit on most faces, a millimetre of the white with the lashes in front of it. With this much more
/// no eyeball is seen from the front between the shut lids. Skin, lashes and catchlight all need it.
pub fn lid_rest(h: &Human) -> f32 {
    static KNOWN: std::sync::Mutex<Vec<(usize, f32)>> = std::sync::Mutex::new(Vec::new());
    let key = std::ptr::from_ref(h) as usize;
    if let Some(known) = KNOWN.lock().expect("lids").iter().find(|k| k.0 == key) {
        return known.1;
    }
    let (skin, balls) = (h.head().0, eye_balls(h));
    // Looked at from the front, not into the corners: there the lids end
    let rays = |c: Vec3| (-16..=16).flat_map(move |i| (-28..=28).map(move |j| c + vec3(i as f32 * 0.0005, j as f32 * 0.00025, -0.06)));
    let ball = |c: Vec3| {
        let ball = around(&balls, c);
        rays(c).filter_map(|from| Some((from, body::hit(&ball, from, Vec3::Z)?.z))).collect()
    };
    let eyes: Vec<Vec<(Vec3, f32)>> = lids(h).iter().map(|&(_, c)| ball(c)).collect();
    let seen = |more: f32| {
        let mut shut = skin.clone();
        // Hers at his angle, too, though the game turns them farther: so her lids rest where they were judged
        lower_lids(h, &mut shut, BLINK[0] + more);
        let of = |(&(_, c), eye): (&(u8, Vec3), &Vec<(Vec3, f32)>)| {
            let lid = around(&shut, c);
            eye.iter().filter(|(from, ball)| body::hit(&lid, *from, Vec3::Z).is_none_or(|p| *ball < p.z - 0.00005)).count()
        };
        lids(h).iter().zip(&eyes).map(of).sum::<usize>()
    };
    let counts: Vec<usize> = (0..=10).map(|d| seen(d as f32)).collect();
    let least = counts.iter().copied().min().unwrap_or(0);
    // One more: the skin in the game has fewer triangles than this one. But no more than `LID_REST`: his faces
    // need 4 to 6 degrees, hers 9 to 11, and with those her eyes look half asleep
    let rest = (counts.iter().position(|c| *c == least).unwrap_or(0) as f32 + 1.0).min(LID_REST);
    KNOWN.lock().expect("lids").push((key, rest));
    rest
}

/// Triangles of a catchlight, of which each eye has one.
const GLINT: usize = 6;

/// The light of the sky on the wet shell of each eye, up and to one side: a few triangles of the white's material,
/// as the game's tint of the iris would make a painted one brown on brown eyes. They lie on the clear shell, turn
/// with the eye, go under the lids and are lit as the white is: no light at night.
fn glints(h: &Human, balls: &MeshData, shell: &MeshData) -> MeshData {
    let mut out = MeshData::default();
    // The lids on their way down, every two degrees: the shell stands out of the eyeball, and on some faces the
    // light on it came through the lid that slides over it
    let (skin, most) = (h.head().0, blink(h) + lid_rest(h) + 2.0);
    let ways: Vec<MeshData> = (1..=(most / 2.0) as usize).map(|k| {
        let mut m = skin.clone();
        lower_lids(h, &mut m, k as f32 * 2.0);
        m
    }).collect();
    for right in [false, true] {
        let c = h.eye(right);
        // The pupil: there the white's picture is white for it, see `face::eyes`
        let front = |i: &usize| if balls.pos[*i].z < c.z { balls.pos[*i].truncate().distance(c.truncate()) } else { f32::INFINITY };
        let pupil = (0..balls.pos.len()).min_by(|a, b| front(a).total_cmp(&front(b))).expect("eyes");
        let ways: Vec<MeshData> = ways.iter().map(|m| around(m, c)).collect();
        let on = |d: Vec2| {
            let from = (c + d.extend(0.0)).with_z(c.z - 0.05);
            let p = body::hit(shell, from, Vec3::Z).unwrap_or(from.with_z(balls.pos[pupil].z)) - Vec3::Z * 0.00015;
            // A third of a millimetre behind the lid wherever that passes in front of it
            let lid = ways.iter().filter_map(|m| body::hit(m, from, Vec3::Z)).map(|q| q.z).filter(|z| *z < p.z + 0.003);
            p.with_z(lid.fold(p.z, |z, lid| z.max(lid + 0.0003)))
        };
        // At the rim of the pupil, low enough for his narrow eyes: higher up his lids hide it
        let middle = vec2(0.0022, 0.0008);
        let first = out.pos.len() as u32;
        for k in 0..=GLINT {
            let turn = k as f32 / GLINT as f32 * std::f32::consts::TAU;
            let d = if k == GLINT { middle } else { middle + vec2(turn.cos(), turn.sin()) * 0.00075 };
            out.push(on(d), (on(d) - c).normalize_or(Vec3::NEG_Z), balls.uv[pupil]);
            out.skin.push(balls.skin[pupil]);
        }
        for k in 0..GLINT as u32 {
            out.idx.extend([first + GLINT as u32, first + (k + 1) % GLINT as u32, first + k]);
        }
    }
    out.paint = vec![Vec3::ZERO; out.pos.len()];
    out
}

/// Eyeballs without the clear shell in front.
pub fn eye_balls(h: &Human) -> MeshData {
    eye_parts(h).0
}

/// Eyeballs, and the clear shell in front of each iris.
fn eye_parts(h: &Human) -> (MeshData, MeshData) {
    let (mut m, _) = h.wear(&format!("{SYSTEM}/eyes/high-poly/high-poly.mhclo")).unwrap_or_else(|e| panic!("eyes: {e}"));
    // The clear shell in front can't be drawn, its curve lives on in the normals of the iris
    let clear = |i: u32| m.uv[i as usize].x > 0.87 && m.uv[i as usize].y > 0.87;
    let shell = only(&m, |t| t.iter().all(|&i| clear(i)));
    m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().all(|&i| clear(i))).flatten().copied().collect();
    let centres = [false, true].map(|right| h.eye(right));
    for (p, n) in m.pos.iter().zip(&mut m.nrm) {
        let d = *p - centres[(p.distance(centres[1]) < p.distance(centres[0])) as usize];
        let flat = vec3(d.x, d.y, 0.0) / 0.0078;
        let bulge = vec3(flat.x, flat.y, -(1.0 - flat.length_squared()).max(0.05).sqrt());
        *n = n.lerp(bulge, ((0.0068 - d.truncate().length()) / 0.0012).clamp(0.0, 1.0)).normalize_or(*n);
    }
    (m, shell)
}

fn eyes(o: &mut Outfit<'_>, b: &mut B, color: &str, triangles: usize) {
    let mat = live_mat("eye", &format!("eyes_{color}"), &format!("eyes/materials/{color}_eye.png"), if color == "brown" { "#i2.6#d40" } else { "" }, [0.95; 3], 0.0);
    b.mat_id(Mat::register(mat));
    b.add_raw(simplify(&eye_balls(o.human), triangles));
}

/// Adds rigid gear in model space that follows a bone.
pub fn on_bone(b: &mut B, h: &Human, bone: &str, f: impl FnOnce(&mut B)) {
    b.bone(Some(h.skeleton.find(bone) as u32));
    f(b);
    b.bone(None);
}

/// `man_2_1` and `woman_2_1`: face and skin, `man_4` and `man_cap`: hair.
fn parse(name: &str) -> Option<(bool, usize, usize)> {
    let mut words = name.split('_');
    let woman = match words.next()? {
        "man" => false,
        "woman" => true,
        _ => return None,
    };
    let first = words.next()?;
    let first = if first == "cap" { HIS_HAIR.len() - 1 } else { first.parse().ok()? };
    Some((woman, first, words.next().map_or(Some(0), |w| w.parse().ok())?))
}

pub fn build(b: &mut B, name: &str) -> bool {
    let person = name.strip_prefix("char_").or(name.strip_prefix("hair_")).and_then(parse);
    if let Some((woman, i, tone)) = person {
        let (people, styles) = if woman { (&CAST.women, &HER_HAIR) } else { (&CAST.men, &HIS_HAIR) };
        let hair = name.starts_with("hair_");
        if i >= if hair { styles.len() } else { people.len() } || tone > 2 {
            return false;
        }
        b.skeleton = Some(if woman { WOMAN } else { BIPED });
        // Everybody's skull is the first one's
        let mut o = Outfit { human: &people[if hair { 0 } else { i }], hidden: BTreeSet::new(), teeth: false, hair: &HAIR[woman as usize], cloth: Vec::new() };
        if hair { player_hair(&mut o, b, styles[i], people, i + 1 == styles.len()) } else { player(&mut o, b, woman, i, tone) }
        return true;
    }
    let mut outfit = |human: &'static Human, skeleton: usize| {
        b.skeleton = Some(skeleton);
        Outfit { human, hidden: BTreeSet::new(), teeth: false, hair: &[], cloth: Vec::new() }
    };
    match name {
        "char_survivor" => {
            let mut o = outfit(&CAST.survivor, BIPED);
            o.suit(b, HIS_SUIT, false, dress::shared("survivor_shirt", "suit_shirt", [0.11, 0.115, 0.125]));
            boots(&mut o, b, 1, "#d60", [0.3, 0.27, 0.24]);
            hair(&mut o, b, 2, [0.06, 0.038, 0.023]);
            eyes(&mut o, b, "brown", 1100);
            o.brows(b, 8, [0.06, 0.038, 0.023]);
            o.teeth(b);
            o.skin(b, dress::material("skin_survivor"), 14000);
        }
        // Drawn only as long as nothing else covers the legs
        "wear_jeans" if made(MADE_PLAYERS[0]) => made_trousers(b, false),
        "wear_jeans_w" if made(MADE_PLAYERS[1]) => made_trousers(b, true),
        "wear_jeans" => outfit(&CAST.survivor, BIPED).suit(b, HIS_SUIT, true, dress::material("suit_shirt")),
        "wear_jeans_w" => outfit(CAST.woman(), WOMAN).suit(b, HER_SUIT, true, dress::material("suit_woman")),
        // Raiders and heavies from the made set, where it has them: clothes, gear and covered heads are the made
        // body, the hands are ours
        "char_scavenger" | "char_scavenger_b" | "char_scavenger_c" if made(name) => made_person(b, name, &CAST.raider, BIPED, "mitts", true, 16000),
        "char_scavenger_heavy" if made(name) => made_person(b, name, &CAST.heavy, HEAVY, "mitts_heavy", true, 16000),
        // The same armour without its helmet: our own shaved head in a respirator
        "char_scavenger_heavy_b" if made("char_scavenger_heavy") => {
            let h = &CAST.heavy;
            let mut o = outfit(h, HEAVY);
            made_person(b, "char_scavenger_heavy", h, HEAVY, "mitts_heavy", false, 10500);
            eyes(&mut o, b, "brown", 500);
            o.head(b, dress::material("skin_heavy"), 2400);
            o.brows(b, 1, [0.02, 0.015, 0.012]);
            dress::respirator(b, h);
        }
        "char_scavenger" => {
            let h = &CAST.raider;
            let mut o = outfit(h, BIPED);
            o.dress(b, "male_casualsuit05", "suit_jacket", 4600);
            boots(&mut o, b, 4, "", [0.8, 0.7, 0.6]);
            eyes(&mut o, b, "grey", 500);
            o.brows(b, 1, [0.04, 0.028, 0.019]);
            o.teeth(b);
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
            o.teeth(b);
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
            o.teeth(b);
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
            o.teeth(b);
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
        // A body from the made set on the same bones: it wears its rags and its growths
        "char_mutant" if made("char_mutant") => {
            b.skeleton = Some(MUTANT);
            let (mat, mesh) = body::bound("char_mutant", &CAST.mutant, body::Moves { fingers: false, jaw: true });
            b.mat_id(mat);
            b.add_raw(simplify(&mesh, 16200));
            mutant_growths(b, &CAST.mutant, &mesh);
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

/// A body from the made set on our bones, for people who hold things: the hands are our own, in `mitts`.
/// Without `head` it ends at the neck, for our own head.
fn made_person(b: &mut B, id: &str, h: &Human, skeleton: usize, mitts: &str, head: bool, triangles: usize) {
    b.skeleton = Some(skeleton);
    let (mat, mesh) = body::bound(id, h, body::Moves { fingers: false, jaw: false });
    // Thinned out before it is cut: the rims stay straight and their closings whole
    let mut mesh = simplify(&mesh, triangles);
    body::handless(&mut mesh, h, if mitts == "mitts_heavy" { 0.0045 } else { 0.0028 });
    if !head {
        body::headless(&mut mesh, h);
    }
    b.mat_id(mat);
    b.add_raw(mesh);
    dress::put(b, mitts, 1800);
}

/// What the made mutant lacks: eyes in its sockets, fangs in its open mouth, spurs on its spine. The face is
/// where this made body has it, seen from the head joint; how deep it lies is measured.
fn mutant_growths(b: &mut B, h: &Human, body: &MeshData) {
    let s = &h.skeleton;
    let world = s.world(&s.bind());
    let joint = |bone: &str| Vec3::from(world[s.find(bone)].translation);
    let head = joint("head");
    // The skin in front of a place of the face, and a way behind it
    let face = |x: f32, y: f32, behind: f32| body::hit(body, vec3(head.x + x, head.y + y, head.z - 1.0), Vec3::Z).map(|p| p + Vec3::Z * behind);
    let mut rng = crate::noise::Rng::from_name("made_mutant");
    on_bone(b, h, "head", |b| {
        // Dark balls deep in their sockets, a milky clouding where they look out
        let (ball, cloud) = (plain_mat("eye_clouded", [0.035, 0.03, 0.026], 0.5), plain_mat("eye_cloud", [0.07, 0.075, 0.062], 0.9));
        for x in [-0.040, 0.044] {
            if let Some(p) = face(x, 0.088, 0.01) {
                b.mat_id(ball).sphere(p, Vec3::splat(0.015), 10);
                b.mat_id(cloud).sphere(p - Vec3::Z * 0.0092, vec3(0.0088, 0.0088, 0.0068), 8);
            }
        }
    });
    for (bone, y, up, lip) in [("head", 0.021f32, 1.0f32, 0.026f32), ("jaw", -0.019, -1.0, -0.025)] {
        on_bone(b, h, bone, |b| {
            b.mat("tooth");
            for k in 0..9 {
                let a = (k as f32 / 8.0 * 2.0 - 1.0) * 1.1;
                let Some(root) = face(0.003 + a.sin() * 0.03, lip, 0.007) else { continue };
                let root = vec3(root.x, head.y + y, root.z);
                let l = rng.range(0.008, 0.024);
                let tip = root + vec3(rng.range(-0.003, 0.003), -up * l, rng.range(-0.004, 0.001));
                let r = rng.range(0.0024, 0.004);
                b.tube_r(&[root + Vec3::Y * up * 0.006, root, tip], &[r, r, 0.0007], 6);
            }
        });
    }
    let spur = plain_mat("spur", [0.3, 0.25, 0.17], 0.6);
    for (bone, up) in [("spine", 0.07f32), ("chest", 0.0), ("chest", 0.065), ("chest", 0.13), ("chest", 0.19), ("chest", 0.245)] {
        let at = joint(bone) + Vec3::Y * up;
        let Some(p) = body::hit(body, vec3(0.0, at.y, at.z + 1.0), -Vec3::Z) else { continue };
        let l = rng.range(0.035, 0.085);
        on_bone(b, h, bone, |b| {
            b.mat_id(spur);
            b.tube_r(&[p - Vec3::Z * 0.015, p + Vec3::Z * l * 0.3, p + vec3(rng.range(-0.02, 0.02), 0.012 - l * 0.35, l)], &[0.017, 0.012, 0.002], 6);
        });
    }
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
