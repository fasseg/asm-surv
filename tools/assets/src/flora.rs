//! Trees and bushes from scans of a million triangles: wood is simplified, foliage becomes cards with
//! baked pictures of its own twigs, and from afar one quad shows the whole plant.

use std::collections::HashMap;
use std::sync::OnceLock;

use cooker::pak::{FLAG_CARD, FLAG_IMPOSTOR, FLAG_PLANT};
use cooker::scene::Image;
use glam::{Affine3A, Mat3, Mat4, Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData, Part};
use crate::noise::Rng;
use crate::scan::simplify;
use crate::tex::{download, linear_to_srgb, read_image, srgb_to_linear};
use crate::{Error, Result};

const ATLAS: usize = 2048;
/// Twig pictures per side of an atlas, two for each example: from above and from the side.
const CELLS: usize = 4;
const EXAMPLES: usize = CELLS * CELLS / 2;
const VIEWS: usize = 8;
const FAR_W: usize = 128;
const FAR_H: usize = 256;
/// Deviation at which each coarser level takes over, metres at scale 1.
const ERRORS: [f32; 3] = [0.045, 0.09, 0.15];

struct Species {
    name: &'static str,
    scan: &'static str,
    /// Materials whose mesh stays geometry, and those that go into the twig pictures.
    wood: &'static [&'static str],
    twigs: &'static [&'static str],
    /// The node the twig pictures are taken from.
    model: &'static str,
    /// Above 1 for foliage in flat layers.
    flat: f32,
    conifer: bool,
    /// Gain on the colour of the twig pictures and their saturation.
    tint: [f32; 3],
    saturation: f32,
    /// Share of the twigs that broke off. Above 0 the tree is bare: nothing hides where its twigs begin.
    lost: f32,
}

struct Kind {
    name: &'static str,
    species: &'static str,
    node: &'static str,
    height: f32,
    clusters: [usize; 3],
    wood: [usize; 3],
}

const SPECIES: &[Species] = &[
    Species { name: "fir", scan: "fir_sapling_medium", wood: &["branches", "branches_dead"], twigs: &["twigs"], model: "_a", flat: 1.7, conifer: true, tint: [1.12, 1.05, 0.85], saturation: 0.9, lost: 0.0 },
    Species { name: "oak", scan: "island_tree_01", wood: &["01"], twigs: &["leaves", "01_branches"], model: "", flat: 1.2, conifer: false, tint: [1.05, 0.95, 0.75], saturation: 0.85, lost: 0.0 },
    Species { name: "bare", scan: "island_tree_01", wood: &["01"], twigs: &["01_branches"], model: "", flat: 1.0, conifer: false, tint: [0.95, 0.92, 0.88], saturation: 0.6, lost: 0.45 },
    Species { name: "olive", scan: "island_tree_02", wood: &["02"], twigs: &["leaves", "02_branches"], model: "", flat: 1.3, conifer: false, tint: [1.0, 1.0, 0.85], saturation: 0.85, lost: 0.0 },
    Species { name: "gaunt", scan: "island_tree_02", wood: &["02"], twigs: &["02_branches"], model: "", flat: 1.0, conifer: false, tint: [0.95, 0.92, 0.88], saturation: 0.6, lost: 0.45 },
    Species { name: "karee", scan: "searsia_burchellii", wood: &["burchellii"], twigs: &["leaves", "twigs"], model: "_large", flat: 1.0, conifer: false, tint: [1.1, 1.0, 0.8], saturation: 0.8, lost: 0.0 },
    Species { name: "sapling", scan: "fir_sapling", wood: &["branches"], twigs: &["twigs"], model: "_a", flat: 1.3, conifer: true, tint: [1.0, 0.98, 0.8], saturation: 0.85, lost: 0.0 },
    Species { name: "taaibos", scan: "searsia_lucida", wood: &["lucida"], twigs: &["leaves", "twigs"], model: "_a", flat: 1.0, conifer: false, tint: [1.05, 1.0, 0.85], saturation: 0.85, lost: 0.0 },
];

/// The order decides the rows of the shared atlas for distant plants.
const KINDS: &[Kind] = &[
    Kind { name: "pine_a", species: "fir", node: "_a", height: 8.6, clusters: [440, 160, 60], wood: [3600, 1200, 320] },
    Kind { name: "pine_b", species: "fir", node: "_b", height: 10.6, clusters: [420, 150, 56], wood: [3000, 1000, 300] },
    Kind { name: "pine_c", species: "fir", node: "_c", height: 5.4, clusters: [260, 100, 40], wood: [1800, 700, 200] },
    Kind { name: "oak", species: "oak", node: "", height: 6.6, clusters: [260, 110, 48], wood: [5200, 1600, 420] },
    Kind { name: "oak_dead", species: "bare", node: "", height: 6.4, clusters: [200, 90, 40], wood: [5200, 1600, 420] },
    Kind { name: "olive", species: "olive", node: "", height: 5.4, clusters: [230, 100, 44], wood: [4400, 1400, 360] },
    Kind { name: "olive_dead", species: "gaunt", node: "", height: 7.4, clusters: [190, 84, 38], wood: [4800, 1500, 400] },
    Kind { name: "karee_large", species: "karee", node: "_large", height: 3.4, clusters: [170, 74, 32], wood: [3000, 900, 240] },
    Kind { name: "karee_medium", species: "karee", node: "_medium", height: 2.4, clusters: [120, 54, 24], wood: [2200, 700, 200] },
    Kind { name: "karee_small", species: "karee", node: "_small", height: 1.6, clusters: [64, 30, 14], wood: [1200, 400, 120] },
    Kind { name: "taaibos_a", species: "taaibos", node: "_a", height: 2.4, clusters: [110, 50, 22], wood: [2000, 600, 180] },
    Kind { name: "sapling", species: "sapling", node: "_a", height: 1.0, clusters: [44, 22, 10], wood: [260, 120, 40] },
    Kind { name: "mangrove", species: "olive", node: "", height: 4.4, clusters: [230, 100, 44], wood: [3000, 1000, 300] },
    Kind { name: "taaibos_b", species: "taaibos", node: "_c", height: 1.7, clusters: [80, 36, 16], wood: [1500, 500, 150] },
];

// ---------------------------------------------------------------- sources

/// Linear colour with alpha, and its mips.
pub struct Tex(Vec<(usize, usize, Vec<[f32; 4]>)>);

