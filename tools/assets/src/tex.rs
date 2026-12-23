//! Textures by key, with a cache of compressed results.
//!
//! Keys: `ph:<id>:<diff|nor|arm>[ops]`, `file:<path under download/>[ops]`,
//! `scan:<atlas>:<diff|nor|arm>`, `bake:<atlas>:<base|nor>`, `body:<model>:<map>`, `worn:<model>:<diff|nor|arm>`, `gen:<name>:<map>`,
//! `relief:<hair|leather|eye>:<path under download/>:<nor|mr>`, read from the colours. Ops on colour: `#d50` removes 50 % of the
//! saturation, `#c50` half of the contrast, `#m.3,.2,.1` scales to this linear mean, `#s1024` limits the size,
//! `#i2` makes what is colourful twice as bright (an iris, not the white around it), `#h.3,.3,.3` paints hair in this mean colour and keeps its light and dark strands,
//! `#e` leaves the lowest eighth to strands that thin out downwards, `#e.5,.5,1` to one colour.

use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Arc, OnceLock};

use cooker::pak;
use cooker::scene::{Image, Role};

use glam::Vec3;

use crate::models::hairline;
use crate::noise::{fbm, hash_bytes, noise};
use crate::{Error, Result, worn, flora, scan, texgen, tuft};

/// Bump when cooking or decoding changes.
const CACHE_VERSION: u64 = 4;
const PREVIEW: u32 = 512;

/// `asm-surv/`, set once at startup.
static ROOT: OnceLock<PathBuf> = OnceLock::new();

pub fn set_root(root: PathBuf) {
    let _ = ROOT.set(root);
}

pub fn root() -> &'static Path {
    ROOT.get_or_init(|| Path::new(env!("CARGO_MANIFEST_DIR")).join("../..").components().collect())
}

pub fn download(path: &str) -> PathBuf {
    root().join("assets/download").join(path)
}

pub struct Cooked {
    pub texture: pak::Texture,
    /// Small uncompressed version for the icon renderer.
    pub preview: Arc<Image>,
}

pub fn role_of(key: &str) -> Role {
    let map = key.split('#').next().unwrap_or("").rsplit(':').next().unwrap_or("");
    match map {
        "nor" => Role::Normal,
        "arm" | "mr" | "data" => Role::MetallicRoughness,
        _ if key.starts_with("file:") && (key.contains("_normal") || key.contains("_nor_gl")) => Role::Normal,
        _ if key.starts_with("file:polyhaven") && key.contains("_arm_") => Role::MetallicRoughness,
        _ => Role::Color,
    }
}

/// Paints what is not in the cache yet. Outside the thread pool: a worker that waits for a
/// painter could be the one the painter waits for.
pub fn paint_ahead(keys: &[String]) {
    let mut wanted: Vec<&str> = keys
        .iter()
        .filter(|k| k.starts_with("body:") && !is_painted(k))
        .filter_map(|k| k.split('#').next()?.rsplit_once(':').map(|k| k.0))
        .collect();
    wanted.sort_unstable();
    wanted.dedup();
    std::thread::scope(|s| {
        for name in wanted {
            s.spawn(move || load(&format!("{name}:base")));
        }
    });
}

