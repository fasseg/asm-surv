//! Validates a pak against docs/pak_format.md, independently of the writer's structs.

use std::ops::Range;

use crate::error::{Context, Error, Result, ensure};
use crate::math::{Bounds, Placement, Vec3};
use crate::mesh::distance;
use crate::pak::{
    ALIGNMENT, FLAG_ALPHA_MASKED, FLAG_DOUBLE_SIDED, FLAGS_PLANT, HEADER_SIZE, INSTANCE_ARRAYS, MAGIC,
    MATERIAL_SIZE, MAX_LODS, MAX_TEXTURES, MESH_SIZE, NO_TEXTURE, TEXTURE_SIZE, VERSION,
    VERSION_EXTRA, VERTEX_SIZE, mip_chain_bytes, mip_count,
};

struct Checker<'a> {
    bytes: &'a [u8],
    vertex_count: u32,
    index_count: u32,
    mesh_count: u32,
    material_count: u32,
    texture_count: u32,
    instance_count: u32,
    vertices: usize,
    indices: usize,
    meshes: usize,
    materials: usize,
    textures: usize,
    instances: usize,
}

/// Returns a one-line summary.
pub fn check(bytes: &[u8]) -> Result<String> {
    ensure!(bytes.len() >= HEADER_SIZE, "{} bytes is too small for the header", bytes.len());
    let magic = u32_at(bytes, 0);
    ensure!(magic == MAGIC, "bad magic {magic:#010x}");
    let version = u32_at(bytes, 4);
    ensure!([VERSION, VERSION_EXTRA].contains(&version), "unsupported version {version}");
    let file_size = u64_at(bytes, 80);
    ensure!(
        file_size == bytes.len() as u64,
        "header says {file_size} bytes, file has {}",
        bytes.len()
    );
    let (extra_off, extra_size) = (u64_at(bytes, 112), u64_at(bytes, 120));
    if version == VERSION {
        ensure!(extra_off == 0 && extra_size == 0, "reserved header bytes are not zero");
    } else {
        ensure!(extra_off != 0 && extra_size != 0, "version 2 without an extra section");
    }

    let count = |i: usize| u32_at(bytes, 8 + i * 4);
    let padded_instances = u64::from(count(5)).next_multiple_of(8);
    let sections = [
        ("vertices", u64::from(count(0)) * VERTEX_SIZE as u64),
        ("indices", u64::from(count(1)) * 4),
        ("meshes", u64::from(count(2)) * MESH_SIZE as u64),
        ("materials", u64::from(count(3)) * MATERIAL_SIZE as u64),
        ("textures", u64::from(count(4)) * TEXTURE_SIZE as u64),
        ("instances", padded_instances * 4 * INSTANCE_ARRAYS as u64),
    ];
    let mut ranges = vec![("header".to_string(), 0..HEADER_SIZE)];
    for (i, (name, size)) in sections.into_iter().enumerate() {
        let range = section(bytes, u64_at(bytes, 32 + i * 8), size).context(name)?;
        ranges.push((name.to_string(), range));
    }

    ranges.push(("extra".to_string(), section(bytes, extra_off, extra_size).context("extra")?));
    ensure!(count(4) as usize <= MAX_TEXTURES, "{} textures are too many", count(4));

    let checker = Checker {
        bytes,
        vertex_count: count(0),
        index_count: count(1),
        mesh_count: count(2),
        material_count: count(3),
        texture_count: count(4),
        instance_count: count(5),
        vertices: ranges[1].1.start,
        indices: ranges[2].1.start,
        meshes: ranges[3].1.start,
        materials: ranges[4].1.start,
        textures: ranges[5].1.start,
        instances: ranges[6].1.start,
    };
    checker.check_vertices()?;
    for i in 0..checker.texture_count {
        let range = checker.check_texture(i).context(format!("texture {i}"))?;
        ranges.push((format!("texture {i} data"), range));
    }
    check_overlap(ranges)?;
    for i in 0..checker.material_count {
        checker.check_material(i).context(format!("material {i}"))?;
    }
    let mut lods = 0;
    for i in 0..checker.mesh_count {
        lods += checker.check_mesh(i).context(format!("mesh {i}"))?;
    }
    let triangles = checker.check_instances()?;

    let extra = if extra_size > 0 { format!("{extra_size} bytes extra, ") } else { String::new() };
    Ok(format!(
        "{} vertices, {} indices, {} meshes ({lods} LODs), {} materials, {} textures, \
         {} instances ({triangles} triangles at LOD 0), {extra}{:.1} MiB",
        checker.vertex_count,
        checker.index_count,
        checker.mesh_count,
        checker.material_count,
        checker.texture_count,
        checker.instance_count,
        bytes.len() as f64 / (1024.0 * 1024.0),
    ))
}

