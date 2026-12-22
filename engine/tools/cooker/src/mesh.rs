//! Quantization, meshopt optimization and LOD generation.

use meshopt::SimplifyOptions;

use crate::error::{Context, Result, ensure};
use crate::geometry::{self, Corner};
use crate::math::{Bounds, Vec3, add, scale};
use crate::pak::{Lod, MAX_LODS, Vertex, encode_octahedral};
use crate::scene::{Geometry, Skin};

/// Below this a coarser LOD saves nothing worth a switch.
const MIN_TRIANGLES: usize = 64;
/// A new LOD must drop at least this share of the previous one's triangles.
const MIN_REDUCTION: f32 = 0.15;
/// Largest deformation accepted, relative to the mesh extent.
const MAX_RELATIVE_ERROR: f32 = 0.2;
const NORMAL_WEIGHT: f32 = 0.5;
const PAINT_WEIGHT: f32 = 0.15;
/// How much vertex cache efficiency may be traded for less overdraw.
const OVERDRAW_THRESHOLD: f32 = 1.05;

#[derive(Debug)]
pub struct CookedGeometry {
    pub vertices: Vec<Vertex>,
    /// One entry per vertex, empty for rigid geometry.
    pub skin: Vec<Skin>,
    /// All LODs back to back, `Lod::first_index` is relative to this.
    pub indices: Vec<u32>,
    pub lods: Vec<Lod>,
    pub sphere: [f32; 4],
}

/// Weights travel with their vertex through welding and reordering.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
struct SkinnedVertex {
    vertex: Vertex,
    skin: Skin,
}

/// None when no triangle survives.
pub fn cook(source: &Geometry) -> Result<Option<CookedGeometry>> {
    let (corners, indices) = geometry::build(source).context(&source.name)?;
    let vertices: Vec<_> =
        corners.iter().map(|c| SkinnedVertex { vertex: quantize(c), skin: c.skin }).collect();
    let (vertices, indices) = geometry::weld(&vertices, &indices);
    if !source.lods.is_empty() {
        return with_lods(source, vertices, indices).map(Some);
    }
    if indices.is_empty() {
        return Ok(None);
    }

    let unordered: Vec<Vertex> = vertices.iter().map(|v| v.vertex).collect();
    let (mut indices, lods) = build_lods(&unordered, &indices);
    // LOD 0 comes first, so its order decides the vertex order.
    let vertices = meshopt::optimize_vertex_fetch(&mut indices, &vertices);
    let skinned = source.primitive.skin.is_some();
    let skin = if skinned { vertices.iter().map(|v| v.skin).collect() } else { Vec::new() };
    let vertices: Vec<Vertex> = vertices.iter().map(|v| v.vertex).collect();
    let sphere = source.sphere.unwrap_or_else(|| bounding_sphere(&vertices));
    Ok(Some(CookedGeometry { vertices, skin, indices, lods, sphere }))
}

/// Every level brings its own vertices.
fn with_lods(source: &Geometry, first: Vec<SkinnedVertex>, full: Vec<u32>) -> Result<CookedGeometry> {
    ensure!(source.lods.len() < MAX_LODS, "{}: too many levels", source.name);
    ensure!(source.primitive.skin.is_none(), "{}: own levels can't be skinned", source.name);
    let (mut vertices, mut indices, mut lods) = (Vec::new(), Vec::new(), Vec::new());
    let mut add = |level: Vec<SkinnedVertex>, order: Vec<u32>, error: f32| {
        let level: Vec<Vertex> = level.iter().map(|v| v.vertex).collect();
        let positions: Vec<Vec3> = level.iter().map(|v| v.position).collect();
        let (base, first_index) = (vertices.len() as u32, indices.len() as u32);
        if !order.is_empty() {
            let mut order = optimize_order(&order, &positions);
            vertices.extend(meshopt::optimize_vertex_fetch(&mut order, &level));
            indices.extend(order.iter().map(|i| i + base));
        }
        lods.push(Lod { first_index, index_count: indices.len() as u32 - first_index, error });
    };
    add(first, full, 0.0);
    for (primitive, error) in &source.lods {
        let level = Geometry { primitive: primitive.clone(), bake: None, lods: Vec::new(), ..source.clone() };
        let (corners, order) = geometry::build(&level).context(&source.name)?;
        let corners: Vec<_> =
            corners.iter().map(|c| SkinnedVertex { vertex: quantize(c), skin: c.skin }).collect();
        let (corners, order) = geometry::weld(&corners, &order);
        add(corners, order, *error);
    }
    ensure!(!vertices.is_empty(), "{}: every level is empty", source.name);
    let sphere = source.sphere.unwrap_or_else(|| bounding_sphere(&vertices));
    Ok(CookedGeometry { vertices, skin: Vec::new(), indices, lods, sphere })
}

