//! Built-in demo scene: a colonnade with a row of material samples.
//! Laid out for a camera at (0, 3, 14) looking down -z.

use std::f32::consts::{PI, TAU};

use crate::math::{Placement, Vec3, add, cross, scale, sub};
use crate::scene::{Geometry, Image, Instance, Material, Mesh, Primitive, Role, Scene, Texture};

const GROUND_SIZE: f32 = 40.0;
/// World units one repeat of the checker texture covers.
const CHECKER_REPEAT: f32 = 8.0;

pub fn scene() -> Scene {
    let mut b = Builder::default();

    let ground = b.geometry("ground", ground());
    let cube = b.geometry("cube", cube());
    let sphere = b.geometry("sphere", sphere());
    let torus = b.geometry("torus", torus());
    let column = b.geometry("column", column());
    let panel = b.geometry("panel", panel());

    let checker = b.texture(checker_image(), Role::Color);
    let tile_roughness = b.texture(tile_roughness_image(), Role::MetallicRoughness);
    let bricks = b.texture(brick_image(), Role::Color);
    let brick_normals = b.texture(brick_normal_image(), Role::Normal);
    let grid = b.texture(grid_image(), Role::Color);

    let floor = b.material(Material {
        base_color_texture: Some(checker),
        metallic_roughness_texture: Some(tile_roughness),
        metallic: 0.0,
        ..Material::default()
    });
    let stone = b.material(dielectric([0.72, 0.68, 0.60], 0.85));
    let red = b.material(dielectric([0.60, 0.05, 0.04], 0.35));
    let blue = b.material(dielectric([0.04, 0.14, 0.50], 0.55));
    let gold = b.material(metal([1.0, 0.77, 0.34], 0.2));
    let steel = b.material(metal([0.56, 0.57, 0.58], 0.4));
    let copper = b.material(metal([0.95, 0.64, 0.54], 0.3));
    let glow =
        b.material(Material { emissive: [6.0, 3.0, 0.9], ..dielectric([0.1, 0.05, 0.02], 1.0) });
    let brick = b.material(Material {
        base_color_texture: Some(bricks),
        normal_texture: Some(brick_normals),
        ..dielectric([1.0; 3], 0.8)
    });
    let mesh_grid = b.material(Material {
        base_color_texture: Some(grid),
        alpha_cutoff: 0.5,
        double_sided: true,
        ..metal([1.0; 3], 0.5)
    });

    let ground = b.mesh(ground, floor);
    let stone_column = b.mesh(column, stone);
    let stone_cube = b.mesh(cube, stone);
    let brick_cube = b.mesh(cube, brick);
    let red_cube = b.mesh(cube, red);
    let grid_panel = b.mesh(panel, mesh_grid);
    let glow_sphere = b.mesh(sphere, glow);
    let copper_torus = b.mesh(torus, copper);

    b.place(ground, [0.0; 3], 0.0, 1.0);

    // Two rows of columns with capstones.
    for row in 0..7 {
        let z = 8.0 - 4.0 * row as f32;
        for x in [-6.0, 6.0] {
            b.place(stone_column, [x, 0.0, z], 0.0, 1.0);
            b.place(stone_cube, [x, 5.6, z], 0.0, 1.2);
        }
    }

    // Material samples on brick pedestals, three per row.
    let samples = [
        [b.mesh(sphere, gold), b.mesh(sphere, red), b.mesh(sphere, steel)],
        [b.mesh(torus, blue), b.mesh(sphere, copper), copper_torus],
        [b.mesh(sphere, blue), b.mesh(torus, gold), b.mesh(sphere, brick)],
    ];
    for (row, meshes) in samples.into_iter().enumerate() {
        let z = 5.0 - 5.0 * row as f32;
        for (mesh, x) in meshes.into_iter().zip([-3.0, 0.0, 3.0]) {
            b.place(brick_cube, [x, 0.6, z], 0.0, 1.2);
            let position = [x, 1.95, z];
            if b.scene.meshes[mesh].geometry == torus {
                // Standing on its rim.
                b.place_rotated(mesh, position, [1.0, 0.0, 0.0], PI / 2.0, 0.75);
            } else {
                b.place(mesh, position, 0.4 * x, 0.75);
            }
        }
    }

    // A small sun inside three rings closes the view.
    let sun = [0.0, 5.0, -14.0];
    b.place(glow_sphere, sun, 0.0, 1.4);
    b.place_rotated(copper_torus, sun, [0.6, 0.0, 0.8], 1.1, 2.2);
    b.place_rotated(copper_torus, sun, [0.0, 0.0, 1.0], 0.9, 2.9);
    b.place_rotated(copper_torus, sun, [1.0, 0.0, 0.0], 1.4, 3.6);

    // Grids between the columns.
    for z in [6.0, -2.0, -10.0] {
        for x in [-6.0, 6.0] {
            b.place(grid_panel, [x, 0.0, z], PI / 2.0, 3.0);
        }
    }

    // Loose cubes outside, small lamps along the aisle.
    for (i, x) in [-14.0, 12.5, -10.5, 15.0, -16.0, 10.5].into_iter().enumerate() {
        let size = 1.0 + 0.35 * i as f32;
        b.place(red_cube, [x, size * 0.5, 3.0 - 3.5 * i as f32], 0.7 * i as f32, size);
    }
    for z in [2.0, -6.0] {
        for x in [-4.8, 4.8] {
            b.place(glow_sphere, [x, 0.25, z], 0.0, 0.25);
        }
    }
    b.scene
}

