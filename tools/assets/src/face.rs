//! The players' heads. The skin above the neck seam is a part of its own with its own texture, in which the
//! face has most of the room, see `Human::head`. The head stays ours on whatever body: its bones move the
//! jaw, the eyes, the lids and the brows.

use std::collections::BTreeSet;
use std::sync::OnceLock;

use cooker::pak::FLAG_SKIN;
use cooker::scene::Image;
use glam::{Vec2, Vec3, vec2, vec3};

use crate::human::{LIPS, down_the_neck};
use crate::mats::{Mat, MatId};
use crate::mb::MeshData;
use crate::models::animals::smooth;
use crate::models::chars::CAST;
use crate::models::dress;
use crate::noise::{fbm, noise, worley};
use crate::sculpt::{Painted, Point, Texel, paint};
use crate::tex::{download, read_image, shrink, srgb_to_linear};

const SIZE: u32 = 2048;

/// A skin picture of the pack, the tint that makes a tone of it and how much of a beard shows: his three
/// tones, then hers. As the body's skin in `dress` has them: the neck and the arms are of this colour.
const TONES: [(&str, Vec3, f32); 6] = [
    ("young_caucasian_male/young_lightskinned_male_diffuse.png", vec3(0.9, 0.82, 0.77), 0.55),
    ("young_asian_male/young_lightskinned_male_diffuse3.png", vec3(0.66, 0.55, 0.46), 0.45),
    ("young_african_male/young_darkskinned_male_diffuse.png", vec3(1.25, 1.2, 1.15), 0.5),
    ("young_caucasian_female/young_lightskinned_female_diffuse.png", vec3(0.64, 0.56, 0.5), 0.0),
    ("young_asian_female/young_lightskinned_female_diffuse3.png", vec3(0.68, 0.56, 0.47), 0.0),
    ("young_african_female/young_darkskinned_female_diffuse.png", vec3(0.72, 0.84, 0.94), 0.0),
];
/// Dirt on a player, as on the body.
const DIRT: f32 = 0.22;

/// A picture with bilinear lookup in linear light.
struct Picture {
    image: Image,
    linear: Vec<f32>,
}

impl Picture {
    fn open(path: &str) -> Self {
        let image = read_image(&download(path)).unwrap_or_else(|e| panic!("{e}"));
        Self { image, linear: (0..256).map(|i| srgb_to_linear(i as f32 / 255.0)).collect() }
    }

    fn texel(&self, x: i32, y: i32) -> Vec3 {
        let (w, h) = (self.image.width as i32, self.image.height as i32);
        let i = (y.clamp(0, h - 1) * w + x.clamp(0, w - 1)) as usize * 4;
        vec3(self.linear[usize::from(self.image.pixels[i])], self.linear[usize::from(self.image.pixels[i + 1])], self.linear[usize::from(self.image.pixels[i + 2])])
    }

    fn color(&self, uv: Vec2) -> Vec3 {
        let p = uv * vec2(self.image.width as f32, self.image.height as f32) - 0.5;
        let (x, y, d) = (p.x.floor() as i32, p.y.floor() as i32, p.fract_gl());
        let row = |y| self.texel(x, y).lerp(self.texel(x + 1, y), d.x);
        row(y).lerp(row(y + 1), d.y)
    }
}

/// A head's mesh and what `Human::head` says about each vertex.
struct Piece {
    mesh: MeshData,
    marks: Vec<Vec3>,
    /// The middle between the eyes
    eyes: Vec3,
    /// The inner corner of an eye from there, x away from the middle
    canthus: Vec3,
    /// The rims of the lids of each eye in MakeHuman's layout, piece by piece
    rims: [Vec<[Vec2; 2]>; 2],
}

/// Skin in place of what the pack's pictures have around an eye. They are painted from people with open eyes: on
/// the part of an upper lid that is folded away while the eye is open lie a piece of the iris, the dark line of the
/// lashes and a red shade, which a blink brings out as two dark patches.
struct Lids {
    rim: Vec<[Vec2; 2]>,
    /// Of the painted eye
    middle: Vec2,
    /// Width of the rim in the picture, the measure of all else
    wide: f32,
    /// Places around the eye and the skin there
    around: Vec<(Vec2, Vec3)>,
}

