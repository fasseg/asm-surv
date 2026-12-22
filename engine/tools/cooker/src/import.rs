//! glTF front end.

use std::collections::HashMap;
use std::path::Path;

use gltf::image::Format;
use gltf::material::AlphaMode;
use gltf::mesh::Mode;
use rayon::prelude::*;

use crate::error::{Context, Error, Result};
use crate::math::{Affine, Placement};
use crate::scene::{Geometry, Image, Instance, Material, Mesh, Primitive, Role, Scene, Texture};

pub fn load(path: &Path) -> Result<Scene> {
    let file = std::fs::read(path).context("reading")?;
    let gltf::Gltf { document, blob } = gltf::Gltf::from_slice(&file).context("parsing")?;
    let base = path.parent().unwrap_or(Path::new("."));
    let buffers = gltf::import_buffers(&document, Some(base), blob).context("loading buffers")?;
    if document.extensions_used().any(|e| e == "KHR_texture_transform") {
        warn("KHR_texture_transform is ignored");
    }

    let root = document
        .default_scene()
        .or_else(|| document.scenes().next())
        .ok_or_else(|| Error::new("no scene"))?;
    let mut importer = Importer { buffers: &buffers, ..Importer::default() };
    let mut stack: Vec<_> = root.nodes().map(|n| (n, Affine::IDENTITY)).collect();
    stack.reverse();
    while let Some((node, parent)) = stack.pop() {
        let world = parent.mul(&Affine::from_gltf(node.transform().matrix()));
        if node.skin().is_some() {
            warn(&format!("node {}: skinning is ignored", node.index()));
        }
        if let Some(mesh) = node.mesh() {
            importer.place(&mesh, &world)?;
        }
        stack.extend(node.children().map(|child| (child, world)));
    }

    // Only images some material uses are decoded.
    let images: Vec<_> = document.images().collect();
    importer.scene.images = importer
        .used_images
        .par_iter()
        .map(|&i| {
            gltf::image::Data::from_source(images[i].source(), Some(base), &buffers)
                .context("decoding")
                .and_then(to_rgba8)
                .context(format!("image {i}"))
        })
        .collect::<Result<_>>()?;
    Ok(importer.scene)
}

fn warn(message: &str) {
    eprintln!("warning: {message}");
}

#[derive(Default)]
struct Importer<'a> {
    buffers: &'a [gltf::buffer::Data],
    scene: Scene,
    /// (glTF mesh, primitive) to shared mesh, None if it can't be drawn.
    shared: HashMap<(usize, usize), Option<usize>>,
    materials: HashMap<Option<usize>, u32>,
    textures: HashMap<(usize, Role), u32>,
    /// glTF image index of each scene image.
    used_images: Vec<usize>,
}