fn dielectric([r, g, b]: Vec3, roughness: f32) -> Material {
    Material { base_color: [r, g, b, 1.0], metallic: 0.0, roughness, ..Material::default() }
}

fn metal(color: Vec3, roughness: f32) -> Material {
    Material { metallic: 1.0, ..dielectric(color, roughness) }
}

#[derive(Default)]
struct Builder {
    scene: Scene,
}

impl Builder {
    fn geometry(&mut self, name: &str, primitive: Primitive) -> usize {
        self.scene.geometries.push(Geometry { name: name.into(), primitive, bake: None, lods: Vec::new(), sphere: None });
        self.scene.geometries.len() - 1
    }

    fn texture(&mut self, image: Image, role: Role) -> u32 {
        self.scene.images.push(image);
        self.scene.textures.push(Texture { image: self.scene.images.len() - 1, role });
        self.scene.textures.len() as u32 - 1
    }

    fn material(&mut self, material: Material) -> u32 {
        self.scene.materials.push(material);
        self.scene.materials.len() as u32 - 1
    }

    fn mesh(&mut self, geometry: usize, material: u32) -> usize {
        self.scene.meshes.push(Mesh { geometry, material });
        self.scene.meshes.len() - 1
    }

    /// Rotated by `yaw` around y.
    fn place(&mut self, mesh: usize, position: Vec3, yaw: f32, size: f32) {
        self.place_rotated(mesh, position, [0.0, 1.0, 0.0], yaw, size);
    }

    /// `axis` must be unit length.
    fn place_rotated(&mut self, mesh: usize, position: Vec3, axis: Vec3, angle: f32, size: f32) {
        let (sin, cos) = (angle * 0.5).sin_cos();
        let [x, y, z] = scale(axis, sin);
        let placement = Placement { translation: position, rotation: [x, y, z, cos], scale: size };
        self.scene.instances.push(Instance { mesh, placement });
    }
}