impl Tex {
    pub fn new(image: &Image) -> Self {
        let table: [f32; 256] = std::array::from_fn(|i| srgb_to_linear(i as f32 / 255.0));
        let px = image.pixels.as_chunks::<4>().0.iter();
        let px = px.map(|p| [table[p[0] as usize], table[p[1] as usize], table[p[2] as usize], f32::from(p[3]) / 255.0]);
        let mut mips = vec![(image.width as usize, image.height as usize, px.collect::<Vec<_>>())];
        while let Some((w, h, px)) = mips.last().filter(|m| m.0 > 1 && m.1 > 1) {
            let (hw, hh) = (w / 2, h / 2);
            let next = (0..hw * hh)
                .map(|i| {
                    let (x, y) = (i % hw * 2, i / hw * 2);
                    // Weighted by alpha, so what surrounds a leaf does not tint it.
                    let four = [px[y * w + x], px[y * w + x + 1], px[(y + 1) * w + x], px[(y + 1) * w + x + 1]];
                    let a: f32 = four.iter().map(|p| p[3] + 1e-3).sum();
                    let c = |k: usize| four.iter().map(|p| p[k] * (p[3] + 1e-3)).sum::<f32>() / a;
                    [c(0), c(1), c(2), four.iter().map(|p| p[3]).sum::<f32>() / 4.0]
                })
                .collect();
            mips.push((hw, hh, next));
        }
        Self(mips)
    }

    fn at(&self, level: usize, uv: Vec2) -> [f32; 4] {
        let (w, h, px) = &self.0[level.min(self.0.len() - 1)];
        let f = uv - uv.floor();
        px[((f.y * *h as f32) as usize).min(h - 1) * w + ((f.x * *w as f32) as usize).min(w - 1)]
    }
}

struct RawMat {
    name: String,
    diff: String,
    tex: Tex,
}

/// A scan as it was downloaded, standing at the origin.
pub struct Raw {
    mats: Vec<RawMat>,
    nodes: Vec<(String, Vec<(usize, MeshData)>)>,
}

impl Raw {
    pub fn load(id: &str) -> Result<Self> {
        let fail = |e: &dyn std::fmt::Display| Error::new(format!("{id}: {e}, run assets/fetch.sh"));
        let dir = download(&format!("polyhaven/{id}"));
        let read = |ext: &str| std::fs::read(dir.join(format!("{id}.{ext}"))).map_err(|e| fail(&e));
        let doc = gltf::Gltf::from_slice(&read("gltf")?).map_err(|e| fail(&e))?.document;
        let bin = read("bin")?;
        let mut mats = Vec::new();
        for m in doc.materials() {
            let texture = m.pbr_metallic_roughness().base_color_texture().map(|t| t.texture().source().source());
            let Some(gltf::image::Source::Uri { uri, .. }) = texture.filter(|t| !matches!(t, gltf::image::Source::Uri { uri, .. } if uri.contains(".."))) else {
                return Err(fail(&"material without a texture file"));
            };
            let mut image = read_image(&dir.join(uri))?;
            if m.alpha_mode() != gltf::material::AlphaMode::Opaque || (doc.materials().len() == 1 && dir.join("alpha.png").exists()) {
                let alpha = read_image(&dir.join("alpha.png"))?;
                let (w, h) = (image.width, image.height);
                for (i, p) in image.pixels.as_chunks_mut::<4>().0.iter_mut().enumerate() {
                    let (x, y) = (i as u32 % w * alpha.width / w, i as u32 / w * alpha.height / h);
                    p[3] = alpha.pixels[((y * alpha.width + x) * 4) as usize];
                }
            }
            let name = m.name().unwrap_or("?").to_string();
            mats.push(RawMat { name, diff: format!("polyhaven/{id}/{uri}"), tex: Tex::new(&image) });
        }
        let mut nodes = Vec::new();
        for node in doc.nodes() {
            let Some(mesh) = node.mesh() else { continue };
            let mut m = Mat4::from_cols_array_2d(&node.transform().matrix());
            m.w_axis = glam::Vec4::W;
            let mut parts = Vec::new();
            for p in mesh.primitives() {
                let reader = p.reader(|b| (b.index() == 0).then_some(&bin[..]));
                let bad = || fail(&"incomplete mesh");
                let pos: Vec<Vec3> = reader.read_positions().ok_or_else(bad)?.map(Vec3::from).collect();
                let nrm: Vec<Vec3> = reader.read_normals().ok_or_else(bad)?.map(Vec3::from).collect();
                let info = p.material().pbr_metallic_roughness().base_color_texture();
                let moved = info.and_then(|t| t.texture_transform().map(|t| (Vec2::from(t.scale()), Vec2::from(t.offset()))));
                let (scale, offset) = moved.unwrap_or((Vec2::ONE, Vec2::ZERO));
                let uv = reader.read_tex_coords(0).ok_or_else(bad)?.into_f32();
                let uv: Vec<Vec2> = uv.map(|v| Vec2::from(v) * scale + offset).collect();
                let idx: Vec<u32> = reader.read_indices().ok_or_else(bad)?.into_u32().collect();
                if idx.iter().any(|&i| i as usize >= pos.len()) || uv.len() != pos.len() || nrm.len() != pos.len() {
                    return Err(bad());
                }
                let mut mesh = MeshData { pos, nrm, uv, skin: Vec::new(), paint: Vec::new(), idx };
                mesh.transform(&Affine3A::from_mat4(m));
                parts.push((p.material().index().unwrap_or(0), mesh));
            }
            nodes.push((node.name().unwrap_or("").trim_end_matches("_LOD0").to_string(), parts));
        }
        nodes.sort_by(|a, b| a.0.cmp(&b.0));
        Ok(Self { mats, nodes })
    }

    /// Meshes of the nodes ending in `node` whose materials end in one of `mats` (all if empty).
    pub fn pick(&self, node: &str, mats: &[&str]) -> Vec<(&Tex, &MeshData)> {
        let wanted = |m: usize| mats.is_empty() || mats.iter().any(|n| self.mats[m].name.ends_with(n));
        let nodes = self.nodes.iter().filter(|n| n.0.ends_with(node));
        nodes.flat_map(|n| &n.1).filter(|p| wanted(p.0)).map(|p| (&self.mats[p.0].tex, &p.1)).collect()
    }

