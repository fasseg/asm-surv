//! Turns a raw primitive into welded vertices with complete attributes.

use crate::error::{Result, ensure};
use crate::math::{Affine, Vec3, add, cross, dot, normalize, perpendicular, scale, sub};
use crate::scene::{Geometry, Primitive, Skin};

/// Full precision vertex. `tangent[3]` is the handedness.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Corner {
    pub position: Vec3,
    pub normal: Vec3,
    pub uv: [f32; 2],
    pub tangent: [f32; 4],
    pub skin: Skin,
    pub paint: [f32; 3],
}

/// The result may be empty if every triangle is degenerate.
pub fn build(geometry: &Geometry) -> Result<(Vec<Corner>, Vec<u32>)> {
    let primitive = &geometry.primitive;
    validate(primitive)?;
    let mut indices = primitive.indices.clone();
    drop_degenerate(&mut indices);

    let mut corners = corners(primitive);
    if primitive.normals.is_none() {
        (corners, indices) = with_flat_normals(&corners, &indices);
    }
    (corners, indices) = weld(&corners, &indices);
    // glTF: tangents without normals are ignored.
    if primitive.tangents.is_none() || primitive.normals.is_none() {
        generate_tangents(&mut corners, &indices, primitive.uvs.is_some());
    }
    if let Some(transform) = &geometry.bake {
        bake(&mut corners, &mut indices, transform);
    }
    drop_collapsed(&corners, &mut indices);
    for corner in &mut corners {
        make_orthonormal(corner);
    }
    Ok((corners, indices))
}

fn validate(p: &Primitive) -> Result<()> {
    let count = p.positions.len();
    let same = |len: Option<usize>| len.is_none_or(|l| l == count);
    ensure!(
        same(p.normals.as_ref().map(Vec::len))
            && same(p.uvs.as_ref().map(Vec::len))
            && same(p.tangents.as_ref().map(Vec::len))
            && same(p.skin.as_ref().map(Vec::len))
            && same(p.paint.as_ref().map(Vec::len)),
        "vertex attributes differ in length"
    );
    ensure!(
        p.indices.len().is_multiple_of(3),
        "{} indices is not a triangle list",
        p.indices.len()
    );
    if let Some(bad) = p.indices.iter().find(|&&i| i as usize >= count) {
        return Err(crate::error::Error::new(format!(
            "index {bad} out of range ({count} vertices)"
        )));
    }
    ensure!(p.positions.iter().flatten().all(|v| v.is_finite()), "position is not finite");
    ensure!(p.uvs.iter().flatten().flatten().all(|v| v.is_finite()), "uv is not finite");
    Ok(())
}

fn corners(p: &Primitive) -> Vec<Corner> {
    let mut corners: Vec<Corner> =
        p.positions.iter().map(|&position| Corner { position, ..Corner::default() }).collect();
    for (corner, &normal) in corners.iter_mut().zip(p.normals.iter().flatten()) {
        corner.normal = normal;
    }
    for (corner, &uv) in corners.iter_mut().zip(p.uvs.iter().flatten()) {
        corner.uv = uv;
    }
    for (corner, &tangent) in corners.iter_mut().zip(p.tangents.iter().flatten()) {
        corner.tangent = tangent;
    }
    for (corner, &skin) in corners.iter_mut().zip(p.skin.iter().flatten()) {
        corner.skin = skin;
    }
    for (corner, &paint) in corners.iter_mut().zip(p.paint.iter().flatten()) {
        corner.paint = paint;
    }
    corners
}

pub fn drop_degenerate(indices: &mut Vec<u32>) {
    *indices = indices
        .as_chunks::<3>()
        .0
        .iter()
        .filter(|t| t[0] != t[1] && t[1] != t[2] && t[2] != t[0])
        .flatten()
        .copied()
        .collect();
}

