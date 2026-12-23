//! Turns models into a cooker scene, cooks it and appends the application blob.

use std::collections::{BTreeMap, HashMap};

use cooker::cook::{Cooked, assemble, cook_geometries};
use cooker::pak;
use cooker::scene::{Geometry, Image, Instance, Material, Mesh, Primitive, Role, Scene};
use glam::{Mat4, Vec3};
use rayon::prelude::*;

use crate::blob::{Blob, NONE};
use crate::mats::{Mat, MatId};
use crate::models::Set;
use crate::{Error, Result, font, icon, tex};

/// Terrain layers in the order the game expects, with their repeat in metres.
const GROUND: [(&str, &str, f32); 10] = [
    ("sand_01", "#d45#m.4,.32,.21", 3.0),
    ("mud_cracked_dry_riverbed_002", "", 3.5),
    ("withered_grass", "#d10#m.165,.145,.092", 2.5),
    ("forrest_ground_01", "#d40#m.115,.1,.062", 3.0),
    ("marble_cliff_06", "#d70#m.2,.195,.185", 8.0),
    ("snow_02", "#c75", 5.0),
    ("brown_mud_03", "", 2.5),
    ("concrete_debris", "#d30", 3.0),
    // Not in the splat: bedded rock of dry country, scree below walls
    ("cliff_side", "#d55#m.25,.185,.13", 6.0),
    ("rocks_ground_01", "#d20#m.21,.195,.17", 2.4),
];
const ICON_ATLAS: usize = 2048;

/// Collects textures and hands out their indices.
#[derive(Default)]
struct Textures {
    keys: Vec<String>,
    known: HashMap<String, u32>,
}

impl Textures {
    fn id(&mut self, key: &str) -> u32 {
        if let Some(&id) = self.known.get(key) {
            return id;
        }
        let id = self.keys.len() as u32;
        self.keys.push(key.into());
        self.known.insert(key.into(), id);
        id
    }

    fn opt(&mut self, key: &Option<String>) -> Option<u32> {
        key.as_ref().map(|k| self.id(k))
    }
}

fn material(m: &Mat, t: &mut Textures) -> Material {
    Material {
        base_color: [m.tint[0], m.tint[1], m.tint[2], 1.0],
        emissive: m.emissive,
        metallic: m.metallic,
        roughness: m.rough,
        normal_scale: m.normal_scale,
        alpha_cutoff: m.cutoff,
        double_sided: m.double,
        plant: m.plant,
        base_color_texture: t.opt(&m.base),
        metallic_roughness_texture: t.opt(&m.mr),
        normal_texture: t.opt(&m.normal),
        emissive_texture: t.opt(&m.emissive_tex),
        occlusion_in_red: m.mr.as_ref().is_some_and(|k| k.contains(":arm")),
        paint: m.paint,
    }
}

/// Materials in name order and the scene index of each used id.
fn materials(set: &Set, t: &mut Textures) -> (Vec<Material>, HashMap<MatId, u32>) {
    let used: BTreeMap<&str, MatId> = set
        .models
        .iter()
        .flat_map(|m| &m.parts)
        .map(|p| (Mat::get(p.mat).name.as_str(), p.mat))
        .collect();
    let list = used.values().map(|&id| material(Mat::get(id), t)).collect();
    (list, used.values().enumerate().map(|(i, &id)| (id, i as u32)).collect())
}

fn primitive(m: &crate::mb::MeshData) -> Primitive {
    Primitive {
        positions: m.pos.iter().map(Vec3::to_array).collect(),
        normals: Some(m.nrm.iter().map(Vec3::to_array).collect()),
        uvs: Some(m.uv.iter().map(|v| v.to_array()).collect()),
        tangents: None,
        skin: (!m.skin.is_empty()).then(|| m.skin.clone()),
        paint: (!m.paint.is_empty()).then(|| {
            let rest = std::iter::repeat_n([0.0; 3], m.pos.len() - m.paint.len());
            m.paint.iter().map(Vec3::to_array).chain(rest).collect()
        }),
        indices: m.idx.clone(),
    }
}

