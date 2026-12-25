//! Skin, clothes and soft gear of the people: every piece has its own painted texture, so dirt,
//! stubble, folds and wear follow the body.

use std::collections::BTreeSet;
use std::sync::OnceLock;

use cooker::scene::Image;
use glam::{Vec2, Vec3, vec2, vec3};

use super::animals::{painted, scratch, smooth, taper};
use super::chars::{CAST, on_bone};
use crate::body::{LAP, Seam};
use crate::fur::{self, Tuft, strands};
use crate::human::{FACE, Human, LIPS, hand_bones, mouth_within};
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData, loft_mesh, rx, ry, rz, spline, t};
use crate::noise::{Rng, fbm, noise, worley};
use crate::scan::simplify;
use crate::sculpt::{Painted, Point, Sculpture, Shape, Texel, block, paint, s, unwrap};
use crate::tex::{download, read_image, srgb_to_linear};

const PACK: &str = "makehuman_system";

/// Source picture with bilinear lookup in linear light.
struct Picture {
    image: Image,
    linear: Vec<f32>,
}

impl Picture {
    fn open(path: &str) -> Self {
        let image = read_image(&download(&format!("{PACK}/{path}"))).unwrap_or_else(|e| panic!("{e}"));
        Self { image, linear: (0..256).map(|i| srgb_to_linear(i as f32 / 255.0)).collect() }
    }

    fn texel(&self, x: i32, y: i32, f: &dyn Fn(u8) -> f32) -> Vec3 {
        let (w, h) = (self.image.width as i32, self.image.height as i32);
        let i = (y.clamp(0, h - 1) * w + x.clamp(0, w - 1)) as usize * 4;
        vec3(f(self.image.pixels[i]), f(self.image.pixels[i + 1]), f(self.image.pixels[i + 2]))
    }

    fn at(&self, uv: Vec2, f: &dyn Fn(u8) -> f32) -> Vec3 {
        let p = uv * vec2(self.image.width as f32, self.image.height as f32) - 0.5;
        let (x, y, d) = (p.x.floor() as i32, p.y.floor() as i32, p.fract_gl());
        let row = |y| self.texel(x, y, f).lerp(self.texel(x + 1, y, f), d.x);
        row(y).lerp(row(y + 1), d.y)
    }

    fn color(&self, uv: Vec2) -> Vec3 {
        self.at(uv, &|v| self.linear[v as usize])
    }

    fn vector(&self, uv: Vec2) -> Vec3 {
        self.at(uv, &|v| f32::from(v) / 127.5 - 1.0)
    }
}

type Painter = Box<dyn Fn(&Point) -> Texel + Send + Sync>;

/// A mesh with unique uvs and what is painted on it.
pub struct Piece {
    pub mesh: MeshData,
    size: u32,
    painter: Painter,
    /// Tangent space relief to add
    relief: Option<Picture>,
}

struct Slot {
    name: &'static str,
    make: fn() -> Piece,
    piece: OnceLock<Piece>,
    painted: OnceLock<Painted>,
}

const fn slot(name: &'static str, make: fn() -> Piece) -> Slot {
    Slot { name, make, piece: OnceLock::new(), painted: OnceLock::new() }
}

static SLOTS: [Slot; 30] = [
    slot("skin_survivor", || skin(&CAST.survivor, "young_caucasian_male/young_lightskinned_male_diffuse.png", Face { tint: vec3(0.8, 0.72, 0.66), stubble: 0.55, scalp: 0.95, dirt: 0.35, scar: false, size: 2048 })),
    slot("skin_raider", || skin(&CAST.raider, "middleage_caucasian_male/middleage_lightskinned_male_diffuse.png", Face { tint: vec3(0.66, 0.57, 0.5), stubble: 1.0, scalp: 0.75, dirt: 0.85, scar: true, size: 2048 })),
    slot("skin_heavy", || skin(&CAST.heavy, "middleage_african_male/middleage_darkskinned_male_diffuse.png", Face { tint: vec3(0.85, 0.82, 0.8), stubble: 0.7, scalp: 0.8, dirt: 0.7, scar: true, size: 2048 })),
    slot("skin_mutant", mutant_skin),
    slot("skin_man_0", || skin(&CAST.survivor, "young_caucasian_male/young_lightskinned_male_diffuse.png", Face { tint: vec3(0.9, 0.82, 0.77), stubble: 0.45, ..PLAYER })),
    slot("skin_man_1", || skin(&CAST.survivor, "young_asian_male/young_lightskinned_male_diffuse3.png", Face { tint: vec3(0.66, 0.55, 0.46), stubble: 0.35, ..PLAYER })),
    slot("skin_man_2", || skin(&CAST.survivor, "young_african_male/young_darkskinned_male_diffuse.png", Face { tint: vec3(1.25, 1.2, 1.15), stubble: 0.4, ..PLAYER })),
    slot("skin_woman_0", || skin(CAST.woman(), "young_caucasian_female/young_lightskinned_female_diffuse.png", Face { tint: vec3(0.64, 0.56, 0.5), ..PLAYER })),
    slot("skin_woman_1", || skin(CAST.woman(), "young_asian_female/young_lightskinned_female_diffuse3.png", Face { tint: vec3(0.68, 0.56, 0.47), ..PLAYER })),
    slot("skin_woman_2", || skin(CAST.woman(), "young_african_female/young_darkskinned_female_diffuse.png", Face { tint: vec3(0.72, 0.84, 0.94), ..PLAYER })),
    slot("suit_woman", || suit(CAST.woman(), "female_casualsuit01", 2048, Cloth { top: Dye::Plain(0.55, 0.075), legs: Dye::Tint(vec3(0.5, 0.5, 0.5), 0.55), grime: 0.4, blood: 0.0 })),
    slot("suit_shirt", || suit(&CAST.survivor, "male_casualsuit01", 2048, Cloth { top: Dye::Plain(0.55, 0.12), legs: Dye::Tint(vec3(0.82, 0.76, 0.66), 0.5), grime: 0.45, blood: 0.0 })),
    slot("suit_jacket", || suit(&CAST.survivor, "male_casualsuit05", 2048, Cloth { top: Dye::Tint(vec3(1.5, 1.3, 0.95), 0.5), legs: Dye::Into(vec3(0.095, 0.08, 0.058)), grime: 0.85, blood: 0.15 })),
    slot("suit_wool", || suit(&CAST.survivor, "male_casualsuit02", 2048, Cloth { top: Dye::Into(vec3(0.062, 0.066, 0.052)), legs: Dye::Into(vec3(0.05, 0.05, 0.05)), grime: 0.8, blood: 0.0 })),
    slot("suit_overall", || suit(&CAST.survivor, "male_worksuit01", 2048, Cloth { top: Dye::Into(vec3(0.15, 0.095, 0.048)), legs: Dye::Into(vec3(0.15, 0.095, 0.048)), grime: 0.9, blood: 0.2 })),
    slot("suit_rags", || suit(&CAST.mutant, "male_casualsuit01", 2048, Cloth { top: Dye::Tint(vec3(0.6, 0.5, 0.4), 0.7), legs: Dye::Into(vec3(0.07, 0.062, 0.05)), grime: 1.3, blood: 0.9 })),
    slot("hood", hood),
    slot("beanie", beanie),
    slot("wraps", wraps),
    slot("knit_mask", knit_mask),
    slot("rig", rig),
    slot("bag", bag),
    slot("gloves", gloves),
    slot("mitts", || mitts(&CAST.raider, vec3(0.062, 0.042, 0.027), 0.0028)),
    slot("mitts_heavy", || mitts(&CAST.heavy, vec3(0.03, 0.028, 0.026), 0.0045)),
    slot("armor_heavy", armor_heavy),
    slot("helmet_heavy", helmet_heavy),
    slot("growths", growths),
    slot("hull_scout", || airframe(false)),
    slot("hull_assault", || airframe(true)),
];

fn find(name: &str) -> Option<&'static Slot> {
    SLOTS.iter().find(|s| s.name == name)
}

pub fn piece(name: &str) -> &'static Piece {
    let s = find(name).unwrap_or_else(|| panic!("no piece {name}"));
    s.piece.get_or_init(s.make)
}

/// What a piece's painter makes of a point, for those who paint on top of it.
pub fn texel(name: &str, at: &Point) -> Texel {
    (piece(name).painter)(at)
}

/// Makes all pieces. Not from within the thread pool, whose workers must not wait for each other.
pub fn prepare() {
    std::thread::scope(|scope| {
        for s in &SLOTS {
            scope.spawn(|| s.piece.get_or_init(s.make));
        }
        scope.spawn(beard_cards);
        // The players' made bodies, where the made set has them
        scope.spawn(|| super::chars::made_player(false).is_some());
        scope.spawn(|| super::chars::made_player(true).is_some());
    });
}

pub fn baked(name: &str, map: &str) -> Option<Image> {
    match name {
        "blur" => return Some(blur_picture()),
        "face_hair" => return Some(face_hair_atlas(map)),
        _ => {}
    }
    if name.starts_with("head_") {
        return crate::face::baked(name, map);
    }
    let s = find(name)?;
    let p = s.painted.get_or_init(|| {
        let p = piece(name);
        let mut out = paint(&p.mesh, &[], p.size, &*p.painter);
        if let Some(relief) = &p.relief {
            combine(&mut out.normal, relief);
        }
        out
    });
    Some(match map {
        "nor" => p.normal.clone(),
        "mr" => p.mr.clone(),
        _ => p.base.clone(),
    })
}

/// Lays one normal map over another.
fn combine(under: &mut Image, over: &Picture) {
    let (w, h) = (under.width, under.height);
    for (i, p) in under.pixels.as_chunks_mut::<4>().0.iter_mut().enumerate() {
        let uv = (vec2((i as u32 % w) as f32, (i as u32 / w) as f32) + 0.5) / vec2(w as f32, h as f32);
        let a = vec3(f32::from(p[0]), f32::from(p[1]), f32::from(p[2])) / 127.5 - 1.0;
        let b = over.vector(uv);
        let n = vec3(a.x + b.x, a.y + b.y, (a.z * b.z).max(0.1)).normalize();
        *p = [n.x, n.y, n.z, 1.0].map(|v| (v * 127.5 + 128.0).clamp(0.0, 255.0) as u8);
    }
}

pub fn material(name: &str) -> MatId {
    let key = |map: &str| format!("body:{name}:{map}");
    let metal = matches!(name, "armor_heavy" | "helmet_heavy" | "hull_scout" | "hull_assault");
    Mat::register(Mat {
        name: format!("own_{name}"),
        base: Some(key("base")),
        mr: Some(key("mr")),
        normal: Some(key("nor")),
        metallic: if metal { 1.0 } else { 0.0 },
        rough: 1.0,
        ..Mat::default()
    })
}

/// The textures of a piece in another colour.
pub fn shared(name: &str, piece: &str, tint: [f32; 3]) -> MatId {
    let like = Mat::get(material(piece)).clone();
    Mat::register(Mat { name: name.into(), tint, ..like })
}

/// Skin of a player. Pores and wrinkles are the same for all tones.
pub fn skin_of(woman: bool, tone: usize) -> MatId {
    let who = if woman { "woman" } else { "man" };
    let like = Mat::get(material(&format!("skin_{who}_1"))).clone();
    Mat::register(Mat { name: format!("skin_{who}_{tone}"), base: Some(format!("body:skin_{who}_{tone}:base")), plant: cooker::pak::FLAG_SKIN, ..like })
}

/// Eyebrows of the pack in the atlas of facial hair, then come lashes and a beard, 4 x 2 cells.
const BROWS: [u32; 6] = [8, 12, 1, 4, 10, 6];
const HAIR_CELL: u32 = 512;
/// Which of them his and her faces have
const BROW_OF: [[usize; 4]; 2] = [[0, 1, 2, 3], [4, 2, 5, 4]];
/// The face with a beard
const BEARDED: usize = 3;

/// Moves uvs into a cell of the atlas.
fn in_cell(m: &mut MeshData, cell: usize) {
    let at = vec2((cell % 4) as f32, (cell / 4) as f32);
    m.uv.iter_mut().for_each(|uv| *uv = (at + uv.clamp(Vec2::splat(0.004), Vec2::splat(0.996))) * vec2(0.25, 0.5));
}