    /// The parts of each node whose name contains `node`.
    pub fn split(&self, node: &str) -> Vec<Vec<(&Tex, &MeshData)>> {
        let nodes = self.nodes.iter().filter(|n| n.0.contains(node));
        nodes.map(|n| n.1.iter().map(|p| (&self.mats[p.0].tex, &p.1)).collect()).collect()
    }
}

// ---------------------------------------------------------------- pictures

/// Supersampled orthographic picture: colour and the normal as seen by the viewer.
pub struct Canvas {
    w: usize,
    h: usize,
    ss: usize,
    depth: Vec<f32>,
    color: Vec<Vec3>,
    normal: Vec<Vec3>,
    pub tint: Vec3,
}

impl Canvas {
    pub fn new(w: usize, h: usize, ss: usize) -> Self {
        let n = w * h * ss * ss;
        Self { w, h, ss, depth: vec![f32::NEG_INFINITY; n], color: vec![Vec3::ZERO; n], normal: vec![Vec3::ZERO; n], tint: Vec3::ONE }
    }

    /// `to` leads to 0..1 across the picture, y down, z towards the viewer; `turn` turns normals.
    /// Cards keep the side of their normals and carry shade in their uvs. `near` is the depth that
    /// is fully lit, `far` the darkest.
    #[allow(clippy::too_many_arguments)]
    pub fn draw(&mut self, m: &MeshData, tris: &[u32], tex: &Tex, to: &Affine3A, turn: Mat3, card: bool, (far, near): (f32, f32)) {
        let (w, h) = (self.w * self.ss, self.h * self.ss);
        let size = vec3(w as f32, h as f32, 1.0);
        let texels = vec2(tex.0[0].0 as f32, tex.0[0].1 as f32);
        for &tri in tris {
            let t: [usize; 3] = std::array::from_fn(|k| m.idx[tri as usize * 3 + k] as usize);
            let v = t.map(|i| to.transform_point3(m.pos[i]) * size);
            let area = (v[1] - v[0]).truncate().perp_dot((v[2] - v[0]).truncate());
            if area.abs() < 1e-7 {
                continue;
            }
            let uv = t.map(|i| m.uv[i]);
            let uv_area = ((uv[1] - uv[0]) * texels).perp_dot((uv[2] - uv[0]) * texels);
            let level = ((uv_area / area).abs().max(1.0).log2() * 0.5 + 0.2) as usize;
            let shade = if card { uv[0].x.floor() / 7.0 * 0.75 + 0.25 } else { 1.0 };
            let lo = v[0].min(v[1]).min(v[2]).truncate().max(Vec2::ZERO);
            let hi = v[0].max(v[1]).max(v[2]).truncate().min(vec2(w as f32 - 1.0, h as f32 - 1.0));
            if lo.x > hi.x || lo.y > hi.y {
                continue;
            }
            for y in lo.y as usize..=hi.y as usize {
                for x in lo.x as usize..=hi.x as usize {
                    let p = vec2(x as f32 + 0.5, y as f32 + 0.5);
                    let a = (v[1].truncate() - p).perp_dot(v[2].truncate() - p) / area;
                    let b = (v[2].truncate() - p).perp_dot(v[0].truncate() - p) / area;
                    let c = 1.0 - a - b;
                    if a < 0.0 || b < 0.0 || c < 0.0 {
                        continue;
                    }
                    let z = v[0].z * a + v[1].z * b + v[2].z * c;
                    let at = y * w + x;
                    if z <= self.depth[at] {
                        continue;
                    }
                    let texel = tex.at(level, uv[0] * a + uv[1] * b + uv[2] * c);
                    // Random threshold, so thin needles keep their share of the pixel.
                    let r = (x as u32).wrapping_mul(0x9E37_79B1) ^ (y as u32).wrapping_mul(0x85EB_CA77) ^ tri.wrapping_mul(0xC2B2_AE3D);
                    let r = (r ^ (r >> 15)).wrapping_mul(0x2C1B_3C6D);
                    let threshold = if card { 0.4 } else { ((r >> 16) & 255) as f32 / 256.0 * 0.8 + 0.1 };
                    if texel[3] < threshold {
                        continue;
                    }
                    let mut n = (turn * (m.nrm[t[0]] * a + m.nrm[t[1]] * b + m.nrm[t[2]] * c)).normalize_or(Vec3::Z);
                    if n.z < 0.0 && !card {
                        n = -n;
                    }
                    let deep = ((z - far) / (near - far).max(1e-4)).clamp(0.0, 1.0);
                    self.depth[at] = z;
                    self.color[at] = Vec3::new(texel[0], texel[1], texel[2]) * self.tint * shade * (0.5 + 0.5 * deep);
                    self.normal[at] = n;
                }
            }
        }
    }

    /// Averages the samples. Empty pixels take the colour of their surroundings.
    pub fn resolve(&self) -> Baked {
        let ss = self.ss;
        let mut level: Vec<(Vec3, Vec3, f32)> = (0..self.w * self.h)
            .map(|i| {
                let (x, y) = (i % self.w, i / self.w);
                let mut sum = (Vec3::ZERO, Vec3::ZERO, 0.0);
                for s in 0..ss * ss {
                    let at = (y * ss + s / ss) * self.w * ss + x * ss + s % ss;
                    if self.depth[at] > f32::NEG_INFINITY {
                        sum = (sum.0 + self.color[at], sum.1 + self.normal[at], sum.2 + 1.0);
                    }
                }
                let k = 1.0 / (ss * ss) as f32;
                (sum.0 * k, sum.1 * k, sum.2 * k)
            })
            .collect();
        let alpha: Vec<f32> = level.iter().map(|p| p.2).collect();
        let (mut w, mut h) = (self.w, self.h);
        let mut chain = Vec::new();
        while w > 1 && h > 1 {
            let (hw, hh) = (w / 2, h / 2);
            let next = (0..hw * hh)
                .map(|i| {
                    let at = i / hw * 2 * w + i % hw * 2;
                    [at, at + 1, at + w, at + w + 1].iter().fold((Vec3::ZERO, Vec3::ZERO, 0.0), |s, &j| {
                        let p = level[j];
                        (s.0 + p.0 * 0.25, s.1 + p.1 * 0.25, s.2 + p.2 * 0.25)
                    })
                })
                .collect();
            chain.push((w, std::mem::replace(&mut level, next)));
            (w, h) = (hw, hh);
        }
        let mut coarse = level;
        let mut coarse_w = w;
        while let Some((w, mut fine)) = chain.pop() {
            for (i, p) in fine.iter_mut().enumerate() {
                if p.2 < 0.999 {
                    let q = coarse[(i / w / 2).min(coarse.len() / coarse_w - 1) * coarse_w + (i % w / 2).min(coarse_w - 1)];
                    let k = (1.0 - p.2) / q.2.max(1e-6) * f32::from(u8::from(q.2 > 0.0));
                    *p = (p.0 + q.0 * k, p.1 + q.1 * k, (p.2 + q.2 * k).max(p.2));
                }
            }
            (coarse, coarse_w) = (fine, w);
        }
        let color = coarse.iter().map(|p| p.0 / p.2.max(1e-6)).collect();
        let normal = coarse.iter().map(|p| p.1.normalize_or(Vec3::Z)).collect();
        Baked { w: self.w, h: self.h, color, normal, alpha }
    }
}

