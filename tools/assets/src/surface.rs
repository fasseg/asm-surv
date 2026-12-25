//! Tiling surfaces made with localpipe (`make_material`): colour, relief and occlusion with roughness and metal, as
//! three JPEGs under `assets/download/made/surfaces/`. Like the made models they are not part of the repository:
//! a model asks `has` and builds what it built before without them. See assets/MADE.md.

use std::collections::{BTreeMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Mutex, OnceLock};

use cooker::scene::Image;
use image::codecs::jpeg::JpegEncoder;
use image::imageops::FilterType;

use crate::made::Look;
use crate::mats::{Mat, MatId};
use crate::noise::hash_bytes;
use crate::tex::download;
use crate::{Error, Result};

const MAPS: [&str; 3] = ["diff", "nor", "arm"];

fn file(name: &str, map: &str) -> PathBuf {
    download("made/surfaces").join(format!("{name}.{map}.jpg"))
}

/// Names of the surfaces that are there with all three maps.
fn names() -> &'static HashSet<String> {
    static NAMES: OnceLock<HashSet<String>> = OnceLock::new();
    NAMES.get_or_init(|| {
        // ASSETS_NO_MADE=1 builds everything as if the set were not there, to compare
        if std::env::var_os("ASSETS_NO_MADE").is_some_and(|v| v != "0") {
            return HashSet::new();
        }
        let found = fs::read_dir(download("made/surfaces")).into_iter().flatten().flatten();
        let stems = found.filter_map(|f| f.file_name().to_str()?.strip_suffix(".diff.jpg").map(str::to_string));
        stems.filter(|n| MAPS.iter().all(|m| file(n, m).exists())).collect()
    })
}

/// Whether this surface is there. Without it the caller builds what it built before.
pub fn has(name: &str) -> bool {
    names().contains(name)
}

fn split(key: &str) -> Result<(&str, &str)> {
    key.split_once(':').filter(|(_, map)| MAPS.contains(map)).ok_or_else(|| Error::new(format!("bad surface texture '{key}'")))
}

/// Changes with the file, for the cache of cooked textures. `key` is `<name>:<diff|nor|arm>`.
pub fn stamp(key: &str) -> Result<u64> {
    let (name, map) = split(key)?;
    let path = file(name, map);
    let bytes = fs::read(&path).map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
    Ok(hash_bytes(&bytes) ^ hash_bytes(key.as_bytes()))
}

pub fn image(key: &str) -> Result<Image> {
    let (name, map) = split(key)?;
    crate::tex::read_image(&file(name, map))
}

/// The material of a surface, one repeat `tile` metres wide, with the dirt and worn edges of `like` from the
/// library. Call it only after `has`.
pub fn mat(name: &str, tile: f32, like: &str) -> MatId {
    tinted(name, name, tile, like, [1.0; 3])
}

/// The same pictures under another name and in another shade: it costs a draw, not memory.
pub fn tinted(shade: &str, name: &str, tile: f32, like: &str, tint: [f32; 3]) -> MatId {
    Mat::register(Mat {
        name: shade.into(),
        tint,
        base: Some(format!("surf:{name}:diff")),
        mr: Some(format!("surf:{name}:arm")),
        normal: Some(format!("surf:{name}:nor")),
        tile,
        paint: Mat::get(Mat::by_name(like)).paint,
        ..Mat::default()
    })
}

/// The same without dirt and worn edges, for undersides: `bake` leaves its faces whole.
pub fn bare(shade: &str, name: &str, tile: f32, tint: [f32; 3]) -> MatId {
    Mat::register(Mat {
        name: shade.into(),
        tint,
        base: Some(format!("surf:{name}:diff")),
        mr: Some(format!("surf:{name}:arm")),
        normal: Some(format!("surf:{name}:nor")),
        tile,
        ..Mat::default()
    })
}