fn u32_at(bytes: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(std::array::from_fn(|i| bytes[at + i]))
}

fn u64_at(bytes: &[u8], at: usize) -> u64 {
    u64::from_le_bytes(std::array::from_fn(|i| bytes[at + i]))
}

fn section(bytes: &[u8], offset: u64, size: u64) -> Result<Range<usize>> {
    ensure!(offset.is_multiple_of(ALIGNMENT as u64), "offset {offset} is not 64-byte aligned");
    let end = offset.checked_add(size).filter(|&end| end <= bytes.len() as u64);
    let end = end.ok_or_else(|| {
        Error::new(format!("{size} bytes at {offset} exceed the file ({} bytes)", bytes.len()))
    })?;
    Ok(offset as usize..end as usize)
}

fn check_overlap(mut ranges: Vec<(String, Range<usize>)>) -> Result<()> {
    ranges.retain(|(_, range)| !range.is_empty());
    ranges.sort_by_key(|(_, range)| range.start);
    for pair in ranges.windows(2) {
        ensure!(pair[0].1.end <= pair[1].1.start, "{} overlaps {}", pair[0].0, pair[1].0);
    }
    Ok(())
}

impl Checker<'_> {
    fn u32(&self, at: usize) -> u32 {
        u32_at(self.bytes, at)
    }

    fn f32(&self, at: usize) -> f32 {
        f32::from_bits(self.u32(at))
    }

    fn f32s<const N: usize>(&self, at: usize) -> [f32; N] {
        std::array::from_fn(|i| self.f32(at + i * 4))
    }

    fn position(&self, vertex: u32) -> Vec3 {
        self.f32s(self.vertices + vertex as usize * VERTEX_SIZE)
    }

    fn check_vertices(&self) -> Result<()> {
        for i in 0..self.vertex_count {
            let at = self.vertices + i as usize * VERTEX_SIZE;
            let finite =
                self.position(i).iter().chain(&self.f32s::<2>(at + 16)).all(|v| v.is_finite());
            ensure!(finite, "vertex {i}: position or uv is not finite");
            let handedness = self.f32(at + 28);
            ensure!(handedness.abs() == 1.0, "vertex {i}: tangent handedness is {handedness}");
        }
        Ok(())
    }

    fn check_texture(&self, index: u32) -> Result<Range<usize>> {
        let at = self.textures + index as usize * TEXTURE_SIZE;
        let [width, height, mips, format] = std::array::from_fn(|i| self.u32(at + i * 4));
        let sides = 1..=1 << 16;
        ensure!(sides.contains(&width) && sides.contains(&height), "bad size {width}x{height}");
        let expected = mip_count(width, height);
        ensure!(mips == expected, "{mips} mips, a {width}x{height} chain has {expected}");
        ensure!([141, 145, 146].contains(&format), "unknown format {format}");
        let size = u64_at(self.bytes, at + 24);
        let expected = mip_chain_bytes(width, height) as u64;
        ensure!(size == expected, "data size is {size}, expected {expected}");
        section(self.bytes, u64_at(self.bytes, at + 16), size)
    }

    fn check_material(&self, index: u32) -> Result<()> {
        let at = self.materials + index as usize * MATERIAL_SIZE;
        let factors: [f32; 11] = self.f32s(at);
        ensure!(factors.iter().all(|v| v.is_finite()), "a factor is not finite");
        let (cutoff, flags) = (factors[10], self.u32(at + 44));
        ensure!(flags & !(FLAG_DOUBLE_SIDED | FLAG_ALPHA_MASKED | FLAGS_PLANT) == 0, "unknown flags {flags:#x}");
        ensure!(cutoff >= 0.0, "negative alpha cutoff");
        let masked = flags & FLAG_ALPHA_MASKED != 0;
        ensure!(masked == (cutoff > 0.0), "alpha mask flag contradicts cutoff {cutoff}");

        let slots =
            [("base colour", 146), ("metallic-roughness", 145), ("normal", 141), ("emissive", 146)];
        for (i, (name, format)) in slots.into_iter().enumerate() {
            let texture = self.u32(at + 48 + i * 4);
            if texture == NO_TEXTURE {
                continue;
            }
            ensure!(texture < self.texture_count, "{name} texture {texture} does not exist");
            let found = self.u32(self.textures + texture as usize * TEXTURE_SIZE + 12);
            ensure!(found == format, "{name} texture has format {found}, expected {format}");
        }
        Ok(())
    }

    /// (first index, index count, error)
    fn lod(&self, mesh: u32, lod: usize) -> (u32, u32, f32) {
        let at = self.meshes + mesh as usize * MESH_SIZE + 32 + lod * 16;
        (self.u32(at), self.u32(at + 4), self.f32(at + 8))
    }

    /// Vertices the LOD uses, as absolute numbers. Only valid after `check_mesh`.
    fn lod_vertices(&self, mesh: u32, lod: usize) -> impl Iterator<Item = u32> {
        let vertex_offset = self.u32(self.meshes + mesh as usize * MESH_SIZE + 16);
        let (first, count, _) = self.lod(mesh, lod);
        (first..first + count).map(move |i| vertex_offset + self.u32(self.indices + i as usize * 4))
    }

    /// Returns the number of LODs.
    fn check_mesh(&self, index: u32) -> Result<usize> {
        let at = self.meshes + index as usize * MESH_SIZE;
        let [x, y, z, radius]: [f32; 4] = self.f32s(at);
        ensure!([x, y, z, radius].iter().all(|v| v.is_finite()), "sphere is not finite");
        let vertex_offset = self.u32(at + 16);
        let material = self.u32(at + 20);
        ensure!(material < self.material_count, "material {material} does not exist");
        let lods = self.u32(at + 24) as usize;
        ensure!((1..=MAX_LODS).contains(&lods), "{lods} LODs");
        ensure!(self.u32(at + 28) == 0, "reserved field is not zero");

        let mut previous_error = 0.0;
        for lod in 0..MAX_LODS {
            let (first, count, error) = self.lod(index, lod);
            ensure!(
                self.u32(at + 32 + lod * 16 + 12) == 0,
                "LOD {lod}: reserved field is not zero"
            );
            if lod >= lods {
                let last = self.lod(index, lods - 1);
                ensure!((first, count, error) == last, "unused LOD {lod} does not repeat the last");
                continue;
            }
            let end = u64::from(first) + u64::from(count);
            ensure!(end <= u64::from(self.index_count), "LOD {lod}: indices out of bounds");
            ensure!(count.is_multiple_of(3), "LOD {lod}: {count} indices");
            ensure!(lod > 0 || error == 0.0, "LOD 0 has error {error}");
            ensure!(
                error.is_finite() && error >= previous_error,
                "LOD {lod}: error {error} is below the previous {previous_error}"
            );
            previous_error = error;

            for i in first..first + count {
                let vertex = self.u32(self.indices + i as usize * 4);
                let absolute = vertex_offset.checked_add(vertex).filter(|&v| v < self.vertex_count);
                let absolute = absolute.ok_or_else(|| {
                    Error::new(format!("LOD {lod}: vertex {vertex} is out of range"))
                })?;
                ensure!(
                    distance([x, y, z], self.position(absolute)) <= f64::from(radius),
                    "vertex {vertex} is outside the bounding sphere"
                );
            }
        }
        Ok(lods)
    }

    /// Returns the number of triangles drawn at full detail.
    fn check_instances(&self) -> Result<u64> {
        let stride = (self.instance_count as usize).next_multiple_of(8) * 4;
        let field = |array: usize, i: usize| self.instances + array * stride + i * 4;
        for array in 0..INSTANCE_ARRAYS {
            for i in self.instance_count as usize..stride / 4 {
                ensure!(self.u32(field(array, i)) == 0, "instance padding is not zero");
            }
        }

        let mut bounds = Bounds::EMPTY;
        let mut triangles = 0;
        for i in 0..self.instance_count as usize {
            let v: [f32; 8] = std::array::from_fn(|array| self.f32(field(array, i)));
            ensure!(v.iter().all(|v| v.is_finite()), "instance {i}: transform is not finite");
            let length = v[3..7].iter().map(|v| f64::from(*v).powi(2)).sum::<f64>().sqrt();
            ensure!((length - 1.0).abs() < 1e-5, "instance {i}: quaternion length is {length}");
            ensure!(v[7] > 0.0, "instance {i}: scale is {}", v[7]);
            let mesh = self.u32(field(8, i));
            ensure!(mesh < self.mesh_count, "instance {i}: mesh {mesh} does not exist");

            let placement = Placement {
                translation: [v[0], v[1], v[2]],
                rotation: [v[3], v[4], v[5], v[6]],
                scale: v[7],
            };
            triangles += u64::from(self.lod(mesh, 0).1 / 3);
            for vertex in self.lod_vertices(mesh, 0) {
                bounds.include(placement.transform_point(self.position(vertex)));
            }
        }

        let (min, max): (Vec3, Vec3) = (self.f32s(88), self.f32s(100));
        ensure!(min.iter().chain(&max).all(|v| v.is_finite()), "scene bounds are not finite");
        for axis in 0..3 {
            // Other tools may round differently.
            let slack = (max[axis] - min[axis]).abs() * 1e-4 + 1e-5;
            ensure!(
                self.instance_count == 0
                    || (min[axis] <= bounds.min[axis] + slack
                        && max[axis] >= bounds.max[axis] - slack),
                "scene bounds do not contain the scene"
            );
        }
        Ok(triangles)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn cooked() -> Vec<u8> {
        crate::cook::cook(&crate::procedural::scene()).unwrap().to_bytes()
    }

    #[test]
    fn procedural_scene_passes_and_is_deterministic() {
        let bytes = cooked();
        let summary = check(&bytes).unwrap();
        assert!(summary.contains("instances"), "{summary}");
        assert!(bytes == cooked(), "two cooks differ");
    }

    #[test]
    fn corruption_is_detected() {
        let good = cooked();
        let offset = |field: usize| u64_at(&good, field) as usize;
        let (vertices, indices, meshes) = (offset(32), offset(40), offset(48));
        let (materials, textures, instances) = (offset(56), offset(64), offset(72));
        let stride = (u32_at(&good, 28) as usize).next_multiple_of(8) * 4;
        let nan = f32::NAN.to_bits();
        let cases = [
            (0, 0, "magic"),
            (4, 3, "version"),
            (32, 129, "aligned"),
            (40, 0xffff_ffc0, "exceed"),
            (80, 1, "header says"),
            (88, 0, "scene bounds"),
            (vertices, nan, "finite"),
            (vertices + 28, 0, "handedness"),
            (indices, u32::MAX, "out of range"),
            (meshes + 12, 0, "outside the bounding sphere"),
            (meshes + 20, 999, "material 999"),
            (meshes + 24, 5, "5 LODs"),
            (materials + 44, 64, "unknown flags"),
            (materials + 48, 999, "texture 999"),
            (textures + 8, 1, "1 mips"),
            (textures + 16, 0, "overlaps"),
            (instances + 6 * stride, 0, "quaternion"),
            (instances + 7 * stride, 0, "scale"),
            (instances + 8 * stride, 999, "mesh 999"),
        ];
        for (at, value, expected) in cases {
            let mut bad = good.clone();
            bad[at..at + 4].copy_from_slice(&u32::to_le_bytes(value));
            let error = check(&bad).expect_err(expected).to_string();
            assert!(error.contains(expected), "expected '{expected}', got '{error}'");
        }
        assert!(check(&good[..good.len() - 1]).is_err());
        assert!(check(&good[..50]).is_err());
    }
}