pub fn cook(key: &str) -> Result<Cooked> {
    let source = source_file(key);
    // Generated images are cheap, so their pixels are the cache key.
    let (image, stamp) = match &source {
        Some(path) => {
            let meta = fs::metadata(path).map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
            // The strands of `#e` are painted here, so this file is part of their key
            let painter = if key.contains("#e") { hash_bytes(include_bytes!("tex.rs")) } else { 0 };
            (None, hash_bytes(format!("{key}:{}", meta.len()).as_bytes()) ^ painter)
        }
        None if key.starts_with("body:") => (None, painted_stamp(key)),
        None => {
            // Painting takes a while, its stamp is known before.
            if let Some(baked) = key.strip_prefix("worn:") {
                (None, worn::stamp(baked)? ^ hash_bytes(key.as_bytes()))
            } else {
                let image = load(key)?;
                let stamp = hash_bytes(&image.pixels) ^ hash_bytes(key.as_bytes());
                (Some(image), stamp)
            }
        }
    };
    let cache = cache_file(stamp);
    if let Some(cooked) = fs::read(&cache).ok().and_then(|b| from_cache(&b)) {
        return Ok(cooked);
    }
    let image = image.map_or_else(|| load(key), Ok)?;
    let texture =
        cooker::texture::cook(&image, role_of(key)).map_err(|e| Error::new(format!("{key}: {e}")))?;
    let cooked = Cooked { texture, preview: Arc::new(shrink(&image, PREVIEW)) };
    if let Some(dir) = cache.parent() {
        fs::create_dir_all(dir).map_err(|e| Error::new(e.to_string()))?;
    }
    // Written under another name first, so a killed run leaves no torn entry.
    let part = cache.with_extension("part");
    fs::write(&part, to_cache(&cooked)).map_err(|e| Error::new(e.to_string()))?;
    fs::rename(&part, &cache).map_err(|e| Error::new(e.to_string()))?;
    Ok(cooked)
}

fn cache_file(stamp: u64) -> PathBuf {
    root().join("build/assets/cache").join(format!("{:016x}.tex", stamp ^ CACHE_VERSION))
}

/// Painting takes seconds, so the painters themselves are the cache key.
fn painted_stamp(key: &str) -> u64 {
    hash_bytes(key.as_bytes()) ^ painters()
}

fn is_painted(key: &str) -> bool {
    cache_file(painted_stamp(key)).exists()
}

/// Hash of everything that decides what a baked texture looks like.
fn painters() -> u64 {
    [
        include_bytes!("models/animals.rs").as_slice(), include_bytes!("models/chars.rs"), include_bytes!("models/dress.rs"),
        include_bytes!("sculpt.rs"), include_bytes!("fur.rs"), include_bytes!("human.rs"), include_bytes!("noise.rs"), include_bytes!("scan.rs"),
    ]
    .iter()
    .fold(0, |h, b| h.rotate_left(7) ^ hash_bytes(b))
}

fn to_cache(c: &Cooked) -> Vec<u8> {
    let t = &c.texture;
    let p = &c.preview;
    let mut out = Vec::with_capacity(t.data.len() + p.pixels.len() + 32);
    for v in [t.width, t.height, t.mip_count, t.format, t.data.len() as u32, p.width, p.height] {
        out.extend(v.to_le_bytes());
    }
    out.extend(&t.data);
    out.extend(&p.pixels);
    out
}

fn from_cache(b: &[u8]) -> Option<Cooked> {
    let word = |i: usize| Some(u32::from_le_bytes(b.get(i * 4..i * 4 + 4)?.try_into().ok()?));
    let len = word(4)? as usize;
    let (pw, ph) = (word(5)?, word(6)?);
    let data = b.get(28..28 + len)?.to_vec();
    let pixels = b.get(28 + len..)?.to_vec();
    if pixels.len() != (pw * ph * 4) as usize {
        return None;
    }
    Some(Cooked {
        texture: pak::Texture {
            width: word(0)?,
            height: word(1)?,
            mip_count: word(2)?,
            format: word(3)?,
            data,
        },
        preview: Arc::new(Image { width: pw, height: ph, pixels }),
    })
}

fn source_file(key: &str) -> Option<PathBuf> {
    let plain = key.split('#').next()?;
    if let Some(path) = plain.strip_prefix("file:") {
        return Some(download(path));
    }
    let (id, map) = plain.strip_prefix("ph:")?.split_once(':')?;
    let file = |res| download(&format!("polyhaven/tex/{id}_{map}_{res}.jpg"));
    // The finest there is; 4k only for what is laid out over several metres
    Some(["4k", "2k"].map(file).into_iter().find(|p| p.exists()).unwrap_or_else(|| file("1k")))
}