/// Takes one material out of a GLB of localpipe (`make_building_pieces` writes its materials into the sample it
/// returns) and keeps it as a surface: colour and relief `side` pixels wide, occlusion with roughness and metal
/// half of that. `material` is the end of its name in the file. `settings` are those of `made::Look`,
/// `rough=P` raises roughness to the power P (below 1 dulls), `fade=P` and `metal=P` keep the share P of the colour
/// and of the metal, `cap=P` takes the glare out of spots brighter than P (of 1), `heal=TO,FROM,WIDTH` lays one upright
/// strip of the picture over another (to lose a streak that would come back in every copy of a piece), and `turn` turns
/// the picture a quarter clockwise: planks and timber of the library have their grain from top to bottom.
pub fn ingest(from: &Path, material: &str, name: &str, side: u32, note: &str, settings: &[&str]) -> Result<()> {
    let (own, colour): (Vec<&str>, Vec<&str>) = settings.iter().partition(|s| ["rough=", "fade=", "metal=", "cap=", "heal=", "turn"].iter().any(|k| s.starts_with(k)));
    let turn = own.contains(&"turn");
    let number = |key: &str| own.iter().find_map(|s| s.strip_prefix(key)).map_or(Ok(1.0), |v| v.parse::<f32>()).ok().filter(|p| (0.1..=4.0).contains(p)).ok_or_else(|| Error::new(format!("{key}0.1..4")));
    let (rough, fade, metal, cap) = (number("rough=")?, number("fade=")?, number("metal=")?, number("cap=")?);
    let heal: Option<[f32; 3]> = match own.iter().find_map(|s| s.strip_prefix("heal=")) {
        Some(v) => {
            let shares: Vec<f32> = v.split(',').filter_map(|v| v.parse().ok()).filter(|v| (0.001..1.0).contains(v)).collect();
            Some(shares.try_into().map_err(|_| Error::new("heal=TO,FROM,WIDTH, shares of the width"))?)
        }
        None => None,
    };
    let look = Look::read(&colour)?;
    let ok = |s: &str| !s.is_empty() && s.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_');
    if !ok(name) || !(64..=4096).contains(&side) || !side.is_power_of_two() {
        return Err(Error::new("name in lower case letters, digits and _; side a power of two from 64 to 4096"));
    }
    let what = from.display().to_string();
    let glb = gltf::Gltf::from_slice(&fs::read(from).map_err(|e| Error::new(format!("{what}: {e}")))?).map_err(|e| Error::new(format!("{what}: {e}")))?;
    let bin = glb.blob.as_deref().ok_or_else(|| Error::new(format!("{what}: not a GLB with its data inside")))?;
    let found: Vec<_> = glb.document.materials().filter(|m| m.name().is_some_and(|n| n.ends_with(material))).collect();
    let [m] = found.as_slice() else {
        let all: Vec<&str> = glb.document.materials().filter_map(|m| m.name()).collect();
        return Err(Error::new(format!("{what}: {} materials end with '{material}', it has {all:?}", found.len())));
    };
    let pbr = m.pbr_metallic_roughness();
    let textures = [pbr.base_color_texture().map(|t| t.texture()), m.normal_texture().map(|t| t.texture()), pbr.metallic_roughness_texture().map(|t| t.texture())];
    let dir = download("made/surfaces");
    fs::create_dir_all(&dir).map_err(|e| Error::new(format!("{}: {e}", dir.display())))?;
    let mut sizes = Vec::new();
    for ((map, texture), quality) in MAPS.iter().zip(textures).zip([92u8, 94, 88]) {
        let bad = |why: &str| Error::new(format!("{what}: {map} map {why}"));
        let gltf::image::Source::View { view, .. } = texture.ok_or_else(|| bad("is missing"))?.source().source() else {
            return Err(bad("is not inside the file"));
        };
        let bytes = bin.get(view.offset()..view.offset() + view.length()).ok_or_else(|| bad("is cut off"))?;
        let side = if *map == "arm" { (side / 2).max(64) } else { side };
        let mut rgb = image::load_from_memory(bytes).map_err(|e| bad(&e.to_string()))?.resize_exact(side, side, FilterType::Lanczos3).into_rgb8();
        if turn {
            // A quarter turn clockwise: what ran from left to right runs from top to bottom
            rgb = image::imageops::rotate90(&rgb);
            if *map == "nor" {
                // The slopes turn with the picture: right becomes down, up becomes right (green is up, as in glTF)
                rgb.pixels_mut().for_each(|p| (p[0], p[1]) = (p[1], 255 - p[0]));
            }
        }
        if let Some([to, from, wide]) = heal {
            let (old, n) = (rgb.clone(), side as f32);
            for (x, y, p) in rgb.enumerate_pixels_mut() {
                // From the middle of the strip, the short way round; the outer third fades over
                let d = (x as f32 / n - to + 0.5).rem_euclid(1.0) - 0.5;
                let share = ((0.5 - d.abs() / wide) * 6.0).clamp(0.0, 1.0);
                if share > 0.0 {
                    let q = old.get_pixel((((from + d).rem_euclid(1.0) * n) as u32).min(side - 1), y);
                    p.0 = std::array::from_fn(|k| (f32::from(p[k]) * (1.0 - share) + f32::from(q[k]) * share + 0.5) as u8);
                }
            }
        }
        match *map {
            "diff" => {
                if cap < 1.0 {
                    // Pulls what is brighter than the cap most of the way down to it
                    rgb.pixels_mut().for_each(|p| {
                        let light = f32::from(p[0].max(p[1]).max(p[2])) / 255.0;
                        if light > cap {
                            p.0 = p.0.map(|v| (f32::from(v) * (cap + (light - cap) * 0.15) / light + 0.5) as u8);
                        }
                    });
                }
                look.paint(&mut rgb);
                if fade != 1.0 {
                    rgb.pixels_mut().for_each(|p| {
                        let grey = 0.3 * f32::from(p[0]) + 0.6 * f32::from(p[1]) + 0.1 * f32::from(p[2]);
                        p.0 = p.0.map(|v| (grey + (f32::from(v) - grey) * fade + 0.5) as u8);
                    });
                }
            }
            "arm" => {
                let table: [u8; 256] = std::array::from_fn(|v| ((v as f32 / 255.0).powf(rough) * 255.0 + 0.5) as u8);
                rgb.pixels_mut().for_each(|p| (p[1], p[2]) = (table[usize::from(p[1])], (f32::from(p[2]) * metal + 0.5) as u8));
            }
            _ => {}
        }
        let mean: [f32; 3] = std::array::from_fn(|k| rgb.pixels().map(|p| f32::from(p[k])).sum::<f32>() / (255.0 * (side * side) as f32));
        let mut jpeg = Vec::new();
        JpegEncoder::new_with_quality(&mut jpeg, quality.min(look.quality)).encode_image(&rgb).map_err(|e| Error::new(format!("{what}: {e}")))?;
        let to = file(name, map);
        fs::write(&to, &jpeg).map_err(|e| Error::new(format!("{}: {e}", to.display())))?;
        sizes.push(format!("{map} {side} px {} kB mean {:.2} {:.2} {:.2}", jpeg.len() / 1024, mean[0], mean[1], mean[2]));
    }
    let text = format!("made with localpipe\nnote: {note}\nsettings: {}\n", settings.join(" "));
    fs::write(dir.join(format!("{name}.txt")), text).map_err(|e| Error::new(e.to_string()))?;
    println!("{}: {}", dir.join(name).display(), sizes.join(", "));
    Ok(())
}

