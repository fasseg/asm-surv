//! Photoscanned CC0 models from Poly Haven, simplified and with their textures in shared atlases.
//! Models made with localpipe (`made`) are used the same way, by their id.

use std::collections::HashMap;
use std::path::Path;
use std::sync::OnceLock;

use cooker::scene::Image;
use glam::{Affine3A, Mat4, Vec2, Vec3, vec2};
use rayon::prelude::*;

use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};
use crate::tex::{download, read_image};
use crate::{Error, Result};

/// Every scan models may use. The order decides the atlas layout.
const SCANS: &[&str] = &[
    "ammo_box",
    "russian_food_cans_01", "long_life_food", "medical_tape",
    "binder_notebook", "rock_07", "rock_09",
    "namaqualand_boulder_05", "rock_moss_set_01", "stone_01", "tree_stump_01",
    "dead_tree_trunk_02", "dry_branches_medium_01", "stone_fire_pit", "Barrel_01",
    "Barrel_02", "painted_wooden_chair_01", "bench_vice_01", "can_rusted",
    "cardboard_box_01", "circuit_board", "chemistry_set",
    "industrial_microscope", "concrete_road_barrier", "ocean_buoy", "metal_jerrycan_green",
    "metal_office_desk", "metal_toolbox", "old_bed_frame", "old_tyre",
    "portable_generator", "propane_tank", "rusted_wheel_rim_01", "worn_metal_rack",
    "trashbag", "utility_box_01", "vintage_radio_transceiver", "wooden_crate_01",
    "wooden_bucket_01", "wooden_military_crate", "exterior_aircon_unit",
    "rock_moss_set_02", "namaqualand_cliff_01", "namaqualand_cliff_02", "rock_face_01",
    "namaqualand_boulder_03", "rock_face_02", "tree_stump_02",
    "root_cluster_01", "quiver_tree_02",
    "covered_car", "modular_fire_escape",
    "modular_metal_gutter", "modular_industrial_pipes_01", "rollershutter_door",
    "overhead_crane",
    "power_box_01", "korean_public_payphone_01", "Sofa_01",
    "painted_wooden_cabinet", "electric_stove", "vintage_day_bed", "wheelchair_01",
    "wooden_bookshelf_worn", "tool_cart", "metal_tool_chest", "drill_press_01", "old_military_compressor",
    "barrel_stove", "portable_welding_cart", "industrial_storage_cart", "old_military_crate", "metal_trash_can",
    "Television_01", "WoodenTable_01", "small_lpg_tank", "utility_box_02",
    "fire_hydrant", "cement_bag", "industrial_wall_lamp",
    "plastic_monobloc_chair_01", "metal_stool_01", "hand_truck",
    "medical_box", "vintage_microwave", "classic_laptop", "retro_multimeter",
    "Lantern_01",
    "sweet_potato", "food_pomegranate_01", "small_oil_can_01", "oil_tin",
    "plastic_jerrycan", "cleaner_tin_01",
];

/// Things held close to the eye: textures of their own.
const HEROES: &[&str] = &[
    "service_pistol", "bolt_action_rifle_7_62", "wooden_axe_03", "machete", "picke_dirty_01", "rusted_spade_01", "cross_pein_hammer",
    "adjustable_wrench", "Drill_01", "baseball_bat", "wooden_handle_saber", "fish_knife", "small_plastic_torch",
];

/// Scans with alpha-masked leaves.
const FOLIAGE: &[&str] = &[
    "fern_02", "shrub_02", "nettle_plant", "wild_rooibos_bush",
];

/// Too brown and glossy for this world as they come
const ROCKS: &[&str] = &[
    "rock_07", "rock_09", "boulder_01", "namaqualand_boulder_02", "namaqualand_boulder_05", "rock_moss_set_01", "stone_01",
];

struct Scan {
    nodes: Vec<(String, Vec<(MatId, MeshData)>)>,
}

