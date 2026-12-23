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
/// A metre that the picture slides over a skinned mesh counts as this many metres of deformation.
const SLIDE_WEIGHT: f32 = 0.2;
/// What normals and paint count on LOD 1, 2 and 3 of skinned meshes: from afar the outline matters.
const SKINNED_WEIGHT: [f32; MAX_LODS - 1] = [1.0, 0.3, 0.1];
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
    let (mut indices, lods) = build_lods(&unordered, &indices, source.primitive.skin.is_some());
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

/// Hair and lined clothes are full of seams, double sides and separate pieces that would hold up the simplifier at
/// a third of the way. The far levels of `skinned` meshes may close those and lose pieces as small as their error.
fn build_lods(vertices: &[Vertex], full: &[u32], skinned: bool) -> (Vec<u32>, Vec<Lod>) {
    let positions: Vec<Vec3> = vertices.iter().map(|v| v.position).collect();
    let painted = vertices.iter().any(|v| v.handedness.abs() != 1.0);
    let attributes: Vec<f32> = vertices
        .iter()
        .flat_map(|v| {
            let paint = if painted { paint_of(v.handedness) } else { [0.0; 3] };
            crate::pak::decode_octahedral(v.normal).into_iter().chain(paint).chain(v.uv)
        })
        .collect();
    // One entry per vertex is required: the crate hands the raw pointer to C.
    let unlocked = vec![false; vertices.len()];
    let to_mesh_units = meshopt::simplify_scale_decoder(&positions);
    let slide = if skinned { SLIDE_WEIGHT * metres_per_uv(vertices, full) / to_mesh_units.max(1e-6) } else { 0.0 };

    let mut indices = optimize_order(full, &positions);
    let mut lods = vec![Lod { first_index: 0, index_count: full.len() as u32, error: 0.0 }];
    let mut previous = Lod { ..lods[0] };
    while lods.len() < MAX_LODS && previous.index_count as usize / 3 >= MIN_TRIANGLES {
        let target = previous.index_count as usize / 9 * 3; // a third
        let share = if skinned { SKINNED_WEIGHT[lods.len() - 1] } else { 1.0 };
        let (normal, paint) = (NORMAL_WEIGHT * share, PAINT_WEIGHT * share);
        // Always from full detail, so errors don't accumulate.
        let simplify = |options: SimplifyOptions| {
            // Seams hold the picture well enough where they stay
            let slide = if options.contains(SimplifyOptions::Permissive) { slide } else { 0.0 };
            let weights = &[normal, normal, normal, paint, paint, paint, slide, slide];
            let mut error = 0.0;
            let simplified = meshopt::simplify_with_attributes_and_locks_decoder(
                full,
                &positions,
                &attributes,
                weights,
                size_of_val(weights),
                &unlocked,
                target,
                MAX_RELATIVE_ERROR,
                options,
                Some(&mut error),
            );
            (simplified, error)
        };
        let limit = previous.index_count as f32 * (1.0 - MIN_REDUCTION);
        let useful = |found: &Vec<u32>| !found.is_empty() && found.len() as f32 <= limit;
        let loose = SimplifyOptions::Prune | SimplifyOptions::Permissive;
        let (mut simplified, mut error) = simplify(if skinned && lods.len() > 1 { loose } else { SimplifyOptions::None });
        if skinned && lods.len() == 1 && !useful(&simplified) {
            (simplified, error) = simplify(loose);
        }
        if !useful(&simplified) {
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

/// How large the picture is on the mesh.
fn metres_per_uv(vertices: &[Vertex], indices: &[u32]) -> f32 {
    let (mut area, mut uv_area) = (0.0f32, 0.0f32);
    for t in indices.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| &vertices[i as usize]);
        let edge = |p: &Vertex| [0, 1, 2].map(|k| p.position[k] - a.position[k]);
        let (e, f) = (edge(b), edge(c));
        let n = [e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]];
        area += n.iter().map(|v| v * v).sum::<f32>().sqrt();
        uv_area += ((b.uv[0] - a.uv[0]) * (c.uv[1] - a.uv[1]) - (b.uv[1] - a.uv[1]) * (c.uv[0] - a.uv[0])).abs();
    }
    if uv_area > 1e-9 { (area / uv_area).sqrt() } else { 0.0 }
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

#[cfg(test)]
mod tests {
    use super::*;

    /// A wavy cloth with two sides that share their positions, and the middle of each quad's uv torn apart by normals.
    fn cloth() -> (Vec<Vertex>, Vec<u32>) {
        let (mut vertices, mut indices) = (Vec::new(), Vec::new());
        for side in [1.0, -1.0f32] {
            for i in 0..32 * 32 {
                let base = vertices.len() as u32;
                let tilt = if i % 2 == 0 { 0.2 } else { -0.2 };
                for (dx, dy) in [(0, 0), (1, 0), (1, 1), (0, 1)] {
                    let (x, y) = ((i % 32 + dx) as f32, (i / 32 + dy) as f32);
                    let position = [x * 0.02, y * 0.02, (x * 0.3).sin() * 0.01];
                    vertices.push(Vertex { position, normal: encode_octahedral([tilt, 0.0, side]), handedness: 1.0, ..Vertex::default() });
                }
                indices.extend(if side > 0.0 { [0, 1, 2, 0, 2, 3] } else { [0, 2, 1, 0, 3, 2] }.map(|i| base + i));
            }
        }
        geometry::weld(&vertices, &indices)
    }

    #[test]
    fn far_levels_of_clothes_get_simpler() {
        let (vertices, indices) = cloth();
        let lods = build_lods(&vertices, &indices, true).1;
        assert_eq!(lods.len(), MAX_LODS, "{lods:?}");
        for pair in lods.windows(2) {
            assert!(pair[1].index_count * 2 < pair[0].index_count, "{lods:?}");
            assert!(pair[1].error >= pair[0].error && pair[1].error < 0.1, "{lods:?}");
        }
        let rigid = build_lods(&vertices, &indices, false).1;
        assert!(rigid.last().is_some_and(|l| l.index_count > lods[3].index_count * 2), "{rigid:?}");
    }
}
