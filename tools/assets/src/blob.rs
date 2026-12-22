//! The application blob, see assets/FORMAT.md. All records consist of 4 byte fields.

use glam::{Mat4, Vec3};

pub const MAGIC: u32 = u32::from_le_bytes(*b"SURV");
pub const VERSION: u32 = 1;
pub const NONE: u32 = u32::MAX;
/// Tables start on this boundary.
const ALIGN: usize = 16;

#[derive(Default)]
pub struct Table {
    pub bytes: Vec<u8>,
    pub count: u32,
}

impl Table {
    pub fn name(&mut self, name: &str, size: usize) {
        assert!(name.len() < size && name.is_ascii(), "name '{name}' does not fit");
        self.bytes.extend(name.as_bytes());
        self.bytes.resize(self.bytes.len() + size - name.len(), 0);
    }

    pub fn u32(&mut self, v: u32) {
        self.bytes.extend(v.to_le_bytes());
    }

    pub fn i32(&mut self, v: i32) {
        self.bytes.extend(v.to_le_bytes());
    }

    pub fn f32s(&mut self, v: &[f32]) {
        self.bytes.extend(v.iter().flat_map(|v| v.to_le_bytes()));
    }

    pub fn vec3(&mut self, v: Vec3) {
        self.f32s(&v.to_array());
    }

    /// The first three rows.
    pub fn matrix(&mut self, m: Mat4) {
        self.f32s(&m.transpose().to_cols_array()[..12]);
    }

    pub fn end(&mut self) {
        self.count += 1;
    }
}

/// Tables in header order.
#[derive(Default)]
pub struct Blob {
    pub models: Table,
    pub parts: Table,
    pub skeletons: Table,
    pub clips: Table,
    pub bones: Table,
    pub keys: Table,
    pub skin: Table,
    pub ground: Table,
    pub fonts: Table,
    pub glyphs: Table,
    pub noise_texture: u32,
    pub grass_texture: u32,
    pub grass_normal_texture: u32,
    pub leaf_texture: u32,
}

impl Blob {
    pub fn to_bytes(&self) -> Vec<u8> {
        let tables = [
            &self.models, &self.parts, &self.skeletons, &self.clips, &self.bones, &self.keys,
            &self.skin, &self.ground, &self.fonts, &self.glyphs,
        ];
        let header_words = 2 + tables.len() * 2 + 4;
        let mut head = Table::default();
        head.u32(MAGIC);
        head.u32(VERSION);
        tables.iter().for_each(|t| head.u32(t.count));
        let mut body = Vec::new();
        let start = (header_words * 4).next_multiple_of(ALIGN);
        for t in tables {
            head.u32((start + body.len()) as u32);
            body.extend(&t.bytes);
            body.resize(body.len().next_multiple_of(ALIGN), 0);
        }
        for t in [self.noise_texture, self.grass_texture, self.grass_normal_texture, self.leaf_texture] {
            head.u32(t);
        }
        head.bytes.resize(start, 0);
        head.bytes.extend(body);
        head.bytes
    }
}