struct Cell {
    dir: String,
    diff: String,
    normal: String,
    arm: String,
    alpha: bool,
}

struct Library {
    scans: HashMap<&'static str, Scan>,
    /// Four cells each.
    atlases: Vec<Vec<Cell>>,
}

static LIBRARY: OnceLock<Library> = OnceLock::new();

/// Must succeed before any model is built.
pub fn init() -> Result<()> {
    if LIBRARY.get().is_none() {
        let _ = LIBRARY.set(load_all()?);
    }
    Ok(())
}

fn library() -> &'static Library {
    LIBRARY.get().expect("scan::init ran")
}

struct Raw {
    id: &'static str,
    doc: gltf::Document,
    bin: Vec<u8>,
}

fn load_all() -> Result<Library> {
    let ids: Vec<&'static str> = SCANS.iter().chain(FOLIAGE).chain(HEROES).copied().collect();
    let raws: Vec<Raw> = ids
        .par_iter()
        .map(|&id| {
            let base = download(&format!("polyhaven/{id}/{id}"));
            let read = |ext: &str| {
                let path = base.with_extension(ext);
                std::fs::read(&path).map_err(|e| {
                    Error::new(format!("{}: {e}, run assets/fetch.sh", path.display()))
                })
            };
            let doc = gltf::Gltf::from_slice(&read("gltf")?)
                .map_err(|e| Error::new(format!("{id}: {e}")))?
                .document;
            Ok(Raw { id, doc, bin: read("bin")? })
        })
        .collect::<Result<_>>()?;

    let mut atlases: Vec<Vec<Cell>> = Vec::new();
    let mut open = [None::<usize>; 2];
    let mut scans = HashMap::new();
    for raw in &raws {
        let foliage = FOLIAGE.contains(&raw.id);
        let mut mats = Vec::new();
        for m in raw.doc.materials() {
            let blend = m.alpha_mode() != gltf::material::AlphaMode::Opaque;
            let name = m.name().unwrap_or("?").to_string();
            // Clear glass has no texture worth keeping.
            if blend && !foliage {
                mats.push((Mat::by_name("glass"), None));
                continue;
            }
            let pbr = m.pbr_metallic_roughness();
            // Dead screens and lamp glass without a texture
            if pbr.base_color_texture().is_none() {
                mats.push((Mat::by_name("plastic_black"), None));
                continue;
            }
            let uri = |t: Option<gltf::Texture<'_>>| -> Result<String> {
                match t.map(|t| t.source().source()) {
                    Some(gltf::image::Source::Uri { uri, .. }) if !uri.contains("..") => Ok(uri.into()),
                    _ => Err(Error::new(format!("{} {name}: no texture file", raw.id))),
                }
            };
            let cell = Cell {
                dir: format!("polyhaven/{}", raw.id),
                diff: uri(pbr.base_color_texture().map(|t| t.texture()))?,
                normal: uri(m.normal_texture().map(|t| t.texture()))?,
                arm: uri(pbr.metallic_roughness_texture().map(|t| t.texture()))?,
                alpha: foliage,
            };
            if HEROES.contains(&raw.id) {
                // Long things reach right up to the eye.
                let long = ["bolt_action_rifle_7_62", "wooden_axe_03", "picke_dirty_01"].contains(&raw.id);
                let size = if long && !cell.diff.contains("accesories") { "_4k." } else { "_2k." };
                let key = |f: &str, size: &str, ops: &str| Some(format!("file:{}/{}{ops}", cell.dir, f.replace("_1k.", size)));
                // Shop colours that have seen better days
                let faded = match raw.id {
                    "Drill_01" => "#d62",
                    "small_plastic_torch" => "#d55",
                    _ => "",
                };
                let id = Mat::register(Mat {
                    name: format!("hero_{}_{}", raw.id, mats.len()),
                    base: key(&cell.diff, size, faded),
                    mr: key(&cell.arm, "_2k.", ""),
                    normal: key(&cell.normal, "_2k.", ""),
                    ..Mat::default()
                });
                mats.push((id, None));
                continue;
            }
            let slot = &mut open[usize::from(foliage)];
            let atlas = match *slot {
                Some(a) if atlases[a].len() < 4 => a,
                _ => {
                    atlases.push(Vec::new());
                    *slot = Some(atlases.len() - 1);
                    atlases.len() - 1
                }
            };
            let index = atlases[atlas].len();
            atlases[atlas].push(cell);
            let id = Mat::register(Mat {
                name: format!("scan_atlas_{atlas:02}"),
                base: Some(format!("scan:{atlas}:diff")),
                mr: Some(format!("scan:{atlas}:arm")),
                normal: Some(format!("scan:{atlas}:nor")),
                cutoff: if foliage { 0.4 } else { 0.0 },
                double: foliage,
                paint: (!foliage).then_some(cooker::scene::Paint { edge: [0.3; 3], edge_is_metal: false, dirt: [0.06, 0.045, 0.03] }),
                ..Mat::default()
            });
            mats.push((id, Some(index)));
        }
        scans.insert(raw.id, read_scan(raw, &mats)?);
    }
    // What localpipe made: textures of their own, no cell
    for file in crate::made::load_all()? {
        assert!(!scans.contains_key(file.id), "the made model {} is called like a scan", file.id);
        let key = |map: &str| Some(format!("made:{}:{map}", file.id));
        let mat = Mat::register(Mat { name: format!("made_{}", file.id), base: key("diff"), mr: key("arm"), normal: key("nor"), ..Mat::default() });
        let raw = Raw { id: file.id, doc: file.doc, bin: file.bin };
        scans.insert(raw.id, read_scan(&raw, &[(mat, None)])?);
    }
    Ok(Library { scans, atlases })
}