fn geometry(name: &str, p: &crate::mb::Part) -> Geometry {
    Geometry {
        name: name.into(),
        primitive: primitive(&p.mesh),
        bake: None,
        lods: p.levels.iter().map(|(m, error)| (primitive(m), *error)).collect(),
        sphere: p.sphere,
    }
}

/// A scene with one mesh per model part, in model order. Equal parts share their geometry:
/// all faces of a body wear the same clothes, all skin tones have the same face.
fn scene(set: &Set, t: &mut Textures) -> Scene {
    let (materials, index) = materials(set, t);
    let mut scene = Scene { materials, ..Scene::default() };
    let mut known: HashMap<u64, Vec<(usize, &crate::mb::Part)>> = HashMap::new();
    for model in &set.models {
        for part in &model.parts {
            let (m, new) = (&part.mesh, scene.geometries.len());
            let floats = m.pos.iter().map(Vec3::to_array).flat_map(|v| v.map(f32::to_le_bytes)).flatten();
            let same = known.entry(crate::noise::hash_bytes(&floats.collect::<Vec<u8>>())).or_default();
            let like = |p: &crate::mb::Part| {
                let q = &p.mesh;
                q.pos == m.pos && q.nrm == m.nrm && q.uv == m.uv && q.idx == m.idx && q.skin == m.skin && q.paint == m.paint
                    && p.levels.is_empty() && part.levels.is_empty() && p.sphere == part.sphere
            };
            let at = same.iter().find(|(_, p)| like(p)).map_or(new, |s| s.0);
            if at == new {
                same.push((new, part));
                scene.geometries.push(geometry(&model.name, part));
            }
            scene.meshes.push(Mesh { geometry: at, material: index[&part.mat] });
        }
    }
    scene
}

fn cook_keys(keys: &[String]) -> Result<Vec<tex::Cooked>> {
    tex::paint_ahead(keys);
    keys.par_iter().map(|k| tex::cook(k)).collect()
}

fn cook_image(image: &Image, role: Role) -> Result<pak::Texture> {
    cooker::texture::cook(image, role)
}

/// One of the icon atlases, for looking at it.
pub fn icon_sheet(set: &Set, page: usize) -> Result<Image> {
    let mut textures = Textures::default();
    scene(set, &mut textures);
    let cooked = cook_keys(&textures.keys)?;
    let previews: icon::Previews = textures.keys.into_iter().zip(cooked.into_iter().map(|c| c.preview)).collect();
    let icons: Vec<Vec<u8>> = set.models.par_iter().map(|m| icon::render(m, &previews)).collect();
    icon_atlases(&icons).0.into_iter().nth(page).ok_or_else(|| Error::new("no such icon atlas"))
}

/// Every texture of the models with its size in the pak, largest first.
pub fn texture_list(set: &Set) -> Result<Vec<(usize, String)>> {
    let mut textures = Textures::default();
    scene(set, &mut textures);
    let cooked = cook_keys(&textures.keys)?;
    let mut list: Vec<_> = cooked.iter().map(|c| c.texture.data.len()).zip(textures.keys).collect();
    list.sort_by(|a, b| b.cmp(a));
    Ok(list)
}

