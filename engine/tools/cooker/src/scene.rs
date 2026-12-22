//! The uncooked scene both front ends (glTF, procedural) produce.

use crate::math::{Affine, Placement, Vec3};

/// Up to four bones per vertex, weights sum to 255. All zero for rigid geometry.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Skin {
    pub bones: [u8; 4],
    pub weights: [u8; 4],
}

/// Indexed triangles. Missing attributes are generated during cooking.
#[derive(Clone, Debug, Default)]
pub struct Primitive {
    pub positions: Vec<Vec3>,
    pub normals: Option<Vec<Vec3>>,
    pub uvs: Option<Vec<[f32; 2]>>,
    pub tangents: Option<Vec<[f32; 4]>>,
    /// Not part of the pak vertices, returned next to them in the same order.
    pub skin: Option<Vec<Skin>>,
    /// Occlusion, dirt and edge wear per vertex, 0 to 1 each. Shown by materials with `paint`.
    pub paint: Option<Vec<[f32; 3]>>,
    pub indices: Vec<u32>,
}

#[derive(Clone, Debug)]
pub struct Geometry {
    /// For messages only.
    pub name: String,
    pub primitive: Primitive,
    /// Transform applied to the vertices, for placements an instance can't express.
    pub bake: Option<Affine>,
    /// Coarser levels made by hand with their errors, instead of generated ones. May be empty
    /// primitives, which draw nothing. `bake` does not apply to them.
    pub lods: Vec<(Primitive, f32)>,
    /// Bounding sphere shared by meshes that must change level at the same distance.
    pub sphere: Option<[f32; 4]>,
}

#[derive(Clone, Copy, Debug)]
pub struct Mesh {
    pub geometry: usize,
    pub material: u32,
}

#[derive(Clone, Debug)]
pub struct Material {
    pub base_color: [f32; 4],
    pub emissive: Vec3,
    pub metallic: f32,
    pub roughness: f32,
    pub normal_scale: f32,
    /// 0 means opaque.
    pub alpha_cutoff: f32,
    pub double_sided: bool,
    /// How ENG_FX moves and lights plants, `pak::FLAG_*` from FLAG_PLANT on.
    pub plant: u32,
    pub base_color_texture: Option<u32>,
    pub metallic_roughness_texture: Option<u32>,
    pub normal_texture: Option<u32>,
    pub emissive_texture: Option<u32>,
    /// The red channel of the metallic-roughness texture is ambient occlusion.
    pub occlusion_in_red: bool,
    pub paint: Option<Paint>,
}

/// Colours the vertex paint blends to, linear.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Paint {
    pub edge: Vec3,
    pub edge_is_metal: bool,
    pub dirt: Vec3,
}

impl Default for Material {
    /// The glTF default material.
    fn default() -> Self {
        Self {
            base_color: [1.0; 4],
            emissive: [0.0; 3],
            metallic: 1.0,
            roughness: 1.0,
            normal_scale: 1.0,
            alpha_cutoff: 0.0,
            double_sided: false,
            plant: 0,
            base_color_texture: None,
            metallic_roughness_texture: None,
            normal_texture: None,
            emissive_texture: None,
            occlusion_in_red: false,
            paint: None,
        }
    }
}

/// Tightly packed RGBA8.
#[derive(Clone, Debug)]
pub struct Image {
    pub width: u32,
    pub height: u32,
    pub pixels: Vec<u8>,
}

/// How a texture is used decides its filtering and block format.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Role {
    /// Base colour or emissive, sRGB encoded.
    Color,
    MetallicRoughness,
    Normal,
}

#[derive(Clone, Copy, Debug)]
pub struct Texture {
    pub image: usize,
    pub role: Role,
}

#[derive(Clone, Copy, Debug)]
pub struct Instance {
    pub mesh: usize,
    pub placement: Placement,
}

#[derive(Clone, Debug, Default)]
pub struct Scene {
    pub geometries: Vec<Geometry>,
    pub meshes: Vec<Mesh>,
    pub materials: Vec<Material>,
    pub images: Vec<Image>,
    pub textures: Vec<Texture>,
    pub instances: Vec<Instance>,
}
