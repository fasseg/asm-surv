//! Scene to pak: cooks geometry and textures in parallel and merges the results.

use rayon::prelude::*;

use crate::error::{Context, Result, ensure};
use crate::math::Bounds;
use crate::mesh::CookedGeometry;
use crate::pak::{self, Lod, Pak};
use crate::scene::{Scene, Skin};
use crate::{mesh, texture};

/// A pak and where the scene's meshes ended up in it.
#[derive(Debug)]
pub struct Cooked {
    pub pak: Pak,
    /// Pak mesh of each scene mesh, None if it had no visible triangles.
    pub meshes: Vec<Option<u32>>,
    /// Vertex count and weights of each scene geometry, in pak vertex order.
    pub geometries: Vec<CookedSkin>,
}

#[derive(Clone, Debug, Default)]
pub struct CookedSkin {
    pub vertex_count: u32,
    /// Empty for rigid geometry.
    pub skin: Vec<Skin>,
}

pub fn cook(scene: &Scene) -> Result<Pak> {
    let (geometries, textures) = rayon::join(|| cook_geometries(scene), || cook_textures(scene));
    Ok(assemble(scene, geometries?, textures?)?.pak)
}

pub fn cook_textures(scene: &Scene) -> Result<Vec<pak::Texture>> {
    let cook = |(i, t): (usize, &crate::scene::Texture)| {
        texture::cook(&scene.images[t.image], t.role).context(format!("texture {i}"))
    };
    scene.textures.par_iter().enumerate().map(cook).collect()
}

pub fn cook_geometries(scene: &Scene) -> Result<Vec<Option<CookedGeometry>>> {
    scene.geometries.par_iter().map(mesh::cook).collect()
}

/// Merges cooked parts. `geometries` and `textures` belong to the scene's, one to one;
/// the scene's images are not used. A scene without instances is fine.
pub fn assemble(
    scene: &Scene,
    geometries: Vec<Option<CookedGeometry>>,
    textures: Vec<pak::Texture>,
) -> Result<Cooked> {
    ensure!(textures.len() <= pak::MAX_TEXTURES, "{} textures are too many", textures.len());

    let mut pak = Pak {
        vertices: Vec::new(),
        indices: Vec::new(),
        meshes: Vec::new(),
        materials: scene.materials.clone(),
        textures,
        instances: Vec::new(),
        bounds: Bounds::EMPTY,
        extra: Vec::new(),
    };

    // Where each geometry landed: (vertex offset, first index).
    let mut bases = Vec::with_capacity(geometries.len());
    for geometry in &geometries {
        bases.push((pak.vertices.len(), pak.indices.len()));
        if let Some(geometry) = geometry {
            pak.vertices.extend(&geometry.vertices);
            pak.indices.extend(&geometry.indices);
        }
    }
    ensure!(
        u32::try_from(pak.vertices.len()).is_ok() && u32::try_from(pak.indices.len()).is_ok(),
        "scene is too large for 32-bit counts"
    );

    // Meshes that ended up without triangles are dropped, so indices shift.
    let mut remap = Vec::with_capacity(scene.meshes.len());
    for source in &scene.meshes {
        let Some(geometry) = &geometries[source.geometry] else {
            eprintln!(
                "warning: {} has no visible triangles",
                scene.geometries[source.geometry].name
            );
            remap.push(None);
            continue;
        };
        let (vertex_offset, first_index) = bases[source.geometry];
        remap.push(Some(pak.meshes.len() as u32));
        pak.meshes.push(pak::Mesh {
            sphere: geometry.sphere,
            vertex_offset: vertex_offset as u32,
            material: source.material,
            lods: geometry
                .lods
                .iter()
                .map(|lod| Lod { first_index: lod.first_index + first_index as u32, ..*lod })
                .collect(),
        });
    }

    for instance in &scene.instances {
        let Some(mesh) = remap[instance.mesh] else { continue };
        pak.instances.push(pak::Instance { placement: instance.placement, mesh });
        let geometry = &geometries[scene.meshes[instance.mesh].geometry];
        for vertex in geometry.iter().flat_map(|g| &g.vertices) {
            pak.bounds.include(instance.placement.transform_point(vertex.position));
        }
    }
    ensure!(!pak.meshes.is_empty(), "the scene has nothing to draw");
    if pak.instances.is_empty() {
        pak.bounds = Bounds { min: [0.0; 3], max: [0.0; 3] };
    }
    let geometries = geometries
        .into_iter()
        .map(|g| {
            g.map_or_else(CookedSkin::default, |g| CookedSkin {
                vertex_count: g.vertices.len() as u32,
                skin: g.skin,
            })
        })
        .collect();
    Ok(Cooked { pak, meshes: remap, geometries })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::scene::{Geometry, Material, Mesh, Primitive};

    /// A bumpy grid whose weights are a function of the position.
    fn skinned_scene() -> Scene {
        let (n, mut p) = (24u32, Primitive::default());
        let mut skin = Vec::new();
        for y in 0..n {
            for x in 0..n {
                p.positions.push([x as f32, y as f32, (x as f32 * 0.7).sin()]);
                skin.push(skin_at(x as f32));
                if x + 1 < n && y + 1 < n {
                    let i = y * n + x;
                    p.indices.extend([i, i + 1, i + n, i + 1, i + n + 1, i + n]);
                }
            }
        }
        p.skin = Some(skin);
        Scene {
            geometries: vec![Geometry { name: "grid".into(), primitive: p, bake: None, lods: Vec::new(), sphere: None }],
            meshes: vec![Mesh { geometry: 0, material: 0 }],
            materials: vec![Material::default()],
            ..Scene::default()
        }
    }

    fn skin_at(x: f32) -> Skin {
        let w = (x * 10.0) as u8;
        Skin { bones: [x as u8, 1, 0, 0], weights: [255 - w, w, 0, 0] }
    }

    #[test]
    fn weights_follow_their_vertices_and_no_instances_are_fine() {
        let scene = skinned_scene();
        let cooked = assemble(&scene, cook_geometries(&scene).unwrap(), Vec::new()).unwrap();
        let skin = &cooked.geometries[0].skin;
        assert_eq!(skin.len(), cooked.pak.vertices.len());
        for (vertex, skin) in cooked.pak.vertices.iter().zip(skin) {
            assert_eq!(*skin, skin_at(vertex.position[0]));
        }
        let mut pak = cooked.pak;
        assert_eq!(pak.to_bytes()[4], 1);
        crate::check::check(&pak.to_bytes()).unwrap();

        pak.extra = b"application data".to_vec();
        let mut bytes = pak.to_bytes();
        assert_eq!(bytes[4], 2);
        assert!(bytes.ends_with(b"application data"));
        assert!(crate::check::check(&bytes).unwrap().contains("16 bytes extra"));
        bytes[4] = 1;
        assert!(crate::check::check(&bytes).is_err(), "version 1 has no extra section");
        bytes[4] = 2;
        bytes[120..128].fill(0);
        assert!(crate::check::check(&bytes).is_err(), "version 2 needs one");
    }
}
