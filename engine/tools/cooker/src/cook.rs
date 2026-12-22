//! Scene to pak: cooks geometry and textures in parallel and merges the results.

use rayon::prelude::*;

use crate::error::{Context, Result, ensure};
use crate::math::Bounds;
use crate::pak::{self, Lod, Pak};
use crate::scene::Scene;
use crate::{mesh, texture};

pub fn cook(scene: &Scene) -> Result<Pak> {
    let (geometries, textures) = rayon::join(
        || scene.geometries.par_iter().map(mesh::cook).collect::<Result<Vec<_>>>(),
        || {
            scene
                .textures
                .par_iter()
                .enumerate()
                .map(|(i, t)| {
                    texture::cook(&scene.images[t.image], t.role).context(format!("texture {i}"))
                })
                .collect::<Result<Vec<_>>>()
        },
    );
    let (geometries, textures) = (geometries?, textures?);

    let mut pak = Pak {
        vertices: Vec::new(),
        indices: Vec::new(),
        meshes: Vec::new(),
        materials: scene.materials.clone(),
        textures,
        instances: Vec::new(),
        bounds: Bounds::EMPTY,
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
    ensure!(!pak.instances.is_empty(), "the scene has nothing to draw");
    Ok(pak)
}