pub struct Baked {
    pub w: usize,
    pub h: usize,
    pub color: Vec<Vec3>,
    pub normal: Vec<Vec3>,
    pub alpha: Vec<f32>,
}

/// Base colour and normal map under construction.
pub struct Sheet {
    w: usize,
    h: usize,
    base: Vec<u8>,
    nor: Vec<u8>,
}

impl Sheet {
    pub fn new(w: usize, h: usize) -> Self {
        Self { w, h, base: vec![0; w * h * 4], nor: [128, 128, 255, 255].repeat(w * h) }
    }

    pub fn put(&mut self, x: usize, y: usize, b: &Baked, tint: [f32; 3], saturation: f32) {
        for i in 0..b.w * b.h {
            let at = ((y + i / b.w) * self.w + x + i % b.w) * 4;
            // A clear rim, so neighbours don't show at the edges.
            let rim = i % b.w == 0 || i % b.w == b.w - 1 || i / b.w == 0;
            let c = b.color[i];
            let l = c.dot(vec3(0.2126, 0.7152, 0.0722));
            for k in 0..3 {
                self.base[at + k] = (linear_to_srgb((l + (c[k] - l) * saturation) * tint[k]).min(1.0) * 255.0 + 0.5) as u8;
            }
            self.base[at + 3] = if rim { 0 } else { (b.alpha[i].min(1.0) * 255.0 + 0.5) as u8 };
            // Flattened: the cards bend their normals around the crown themselves.
            let n = (b.normal[i] + Vec3::Z * 0.6).normalize();
            self.nor[at] = (n.x * 127.0 + 128.0) as u8;
            self.nor[at + 1] = (n.y * 127.0 + 128.0) as u8;
            self.nor[at + 2] = (n.z * 127.0 + 128.0) as u8;
        }
    }

    pub fn images(self) -> (Image, Image) {
        let image = |pixels| Image { width: self.w as u32, height: self.h as u32, pixels };
        (image(self.base), image(self.nor))
    }
}

// ---------------------------------------------------------------- clusters

/// A tuft of twigs in its own frame: `u` along it away from the trunk, `n` up, `s` = u x n.
struct Cluster {
    c: Vec3,
    u: Vec3,
    n: Vec3,
    s: Vec3,
    /// Half extents along u, s and n.
    h: Vec3,
    area: f32,
}

struct Points {
    pos: Vec<Vec3>,
    area: Vec<f32>,
}

fn centroid(m: &MeshData, tri: usize) -> Vec3 {
    (0..3).map(|k| m.pos[m.idx[tri * 3 + k] as usize]).sum::<Vec3>() / 3.0
}

fn points(parts: &[(&Tex, &MeshData)]) -> Points {
    let total: usize = parts.iter().map(|p| p.1.idx.len() / 3).sum();
    let step = (total / 60_000).max(1);
    let (mut pos, mut area) = (Vec::new(), Vec::new());
    for (_, m) in parts {
        for tri in (0..m.idx.len() / 3).step_by(step) {
            let p: [Vec3; 3] = std::array::from_fn(|k| m.pos[m.idx[tri * 3 + k] as usize]);
            pos.push(centroid(m, tri));
            area.push((p[1] - p[0]).cross(p[2] - p[0]).length() * 0.5);
        }
    }
    Points { pos, area }
}

fn nearest(centres: &[Vec3], p: Vec3) -> usize {
    let mut best = (f32::INFINITY, 0);
    for (i, c) in centres.iter().enumerate() {
        let d = c.distance_squared(p);
        if d < best.0 {
            best = (d, i);
        }
    }
    best.1
}

/// k-means with y stretched by `flat`. Returns the centres in stretched space.
fn centres(points: &Points, count: usize, flat: f32, rng: &mut Rng) -> Vec<Vec3> {
    let stretch = vec3(1.0, flat, 1.0);
    let pos: Vec<Vec3> = points.pos.iter().map(|p| *p * stretch).collect();
    let mut centres: Vec<Vec3> = Vec::with_capacity(count);
    // Spread seeds: the farthest of a few random picks
    for _ in 0..count {
        let pick = (0..6)
            .map(|_| pos[rng.below(pos.len())])
            .max_by(|a, b| {
                let far = |p: &Vec3| centres.iter().map(|c| c.distance_squared(*p)).fold(f32::INFINITY, f32::min);
                far(a).total_cmp(&far(b))
            })
            .expect("six picks");
        centres.push(pick);
    }
    for _ in 0..14 {
        let owner: Vec<usize> = pos.par_iter().map(|p| nearest(&centres, *p)).collect();
        let mut sum = vec![(Vec3::ZERO, 0.0f32); count];
        for ((p, a), &o) in pos.iter().zip(&points.area).zip(&owner) {
            sum[o] = (sum[o].0 + *p * *a, sum[o].1 + a);
        }
        for (c, s) in centres.iter_mut().zip(sum) {
            if s.1 > 0.0 {
                *c = s.0 / s.1;
            }
        }
    }
    centres
}

/// Largest and smallest principal axes by power iteration.
fn axes(cov: Mat3) -> (Vec3, Vec3) {
    let run = |m: Mat3, start: Vec3| (0..40).fold(start, |v, _| (m * v).normalize_or(start));
    let u = run(cov, vec3(0.6, 0.3, 0.74));
    let trace = cov.x_axis.x + cov.y_axis.y + cov.z_axis.z;
    let n = run(Mat3::from_diagonal(Vec3::splat(trace)) - cov, vec3(0.2, 0.95, 0.1));
    (u, (n - u * u.dot(n)).normalize_or(u.any_orthonormal_vector()))
}