impl Importer<'_> {
    fn place(&mut self, mesh: &gltf::Mesh<'_>, world: &Affine) -> Result<()> {
        let placement = world.decompose();
        for primitive in mesh.primitives() {
            let mesh = if placement.is_some() {
                let key = (mesh.index(), primitive.index());
                match self.shared.get(&key) {
                    Some(&known) => known,
                    None => {
                        let added = self.add_mesh(mesh, &primitive, None)?;
                        self.shared.insert(key, added);
                        added
                    }
                }
            } else {
                self.add_mesh(mesh, &primitive, Some(*world))?
            };
            if let Some(mesh) = mesh {
                let placement = placement.unwrap_or(Placement::IDENTITY);
                self.scene.instances.push(Instance { mesh, placement });
            }
        }
        Ok(())
    }

    fn add_mesh(
        &mut self,
        mesh: &gltf::Mesh<'_>,
        source: &gltf::Primitive<'_>,
        bake: Option<Affine>,
    ) -> Result<Option<usize>> {
        let name = format!("mesh {} primitive {}", mesh.index(), source.index());
        if source.mode() != Mode::Triangles {
            warn(&format!("{name}: {:?} is not supported, skipped", source.mode()));
            return Ok(None);
        }
        let uv_set = uv_set(&source.material(), &name);
        let Some(primitive) = self.read(source, uv_set) else {
            warn(&format!("{name}: no positions, skipped"));
            return Ok(None);
        };
        let material = self.material(&source.material())?;
        self.scene.geometries.push(Geometry { name, primitive, bake, lods: Vec::new(), sphere: None });
        self.scene.meshes.push(Mesh { geometry: self.scene.geometries.len() - 1, material });
        Ok(Some(self.scene.meshes.len() - 1))
    }

    fn read(&self, source: &gltf::Primitive<'_>, uv_set: u32) -> Option<Primitive> {
        let reader = source.reader(|buffer| self.buffers.get(buffer.index()).map(|b| &b.0[..]));
        let positions: Vec<_> = reader.read_positions()?.collect();
        let indices = match reader.read_indices() {
            Some(indices) => indices.into_u32().collect(),
            None => (0..positions.len() as u32).collect(),
        };
        Some(Primitive {
            paint: None,
            normals: reader.read_normals().map(Iterator::collect),
            uvs: reader.read_tex_coords(uv_set).map(|uvs| uvs.into_f32().collect()),
            tangents: reader.read_tangents().map(Iterator::collect),
            skin: None,
            positions,
            indices,
        })
    }

    fn material(&mut self, source: &gltf::Material<'_>) -> Result<u32> {
        if let Some(&known) = self.materials.get(&source.index()) {
            return Ok(known);
        }
        let pbr = source.pbr_metallic_roughness();
        let strength = source.emissive_strength().unwrap_or(1.0);
        let normal = source.normal_texture();
        let base_color = pbr.base_color_texture().map(|t| t.texture());
        let metallic_roughness = pbr.metallic_roughness_texture().map(|t| t.texture());
        let emissive = source.emissive_texture().map(|t| t.texture());
        let material = Material {
            occlusion_in_red: false,
            paint: None,
            base_color: pbr.base_color_factor(),
            emissive: source.emissive_factor().map(|v| v * strength),
            metallic: pbr.metallic_factor(),
            roughness: pbr.roughness_factor(),
            normal_scale: normal.as_ref().map_or(1.0, |n| n.scale()),
            alpha_cutoff: match source.alpha_mode() {
                AlphaMode::Opaque => 0.0,
                AlphaMode::Mask => source.alpha_cutoff().unwrap_or(0.5),
                AlphaMode::Blend => 0.5,
            },
            double_sided: source.double_sided(),
            plant: 0,
            base_color_texture: self.texture(base_color, Role::Color),
            metallic_roughness_texture: self.texture(metallic_roughness, Role::MetallicRoughness),
            normal_texture: self.texture(normal.map(|n| n.texture()), Role::Normal),
            emissive_texture: self.texture(emissive, Role::Color),
        };
        let index = u32::try_from(self.scene.materials.len()).context("materials")?;
        self.scene.materials.push(material);
        self.materials.insert(source.index(), index);
        Ok(index)
    }

    /// One texture per image and role.
    fn texture(&mut self, source: Option<gltf::Texture<'_>>, role: Role) -> Option<u32> {
        let image = source?.source().index();
        if let Some(&known) = self.textures.get(&(image, role)) {
            return Some(known);
        }
        let slot = self.used_images.iter().position(|&i| i == image).unwrap_or_else(|| {
            self.used_images.push(image);
            self.used_images.len() - 1
        });
        let index = self.scene.textures.len() as u32;
        self.scene.textures.push(Texture { image: slot, role });
        self.textures.insert((image, role), index);
        Some(index)
    }
}

/// A vertex has a single uv, so the first texture's set wins.
fn uv_set(material: &gltf::Material<'_>, name: &str) -> u32 {
    let pbr = material.pbr_metallic_roughness();
    let sets: Vec<u32> = [
        pbr.base_color_texture().map(|t| t.tex_coord()),
        material.normal_texture().map(|t| t.tex_coord()),
        pbr.metallic_roughness_texture().map(|t| t.tex_coord()),
        material.emissive_texture().map(|t| t.tex_coord()),
    ]
    .into_iter()
    .flatten()
    .collect();
    let chosen = sets.first().copied().unwrap_or(0);
    if sets.iter().any(|&set| set != chosen) {
        warn(&format!("{name}: textures use several uv sets, only set {chosen} is kept"));
    }
    chosen
}

fn to_rgba8(data: gltf::image::Data) -> Result<Image> {
    // 16-bit samples are native endian; keep the rounded high byte.
    let narrow = || -> Vec<u8> {
        let samples = data.pixels.as_chunks::<2>().0.iter().map(|&b| u16::from_ne_bytes(b));
        samples.map(|v| ((u32::from(v) + 128) / 257) as u8).collect()
    };
    let (channels, samples) = match data.format {
        Format::R8 => (1, data.pixels),
        Format::R8G8 => (2, data.pixels),
        Format::R8G8B8 => (3, data.pixels),
        Format::R8G8B8A8 => (4, data.pixels),
        Format::R16 => (1, narrow()),
        Format::R16G16 => (2, narrow()),
        Format::R16G16B16 => (3, narrow()),
        Format::R16G16B16A16 => (4, narrow()),
        other => return Err(Error::new(format!("unsupported pixel format {other:?}"))),
    };
    // One and two channel images are grey and grey + alpha.
    let pixels = samples
        .chunks_exact(channels)
        .flat_map(|p| match *p {
            [l] => [l, l, l, 255],
            [l, a] => [l, l, l, a],
            [r, g, b] => [r, g, b, 255],
            _ => [p[0], p[1], p[2], p[3]],
        })
        .collect();
    Ok(Image { width: data.width, height: data.height, pixels })
}
