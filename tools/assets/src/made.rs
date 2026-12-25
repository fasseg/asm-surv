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

/// What `ingest` may change about the colours, which often come out of the generator darker than its picture.
/// Written after the note: `gain=1.7,1.6,1.5 gamma=0.9 mono quality=85`.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Look {
    /// Red, green and blue are multiplied by this in linear light; what gets near white is held back.
    pub gain: [f32; 3],
    /// Linear light is raised to this power before.
    pub gamma: f32,
    /// Grey first, so that the gain alone gives the colour.
    pub mono: bool,
    /// At most this JPEG quality, for a smaller file.
    pub quality: u8,
}

impl Default for Look {
    fn default() -> Self {
        Self { gain: [1.0; 3], gamma: 1.0, mono: false, quality: 100 }
    }
}

impl Look {
    pub fn read(settings: &[&str]) -> Result<Self> {
        let mut look = Self::default();
        for s in settings {
            let bad = || Error::new(format!("bad setting '{s}': gain=R,G,B gamma=G mono quality=1..100"));
            let number = |v: &str| v.parse::<f32>().ok().filter(|v| (0.01..=100.0).contains(v)).ok_or_else(bad);
            match s.split_once('=') {
                None if *s == "mono" => look.mono = true,
                Some(("gain", v)) => {
                    let v = v.split(',').map(number).collect::<Result<Vec<_>>>()?;
                    look.gain = v.try_into().map_err(|_| bad())?;
                }
                Some(("gamma", v)) => look.gamma = number(v)?,
                Some(("quality", v)) => look.quality = v.parse().ok().filter(|q| (1..=100).contains(q)).ok_or_else(bad)?,
                _ => return Err(bad()),
            }
        }
        Ok(look)
    }

    /// Leaves the picture as it is, to the bit, where no colour setting was given.
    pub(crate) fn paint(&self, rgb: &mut image::RgbImage) {
        if (Self { quality: 100, ..*self }) == Self::default() {
            return;
        }
        let light: [f32; 256] = std::array::from_fn(|v| {
            let v = v as f32 / 255.0;
            if v <= 0.04045 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
        });
        for p in rgb.pixels_mut() {
            let mut c = p.0.map(|v| light[usize::from(v)]);
            if self.mono {
                c = [0.3 * c[0] + 0.6 * c[1] + 0.1 * c[2]; 3];
            }
            p.0 = std::array::from_fn(|k| {
                let mut v = c[k].powf(self.gamma) * self.gain[k];
                if v > 0.6 {
                    v = 0.6 + 0.4 * (1.0 - (-(v - 0.6) / 0.4).exp());
                }
                let v = if v <= 0.0031308 { v * 12.92 } else { 1.055 * v.powf(1.0 / 2.4) - 0.055 };
                (v * 255.0 + 0.5) as u8
            });
        }
    }
}

/// The surfaces of a file with their places, without coarser levels of detail: those are made here, from the finest.
fn finest(doc: &gltf::Document) -> Vec<(Mat4, gltf::Primitive<'_>)> {
    let mut out = Vec::new();
    let mut stack: Vec<_> = doc.scenes().flat_map(|s| s.nodes()).map(|n| (n, Mat4::IDENTITY)).collect();
    while let Some((node, parent)) = stack.pop() {
        let world = parent * Mat4::from_cols_array_2d(&node.transform().matrix());
        stack.extend(node.children().map(|c| (c, world)));
        let coarse = |name: &str| name.rsplit_once("_LOD").is_some_and(|(_, n)| n != "0");
        if !node.name().is_some_and(coarse) {
            out.extend(node.mesh().into_iter().flat_map(|m| m.primitives()).map(|p| (world, p)));
        }
    }
    out
}