fn read_scan(raw: &Raw, mats: &[(MatId, Option<usize>)]) -> Result<Scan> {
    let mut nodes = Vec::new();
    let mut stack: Vec<_> = raw
        .doc
        .scenes()
        .flat_map(|s| s.nodes())
        .map(|n| (n, Mat4::IDENTITY))
        .collect();
    while let Some((node, parent)) = stack.pop() {
        let world = parent * Mat4::from_cols_array_2d(&node.transform().matrix());
        stack.extend(node.children().map(|c| (c, world)));
        let Some(mesh) = node.mesh() else { continue };
        let mut parts = Vec::new();
        for p in mesh.primitives() {
            let reader = p.reader(|b| (b.index() == 0).then_some(&raw.bin[..]));
            let bad = || Error::new(format!("{}: incomplete mesh", raw.id));
            let pos: Vec<Vec3> = reader.read_positions().ok_or_else(bad)?.map(Vec3::from).collect();
            let nrm: Vec<Vec3> = reader.read_normals().ok_or_else(bad)?.map(Vec3::from).collect();
            let uv: Vec<Vec2> =
                reader.read_tex_coords(0).ok_or_else(bad)?.into_f32().map(Vec2::from).collect();
            let idx: Vec<u32> = reader.read_indices().ok_or_else(bad)?.into_u32().collect();
            if idx.iter().any(|&i| i as usize >= pos.len()) || uv.len() != pos.len() || nrm.len() != pos.len() {
                return Err(bad());
            }
            let (mat, cell) = mats[p.material().index().unwrap_or(0)];
            let mut m = into_cell(&MeshData { pos, nrm, uv, skin: Vec::new(), paint: Vec::new(), idx }, cell);
            m.transform(&Affine3A::from_mat4(world));
            parts.push((mat, m));
        }
        nodes.push((node.name().unwrap_or("").to_string(), parts));
    }
    nodes.sort_by(|a, b| a.0.cmp(&b.0));
    Ok(Scan { nodes })
}

