//! Models made with localpipe, an image and 3D model generator on a graphics card of one's own: one small GLB
//! each under `assets/download/made/<group>/`. Models use them like scans, by the name of the file. The set is not
//! part of the repository: a model asks `has` and builds its old shape without. See assets/MADE.md.

use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::OnceLock;

use cooker::scene::Image;
use glam::{Mat4, Vec3};
use image::codecs::jpeg::JpegEncoder;
use image::imageops::FilterType;
use serde_json::json;

use crate::noise::hash_bytes;
use crate::tex::download;
use crate::{Error, Result};

/// A GLB as it lies in the repository.
pub struct File {
    pub id: &'static str,
    pub doc: gltf::Document,
    pub bin: Vec<u8>,
}

/// Roughness is raised to this power when a model comes in: 0.42, the usual mean, becomes 0.57 as in the scans.
const ROUGH: f32 = 0.65;

static FILES: OnceLock<HashMap<String, PathBuf>> = OnceLock::new();

/// Where every model lies. The name of a file is its id, whatever its group.
fn files() -> &'static HashMap<String, PathBuf> {
    FILES.get_or_init(|| {
        let mut out = HashMap::new();
        // ASSETS_NO_MADE=1 builds everything as if the set were not there, to compare
        let off = std::env::var_os("ASSETS_NO_MADE").is_some_and(|v| v != "0");
        let groups = fs::read_dir(download("made")).into_iter().flatten().flatten().filter(|_| !off);
        for file in groups.flat_map(|g| fs::read_dir(g.path()).into_iter().flatten().flatten()) {
            let path = file.path();
            if path.extension().is_some_and(|e| e == "glb")
                && let Some(id) = path.file_stem().and_then(|s| s.to_str())
            {
                let before = out.insert(id.to_string(), path.clone());
                assert!(before.is_none(), "two made models are called {id}");
            }
        }
        out
    })
}

/// Whether this model is there. Without it the caller builds what it built before.
pub fn has(id: &str) -> bool {
    files().contains_key(id)
}

fn open(id: &str) -> Result<(gltf::Document, Vec<u8>)> {
    let path = files().get(id).ok_or_else(|| Error::new(format!("no made model '{id}'")))?;
    parse(&fs::read(path).map_err(|e| Error::new(format!("{}: {e}", path.display())))?, id)
}

fn parse(bytes: &[u8], what: &str) -> Result<(gltf::Document, Vec<u8>)> {
    let glb = gltf::Gltf::from_slice(bytes).map_err(|e| Error::new(format!("{what}: {e}")))?;
    let bin = glb.blob.ok_or_else(|| Error::new(format!("{what}: not a GLB with its data inside")))?;
    Ok((glb.document, bin))
}

/// All of them, sorted by id.
pub fn load_all() -> Result<Vec<File>> {
    let mut ids: Vec<&String> = files().keys().collect();
    ids.sort();
    ids.into_iter()
        .map(|id| {
            let (doc, bin) = open(id)?;
            Ok(File { id: Box::leak(id.clone().into_boxed_str()), doc, bin })
        })
        .collect()
}

/// Changes with the file, for the cache of cooked textures.
pub fn stamp(key: &str) -> Result<u64> {
    let id = key.split(':').next().unwrap_or("");
    let path = files().get(id).ok_or_else(|| Error::new(format!("no made model '{id}'")))?;
    let bytes = fs::read(path).map_err(|e| Error::new(format!("{}: {e}", path.display())))?;
    Ok(hash_bytes(&bytes) ^ hash_bytes(key.as_bytes()))
}

fn texture<'a>(doc: &'a gltf::Document, map: &str) -> Option<gltf::Texture<'a>> {
    let m = doc.materials().next()?;
    match map {
        "diff" => m.pbr_metallic_roughness().base_color_texture().map(|t| t.texture()),
        "nor" => m.normal_texture().map(|t| t.texture()),
        _ => m.pbr_metallic_roughness().metallic_roughness_texture().map(|t| t.texture()),
    }
}