impl Lids {
    /// `outwards` is the sign of the way from the nose to the ear, down the picture or up.
    fn new(rim: &[[Vec2; 2]], src: &Picture, outwards: f32) -> Self {
        let ends = || rim.iter().flatten().copied();
        let (lo, hi) = ends().fold((Vec2::INFINITY, Vec2::NEG_INFINITY), |(lo, hi), p| (lo.min(p), hi.max(p)));
        let wide = (hi - lo).max_element();
        // Faces lie on their side in the pictures, the forehead to the left. The painted eyes reach far out beyond
        // the corners of the lids
        let middle = (lo + hi) * 0.5 + vec2(0.0, 0.38 * wide * outwards);
        let mut out = Self { rim: rim.to_vec(), middle, wide, around: Vec::new() };
        let mean = |p: Vec2| (0..25).map(|i| src.color(p + (vec2((i % 5) as f32, (i / 5) as f32) - 2.0) * 0.05 * wide)).sum::<Vec3>() / 25.0;
        let place = |k: usize| {
            let turn = Vec2::from_angle(k as f32 * std::f32::consts::TAU / 24.0);
            middle + turn * out.reach(turn.x) * 1.35
        };
        let around = (0..24).map(|k| (place(k), mean(place(k)))).collect();
        out.around = around;
        out
    }

    /// Half the size of a painted eye, more of it above the rim than below.
    fn reach(&self, down: f32) -> Vec2 {
        vec2(if down < 0.0 { 1.05 } else { 0.6 }, 1.5) * self.wide
    }

    /// How far out of a painted eye a place of the picture is, 1 at its border.
    fn out(&self, uv: Vec2) -> f32 {
        ((uv - self.middle) / self.reach(uv.x - self.middle.x)).length()
    }

    /// How far from the rim it is, in widths of the eye, and how far above it.
    fn off(&self, uv: Vec2) -> (f32, f32) {
        let nearest = |[a, b]: &[Vec2; 2]| *a + (*b - *a) * ((uv - *a).dot(*b - *a) / a.distance_squared(*b).max(1e-12)).clamp(0.0, 1.0);
        let q = self.rim.iter().map(nearest).min_by(|a, b| a.distance_squared(uv).total_cmp(&b.distance_squared(uv))).unwrap_or(Vec2::INFINITY);
        (q.distance(uv) / self.wide, (q.x - uv.x) / self.wide)
    }

    /// The skin around the eye drawn over it.
    fn skin(&self, uv: Vec2) -> Vec3 {
        let (sum, all) = self.around.iter().fold((Vec3::ZERO, 0.0), |(sum, all), (p, c)| {
            let w = 1.0 / (p.distance_squared(uv) / (self.wide * self.wide) + 0.01);
            (sum + *c * w, all + w)
        });
        sum / all
    }
}

/// His and hers: the texture is the same for all faces of a sex, as their uvs are.
static PIECES: [OnceLock<Piece>; 2] = [OnceLock::new(), OnceLock::new()];
/// By sex and tone.
static PAINTED: [OnceLock<Painted>; 6] = [const { OnceLock::new() }; 6];

fn who(woman: bool) -> &'static str {
    if woman { "woman" } else { "man" }
}

fn piece(woman: bool) -> &'static Piece {
    PIECES[usize::from(woman)].get_or_init(|| {
        let h = if woman { CAST.woman() } else { &CAST.survivor };
        let (mesh, marks) = h.head();
        let eyes = (h.eye(true) + h.eye(false)) * 0.5;
        // Where the inside of the lids meets the face, nearest to the nose
        let bits = |p: Vec3| p.to_array().map(f32::to_bits);
        let inside: BTreeSet<[u32; 3]> = (0..mesh.pos.len()).filter(|&i| marks[i].z < 0.0).map(|i| bits(mesh.pos[i])).collect();
        let at_rim = |i: usize| marks[i].z >= 0.0 && inside.contains(&bits(mesh.pos[i]));
        let rim = (0..mesh.pos.len()).filter(|&i| at_rim(i)).map(|i| mesh.pos[i] - eyes);
        let canthus = rim.map(|q| vec3(q.x.abs(), q.y, q.z)).min_by(|a, b| a.x.total_cmp(&b.x)).expect("lids");
        let sides = || mesh.idx.as_chunks::<3>().0.iter().flat_map(|t| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])]).map(|(a, b)| (a as usize, b as usize));
        let rims = [false, true].map(|right| {
            let of = |i: usize| (mesh.pos[i].x > 0.0) == right && at_rim(i);
            sides().filter(|&(a, b)| of(a) && of(b)).map(|(a, b)| [marks[a].truncate(), marks[b].truncate()]).collect()
        });
        Piece { mesh, marks, eyes, canthus, rims }
    })
}