pub fn load(key: &str) -> Result<Image> {
    let mut parts = key.split('#');
    let plain = parts.next().unwrap_or("");
    let mut image = if let Some(path) = source_file(key) {
        read_image(&path)?
    } else if let Some(rest) = plain.strip_prefix("scan:") {
        scan::atlas_image(rest)?
    } else if let Some(rest) = plain.strip_prefix("bake:") {
        if let Some(map) = rest.strip_prefix("tuft:") { tuft::image(map)? } else { flora::image(rest)? }
    } else if let Some(rest) = plain.strip_prefix("worn:") {
        worn::image(rest)?
    } else if let Some(rest) = plain.strip_prefix("relief:") {
        texgen::relief(rest)?
    } else if let Some(rest) = plain.strip_prefix("gen:") {
        texgen::generate(rest)?
    } else if let Some(rest) = plain.strip_prefix("body:") {
        crate::models::animals::baked(rest)?
    } else {
        return Err(Error::new(format!("bad texture key '{key}'")));
    };
    // Roughness needs less detail than colour.
    if !plain.starts_with("gen:") && !plain.starts_with("body:") && role_of(key) == Role::MetallicRoughness {
        image = shrink(&image, if plain.starts_with("worn:") { image.width / 2 } else { 1024 });
    }
    // Relief of held things, half the size of the colour does. The hands are always in view.
    if plain.starts_with("worn:") && !plain.starts_with("worn:arms_") && role_of(key) == Role::Normal {
        image = shrink(&image, 1024);
    }
    for op in parts {
        apply(&mut image, op).ok_or_else(|| Error::new(format!("bad texture op '{op}'")))?;
    }
    Ok(image)
}

pub fn read_image(path: &Path) -> Result<Image> {
    let decoded = image::open(path).map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
    let rgba = decoded.into_rgba8();
    Ok(Image { width: rgba.width(), height: rgba.height(), pixels: rgba.into_raw() })
}

