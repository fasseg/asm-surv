//! Glyph outlines, text drawing for screens and labels, and the signed distance field atlas.

use std::collections::BTreeSet;
use std::sync::OnceLock;

use cooker::scene::Image;
use glam::{Vec2, vec2};
use rayon::prelude::*;

use crate::tex::download;
use crate::{Error, Result};

/// Pixels per em in the atlas.
pub const GLYPH_PX: f32 = 48.0;
/// Distance in pixels that maps from the edge (0.5) to 0 or 1.
pub const SPREAD_PX: f32 = 8.0;
const ATLAS_WIDTH: u32 = 1024;
const SYMBOLS: &str = "°•–—…‘’“”✓✕✗×←↑→↓↔€µ²³½±÷≤≥≈∞Ω★▲▼◀▶■□●○";

pub struct Font {
    face: ttf_parser::Face<'static>,
    em: f32,
}

#[derive(Clone, Copy, Debug)]
pub struct Glyph {
    pub codepoint: u32,
    /// u0, v0, u1, v1
    pub uv: [f32; 4],
    /// x0, y0, x1, y1 in em, y down from the baseline
    pub plane: [f32; 4],
    pub advance: f32,
}

pub struct Atlas {
    pub name: &'static str,
    pub image: Image,
    pub line_height: f32,
    pub ascent: f32,
    pub glyphs: Vec<Glyph>,
}

type Outline = Vec<Vec<Vec2>>;

impl Font {
    fn load(path: &str) -> Result<Self> {
        let path = download(path);
        let data = std::fs::read(&path)
            .map_err(|e| Error::new(format!("{}: {e}, run assets/fetch.sh", path.display())))?;
        // Lives as long as the program.
        let face = ttf_parser::Face::parse(Box::leak(data.into_boxed_slice()), 0)
            .map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
        let em = f32::from(face.units_per_em());
        Ok(Self { face, em })
    }

    fn has(&self, c: char) -> bool {
        self.face.glyph_index(c).is_some()
    }

    fn advance(&self, c: char) -> f32 {
        let glyph = self.face.glyph_index(c).unwrap_or_default();
        f32::from(self.face.glyph_hor_advance(glyph).unwrap_or(0)) / self.em
    }

    /// Closed polylines in em, y up.
    fn outline(&self, c: char) -> Outline {
        let mut b = Flatten { scale: 1.0 / self.em, ..Flatten::default() };
        if let Some(glyph) = self.face.glyph_index(c) {
            self.face.outline_glyph(glyph, &mut b);
        }
        b.contours
    }
}

#[derive(Default)]
struct Flatten {
    scale: f32,
    contours: Outline,
}

impl Flatten {
    fn last(&self) -> Vec2 {
        self.contours.last().and_then(|c| c.last()).copied().unwrap_or(Vec2::ZERO)
    }

    fn add(&mut self, p: Vec2) {
        if let Some(c) = self.contours.last_mut() {
            c.push(p);
        }
    }
}

impl ttf_parser::OutlineBuilder for Flatten {
    fn move_to(&mut self, x: f32, y: f32) {
        self.contours.push(vec![vec2(x, y) * self.scale]);
    }
    fn line_to(&mut self, x: f32, y: f32) {
        self.add(vec2(x, y) * self.scale);
    }
    fn quad_to(&mut self, x1: f32, y1: f32, x: f32, y: f32) {
        let (a, b, c) = (self.last(), vec2(x1, y1) * self.scale, vec2(x, y) * self.scale);
        for i in 1..=10 {
            let t = i as f32 / 10.0;
            self.add(a.lerp(b, t).lerp(b.lerp(c, t), t));
        }
    }
    fn curve_to(&mut self, x1: f32, y1: f32, x2: f32, y2: f32, x: f32, y: f32) {
        let s = self.scale;
        let (a, b, c, d) = (self.last(), vec2(x1, y1) * s, vec2(x2, y2) * s, vec2(x, y) * s);
        for i in 1..=14 {
            let t = i as f32 / 14.0;
            let (ab, bc, cd) = (a.lerp(b, t), b.lerp(c, t), c.lerp(d, t));
            self.add(ab.lerp(bc, t).lerp(bc.lerp(cd, t), t));
        }
    }
    fn close(&mut self) {}
}

