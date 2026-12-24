//! The on-disk format, see docs/pak_format.md.

use crate::math::{Bounds, Placement, Vec3};
use crate::scene::{Material, Role};

pub const MAGIC: u32 = 0x4B41_5045;
/// Written when there is no application blob.
pub const VERSION: u32 = 1;
/// Written when there is one.
pub const VERSION_EXTRA: u32 = 2;
/// Engine limit.
pub const MAX_TEXTURES: usize = 4096;
pub const HEADER_SIZE: usize = 128;
pub const VERTEX_SIZE: usize = 32;
pub const MESH_SIZE: usize = 96;
pub const MATERIAL_SIZE: usize = 64;
pub const TEXTURE_SIZE: usize = 32;
pub const INSTANCE_ARRAYS: usize = 9;
pub const ALIGNMENT: usize = 64;
pub const MAX_LODS: usize = 4;
pub const NO_TEXTURE: u32 = u32::MAX;
pub const FLAG_DOUBLE_SIDED: u32 = 1;
pub const FLAG_ALPHA_MASKED: u32 = 2;
/// Sways with the wind as a whole.
pub const FLAG_PLANT: u32 = 4;
/// Leaf cards: the whole part of u is the shade inside the crown in eighths, that of v the wind phase.
pub const FLAG_CARD: u32 = 8;
/// Upright quads for eight directions, of which the one facing the viewer is drawn.
pub const FLAG_IMPOSTOR: u32 = 16;
pub const FLAG_OCCLUSION_IN_RED: u32 = 32;
pub const FLAG_PAINT: u32 = 64;
pub const FLAG_METAL_EDGE: u32 = 128;
// Bits 8 to 31 are the paint's two colours.
/// Skin, lit as such. Only without `FLAG_PAINT`, whose colours have this bit.
pub const FLAG_SKIN: u32 = 256;
pub const BLOCK_BYTES: usize = 16;

/// 32 bytes without padding, so it can be welded bytewise.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Vertex {
    pub position: Vec3,
    pub normal: [i16; 2],
    pub uv: [f32; 2],
    pub tangent: [i16; 2],
    pub handedness: f32,
}

#[derive(Clone, Copy, Debug)]
pub struct Lod {
    pub first_index: u32,
    pub index_count: u32,
    pub error: f32,
}

#[derive(Clone, Debug)]
pub struct Mesh {
    pub sphere: [f32; 4],
    pub vertex_offset: u32,
    pub material: u32,
    /// 1 to `MAX_LODS` entries.
    pub lods: Vec<Lod>,
}

#[derive(Clone, Debug)]
pub struct Texture {
    pub width: u32,
    pub height: u32,
    pub mip_count: u32,
    pub format: u32,
    pub data: Vec<u8>,
}

#[derive(Clone, Copy, Debug)]
pub struct Instance {
    pub placement: Placement,
    pub mesh: u32,
}

#[derive(Debug)]
pub struct Pak {
    pub vertices: Vec<Vertex>,
    pub indices: Vec<u32>,
    pub meshes: Vec<Mesh>,
    pub materials: Vec<Material>,
    pub textures: Vec<Texture>,
    pub instances: Vec<Instance>,
    pub bounds: Bounds,
    /// Opaque application data, may be empty.
    pub extra: Vec<u8>,
}

pub fn vk_format(role: Role) -> u32 {
    match role {
        Role::Color => 146,
        Role::MetallicRoughness => 145,
        Role::Normal => 141,
    }
}

pub fn encode_octahedral(n: Vec3) -> [i16; 2] {
    let sum = n[0].abs() + n[1].abs() + n[2].abs();
    let mut p = [n[0] / sum, n[1] / sum];
    if n[2] < 0.0 {
        let sign = |v: f32| if v >= 0.0 { 1.0 } else { -1.0 };
        p = [(1.0 - p[1].abs()) * sign(p[0]), (1.0 - p[0].abs()) * sign(p[1])];
    }
    p.map(|v| (v.clamp(-1.0, 1.0) * 32767.0).round() as i16)
}