/// Drops triangles with coinciding positions, which includes everything scaled to zero.
fn drop_collapsed(corners: &[Corner], indices: &mut Vec<u32>) {
    let mut kept = Vec::with_capacity(indices.len());
    for t in indices.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| corners[i as usize].position);
        if a != b && b != c && c != a {
            kept.extend(t);
        }
    }
    *indices = kept;
}

/// Merges bytewise equal vertices and drops unreferenced ones.
pub fn weld<T: Copy + Default>(vertices: &[T], indices: &[u32]) -> (Vec<T>, Vec<u32>) {
    if indices.is_empty() {
        return (Vec::new(), Vec::new());
    }
    let (count, remap) = meshopt::generate_vertex_remap(vertices, Some(indices));
    let mut welded = meshopt::remap_index_buffer(Some(indices), vertices.len(), &remap);
    drop_degenerate(&mut welded);
    (meshopt::remap_vertex_buffer(vertices, count, &remap), welded)
}

/// glTF asks for flat normals when none are given, so every triangle gets its own corners.
fn with_flat_normals(corners: &[Corner], indices: &[u32]) -> (Vec<Corner>, Vec<u32>) {
    let mut out = Vec::with_capacity(indices.len());
    for t in indices.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| corners[i as usize]);
        let face = cross(sub(b.position, a.position), sub(c.position, a.position));
        // Triangles without area are invisible, drop them.
        if let Some(normal) = normalize(face) {
            out.extend([a, b, c].map(|corner| Corner { normal, ..corner }));
        }
    }
    let count = out.len() as u32;
    (out, (0..count).collect())
}

/// Per vertex sums of the uv gradient directions. glTF's bitangent points towards
/// decreasing v (texture up), which decides the handedness sign.
fn generate_tangents(corners: &mut [Corner], indices: &[u32], has_uvs: bool) {
    let mut sums = vec![([0.0; 3], [0.0; 3]); corners.len()];
    let triangles = if has_uvs { indices } else { &[] };
    for t in triangles.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| corners[i as usize]);
        let (e1, e2) = (sub(b.position, a.position), sub(c.position, a.position));
        let (du1, dv1) = (b.uv[0] - a.uv[0], b.uv[1] - a.uv[1]);
        let (du2, dv2) = (c.uv[0] - a.uv[0], c.uv[1] - a.uv[1]);
        let det = du1 * dv2 - du2 * dv1;
        if det == 0.0 {
            continue;
        }
        // Weighted by position area, not by uv area.
        let face = cross(e1, e2);
        let area = dot(face, face).sqrt();
        let along_u = scale(sub(scale(e1, dv2), scale(e2, dv1)), det.signum());
        let against_v = scale(sub(scale(e1, du2), scale(e2, du1)), det.signum());
        let (Some(along_u), Some(against_v)) = (normalize(along_u), normalize(against_v)) else {
            continue;
        };
        for &i in t {
            let sum = &mut sums[i as usize];
            sum.0 = add(sum.0, scale(along_u, area));
            sum.1 = add(sum.1, scale(against_v, area));
        }
    }
    for (corner, (along_u, against_v)) in corners.iter_mut().zip(sums) {
        let sign = if dot(cross(corner.normal, along_u), against_v) < 0.0 { -1.0 } else { 1.0 };
        corner.tangent = [along_u[0], along_u[1], along_u[2], sign];
    }
}

fn bake(corners: &mut [Corner], indices: &mut [u32], transform: &Affine) {
    let normal_matrix = transform.normal_matrix();
    let mirrored = transform.determinant() < 0.0;
    for corner in corners {
        let [x, y, z, sign] = corner.tangent;
        let [x, y, z] = transform.transform_vector([x, y, z]);
        corner.position = transform.transform_point(corner.position);
        corner.normal = normal_matrix.transform_vector(corner.normal);
        corner.tangent = [x, y, z, if mirrored { -sign } else { sign }];
    }
    if mirrored {
        for t in indices.as_chunks_mut::<3>().0 {
            t.swap(1, 2);
        }
    }
}