/// Skin of a player's head. Relief and shine are the same for all tones.
pub fn material(woman: bool, tone: usize) -> MatId {
    let key = |tone: usize, map: &str| Some(format!("body:head_{}_{tone}:{map}", who(woman)));
    Mat::register(Mat {
        name: format!("skin_head_{}_{tone}", who(woman)),
        base: key(tone, "base"),
        mr: key(1, "mr"),
        normal: key(1, "nor"),
        metallic: 0.0,
        rough: 1.0,
        plant: FLAG_SKIN,
        ..Mat::default()
    })
}

/// The eyes' picture of the pack, which has both.
const EYES: &str = "file:makehuman_system/eyes/materials/grey_eye.png#s1024";
/// Radius of an iris in it
const IRIS: f32 = 0.114;

/// Colour of a player's eyes: the white, or the iris in grey for the game's tint. The ring around the iris
/// is dark, the white darkens and reddens towards the lids.
fn eyes(iris: bool) -> Image {
    let load = |ops: &str| crate::tex::load(&format!("{EYES}{ops}")).unwrap_or_else(|e| panic!("{e}"));
    let raw = load("");
    let (w, h) = (raw.width as usize, raw.height as usize);
    // The pupils are the black of it, one on each side of the diagonal. The black disc in the corner is no eye
    let mut pupils = [(Vec2::ZERO, 0.0f32); 2];
    for (i, p) in raw.pixels.as_chunks::<4>().0.iter().enumerate() {
        let uv = (vec2((i % w) as f32, (i / w) as f32) + 0.5) / vec2(w as f32, h as f32);
        if p[..3].iter().all(|v| *v < 24) && uv.min_element() < 0.85 {
            let of = &mut pupils[usize::from(uv.x < uv.y)];
            *of = (of.0 + uv, of.1 + 1.0);
        }
    }
    let centres = pupils.map(|(sum, n)| sum / n.max(1.0));
    // Which way is up in the picture at each eye, from the eyeballs that wear it
    let man = &CAST.survivor;
    let balls = crate::models::chars::eye_balls(man);
    let ups = centres.map(|c| {
        let near = balls.pos.iter().zip(&balls.uv).filter(|v| v.1.distance(c) < IRIS * 1.5);
        near.map(|(p, uv)| (*uv - c) * (p.y - man.eye(p.x > 0.0).y)).sum::<Vec2>().normalize_or_zero()
    });
    // As the game has them: a bright grey iris for any tint, a dull white
    let mut image = load(if iris { "#d100#i1.0" } else { "#i0.2#d80" });
    for (i, p) in image.pixels.as_chunks_mut::<4>().0.iter_mut().enumerate() {
        let uv = (vec2((i % w) as f32, (i / w) as f32) + 0.5) / vec2(w as f32, h as f32);
        let eye = usize::from(centres[1].distance(uv) < centres[0].distance(uv));
        let r = centres[eye].distance(uv) / IRIS;
        let c = vec3(f32::from(p[0]), f32::from(p[1]), f32::from(p[2])).map(|v| srgb_to_linear(v / 255.0));
        // The ring: a soft dark way out, then a thin sharp line that ends where the white begins
        let ring = (0.3 * smooth(0.55, 0.88, r) + 0.7 * smooth(0.86, 0.96, r)) * smooth(1.08, 1.0, r);
        // The upper lid's shadow lies on the eye in a band below its rim. It turns with the eye
        let lid = 1.0 - 0.5 * smooth(0.1, 0.75, (uv - centres[eye]).dot(ups[eye]) / IRIS);
        let c = if iris {
            // Lighter around the pupil, then the fibres, then the ring
            c * (1.0 + 0.2 * smooth(0.62, 0.36, r) * smooth(0.27, 0.36, r)) * (1.0 - 0.9 * ring) * lid
        } else if r < 0.6 {
            // No white is drawn where the pupil is: the small light on the wet shell takes its colour from here,
            // which the game's tint of the iris does not reach (`glints` in chars.rs)
            Vec3::ONE
        } else {
            let far = smooth(1.5, 3.1, r);
            c * (1.0 - 0.85 * ring) * lid * Vec3::ONE.lerp(vec3(0.74, 0.56, 0.52), far * 0.6)
        };
        let [r, g, b, _] = crate::sculpt::srgb(c);
        p[..3].copy_from_slice(&[r, g, b]);
    }
    image
}