/// Adds a rectangle; `right` and `up` are half extents, the front faces right x up.
fn add_quad(p: &mut Primitive, center: Vec3, right: Vec3, up: Vec3, uv_scale: f32) {
    let first = p.positions.len() as u32;
    let normal = crate::math::normalize(cross(right, up)).unwrap_or([0.0, 1.0, 0.0]);
    let (left, right) = (sub(center, right), add(center, right));
    p.positions.extend([add(left, up), sub(left, up), sub(right, up), add(right, up)]);
    p.normals.get_or_insert_default().extend([normal; 4]);
    let s = uv_scale;
    p.uvs.get_or_insert_default().extend([[0.0, 0.0], [0.0, s], [s, s], [s, 0.0]]);
    p.indices.extend([0, 1, 2, 0, 2, 3].map(|i| first + i));
}

fn ground() -> Primitive {
    let half = GROUND_SIZE * 0.5;
    let mut p = Primitive::default();
    add_quad(&mut p, [0.0; 3], [half, 0.0, 0.0], [0.0, 0.0, -half], GROUND_SIZE / CHECKER_REPEAT);
    p
}

/// Unit cube around the origin.
fn cube() -> Primitive {
    let mut p = Primitive::default();
    for (right, up) in [
        ([0.5, 0.0, 0.0], [0.0, 0.5, 0.0]),
        ([-0.5, 0.0, 0.0], [0.0, 0.5, 0.0]),
        ([0.0, 0.0, -0.5], [0.0, 0.5, 0.0]),
        ([0.0, 0.0, 0.5], [0.0, 0.5, 0.0]),
        ([0.5, 0.0, 0.0], [0.0, 0.0, -0.5]),
        ([0.5, 0.0, 0.0], [0.0, 0.0, 0.5]),
    ] {
        // Unit length: (2 right) x up.
        add_quad(&mut p, cross(scale(right, 2.0), up), right, up, 1.0);
    }
    p
}

/// Upright unit square standing on y = 0, facing +z.
fn panel() -> Primitive {
    let mut p = Primitive::default();
    add_quad(&mut p, [0.0, 0.5, 0.0], [0.5, 0.0, 0.0], [0.0, 0.5, 0.0], 1.0);
    p
}

/// Profile point of a surface of revolution around y.
#[derive(Clone, Copy)]
struct Ring {
    radius: f32,
    y: f32,
    /// Outward normal in the (radius, y) plane.
    normal: [f32; 2],
    v: f32,
}

/// Revolves strips of rings. Each strip runs downwards when seen from outside.
fn lathe(strips: &[Vec<Ring>], segments: u32, u_repeat: f32) -> Primitive {
    let mut p = Primitive::default();
    let (mut normals, mut uvs) = (Vec::new(), Vec::new());
    for strip in strips {
        let first = p.positions.len() as u32;
        for ring in strip {
            for i in 0..=segments {
                let turn = i as f32 / segments as f32;
                // The seam must close exactly.
                let (sin, cos) = (TAU * (i % segments) as f32 / segments as f32).sin_cos();
                p.positions.push([ring.radius * sin, ring.y, ring.radius * cos]);
                normals.push([ring.normal[0] * sin, ring.normal[1], ring.normal[0] * cos]);
                uvs.push([turn * u_repeat, ring.v]);
            }
        }
        for (j, pair) in (0u32..).zip(strip.windows(2)) {
            for i in 0..segments {
                let top = first + j * (segments + 1) + i;
                let bottom = top + segments + 1;
                // One of the two triangles collapses at a pole.
                if pair[0].radius > 0.0 {
                    p.indices.extend([top, bottom, top + 1]);
                }
                if pair[1].radius > 0.0 {
                    p.indices.extend([top + 1, bottom, bottom + 1]);
                }
            }
        }
    }
    p.normals = Some(normals);
    p.uvs = Some(uvs);
    p
}