fn clusters(points: &Points, centres: &[Vec3], flat: f32) -> Vec<Cluster> {
    let stretch = vec3(1.0, flat, 1.0);
    let owner: Vec<usize> = points.pos.par_iter().map(|p| nearest(centres, *p * stretch)).collect();
    let mut members = vec![Vec::new(); centres.len()];
    owner.iter().enumerate().for_each(|(i, &o)| members[o].push(i));
    let axis = points.pos.iter().sum::<Vec3>() / points.pos.len() as f32;
    members
        .iter()
        .filter(|m| m.len() > 8)
        .map(|m| {
            let area: f32 = m.iter().map(|&i| points.area[i]).sum();
            let mean = m.iter().map(|&i| points.pos[i] * points.area[i]).sum::<Vec3>() / area.max(1e-9);
            let mut cov = Mat3::ZERO;
            for &i in m {
                let d = points.pos[i] - mean;
                cov += Mat3::from_cols(d * d.x, d * d.y, d * d.z) * points.area[i];
            }
            let (mut u, mut n) = axes(cov * (1.0 / area.max(1e-9)));
            let out = (mean - axis).with_y(0.0) + Vec3::Y * 0.15;
            if u.dot(out) < 0.0 {
                u = -u;
            }
            if n.y < 0.0 {
                n = -n;
            }
            let s = u.cross(n);
            let extent = |a: Vec3| {
                let mut v: Vec<f32> = m.iter().map(|&i| (points.pos[i] - mean).dot(a)).collect();
                v.sort_by(f32::total_cmp);
                (v[v.len() / 60], v[v.len() - 1 - v.len() / 60])
            };
            let (eu, es, en) = (extent(u), extent(s), extent(n));
            let mid = |e: (f32, f32)| (e.0 + e.1) * 0.5;
            let half = |e: (f32, f32)| ((e.1 - e.0) * 0.5).max(0.02) * 1.06;
            let c = mean + u * mid(eu) + s * mid(es) + n * mid(en);
            Cluster { c, u, n, s, h: vec3(half(eu), half(es), half(en)), area }
        })
        .collect()
}

/// Picture of one example, its shape and the outline of what is not transparent.
struct Example {
    h: Vec3,
    outline: [Vec<Vec2>; 2],
}

struct Atlas {
    examples: Vec<Example>,
    base: Image,
    nor: Image,
    tex: Tex,
}

/// Octagon around the covered part of a cell, -1..1 with y up.
fn outline(b: &Baked) -> Vec<Vec2> {
    let dirs: Vec<Vec2> = (0..8).map(|i| Vec2::from_angle(i as f32 * std::f32::consts::FRAC_PI_4)).collect();
    let mut reach = [-2.0f32; 8];
    for (i, a) in b.alpha.iter().enumerate() {
        if *a > 0.12 {
            let p = vec2(((i % b.w) as f32 + 0.5) / b.w as f32 * 2.0 - 1.0, 1.0 - ((i / b.w) as f32 + 0.5) / b.h as f32 * 2.0);
            dirs.iter().zip(&mut reach).for_each(|(d, r)| *r = r.max(d.dot(p) + 0.01));
        }
    }
    let mut out: Vec<Vec2> = Vec::new();
    for i in 0..8 {
        let j = (i + 1) % 8;
        // Where two neighbouring limits meet
        let (a, b) = (dirs[i], dirs[j]);
        let det = a.perp_dot(b);
        let p = vec2(reach[i] * b.y - reach[j] * a.y, reach[j] * a.x - reach[i] * b.x) / det;
        let p = p.clamp(Vec2::splat(-1.0), Vec2::ONE);
        if out.last().is_none_or(|q| q.distance(p) > 0.03) {
            out.push(p);
        }
    }
    out
}

fn bake_atlas(s: &Species, raw: &Raw) -> Atlas {
    let parts = raw.pick(s.model, s.twigs);
    let points = points(&parts);
    let mut rng = Rng::from_name(s.name);
    let count = KINDS.iter().filter(|k| k.species == s.name).map(|k| k.clusters[0]).max().unwrap_or(100);
    let centres = centres(&points, count, s.flat, &mut rng);
    let mut list = clusters(&points, &centres, s.flat);
    // Examples from the fuller half, spread over the height of the plant
    list.sort_by(|a, b| b.area.total_cmp(&a.area));
    list.truncate((list.len() / 2).max(EXAMPLES));
    list.sort_by(|a, b| a.c.y.total_cmp(&b.c.y));
    let picks: Vec<Cluster> = (0..EXAMPLES).map(|i| list.swap_remove(((i * 2 + 1) * list.len() / (EXAMPLES * 2)).min(list.len() - 1))).collect();
    let side = ATLAS / CELLS;
    let cells: Vec<Baked> = (0..EXAMPLES * 2)
        .into_par_iter()
        .map(|i| {
            let c = &picks[i / 2];
            let (right, toward, h) = if i % 2 == 0 { (c.s, c.n, vec2(c.h.y, c.h.x)) } else { (-c.n, c.s, vec2(c.h.z, c.h.x)) };
            let turn = Mat3::from_cols(right, c.u, toward).transpose();
            let to = Affine3A::from_mat3_translation(
                Mat3::from_diagonal(vec3(0.5 / h.x, -0.5 / h.y, 1.0)) * turn,
                vec3(0.5, 0.5, 0.0),
            ) * Affine3A::from_translation(-c.c);
            let mut canvas = Canvas::new(side, side, 3);
            let deep = if i % 2 == 0 { c.h.z } else { c.h.y };
            let reach = c.h.length() * 1.05;
            for (tex, m) in &parts {
                let tris: Vec<u32> = (0..m.idx.len() as u32 / 3)
                    .filter(|&t| {
                        let d = centroid(m, t as usize) - c.c;
                        // Rounded off, or the edges of the card would show as straight cuts.
                        let e = vec3(d.dot(c.u) / c.h.x, d.dot(c.s) / c.h.y, d.dot(c.n) / c.h.z / 1.2);
                        d.length() < reach && e.length_squared() * e.length_squared() < 1.0 + (t / 40 % 7) as f32 * 0.12
                    })
                    .collect();
                canvas.draw(m, &tris, tex, &to, turn, false, (-deep, deep * 0.3));
            }
            canvas.resolve()
        })
        .collect();
    let mut sheet = Sheet::new(ATLAS, ATLAS);
    for (i, b) in cells.iter().enumerate() {
        sheet.put(i % CELLS * side, i / CELLS * side, b, s.tint, s.saturation);
    }
    let (base, nor) = sheet.images();
    let examples = picks.iter().enumerate().map(|(i, c)| Example { h: c.h, outline: [outline(&cells[i * 2]), outline(&cells[i * 2 + 1])] }).collect();
    Atlas { examples, tex: Tex::new(&base), base, nor }
}