/// Unit normal, unit tangent perpendicular to it and a handedness of exactly +1 or -1.
fn make_orthonormal(corner: &mut Corner) {
    let n = normalize(corner.normal).unwrap_or([0.0, 1.0, 0.0]);
    let [x, y, z, sign] = corner.tangent;
    let t = normalize([x, y, z])
        .map(|t| sub(t, scale(n, dot(n, t))))
        // Nearly parallel to the normal is as useless as missing.
        .filter(|t| dot(*t, *t) > 1e-8)
        .and_then(normalize)
        .unwrap_or_else(|| perpendicular(n));
    corner.normal = n;
    corner.tangent = [t[0], t[1], t[2], if sign < 0.0 { -1.0 } else { 1.0 }];
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Unit quad facing +z, image upright (v runs down).
    fn quad() -> Geometry {
        Geometry {
            name: "quad".into(),
            primitive: Primitive {
                positions: vec![[0.0, 1.0, 0.0], [0.0, 0.0, 0.0], [1.0, 0.0, 0.0], [1.0, 1.0, 0.0]],
                uvs: Some(vec![[0.0, 0.0], [0.0, 1.0], [1.0, 1.0], [1.0, 0.0]]),
                indices: vec![0, 1, 2, 0, 2, 3],
                ..Primitive::default()
            },
            bake: None, lods: Vec::new(), sphere: None,
        }
    }

    fn face_normal(corners: &[Corner], t: &[u32; 3]) -> Vec3 {
        let [a, b, c] = t.map(|i| corners[i as usize].position);
        normalize(cross(sub(b, a), sub(c, a))).unwrap()
    }

    #[test]
    fn generates_normals_and_tangents() {
        let (corners, indices) = build(&quad()).unwrap();
        assert_eq!((corners.len(), indices.len()), (4, 6), "flat corners are welded again");
        for corner in &corners {
            assert_eq!(corner.normal, [0.0, 0.0, 1.0]);
            assert_eq!(corner.tangent, [1.0, 0.0, 0.0, 1.0]);
        }
    }

    #[test]
    fn tangent_without_uvs_is_perpendicular() {
        let mut geometry = quad();
        geometry.primitive.uvs = None;
        for corner in build(&geometry).unwrap().0 {
            let [x, y, z, _] = corner.tangent;
            assert!(dot([x, y, z], corner.normal).abs() < 1e-6);
            assert!((dot([x, y, z], [x, y, z]) - 1.0).abs() < 1e-6);
        }
    }

    #[test]
    fn mirrored_bake_keeps_front_faces_and_bitangent() {
        let mut geometry = quad();
        let mut mirror = Affine::IDENTITY;
        mirror.columns[0] = [-2.0, 0.0, 0.0];
        geometry.bake = Some(mirror);
        let (corners, indices) = build(&geometry).unwrap();
        for t in indices.as_chunks::<3>().0 {
            assert_eq!(face_normal(&corners, t), [0.0, 0.0, 1.0]);
        }
        for corner in &corners {
            let [x, y, z, sign] = corner.tangent;
            assert_eq!([x, y, z], [-1.0, 0.0, 0.0]);
            assert_eq!(scale(cross(corner.normal, [x, y, z]), sign), [0.0, 1.0, 0.0]);
        }
    }

    #[test]
    fn rejects_bad_indices_and_drops_degenerates() {
        let mut geometry = quad();
        geometry.primitive.indices = vec![0, 1, 9];
        assert!(build(&geometry).is_err());
        geometry.primitive.indices = vec![0, 1, 1];
        assert!(build(&geometry).unwrap().1.is_empty());

        let mut hidden = quad();
        hidden.bake = Some(Affine { columns: [[0.0; 3]; 3], ..Affine::IDENTITY });
        assert!(build(&hidden).unwrap().1.is_empty());
    }
}