/// Arc of a circle in the profile plane, angle 0 pointing outwards and running clockwise.
fn arc(center: [f32; 2], radius: f32, from: f32, to: f32, steps: u32, v: [f32; 2]) -> Vec<Ring> {
    (0..=steps)
        .map(|i| {
            let t = i as f32 / steps as f32;
            let (sin, cos) = (from + (to - from) * t).sin_cos();
            Ring {
                radius: center[0] + radius * cos,
                y: center[1] + radius * sin,
                normal: [cos, sin],
                v: v[0] + (v[1] - v[0]) * t,
            }
        })
        .collect()
}

/// Straight profile piece with its own hard-edged normal.
fn line(from: [f32; 2], to: [f32; 2], v_per_unit: f32) -> Vec<Ring> {
    let (dr, dy) = (to[0] - from[0], to[1] - from[1]);
    let length = dr.hypot(dy);
    let normal = [-dy / length, dr / length];
    vec![
        Ring { radius: from[0], y: from[1], normal, v: 0.0 },
        Ring { radius: to[0], y: to[1], normal, v: length * v_per_unit },
    ]
}

/// Unit radius, 2976 triangles.
fn sphere() -> Primitive {
    let mut rings = arc([0.0, 0.0], 1.0, PI / 2.0, -PI / 2.0, 32, [0.0, 2.0]);
    // Exact poles instead of cos(pi/2) noise.
    for (ring, y) in [(0, 1.0), (32, -1.0)] {
        rings[ring] = Ring { radius: 0.0, y, normal: [0.0, y], ..rings[ring] };
    }
    lathe(&[rings], 48, 4.0)
}

/// Lies flat, outer radius 1.
fn torus() -> Primitive {
    let mut rings = arc([0.8, 0.0], 0.2, PI, -PI, 24, [0.0, 1.0]);
    let (first, last) = (rings[0], rings[24]);
    // The seam must close exactly.
    rings[24] = Ring { v: last.v, ..first };
    lathe(&[rings], 64, 4.0)
}

/// Five units tall, standing on y = 0.
fn column() -> Primitive {
    let bulge =
        |y: f32, r: f32, steps: u32| arc([0.5, y], r, PI / 2.0, -PI / 2.0, steps, [0.0, 0.25]);
    let strips = [
        line([0.0, 5.0], [0.65, 5.0], 0.5),
        line([0.65, 5.0], [0.65, 4.8], 0.5),
        line([0.65, 4.8], [0.5, 4.8], 0.5),
        bulge(4.7, 0.1, 8),
        line([0.42, 4.65], [0.5, 0.6], 0.5),
        bulge(0.5, 0.12, 8),
        bulge(0.28, 0.16, 8),
        line([0.5, 0.15], [0.7, 0.15], 0.5),
        line([0.7, 0.15], [0.7, 0.0], 0.5),
    ];
    lathe(&strips, 48, 2.0)
}

fn image(size: u32, texel: impl Fn(u32, u32) -> [u8; 4]) -> Image {
    let mut pixels = Vec::with_capacity((size * size * 4) as usize);
    for y in 0..size {
        for x in 0..size {
            pixels.extend(texel(x, y));
        }
    }
    Image { width: size, height: size, pixels }
}

/// Repeatable noise in 0..1.
fn noise(x: u32, y: u32) -> f32 {
    let mut h = x.wrapping_mul(0x9E37_79B1) ^ y.wrapping_mul(0x85EB_CA77);
    h = (h ^ (h >> 15)).wrapping_mul(0x2C1B_3C6D);
    h = (h ^ (h >> 12)).wrapping_mul(0x297A_2D39);
    (h ^ (h >> 15)) as f32 / u32::MAX as f32
}

fn is_light_tile(x: u32, y: u32) -> bool {
    (x / 64 + y / 64).is_multiple_of(2)
}

/// 8x8 tiles of 64 texels.
fn checker_image() -> Image {
    image(512, |x, y| {
        let edge = [x % 64, y % 64].iter().any(|v| *v == 0 || *v == 63);
        let base = match (edge, is_light_tile(x, y)) {
            (true, _) => 60.0,
            (_, true) => 190.0,
            (_, false) => 95.0,
        };
        let v = base + 14.0 * (noise(x / 64, y / 64 + 1000) - 0.5) + 10.0 * (noise(x, y) - 0.5);
        [v as u8, (v * 0.98) as u8, (v * 0.94) as u8, 255]
    })
}