/// Whether a place in the pack's picture of lashes is of the lower lids: they lie below and right of the upper
/// ones, and the two overlap in height.
fn lower_lash(uv: Vec2) -> bool {
    uv.y > 0.52 + 0.1 * smooth(0.35, 0.6, uv.x) - 0.12 * smooth(0.74, 0.84, uv.x)
}

/// How much of a lash is there in the atlas of facial hair, from how much the picture has under a texel. Only
/// the thick of a lash stays: that is fine, runs out to a point, and the faint lashes between are gone. Those
/// of the lower lid are short and faint.
pub fn lash(alpha: f32, uv: Vec2) -> f32 {
    alpha.powf(1.6) * if lower_lash(uv) { 0.78 } else { 1.12 }
}

/// The same for a brow: between the hairs the skin shows where the picture is thin, at the fringe of a brow.
/// In the thick of it gaps are flecks of skin on a dark brow, so there the strands differ only in colour.
pub fn brow(alpha: f32, ridge: f32) -> f32 {
    alpha * 1.5 * (1.0 - 0.75 * smooth(0.35, 0.0, ridge) * smooth(0.3, 0.5, alpha) * smooth(0.68, 0.52, alpha))
}

/// Lashes as a face wears them: his has none on the lower lids, which makes them lighter than hers.
pub fn lashes(m: &mut MeshData, woman: bool, lash: bool) -> &mut MeshData {
    if lash && !woman {
        let upper = |t: &[u32; 3]| !lower_lash(t.iter().map(|&i| m.uv[i as usize]).sum::<Vec2>() / 3.0);
        m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| upper(t)).flatten().copied().collect();
    }
    m
}

/// Colour of the teeth: ivory in front, and the farther back the darker, as little light finds its way there. In the
/// picture and not in the vertex paint, which the cheapest setting does not draw.
fn teeth() -> Image {
    let src = Picture::open("makehuman_system/teeth/teeth_base/teeth.png");
    let (mesh, _) = CAST.survivor.wear("makehuman_system/teeth/teeth_base/teeth_base.mhclo").unwrap_or_else(|e| panic!("teeth: {e}"));
    let front = mesh.pos.iter().map(|p| p.z).fold(f32::INFINITY, f32::min);
    paint(&mesh, &[], 512, &|at| {
        let light = 1.0 - 0.9 * smooth(0.003, 0.021, at.pos.z - front);
        Texel { color: src.color(at.uv) * light, rough: 0.55, height: 0.0, normal: at.nrm, metal: 0.0 }
    }).base
}

/// `head_man_0` to `head_woman_2`, `head_iris`, `head_white` and `head_teeth`
pub fn baked(name: &str, map: &str) -> Option<Image> {
    if name == "head_teeth" {
        return Some(teeth());
    }
    if let "head_iris" | "head_white" = name {
        return Some(eyes(name == "head_iris"));
    }
    let (sex, tone) = name.strip_prefix("head_")?.split_once('_')?;
    let (woman, tone) = (sex == "woman", tone.parse::<usize>().ok().filter(|t| *t < 3)?);
    let p = PAINTED[usize::from(woman) * 3 + tone].get_or_init(|| {
        let piece = piece(woman);
        let look = Look::new(woman, tone, piece);
        paint(&piece.mesh, &piece.marks, SIZE, &|at| look.skin(at))
    });
    Some(match map {
        "nor" => p.normal.clone(),
        // Shine needs less detail than colour and relief
        "mr" => shrink(&p.mr, SIZE / 2),
        _ => p.base.clone(),
    })
}