/// The complete game pak.
pub fn game(set: &Set) -> Result<Vec<u8>> {
    let mut textures = Textures::default();
    let scene = scene(set, &mut textures);
    let mut blob = Blob::default();
    for (id, ops, metres) in GROUND {
        for key in [format!("ph:{id}:diff{ops}"), format!("ph:{id}:nor"), format!("ph:{id}:arm")] {
            blob.ground.u32(textures.id(&key));
        }
        blob.ground.f32s(&[metres]);
        blob.ground.end();
    }
    blob.noise_texture = textures.id("gen:noise:data");
    blob.grass_texture = textures.id("bake:tuft:base");
    blob.grass_normal_texture = textures.id("bake:tuft:nor");
    blob.leaf_texture = textures.id("gen:leaves:base");

    let (geometries, cooked) = rayon::join(|| cook_geometries(&scene), || cook_keys(&textures.keys));
    let cooked = cooked?;
    let previews: icon::Previews =
        textures.keys.iter().cloned().zip(cooked.iter().map(|c| c.preview.clone())).collect();
    let mut list: Vec<pak::Texture> = cooked.into_iter().map(|c| c.texture).collect();

    for atlas in font::atlases() {
        blob.fonts.name(atlas.name, 16);
        blob.fonts.u32(list.len() as u32);
        blob.fonts.f32s(&[atlas.line_height, atlas.ascent, font::SPREAD_PX, font::GLYPH_PX]);
        blob.fonts.u32(blob.glyphs.count);
        blob.fonts.u32(atlas.glyphs.len() as u32);
        blob.fonts.end();
        for g in &atlas.glyphs {
            blob.glyphs.u32(g.codepoint);
            blob.glyphs.f32s(&g.uv);
            blob.glyphs.f32s(&g.plane);
            blob.glyphs.f32s(&[g.advance]);
            blob.glyphs.end();
        }
        // UNORM, so sampling yields the distance itself.
        list.push(cook_image(&atlas.image, Role::MetallicRoughness)?);
    }

    let icons: Vec<Vec<u8>> = set.models.par_iter().map(|m| icon::render(m, &previews)).collect();
    let (atlases, places) = icon_atlases(&icons);
    let first_icon = list.len() as u32;
    for image in &atlases {
        list.push(cook_image(image, Role::Color)?);
    }

    let cooked = assemble(&scene, geometries?, list)?;
    let mut mesh = 0;
    let mut skins = HashMap::new();
    for (i, model) in set.models.iter().enumerate() {
        let (atlas, uv) = places[i];
        write_model(&mut blob, model, (&scene, &cooked), (&mut mesh, &mut skins), first_icon + atlas, uv);
    }
    for s in &set.skeletons {
        write_skeleton(&mut blob, s);
    }
    let mut pak = cooked.pak;
    pak.extra = blob.to_bytes();
    let bytes = pak.to_bytes();
    let summary = cooker::check::check(&bytes)
        .map_err(|e| Error::new(format!("internal error, cooked pak is invalid: {e}")))?;
    println!("{summary}");
    Ok(bytes)
}

/// `skins`: where the weights of a geometry went.
fn write_model(
    blob: &mut Blob, model: &crate::mb::Model, (scene, cooked): (&Scene, &Cooked), (mesh, skins): (&mut usize, &mut HashMap<usize, u32>), icon: u32, uv: [f32; 4],
) {
    let first = blob.parts.count;
    for part in &model.parts {
        // Parts and scene meshes were created in the same order.
        let (source, geometry) = (*mesh, scene.meshes[*mesh].geometry);
        let skin = &cooked.geometries[geometry];
        *mesh += 1;
        let Some(index) = cooked.meshes[source] else { continue };
        let known = skins.get(&geometry).copied();
        blob.parts.u32(index);
        blob.parts.u32(if skin.skin.is_empty() { NONE } else { known.unwrap_or(blob.skin.count) });
        blob.parts.u32(skin.vertex_count);
        blob.parts.u32(part.bone.unwrap_or(NONE));
        blob.parts.end();
        if known.is_some() {
            continue;
        }
        skins.insert(geometry, blob.skin.count);
        for s in &skin.skin {
            blob.skin.bytes.extend(s.bones);
            blob.skin.bytes.extend(s.weights);
            blob.skin.end();
        }
    }
    let (lo, hi) = model.bounds();
    let m = &mut blob.models;
    m.name(&model.name, 40);
    m.u32(first);
    m.u32(blob.parts.count - first);
    m.vec3(lo);
    m.vec3(hi);
    m.i32(model.skeleton.map_or(-1, |s| s as i32));
    m.u32(icon);
    m.f32s(&uv);
    m.end();
}