/// The beard on the face that wears it, and for each of its points where that is on the common face, from the
/// middle between the eyes. Where a beard grows is known there (`beard_area`); his face is the same skin with
/// its points elsewhere, a wider mouth and a longer nose. So it is cut on the common face and he wears it: it
/// ends under his own nose and, by the rings of faces around the mouth, at the red of his own lips. Those rings
/// come with each point, see `Human::head`.
pub fn short_beard() -> (MeshData, Vec<(Vec3, f32)>) {
    let (common, h) = (&CAST.survivor, &CAST.men[BEARDED]);
    let e = eyes(common);
    let mouth = mouth_within(LIPS.1);
    // The faces of the skin come in the same order for both
    let kept = std::cell::RefCell::new(Vec::new());
    // Not smoothed: over the folds beside his mouth and in his chin a smoothed one dips under the skin, which
    // shows there as dark strokes, the stubble that is painted under it
    let cut = cover(common, 0.0022, 0, &mouth, &|p, _| {
        let grows = whiskers(p - e) > 0.03;
        kept.borrow_mut().push(grows);
        grows
    });
    let (kept, next) = (kept.into_inner(), std::cell::Cell::new(0));
    let mut m = cover(h, 0.0022, 0, &mouth, &|_, _| kept[next.replace(next.get() + 1)]);
    assert_eq!((m.pos.len(), &m.idx), (cut.pos.len(), &cut.idx), "the same skin");
    // Both have the skin's uvs of MakeHuman's layout, which tell the ring
    let bits = |uv: Vec2| uv.to_array().map(f32::to_bits);
    let rings: std::collections::HashMap<[u32; 2], f32> = common.head().1.iter().map(|at| (bits(at.truncate()), at.z)).collect();
    let there: Vec<(Vec3, f32)> = cut.pos.iter().zip(&cut.uv).map(|(p, uv)| (*p - e, rings.get(&bits(*uv)).copied().unwrap_or(f32::MAX).min(99.0))).collect();
    // Down from above where it begins before the ears: beyond the picture's rim that ended in a gap
    m.uv = there.iter().map(|(q, _)| vec2(q.x.atan2(0.055 - q.z) / 3.6 + 0.5, (-0.002 - q.y) / 0.166)).collect();
    (m, there)
}

/// Eyebrows, lashes and the beard of a player in one part.
pub fn face_hair(h: &Human, b: &mut B, woman: bool, face: usize) {
    let mat = Mat { name: "2_face_hair".into(), base: Some("body:face_hair:base".into()), normal: Some("body:face_hair:nor".into()), metallic: 0.0, rough: 0.75, cutoff: 0.45, double: true, ..Mat::default() };
    b.mat_id(Mat::register(mat));
    let brow = BROW_OF[usize::from(woman)][face];
    for (item, cell) in [(format!("eyebrows/eyebrow{:03}/eyebrow{:03}", BROWS[brow], BROWS[brow]), brow), ("eyelashes/eyelashes01/eyelashes01".into(), BROWS.len())] {
        let (mut m, _) = h.wear(&format!("{PACK}/{item}.mhclo")).unwrap_or_else(|e| panic!("{item}: {e}"));
        in_cell(crate::face::lashes(&mut m, woman, cell == BROWS.len()), cell);
        // The lashes go where their lids rest. Thinned out before that: upper and lower ones that come close
        // would be joined, and a blink would draw the joints out over the cheek
        let mut m = simplify(&m, 400);
        super::chars::lower_lids(h, &mut m, super::chars::lid_rest(h));
        b.add_raw(m);
    }
    if !woman && face == BEARDED {
        let mut m = short_beard().0;
        in_cell(&mut m, BROWS.len() + 1);
        b.add_raw(m);
    }
}

/// The colour of facial hair with how much of it there is, or its relief (`nor`): hairs stand out of what lies
/// between them, which shows in a close look.
fn face_hair_atlas(map: &str) -> Image {
    let c = HAIR_CELL;
    let mut out = Image { width: 4 * c, height: 2 * c, pixels: [128, 128, 128, 0].repeat((8 * c * c) as usize) };
    let mut high = vec![0.0f32; (8 * c * c) as usize];
    let mut set = |cell: usize, x: u32, y: u32, grey: f32, alpha: f32, height: f32| {
        let at = (((cell as u32 / 4) * c + y) * 4 * c + (cell as u32 % 4) * c + x) as usize;
        high[at] = height;
        let at = at * 4;
        let [r, g, b, _] = crate::sculpt::srgb(Vec3::splat(grey));
        out.pixels[at..at + 4].copy_from_slice(&[r, g, b, (alpha.clamp(0.0, 1.0) * 255.0) as u8]);
    };
    let files = BROWS.iter().map(|n| format!("eyebrows/eyebrow{n:03}/eyebrow{n:03}.png")).chain(["eyelashes/eyelashes01/eyelashes01.png".into()]);
    for (cell, file) in files.enumerate() {
        let lash = cell == BROWS.len();
        let p = Picture::open(&file);
        for (x, y) in (0..c * c).map(|i| (i % c, i / c)) {
            // All of the picture under a texel: its faint hairs count, a brow is dense with them
            let (w, n) = (p.image.width, (p.image.width / c).max(1));
            let sum: u32 = (0..n * n).map(|i| u32::from(p.image.pixels[(((y * n + i / n) * w + x * n + i % n) * 4 + 3) as usize])).sum();
            let alpha = sum as f32 / (n * n * 255) as f32;
            // Where the picture is dense it shows no single hair: they lie along the brow, light on them and
            // dark deep between them
            let (u, v) = (x as f32, y as f32);
            let bend = 4.0 * noise(vec3(u * 0.012, v * 0.02, cell as f32 * 3.0), 0, 171);
            let hair = noise(vec3(u * 0.03, (v + bend) * 0.35, cell as f32 * 9.0), 0, 175) * 0.65 + noise(vec3(u * 0.05, (v - bend) * 0.6, cell as f32 * 5.0), 0, 176) * 0.35;
            let ridge = smooth(-0.25, 0.35, hair);
            let deep = 0.4 + 0.6 * smooth(0.2, 0.9, alpha);
            let height = smooth(0.1, 0.8, alpha) * if lash { 1.0 } else { 0.35 + 0.65 * ridge };
            set(cell, x, y, if lash { 0.05 } else { (0.3 + 0.6 * ridge) * deep }, if lash { crate::face::lash(alpha, vec2(u, v) / c as f32) } else { crate::face::brow(alpha, ridge) }, height);
        }
    }
    // How dense the beard is, from the face it belongs to
    let (m, there) = short_beard();
    let mut dense = vec![0.0f32; (c * c) as usize];
    for t in m.idx.as_chunks::<3>().0 {
        let (p, q) = (t.map(|i| m.uv[i as usize] * c as f32), t.map(|i| there[i as usize]));
        let area = (p[1] - p[0]).perp_dot(p[2] - p[0]);
        let (lo, hi) = (p[0].min(p[1]).min(p[2]).max(Vec2::ZERO), p[0].max(p[1]).max(p[2]).min(Vec2::splat(c as f32 - 1.0)));
        for y in lo.y as u32..=hi.y as u32 {
            for x in lo.x as u32..=hi.x as u32 {
                let at = vec2(x as f32, y as f32);
                let w = [(p[1] - at).perp_dot(p[2] - at), (p[2] - at).perp_dot(p[0] - at), (p[0] - at).perp_dot(p[1] - at)].map(|w| w / area);
                if w.iter().all(|w| *w > -0.02) {
                    let (at, ring) = (0..3).fold((Vec3::ZERO, 0.0), |(at, ring), k| (at + q[k].0 * w[k], ring + q[k].1 * w[k]));
                    // It thins out towards the red of the lips
                    dense[(y * c + x) as usize] = whiskers(at) * smooth(LIPS.1 - 0.5, LIPS.1 + 1.0, ring);
                }
            }
        }
    }
    for (x, y) in (0..c * c).map(|i| (i % c, i / c)) {
        let (u, v) = (x as f32, y as f32);
        let bend = 5.0 * noise(vec3(u * 0.02, v * 0.03, 0.0), 0, 172);
        let hair = noise(vec3((u + bend) * 0.3, v * 0.035, 0.0), 0, 173) * 0.6 + noise(vec3((u - bend) * 0.55, v * 0.05, 0.0), 0, 174) * 0.4;
        let d = dense[(y * c + x) as usize];
        // Thin at its border, but none where its cards sink into the skin: their cut with it is ragged
        let alpha = (0.45 + (d - 0.42 + 0.5 * hair) * 1.6) * smooth(0.1, 0.24, d);
        set(BROWS.len() + 1, x, y, 0.42 + 0.3 * hair, alpha, alpha.clamp(0.0, 1.0) * (0.5 + 0.5 * hair));
    }
    if map == "nor" {
        const STEEP: f32 = 1.6;
        let (w, h) = (4 * c as i32, 2 * c as i32);
        let at = |x: i32, y: i32| high[(y.clamp(0, h - 1) * w + x.clamp(0, w - 1)) as usize];
        for (i, p) in out.pixels.as_chunks_mut::<4>().0.iter_mut().enumerate() {
            let (x, y) = (i as i32 % w, i as i32 / w);
            let n = vec3((at(x - 1, y) - at(x + 1, y)) * STEEP, (at(x, y + 1) - at(x, y - 1)) * STEEP, 1.0).normalize() * 0.5 + 0.5;
            *p = [(n.x * 255.0) as u8, (n.y * 255.0) as u8, (n.z * 255.0) as u8, 255];
        }
    }
    out
}

/// Puts a piece on, moved a little.
pub fn put_at(b: &mut B, name: &str, triangles: usize, by: Vec3) {
    let mut m = simplify(&piece(name).mesh, triangles);
    m.pos.iter_mut().for_each(|p| *p += by);
    b.mat_id(material(name));
    b.add_raw(m);
}

/// Puts a piece on.
pub fn put(b: &mut B, name: &str, triangles: usize) {
    b.mat_id(material(name));
    b.add_raw(simplify(&piece(name).mesh, triangles));
}

fn joint(h: &Human, bone: &str) -> Vec3 {
    let s = &h.skeleton;
    s.world(&s.bind())[s.find(bone)].translation.into()
}

fn eyes(h: &Human) -> Vec3 {
    (h.eye(true) + h.eye(false)) * 0.5
}

fn luma(c: Vec3) -> f32 {
    c.dot(vec3(0.2126, 0.7152, 0.0722))
}

struct Face {
    tint: Vec3,
    stubble: f32,
    /// Shaved hair on the skull
    scalp: f32,
    dirt: f32,
    scar: bool,
    size: u32,
}

/// Hair of any colour covers the scalp.
const PLAYER: Face = Face { tint: Vec3::ONE, stubble: 0.0, scalp: 0.5, dirt: 0.22, scar: false, size: 2048 };

/// Where a beard grows, `q` relative to the middle between the eyes: `whiskers` around a bare mouth.
pub fn beard_area(q: Vec3) -> f32 {
    let q = vec3(q.x.abs(), q.y, q.z);
    let lips = ((q - vec3(0.0, -0.066, -0.036)) / vec3(0.026, if q.y > -0.066 { 0.0068 } else { 0.0095 }, 0.024)).length();
    whiskers(q) * smooth(0.9, 1.25, lips)
}

/// The same across the mouth, for a beard that knows from the face where the lips are.
fn whiskers(q: Vec3) -> f32 {
    let q = vec3(q.x.abs(), q.y, q.z);
    let wobble = noise(q * 160.0, 0, 61) * 0.005;
    let top = -0.05 + 0.034 * smooth(-0.01, 0.05, q.z);
    let low = -0.135 - 0.012 * smooth(0.0, 0.05, q.z);
    smooth(top + 0.006, top - 0.01, q.y + wobble) * smooth(low - 0.012, low + 0.012, q.y + wobble) * smooth(0.075, 0.055, q.z) * smooth(0.12, 0.1, q.x)
}