fn quantize(corner: &Corner) -> Vertex {
    let [x, y, z, sign] = corner.tangent;
    Vertex {
        position: corner.position,
        normal: encode_octahedral(corner.normal),
        uv: corner.uv,
        tangent: encode_octahedral([x, y, z]),
        handedness: with_paint(sign, corner.paint),
    }
}

/// Paint hides in the mantissa: occlusion 8 bits, dirt 8 bits, wear 7 bits. None gives exactly +-1.
fn with_paint(sign: f32, [occlusion, dirt, wear]: [f32; 3]) -> f32 {
    let bits = |v: f32, max: f32| (v.clamp(0.0, 1.0) * max).round() as u32;
    let mantissa = bits(occlusion, 255.0) << 15 | bits(dirt, 255.0) << 7 | bits(wear, 127.0);
    f32::from_bits(sign.to_bits() & 0xff80_0000 | mantissa)
}

fn paint_of(handedness: f32) -> [f32; 3] {
    let bits = handedness.to_bits();
    let part = |shift: u32, max: u32| (bits >> shift & max) as f32 / max as f32;
    [part(15, 255), part(7, 255), part(0, 127)]
}

fn build_lods(vertices: &[Vertex], full: &[u32]) -> (Vec<u32>, Vec<Lod>) {
    let positions: Vec<Vec3> = vertices.iter().map(|v| v.position).collect();
    let painted = vertices.iter().any(|v| v.handedness.abs() != 1.0);
    let attributes: Vec<f32> = vertices
        .iter()
        .flat_map(|v| {
            let paint = if painted { paint_of(v.handedness).to_vec() } else { Vec::new() };
            crate::pak::decode_octahedral(v.normal).into_iter().chain(paint)
        })
        .collect();
    let weights = [NORMAL_WEIGHT, NORMAL_WEIGHT, NORMAL_WEIGHT, PAINT_WEIGHT, PAINT_WEIGHT, PAINT_WEIGHT];
    let weights = &weights[..if painted { 6 } else { 3 }];
    // One entry per vertex is required: the crate hands the raw pointer to C.
    let unlocked = vec![false; vertices.len()];
    let to_mesh_units = meshopt::simplify_scale_decoder(&positions);

    let mut indices = optimize_order(full, &positions);
    let mut lods = vec![Lod { first_index: 0, index_count: full.len() as u32, error: 0.0 }];
    let mut previous = Lod { ..lods[0] };
    while lods.len() < MAX_LODS && previous.index_count as usize / 3 >= MIN_TRIANGLES {
        let target = previous.index_count as usize / 9 * 3; // a third
        let mut error = 0.0;
        // Always from full detail, so errors don't accumulate.
        let simplified = meshopt::simplify_with_attributes_and_locks_decoder(
            full,
            &positions,
            &attributes,
            weights,
            size_of_val(weights),
            &unlocked,
            target,
            MAX_RELATIVE_ERROR,
            SimplifyOptions::None,
            Some(&mut error),
        );
        let limit = previous.index_count as f32 * (1.0 - MIN_REDUCTION);
        if simplified.is_empty() || simplified.len() as f32 > limit {
            break;
        }
        previous = Lod {
            first_index: indices.len() as u32,
            index_count: simplified.len() as u32,
            error: (error * to_mesh_units).max(previous.error),
        };
        indices.extend(optimize_order(&simplified, &positions));
        lods.push(previous);
    }
    (indices, lods)
}

fn optimize_order(indices: &[u32], positions: &[Vec3]) -> Vec<u32> {
    let mut ordered = meshopt::optimize_vertex_cache(indices, positions.len());
    meshopt::optimize_overdraw_in_place_decoder(&mut ordered, positions, OVERDRAW_THRESHOLD);
    ordered
}

/// Centre of the box, radius rounded up so that every vertex is really inside.
fn bounding_sphere(vertices: &[Vertex]) -> [f32; 4] {
    let mut bounds = Bounds::EMPTY;
    for v in vertices {
        bounds.include(v.position);
    }
    let center = add(scale(bounds.min, 0.5), scale(bounds.max, 0.5));
    let radius = vertices.iter().map(|v| distance(center, v.position)).fold(0.0, f64::max);
    [center[0], center[1], center[2], (radius as f32).next_up()]
}

pub fn distance(a: Vec3, b: Vec3) -> f64 {
    let squared = |i: usize| (f64::from(a[i]) - f64::from(b[i])).powi(2);
    (squared(0) + squared(1) + squared(2)).sqrt()
}