// ---------------------------------------------------------------- plants

struct Plant {
    /// Per level: wood by source material, and cards.
    wood: Vec<Vec<(usize, MeshData)>>,
    cards: Vec<MeshData>,
    far: MeshData,
    sphere: [f32; 4],
}

/// Moves a tuft so that it grows out of the nearest limb. None: too far away from any, it would hang in the air.
fn rooted(c: &Cluster, limbs: &[Vec3]) -> Option<Cluster> {
    let root = limbs[nearest(limbs, c.c)];
    let out = c.c - root;
    if out.length() > c.h.x * 2.2 {
        return None;
    }
    let u = (out.normalize_or(c.u) + c.u * 0.35 + Vec3::Y * 0.1).normalize_or(c.u);
    let n = (c.n - u * u.dot(c.n)).normalize_or(u.any_orthonormal_vector());
    // The pictures are round: their twigs begin a little inside the edge.
    Some(Cluster { c: root + u * c.h.x * 0.35, u, n, s: u.cross(n), h: c.h, area: c.area })
}

fn cards(list: &[Cluster], atlas: &Atlas, s: &Species, points: &Points, limbs: &[Vec3], rng: &mut Rng) -> MeshData {
    let mut out = MeshData::default();
    let (lo, hi) = points.pos.iter().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(a, b), p| (a.min(*p), b.max(*p)));
    let middle = points.pos.iter().sum::<Vec3>() / points.pos.len() as f32;
    // Widest reach of the crown in slices of its height
    let slice = |y: f32| (((y - lo.y) / (hi.y - lo.y) * 12.0) as usize).min(11);
    let mut reach = [0.05f32; 12];
    for p in &points.pos {
        let r = &mut reach[slice(p.y)];
        *r = r.max((*p - middle).with_y(0.0).length());
    }
    for c in list {
        if rng.f() < s.lost {
            continue;
        }
        let moved = if s.lost > 0.0 { rooted(c, limbs) } else { None };
        if s.lost > 0.0 && moved.is_none() {
            continue;
        }
        let c = moved.as_ref().unwrap_or(c);
        // Same shape first, then chance
        let shape = |h: Vec3| vec2((h.y / h.x).ln(), (h.z / h.x).ln());
        let (at, e) = atlas
            .examples
            .iter()
            .enumerate()
            .min_by(|a, b| {
                let score = |e: &Example| shape(e.h).distance(shape(c.h));
                (score(a.1) + 0.0).total_cmp(&score(b.1))
            })
            .map(|(i, e)| if rng.f() < 0.4 { let j = rng.below(EXAMPLES); (j, &atlas.examples[j]) } else { (i, e) })
            .expect("an atlas has examples");
        let away = (c.c - middle).with_y(0.0);
        let depth = (away.length() / reach[slice(c.c.y)]).min(1.0);
        let height = ((c.c.y - lo.y) / (hi.y - lo.y)).clamp(0.0, 1.0);
        let shade = (0.25 + 0.75 * depth.powf(1.3)).max(height * height) * (0.75 + 0.25 * height);
        let whole = vec2((shade * 7.0).round().clamp(0.0, 7.0), rng.below(8) as f32);
        let mirror = if rng.f() < 0.5 { -1.0 } else { 1.0 };
        for side in 0..2 {
            let (right, half) = if side == 0 { (c.s, vec2(c.h.y, c.h.x)) } else { (-c.n, vec2(c.h.z, c.h.x)) };
            let cell = at * 2 + side;
            let origin = vec2((cell % CELLS) as f32, (cell / CELLS) as f32);
            let base = out.pos.len() as u32;
            let ring = &e.outline[side];
            for q in ring {
                let p = c.c + right * q.x * half.x * mirror + c.u * q.y * half.y;
                let heart = if s.conifer {
                    vec3(middle.x, p.y - 0.35 * (p - middle).with_y(0.0).length() - 0.1, middle.z)
                } else {
                    vec3(middle.x, lo.y + (middle.y - lo.y) * 0.7, middle.z)
                };
                let n = ((p - heart).normalize_or(Vec3::Y) + Vec3::Y * 0.15 + c.n * 0.2).normalize();
                out.push(p, n, (origin + vec2(q.x + 1.0, 1.0 - q.y) * 0.5) / CELLS as f32 + whole);
            }
            for k in 1..ring.len() as u32 - 1 {
                out.idx.extend(if mirror > 0.0 { [base, base + k, base + k + 1] } else { [base, base + k + 1, base + k] });
            }
        }
    }
    out
}

fn merged(raw: &Raw, node: &str, mats: &[&str]) -> Vec<(usize, MeshData)> {
    let mut out: Vec<(usize, MeshData)> = Vec::new();
    for (mat, m) in raw.nodes.iter().filter(|n| n.0.ends_with(node)).flat_map(|n| &n.1) {
        if mats.iter().any(|n| raw.mats[*mat].name.ends_with(n)) {
            out.push((*mat, m.clone()));
        }
    }
    out
}

/// These scans stand on a disc of the sand they grew in. It goes, and the foot reaches into whatever ground there is.
fn lift_out(m: &mut MeshData) {
    const SAND: f32 = 0.05;
    const FOOT: f32 = 0.2;
    let idx = std::mem::take(&mut m.idx);
    for t in idx.as_chunks::<3>().0 {
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let up = (b - a).cross(c - a).normalize_or_zero().y;
        if (a.y + b.y + c.y) / 3.0 > if up > 0.5 { SAND * 1.3 } else { SAND * 0.6 } {
            m.idx.extend(t);
        }
    }
    for p in &mut m.pos {
        p.y -= 0.34 * ((FOOT - p.y) / (FOOT - SAND)).clamp(0.0, 1.0);
    }
}