fn skin(h: &'static Human, file: &str, f: Face) -> Piece {
    let src = Picture::open(&format!("skins/{file}"));
    let e = eyes(h);
    let wrist = joint(h, "hand_r");
    let painter = move |at: &Point| {
        let p = at.pos;
        let q = p - e;
        let m = vec3(q.x.abs(), q.y, q.z);
        let c0 = src.color(at.uv);
        let mut c = c0 * f.tint;
        let pores = worley(p * 900.0, 0, 62);
        let mut height = (pores.0 - 0.5) * 0.00008 + (luma(c0) - 0.4) * 0.0009;
        let mut rough = 0.72 + 0.07 * noise(p * 60.0, 0, 63);
        // Uneven complexion
        c *= Vec3::ONE + vec3(0.1, 0.02, 0.0) * fbm(p * 34.0, 3, 0, 64);
        let head = smooth(-0.17, -0.12, q.y) * smooth(0.22, 0.18, q.length());
        if head > 0.0 {
            let red = smooth(0.026, 0.008, m.distance(vec3(0.0, -0.036, -0.045))) * 0.8
                + smooth(0.034, 0.01, m.distance(vec3(0.048, -0.032, -0.012))) * 0.55
                + smooth(0.03, 0.012, m.distance(vec3(0.088, -0.012, 0.06))) * 0.7;
            c *= Vec3::ONE.lerp(vec3(1.12, 0.76, 0.7), red * head);
            let tired = smooth(0.03, 0.012, m.distance(vec3(0.033, -0.012, -0.012)));
            c *= Vec3::ONE.lerp(vec3(0.8, 0.7, 0.7), tired * head * 0.75);
            // Greasy forehead and nose
            let shine = smooth(0.03, 0.008, m.x) * smooth(-0.05, -0.03, q.y) * smooth(0.02, -0.02, q.z);
            rough -= 0.06 * shine * head;
            let lips = ((m - vec3(0.0, -0.066, -0.036)) / vec3(0.026, 0.0095, 0.024)).length();
            let lip = smooth(1.2, 0.8, lips) * head;
            // The source has them painted red
            c = c.lerp(luma(c) * if h.skeleton.name == "biped_woman" { vec3(1.55, 0.6, 0.58) } else { vec3(1.36, 0.74, 0.63) }, lip * 0.7);
            height += lip * noise(p * vec3(900.0, 120.0, 900.0), 0, 65) * 0.0001;
            let speck = smooth(0.0, 0.55, noise(p * 1150.0, 0, 66) + 0.35 * noise(p * 520.0, 0, 67));
            let beard = beard_area(q) * head * f.stubble;
            let line = 0.066 - 0.07 * smooth(-0.015, 0.045, q.z) + noise(p * 130.0, 0, 68) * 0.006;
            // Under a hair style it begins as a shadow
            let fade = if f.scalp > 0.6 { 0.007 } else { 0.014 };
            let scalp = smooth(line - fade, line + 0.007, q.y) * smooth(0.075, 0.07, m.x - 0.02 * smooth(0.0, 0.05, q.y)).max(smooth(0.02, 0.05, q.y)) * f.scalp * head;
            let hair = beard.max(scalp) * (0.42 + 0.4 * speck);
            c = c.lerp(vec3(0.028, 0.022, 0.018), hair);
            height += beard.max(scalp) * speck * 0.0001;
            rough += (0.85 - rough) * beard.max(scalp) * 0.7;
            if f.scar {
                let d = scratch(q, vec3(0.05, 0.012, -0.018), vec3(0.038, -0.075, -0.018)).min(scratch(q, vec3(-0.02, 0.045, -0.035), vec3(-0.045, 0.03, -0.025)));
                let cut = smooth(0.0045, 0.0015, d);
                c = c.lerp(c * vec3(1.25, 0.8, 0.75) + 0.03, cut * 0.9);
                height -= cut * 0.0006;
                rough -= cut * 0.15;
            }
        }
        // Dirt settles on the hands, the neck and in smears on the face.
        let hand = smooth(-0.12, 0.02, p.x.abs() - wrist.x);
        let neck = smooth(-0.1, -0.14, q.y) * smooth(-0.32, -0.2, q.y);
        let smear = smooth(0.05, 0.5, fbm(p * vec3(26.0, 14.0, 26.0), 4, 0, 69) + 0.35 * hand + 0.25 * neck - 0.12 * (1.0 - f.dirt));
        let grain = smooth(-0.2, 0.6, noise(p * 420.0, 0, 70) + smear);
        let dirt = smear * (0.35 + 0.4 * grain) * f.dirt;
        c = c.lerp(vec3(0.05, 0.037, 0.027), dirt);
        rough += (0.88 - rough) * dirt;
        Texel { color: c, rough: rough.clamp(0.5, 0.95), height, normal: at.nrm, metal: 0.0 }
    };
    Piece { mesh: h.part("body", &BTreeSet::new(), &|_, _| true), size: f.size, painter: Box::new(painter), relief: None }
}

/// How a garment's colour changes.
enum Dye {
    /// Multiplied after taking out this share of the saturation
    Tint(Vec3, f32),
    /// Replaces the colour and keeps shading and seams
    Into(Vec3),
    /// A light grey for the tint of a part. The print goes, being brighter than the second value
    Plain(f32, f32),
}

impl Dye {
    fn apply(&self, c: Vec3) -> Vec3 {
        let l = luma(c);
        match self {
            Self::Tint(tint, grey) => c.lerp(Vec3::splat(l), *grey) * *tint,
            Self::Plain(grey, most) => Vec3::splat(*grey * (0.75 + 0.25 * (l / most).min(1.0))),
            Self::Into(want) => *want * (0.45 + 0.75 * (l / (l + 0.09)) / 0.6),
        }
    }
}

struct Cloth {
    top: Dye,
    legs: Dye,
    grime: f32,
    blood: f32,
}

/// Creases that gather around joints, in metres.
fn creases(p: Vec3, joints: &[(Vec3, Vec3, f32)]) -> f32 {
    let mut sum = 0.0;
    for (i, &(at, along, reach)) in joints.iter().enumerate() {
        for side in [1.0f32, -1.0] {
            let m = vec3(side, 1.0, 1.0);
            let d = p - at * m;
            let w = smooth(reach, reach * 0.2, d.length());
            if w <= 0.0 {
                continue;
            }
            let along = along * m;
            let f = d.dot(along);
            let q = (d - along * f) * 9.0 + along * f * 34.0 + Vec3::splat(noise(d * 11.0, 0, 71) * 0.9);
            sum += w * (1.0 - noise(q, 0, 72 + i as u32).abs() * 2.4).max(-0.6);
        }
    }
    sum
}

fn suit(h: &'static Human, item: &str, size: u32, cloth: Cloth) -> Piece {
    let dir = format!("clothes/{item}/{item}");
    let (mesh, _) = h.wear(&format!("{PACK}/{dir}.mhclo")).unwrap_or_else(|e| panic!("{item}: {e}"));
    let src = Picture::open(&format!("{dir}_diffuse.png"));
    let waist = joint(h, "hips").y + 0.02;
    let (hers, plain) = (item.starts_with("female"), matches!(cloth.top, Dye::Plain(..)));
    let limb = |a: &str, b: &str| {
        let (a, b) = (joint(h, a), joint(h, b));
        (b, (b - a).normalize())
    };
    let (knee, shin) = limb("upper_leg_r", "lower_leg_r");
    let (elbow, fore) = limb("upper_arm_r", "lower_arm_r");
    let (ankle, _) = limb("lower_leg_r", "foot_r");
    let (wrist, _) = limb("lower_arm_r", "hand_r");
    let groin = joint(h, "upper_leg_r");
    let shoulder = joint(h, "upper_arm_r");
    let joints = [(knee, shin, 0.2), (elbow, fore, 0.17), (groin, vec3(-0.6, 0.8, 0.0).normalize(), 0.17), (ankle, shin, 0.17), (wrist, fore, 0.12), (shoulder - vec3(0.0, 0.08, 0.0), vec3(0.5, 0.85, 0.0).normalize(), 0.16)];
    let painter = move |at: &Point| {
        let p = at.pos;
        let c0 = src.color(at.uv);
        // The shirt gets the tint of a part of its own, so not a texel of the jeans may be taken for it
        let legs = if plain {
            f32::from(if hers { at.uv.y > 0.435 && at.uv.x < 0.76 } else { (0.35..0.708).contains(&at.uv.x) })
        } else { smooth(waist + 0.012, waist - 0.012, p.y) * smooth(0.34, 0.3, p.x.abs()) };
        let mut c = cloth.top.apply(c0).lerp(cloth.legs.apply(c0), legs);
        let fold = creases(p, &joints);
        let mut height = fold * 0.0032 + fbm(p * 26.0, 3, 0, 73) * 0.0012;
        c *= 1.0 + 0.16 * fold.clamp(-1.0, 1.0);
        // Threadbare on what sticks out
        let q = vec3(p.x.abs(), p.y, p.z);
        let rub = smooth(0.13, 0.03, q.distance(knee - vec3(0.0, 0.0, 0.07))) + smooth(0.12, 0.03, q.distance(elbow + vec3(0.0, 0.0, 0.05)));
        c = c.lerp(c * 1.5 + 0.015, (rub * (0.4 + 0.6 * noise(p * 60.0, 0, 74))).clamp(0.0, 0.7));
        let mottled = fbm(p * 5.0, 4, 0, 75);
        c *= 1.0 + 0.3 * mottled;
        // Grime: cuffs, hems, pockets, then stains anywhere
        let cuff = smooth(0.12, 0.0, q.distance(wrist)) + smooth(0.16, 0.0, (p.y - ankle.y - 0.05).abs()) * legs;
        let stain = smooth(0.12, 0.42, fbm(p * 11.0, 5, 0, 76) + 0.22 * cuff);
        c = c.lerp(vec3(0.034, 0.027, 0.02), (stain * 0.55 + cuff * 0.3).min(0.85) * cloth.grime.min(1.0));
        // Oil in darker drops
        let (d1, _) = worley(p * 13.0, 0, 77);
        c *= 1.0 - 0.45 * smooth(0.2, 0.12, d1 + 0.09 * noise(p * 70.0, 0, 78)) * cloth.grime.min(1.0);
        // Dried mud from the ground up
        let splash = smooth(0.55, 0.0, (p.y - ankle.y) / (knee.y - ankle.y) * 0.75 + 0.5 * fbm(p * 19.0, 4, 0, 79));
        let mud = (splash * cloth.grime).min(0.9);
        c = c.lerp(vec3(0.115, 0.088, 0.06) * (0.8 + 0.4 * noise(p * 90.0, 0, 80)), mud * 0.8);
        height += mud * 0.0006;
        let red = smooth(0.18, 0.4, fbm(p * vec3(8.0, 5.0, 8.0) + 4.0, 4, 0, 81)) * cloth.blood;
        c = c.lerp(vec3(0.045, 0.009, 0.006), red.min(0.85));
        // The weave, as far as the texture carries it
        height += strands(p, Vec3::Y, 0.0016, 0.012, 82) * 0.00012;
        Texel { color: c.max(Vec3::splat(0.004)), rough: (0.92 - 0.25 * red).clamp(0.4, 1.0), height, normal: at.nrm, metal: 0.0 }
    };
    let relief = Some(Picture::open(&format!("{dir}_normal.png")));
    Piece { mesh, size, painter: Box::new(painter), relief }
}

/// Meshes shapes that follow the skeleton and gives them uvs.
fn sculpted(h: &Human, shapes: &[Shape], soft: f32, cell: f32, triangles: usize, size: u32, tune: impl FnOnce(&mut Sculpture)) -> (MeshData, Sculpture) {
    let mut body = Sculpture::new(shapes, h.skeleton.bones.len(), |n| h.skeleton.find(n), soft);
    tune(&mut body);
    let mut mesh = simplify(&body.surface(cell), triangles);
    body.skin(&mut mesh);
    unwrap(&mut mesh, size, &|_| 1.0);
    (mesh, body)
}

/// Light that reaches a point between folds and straps.
fn openness(body: &Sculpture, p: Vec3, n: Vec3) -> f32 {
    let near = (body.field(p + n * 0.008) / 0.008).clamp(0.0, 1.0);
    let far = (body.field(p + n * 0.03) / 0.03).clamp(0.0, 1.0);
    0.3 + 0.7 * near * (0.35 + 0.65 * far)
}

/// How sharp an outer edge is.
fn ridge(body: &Sculpture, p: Vec3, n: Vec3, d: f32) -> f32 {
    (1.0 + body.field(p - n * d) / d).clamp(0.0, 1.0)
}

fn dirty(p: Vec3, c: Vec3, amount: f32) -> Vec3 {
    let stain = smooth(0.0, 0.45, fbm(p * 14.0, 5, 0, 85));
    c * (1.0 + 0.25 * fbm(p * 6.0, 3, 0, 86)) * (1.0 - stain * 0.55 * amount) + vec3(0.02, 0.015, 0.01) * stain * amount
}

/// Coarse cloth: threads one way or the other, fraying and dirt.
fn canvas(p: Vec3, n: Vec3, color: Vec3, dirt: f32) -> (Vec3, f32) {
    let across = n.any_orthonormal_vector();
    let (a, b) = (strands(p, across, 0.0014, 0.016, 87), strands(p, n.cross(across), 0.0014, 0.016, 88));
    let c = dirty(p, color * (1.0 + 0.16 * a + 0.16 * b), dirt);
    (c, (a + b) * 0.00016 + fbm(p * 45.0, 3, 0, 89) * 0.0008)
}