fn apply(image: &mut Image, op: &str) -> Option<()> {
    let (kind, value) = op.split_at_checked(1)?;
    match kind {
        "d" => {
            let amount = value.parse::<f32>().ok()? / 100.0;
            map_linear(image, |c| {
                let l = c[0] * 0.2126 + c[1] * 0.7152 + c[2] * 0.0722;
                c.map(|v| v + (l - v) * amount)
            });
        }
        "m" => {
            let want: Vec<f32> = value.split(',').map(|v| v.parse().ok()).collect::<Option<_>>()?;
            let mut sum = [0.0f64; 3];
            map_linear(image, |c| {
                (0..3).for_each(|i| sum[i] += f64::from(c[i]));
                c
            });
            let count = f64::from(image.width * image.height);
            let gain: [f32; 3] =
                std::array::from_fn(|i| *want.get(i).unwrap_or(&0.5) / (sum[i] / count).max(1e-4) as f32);
            map_linear(image, |c| std::array::from_fn(|i| c[i] * gain[i]));
        }
        // Pulls every texel towards the mean
        "c" => {
            let amount = value.parse::<f32>().ok()? / 100.0;
            let mut sum = [0.0f64; 3];
            map_linear(image, |c| {
                (0..3).for_each(|i| sum[i] += f64::from(c[i]));
                c
            });
            let mean = sum.map(|s| (s / f64::from(image.width * image.height)) as f32);
            map_linear(image, |c| std::array::from_fn(|i| c[i] + (mean[i] - c[i]) * amount));
        }
        // Repaints what is green and leaves the rust.
        "p" => {
            let want: Vec<f32> = value.split(',').map(|v| v.parse().ok()).collect::<Option<_>>()?;
            let want: [f32; 3] = want.try_into().ok()?;
            let green = |c: [f32; 3]| ((c[1] - c[0] * 0.92) / (c[1] + 0.01) * 5.0).clamp(0.0, 1.0);
            let luma = |c: [f32; 3]| c[0] * 0.2126 + c[1] * 0.7152 + c[2] * 0.0722;
            let (mut sum, mut weight) = (0.0f64, 0.0f64);
            map_linear(image, |c| {
                sum += f64::from(luma(c) * green(c));
                weight += f64::from(green(c));
                c
            });
            let mean = (sum / weight.max(1.0)) as f32;
            map_linear(image, |c| {
                let (m, l) = (green(c), luma(c) / mean.max(1e-3));
                std::array::from_fn(|i| c[i] * (1.0 - m) + want[i] * l * m)
            });
        }
        // Tileable rust blooms over this share of the surface.
        "r" => {
            let share = value.parse::<f32>().ok()? / 100.0;
            let (w, mut i) = (image.width, 0u32);
            let scale = 8.0 / w as f32;
            map_linear(image, |c| {
                let p = Vec3::new((i % w) as f32, (i / w) as f32, 0.0) * scale;
                i += 1;
                let bloom = fbm(p, 6, 8, 17) * 0.5 + 0.5;
                let speck = fbm(p * 4.0, 4, 32, 23) * 0.5 + 0.5;
                let v = bloom * 0.8 + speck * 0.2 - (0.72 - share * 0.62);
                let m = (v * 18.0).clamp(0.0, 1.0);
                let edge = (v * 9.0 + 0.45).clamp(0.0, 1.0) * 0.45;
                let tone = 0.55 + speck * 0.9;
                let rust = [0.15 * tone, 0.058 * tone, 0.026 * tone];
                std::array::from_fn(|k| {
                    let stained = c[k] * (1.0 - edge) + c[k] * [0.75, 0.5, 0.35][k] * edge;
                    stained * (1.0 - m) + rust[k] * m
                })
            });
        }
        "i" => {
            let gain = value.parse::<f32>().ok()? - 1.0;
            map_linear(image, |c| {
                let (lo, hi) = (c[0].min(c[1]).min(c[2]), c[0].max(c[1]).max(c[2]));
                let colourful = (((hi - lo) / (hi + 0.002) - 0.4) * 4.0).clamp(0.0, 1.0);
                c.map(|v| v * (1.0 + gain * colourful))
            });
        }
        "h" => {
            let want: Vec<f32> = value.split(',').map(|v| v.parse().ok()).collect::<Option<_>>()?;
            let want: [f32; 3] = want.try_into().ok()?;
            let luma = |p: &[u8; 4]| [0.2126, 0.7152, 0.0722].iter().zip(p).map(|(k, v)| k * srgb_to_linear(f32::from(*v) / 255.0)).sum::<f32>();
            let texels = image.pixels.as_chunks_mut::<4>().0;
            let (sum, weight) = texels.iter().fold((0.0f64, 1e-6f64), |(s, w), p| {
                let a = f64::from(p[3]) / 255.0;
                (s + f64::from(luma(p)) * a, w + a)
            });
            let mean = (sum / weight) as f32;
            for p in texels {
                // What can't be seen gets the mean, so mips don't darken the edges
                let a = (f32::from(p[3]) / 64.0).min(1.0);
                let l = 1.0 + ((luma(p) / mean.max(1e-4)).clamp(0.3, 2.4) - 1.0) * a;
                (0..3).for_each(|i| p[i] = (linear_to_srgb(want[i] * l) * 255.0 + 0.5) as u8);
            }
        }
        // Squeezed to make room for strands of hair that end below it, or for one colour
        "e" => {
            let fill: Vec<f32> = value.split(',').filter_map(|v| v.parse().ok()).collect();
            let (w, h) = (image.width, image.height);
            let keep = (h as f32 * hairline::KEPT) as u32;
            let old = image.pixels.clone();
            let texel = |x: u32, y: u32| ((y * w + x) * 4) as usize;
            for (x, y) in (0..w * h).map(|i| (i % w, i / w)) {
                let to = texel(x, y);
                if y < keep {
                    let from = y as f32 / hairline::KEPT;
                    let (a, f) = (from as u32, from.fract());
                    for k in 0..4 {
                        let (p, q) = (old[texel(x, a) + k], old[texel(x, (a + 1).min(h - 1)) + k]);
                        image.pixels[to + k] = (f32::from(p) + (f32::from(q) - f32::from(p)) * f + 0.5) as u8;
                    }
                } else if let [r, g, b] = fill[..] {
                    image.pixels[to..to + 4].copy_from_slice(&[r, g, b, 1.0].map(|v| (v * 255.0) as u8));
                } else {
                    let v = (y - keep) as f32 / (h - keep) as f32;
                    let u = x as f32 / w as f32;
                    let bend = v * (0.022 * noise(Vec3::new(u * 14.0, 0.0, 3.0), 14, 191) + 0.007 * noise(Vec3::new(u * 90.0, v * 1.5, 7.0), 90, 195));
                    // Short hairs that get rarer
                    let tuft = noise(Vec3::new((u + bend) * 30.0, 0.0, 0.0), 30, 192);
                    let hair = noise(Vec3::new((u + bend) * 300.0, v * 2.5, 5.0), 300, 193) + 0.5 * noise(Vec3::new((u + bend) * 520.0, v * 7.0, 11.0), 520, 196);
                    let dense = 0.95 - 1.75 * v + 0.12 * tuft;
                    let grey = linear_to_srgb(0.36 + 0.3 * noise(Vec3::new((u + bend) * 150.0, v * 3.0, 9.0), 150, 194));
                    let alpha = (0.4 + dense + hair * 1.6).clamp(0.0, 1.0);
                    image.pixels[to..to + 4].copy_from_slice(&[grey, grey, grey, alpha].map(|v| (v * 255.0) as u8));
                }
            }
        }
        "s" => *image = shrink(image, value.parse().ok()?),
        _ => return None,
    }
    Some(())
}