pub fn decode_octahedral(p: [i16; 2]) -> Vec3 {
    let [x, y] = p.map(|v| f32::from(v) / 32767.0);
    let z = 1.0 - x.abs() - y.abs();
    let fold = (-z).max(0.0);
    let unfold = |v: f32| if v >= 0.0 { v - fold } else { v + fold };
    crate::math::normalize([unfold(x), unfold(y), z]).unwrap_or([0.0, 0.0, 1.0])
}

/// Mips down to and including 1x1.
pub fn mip_count(width: u32, height: u32) -> u32 {
    width.max(height).ilog2() + 1
}

pub fn mip_size(width: u32, height: u32, level: u32) -> (u32, u32) {
    ((width >> level).max(1), (height >> level).max(1))
}

/// Bytes of the full, unpadded block-compressed mip chain.
pub fn mip_chain_bytes(width: u32, height: u32) -> usize {
    (0..mip_count(width, height))
        .map(|level| {
            let (w, h) = mip_size(width, height, level);
            w.div_ceil(4) as usize * h.div_ceil(4) as usize * BLOCK_BYTES
        })
        .sum()
}

#[derive(Default)]
struct Writer(Vec<u8>);

impl Writer {
    fn u32(&mut self, v: u32) {
        self.0.extend(v.to_le_bytes());
    }

    fn u64(&mut self, v: usize) {
        self.0.extend((v as u64).to_le_bytes());
    }

    fn i16s(&mut self, v: &[i16]) {
        self.0.extend(v.iter().flat_map(|v| v.to_le_bytes()));
    }

    fn f32s(&mut self, v: &[f32]) {
        self.0.extend(v.iter().flat_map(|v| v.to_le_bytes()));
    }

    fn zeros(&mut self, count: usize) {
        self.0.resize(self.0.len() + count, 0);
    }

    /// Pads to the section alignment and returns the offset.
    fn align(&mut self) -> usize {
        self.0.resize(self.0.len().next_multiple_of(ALIGNMENT), 0);
        self.0.len()
    }

    fn patch(&mut self, at: usize, bytes: &[u8]) {
        self.0[at..at + bytes.len()].copy_from_slice(bytes);
    }
}

impl Pak {
    /// Counts must fit u32; the cooker checks that while merging meshes.
    pub fn to_bytes(&self) -> Vec<u8> {
        let mut w = Writer::default();
        w.zeros(HEADER_SIZE);

        let vertices_off = w.align();
        for v in &self.vertices {
            w.f32s(&v.position);
            w.i16s(&v.normal);
            w.f32s(&v.uv);
            w.i16s(&v.tangent);
            w.f32s(&[v.handedness]);
        }
        let indices_off = w.align();
        for &i in &self.indices {
            w.u32(i);
        }
        let meshes_off = w.align();
        for mesh in &self.meshes {
            write_mesh(&mut w, mesh);
        }
        let materials_off = w.align();
        for material in &self.materials {
            write_material(&mut w, material);
        }
        let textures_off = w.align();
        w.zeros(self.textures.len() * TEXTURE_SIZE);
        let instances_off = w.align();
        write_instances(&mut w, &self.instances);

        for (i, texture) in self.textures.iter().enumerate() {
            let data_off = w.align();
            w.0.extend(&texture.data);
            let mut entry = Writer::default();
            for v in [texture.width, texture.height, texture.mip_count, texture.format] {
                entry.u32(v);
            }
            entry.u64(data_off);
            entry.u64(texture.data.len());
            w.patch(textures_off + i * TEXTURE_SIZE, &entry.0);
        }

        let mut extra_off = 0;
        if !self.extra.is_empty() {
            extra_off = w.align();
            w.0.extend(&self.extra);
        }

        let mut header = Writer::default();
        header.u32(MAGIC);
        header.u32(if self.extra.is_empty() { VERSION } else { VERSION_EXTRA });
        for count in [
            self.vertices.len(),
            self.indices.len(),
            self.meshes.len(),
            self.materials.len(),
            self.textures.len(),
            self.instances.len(),
        ] {
            header.u32(count as u32);
        }
        for offset in
            [vertices_off, indices_off, meshes_off, materials_off, textures_off, instances_off]
        {
            header.u64(offset);
        }
        header.u64(w.0.len());
        header.f32s(&self.bounds.min);
        header.f32s(&self.bounds.max);
        header.u64(extra_off);
        header.u64(self.extra.len());
        w.patch(0, &header.0);
        w.0
    }
}