fn luma(c: Vec3) -> f32 {
    c.dot(vec3(0.2126, 0.7152, 0.0722))
}

/// What a head of one sex and tone is painted from.
struct Look {
    woman: bool,
    tint: Vec3,
    stubble: f32,
    src: Picture,
    eyes: Vec3,
    canthus: Vec3,
    /// Colour of a cheek, as the skin is where nothing is special
    plain: Vec3,
    lids: [Lids; 2],
    /// The body's skin, which the neck ends in
    body: String,
}

impl Look {
    fn new(woman: bool, tone: usize, piece: &Piece) -> Self {
        let (file, tint, stubble) = TONES[usize::from(woman) * 3 + tone];
        let src = Picture::open(&format!("makehuman_system/skins/{file}"));
        let cheek = piece.eyes + vec3(0.05, -0.045, -0.005);
        let at = (0..piece.mesh.pos.len()).min_by(|&a, &b| piece.mesh.pos[a].distance(cheek).total_cmp(&piece.mesh.pos[b].distance(cheek))).expect("a head");
        let plain = src.color(piece.marks[at].truncate()) * tint;
        let height = |k: usize| piece.rims[k].iter().map(|r| r[0].y).sum::<f32>() / piece.rims[k].len().max(1) as f32;
        let lids = [0, 1].map(|k| Lids::new(&piece.rims[k], &src, (height(k) - height(1 - k)).signum()));
        Self { woman, tint, stubble, src, lids, eyes: piece.eyes, canthus: piece.canthus, plain, body: format!("skin_{}_{tone}", who(woman)) }
    }