/// Moves uvs into the material's quarter of its atlas. Texture repeats are undone per triangle.
fn into_cell(m: &MeshData, cell: Option<usize>) -> MeshData {
    let mut out = MeshData::default();
    let mut seen: HashMap<(u32, i32, i32), u32> = HashMap::new();
    for t in m.idx.as_chunks::<3>().0 {
        let centre = t.iter().map(|&i| m.uv[i as usize]).sum::<Vec2>() / 3.0;
        let shift = centre.floor();
        for &i in t {
            let key = (i, shift.x as i32, shift.y as i32);
            let at = *seen.entry(key).or_insert_with(|| {
                let v = i as usize;
                let uv = m.uv[v] - shift;
                let uv = match cell {
                    Some(c) => {
                        // Half a texel of a small mip as margin against bleeding.
                        let uv = uv.clamp(Vec2::splat(0.002), Vec2::splat(0.998));
                        (uv + vec2((c % 2) as f32, (c / 2) as f32)) * 0.5
                    }
                    None => uv,
                };
                out.push(m.pos[v], m.nrm[v], uv)
            });
            out.idx.push(at);
        }
    }
    out
}

/// `<atlas>:<diff|nor|arm>`
pub fn atlas_image(key: &str) -> Result<Image> {
    let bad = || Error::new(format!("bad atlas '{key}'"));
    let (index, map) = key.split_once(':').ok_or_else(bad)?;
    let cells = library().atlases.get(index.parse::<usize>().map_err(|_| bad())?).ok_or_else(bad)?;
    // Colour and relief from the 2k files where they are there, the rest needs no more than 1k
    let find = |cell: &Cell, name: &str| {
        let dir = download(&cell.dir);
        Some(dir.join(name.replace("_1k.", "_2k."))).filter(|p| map != "arm" && p.exists()).unwrap_or_else(|| dir.join(name))
    };
    let fine = |c: &Cell| map != "arm" && find(c, if map == "nor" { &c.normal } else { &c.diff }).to_string_lossy().contains("_2k.");
    let side = if cells.iter().any(fine) { 2048usize } else { 1024 };
    let fill = match map {
        "nor" => [128, 128, 255, 255],
        _ => [128, 128, 128, 255],
    };
    let mut pixels = fill.repeat(side * side * 4);
    for (i, cell) in cells.iter().enumerate() {
        let file = match map {
            "diff" => &cell.diff,
            "nor" => &cell.normal,
            _ => &cell.arm,
        };
        let dir = download(&cell.dir);
        let path = find(cell, file);
        let mut image = fit(read_image(&path)?, side, &path)?;
        if cell.alpha && map == "diff" {
            let path = dir.join("alpha.png");
            let alpha = fit(read_image(&path)?, side, &path)?;
            for (p, a) in image.pixels.as_chunks_mut::<4>().0.iter_mut().zip(alpha.pixels.as_chunks::<4>().0) {
                p[3] = a[0];
            }
        }
        if ROCKS.iter().any(|r| cell.dir.ends_with(r)) {
            let gain = if cell.dir.ends_with("boulder_05") { 0.74 } else if cell.dir.ends_with("moss_set_01") { 1.75 } else { 1.12 };
            for p in image.pixels.as_chunks_mut::<4>().0 {
                if map == "diff" {
                    let l = p[0] as f32 * 0.3 + p[1] as f32 * 0.55 + p[2] as f32 * 0.15;
                    (0..3).for_each(|k| p[k] = ((p[k] as f32 * 0.35 + l * 0.65) * gain).min(255.0) as u8);
                } else if map == "arm" && cell.dir.ends_with("boulder_05") {
                    // Its map was laid out for other texture coordinates
                    *p = [255, 215, 0, 255];
                } else if map == "arm" {
                    p[1] = 150 + (p[1] as u32 * 105 / 255) as u8;
                }
            }
        }
        // Some come with an empty occlusion channel
        if map == "arm" && image.pixels.iter().step_by(4).map(|&r| u64::from(r)).sum::<u64>() < (side * side * 16) as u64 {
            image.pixels.iter_mut().step_by(4).for_each(|r| *r = 255);
        }
        let (ox, oy) = (i % 2 * side, i / 2 * side);
        for y in 0..side {
            let to = ((oy + y) * side * 2 + ox) * 4;
            pixels[to..to + side * 4].copy_from_slice(&image.pixels[y * side * 4..(y + 1) * side * 4]);
        }
    }
    Ok(Image { width: 2 * side as u32, height: 2 * side as u32, pixels })
}