/// Knitted ribs around the vertical axis through `c`.
fn knit(p: Vec3, c: Vec3, color: Vec3, dirt: f32) -> (Vec3, f32) {
    let d = p - c;
    let rib = (d.x.atan2(d.z) * 62.0).sin();
    let row = (p.y * 1500.0 + rib * 1.4).sin();
    let fuzz = noise(p * 800.0, 0, 90);
    (dirty(p, color * (0.86 + 0.2 * rib + 0.1 * row + 0.16 * fuzz), dirt), rib * 0.0007 + row * 0.00022 + fuzz * 0.00015)
}

fn folded(p: Vec3) -> f32 {
    let q = p * vec3(16.0, 30.0, 16.0) + noise(p * 7.0, 0, 91) * 1.6;
    -(1.0 - noise(q, 0, 92).abs() * 2.2).max(0.0) * 0.0075 + fbm(p * 13.0, 2, 0, 93) * 0.006
}

/// A closed loop of cloth, `tilt` raises the back.
#[allow(clippy::too_many_arguments)]
fn ring(v: &mut Vec<Shape>, bone: &str, c: Vec3, rx: f32, rz: f32, tilt: f32, r: f32, k: f32) {
    let n = 16;
    let at = |i: usize| {
        let a = i as f32 / n as f32 * std::f32::consts::TAU;
        c + vec3(a.sin() * rx, a.cos() * tilt, a.cos() * rz)
    };
    for i in 0..n {
        let wobble = 1.0 + 0.16 * noise(at(i) * 21.0, 0, 94);
        v.push(s(bone, at(i).into(), at(i + 1).into(), r * wobble, r * wobble).k(k));
    }
}