    fn skin(&self, at: &Point) -> Texel {
        let p = at.pos;
        let q = p - self.eyes;
        let m = vec3(q.x.abs(), q.y, q.z);
        let (theirs, mark) = (at.flow.truncate(), at.flow.z);
        let near = |c: Vec3, far: f32, close: f32| smooth(far, close, m.distance(c));
        // Above the chin
        let face = smooth(-0.17, -0.12, q.y) * smooth(0.22, 0.18, q.length());

        let mut c = self.src.color(theirs);
        // The upper lid down to its lashes, less of the lower one, which does not move
        let mut upper = 0.0;
        if mark >= 0.0 && m.x < 0.06 && q.y.abs() < 0.04 {
            let lids = &self.lids[usize::from(p.x > 0.0)];
            let ((off, above), out) = (lids.off(theirs), lids.out(theirs));
            let up = smooth(-0.06, 0.06, above);
            c = c.lerp(lids.skin(theirs), smooth(1.3, 0.85, out));
            // Thin skin: a little warmer, and darker where the lashes grow
            upper = up * smooth(1.15, 0.6, out);
            c *= Vec3::ONE.lerp(vec3(0.97, 0.9, 0.88), upper);
            let line = if self.woman { vec3(0.34, 0.24, 0.22) } else { vec3(0.55, 0.43, 0.4) };
            c *= Vec3::ONE.lerp(line, smooth(0.14, 0.02, off) * (0.35 + 0.65 * up));
        }
        c *= self.tint;
        // The pictures have red lips, wider than the lips are: around them their colour goes, their shading stays
        let lip = if mark < 0.0 { 0.0 } else { smooth(LIPS.1 + 0.1, LIPS.1 - 0.3, mark) };
        let around = if mark < 0.0 { 0.0 } else { smooth(LIPS.1 + 7.0, LIPS.1 + 2.0, mark) * (1.0 - lip) };
        c = c.lerp(self.plain * (luma(c) / luma(self.plain)).clamp(0.78, 1.0), around * 0.9);
        // Blood shows less through dark skin
        let fair = smooth(0.03, 0.25, luma(self.plain));
        // Uneven complexion: broad as on the body, then blotches of blood and pigment a few millimetres wide
        c *= Vec3::ONE + vec3(0.1, 0.02, 0.0) * fbm(p * 34.0, 3, 0, 64);
        c *= Vec3::ONE + vec3(0.07, -0.015, -0.03) * fbm(p * 230.0, 2, 0, 81) * face * (0.4 + 0.6 * fair);
        c *= 1.0 + 0.05 * fbm(p * 520.0, 2, 0, 82) * face;
        let red = near(vec3(0.0, -0.036, -0.045), 0.026, 0.008) * 0.8 + near(vec3(0.048, -0.032, -0.012), 0.034, 0.01) * 0.55 + near(vec3(0.088, -0.012, 0.06), 0.03, 0.012) * 0.7;
        c *= Vec3::ONE.lerp(vec3(1.12, 0.76, 0.7), red * face * (0.25 + 0.35 * fair));
        let tired = near(vec3(0.033, -0.012, -0.012), 0.03, 0.012);
        c *= Vec3::ONE.lerp(vec3(0.8, 0.7, 0.7), tired * face * 0.5 * (1.0 - upper));

        // Fine folds: furrows between cells a millimetre wide, deeper ones between larger cells. Pores are
        // pits in the middle of the fine cells, open on the nose, beside it and on the forehead
        let (a, b) = worley(p * 820.0, 0, 62);
        let furrow = smooth(0.14, 0.0, b - a);
        let (a2, b2) = worley(p * 430.0, 0, 83);
        let crease = smooth(0.08, 0.0, b2 - a2);
        let oily = (smooth(0.03, 0.008, m.x) * smooth(-0.05, -0.03, q.y) * smooth(0.02, -0.02, q.z)).max(near(vec3(0.0, -0.025, -0.035), 0.035, 0.015)) * face;
        let open = (0.35 + 0.65 * oily.max(near(vec3(0.03, -0.03, -0.02), 0.03, 0.01))) * face;
        let pore = smooth(0.2, 0.06, a) * open;
        let mut height = -furrow * 0.00005 - crease * 0.00005 - pore * 0.00007;
        let mut rough = 0.69 + 0.06 * noise(p * 60.0, 0, 63) + 0.05 * furrow - 0.09 * oily;
        c *= 1.0 - 0.1 * pore - 0.04 * crease;
        // Lines across the forehead, faint: all faces of a sex have them
        let brow = smooth(0.055, 0.03, m.x) * smooth(0.02, -0.01, q.z) * face;
        for k in 0..3 {
            let y = 0.032 + 0.0105 * k as f32 + 0.0025 * noise(vec3(p.x * 38.0, k as f32 * 7.0, 0.0), 0, 84);
            height -= 0.00005 * brow * smooth(0.0011, 0.0, (q.y - y).abs()) * (0.6 + 0.4 * noise(vec3(p.x * 70.0, k as f32, 3.0), 0, 85));
        }

        // Lips: their own colour up to a clean rim on the ridge, which stands out a little, deeper and wetter
        // towards where they meet, with fine lines across
        let depth = smooth(LIPS.1, LIPS.0 + 1.0, mark);
        let red = vec3(0.8, 0.6, 0.6).lerp(if self.woman { vec3(0.8, 0.4, 0.42) } else { vec3(0.8, 0.57, 0.58) }, fair) * Vec3::ONE.lerp(vec3(0.86, 0.66, 0.66), depth);
        c = c.lerp(self.plain * red * (luma(c) / luma(self.plain)).clamp(0.7, 1.1), lip * 0.92);
        // Where they meet no light gets in. Closed lips lie in each other by a millimetre, and here and there
        // the one comes out in front of the other: from two rings before the line on they darken, or that is a
        // pale dash. Dull, too: shiny, the dark band mirrored the sky as a blue stripe along every lower lip
        let meet = lip * smooth(LIPS.0 + 2.0, LIPS.0 + 0.2, mark);
        // Towards red: in the shade of the upper lip only the sky lights it, and an even grey there turns blue
        c *= Vec3::ONE.lerp(vec3(0.36, 0.2, 0.2), meet);
        // Behind the line a lip is wet red skin whatever the tone of the face, darker the deeper it lies: an
        // open mouth shows it
        let inside = lip * smooth(LIPS.0 + 0.3, LIPS.0 - 1.0, mark);
        let deep = smooth(LIPS.0 - 0.5, LIPS.0 - 4.0, mark);
        c = c.lerp(vec3(0.22, 0.06, 0.058) * (0.7 + 0.3 * fair) * (1.0 - 0.6 * deep), inside);
        let split = smooth(0.35, 0.0, noise(vec3(p.x * 1300.0, p.y * 150.0, p.z * 260.0), 0, 65).abs());
        let fine = smooth(0.3, 0.0, noise(vec3(p.x * 2900.0, p.y * 260.0, p.z * 500.0), 0, 86).abs());
        let lines = (0.7 * split + 0.5 * fine) * smooth(LIPS.1, LIPS.1 - 1.2, mark);
        height += (-lines * 0.00011 - height) * lip;
        if mark >= 0.0 {
            height += 0.0002 * smooth(LIPS.1 + 0.15, LIPS.1 - 0.25, mark);
        }
        c *= 1.0 - 0.14 * lip * lines;
        rough += (0.36 - 0.08 * depth + 0.12 * lines - rough) * lip;
        rough += (0.8 - rough) * meet.max(inside);
        // The rim of a lid is wet and pink, in the shade of the lashes: lighter, it was a pale line on shut lids
        if mark < 0.0 {
            c = c.lerp(luma(c) * vec3(1.5, 0.62, 0.6), 0.6) * 0.65;
            (rough, height) = (0.25, 0.0);
        }
        // The inner corner of an eye is red and wet, whatever the skin, but no brighter than that: on shut lids it
        // is a spot beside the nose
        let corner = smooth(0.0036, 0.0014, m.distance(self.canthus));
        c = c.lerp(vec3(0.5, 0.17, 0.15) * (0.3 + 0.7 * fair), 0.7 * corner);
        rough += (0.25 - rough) * corner;
        height *= 1.0 - corner;

        // Stubble and the shadow of hair on the scalp: single hairs
        let beard = dress::beard_area(q) * face * self.stubble;
        let line = 0.066 - 0.07 * smooth(-0.015, 0.045, q.z) + noise(p * 130.0, 0, 68) * 0.006;
        let scalp = smooth(line - 0.014, line + 0.007, q.y) * smooth(0.075, 0.07, m.x - 0.02 * smooth(0.0, 0.05, q.y)).max(smooth(0.02, 0.05, q.y)) * 0.5 * face;
        let hair = smooth(0.5, 0.2, worley(p * 1300.0, 0, 66).0);
        let shadow = beard.max(scalp);
        c = c.lerp(vec3(0.028, 0.022, 0.018), shadow * (0.5 + 0.5 * hair));
        height += shadow * hair * 0.00006;
        rough += (0.85 - rough) * shadow * 0.6;

        // Dirt in smears, as on the body
        let neck = smooth(-0.1, -0.14, q.y) * smooth(-0.32, -0.2, q.y);
        let smear = smooth(0.05, 0.5, fbm(p * vec3(26.0, 14.0, 26.0), 4, 0, 69) + 0.25 * neck - 0.12 * (1.0 - DIRT));
        let grain = smooth(-0.2, 0.6, noise(p * 420.0, 0, 70) + smear);
        let dirt = smear * (0.35 + 0.4 * grain) * DIRT;
        c = c.lerp(vec3(0.05, 0.037, 0.027), dirt);
        rough += (0.88 - rough) * dirt;
        let mut t = Texel { color: c, rough: rough.clamp(0.2, 0.95), height, normal: at.nrm, metal: 0.0 };
        // Down the neck it turns into the body's skin, which begins at the seam
        let down = smooth(0.3, 1.0, down_the_neck(at.uv));
        if down > 0.0 {
            let body = dress::texel(&self.body, &Point { pos: at.pos, nrm: at.nrm, flow: Vec3::ZERO, uv: theirs });
            t.color = t.color.lerp(body.color, down);
            t.rough += (body.rough - t.rough) * down;
            t.height += (body.height - t.height) * down;
        }
        t
    }
}