/// Resize to the square cell, smooth when it grows; almost all sources already match.
fn fit(image: Image, side: usize, path: &Path) -> Result<Image> {
    let (w, h) = (image.width as usize, image.height as usize);
    if w == side && h == side {
        return Ok(image);
    }
    if w == 0 || h == 0 {
        return Err(Error::new(format!("{}: empty image", path.display())));
    }
    if w < side || h < side {
        let at = |x: usize, y: usize, k: usize| f32::from(image.pixels[(y.min(h - 1) * w + x.min(w - 1)) * 4 + k]);
        let mut pixels = Vec::with_capacity(side * side * 4);
        for i in 0..side * side {
            let x = ((i % side) as f32 + 0.5) * w as f32 / side as f32 - 0.5;
            let y = ((i / side) as f32 + 0.5) * h as f32 / side as f32 - 0.5;
            let (x, y) = (x.max(0.0), y.max(0.0));
            let (u, v, x, y) = (x.fract(), y.fract(), x as usize, y as usize);
            pixels.extend((0..4).map(|k| {
                let (top, low) = (at(x, y, k) * (1.0 - u) + at(x + 1, y, k) * u, at(x, y + 1, k) * (1.0 - u) + at(x + 1, y + 1, k) * u);
                (top * (1.0 - v) + low * v + 0.5) as u8
            }));
        }
        return Ok(Image { width: side as u32, height: side as u32, pixels });
    }
    let pixels = (0..side * side)
        .flat_map(|i| {
            let (x, y) = (i % side * w / side, i / side * h / side);
            let at = (y * w + x) * 4;
            [image.pixels[at], image.pixels[at + 1], image.pixels[at + 2], image.pixels[at + 3]]
        })
        .collect();
    Ok(Image { width: side as u32, height: side as u32, pixels })
}

/// Reduces a mesh to about `target` triangles, keeping uv seams.
pub fn simplify(m: &MeshData, target: usize) -> MeshData {
    simplify_by(m, target, &|_| 1.0)
}

/// The same, but where `weight` is higher more triangles stay.
pub fn simplify_by(m: &MeshData, target: usize, weight: &dyn Fn(Vec3) -> f32) -> MeshData {
    if m.idx.len() / 3 <= target {
        return m.clone();
    }
    let positions: Vec<[f32; 3]> = m.pos.iter().map(|p| p.to_array()).collect();
    let attributes: Vec<f32> =
        (0..m.pos.len()).flat_map(|i| [m.nrm[i].x, m.nrm[i].y, m.nrm[i].z, m.uv[i].x, m.uv[i].y].map(|a| a * weight(m.pos[i]))).collect();
    let locks = vec![false; m.pos.len()];
    let idx = meshopt::simplify_with_attributes_and_locks_decoder(
        &m.idx,
        &positions,
        &attributes,
        &[0.4, 0.4, 0.4, 1.0, 1.0],
        5 * size_of::<f32>(),
        &locks,
        target * 3,
        0.5,
        meshopt::SimplifyOptions::Prune,
        None,
    );
    // Many small shells can stop it early, then shape matters more than seams.
    let idx = if idx.len() > target * 6 {
        meshopt::simplify_sloppy_decoder(&m.idx, &positions, target * 3, 1.0, None)
    } else {
        idx
    };
    let mut remap = vec![u32::MAX; m.pos.len()];
    let mut out = MeshData::default();
    for i in idx {
        let v = i as usize;
        if remap[v] == u32::MAX {
            remap[v] = out.push(m.pos[v], m.nrm[v], m.uv[v]);
            if let Some(&skin) = m.skin.get(v) {
                out.skin.push(skin);
            }
        }
        out.idx.push(remap[v]);
    }
    out
}