/// Where the boards or courses of a picture meet: its dark lines from left to right, as shares of its height from
/// the top.
pub fn gaps(name: &str) -> &'static [f32] {
    static KNOWN: Mutex<BTreeMap<String, &'static [f32]>> = Mutex::new(BTreeMap::new());
    let mut known = KNOWN.lock().expect("no panics while locked");
    if let Some(g) = known.get(name) {
        return g;
    }
    let found = image::open(file(name, "diff")).map(|i| dark_lines(&i.into_luma8())).unwrap_or_default();
    let found: &'static [f32] = Box::leak(found.into_boxed_slice());
    known.insert(name.into(), found);
    found
}

fn dark_lines(picture: &image::GrayImage) -> Vec<f32> {
    const N: i32 = 512;
    let small = image::imageops::resize(picture, 8, N as u32, FilterType::Triangle);
    let rows: Vec<f32> = small.rows().map(|r| r.map(|p| f32::from(p[0])).sum::<f32>() / 8.0).collect();
    let at = |i: i32| rows[i.rem_euclid(N) as usize];
    // Darker than what lies a little above and below, and the darkest row of its line
    let dark = |i: i32| {
        let around = (5..11).map(|d| at(i - d) + at(i + d)).sum::<f32>() / 12.0;
        at(i) < 0.82 * around && (1..=9).all(|d| at(i - d) >= at(i) && at(i + d) > at(i))
    };
    (0..N).filter(|&i| dark(i)).map(|i| (i as f32 + 0.5) / N as f32).collect()
}