/// Green is roughness: polished light tiles, dull dark ones.
fn tile_roughness_image() -> Image {
    image(512, |x, y| {
        let base = if is_light_tile(x, y) { 90.0 } else { 185.0 };
        [255, (base + 30.0 * noise(x / 4, y / 4)) as u8, 0, 255]
    })
}

const BRICK_IMAGE_SIZE: u32 = 256;

/// Brick number and height (0 mortar, 1 face) of a wrapping wall, four rows of two bricks.
fn brick_at(x: u32, y: u32) -> (u32, f32) {
    let (x, y) = (x % BRICK_IMAGE_SIZE, y % BRICK_IMAGE_SIZE);
    let row = y / 64;
    let shifted = (x + row % 2 * 64) % BRICK_IMAGE_SIZE;
    let (bx, by) = (shifted % 128, y % 64);
    let to_edge = bx.min(127 - bx).min(by).min(63 - by) as f32;
    (row * 2 + shifted / 128, ((to_edge - 2.0) / 5.0).clamp(0.0, 1.0))
}

fn brick_image() -> Image {
    image(BRICK_IMAGE_SIZE, |x, y| {
        let (id, height) = brick_at(x, y);
        let shade = 0.8 + 0.25 * noise(id, 7) + 0.12 * (noise(x, y) - 0.5);
        let mix = |mortar: f32, face: f32| (mortar + (face * shade - mortar) * height) as u8;
        [mix(150.0, 165.0), mix(145.0, 85.0), mix(135.0, 65.0), 255]
    })
}

/// Normal map from the brick heights. Green points up, against v, as glTF expects.
fn brick_normal_image() -> Image {
    let height = |x: u32, y: u32| {
        // Slightly rough faces.
        brick_at(x, y).1 * 3.0 + 0.35 * noise(x % BRICK_IMAGE_SIZE, y % BRICK_IMAGE_SIZE)
    };
    image(BRICK_IMAGE_SIZE, |x, y| {
        let wrap = BRICK_IMAGE_SIZE - 1;
        let dx = (height(x + 1, y) - height(x + wrap, y)) * 0.5;
        let dy = (height(x, y + 1) - height(x, y + wrap)) * 0.5;
        let [nx, ny, nz] = crate::math::normalize([-dx, dy, 1.0]).unwrap_or([0.0, 0.0, 1.0]);
        let pack = |v: f32| ((v * 0.5 + 0.5) * 255.0).round() as u8;
        [pack(nx), pack(ny), pack(nz), 255]
    })
}

/// Bars of 8 texels every 32, transparent in between.
fn grid_image() -> Image {
    image(256, |x, y| {
        let bar = |v: u32| (v + 4) % 32 < 8;
        let alpha = if bar(x) || bar(y) { 255 } else { 0 };
        // The colour continues under the holes, so mips don't get dark fringes.
        [120, 125, 130, alpha]
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::math::dot;

    #[test]
    fn faces_point_along_their_normals() {
        for (name, p) in [
            ("ground", ground()),
            ("cube", cube()),
            ("sphere", sphere()),
            ("torus", torus()),
            ("column", column()),
            ("panel", panel()),
        ] {
            let normals = p.normals.as_ref().unwrap();
            for t in p.indices.as_chunks::<3>().0 {
                let [a, b, c] = t.map(|i| p.positions[i as usize]);
                let face = cross(sub(b, a), sub(c, a));
                assert!(dot(face, normals[t[0] as usize]) > 0.0, "{name}: {t:?}");
            }
        }
        assert!(sphere().indices.len() / 3 >= 2000);
    }
}