fn grow(k: &Kind, s: &Species, raw: &Raw, atlas: &Atlas) -> Plant {
    let twigs = raw.pick(k.node, s.twigs);
    let points = points(&twigs);
    let mut rng = Rng::from_name(k.name);
    // Young trees have no dead limbs yet, and one mesh less.
    let wood = if k.height < 6.0 { &s.wood[..1] } else { s.wood };
    let mut full = merged(raw, k.node, wood);
    if s.scan.starts_with("island_tree") {
        full.iter_mut().for_each(|p| lift_out(&mut p.1));
    }
    let total: usize = full.iter().map(|p| p.1.idx.len()).sum();
    let wood: Vec<Vec<(usize, MeshData)>> = k
        .wood
        .iter()
        .map(|t| full.iter().map(|(mat, m)| (*mat, simplify(m, (t * m.idx.len()).div_ceil(total)))).collect())
        .collect();
    // What is left of the limbs up close, without the foot: nothing sprouts from the roots.
    let limbs: Vec<Vec3> = if s.lost > 0.0 { wood[0].iter().flat_map(|p| p.1.idx.chunks(3).map(|t| (p.1.pos[t[0] as usize] + p.1.pos[t[1] as usize] + p.1.pos[t[2] as usize]) / 3.0)).collect() } else { Vec::new() };
    let top = limbs.iter().fold(0.0f32, |a, p| a.max(p.y));
    let limbs: Vec<Vec3> = limbs.into_iter().filter(|p| p.y > top * 0.35).collect();
    let cards: Vec<MeshData> = k
        .clusters
        .iter()
        .map(|&n| {
            let at = centres(&points, n, s.flat, &mut rng);
            cards(&clusters(&points, &at, s.flat), atlas, s, &points, &limbs, &mut rng)
        })
        .collect();
    let bounds = |m: &MeshData| m.bounds();
    let (lo, hi) = wood[0].iter().map(|p| bounds(&p.1)).chain([bounds(&cards[0])]).fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |a, b| (a.0.min(b.0), a.1.max(b.1)));
    // A bare tree is measured with the twigs the scan had, so its trunk stays as thick as its collision box.
    let tip = if limbs.is_empty() { hi.y } else { points.pos.iter().fold(hi.y, |a, p| a.max(p.y)) };
    let scale = k.height / tip;
    let mut plant = Plant { wood, cards, far: MeshData::default(), sphere: [0.0; 4] };
    let m = Affine3A::from_scale(Vec3::splat(scale));
    plant.wood.iter_mut().flatten().for_each(|p| p.1.transform(&m));
    plant.cards.iter_mut().for_each(|c| c.transform(&m));
    let (lo, hi) = (lo * scale, hi * scale);
    plant.sphere = ((lo + hi) * 0.5).extend(0.0).to_array();
    plant
}

/// Half width and height of the picture of a whole plant. It stands on y = 0.
fn far_size(p: &Plant) -> (f32, f32) {
    let all = p.wood[0].iter().map(|w| &w.1).chain([&p.cards[0]]);
    let (r, h) = all.flat_map(|m| &m.pos).fold((0.0f32, 0.0f32), |(r, h), p| (r.max(p.with_y(0.0).length()), h.max(p.y)));
    (r * 1.02, h * 1.02)
}

fn far_picture(p: &Plant, raw: &Raw, atlas: &Atlas, view: usize) -> Baked {
    let (r, h) = far_size(p);
    let toward = azimuth(view);
    let right = Vec3::Y.cross(toward);
    let turn = Mat3::from_cols(right, Vec3::Y, toward).transpose();
    let to = Affine3A::from_mat3_translation(Mat3::from_diagonal(vec3(0.5 / r, -1.0 / h, 1.0)) * turn, vec3(0.5, 1.0, 0.0));
    let mut canvas = Canvas::new(FAR_W, FAR_H, 6);
    let all = |m: &MeshData| (0..m.idx.len() as u32 / 3).collect::<Vec<_>>();
    for (mat, m) in &p.wood[0] {
        canvas.draw(m, &all(m), &raw.mats[*mat].tex, &to, turn, false, (-r * 1.5, r * 0.4));
    }
    canvas.draw(&p.cards[0], &all(&p.cards[0]), &atlas.tex, &to, turn, true, (-r * 1.5, r * 0.4));
    canvas.resolve()
}

fn azimuth(view: usize) -> Vec3 {
    let a = view as f32 / VIEWS as f32 * std::f32::consts::TAU;
    vec3(a.sin(), 0.0, a.cos())
}

/// One upright quad per direction. The vertex shader keeps the one that faces the viewer.
fn far_mesh(p: &Plant, row: usize) -> MeshData {
    let (r, h) = far_size(p);
    let mut m = MeshData::default();
    let cell = vec2(FAR_W as f32, FAR_H as f32) / ATLAS as f32;
    let origin = vec2((row % 2 * VIEWS) as f32, (row / 2) as f32) * cell;
    for view in 0..VIEWS {
        let toward = azimuth(view);
        let right = Vec3::Y.cross(toward);
        let base = m.pos.len() as u32;
        for (x, y) in [(0.0f32, 0.0f32), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0)] {
            let uv = origin + vec2(view as f32 + 0.01 + x * 0.98, 1.0 - y) * cell;
            m.push(right * (x * 2.0 - 1.0) * r + Vec3::Y * y * h, toward, uv);
        }
        m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
    }
    m
}

struct Garden {
    plants: HashMap<&'static str, Plant>,
    atlases: HashMap<&'static str, (Image, Image)>,
    bark: HashMap<(&'static str, usize), MatId>,
}

static GARDEN: OnceLock<Garden> = OnceLock::new();

pub fn init() -> Result<()> {
    if GARDEN.get().is_none() {
        let _ = GARDEN.set(plant_all()?);
    }
    Ok(())
}

fn garden() -> &'static Garden {
    GARDEN.get().expect("flora::init ran")
}