/// Positive inside (non-zero winding).
fn signed_distance(outline: &Outline, p: Vec2) -> f32 {
    let (mut best, mut winding) = (f32::INFINITY, 0);
    for c in outline {
        for i in 0..c.len() {
            let (a, b) = (c[i], c[(i + 1) % c.len()]);
            let ab = b - a;
            let t = ((p - a).dot(ab) / ab.length_squared().max(1e-12)).clamp(0.0, 1.0);
            best = best.min(p.distance_squared(a + ab * t));
            if (a.y <= p.y) != (b.y <= p.y) {
                let side = ab.perp_dot(p - a);
                if b.y > a.y && side > 0.0 {
                    winding += 1;
                } else if b.y < a.y && side < 0.0 {
                    winding -= 1;
                }
            }
        }
    }
    if winding != 0 { best.sqrt() } else { -best.sqrt() }
}

struct Fonts {
    ui: Font,
    mono: Font,
    head: Font,
}

static FONTS: OnceLock<Fonts> = OnceLock::new();

pub fn init() -> Result<()> {
    if FONTS.get().is_none() {
        let _ = FONTS.set(Fonts {
            ui: Font::load("fonts/Barlow-Medium.ttf")?,
            mono: Font::load("fonts/JetBrainsMono-Regular.ttf")?,
            head: Font::load("fonts/BarlowCondensed-SemiBold.ttf")?,
        });
    }
    Ok(())
}

fn fonts() -> &'static Fonts {
    FONTS.get().expect("font::init ran")
}

/// Calls `put(x, y, coverage)` for text whose top left is `at`, `px` pixels per em.
pub fn draw_text(text: &str, mono: bool, at: Vec2, px: f32, mut put: impl FnMut(i32, i32, f32)) {
    let font = if mono { &fonts().mono } else { &fonts().ui };
    let mut pen = at + vec2(0.0, px * 0.8);
    for c in text.chars() {
        let outline = font.outline(c);
        let points = outline.iter().flatten();
        let (lo, hi) = points.fold((Vec2::INFINITY, Vec2::NEG_INFINITY), |(l, h), p| (l.min(*p), h.max(*p)));
        if lo.x <= hi.x {
            let (x0, x1) = ((pen.x + lo.x * px) as i32 - 1, (pen.x + hi.x * px) as i32 + 1);
            let (y0, y1) = ((pen.y - hi.y * px) as i32 - 1, (pen.y - lo.y * px) as i32 + 1);
            for y in y0..=y1 {
                for x in x0..=x1 {
                    let p = vec2(x as f32 + 0.5 - pen.x, pen.y - y as f32 - 0.5) / px;
                    let cover = (signed_distance(&outline, p) * px + 0.5).clamp(0.0, 1.0);
                    if cover > 0.0 {
                        put(x, y, cover);
                    }
                }
            }
        }
        pen.x += font.advance(c) * px;
    }
}

pub fn text_width(text: &str, mono: bool, px: f32) -> f32 {
    let font = if mono { &fonts().mono } else { &fonts().ui };
    text.chars().map(|c| font.advance(c) * px).sum()
}

pub fn atlases() -> [Atlas; 3] {
    let f = fonts();
    [atlas("ui", &f.ui, &f.mono), atlas("mono", &f.mono, &f.ui), atlas("head", &f.head, &f.ui)]
}