/// The parts of a scan whose node names contain one of `filter` (all if empty; `!x` excludes,
/// `=x` is the exact name).
pub fn parts(id: &str, filter: &[&str], target: usize) -> Vec<(MatId, MeshData)> {
    let scan = library().scans.get(id).unwrap_or_else(|| panic!("no scan '{id}'"));
    let mut merged: Vec<(MatId, MeshData)> = Vec::new();
    let wanted = |name: &str| {
        let (no, yes): (Vec<&str>, Vec<&str>) = filter.iter().partition(|f| f.starts_with('!'));
        (yes.is_empty() || yes.iter().any(|f| f.strip_prefix('=').map_or(name.contains(f), |f| name == f)))
            && !no.iter().any(|f| name.contains(&f[1..]))
    };
    for (_, parts) in scan.nodes.iter().filter(|(name, _)| wanted(name)) {
        for (mat, mesh) in parts {
            match merged.iter_mut().find(|(m, _)| m == mat) {
                Some((_, all)) => all.append(mesh),
                None => merged.push((*mat, mesh.clone())),
            }
        }
    }
    assert!(!merged.is_empty(), "scan {id} has no node matching {filter:?}");
    let total: usize = merged.iter().map(|(_, m)| m.idx.len() / 3).sum();
    for (_, m) in &mut merged {
        let share = (m.idx.len() / 3 * target).div_ceil(total);
        *m = simplify(m, share);
    }
    merged
}

fn bounds(parts: &[(MatId, MeshData)], m: &Affine3A) -> (Vec3, Vec3) {
    parts.iter().flat_map(|(_, p)| &p.pos).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| {
        let p = m.transform_point3(*p);
        (lo.min(p), hi.max(p))
    })
}

impl B {
    /// Adds a scan at its real size.
    pub fn scan(&mut self, id: &str, filter: &[&str], triangles: usize, m: Affine3A) -> &mut Self {
        let parts = parts(id, filter, triangles);
        self.at(m, |b| {
            for (mat, mesh) in parts {
                b.mat_id(mat);
                b.add_raw(mesh);
            }
        })
    }

    /// Adds a scan turned by `rot` and stretched to fill the box centre `c`, half size `h`.
    pub fn scan_fit(&mut self, id: &str, filter: &[&str], triangles: usize, rot: Affine3A, c: Vec3, h: Vec3) -> &mut Self {
        let parts = parts(id, filter, triangles);
        let (lo, hi) = bounds(&parts, &rot);
        let scale = h * 2.0 / (hi - lo).max(Vec3::splat(1e-4));
        let m = Affine3A::from_translation(c)
            * Affine3A::from_scale(scale)
            * Affine3A::from_translation(-(lo + hi) * 0.5)
            * rot;
        self.at(m, |b| {
            for (mat, mesh) in parts {
                b.mat_id(mat);
                b.add_raw(mesh);
            }
        })
    }

    /// Like `scan_fit`, but keeps the proportions and stands on the bottom of the box.
    pub fn scan_in(&mut self, id: &str, filter: &[&str], triangles: usize, rot: Affine3A, c: Vec3, h: Vec3) -> &mut Self {
        let parts = parts(id, filter, triangles);
        let (lo, hi) = bounds(&parts, &rot);
        let s = (h * 2.0 / (hi - lo).max(Vec3::splat(1e-4))).min_element();
        let half = (hi - lo) * 0.5 * s;
        self.scan_fit(id, filter, triangles, rot, Vec3::new(c.x, c.y - h.y + half.y, c.z), half)
    }
}