fn plant_all() -> Result<Garden> {
    let mut scans: Vec<&str> = SPECIES.iter().map(|s| s.scan).collect();
    scans.dedup();
    let raws: HashMap<&str, Raw> = scans.par_iter().map(|&id| Ok((id, Raw::load(id)?))).collect::<Result<_>>()?;
    let atlases: HashMap<&str, Atlas> = SPECIES.par_iter().map(|s| (s.name, bake_atlas(s, &raws[s.scan]))).collect();
    let species = |k: &Kind| SPECIES.iter().find(|s| s.name == k.species).expect("kinds name a species");
    let mut plants: Vec<Plant> = KINDS
        .par_iter()
        .map(|k| {
            let s = species(k);
            grow(k, s, &raws[s.scan], &atlases[s.name])
        })
        .collect();
    let views: Vec<Baked> = (0..KINDS.len() * VIEWS)
        .into_par_iter()
        .map(|i| {
            let s = species(&KINDS[i / VIEWS]);
            far_picture(&plants[i / VIEWS], &raws[s.scan], &atlases[s.name], i % VIEWS)
        })
        .collect();
    let mut sheet = Sheet::new(ATLAS, ATLAS);
    for (i, b) in views.iter().enumerate() {
        let (row, view) = (i / VIEWS, i % VIEWS);
        sheet.put((row % 2 * VIEWS + view) * FAR_W, row / 2 * FAR_H, b, [1.0; 3], 1.0);
    }
    for (i, p) in plants.iter_mut().enumerate() {
        p.far = far_mesh(p, i);
        let c = Vec3::from_slice(&p.sphere);
        let all = p.wood.iter().flatten().map(|w| &w.1).chain(&p.cards).chain([&p.far]);
        p.sphere[3] = all.flat_map(|m| &m.pos).map(|v| v.distance(c)).fold(0.0, f32::max) * 1.001;
    }
    let mut images: HashMap<&'static str, (Image, Image)> = HashMap::from([("far", sheet.images())]);
    let leaf = |name: &str, plant: u32| {
        Mat::register(Mat {
            name: format!("flora_{name}"),
            base: Some(format!("bake:{name}:base")),
            normal: Some(format!("bake:{name}:nor")),
            metallic: 0.0,
            rough: 0.8,
            cutoff: 0.4,
            double: true,
            plant,
            ..Mat::default()
        })
    };
    leaf("far", FLAG_PLANT | FLAG_IMPOSTOR);
    let mut bark = HashMap::new();
    for s in SPECIES {
        leaf(s.name, FLAG_PLANT | FLAG_CARD);
        for (i, m) in raws[s.scan].mats.iter().enumerate() {
            bark.insert((s.scan, i), Mat::register(Mat {
                name: format!("flora_bark_{}", m.name),
                base: Some(format!("file:{}", m.diff)),
                normal: Some(format!("file:{}", m.diff.replace("_diff_", "_nor_gl_"))),
                metallic: 0.0,
                rough: 0.9,
                plant: FLAG_PLANT,
                ..Mat::default()
            }));
        }
    }
    for (name, a) in atlases {
        images.insert(name, (a.base, a.nor));
    }
    Ok(Garden { plants: KINDS.iter().map(|k| k.name).zip(plants).collect(), atlases: images, bark })
}

/// `<atlas>:<base|nor>`
pub fn image(key: &str) -> Result<Image> {
    let bad = || Error::new(format!("bad baked texture '{key}'"));
    let (name, map) = key.split_once(':').ok_or_else(bad)?;
    let (base, nor) = garden().atlases.get(name).ok_or_else(bad)?;
    Ok(if map == "nor" { nor.clone() } else { base.clone() })
}

impl B {
    /// Creeper on a wall that faces +z: 3 m wide, 2.6 m high, denser towards the ground.
    pub fn ivy(&mut self) -> &mut Self {
        let mut rng = Rng::new(5);
        let mut levels = vec![MeshData::default(), MeshData::default(), MeshData::default()];
        for i in 0..64 {
            let y = 2.5 * rng.f().powf(1.35);
            let x = rng.range(-1.35, 1.35) * (1.0 - 0.45 * y / 2.6);
            let size = rng.range(0.24, 0.42);
            let up = Mat3::from_rotation_z(rng.range(-1.1, 1.1)) * Vec3::Y;
            let tilt = rng.range(-0.35, 0.35);
            let right = (up.cross(Vec3::Z) + Vec3::Z * tilt).normalize();
            let c = vec3(x, y + 0.1, 0.05 + 0.1 * rng.f());
            let cell = rng.below(EXAMPLES) * 2;
            let origin = vec2((cell % CELLS) as f32, (cell / CELLS) as f32) + 0.004;
            let whole = vec2(rng.range(0.0, 4.4).round(), rng.below(8) as f32);
            for (level, m) in levels.iter_mut().enumerate() {
                if i % (1 << level) != 0 {
                    continue;
                }
                let s = size * [1.0, 1.35, 1.8][level];
                let base = m.pos.len() as u32;
                for (u, v) in [(-1.0f32, -1.0f32), (1.0, -1.0), (1.0, 1.0), (-1.0, 1.0)] {
                    let uv = (origin + vec2(u + 1.0, 1.0 - v) * 0.496) / CELLS as f32 + whole;
                    m.push(c + right * u * s + up * v * s, (Vec3::Z + right * u * 0.4 + up * v * 0.4).normalize(), uv);
                }
                m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
            }
        }
        levels.push(MeshData::default());
        let mut levels = levels.into_iter();
        let mesh = levels.next().unwrap_or_default();
        self.ready.push(Part { mat: Mat::by_name("flora_taaibos"), mesh, bone: None, levels: levels.zip([0.04, 0.09, 0.4]).collect(), sphere: Some([0.0, 1.4, 0.0, 2.6]) });
        self
    }

    /// Adds a plant with all its levels.
    pub fn plant(&mut self, name: &str) -> &mut Self {
        let kind = KINDS.iter().find(|k| k.name == name).unwrap_or_else(|| panic!("no plant '{name}'"));
        let scan = SPECIES.iter().find(|s| s.name == kind.species).expect("kinds name a species").scan;
        let plant = &garden().plants[name];
        let part = |mat: MatId, meshes: Vec<MeshData>| {
            let mut meshes = meshes.into_iter();
            Part { mat, mesh: meshes.next().unwrap_or_default(), bone: None, levels: meshes.zip(ERRORS).collect(), sphere: Some(plant.sphere) }
        };
        for i in 0..plant.wood[0].len() {
            let mut levels: Vec<MeshData> = plant.wood.iter().map(|w| w[i].1.clone()).collect();
            levels.push(MeshData::default());
            self.ready.push(part(garden().bark[&(scan, plant.wood[0][i].0)], levels));
        }
        let mut levels = plant.cards.clone();
        levels.push(MeshData::default());
        self.ready.push(part(Mat::by_name(&format!("flora_{}", kind.species)), levels));
        let none = MeshData::default;
        self.ready.push(part(Mat::by_name("flora_far"), vec![none(), none(), none(), plant.far.clone()]));
        self
    }
}