fn atlas(name: &'static str, font: &Font, fallback: &Font) -> Atlas {
    let latin = (0x20..0x7f).chain(0xa0..0x100).filter_map(char::from_u32);
    let chars: BTreeSet<char> = latin.chain(SYMBOLS.chars()).collect();
    let mono_advance = (name == "mono").then(|| font.advance('0'));
    let fields: Vec<(char, Vec<f32>, u32, u32, Vec2, f32)> = chars
        .into_iter()
        .filter_map(|c| {
            let source = if font.has(c) { font } else { fallback };
            source.has(c).then_some((c, source))
        })
        .par_bridge()
        .map(|(c, source)| {
            let outline = source.outline(c);
            let advance = mono_advance.unwrap_or_else(|| source.advance(c));
            let (lo, hi) = outline
                .iter()
                .flatten()
                .fold((Vec2::INFINITY, Vec2::NEG_INFINITY), |(l, h), p| (l.min(*p), h.max(*p)));
            if lo.x > hi.x {
                return (c, Vec::new(), 0, 0, Vec2::ZERO, advance);
            }
            let origin = (lo * GLYPH_PX).floor() - SPREAD_PX;
            let size = (hi * GLYPH_PX).ceil() + SPREAD_PX - origin;
            let (w, h) = (size.x as u32, size.y as u32);
            // Row 0 is the top.
            let field = (0..w * h)
                .map(|i| {
                    let px = vec2((i % w) as f32 + 0.5, h as f32 - (i / w) as f32 - 0.5);
                    let d = signed_distance(&outline, (origin + px) / GLYPH_PX) * GLYPH_PX;
                    (0.5 + d / (2.0 * SPREAD_PX)).clamp(0.0, 1.0)
                })
                .collect();
            (c, field, w, h, origin, advance)
        })
        .collect();
    let mut fields = fields;
    // Tall glyphs first pack well on shelves.
    fields.sort_by_key(|f| (std::cmp::Reverse(f.3), f.0));
    let (mut x, mut y, mut shelf) = (0, 0, 0);
    let mut placed = Vec::new();
    for f in &fields {
        // Multiples of four keep glyphs in blocks of their own.
        let (w, h) = (f.2.next_multiple_of(4), f.3.next_multiple_of(4));
        if x + w > ATLAS_WIDTH {
            (x, y, shelf) = (0, y + shelf, 0);
        }
        placed.push((x, y));
        x += w;
        shelf = shelf.max(h);
    }
    let height = (y + shelf).next_power_of_two();
    let mut pixels = [0, 0, 0, 255].repeat((ATLAS_WIDTH * height) as usize);
    let mut glyphs = Vec::new();
    for ((c, field, w, h, origin, advance), (px, py)) in fields.iter().zip(placed) {
        for (i, v) in field.iter().enumerate() {
            let (gx, gy) = (i as u32 % w, i as u32 / w);
            let at = (((py + gy) * ATLAS_WIDTH + px + gx) * 4) as usize;
            pixels[at..at + 3].fill((v * 255.0).round() as u8);
        }
        let (aw, ah) = (ATLAS_WIDTH as f32, height as f32);
        let empty = field.is_empty();
        glyphs.push(Glyph {
            codepoint: *c as u32,
            uv: if empty {
                [0.0; 4]
            } else {
                [px as f32 / aw, py as f32 / ah, (px + w) as f32 / aw, (py + h) as f32 / ah]
            },
            plane: if empty {
                [0.0; 4]
            } else {
                [origin.x, -(origin.y + *h as f32), origin.x + *w as f32, -origin.y].map(|v| v / GLYPH_PX)
            },
            advance: *advance,
        });
    }
    glyphs.sort_by_key(|g| g.codepoint);
    let metric = |v: i16| f32::from(v) / font.em;
    let (ascent, descent) = (metric(font.face.ascender()), metric(font.face.descender()));
    Atlas {
        name,
        image: Image { width: ATLAS_WIDTH, height, pixels },
        line_height: ascent - descent + metric(font.face.line_gap()),
        ascent,
        glyphs,
    }
}