pub fn srgb_to_linear(v: f32) -> f32 {
    if v <= 0.04045 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
}

pub fn linear_to_srgb(v: f32) -> f32 {
    if v <= 0.003_130_8 { v.max(0.0) * 12.92 } else { 1.055 * v.min(1.0).powf(1.0 / 2.4) - 0.055 }
}

fn map_linear(image: &mut Image, mut f: impl FnMut([f32; 3]) -> [f32; 3]) {
    let table: [f32; 256] = std::array::from_fn(|i| srgb_to_linear(i as f32 / 255.0));
    for p in image.pixels.as_chunks_mut::<4>().0 {
        let c = f([p[0], p[1], p[2]].map(|v| table[v as usize]));
        for i in 0..3 {
            p[i] = (linear_to_srgb(c[i]) * 255.0 + 0.5) as u8;
        }
    }
}

/// Halves until the larger side fits.
pub fn shrink(image: &Image, side: u32) -> Image {
    let mut out = image.clone();
    while out.width.max(out.height) > side {
        let (w, h) = ((out.width / 2).max(1), (out.height / 2).max(1));
        let mut pixels = Vec::with_capacity((w * h * 4) as usize);
        for y in 0..h {
            for x in 0..w {
                for c in 0..4 {
                    let at = |dx: u32, dy: u32| {
                        let (px, py) = ((x * 2 + dx).min(out.width - 1), (y * 2 + dy).min(out.height - 1));
                        u32::from(out.pixels[((py * out.width + px) * 4 + c) as usize])
                    };
                    pixels.push(((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4) as u8);
                }
            }
        }
        out = Image { width: w, height: h, pixels };
    }
    out
}