/// Turns a model as localpipe saves it into the small file kept here: one mesh in its real place and size, colour
/// and relief `side` pixels wide, occlusion with roughness and metal half of that, all as JPEG. `settings` are those
/// of `Look`; the file keeps them next to the note.
pub fn ingest(from: &Path, group: &str, id: &str, side: u32, note: &str, settings: &[&str]) -> Result<()> {
    let look = Look::read(settings)?;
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
    for (world, p) in finest(&doc) {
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
        if map == "diff" {
            look.paint(&mut rgb);
        }
        let mut jpeg = Vec::new();
        JpegEncoder::new_with_quality(&mut jpeg, quality.min(look.quality)).encode_image(&rgb).map_err(|e| Error::new(format!("{what}: {e}")))?;
        images.push(json!({ "bufferView": view(&mut data, &jpeg, None), "mimeType": "image/jpeg", "name": map }));
    }
    data.resize(data.len().next_multiple_of(4), 0);

    let (lo, hi) = pos.iter().fold(([f32::MAX; 3], [f32::MIN; 3]), |(lo, hi), p| (std::array::from_fn(|k| lo[k].min(p[k])), std::array::from_fn(|k| hi[k].max(p[k]))));
    let count = pos.len();
    let mut extras = json!({ "made_with": "localpipe", "note": note });
    if !settings.is_empty() {
        extras["settings"] = json!(settings.join(" "));
    }
    let mut text = json!({
        "asset": { "version": "2.0", "generator": "asm-surv assets ingest", "extras": extras },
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
    ingest(from, group, id, side, note, &[])?;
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

/// An animal with skeleton and movements as localpipe exports it: the mesh as `ingest` keeps it, in the group
/// `animals`, with its weights, its joints and every movement at 30 frames a second. `beast.rs` makes one of our
/// skeletons of them.
pub fn ingest_animal(from: &Path, id: &str, side: u32, note: &str, settings: &[&str]) -> Result<()> {
    let what = from.display().to_string();
    let fail = |e: &dyn std::fmt::Display| Error::new(format!("{what}: {e}"));
    let (doc, bin) = parse(&fs::read(from).map_err(|e| fail(&e))?, &what)?;
    let rig = crate::retarget::Source::load(from)?;
    if doc.skins().count() != 1 || rig.clips.is_empty() {
        return Err(fail(&"an animal has one skeleton and movements"));
    }
    // The joints and what they hang on, in the rig's order: parents first
    let mut kept: Vec<usize> = Vec::new();
    for i in (0..rig.nodes.len()).filter(|&i| rig.nodes[i].joint) {
        let mut at = Some(i);
        while let Some(k) = at.filter(|k| !kept.contains(k)) {
            kept.push(k);
            at = rig.nodes[k].parent;
        }
    }
    kept.sort_unstable();
    let joints: Vec<usize> = kept.iter().copied().filter(|&i| rig.nodes[i].joint).collect();
    if joints.len() > 128 {
        return Err(fail(&"more than 128 joints"));
    }
    let skin = doc.skins().next().ok_or_else(|| fail(&"no skin"))?;
    let slot: Vec<usize> = skin
        .joints()
        .map(|j| joints.iter().position(|&i| Some(rig.nodes[i].name.as_str()) == j.name()).ok_or_else(|| fail(&"a joint without a name")))
        .collect::<Result<_>>()?;
    let rest = rig.pose(None, 0.0);
    let inverse: Vec<Mat4> = skin.reader(|_| Some(&bin)).read_inverse_bind_matrices().ok_or_else(|| fail(&"no bind pose"))?.map(|m| Mat4::from_cols_array_2d(&m)).collect();
    if inverse.len() != slot.len() || inverse.iter().zip(&slot).any(|(m, &s)| !(Mat4::from(rest[joints[s]]) * *m).abs_diff_eq(Mat4::IDENTITY, 2e-3)) {
        return Err(fail(&"the mesh was not made in the skeleton's rest pose"));
    }

    // Weights in the order in which `ingest` writes the vertices
    let (mut bones, mut weights) = (Vec::<u8>::new(), Vec::<u8>::new());
    for (_, p) in finest(&doc) {
        let reader = p.reader(|b| (b.index() == 0).then_some(&bin[..]));
        let (Some(j), Some(w)) = (reader.read_joints(0), reader.read_weights(0)) else { return Err(fail(&"no weights")) };
        for (j, w) in j.into_u16().zip(w.into_f32()) {
            let list: Vec<(usize, f32)> = j.iter().zip(w).map(|(&j, w)| Ok((*slot.get(usize::from(j)).ok_or_else(|| fail(&"a weight without a joint"))?, w))).collect::<Result<_>>()?;
            let s = crate::rig::skin_from(&list);
            bones.extend(s.bones);
            weights.extend(s.weights);
        }
    }

    ingest(from, "animals", id, side, note, settings)?;
    let to = download("made").join("animals").join(format!("{id}.glb"));
    let bytes = fs::read(&to).map_err(|e| fail(&e))?;
    let length = u32::from_le_bytes(bytes[12..16].try_into().expect("four bytes")) as usize;
    let mut text: serde_json::Value = serde_json::from_slice(&bytes[20..20 + length]).map_err(|e| fail(&e))?;
    let mut data = bytes[28 + length..].to_vec();
    if text["accessors"][0]["count"] != json!(bones.len() / 4) {
        return Err(fail(&"weights do not fit the mesh"));
    }
    let push = |text: &mut serde_json::Value, list: &str, v: serde_json::Value| {
        let list = text[list].as_array_mut().expect("ingest wrote it, or set below");
        list.push(v);
        list.len() - 1
    };
    let mut store = |text: &mut serde_json::Value, bytes: &[u8], mut accessor: serde_json::Value| {
        data.resize(data.len().next_multiple_of(4), 0);
        let view = push(text, "bufferViews", json!({ "buffer": 0, "byteOffset": data.len(), "byteLength": bytes.len() }));
        data.extend(bytes);
        accessor["bufferView"] = json!(view);
        push(text, "accessors", accessor)
    };
    let floats = |v: &[f32]| v.iter().flat_map(|f| f.to_le_bytes()).collect::<Vec<u8>>();
    let count = bones.len() / 4;
    let a_bones = store(&mut text, &bones, json!({ "componentType": 5121, "count": count, "type": "VEC4" }));
    let a_weights = store(&mut text, &weights, json!({ "componentType": 5121, "normalized": true, "count": count, "type": "VEC4" }));
    let binds: Vec<f32> = joints.iter().flat_map(|&i| Mat4::from(rest[i].inverse()).to_cols_array()).collect();
    let a_binds = store(&mut text, &floats(&binds), json!({ "componentType": 5126, "count": joints.len(), "type": "MAT4" }));

    // Node 0 is the mesh
    let node = |i: usize| kept.iter().position(|&k| k == i).map(|at| at + 1);
    for &i in &kept {
        let n = &rig.nodes[i];
        let children: Vec<usize> = kept.iter().filter(|&&c| rig.nodes[c].parent == Some(i)).filter_map(|&c| node(c)).collect();
        let mut v = json!({ "name": n.name, "translation": n.rest.pos.to_array(), "rotation": n.rest.rot.to_array(), "scale": n.rest.scale.to_array() });
        if !children.is_empty() {
            v["children"] = json!(children);
        }
        let at = push(&mut text, "nodes", v);
        if n.parent.is_none() {
            text["scenes"][0]["nodes"].as_array_mut().ok_or_else(|| fail(&"no scene"))?.push(json!(at));
        }
    }
    text["skins"] = json!([{ "joints": joints.iter().filter_map(|&i| node(i)).collect::<Vec<_>>(), "inverseBindMatrices": a_binds }]);
    text["nodes"][0]["skin"] = json!(0);
    text["meshes"][0]["primitives"][0]["attributes"]["JOINTS_0"] = json!(a_bones);
    text["meshes"][0]["primitives"][0]["attributes"]["WEIGHTS_0"] = json!(a_weights);

    text["animations"] = json!([]);
    for clip in &rig.clips {
        let frames = ((clip.end - clip.start) * crate::rig::FPS).round() as usize + 1;
        let times: Vec<f32> = (0..frames).map(|f| f as f32 / crate::rig::FPS).collect();
        let keys: Vec<Vec<crate::retarget::Trs>> = times.iter().map(|t| rig.locals(Some(clip), clip.start + t)).collect();
        let a_times = store(&mut text, &floats(&times), json!({ "componentType": 5126, "count": frames, "type": "SCALAR", "min": [0.0], "max": [times[frames - 1]] }));
        let (mut samplers, mut channels) = (Vec::new(), Vec::new());
        let mut track = |i: usize, path: &str, output: usize| {
            channels.push(json!({ "sampler": samplers.len(), "target": { "node": node(i), "path": path } }));
            samplers.push(json!({ "input": a_times, "output": output, "interpolation": "LINEAR" }));
        };
        for &i in &kept {
            let rest = rig.nodes[i].rest;
            if keys.iter().any(|k| k[i].rot.angle_between(rest.rot) > 1e-4) {
                let v: Vec<f32> = keys.iter().flat_map(|k| k[i].rot.to_array()).collect();
                track(i, "rotation", store(&mut text, &floats(&v), json!({ "componentType": 5126, "count": frames, "type": "VEC4" })));
            }
            for (path, all, still) in [
                ("translation", keys.iter().map(|k| k[i].pos).collect::<Vec<_>>(), rest.pos),
                ("scale", keys.iter().map(|k| k[i].scale).collect(), rest.scale),
            ] {
                if all.iter().any(|v| v.distance(still) > 1e-5) {
                    let v: Vec<f32> = all.iter().flat_map(|v| v.to_array()).collect();
                    track(i, path, store(&mut text, &floats(&v), json!({ "componentType": 5126, "count": frames, "type": "VEC3" })));
                }
            }
        }
        push(&mut text, "animations", json!({ "name": clip.name, "samplers": samplers, "channels": channels }));
    }
    data.resize(data.len().next_multiple_of(4), 0);
    text["buffers"][0]["byteLength"] = json!(data.len());

    let mut text = text.to_string().into_bytes();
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
    fs::write(&to, &glb).map_err(|e| fail(&e))?;
    let names: Vec<&str> = rig.clips.iter().map(|c| c.name.as_str()).collect();
    println!("{}: {} joints, {} kB with {}", to.display(), joints.len(), glb.len() / 1024, names.join(", "));
    Ok(())
}

/// An animal of `ingest_animal`: skeleton with movements, and the mesh, whose weights count the nodes of that skeleton.
pub fn animal(id: &str) -> Result<(crate::retarget::Source, crate::mb::MeshData)> {
    let (doc, bin) = open(id)?;
    let rig = crate::retarget::Source::load(&files()[id])?;
    let bad = || Error::new(format!("{id}: not as ingest-animal writes it"));
    let slots: Vec<u8> = doc.skins().next().ok_or_else(bad)?.joints().map(|j| rig.find(j.name()?).map(|i| i as u8)).collect::<Option<_>>().ok_or_else(bad)?;
    let p = doc.meshes().next().and_then(|m| m.primitives().next()).ok_or_else(bad)?;
    let reader = p.reader(|b| (b.index() == 0).then_some(&bin[..]));
    let (Some(pos), Some(nrm), Some(uv), Some(idx), Some(j), Some(w)) = (reader.read_positions(), reader.read_normals(), reader.read_tex_coords(0), reader.read_indices(), reader.read_joints(0), reader.read_weights(0)) else {
        return Err(bad());
    };
    let gltf::mesh::util::ReadWeights::U8(w) = w else { return Err(bad()) };
    let skin = j.into_u16().zip(w).map(|(j, weights)| {
        let mut bones = [0; 4];
        for (b, j) in bones.iter_mut().zip(j) {
            *b = *slots.get(usize::from(j)).ok_or_else(bad)?;
        }
        Ok(cooker::scene::Skin { bones, weights })
    });
    let mesh = crate::mb::MeshData {
        skin: skin.collect::<Result<_>>()?,
        pos: pos.map(Vec3::from).collect(),
        nrm: nrm.map(Vec3::from).collect(),
        uv: uv.into_f32().map(glam::Vec2::from).collect(),
        paint: Vec::new(),
        idx: idx.into_u32().collect(),
    };
    let n = mesh.pos.len();
    if mesh.nrm.len() != n || mesh.uv.len() != n || mesh.skin.len() != n || mesh.idx.iter().any(|&i| i as usize >= n) {
        return Err(bad());
    }
    Ok((rig, mesh))
}

/// The joints of a body, by the names its own skeleton had.
pub fn joints(id: &str) -> Result<Vec<(String, Vec3)>> {
    let (doc, _) = open(id)?;
    let joints = doc.nodes().filter_map(|n| Some((n.name()?.strip_prefix("joint:")?.to_string(), Vec3::from(n.transform().decomposed().0))));
    Ok(joints.collect())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn settings_of_ingest() {
        assert_eq!(Look::read(&[]).unwrap(), Look::default());
        let all = Look { gain: [1.7, 1.6, 1.5], gamma: 0.9, mono: true, quality: 85 };
        assert_eq!(Look::read(&["gain=1.7,1.6,1.5", "gamma=0.9", "mono", "quality=85"]).unwrap(), all);
        for bad in ["gain=1,2", "gain=1,2,x", "gain=0,1,1", "gamma=", "gamma=nan", "quality=0", "quality=101", "small", "mono=1"] {
            assert!(Look::read(&[bad]).is_err(), "{bad}");
        }
    }

    #[test]
    fn colours_are_lifted() {
        let paint = |settings: &[&str], c: [u8; 3]| {
            let mut rgb = image::RgbImage::from_pixel(1, 1, image::Rgb(c));
            Look::read(settings).unwrap().paint(&mut rgb);
            rgb.get_pixel(0, 0).0
        };
        assert_eq!(paint(&["quality=80"], [3, 90, 251]), [3, 90, 251]);
        // 90 is 0.1022 in linear light, twice that is 124.85
        assert_eq!(paint(&["gain=2,1,1"], [90, 90, 90]), [125, 90, 90]);
        let [r, g, b] = paint(&["mono"], [120, 40, 10]);
        assert!(r == g && g == b && (40..120).contains(&r));
        let bright = paint(&["gain=4,4,4"], [150, 200, 255]);
        assert!(bright[0] < bright[1] && bright[1] <= bright[2], "{bright:?}");
    }
}