fn write_mesh(w: &mut Writer, mesh: &Mesh) {
    w.f32s(&mesh.sphere);
    w.u32(mesh.vertex_offset);
    w.u32(mesh.material);
    w.u32(mesh.lods.len() as u32);
    w.u32(0);
    for i in 0..MAX_LODS {
        let lod = &mesh.lods[i.min(mesh.lods.len() - 1)];
        w.u32(lod.first_index);
        w.u32(lod.index_count);
        w.f32s(&[lod.error]);
        w.u32(0);
    }
}

fn write_material(w: &mut Writer, m: &Material) {
    let mut flags = m.plant;
    if m.double_sided {
        flags |= FLAG_DOUBLE_SIDED;
    }
    if m.alpha_cutoff > 0.0 {
        flags |= FLAG_ALPHA_MASKED;
    }
    if m.occlusion_in_red {
        flags |= FLAG_OCCLUSION_IN_RED;
    }
    if let Some(p) = m.paint {
        // 4 bits per channel of the square root
        let pack = |c: Vec3| c.iter().rev().fold(0, |all, v| all << 4 | (v.clamp(0.0, 1.0).sqrt() * 15.0).round() as u32);
        flags = flags & !FLAG_SKIN | FLAG_PAINT | pack(p.edge) << 8 | pack(p.dirt) << 20;
        if p.edge_is_metal {
            flags |= FLAG_METAL_EDGE;
        }
    }
    w.f32s(&m.base_color);
    w.f32s(&m.emissive);
    w.f32s(&[m.metallic, m.roughness, m.normal_scale, m.alpha_cutoff]);
    w.u32(flags);
    for texture in
        [m.base_color_texture, m.metallic_roughness_texture, m.normal_texture, m.emissive_texture]
    {
        w.u32(texture.unwrap_or(NO_TEXTURE));
    }
}

fn write_instances(w: &mut Writer, instances: &[Instance]) {
    let padding = instances.len().next_multiple_of(8) - instances.len();
    let mut array = |value: &dyn Fn(&Instance) -> f32| {
        w.f32s(&instances.iter().map(value).collect::<Vec<_>>());
        w.zeros(padding * 4);
    };
    for axis in 0..3 {
        array(&|i| i.placement.translation[axis]);
    }
    for axis in 0..4 {
        array(&|i| i.placement.rotation[axis]);
    }
    array(&|i| i.placement.scale);
    for instance in instances {
        w.u32(instance.mesh);
    }
    w.zeros(padding * 4);
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::math::{dot, normalize};

    #[test]
    fn octahedral_axes() {
        assert_eq!(encode_octahedral([0.0, 0.0, 1.0]), [0, 0]);
        assert_eq!(encode_octahedral([1.0, 0.0, 0.0]), [32767, 0]);
        assert_eq!(encode_octahedral([0.0, -1.0, 0.0]), [0, -32767]);
        assert_eq!(encode_octahedral([0.0, 0.0, -1.0]), [32767, 32767]);
    }

    #[test]
    fn octahedral_round_trip() {
        for x in -5..=5 {
            for y in -5..=5 {
                for z in -5..=5 {
                    let Some(n) = normalize([x as f32, y as f32, z as f32]) else { continue };
                    let back = decode_octahedral(encode_octahedral(n));
                    assert!(dot(n, back) > 0.999_999, "{n:?} -> {back:?}");
                }
            }
        }
    }

    #[test]
    fn mip_sizes() {
        assert_eq!(mip_count(1, 1), 1);
        assert_eq!(mip_count(1024, 1024), 11);
        assert_eq!(mip_count(1025, 3), 11);
        assert_eq!(mip_size(13, 5, 1), (6, 2));
        assert_eq!(mip_size(13, 5, 3), (1, 1));
        // 13x5, 6x2, 3x1, 1x1 -> 4*2 + 2*1 + 1 + 1 blocks
        assert_eq!(mip_chain_bytes(13, 5), 12 * 16);
    }
}