fn hood() -> Piece {
    let h = &CAST.raider;
    let e = eyes(h);
    let q = |x: f32, y: f32, z: f32| (e + vec3(x, y, z)).to_array();
    let mut v = vec![
        s("head", q(0.0, 0.05, 0.05), q(0.0, 0.0, 0.075), 0.122, 0.132).sq(0.87, 1.0, 1.02),
        s("head", q(0.0, 0.13, 0.07), q(0.0, 0.1, 0.15), 0.06, 0.05).k(0.09),
        s("neck", q(0.0, -0.05, 0.09), q(0.0, -0.17, 0.09), 0.1, 0.12).sq(0.95, 1.0, 0.9).k(0.06),
        s("head", q(0.0, 0.03, 0.035), q(0.0, -0.01, -0.25), 0.113, 0.1).sq(0.83, 1.08, 1.0).k(0.012).cut(),
    ];
    // Hem around the face
    let hem: Vec<Vec3> = (0..=14)
        .map(|i| {
            let a = (i as f32 / 14.0 * 2.0 - 1.0) * 2.55;
            e + vec3(a.sin() * 0.094, 0.028 + a.cos() * 0.125, -0.028 - 0.02 * a.cos() + 0.015 * a.sin().abs())
        })
        .collect();
    for w in hem.windows(2) {
        v.push(s("head", w[0].into(), w[1].into(), 0.0115, 0.0115).k(0.012));
    }
    let neck = e.with_y(e.y - 0.155) + vec3(0.0, 0.0, 0.115);
    ring(&mut v, "neck", neck, 0.088, 0.1, 0.02, 0.03, 0.022);
    ring(&mut v, "chest", neck - vec3(0.0, 0.032, 0.0), 0.118, 0.118, 0.018, 0.032, 0.022);
    let shoulder = joint(h, "upper_arm_r");
    v.push(s("chest", [0.07, neck.y - 0.05, 0.0], [shoulder.x - 0.005, shoulder.y + 0.03, 0.005], 0.075, 0.055).sq(1.0, 0.62, 1.45).k(0.05).pair());
    v.push(s("chest", [0.0, neck.y - 0.06, -0.085], [0.015, neck.y - 0.2, -0.125], 0.12, 0.045).sq(1.0, 1.0, 0.32).k(0.04));
    v.push(s("chest", [0.0, neck.y - 0.06, 0.085], [-0.01, neck.y - 0.22, 0.125], 0.14, 0.09).sq(1.0, 1.0, 0.32).k(0.04));
    let (mesh, body) = sculpted(h, &v, 0.05, 0.0042, 5200, 1024, |b| b.ripple = folded);
    let painter = move |at: &Point| {
        let normal = body.normal(at.pos, 0.003);
        let (c, height) = canvas(at.pos, normal, vec3(0.155, 0.122, 0.078), 0.9);
        let edge = ridge(&body, at.pos, normal, 0.007);
        let c = c.lerp(c * 1.5 + 0.02, edge * 0.5) * openness(&body, at.pos, normal);
        Texel { color: c, rough: 0.95, height, normal, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

fn beanie() -> Piece {
    let h = &CAST.raider;
    let e = eyes(h);
    let q = |x: f32, y: f32, z: f32| (e + vec3(x, y, z)).to_array();
    let mut v = vec![
        s("head", q(0.0, 0.055, 0.03), q(0.0, 0.068, 0.085), 0.093, 0.096).sq(0.93, 1.0, 1.06),
        s("head", q(0.0, 0.13, 0.1), q(0.0, 0.12, 0.12), 0.05, 0.05).k(0.05),
        s("head", q(0.0, -0.06, 0.0), q(0.0, -0.09, 0.07), 0.112, 0.118).k(0.004).cut(),
    ];
    ring(&mut v, "head", e + vec3(0.0, 0.05, 0.054), 0.087, 0.104, -0.022, 0.0135, 0.008);
    ring(&mut v, "head", e + vec3(0.0, 0.066, 0.055), 0.087, 0.103, -0.022, 0.0125, 0.008);
    // Scarf, wound twice, with a hanging end
    let neck = e.with_y(e.y - 0.15) + vec3(0.0, 0.0, 0.112);
    ring(&mut v, "neck", neck + vec3(0.0, -0.004, 0.0), 0.08, 0.092, 0.028, 0.027, 0.01);
    ring(&mut v, "neck", neck - vec3(0.0, 0.033, 0.002), 0.095, 0.102, 0.012, 0.03, 0.01);
    v.push(s("chest", [0.035, neck.y - 0.045, -0.115], [0.06, neck.y - 0.26, -0.15], 0.042, 0.05).sq(1.0, 1.0, 0.42).k(0.03));
    let (mesh, body) = sculpted(h, &v, 0.04, 0.0036, 4600, 1024, |b| {
        b.ripple = |p| if p.y > 1.63 { fbm(p * 30.0, 2, 0, 95) * 0.0025 } else { folded(p) * 0.8 };
    });
    let split = e.y - 0.06;
    let painter = move |at: &Point| {
        let normal = body.normal(at.pos, 0.003);
        let (c, height) = if at.pos.y > split {
            knit(at.pos, e + vec3(0.0, 0.0, 0.06), vec3(0.055, 0.058, 0.062), 0.7)
        } else {
            canvas(at.pos, normal, vec3(0.105, 0.032, 0.022), 0.9)
        };
        Texel { color: c * openness(&body, at.pos, normal), rough: 0.96, height, normal, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Part of the skin moved outwards; its border sinks into the skin.
fn cover(h: &Human, out: f32, soften: usize, bare: &BTreeSet<usize>, keep: &dyn Fn(Vec3, usize) -> bool) -> MeshData {
    let mut m = h.part("body", bare, keep);
    let key = |p: Vec3| (p * 20000.0).round().as_ivec3();
    let mut edges = std::collections::HashMap::new();
    let mut around: std::collections::HashMap<glam::IVec3, Vec<glam::IVec3>> = std::collections::HashMap::new();
    for tri in m.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (key(m.pos[tri[k] as usize]), key(m.pos[tri[(k + 1) % 3] as usize]));
            let id = if (a.x, a.y, a.z) < (b.x, b.y, b.z) { (a, b) } else { (b, a) };
            *edges.entry(id).or_insert(0) += 1;
            around.entry(a).or_default().push(b);
            around.entry(b).or_default().push(a);
        }
    }
    let rim: std::collections::HashSet<glam::IVec3> = edges.iter().filter(|e| *e.1 == 1).flat_map(|e| [e.0.0, e.0.1]).collect();
    let mut place: std::collections::HashMap<glam::IVec3, Vec3> =
        m.pos.iter().zip(&m.nrm).map(|(p, n)| (key(*p), *p + *n * if rim.contains(&key(*p)) { -0.002 } else { out })).collect();
    for _ in 0..soften {
        place = place
            .iter()
            .map(|(k, p)| {
                let ring = &around[k];
                let mean = ring.iter().map(|n| place[n]).sum::<Vec3>() / ring.len() as f32;
                (*k, if rim.contains(k) { *p } else { p.lerp(mean, 0.5) })
            })
            .collect();
    }
    for p in &mut m.pos {
        *p = place[&key(*p)];
    }
    m
}

/// Balaclava
fn knit_mask() -> Piece {
    let h = &CAST.raider;
    let e = eyes(h);
    let skull: Vec<usize> = FACE.iter().chain(&["neck"]).map(|n| h.skeleton.find(n)).collect();
    let mut mesh = cover(h, 0.0065, 3, &BTreeSet::new(), &|p, bone| {
        let q = p - e;
        let slit = (q.x / 0.062).powi(2) + ((q.y - 0.006) / 0.021).powi(2);
        skull.contains(&bone) && q.y > -0.215 && !(slit < 1.0 && q.z < 0.03)
    });
    h.still(&mut mesh);
    let painter = move |at: &Point| {
        let (c, height) = knit(at.pos, e + vec3(0.0, 0.0, 0.05), vec3(0.04, 0.041, 0.036), 0.8);
        // Damp where he breathes
        let damp = smooth(0.05, 0.02, at.pos.distance(e + vec3(0.0, -0.066, -0.04)));
        Texel { color: c * (1.0 - 0.4 * damp), rough: 0.95 - 0.2 * damp, height, normal: at.nrm, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

fn gloves() -> Piece {
    let h = &CAST.raider;
    let hand: Vec<usize> = hand_bones().iter().map(String::as_str).chain(["lower_arm_l", "lower_arm_r", "twist_l", "twist_r"]).map(|n| h.skeleton.find(n)).collect();
    let wrist = joint(h, "hand_r");
    // The finger tips stay bare.
    let reach = ["index2_r", "middle2_r", "ring2_r", "little2_r"].map(|n| joint(h, n)).iter().sum::<Vec3>() / 4.0;
    let mesh = cover(h, 0.0028, 1, &BTreeSet::new(), &|p, bone| hand.contains(&bone) && p.x.abs() > wrist.x - 0.05 && p.x.abs() < reach.x + 0.012);
    let painter = move |at: &Point| {
        let p = at.pos;
        let grain = worley(p * 380.0, 0, 96);
        let c = dirty(p, vec3(0.062, 0.042, 0.027) * (0.8 + 0.4 * (grain.1 - grain.0)), 0.8);
        let worn = smooth(0.1, 0.5, fbm(p * 50.0, 3, 0, 97));
        Texel { color: c.lerp(c * 1.9, worn * 0.6), rough: 0.7 + 0.15 * worn, height: (grain.1 - grain.0) * 0.00025, normal: at.nrm, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Whole gloves on the hands of `h`, for a made body, whose arms end above the wrist (`body::handless`).
fn mitts(h: &'static Human, leather: Vec3, thick: f32) -> Piece {
    let hand: Vec<usize> = hand_bones().iter().map(String::as_str).chain(["lower_arm_l", "lower_arm_r", "twist_l", "twist_r"]).map(|n| h.skeleton.find(n)).collect();
    let seam = Seam::wrist(h, false);
    let along = move |p: Vec3| seam.beyond(vec3(p.x.abs(), p.y, p.z));
    // The cuff goes into the sleeve
    let mut mesh = cover(h, thick, 1, &BTreeSet::new(), &|p, bone| hand.contains(&bone) && along(p) > -LAP);
    // With a straight edge: where the made sleeve is short or narrow, the cuff shows
    for p in &mut mesh.pos {
        let back = -LAP - along(*p);
        if back > 0.0 {
            *p += vec3(seam.dir.x * p.x.signum(), seam.dir.y, seam.dir.z) * back;
        }
    }
    let painter = move |at: &Point| {
        let p = at.pos;
        let grain = worley(p * 380.0, 0, 96);
        let c = dirty(p, leather * (0.8 + 0.4 * (grain.1 - grain.0)), 0.8);
        let worn = smooth(0.1, 0.5, fbm(p * 50.0, 3, 0, 97));
        // A hem around the wrist
        let hem = smooth(0.006, 0.003, (along(p) - 0.016).abs());
        Texel { color: c.lerp(c * 1.9, worn * 0.6) * (1.0 - 0.35 * hem), rough: 0.7 + 0.15 * worn, height: (grain.1 - grain.0) * 0.00025 + hem * 0.0012, normal: at.nrm, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Rags wound around forearms and shins
fn wraps() -> Piece {
    let h = &CAST.raider;
    let mut v = Vec::new();
    let mut wind = |bone: &str, a: Vec3, b: Vec3, ra: f32, rb: f32, turns: usize| {
        let axis = (b - a).normalize();
        let (x, y) = axis.any_orthonormal_pair();
        let steps = turns * 9;
        let at = |i: usize| {
            let f = i as f32 / steps as f32;
            let ang = f * turns as f32 * std::f32::consts::TAU;
            a.lerp(b, f) + (x * ang.cos() + y * ang.sin()) * (ra + (rb - ra) * f)
        };
        for i in 0..steps {
            v.push(s(bone, at(i).into(), at(i + 1).into(), 0.0125, 0.0125).k(0.004).pair());
        }
        // Cloth below the turns
        v.push(s(bone, a.into(), b.into(), ra + 0.004, rb + 0.004).k(0.006).pair());
    };
    let (elbow, wrist) = (joint(h, "lower_arm_r"), joint(h, "hand_r"));
    wind("lower_arm_r", elbow.lerp(wrist, 0.3), elbow.lerp(wrist, 0.64), 0.05, 0.043, 3);
    wind("twist_r", elbow.lerp(wrist, 0.64), elbow.lerp(wrist, 0.98), 0.043, 0.036, 3);
    let (knee, ankle) = (joint(h, "lower_leg_r"), joint(h, "foot_r"));
    let back = vec3(0.0, 0.0, 0.012);
    wind("lower_leg_r", knee.lerp(ankle, 0.42) + back, knee.lerp(ankle, 0.93) + back * 0.5, 0.078, 0.062, 5);
    let (mesh, body) = sculpted(h, &v, 0.05, 0.004, 4200, 1024, |b| b.ripple = |p| fbm(p * 40.0, 2, 0, 98) * 0.003);
    let painter = move |at: &Point| {
        let normal = body.normal(at.pos, 0.002);
        let (c, height) = canvas(at.pos, normal, vec3(0.2, 0.168, 0.12), 1.0);
        Texel { color: c * openness(&body, at.pos, normal), rough: 0.95, height, normal, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

fn front(h: &Human, x: f32, y: f32, side: f32) -> f32 {
    h.support(Vec3::Z * side, &|p| (p.x - x).abs() < 0.03 && (p.y - y).abs() < 0.03).z
}

/// Webbing with rows of stitches, for vests and bags.
fn cordura(p: Vec3, color: Vec3) -> (Vec3, f32) {
    let row = (p.y / 0.026).fract();
    let band = smooth(0.0, 0.08, row) * smooth(0.62, 0.54, row);
    let stitch = if (p.x / 0.033).fract().abs() < 0.12 { band } else { 0.0 };
    let (c, h) = canvas(p, Vec3::Z, color, 0.75);
    (c * (0.88 + 0.16 * band) * (1.0 - 0.35 * stitch), h * 0.6 + band * 0.0011 - stitch * 0.0008)
}

fn rig() -> Piece {
    let h = &CAST.raider;
    let y = joint(h, "chest").y;
    let (zf, zb) = (front(h, 0.05, y + 0.1, -1.0) - 0.028, front(h, 0.05, y + 0.1, 1.0) + 0.026);
    let mut v = vec![
        block("chest", [0.0, y + 0.075, zf], [0.142, 0.135, 0.019], 0.017).group(1),
        block("chest", [0.0, y + 0.085, zb], [0.15, 0.16, 0.02], 0.018).group(2),
        // Cummerbund and shoulder pads
        s("spine", [0.142, y - 0.01, zf + 0.02], [0.175, y - 0.01, 0.0], 0.05, 0.05).sq(0.35, 1.0, 1.0).k(0.02).group(3).pair(),
        s("spine", [0.175, y - 0.01, 0.0], [0.142, y - 0.01, zb - 0.02], 0.05, 0.05).sq(0.35, 1.0, 1.0).k(0.02).group(3).pair(),
    ];
    let top = joint(h, "neck").y;
    let over = [vec3(0.095, y + 0.19, zf), vec3(0.1, top - 0.02, zf + 0.055), vec3(0.102, top + 0.022, -0.005), vec3(0.1, top - 0.005, zb - 0.06), vec3(0.095, y + 0.22, zb)];
    for w in spline(&over, 3).windows(2) {
        v.push(s("chest", w[0].into(), w[1].into(), 0.021, 0.021).sq(1.35, 0.85, 0.85).k(0.012).group(4).pair());
    }
    for (i, x) in [-0.088f32, 0.0, 0.088].into_iter().enumerate() {
        v.push(block("spine", [x, y - 0.012, zf - 0.034], [0.036, 0.072, 0.018], 0.01).group(5 + i));
        // Flaps
        v.push(block("spine", [x, y + 0.048, zf - 0.04], [0.0375, 0.02, 0.0175], 0.008).group(8 + i));
    }
    v.push(block("chest", [0.082, y + 0.15, zf - 0.027], [0.044, 0.034, 0.014], 0.009).group(11));
    v.push(block("chest", [-0.09, y + 0.145, zf - 0.032], [0.026, 0.05, 0.018], 0.008).group(12));
    let (mesh, body) = sculpted(h, &v, 0.03, 0.0038, 4600, 1024, |b| {
        b.crease = 0.004;
        b.ripple = |p| fbm(p * 17.0, 3, 0, 99) * 0.0032;
    });
    let radio = vec3(-0.09, y + 0.16, zf - 0.04);
    let painter = move |at: &Point| {
        let p = at.pos;
        let normal = body.normal(p, 0.0025);
        let (c, mut height) = cordura(p, vec3(0.083, 0.08, 0.05));
        if p.distance(radio) < 0.05 {
            height *= 0.4;
        }
        let edge = ridge(&body, p, normal, 0.006);
        let c = c.lerp(c * 1.7 + 0.012, edge * smooth(-0.1, 0.4, noise(p * 40.0, 0, 100)) * 0.8) * openness(&body, p, normal);
        Texel { color: c, rough: 0.9, height, normal, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

fn bag() -> Piece {
    let h = &CAST.raider;
    let y = joint(h, "chest").y;
    let z = front(h, 0.06, y + 0.1, 1.0) + 0.045;
    let v = vec![
        block("chest", [0.0, y + 0.02, z + 0.07], [0.145, 0.205, 0.078], 0.06).group(1),
        block("chest", [0.0, y + 0.2, z + 0.075], [0.152, 0.05, 0.092], 0.04).group(2),
        block("chest", [0.0, y - 0.045, z + 0.16], [0.105, 0.095, 0.034], 0.03).group(3),
        block("chest", [0.158, y - 0.05, z + 0.065], [0.032, 0.085, 0.05], 0.028).group(4),
        block("chest", [-0.158, y - 0.07, z + 0.065], [0.03, 0.065, 0.05], 0.028).group(4),
        // Bedroll below, tarp on top
        s("chest", [-0.18, y - 0.255, z + 0.07], [0.18, y - 0.25, z + 0.075], 0.062, 0.064).group(5),
        s("chest", [-0.15, y + 0.285, z + 0.065], [0.16, y + 0.28, z + 0.07], 0.045, 0.047).group(6),
    ];
    let (mesh, body) = sculpted(h, &v, 0.03, 0.0062, 3600, 1024, |b| {
        b.crease = 0.008;
        b.ripple = |p| folded(p * 0.8) * 1.1;
    });
    let painter = move |at: &Point| {
        let p = at.pos;
        let normal = body.normal(p, 0.004);
        let (color, plain) = if p.y < y - 0.19 {
            (vec3(0.155, 0.14, 0.115), true)
        } else if p.y > y + 0.238 {
            (vec3(0.05, 0.068, 0.074), true)
        } else {
            (vec3(0.098, 0.078, 0.047), false)
        };
        let (mut c, mut height) = canvas(p, normal, color, 0.9);
        // Straps with a buckle each
        for x in [-0.075f32, 0.075] {
            let d = (p.x - x).abs();
            let strap = smooth(0.013, 0.0115, d) * smooth(0.0, 0.3, normal.z.max(normal.y.abs()) - 0.2);
            c = c.lerp(vec3(0.035, 0.03, 0.025) * (1.0 + 0.3 * noise(p * 300.0, 0, 101)), strap);
            height += strap * 0.0022 - smooth(0.016, 0.0135, d) * smooth(0.0115, 0.0135, d) * 0.001;
        }
        if !plain {
            let edge = ridge(&body, p, normal, 0.012);
            c = c.lerp(c * 1.5 + 0.01, edge * 0.6);
        }
        Texel { color: c * openness(&body, p, normal), rough: 0.93, height, normal, metal: 0.0 }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Painted steel that has been hit, scraped and rained on.
fn plate(body: &Sculpture, p: Vec3, normal: Vec3, paint: Vec3) -> Texel {
    let edge = ridge(body, p, normal, 0.007);
    let open = openness(body, p, normal);
    let chips = smooth(0.32, 0.4, fbm(p * 24.0, 5, 0, 110) + edge * 0.62 + (1.0 - open) * 0.1);
    let halo = smooth(0.18, 0.4, fbm(p * 24.0, 5, 0, 110) + edge * 0.62 + (1.0 - open) * 0.35);
    let run = smooth(0.1, 0.5, noise(p * vec3(55.0, 5.0, 55.0), 0, 111) + 0.4 * fbm(p * 9.0, 3, 0, 112));
    let rust = vec3(0.13, 0.047, 0.018).lerp(vec3(0.06, 0.024, 0.013), smooth(-0.4, 0.5, fbm(p * 60.0, 3, 0, 113)));
    let bare = smooth(0.55, 0.85, edge) * smooth(-0.2, 0.3, noise(p * 80.0, 0, 114));
    let mut c = dirty(p, paint, 0.7);
    c = c.lerp(rust, (halo * 0.75 + run * 0.3).min(0.9));
    c = c.lerp(rust * 0.8, chips * 0.7).lerp(vec3(0.33, 0.32, 0.3), bare);
    let groove = smooth(0.0011, 0.0004, scratch_field(p));
    c = c.lerp(vec3(0.28, 0.27, 0.25), groove * 0.7);
    Texel {
        color: c * (0.35 + 0.65 * open),
        rough: (0.62 + 0.25 * chips - 0.25 * bare).clamp(0.3, 0.95),
        height: -chips * 0.0005 - groove * 0.0003 + fbm(p * 11.0, 2, 0, 115) * 0.0018,
        normal,
        metal: (bare + groove * 0.7).min(1.0),
    }
}

/// Distance to the nearest of many random scrapes.
fn scratch_field(p: Vec3) -> f32 {
    let q = p * vec3(9.0, 9.0, 9.0);
    let warp = vec3(noise(q, 0, 116), noise(q, 0, 117), noise(q, 0, 118));
    let line = noise(vec3((p.x * 0.8 + p.y) * 90.0, (p.x - p.y * 0.8) * 4.0, p.z * 6.0) + warp, 0, 119).abs();
    line * 0.012 + 0.004 * smooth(0.35, 0.1, fbm(p * 7.0, 3, 0, 120))
}

fn armor_heavy() -> Piece {
    let h = &CAST.heavy;
    let y = joint(h, "chest").y;
    let hips = joint(h, "hips").y;
    let (zf, zb) = (front(h, 0.05, y + 0.12, -1.0) - 0.066, front(h, 0.05, y + 0.12, 1.0) + 0.045);
    let belly = front(h, 0.0, y - 0.08, -1.0) - 0.068;
    let mut v = vec![
        block("chest", [0.0, y + 0.125, zf], [0.162, 0.112, 0.016], 0.011).group(1),
        s("chest", [0.0, y + 0.11, zf - 0.006], [0.0, y + 0.16, zf - 0.004], 0.13, 0.12).sq(1.0, 0.7, 0.17).k(0.02).group(1),
        block("chest", [0.0, y + 0.1, zb], [0.172, 0.17, 0.014], 0.011).group(2),
        block("spine", [0.0, y - 0.045, belly - 0.004], [0.142, 0.047, 0.012], 0.009).group(3),
        block("spine", [0.0, y - 0.122, belly + 0.002], [0.132, 0.045, 0.012], 0.009).group(4),
        block("hips", [0.0, hips - 0.03, front(h, 0.0, hips, -1.0) - 0.06], [0.075, 0.095, 0.01], 0.008).group(5),
    ];
    // Shoulders: three lames
    let ua = joint(h, "upper_arm_r");
    let down = (joint(h, "lower_arm_r") - ua).normalize();
    for (i, (f, r)) in [(0.02f32, 0.132f32), (0.066, 0.123), (0.112, 0.113)].into_iter().enumerate() {
        let c = ua + down * f + vec3(0.004, 0.014, 0.0);
        v.push(s("upper_arm_r", c.into(), (c + down * 0.022).into(), r, r * 0.96).sq(0.92, 1.0, 1.0).group(6 + i).pair());
    }
    let (la, hand) = (joint(h, "lower_arm_r"), joint(h, "hand_r"));
    v.push(s("lower_arm_r", la.lerp(hand, 0.2).into(), la.lerp(hand, 0.86).into(), 0.082, 0.063).group(9).pair());
    v.push(s("lower_arm_r", (la + vec3(0.0, 0.0, 0.02)).into(), la.lerp(hand, 0.1).into(), 0.078, 0.076).group(10).pair());
    let (hip, knee, foot) = (joint(h, "upper_leg_r"), joint(h, "lower_leg_r"), joint(h, "foot_r"));
    let thigh = |f: f32, z: f32| (hip.lerp(knee, f) + vec3(0.014, 0.0, z)).to_array();
    v.push(s("upper_leg_r", thigh(0.3, -0.055), thigh(0.72, -0.055), 0.098, 0.084).sq(1.05, 1.0, 0.8).group(11).pair());
    v.push(s("lower_leg_r", (knee + vec3(0.0, 0.02, -0.05)).into(), (knee + vec3(0.0, -0.03, -0.056)).into(), 0.066, 0.063).sq(1.1, 1.0, 0.7).group(12).pair());
    let shin = |f: f32| (knee.lerp(foot, f) + vec3(0.0, 0.0, -0.026)).to_array();
    v.push(s("lower_leg_r", shin(0.24), shin(0.86), 0.082, 0.067).sq(1.02, 1.0, 0.85).group(13).pair());
    let (mesh, body) = sculpted(h, &v, 0.02, 0.0048, 7600, 2048, |b| b.crease = 0.003);
    let painter = move |at: &Point| {
        let p = at.pos;
        let normal = body.normal(p, 0.002);
        // Scavenged from different things
        let color = if p.y < hip.y - 0.02 {
            vec3(0.1, 0.095, 0.085)
        } else if p.x.abs() > 0.19 {
            vec3(0.13, 0.115, 0.07)
        } else if p.z > 0.0 {
            vec3(0.085, 0.09, 0.075)
        } else {
            vec3(0.075, 0.08, 0.052)
        };
        let mut x = plate(&body, p, normal, color);
        // Weld seam across the breast plate
        let bead = (p.y - y - 0.085 - 0.18 * p.x).abs();
        if p.z < zf + 0.03 && p.x.abs() < 0.15 {
            let on = smooth(0.0065, 0.003, bead);
            x.height += on * (0.0016 + 0.0006 * (p.x * 900.0).sin());
            x.color = x.color.lerp(vec3(0.07, 0.062, 0.06), on * 0.7);
        }
        x
    };
    Piece { mesh, size: 2048, painter: Box::new(painter), relief: None }
}

fn helmet_heavy() -> Piece {
    let h = &CAST.heavy;
    let e = eyes(h);
    let q = |x: f32, y: f32, z: f32| (e + vec3(x, y, z)).to_array();
    let v = vec![
        s("head", q(0.0, 0.045, 0.03), q(0.0, 0.05, 0.08), 0.113, 0.118).sq(0.92, 1.0, 1.02).group(1),
        s("head", q(0.0, -0.03, 0.09), q(0.0, -0.075, 0.095), 0.108, 0.118).sq(0.94, 0.9, 0.95).k(0.03).group(1),
        s("head", q(0.0, -0.085, 0.02), q(0.0, -0.13, 0.03), 0.095, 0.098).sq(0.85, 0.8, 1.0).k(0.02).group(1).cut(),
        // Welded face plate, bent along the middle
        block("head", q(0.0, -0.028, -0.066), [0.05, 0.102, 0.011], 0.008).group(2),
        s("head", q(0.03, 0.05, -0.066), q(0.03, -0.11, -0.056), 0.045, 0.036).sq(1.0, 1.0, 0.3).k(0.02).group(2).pair(),
        s("head", q(0.06, 0.04, -0.045), q(0.055, -0.1, -0.035), 0.042, 0.034).sq(0.6, 1.0, 1.0).k(0.03).group(2).pair(),
        s("head", q(0.095, 0.02, 0.02), q(0.095, -0.05, 0.02), 0.032, 0.03).sq(0.5, 1.0, 1.0).group(3).pair(),
        // Sight slits and breathing holes
        block("head", q(0.034, 0.004, -0.09), [0.025, 0.0075, 0.05], 0.004).k(0.002).cut().pair(),
        s("head", q(0.018, -0.07, -0.15), q(0.018, -0.07, -0.05), 0.0048, 0.0048).k(0.001).cut().pair(),
        s("head", q(0.032, -0.07, -0.15), q(0.032, -0.07, -0.04), 0.0048, 0.0048).k(0.001).cut().pair(),
        s("head", q(0.025, -0.086, -0.15), q(0.025, -0.086, -0.04), 0.0048, 0.0048).k(0.001).cut().pair(),
        s("head", q(0.011, -0.086, -0.15), q(0.011, -0.086, -0.05), 0.0048, 0.0048).k(0.001).cut().pair(),
    ];
    let (mesh, body) = sculpted(h, &v, 0.02, 0.0031, 5200, 1024, |b| b.crease = 0.003);
    let painter = move |at: &Point| {
        let p = at.pos;
        let q = p - e;
        let normal = body.normal(p, 0.002);
        let face = q.z < -0.02 && q.y < 0.075;
        let mut x = plate(&body, p, normal, if face { vec3(0.15, 0.14, 0.125) } else { vec3(0.075, 0.08, 0.055) });
        let stripe = smooth(0.012, 0.009, (q.x - 0.035).abs()) * smooth(0.0, 0.3, normal.y.max(-normal.z)) * smooth(-0.1, 0.3, noise(p * 40.0, 0, 121));
        x.color = x.color.lerp(vec3(0.27, 0.035, 0.02), stripe * 0.7 * (1.0 - x.metal));
        x
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Sick flesh: pallid, veined, wet where the skin has given way.
fn flesh(p: Vec3, raw: f32) -> (Vec3, f32, f32) {
    let blotch = fbm(p * 9.0, 4, 0, 130);
    let mut c = vec3(0.27, 0.225, 0.18).lerp(vec3(0.165, 0.13, 0.12), smooth(-0.3, 0.4, blotch));
    c = c.lerp(vec3(0.24, 0.1, 0.085), smooth(0.05, 0.5, fbm(p * 21.0 + 2.0, 4, 0, 131)) * 0.55);
    let q = p + vec3(noise(p * 24.0, 0, 132), noise(p * 24.0, 0, 133), noise(p * 24.0, 0, 134)) * 0.014;
    let vein = |s: f32, seed: u32| smooth(0.085, 0.01, noise(q * s, 0, seed).abs());
    let veins = (vein(15.0, 135) * smooth(-0.2, 0.2, blotch)).max(vein(34.0, 136) * 0.55 * smooth(0.0, 0.3, fbm(p * 7.0, 2, 0, 137)));
    c = c.lerp(vec3(0.085, 0.05, 0.085), veins * 0.6);
    let mut height = veins * 0.0013 + fbm(p * 70.0, 3, 0, 138) * 0.0004;
    let pores = worley(p * 420.0, 0, 139).0;
    height += (pores - 0.5) * 0.00018;
    let mut rough = 0.42 + 0.12 * noise(p * 45.0, 0, 140);
    // Blisters
    let (d, _) = worley(p * 62.0, 0, 141);
    let patch = smooth(0.12, 0.42, fbm(p * 8.0 + 9.0, 3, 0, 142));
    let blister = smooth(0.42, 0.1, d) * patch;
    height += blister * 0.003;
    c = c.lerp(vec3(0.45, 0.33, 0.17), blister * smooth(0.3, 0.05, d) * 0.7).lerp(vec3(0.3, 0.08, 0.07), blister * smooth(0.1, 0.4, d) * 0.6);
    // Raw meat with fibres
    let open = smooth(0.42, 0.5, fbm(p * 6.5 + 20.0, 5, 0, 143) + raw);
    let fibre = strands(p, vec3(0.2, 1.0, 0.1).normalize(), 0.0028, 0.04, 144);
    c = c.lerp(vec3(0.17, 0.022, 0.018) * (1.0 + 0.55 * fibre), open);
    c = c.lerp(vec3(0.07, 0.02, 0.02), open * (1.0 - open) * 2.6);
    height = height * (1.0 - open) - open * 0.0028 + open * fibre * 0.0011;
    rough += (0.17 - rough) * open;
    (c, rough, height)
}

fn mutant_skin() -> Piece {
    let h = &CAST.mutant;
    let src = Picture::open("skins/old_caucasian_male/old_lightskinned_male_diffuse.png");
    let e = eyes(h);
    let (chest, spine) = (joint(h, "chest"), joint(h, "spine"));
    let (wrist, ankle) = (joint(h, "hand_r"), joint(h, "foot_r"));
    let elbow = joint(h, "lower_arm_l");
    let painter = move |at: &Point| {
        let p = at.pos;
        let q = p - e;
        let c0 = src.color(at.uv);
        let l = luma(c0);
        let mouth = ((q - vec3(0.0, -0.085, -0.035)) / vec3(0.05, 0.05, 0.05)).length();
        let raw = 0.34 * smooth(1.5, 0.7, mouth) + 0.3 * smooth(0.2, 0.05, p.distance(elbow)) + 0.12 * smooth(0.12, 0.0, (p - chest - vec3(0.09, 0.04, -0.1)).length());
        let (mut c, mut rough, mut height) = flesh(p, raw);
        // Wrinkles, nails and lids of the source
        c *= (l / 0.33).clamp(0.35, 1.5).powf(1.15);
        height += (l - 0.33) * 0.0016;
        // Ribs press through.
        let side = smooth(-0.02, 0.05, p.x.abs() - 0.03) * smooth(spine.y + 0.05, spine.y + 0.13, p.y) * smooth(chest.y + 0.17, chest.y + 0.08, p.y) * smooth(0.22, 0.17, p.x.abs());
        let rib = ((p.y - p.x.abs() * 0.45 + p.z * 0.5) * 185.0).sin();
        height += side * rib * 0.0028;
        c *= 1.0 + 0.2 * side * rib;
        let grime = smooth(0.0, 0.45, fbm(p * 17.0, 5, 0, 152) + 0.3 * smooth(0.7, 0.1, p.y));
        c = c.lerp(vec3(0.045, 0.036, 0.026), grime * 0.6);
        rough += (0.75 - rough) * grime * 0.5;
        // Eyes sunk in dark rings
        let socket = smooth(0.036, 0.014, vec3(q.x.abs(), q.y, q.z).distance(vec3(0.034, -0.004, -0.006)));
        c = c.lerp(vec3(0.075, 0.022, 0.028), socket * 0.75);
        // Dead fingers and feet
        let dead = smooth(-0.1, 0.09, p.x.abs() - wrist.x).max(smooth(0.16, -0.02, p.y - ankle.y));
        c = c.lerp(vec3(0.03, 0.024, 0.026), dead * (0.65 + 0.25 * fbm(p * 30.0, 3, 0, 145)));
        rough += (0.55 - rough) * dead * 0.6;
        // Old blood down the chin and the chest
        let run = smooth(0.09, 0.03, p.x.abs() + 0.03 * noise(p * vec3(60.0, 9.0, 60.0), 0, 146)) * smooth(-0.07, -0.1, q.y) * smooth(-0.6, -0.12, q.y) * smooth(0.05, -0.03, p.z - e.z * 0.3);
        let run = run * smooth(-0.25, 0.25, noise(p * vec3(85.0, 11.0, 85.0), 0, 147) + 0.3 * smooth(-0.35, -0.1, q.y));
        c = c.lerp(vec3(0.05, 0.008, 0.006), run * 0.85);
        rough += (0.3 - rough) * run;
        Texel { color: c.max(Vec3::splat(0.005)), rough: rough.clamp(0.12, 0.9), height, normal: at.nrm, metal: 0.0 }
    };
    Piece { mesh: h.part("body", &BTreeSet::new(), &|_, _| true), size: 2048, painter: Box::new(painter), relief: None }
}

/// Tumours that swallowed a shoulder, and bone that found its way out.
fn growths() -> Piece {
    let h = &CAST.mutant;
    let mut v = Vec::new();
    let mut rng = Rng::from_name("growths");
    let shoulder = joint(h, "upper_arm_l") + vec3(0.03, 0.035, 0.03);
    let neck = joint(h, "neck");
    for i in 0..26 {
        let d = rng.dir();
        let (c, bone) = if i < 18 { (shoulder + d * vec3(0.07, 0.05, 0.065), "shoulder_l") } else { (neck + vec3(-0.055, 0.005, 0.05) + d * 0.035, "neck") };
        let r = rng.range(0.014, 0.036);
        v.push(s(bone, c.into(), (c + d * r * 0.4).into(), r, r * 0.8).k(0.012));
    }
    // Vertebrae
    for (bone, up) in [("spine", 0.0f32), ("spine", 0.07), ("chest", 0.0), ("chest", 0.065), ("chest", 0.13), ("chest", 0.19), ("chest", 0.245)] {
        let at = joint(h, bone) + Vec3::Y * up;
        let p = h.support(Vec3::Z, &|p| (p.y - at.y).abs() < 0.03 && p.x.abs() < 0.04);
        let l = rng.range(0.035, 0.085);
        let lean = rng.range(-0.02, 0.02);
        v.push(s(bone, [0.0, p.y, p.z - 0.012], [lean, p.y + 0.012 - l * 0.35, p.z + l], 0.017, 0.0035).k(0.006).group(1));
        v.push(s(bone, [0.0, p.y, p.z - 0.022], [0.0, p.y, p.z - 0.018], 0.034, 0.034).k(0.02));
    }
    // Blades along the left forearm
    let (a, b) = (joint(h, "lower_arm_l"), joint(h, "hand_l"));
    for (f, l) in [(0.12f32, 0.1f32), (0.36, 0.14), (0.6, 0.09)] {
        let p = a.lerp(b, f) + vec3(-0.01, 0.03, 0.028);
        v.push(s("lower_arm_l", p.into(), (p + vec3(-0.35, 0.75, 0.6).normalize() * l - (b - a).normalize() * l * 0.5).into(), 0.017, 0.002).k(0.006).group(1));
        v.push(s("lower_arm_l", p.into(), p.into(), 0.034, 0.034).k(0.02));
    }
    let (mesh, body) = sculpted(h, &v, 0.05, 0.0036, 4200, 1024, |b| b.ripple = |p| fbm(p * 60.0, 2, 0, 148) * 0.002);
    let bones = Sculpture::new(&v.iter().filter(|s| s.group == 1).cloned().collect::<Vec<_>>(), h.skeleton.bones.len(), |n| h.skeleton.find(n), 0.01);
    let painter = move |at: &Point| {
        let p = at.pos;
        let normal = body.normal(p, 0.002);
        let (c, rough, height) = flesh(p, 0.16);
        let bone = smooth(0.0045, 0.0005, bones.field(p));
        let stain = smooth(-0.2, 0.5, fbm(p * 55.0, 4, 0, 149));
        let chalk = vec3(0.42, 0.35, 0.24).lerp(vec3(0.13, 0.055, 0.03), stain * 0.8);
        Texel {
            color: c.lerp(chalk, bone) * (0.4 + 0.6 * openness(&body, p, normal)),
            rough: (rough * 0.7).max(0.14) * (1.0 - bone) + 0.55 * bone,
            height: height * (1.0 - bone) + bone * strands(p, Vec3::Z, 0.002, 0.03, 150) * 0.0004,
            normal,
            metal: 0.0,
        }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Hull of a drone: folded and milled panels with gaps, screws and vents.
fn airframe(big: bool) -> Piece {
    let k = if big { 2.0f32 } else { 1.0 };
    let mut v = vec![
        block("", [0.0, 0.0, 0.005], [0.06, 0.032, 0.125], 0.02).group(1),
        s("", [0.0, -0.002, -0.1], [0.0, 0.0, -0.13], 0.052, 0.042).sq(1.0, 0.68, 1.0).k(0.02).group(1),
        block("", [0.0, 0.037, 0.04], [0.037, 0.016, 0.072], 0.006).group(2),
        block("", [0.063, 0.001, 0.03], [0.013, 0.023, 0.06], 0.007).group(3).pair(),
        block("", [0.0, 0.028, -0.085], [0.047, 0.012, 0.042], 0.007).group(4),
        block("", [0.0, 0.008, 0.138], [0.032, 0.02, 0.018], 0.006).group(5),
        block("", [0.0, -0.035, 0.0], [0.043, 0.009, 0.085], 0.004).group(6),
        s("", [0.045, 0.002, -0.06], [0.085, 0.004, -0.09], 0.02, 0.0165).k(0.01).group(7).pair(),
        s("", [0.045, 0.002, 0.075], [0.085, 0.004, 0.105], 0.02, 0.0165).k(0.01).group(8).pair(),
    ];
    if big {
        // Armour over the shoulders and an air scoop
        v.push(block("", [0.044, 0.041, 0.02], [0.017, 0.006, 0.09], 0.003).group(9).pair());
        v.push(s("", [0.0, 0.05, -0.015], [0.0, 0.05, 0.03], 0.014, 0.019).sq(1.2, 0.9, 1.0).group(10));
        v.push(block("", [0.0, 0.055, -0.03], [0.012, 0.007, 0.02], 0.003).k(0.002).cut());
    }
    for i in 0..5 {
        v.push(block("", [0.077, 0.001, 0.002 + 0.0135 * i as f32], [0.006, 0.015, 0.0036], 0.001).k(0.001).cut().pair());
    }
    for i in 0..3 {
        v.push(block("", [0.0, 0.001 + 0.0085 * i as f32, 0.158], [0.022, 0.0022, 0.008], 0.0008).k(0.001).cut());
    }
    for x in &mut v {
        (x.a, x.b, x.ra, x.rb, x.k) = (x.a * k, x.b * k, x.ra * k, x.rb * k, x.k * k);
        x.block = x.block.map(|h| h * k);
    }
    let mut body = Sculpture::new(&v, 1, |_| 0, 0.1);
    body.crease = 0.0015 * k;
    let mut mesh = simplify(&body.surface(0.0021 * k), if big { 7000 } else { 5000 });
    unwrap(&mut mesh, 1024, &|_| 1.0);
    let painter = move |at: &Point| {
        let p = at.pos / k;
        let q = vec3(p.x.abs(), p.y, p.z);
        let normal = body.normal(at.pos, 0.0009 * k);
        let edge = ridge(&body, at.pos, normal, 0.004 * k);
        let open = openness(&body, at.pos, normal);
        // Panel gaps and the screws beside them
        let gaps = [(p.z + 0.048).abs(), (p.z - 0.088).abs(), (q.x - 0.0285).abs().max(-0.012 - p.z), (p.y - 0.004).abs().max(p.z - 0.088).max(-0.048 - p.z)];
        let gap = gaps.into_iter().fold(1.0, f32::min);
        let groove = smooth(0.0011, 0.0004, gap);
        let mut screw = 1.0f32;
        for z in [-0.115f32, -0.054, -0.042, 0.0205, 0.082, 0.094] {
            for w in [0.0f32, 0.0225, 0.0345, 0.052] {
                screw = screw.min(vec2(q.x - w, p.z - z).length().max((0.6 - normal.y.abs()) * 0.1));
            }
            for y in [-0.012f32, 0.014] {
                screw = screw.min(vec2(p.y - y, p.z - z).length().max((0.6 - normal.x.abs()) * 0.1));
            }
        }
        let head = smooth(0.0031, 0.0025, screw);
        let slot = head * smooth(0.0006, 0.0003, (p.z * 0.7 + p.x * 0.7 + p.y * 0.7).rem_euclid(0.004) - 0.0002);
        let mut c = if big { vec3(0.072, 0.077, 0.07) } else { vec3(0.2, 0.205, 0.19) };
        // Darker camouflage fields and marks
        c *= if fbm(p * 13.0, 2, 0, 160) > 0.06 { 0.66 } else { 1.0 };
        let mark = p.z > 0.098 && p.z < 0.106 && normal.y > -0.2;
        if mark {
            c = if big { vec3(0.36, 0.05, 0.02) } else { vec3(0.42, 0.2, 0.03) };
        }
        c = dirty(p * 2.0, c, 0.6);
        let chip = smooth(0.42, 0.5, fbm(p * 46.0, 5, 0, 161) + edge * 0.55);
        let primer = smooth(0.34, 0.44, fbm(p * 46.0, 5, 0, 161) + edge * 0.55);
        c = c.lerp(vec3(0.16, 0.075, 0.04), primer * 0.7).lerp(vec3(0.4, 0.4, 0.39), chip);
        c = c.lerp(vec3(0.24, 0.235, 0.22), head).lerp(Vec3::splat(0.01), slot.max(groove * 0.9));
        // Dust on top, soot behind the vents
        c = c.lerp(vec3(0.15, 0.125, 0.09), smooth(0.4, 1.0, normal.y) * smooth(-0.2, 0.5, fbm(p * 30.0, 4, 0, 162)) * 0.4);
        c *= 1.0 - 0.6 * smooth(0.1, 0.16, p.z + 0.03 * noise(p * 50.0, 0, 163));
        let metal = chip.max(head) * (1.0 - slot);
        Texel {
            color: c * (0.25 + 0.75 * open),
            rough: (0.58 + 0.12 * noise(p * 90.0, 0, 164) - 0.2 * metal).clamp(0.3, 0.9),
            height: (-groove * 0.0009 + head * 0.0005 - slot * 0.0008 - chip * 0.0002) * k,
            normal,
            metal,
        }
    };
    Piece { mesh, size: 1024, painter: Box::new(painter), relief: None }
}

/// Streaks of three spinning blades, thinned out to nothing behind each.
fn blur_picture() -> Image {
    let n = 512u32;
    let pixels = (0..n * n)
        .flat_map(|i| {
            let q = (vec2((i % n) as f32, (i / n) as f32) + 0.5) / n as f32 * 2.0 - 1.0;
            let (r, a) = (q.length(), q.y.atan2(q.x) / std::f32::consts::TAU + 0.5);
            let behind = (a * 3.0).fract();
            let ring = noise(vec3(r * 95.0, 0.0, 0.0), 0, 165) * 0.5 + 0.5;
            let cover = (1.0 - behind).powf(1.6) * smooth(1.0, 0.97, r) * smooth(0.1, 0.16, r);
            let on = cover * 0.62 > ring * 0.9 + 0.06;
            let tip = if r > 0.9 { vec3(0.3, 0.14, 0.02) } else { Vec3::splat(0.02) };
            let [x, y, z, _] = crate::sculpt::srgb(tip);
            [x, y, z, if on { 255 } else { 0 }]
        })
        .collect();
    Image { width: n, height: n, pixels }
}

struct Beard {
    mesh: MeshData,
    palette: Vec<Vec3>,
}

static BEARD: OnceLock<Beard> = OnceLock::new();

fn beard_cards() -> &'static Beard {
    BEARD.get_or_init(|| {
        let h = &CAST.raider;
        let e = eyes(h);
        let mut rng = Rng::from_name("beard");
        let flow = |p: Vec3, n: Vec3| {
            let q = p - e;
            // Down and a little forwards, away from the mouth
            let d = vec3(q.x * 2.5, -1.0, if q.y < -0.09 { -0.35 } else { 0.1 });
            d.reject_from(n).normalize_or(Vec3::NEG_Y)
        };
        let tufts = |p: Vec3, _: Vec3| {
            let q = p - e;
            let area = beard_area(q);
            if area < 0.3 {
                return None;
            }
            let chin = smooth(-0.08, -0.115, q.y) * smooth(0.03, -0.02, q.z);
            let length = 0.02 + 0.026 * chin;
            let grey = smooth(0.1, 0.6, noise(p * 60.0, 0, 151) + 0.5 * chin);
            Some(Tuft { length, width: 0.014, lift: 22.0 + 14.0 * chin, density: 7.0 / (length * 0.014), color: vec3(0.045, 0.031, 0.021).lerp(vec3(0.12, 0.105, 0.09), grey * 0.6) })
        };
        let (mesh, palette) = fur::cards(&h.part("body", &BTreeSet::new(), &|p, _| (p - e).length() < 0.17), &flow, &mut rng, 900, &tufts);
        Beard { mesh, palette }
    })
}

pub fn beard_atlas(name: &str) -> Option<Image> {
    match name {
        "beard" => Some(fur::card_atlas(&beard_cards().palette, 9)),
        // Grey from dark to light, the material gives the colour
        "hair" => Some(fur::card_atlas(&std::array::from_fn::<_, 16, _>(|i| Vec3::splat(0.35 * (0.95 + 0.04 * i as f32))), 27)),
        _ => None,
    }
}

pub fn beard(b: &mut B) {
    b.mat_id(painted("hair_beard", "body:cards_beard:base".into(), None, None, 0.7, 0.4));
    b.add_raw(beard_cards().mesh.clone());
}

/// Flat band along points on the body, lying on `centre`'s far side.
pub fn strap(b: &mut B, h: &Human, mat: &str, path: &[Vec3], centre: Vec3, width: f32) {
    let path = spline(path, 5);
    let n = path.len();
    let rings: Vec<Vec<Vec3>> = (0..n)
        .map(|i| {
            let d = (path[(i + 1).min(n - 1)] - path[i.saturating_sub(1)]).normalize_or(Vec3::Y);
            let out = (path[i] - centre).reject_from(d).normalize_or(Vec3::Y);
            let side = d.cross(out) * width * 0.5;
            vec![path[i] - side, path[i] + side, path[i] + side + out * 0.004, path[i] - side + out * 0.004]
        })
        .collect();
    let mut m = loft_mesh(&rings, true, true, 40.0);
    h.attach(&mut m);
    b.mat(mat);
    b.add(m);
}

/// Shoulder straps of a bag
pub fn bag_straps(b: &mut B, h: &Human, out: f32) {
    let y = joint(h, "chest").y;
    let top = joint(h, "neck").y;
    for side in [1.0f32, -1.0] {
        let f = |x: f32, y: f32, o: f32| vec3(side * x, y, front(h, side * x, y, -1.0) - o);
        let r = |x: f32, y: f32, o: f32| vec3(side * x, y, front(h, side * x, y, 1.0) + o);
        let path = [r(0.09, y + 0.16, out + 0.01), vec3(side * 0.105, top + 0.004 + out, 0.02), f(0.11, y + 0.17, out), f(0.115, y + 0.05, out), vec3(side * 0.165, y - 0.06, -0.03), r(0.12, y - 0.13, out)];
        strap(b, h, "leather_dark", &path, vec3(0.0, y + 0.06, 0.0), 0.036);
    }
}

/// Belt with a buckle, pouches and a knife
pub fn belt(b: &mut B, h: &Human, out: f32) {
    let y = joint(h, "hips").y + 0.035;
    let n = 28;
    let mut path: Vec<Vec3> = (0..n)
        .map(|i| {
            let a = i as f32 / n as f32 * std::f32::consts::TAU;
            let d = vec3(a.cos(), 0.0, a.sin());
            let p = h.support(d, &|p| (p.y - y).abs() < 0.02 && p.x.abs() < 0.23);
            vec3(0.0, y, 0.0) + d * (p.dot(d) + out)
        })
        .collect();
    path.push(path[0]);
    let rings: Vec<Vec<Vec3>> = path
        .iter()
        .map(|p| {
            let d = p.with_y(0.0).normalize();
            vec![*p - Vec3::Y * 0.022, *p + Vec3::Y * 0.022, *p + Vec3::Y * 0.021 + d * 0.005, *p - Vec3::Y * 0.021 + d * 0.005].into_iter().rev().collect()
        })
        .collect();
    let mut m = loft_mesh(&rings, true, false, 40.0);
    h.attach(&mut m);
    b.mat("leather_dark");
    b.add(m);
    let z = path.iter().map(|p| p.z).fold(0.0, f32::min);
    on_bone(b, h, "hips", |b| {
        b.mat("steel_dark").cube(vec3(0.0, y, z - 0.007), vec3(0.026, 0.02, 0.003), 0.002);
        for (x, turn) in [(0.115f32, -38.0f32), (-0.12, 40.0)] {
            b.at(t(x, y - 0.012, z * 0.8) * ry(turn), |b| {
                b.mat("leather").vary().cube(vec3(0.0, -0.01, -0.024), vec3(0.036, 0.045, 0.018), 0.008);
                b.vary().cube(vec3(0.0, 0.02, -0.027), vec3(0.038, 0.02, 0.019), 0.007);
                b.mat("brass").cyl(vec3(0.0, 0.007, -0.045), vec3(0.0, 0.007, -0.049), 0.005, 0.004, 9);
            });
        }
        // Sheath on the left hip
        b.at(t(-0.185, y - 0.09, 0.02) * rx(8.0) * rz(-5.0), |b| {
            b.mat("leather_dark").cube(vec3(0.0, -0.03, 0.0), vec3(0.009, 0.095, 0.021), 0.006);
            b.mat("rubber").cyl(vec3(0.0, 0.065, 0.0), vec3(0.0, 0.165, 0.0), 0.0125, 0.0145, 10);
            b.mat("steel_dark").cube(vec3(0.0, 0.066, 0.0), vec3(0.011, 0.004, 0.027), 0.002);
        });
    });
}

/// Half mask with two filters
pub fn respirator(b: &mut B, h: &Human) {
    let e = eyes(h);
    on_bone(b, h, "head", |b| {
        b.at(glam::Affine3A::from_translation(e), |b| {
            let ring = |z: f32, w: f32, up: f32, low: f32| -> Vec<Vec3> {
                (0..18)
                    .map(|i| {
                        let (sin, cos) = (i as f32 / -18.0 * std::f32::consts::TAU).sin_cos();
                        // Narrow over the nose, wide at the chin
                        let y = if sin > 0.0 { sin * up } else { sin * low };
                        let x = cos * w * if sin > 0.0 { 1.0 - 0.55 * sin } else { 1.0 };
                        vec3(x, -0.066 + y, z + (x / 0.05).powi(2) * 0.03)
                    })
                    .collect()
            };
            let rings = [ring(-0.012, 0.056, 0.054, 0.056), ring(-0.05, 0.053, 0.053, 0.054), ring(-0.063, 0.043, 0.045, 0.044), ring(-0.073, 0.027, 0.027, 0.029), ring(-0.076, 0.012, 0.012, 0.013)];
            b.mat("rubber").loft(&rings, true, true, 60.0);
            b.mat("plastic_grey").cyl(vec3(0.0, -0.07, -0.066), vec3(0.0, -0.073, -0.086), 0.019, 0.017, 18);
            b.mat("plastic_black").cyl(vec3(0.0, -0.073, -0.086), vec3(0.0, -0.0735, -0.089), 0.0135, 0.013, 16);
            for side in [1.0f32, -1.0] {
                let (a, d) = (vec3(side * 0.036, -0.077, -0.05), vec3(side * 0.8, -0.18, -0.56).normalize());
                b.mat("plastic_black").cyl(a, a + d * 0.017, 0.021, 0.021, 18);
                b.mat("plastic_olive").cyl(a + d * 0.015, a + d * 0.036, 0.033, 0.033, 24);
                b.mat("rubber").cyl(a + d * 0.036, a + d * 0.04, 0.0305, 0.028, 24);
                b.mat("plastic_black").cyl(a + d * 0.0395, a + d * 0.0412, 0.02, 0.0185, 20);
            }
        });
    });
}

/// Goggles pushed up on the forehead
pub fn goggles(b: &mut B, h: &Human) {
    let e = eyes(h);
    on_bone(b, h, "head", |b| {
        b.at(glam::Affine3A::from_translation(e + vec3(0.0, 0.088, -0.066)) * rx(-20.0), |b| {
            for side in [1.0f32, -1.0] {
                b.at(t(side * 0.034, 0.0, 0.0) * ry(-side * 16.0), |b| {
                    b.mat("rubber").cyl(vec3(0.0, 0.0, 0.012), vec3(0.0, 0.0, -0.008), 0.031, 0.0285, 22);
                    b.mat("brass").torus(vec3(0.0, 0.0, -0.01), Vec3::Z, 0.0265, 0.0032, 26, 8);
                    b.mat("glass_amber").sphere(vec3(0.0, 0.0, -0.006), vec3(0.0245, 0.0245, 0.007), 18);
                });
            }
            b.mat("steel_dark").cyl(vec3(-0.012, 0.0, -0.006), vec3(0.012, 0.0, -0.006), 0.0035, 0.0035, 8);
        });
        let band: Vec<Vec3> = (0..=20)
            .map(|i| {
                let a = (i as f32 / 20.0 * 2.0 - 1.0) * 2.45;
                e + vec3(a.sin() * 0.1, 0.09 - 0.012 * a.cos(), 0.055 - a.cos() * 0.118)
            })
            .collect();
        for w in band.windows(2) {
            let mid = (w[0] + w[1]) * 0.5;
            let a = mid.x.atan2(mid.z - 0.055 - e.z).to_degrees();
            b.at(glam::Affine3A::from_translation(mid) * ry(a), |b| {
                b.mat("canvas_grey").cube(Vec3::ZERO, vec3(w[0].distance(w[1]) * 0.56, 0.0115, 0.0016), 0.0006);
            });
        }
    });
}

/// Tubes from a filter box to the helmet
pub fn hoses(b: &mut B, h: &Human) {
    let e = eyes(h);
    let y = joint(h, "chest").y;
    let z = front(h, 0.0, y + 0.1, -1.0) - 0.092;
    for side in [1.0f32, -1.0] {
        let path = spline(&[e + vec3(side * 0.052, -0.098, -0.05), e + vec3(side * 0.085, -0.17, -0.065), vec3(side * 0.085, y + 0.21, z - 0.012), vec3(side * 0.05, y + 0.16, z + 0.004)], 9);
        let radii: Vec<f32> = (0..path.len()).map(|i| if i % 2 == 0 { 0.0135 } else { 0.0112 }).collect();
        b.bone(None);
        let mut own = B::new("hose");
        own.mat("rubber").tube_r(&path, &radii, 12);
        let mut m = own.finish("hose").parts.remove(0).mesh;
        // Upper end with the head, lower with the chest
        let (head, neck, chest) = (h.skeleton.find("head"), h.skeleton.find("neck"), h.skeleton.find("chest"));
        m.skin = m
            .pos
            .iter()
            .map(|p| {
                let f = smooth(y + 0.17, e.y - 0.1, p.y);
                crate::rig::skin_from(&[(head, (f * 2.0 - 1.0).max(0.0) + 0.001), (neck, 1.0 - (f * 2.0 - 1.0).abs()), (chest, (1.0 - f * 2.0).max(0.0))])
            })
            .collect();
        b.mat("rubber").add_raw(m);
    }
    on_bone(b, h, "chest", |b| {
        b.mat("paint_grey").vary().cube(vec3(0.0, y + 0.145, z + 0.004), vec3(0.062, 0.042, 0.02), 0.006);
        b.mat("steel_dark").cyl(vec3(0.0, y + 0.145, z - 0.014), vec3(0.0, y + 0.145, z - 0.024), 0.027, 0.025, 20);
        for (x, dy) in [(-0.052f32, 0.032f32), (0.052, 0.032), (-0.052, -0.032), (0.052, -0.032)] {
            b.bolt(vec3(x, y + 0.145 + dy, z - 0.016), Vec3::NEG_Z, 0.005);
        }
    });
}

/// Rivets and rolled edges on the plates
pub fn rivets(b: &mut B, h: &Human) {
    let y = joint(h, "chest").y;
    let zf = front(h, 0.05, y + 0.12, -1.0) - 0.081;
    on_bone(b, h, "chest", |b| {
        b.mat("steel_dark");
        for (x, dy) in [(0.145f32, 0.02f32), (0.145, 0.125), (0.145, 0.22), (0.05, 0.225)] {
            for side in [1.0f32, -1.0] {
                b.bolt(vec3(side * x, y + dy, zf), Vec3::NEG_Z, 0.0085);
            }
        }
    });
}

/// Broken teeth in a mouth that no longer closes
pub fn fangs(b: &mut B, h: &Human) {
    let e = eyes(h);
    let mut rng = Rng::from_name("fangs");
    for (bone, y, up, back) in [("head", -0.069f32, 1.0f32, 0.0105), ("jaw", -0.108, -1.0, 0.004)] {
        on_bone(b, h, bone, |b| {
            b.mat("tooth");
            for k in 0..12 {
                let a = (k as f32 / 11.0 * 2.0 - 1.0) * 1.15 + rng.range(-0.04, 0.04);
                let root = e + vec3(a.sin() * 0.026, y, back - a.cos() * 0.032);
                let l = rng.range(0.009, 0.02);
                let tip = root + vec3(rng.range(-0.003, 0.003), -up * l, rng.range(-0.004, 0.001));
                let r = rng.range(0.0024, 0.0038);
                b.tube_r(&[root + Vec3::Y * up * 0.006, root, tip], &taper(3, r, 0.0007), 6);
            }
        });
    }
}