fn picture(doc: &gltf::Document, bin: &[u8], map: &str, what: &str) -> Result<image::DynamicImage> {
    let bad = |why: &str| Error::new(format!("{what}: {map} map {why}"));
    let gltf::image::Source::View { view, .. } = texture(doc, map).ok_or_else(|| bad("is missing"))?.source().source() else {
        return Err(bad("is not inside the file"));
    };
    let bytes = bin.get(view.offset()..view.offset() + view.length()).ok_or_else(|| bad("is cut off"))?;
    image::load_from_memory(bytes).map_err(|e| bad(&e.to_string()))
}

/// `<id>:<diff|nor|arm>`
pub fn image(key: &str) -> Result<Image> {
    let (id, map) = key.split_once(':').ok_or_else(|| Error::new(format!("bad made texture '{key}'")))?;
    let (doc, bin) = open(id)?;
    let rgba = picture(&doc, &bin, map, id)?.into_rgba8();
    Ok(Image { width: rgba.width(), height: rgba.height(), pixels: rgba.into_raw() })
}

/// Turns a model as localpipe saves it into the small file kept here: one mesh in its real place and size, colour
/// and relief `side` pixels wide, occlusion with roughness and metal half of that, all as JPEG.
pub fn ingest(from: &Path, group: &str, id: &str, side: u32, note: &str) -> Result<()> {
    let ok = |s: &str| !s.is_empty() && s.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_' || b == b'-');
    if !ok(group) || !ok(id) || !(64..=4096).contains(&side) || !side.is_power_of_two() {
        return Err(Error::new("group and id in lower case letters, digits, _ and -; side a power of two from 64 to 4096"));
    }
    let what = from.display().to_string();
    let (doc, bin) = parse(&fs::read(from).map_err(|e| Error::new(format!("{what}: {e}")))?, &what)?;
    if doc.materials().count() != 1 {
        return Err(Error::new(format!("{what}: {} materials, a made model has one", doc.materials().count())));
    }

    let (mut pos, mut nrm, mut uv, mut idx) = (Vec::<[f32; 3]>::new(), Vec::<[f32; 3]>::new(), Vec::<[f32; 2]>::new(), Vec::<u32>::new());
    let mut stack: Vec<_> = doc.scenes().flat_map(|s| s.nodes()).map(|n| (n, Mat4::IDENTITY)).collect();
    while let Some((node, parent)) = stack.pop() {
        let world = parent * Mat4::from_cols_array_2d(&node.transform().matrix());
        stack.extend(node.children().map(|c| (c, world)));
        // Other levels of detail are made here, from the finest
        let coarse = |name: &str| name.rsplit_once("_LOD").is_some_and(|(_, n)| n != "0");
        if node.name().is_some_and(coarse) {
            continue;
        }
        for p in node.mesh().into_iter().flat_map(|m| m.primitives()) {
            let reader = p.reader(|b| (b.index() == 0).then_some(&bin[..]));
            let bad = || Error::new(format!("{what}: incomplete mesh"));
            let base = pos.len() as u32;
            let turn = world.inverse().transpose();
            pos.extend(reader.read_positions().ok_or_else(bad)?.map(|p| world.transform_point3(Vec3::from(p)).to_array()));
            nrm.extend(reader.read_normals().ok_or_else(bad)?.map(|n| turn.transform_vector3(Vec3::from(n)).normalize_or_zero().to_array()));
            uv.extend(reader.read_tex_coords(0).ok_or_else(bad)?.into_f32());
            idx.extend(reader.read_indices().ok_or_else(bad)?.into_u32().map(|i| base + i));
            if nrm.len() != pos.len() || uv.len() != pos.len() || idx.iter().any(|&i| i as usize >= pos.len()) {
                return Err(bad());
            }
        }
    }
    if idx.is_empty() {
        return Err(Error::new(format!("{what}: no mesh")));
    }

    // The data: vertices, indices, then the three pictures
    let mut data = Vec::new();
    let mut views = Vec::new();
    let mut view = |data: &mut Vec<u8>, bytes: &[u8], target: Option<u32>| {
        data.resize(data.len().next_multiple_of(4), 0);
        let mut v = json!({ "buffer": 0, "byteOffset": data.len(), "byteLength": bytes.len() });
        if let Some(t) = target {
            v["target"] = json!(t);
        }
        data.extend(bytes);
        views.push(v);
        views.len() - 1
    };
    let floats = |v: &[f32]| v.iter().flat_map(|f| f.to_le_bytes()).collect::<Vec<u8>>();
    let v_pos = view(&mut data, &floats(pos.as_flattened()), Some(34962));
    let v_nrm = view(&mut data, &floats(nrm.as_flattened()), Some(34962));
    let v_uv = view(&mut data, &floats(uv.as_flattened()), Some(34962));
    let v_idx = view(&mut data, &idx.iter().flat_map(|i| i.to_le_bytes()).collect::<Vec<u8>>(), Some(34963));
    let mut images = Vec::new();
    for (map, quality) in [("diff", 90), ("nor", 92), ("arm", 88)] {
        let side = if map == "arm" { (side / 2).max(64) } else { side };
        let mut rgb = picture(&doc, &bin, map, &what)?.resize_exact(side, side, FilterType::Lanczos3).into_rgb8();
        if map == "arm" {
            // The generator's surfaces shine like new. Here everything has lain in dust for years.
            let dull: [u8; 256] = std::array::from_fn(|v| ((v as f32 / 255.0).powf(ROUGH) * 255.0 + 0.5) as u8);
            rgb.pixels_mut().for_each(|p| p[1] = dull[usize::from(p[1])]);
        }
        let mut jpeg = Vec::new();
        JpegEncoder::new_with_quality(&mut jpeg, quality).encode_image(&rgb).map_err(|e| Error::new(format!("{what}: {e}")))?;
        images.push(json!({ "bufferView": view(&mut data, &jpeg, None), "mimeType": "image/jpeg", "name": map }));
    }
    data.resize(data.len().next_multiple_of(4), 0);

    let (lo, hi) = pos.iter().fold(([f32::MAX; 3], [f32::MIN; 3]), |(lo, hi), p| (std::array::from_fn(|k| lo[k].min(p[k])), std::array::from_fn(|k| hi[k].max(p[k]))));
    let count = pos.len();
    let mut text = json!({
        "asset": { "version": "2.0", "generator": "asm-surv assets ingest", "extras": { "made_with": "localpipe", "note": note } },
        "scene": 0,
        "scenes": [{ "nodes": [0] }],
        "nodes": [{ "name": id, "mesh": 0 }],
        "meshes": [{ "name": id, "primitives": [{ "attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2 }, "indices": 3, "material": 0 }] }],
        "accessors": [
            { "bufferView": v_pos, "componentType": 5126, "count": count, "type": "VEC3", "min": lo, "max": hi },
            { "bufferView": v_nrm, "componentType": 5126, "count": count, "type": "VEC3" },
            { "bufferView": v_uv, "componentType": 5126, "count": count, "type": "VEC2" },
            { "bufferView": v_idx, "componentType": 5125, "count": idx.len(), "type": "SCALAR" },
        ],
        "materials": [{
            "name": id,
            "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 }, "metallicRoughnessTexture": { "index": 2 } },
            "normalTexture": { "index": 1 },
            "occlusionTexture": { "index": 2 },
        }],
        "textures": [{ "source": 0 }, { "source": 1 }, { "source": 2 }],
        "images": images,
        "bufferViews": views,
        "buffers": [{ "byteLength": data.len() }],
    })
    .to_string()
    .into_bytes();
    text.resize(text.len().next_multiple_of(4), b' ');

    let mut glb = Vec::with_capacity(28 + text.len() + data.len());
    glb.extend(b"glTF");
    glb.extend(2u32.to_le_bytes());
    glb.extend((28 + text.len() as u32 + data.len() as u32).to_le_bytes());
    glb.extend((text.len() as u32).to_le_bytes());
    glb.extend(b"JSON");
    glb.extend(&text);
    glb.extend((data.len() as u32).to_le_bytes());
    glb.extend(b"BIN\0");
    glb.extend(&data);

    let dir = download("made").join(group);
    fs::create_dir_all(&dir).map_err(|e| Error::new(format!("{}: {e}", dir.display())))?;
    let to = dir.join(format!("{id}.glb"));
    fs::write(&to, &glb).map_err(|e| Error::new(format!("{}: {e}", to.display())))?;
    let size = Vec3::from(hi) - Vec3::from(lo);
    println!("{}: {} triangles, {:.3} x {:.3} x {:.3} m, {} px, {} kB", to.display(), idx.len() / 3, size.x, size.y, size.z, side, glb.len() / 1024);
    Ok(())
}

/// A body with a skeleton as localpipe saves it (`add_skeleton`): the mesh as `ingest` keeps it, and the places of
/// its joints as empty nodes `joint:<name>`. `body.rs` binds it to one of our skeletons by them.
pub fn ingest_body(from: &Path, group: &str, id: &str, side: u32, note: &str) -> Result<()> {
    ingest(from, group, id, side, note)?;
    let rig = crate::retarget::Source::load(from)?;
    let world = rig.pose(None, 0.0);
    let joints: Vec<(&str, Vec3)> = rig.nodes.iter().zip(&world).filter(|(n, _)| n.joint).map(|(n, m)| (n.name.as_str(), Vec3::from(m.translation))).collect();
    if joints.is_empty() {
        return Err(Error::new(format!("{}: no skeleton", from.display())));
    }
    let to = download("made").join(group).join(format!("{id}.glb"));
    let fail = |e: &dyn std::fmt::Display| Error::new(format!("{}: {e}", to.display()));
    let bytes = fs::read(&to).map_err(|e| fail(&e))?;
    // Header, then the text and the data, each behind its length and kind
    let length = u32::from_le_bytes(bytes[12..16].try_into().expect("four bytes")) as usize;
    let mut text: serde_json::Value = serde_json::from_slice(&bytes[20..20 + length]).map_err(|e| fail(&e))?;
    let data = &bytes[20 + length..];
    let (Some(nodes), Some(lo), Some(hi)) = (text["nodes"].as_array().map(Vec::len), text["accessors"][0]["min"].as_array().cloned(), text["accessors"][0]["max"].as_array().cloned()) else {
        return Err(fail(&"not as ingest writes it"));
    };
    let inside = |p: Vec3| (0..3).all(|k| p[k] as f64 > lo[k].as_f64().unwrap_or(0.0) - 0.05 && (p[k] as f64) < hi[k].as_f64().unwrap_or(0.0) + 0.05);
    if !joints.iter().all(|j| inside(j.1)) {
        return Err(fail(&"joints lie outside of the mesh"));
    }
    for (i, (name, at)) in joints.iter().enumerate() {
        text["nodes"].as_array_mut().expect("counted").push(json!({ "name": format!("joint:{name}"), "translation": at.to_array() }));
        text["scenes"][0]["nodes"].as_array_mut().ok_or_else(|| fail(&"no scene"))?.push(json!(nodes + i));
    }
    let mut text = text.to_string().into_bytes();
    text.resize(text.len().next_multiple_of(4), b' ');
    let mut glb = Vec::with_capacity(20 + text.len() + data.len());
    glb.extend(b"glTF");
    glb.extend(2u32.to_le_bytes());
    glb.extend((20 + text.len() as u32 + data.len() as u32).to_le_bytes());
    glb.extend((text.len() as u32).to_le_bytes());
    glb.extend(b"JSON");
    glb.extend(&text);
    glb.extend(data);
    fs::write(&to, &glb).map_err(|e| fail(&e))?;
    println!("{}: {} joints", to.display(), joints.len());
    Ok(())
}

/// The joints of a body, by the names its own skeleton had.
pub fn joints(id: &str) -> Result<Vec<(String, Vec3)>> {
    let (doc, _) = open(id)?;
    let joints = doc.nodes().filter_map(|n| Some((n.name()?.strip_prefix("joint:")?.to_string(), Vec3::from(n.transform().decomposed().0))));
    Ok(joints.collect())
}