fn write_skeleton(blob: &mut Blob, s: &crate::rig::Skeleton) {
    let t = &mut blob.skeletons;
    t.name(&s.name, 40);
    for v in [blob.bones.count, s.bones.len() as u32, blob.clips.count, s.clips.len() as u32] {
        t.u32(v);
    }
    t.end();
    for (bone, world) in s.bones.iter().zip(s.world(&s.bind())) {
        let b = &mut blob.bones;
        b.name(&bone.name, 32);
        b.i32(bone.parent.map_or(-1, |p| p as i32));
        b.vec3(bone.pos);
        b.f32s(&bone.rot.to_array());
        b.f32s(&[1.0]);
        b.matrix(Mat4::from(world.inverse()));
        b.end();
    }
    for clip in &s.clips {
        let c = &mut blob.clips;
        c.name(&clip.name, 24);
        c.f32s(&[clip.duration()]);
        c.u32(clip.frames.len() as u32);
        c.u32(blob.keys.count);
        // The low half says whether it loops, the high half what it is made for (see FORMAT.md).
        let speed = if clip.looped { crate::moves::speed(s, clip) } else { crate::moves::mark(s, clip) };
        let speed = (speed * 1000.0).round().min(65535.0) as u32;
        c.u32(u32::from(clip.looped) | speed << 16);
        c.end();
        for key in clip.frames.iter().flatten() {
            blob.keys.vec3(key.pos);
            blob.keys.f32s(&key.rot.to_array());
            blob.keys.f32s(&[1.0]);
            blob.keys.end();
        }
    }
}

/// Lays icons out in rows. Returns the images and (image, uv rectangle) of each icon.
fn icon_atlases(icons: &[Vec<u8>]) -> (Vec<Image>, Vec<(u32, [f32; 4])>) {
    let per_row = ICON_ATLAS / icon::SIZE;
    let per_atlas = per_row * per_row;
    let mut places = Vec::new();
    let images = icons
        .chunks(per_atlas)
        .enumerate()
        .map(|(a, chunk)| {
            let rows = chunk.len().div_ceil(per_row).next_power_of_two();
            let height = rows * icon::SIZE;
            let mut pixels = vec![0; ICON_ATLAS * height * 4];
            for (i, icon) in chunk.iter().enumerate() {
                let (x, y) = (i % per_row * icon::SIZE, i / per_row * icon::SIZE);
                for row in 0..icon::SIZE {
                    let to = ((y + row) * ICON_ATLAS + x) * 4;
                    let from = row * icon::SIZE * 4;
                    pixels[to..to + icon::SIZE * 4].copy_from_slice(&icon[from..from + icon::SIZE * 4]);
                }
                let s = icon::SIZE as f32;
                let (w, h) = (ICON_ATLAS as f32, height as f32);
                let (x, y) = (x as f32, y as f32);
                places.push((a as u32, [x / w, y / h, (x + s) / w, (y + s) / h]));
            }
            Image { width: ICON_ATLAS as u32, height: height as u32, pixels }
        })
        .collect();
    (images, places)
}

/// A plain pak with one instance per placement, for looking at models with the engine demo.
pub fn placed(set: &Set, placements: &[(usize, cooker::math::Placement)]) -> Result<Vec<u8>> {
    let mut textures = Textures::default();
    let mut scene = scene(set, &mut textures);
    let mut first = vec![0];
    for m in &set.models {
        first.push(first[first.len() - 1] + m.parts.len());
    }
    for &(model, placement) in placements {
        for mesh in first[model]..first[model + 1] {
            scene.instances.push(Instance { mesh, placement });
        }
    }
    let (geometries, cooked) = rayon::join(|| cook_geometries(&scene), || cook_keys(&textures.keys));
    let list = cooked?.into_iter().map(|c| c.texture).collect();
    let bytes = assemble(&scene, geometries?, list)?.pak.to_bytes();
    println!("{}", cooker::check::check(&bytes)?);
    Ok(bytes)
}
