//! Gives a model one texture set of its own: unwraps it, then paints every texel from its
//! material with worn edges, dirt in the corners and fine relief. Keys: `bake:<model>:<diff|nor|arm>`.

use std::collections::{BTreeMap, HashMap};
use std::f32::consts::{PI, TAU};
use std::sync::{Arc, LazyLock, Mutex, OnceLock, RwLock};

use cooker::scene::{Image, Skin};
use glam::{Vec2, Vec3, vec2, vec3};
use rayon::prelude::*;

use crate::mats::{Mat, MatId};
use crate::mb::{MeshData, Model, Part};
use crate::noise::{fbm, hash_bytes, noise, worley};
use crate::tex::{linear_to_srgb, srgb_to_linear};
use crate::{Error, Result, tex};

/// Bump when the painting changes.
const VERSION: u64 = 3;
/// Empty texels around every chart.
const PAD: f32 = 3.0;

/// Extra relief and colour, evaluated in the bind pose.
pub type Paint = Arc<dyn Fn(Vec3, Vec3) -> Touch + Send + Sync>;

/// What a `Paint` does to a point.
#[derive(Clone, Copy)]
pub struct Touch {
    /// Metres
    pub height: f32,
    pub tint: Vec3,
    pub rough: f32,
}

pub struct Options {
    pub size: u32,
    /// 0 fresh from the shop, 1 used for years.
    pub wear: f32,
    /// More texels for what is close to the eye.
    pub near: bool,
    /// With the version of what it does, for the cache.
    pub paint: Option<(Paint, u64)>,
}

impl Options {
    pub fn new(size: u32, wear: f32) -> Self {
        Self { size, wear, near: true, paint: None }
    }
}

/// Something cut or pressed into the surface.
#[derive(Clone, Debug)]
pub enum Mark {
    /// Line through the points as seen from the side (z, y), on faces that look sideways.
    Side { path: Vec<Vec2>, width: f32, depth: f32 },
    /// The same seen from above (z, x), on faces that look up or down.
    Top { path: Vec<Vec2>, width: f32, depth: f32 },
    /// Little pyramids within a box.
    Checker { lo: Vec3, hi: Vec3, pitch: f32, depth: f32 },
    /// Rings around an axis along z at height y.
    Rings { y: f32, z0: f32, z1: f32, pitch: f32, depth: f32 },
}

impl Mark {
    /// Height in metres, below zero for cuts.
    fn depth(&self, p: Vec3, n: Vec3) -> f32 {
        let line = |path: &[Vec2], q: Vec2, width: f32| {
            let near = path
                .windows(2)
                .map(|w| {
                    let d = w[1] - w[0];
                    q.distance(w[0] + d * ((q - w[0]).dot(d) / d.length_squared().max(1e-12)).clamp(0.0, 1.0))
                })
                .fold(f32::INFINITY, f32::min);
            smooth(width * 0.5 + 0.000_25, width * 0.5 - 0.000_15, near)
        };
        match self {
            Self::Side { path, width, depth } if n.x.abs() > 0.6 => -depth * line(path, vec2(p.z, p.y), *width),
            Self::Top { path, width, depth } if n.y.abs() > 0.6 => -depth * line(path, vec2(p.z, p.x), *width),
            Self::Checker { lo, hi, pitch, depth } => {
                let m = (p - *lo).min(*hi - p).min_element();
                if m <= 0.0 {
                    return 0.0;
                }
                // Diagonal grooves in the two directions along the surface
                let (u, v) = if n.x.abs() > 0.55 { (p.z, p.y) } else if n.y.abs() > 0.55 { (p.z, p.x) } else { (p.x, p.y) };
                let saw = |t: f32| ((t / pitch).rem_euclid(1.0) - 0.5).abs() * 2.0;
                -depth * saw(u * 0.8 + v * 0.6).max(saw(u * 0.8 - v * 0.6)).powi(2) * smooth(0.0, 0.0008, m)
            }
            Self::Rings { y, z0, z1, pitch, depth } if p.z < *z0 && p.z > *z1 && (p.y - y).hypot(p.x) < 0.08 => {
                -depth * ((p.z / pitch * TAU).cos() * 0.5 + 0.5).powi(3)
            }
            _ => 0.0,
        }
    }
}

#[derive(Clone, Copy, PartialEq, Debug)]
enum Finish {
    Metal,
    Paint,
    Rust,
    Wood,
    Leather,
    Cloth,
    Rope,
    Plastic,
    Stone,
    Skin,
    Bone,
    Raw,
}

fn finish(m: &Mat) -> Finish {
    let starts = |list: &[&str]| list.iter().any(|p| m.name.starts_with(p));
    if starts(&["gunmetal", "steel", "iron_raw", "titanium", "copper", "brass", "gold"]) {
        Finish::Metal
    } else if starts(&["paint_", "container"]) {
        Finish::Paint
    } else if starts(&["rust", "sheet", "corrugated", "tread", "grate"]) {
        Finish::Rust
    } else if starts(&["wood", "plank", "plywood", "bark", "osb"]) {
        Finish::Wood
    } else if starts(&["leather"]) {
        Finish::Leather
    } else if starts(&["rope"]) {
        Finish::Rope
    } else if starts(&["linen", "cotton", "canvas", "burlap", "wool", "denim", "neoprene", "hazmat", "neutral_cloth"]) {
        Finish::Cloth
    } else if starts(&["plastic", "composite", "rubber", "ceramic"]) {
        Finish::Plastic
    } else if starts(&["bone", "tooth"]) {
        Finish::Bone
    } else if starts(&["rock", "stone_", "flint", "crystal", "ore_"]) {
        Finish::Stone
    } else if starts(&["skin"]) {
        Finish::Skin
    } else {
        Finish::Raw
    }
}

/// Lights, glass, decals and masked materials stay as they are.
fn bakeable(m: &Mat) -> bool {
    m.cutoff == 0.0
        && m.emissive == [0.0; 3]
        && m.emissive_tex.is_none()
        && !m.double
        && !["glass", "lens", "water", "ice", "label", "screen", "scan_", "hero_", "solar"].iter().any(|p| m.name.starts_with(p))
}

struct Tri {
    p: [Vec3; 3],
    n: [Vec3; 3],
    /// In metres, before the material's repeat.
    uv: [Vec2; 3],
    mat: MatId,
    /// Texel position of each corner.
    at: [Vec2; 3],
    chart: u32,
    /// Direction of growing x in the texture.
    axis: Vec3,
}

struct Job {
    size: u32,
    wear: f32,
    seed: u32,
    tris: Vec<Tri>,
    /// Everything that casts occlusion.
    bvh: Bvh,
    paint: Option<Paint>,
    marks: Vec<Mark>,
    stamp: u64,
    done: OnceLock<[Arc<Image>; 3]>,
}

static WORKERS: LazyLock<rayon::ThreadPool> = LazyLock::new(|| rayon::ThreadPoolBuilder::new().build().expect("threads"));
static JOBS: LazyLock<RwLock<HashMap<String, Arc<Job>>>> = LazyLock::new(Default::default);
type Slot = Arc<OnceLock<Arc<Image>>>;
static SOURCES: LazyLock<Mutex<HashMap<String, Slot>>> = LazyLock::new(Default::default);

fn job(key: &str) -> Result<(Arc<Job>, usize)> {
    let bad = || Error::new(format!("nothing baked as '{key}'"));
    let (name, map) = key.split_once(':').ok_or_else(bad)?;
    let map = ["diff", "nor", "arm"].iter().position(|m| *m == map).ok_or_else(bad)?;
    let job = JOBS.read().expect("no panics while locked").get(name).cloned().ok_or_else(bad)?;
    Ok((job, map))
}

/// Cache key of a baked map, known without painting it.
pub fn stamp(key: &str) -> Result<u64> {
    Ok(job(key)?.0.stamp)
}

pub fn image(key: &str) -> Result<Image> {
    let (job, map) = job(key)?;
    // A waiting rayon worker could pick up another map of this model and wait for itself, so
    // painting has its own workers and this thread just sleeps.
    let maps = job.done.get_or_init(|| {
        std::thread::scope(|s| s.spawn(|| {
            let sources = job.sources();
            WORKERS.install(|| job.paint_all(&sources).map(Arc::new))
        }).join().expect("painting works"))
    });
    Ok(maps[map].as_ref().clone())
}

/// Not for the workers: it waits for them.
fn source(key: &str) -> Arc<Image> {
    let slot = SOURCES.lock().expect("no panics while locked").entry(key.into()).or_default().clone();
    slot.get_or_init(|| Arc::new(WORKERS.install(|| tex::load(key)).unwrap_or_else(|e| panic!("{key}: {e}")))).clone()
}

/// Replaces the bakeable parts of `model` by parts sharing one painted material.
pub fn bake(model: &mut Model, o: Options) {
    let (take, keep): (Vec<Part>, Vec<Part>) = std::mem::take(&mut model.parts).into_iter().partition(|p| bakeable(Mat::get(p.mat)));
    model.parts = keep;
    if take.is_empty() {
        return;
    }
    let mut hash = format!("{:?}", model.marks).into_bytes();
    // Triangle, its part and its vertices there
    let mut tris: Vec<(Tri, usize, [usize; 3])> = Vec::new();
    for (i, part) in take.iter().enumerate() {
        let (m, mat) = (&part.mesh, Mat::get(part.mat));
        hash.extend(format!("{mat:?}").bytes());
        for t in m.idx.as_chunks::<3>().0 {
            let v = t.map(|i| i as usize);
            let p = v.map(|v| m.pos[v]);
            if (p[1] - p[0]).cross(p[2] - p[0]).length() < 1e-10 {
                continue;
            }
            let n = v.map(|v| m.nrm[v]);
            let uv = v.map(|v| m.uv[v] * mat.tile);
            for k in 0..3 {
                for f in p[k].to_array().into_iter().chain(n[k].to_array()).chain(uv[k].to_array()) {
                    hash.extend(f.to_bits().to_le_bytes());
                }
            }
            tris.push((Tri { p, n, uv, mat: part.mat, at: [Vec2::ZERO; 3], chart: 0, axis: Vec3::X }, i, v));
        }
    }
    let others = model.parts.iter().filter(|p| Mat::get(p.mat).cutoff == 0.0).flat_map(|p| {
        p.mesh.idx.as_chunks::<3>().0.iter().map(|t| t.map(|i| p.mesh.pos[i as usize]))
    });
    let bvh = Bvh::new(tris.iter().map(|t| t.0.p).chain(others).collect());
    // Whatever lies inside something else is never seen.
    if o.paint.is_none() {
        tris = tris.into_par_iter().filter(|t| !bvh.buried(&t.0.p)).collect();
    }
    let from: Vec<(usize, [usize; 3])> = tris.iter().map(|t| (t.1, t.2)).collect();
    let mut tris: Vec<Tri> = tris.into_iter().map(|t| t.0).collect();
    let charts = unwrap(&mut tris, &from);
    pack(&mut tris, &charts, &o);

    let name = model.name.clone();
    let mat = Mat::register(Mat {
        name: format!("bake_{name}"),
        base: Some(format!("worn:{name}:diff")),
        mr: Some(format!("worn:{name}:arm")),
        normal: Some(format!("worn:{name}:nor")),
        ..Mat::default()
    });
    // One part per bone, corners shared where chart and source vertex agree
    let skinned: Vec<Option<u32>> = take.iter().filter(|p| !p.mesh.skin.is_empty()).map(|p| p.bone).collect();
    let mut parts: BTreeMap<Option<u32>, (MeshData, HashMap<(usize, usize, u32), u32>)> = BTreeMap::new();
    for (t, (part, v)) in tris.iter().zip(&from) {
        let src = &take[*part];
        let (mesh, seen) = parts.entry(src.bone).or_default();
        for k in 0..3 {
            let at = *seen.entry((*part, v[k], t.chart)).or_insert_with(|| {
                if skinned.contains(&src.bone) {
                    mesh.skin.push(src.mesh.skin.get(v[k]).copied().unwrap_or(Skin { bones: [0; 4], weights: [255, 0, 0, 0] }));
                }
                mesh.push(t.p[k], t.n[k], t.at[k] / o.size as f32)
            });
            mesh.idx.push(at);
        }
    }
    model.parts.extend(parts.into_iter().map(|(bone, (mesh, _))| Part { mat, mesh, bone }));

    let version = o.paint.as_ref().map_or(0, |p| p.1);
    hash.extend([u64::from(o.size), u64::from(o.wear.to_bits()), VERSION, version, u64::from(o.near)].iter().flat_map(|v| v.to_le_bytes()));
    let job = Job {
        size: o.size, wear: o.wear, seed: hash_bytes(name.as_bytes()) as u32 & 0xffff,
        tris, bvh, marks: std::mem::take(&mut model.marks), paint: o.paint.map(|p| p.0), stamp: hash_bytes(&hash), done: OnceLock::new(),
    };
    JOBS.write().expect("no panics while locked").insert(name, Arc::new(job));
}

struct Chart {
    tris: Vec<usize>,
    x: Vec3,
    y: Vec3,
    lo: Vec2,
    size: Vec2,
}

/// Groups neighbours that face about the same way and lays each group flat.
fn unwrap(tris: &mut [Tri], from: &[(usize, [usize; 3])]) -> Vec<Chart> {
    let key = |p: Vec3| (p * 50_000.0).round().as_ivec3().to_array();
    let mut edges: HashMap<_, Vec<usize>> = HashMap::new();
    let side = |t: &Tri, k: usize| {
        let (a, b) = (key(t.p[k]), key(t.p[(k + 1) % 3]));
        if a < b { (a, b) } else { (b, a) }
    };
    for (i, t) in tris.iter().enumerate() {
        for k in 0..3 {
            edges.entry(side(t, k)).or_default().push(i);
        }
    }
    let faces: Vec<Vec3> = tris.iter().map(|t| (t.p[1] - t.p[0]).cross(t.p[2] - t.p[0]) * 0.5).collect();
    let mut order: Vec<usize> = (0..tris.len()).collect();
    order.sort_by(|&a, &b| faces[b].length_squared().total_cmp(&faces[a].length_squared()).then(a.cmp(&b)));
    let mut owner = vec![u32::MAX; tris.len()];
    let mut charts = Vec::new();
    for seed in order {
        if owner[seed] != u32::MAX {
            continue;
        }
        let id = charts.len() as u32;
        let (mut list, mut sum) = (vec![seed], faces[seed]);
        owner[seed] = id;
        let first = faces[seed].normalize_or(Vec3::Y);
        let mut next = 0;
        while next < list.len() {
            let i = list[next];
            next += 1;
            for k in 0..3 {
                for &j in &edges[&side(&tris[i], k)] {
                    if owner[j] != u32::MAX || from[j].0 != from[i].0 {
                        continue;
                    }
                    let n = faces[j].normalize_or(Vec3::ZERO);
                    if n.dot(sum.normalize_or(first)) > 0.6 && n.dot(first) > 0.45 {
                        owner[j] = id;
                        sum += faces[j];
                        list.push(j);
                    }
                }
            }
        }
        // The turn with the smallest box
        let n = sum.normalize_or(first);
        let u0 = n.any_orthonormal_vector();
        // Right-handed the way textures are: x right, y down, seen from outside
        let w0 = u0.cross(n);
        let boxed = |a: f32| {
            let (s, c) = a.sin_cos();
            let (x, y) = (u0 * c + w0 * s, w0 * c - u0 * s);
            let (mut lo, mut hi) = (Vec2::INFINITY, Vec2::NEG_INFINITY);
            for p in list.iter().flat_map(|&i| tris[i].p) {
                let q = vec2(p.dot(x), p.dot(y));
                (lo, hi) = (lo.min(q), hi.max(q));
            }
            (x, y, lo, hi - lo)
        };
        let best = (0..24)
            .map(|i| boxed(i as f32 / 24.0 * PI))
            .filter(|b| b.3.x >= b.3.y * 0.999)
            .min_by(|a, b| (a.3.x * a.3.y).total_cmp(&(b.3.x * b.3.y)))
            .unwrap_or_else(|| boxed(0.0));
        charts.push(Chart { tris: list, x: best.0, y: best.1, lo: best.2, size: best.3 });
    }
    for (t, c) in tris.iter_mut().zip(owner) {
        t.chart = c;
    }
    charts
}

/// Finds the largest scale at which all charts fit and places them.
fn pack(tris: &mut [Tri], charts: &[Chart], o: &Options) {
    let side = o.size as f32;
    let density: Vec<f32> = charts
        .iter()
        .map(|c| if o.near { 1.0 - 0.45 * ((-tris[c.tris[0]].p[0].z - 0.12) / 0.7).clamp(0.0, 1.0) } else { 1.0 })
        .collect();
    let mut order: Vec<usize> = (0..charts.len()).collect();
    order.sort_by(|&a, &b| (charts[b].size.y * density[b]).total_cmp(&(charts[a].size.y * density[a])).then(a.cmp(&b)));
    let place = |scale: f32| -> Option<Vec<Vec2>> {
        let mut at = vec![Vec2::ZERO; charts.len()];
        // (y, height, used width)
        let mut shelves: Vec<(f32, f32, f32)> = Vec::new();
        let mut top = 0.0;
        for &i in &order {
            let s = (charts[i].size * density[i] * scale + PAD * 2.0).ceil();
            if s.x > side {
                return None;
            }
            let k = match shelves.iter().position(|h| h.1 >= s.y && h.2 + s.x <= side) {
                Some(k) => k,
                None if top + s.y > side => return None,
                None => {
                    shelves.push((top, s.y, 0.0));
                    top += s.y;
                    shelves.len() - 1
                }
            };
            at[i] = vec2(shelves[k].2, shelves[k].0);
            shelves[k].2 += s.x;
        }
        Some(at)
    };
    let (mut lo, mut hi) = (0.0, 9000.0);
    let mut best = None;
    for _ in 0..24 {
        let mid = (lo + hi) * 0.5;
        if let Some(at) = place(mid) {
            best = Some((mid, at));
            lo = mid;
        } else {
            hi = mid;
        }
    }
    let (scale, at) = best.unwrap_or_else(|| panic!("{} charts don't fit {}", charts.len(), o.size));
    for t in tris {
        let (i, c) = (t.chart as usize, &charts[t.chart as usize]);
        t.axis = c.x;
        t.at = t.p.map(|p| at[i] + PAD + (vec2(p.dot(c.x), p.dot(c.y)) - c.lo) * density[i] * scale);
    }
}

#[derive(Clone, Copy)]
struct Texel {
    tri: u32,
    w: Vec3,
}

const NOTHING: u32 = u32::MAX;

struct Surface {
    albedo: Vec3,
    rough: f32,
    metal: f32,
}

/// A material's maps, ready to sample.
struct Source {
    mat: &'static Mat,
    finish: Finish,
    /// Flat colours get their detail from noise only.
    plain: bool,
    base: Option<Arc<Image>>,
    mr: Option<Arc<Image>>,
    nor: Option<Arc<Image>>,
}

impl Job {
    fn texels(&self) -> Vec<Texel> {
        let n = self.size as i32;
        let mut out = vec![Texel { tri: NOTHING, w: Vec3::ZERO }; (n * n) as usize];
        // Exact coverage first, then a rim of half covered texels.
        for grow in [0.0f32, 0.75] {
            for (i, t) in self.tris.iter().enumerate() {
                let [a, b, c] = t.at;
                let area = (b - a).perp_dot(c - a);
                if area.abs() < 1e-9 {
                    continue;
                }
                let lo = (a.min(b).min(c) - grow - 0.5).floor().max(Vec2::ZERO).as_ivec2();
                let hi = (a.max(b).max(c) + grow + 0.5).ceil().as_ivec2().min(glam::IVec2::splat(n - 1));
                // Barycentric weight per texel of distance to each edge
                let slack = [(c - b).length(), (a - c).length(), (b - a).length()].map(|l| -grow * l / area.abs());
                for y in lo.y..=hi.y {
                    for x in lo.x..=hi.x {
                        let q = vec2(x as f32 + 0.5, y as f32 + 0.5);
                        let w = vec3((b - q).perp_dot(c - q), (c - q).perp_dot(a - q), (a - q).perp_dot(b - q)) / area;
                        let texel = &mut out[(y * n + x) as usize];
                        if texel.tri == NOTHING && w.x >= slack[0] && w.y >= slack[1] && w.z >= slack[2] {
                            *texel = Texel { tri: i as u32, w };
                        }
                    }
                }
            }
        }
        out
    }

    fn sources(&self) -> HashMap<MatId, Source> {
        let mut ids: Vec<MatId> = self.tris.iter().map(|t| t.mat).collect();
        ids.sort_unstable();
        ids.dedup();
        ids
            .into_iter()
            .map(|id| {
                let mat = Mat::get(id);
                let plain = mat.base.as_deref() == Some("gen:grime:base");
                let get = |k: &Option<String>| if plain { None } else { k.as_ref().map(|k| source(k)) };
                (id, Source { mat, finish: finish(mat), plain, base: get(&mat.base), mr: get(&mat.mr), nor: get(&mat.normal) })
            })
            .collect()
    }

    fn paint_all(&self, sources: &HashMap<MatId, Source>) -> [Image; 3] {
        let texels = self.texels();
        let reach = (self.bvh.size() * 0.16).clamp(0.02, 0.12);
        // Openness, edge and the directions of the faces behind it
        let light: Vec<[f32; 5]> = texels
            .par_iter()
            .enumerate()
            .map(|(i, t)| {
                if t.tri == NOTHING {
                    return [1.0, 0.0, 0.0, 0.0, 0.0];
                }
                let tri = &self.tris[t.tri as usize];
                let (p, n) = (blend(&tri.p, t.w), tri.normal(t.w));
                let turn = hash_bytes(&(i as u64).to_le_bytes()) as u32 as f32 / u32::MAX as f32 * TAU;
                let (edge, to) = self.bvh.edge(p, n, turn, 0.0028, 14);
                [self.bvh.open(p, n, turn, reach, 20), edge, to.x, to.y, to.z]
            })
            .collect();
        let light = self.blur(&texels, &light, 2);
        let painted: Vec<[[u8; 4]; 3]> = texels
            .par_iter()
            .zip(&light)
            .map(|(t, l)| if t.tri == NOTHING { [[0; 4]; 3] } else { self.shade(t, *l, sources) })
            .collect();
        std::array::from_fn(|k| {
            let mut m: Vec<[u8; 4]> = painted.iter().map(|p| p[k]).collect();
            spread(&mut m, self.size as usize);
            Image { width: self.size, height: self.size, pixels: m.into_iter().flatten().collect() }
        })
    }

    /// Averages over neighbours in the same chart.
    fn blur(&self, texels: &[Texel], v: &[[f32; 5]], r: i32) -> Vec<[f32; 5]> {
        let n = self.size as i32;
        let chart = |i: usize| if texels[i].tri == NOTHING { NOTHING } else { self.tris[texels[i].tri as usize].chart };
        let mut now = v.to_vec();
        for step in [(1, 0), (0, 1)] {
            now = (0..now.len())
                .into_par_iter()
                .with_min_len(4096)
                .map(|i| {
                    let own = chart(i);
                    if own == NOTHING {
                        return now[i];
                    }
                    let (x, y) = (i as i32 % n, i as i32 / n);
                    let (mut sum, mut count) = ([0.0f32; 5], 0.0);
                    for d in -r..=r {
                        let (a, b) = (x + d * step.0, y + d * step.1);
                        if a < 0 || b < 0 || a >= n || b >= n || chart((b * n + a) as usize) != own {
                            continue;
                        }
                        let q = now[(b * n + a) as usize];
                        (0..5).for_each(|k| sum[k] += q[k]);
                        count += 1.0;
                    }
                    sum.map(|s| s / count)
                })
                .collect();
        }
        now
    }

    fn shade(&self, t: &Texel, [open, edge, x, y, z]: [f32; 5], sources: &HashMap<MatId, Source>) -> [[u8; 4]; 3] {
        let tri = &self.tris[t.tri as usize];
        let src = &sources[&tri.mat];
        let (p, n) = (blend(&tri.p, t.w), tri.normal(t.w));
        let uv = tri.uv[0] * t.w.x + tri.uv[1] * t.w.y + tri.uv[2] * t.w.z;
        let (gu, gv) = tri.gradients();
        // The frame the game's shader will rebuild
        let tx = (tri.axis - n * n.dot(tri.axis)).normalize_or(n.any_orthonormal_vector());
        let ty = n.cross(tx);

        // Edges catch the light as if they were rounded.
        let soft = if self.paint.is_none() { (n + vec3(x, y, z) * 1.5).normalize_or(n) } else { n };
        let mut nn = soft;
        if let Some(map) = &src.nor {
            let q = sample(map, uv / src.mat.tile, false);
            let q = vec2(q[0] * 2.0 - 1.0, q[1] * 2.0 - 1.0) * src.mat.normal_scale;
            let a = (gu - n * n.dot(gu)).normalize_or(tx);
            let b = (-gv + n * n.dot(gv)).normalize_or(ty);
            nn = (soft * (1.0 - q.length_squared()).max(0.05).sqrt() + a * q.x + b * q.y).normalize();
        }
        let step = 0.00022;
        let height = |d: Vec3| {
            let q = p + d;
            relief(src, q, uv + vec2(d.dot(gu), d.dot(gv)), self.seed) + self.paint.as_ref().map_or(0.0, |f| f(q, n).height) + self.marks.iter().map(|m| m.depth(q, n)).sum::<f32>()
        };
        let h = height(Vec3::ZERO);
        let slope = (vec2(height(tx * step) - h, height(ty * step) - h) / step).clamp_length_max(1.2);
        nn = (nn - tx * slope.x - ty * slope.y).normalize_or(n);

        let mut s = self.colour(src, p, n, uv, open, edge);
        if let Some(c) = self.paint.as_ref().map(|f| f(p, n)) {
            s.albedo *= c.tint;
            s.rough += c.rough;
        }
        // Dirt settles in what is cut in.
        let cut: f32 = self.marks.iter().map(|m| m.depth(p, n)).sum();
        let filled = smooth(-0.000_05, -0.000_5, cut) * 0.62;
        s.albedo = s.albedo.lerp(vec3(0.02, 0.017, 0.014), filled);
        s.rough += (0.9 - s.rough) * filled;
        s.metal *= 1.0 - filled;
        let q = vec3(nn.dot(tx), nn.dot(ty), nn.dot(n)).normalize_or(Vec3::Z);
        let byte = |v: f32| (v.clamp(0.0, 1.0) * 255.0 + 0.5) as u8;
        [
            [byte(linear_to_srgb(s.albedo.x)), byte(linear_to_srgb(s.albedo.y)), byte(linear_to_srgb(s.albedo.z)), 255],
            [byte(q.x * 0.5 + 0.5), byte(q.y * 0.5 + 0.5), byte(q.z * 0.5 + 0.5), 255],
            [byte(open), byte(s.rough), byte(s.metal), 255],
        ]
    }

    fn colour(&self, src: &Source, p: Vec3, n: Vec3, uv: Vec2, open: f32, edge: f32) -> Surface {
        let m = src.mat;
        let texel = src.base.as_ref().map_or([1.0; 4], |i| sample(i, uv / m.tile, true));
        let mr = src.mr.as_ref().map_or([1.0; 4], |i| sample(i, uv / m.tile, false));
        let mut c = Vec3::from_slice(&texel) * Vec3::from(m.tint);
        let mut rough = mr[1] * m.rough;
        let mut metal = mr[2] * m.metallic;
        let s = self.seed;
        let broad = fbm(p * 14.0, 4, 0, s) * 0.5 + 0.5;
        let fine = fbm(p * 130.0, 4, 0, s ^ 7) * 0.5 + 0.5;
        let grain = noise(p * 900.0, 0, s ^ 11);
        // Where hands, holsters and rocks rub. Curves count less than corners.
        let raw = (edge * 2.6 - 0.22).max(0.0);
        let bias = (fine - 0.5) * 1.1 + (broad - 0.5) * 0.9;
        let worn = |from: f32| smooth(from, from + 0.35, raw * (0.35 + self.wear) + bias * raw.min(0.6)) * smooth(0.25, 0.6, open);
        let cut = scratched(p, n, s) * self.wear;
        // Fists leave grease around the grip.
        let held = smooth(0.13, 0.05, p.length()) * self.wear;
        let deep = smooth(0.72, 0.28, open + (fine - 0.5) * 0.25);
        let lum = c.dot(vec3(0.3, 0.6, 0.1));
        let mut dirt = 0.55 * deep + 0.1 * smooth(0.55, 0.8, broad);
        match src.finish {
            Finish::Metal => {
                rough = m.rough * (0.86 + 0.42 * (broad - 0.3) + 0.12 * grain);
                metal = m.metallic;
                let coated = lum < 0.2;
                let bare = vec3(0.4, 0.385, 0.36);
                c *= 0.86 + 0.28 * fine + 0.08 * grain;
                let e = if coated { worn(0.3) } else { worn(0.2) * 0.5 };
                c = c.lerp(if coated { bare } else { c * 1.35 }, e * 0.85);
                rough += (0.36 - rough) * e * 0.8;
                let scratch = cut * if coated { 0.5 } else { 0.25 };
                c = c.lerp(bare, scratch);
                rough += (0.4 - rough) * scratch;
                // Tarnish and first rust where water stays
                let spots = smooth(0.62, 0.78, fbm(p * 55.0, 5, 0, s ^ 3) * 0.5 + 0.5 + deep * 0.22) * self.wear;
                let rusty = ["steel", "iron", "gunmetal"].iter().any(|k| m.name.starts_with(k));
                c = c.lerp(if rusty { vec3(0.13, 0.055, 0.025) } else { c * 0.35 }, spots * 0.7);
                metal -= metal * spots * if rusty { 0.85 } else { 0.4 };
                rough += (0.85 - rough) * spots * 0.8;
            }
            Finish::Paint => {
                let chip = worn(0.32).max(cut * 0.6);
                let core = worn(0.55).max(cut * cut * 0.6);
                c *= 0.9 + 0.2 * fine;
                rough = rough * 0.9 + 0.1 * grain;
                c = c.lerp(vec3(0.12, 0.05, 0.026) * (0.7 + 0.6 * fine), chip * 0.9);
                rough += (0.85 - rough) * chip;
                c = c.lerp(vec3(0.33, 0.31, 0.29), core);
                metal = metal * (1.0 - chip) + core * 0.95;
                rough += (0.42 - rough) * core;
            }
            Finish::Rust => {
                let e = worn(0.3);
                c *= 0.85 + 0.3 * fine;
                c = c.lerp(vec3(0.34, 0.31, 0.28), e * 0.75);
                metal += (0.95 - metal) * e * 0.8;
                rough += (0.42 - rough) * e * 0.8;
            }
            Finish::Wood => {
                let e = worn(0.18);
                c = c.lerp((c * 0.6 + lum * 0.5) * 1.7, e * 0.55);
                rough += (0.55 - rough) * e * 0.4;
                c *= 1.0 - 0.45 * held;
                rough += (0.42 - rough) * held * 0.7;
                c *= 1.0 - cut * 0.4;
            }
            Finish::Leather => {
                let e = worn(0.12);
                c = c.lerp(c * 1.9 + vec3(0.03, 0.02, 0.012), e * 0.6);
                c *= 0.85 + 0.3 * fine;
                rough += (0.45 - rough) * held * 0.6;
                c *= 1.0 - 0.3 * held;
            }
            Finish::Cloth => {
                c = c.lerp(c * 1.35, worn(0.15) * 0.6);
                c *= 0.88 + 0.24 * broad;
                metal = 0.0;
                rough = rough.max(0.8);
                dirt += 0.18 * smooth(0.5, 0.75, broad) * self.wear;
            }
            Finish::Rope => {
                c *= (0.45 + 0.75 * strands(uv)) * (0.8 + 0.4 * fine);
                rough = 0.95;
                metal = 0.0;
            }
            Finish::Plastic => {
                let e = worn(0.3);
                rough = m.rough * (0.9 + 0.35 * (broad - 0.4) + 0.1 * grain);
                metal = m.metallic;
                c *= 0.92 + 0.16 * fine;
                let pale = c.lerp(Vec3::splat(lum * 1.6 + 0.035), 0.6);
                c = c.lerp(pale, (e * 0.75).max(cut * 0.5));
                rough += (0.62 - rough) * e * 0.5 - 0.12 * held;
            }
            Finish::Stone => {
                if src.plain {
                    c *= 0.75 + 0.5 * broad;
                    rough = m.rough * (0.9 + 0.3 * fine);
                    metal = 0.0;
                }
                c = c.lerp(c * 1.7 + 0.015, worn(0.1) * 0.6);
            }
            Finish::Skin => dirt = 0.0,
            Finish::Bone => {
                // Stained in long streaks, yellow where it was touched
                let streak = fbm(p * vec3(210.0, 210.0, 26.0), 4, 0, 57);
                c = c.lerp(vec3(0.3, 0.2, 0.1), smooth(0.42, 0.75, streak) * 0.55 + (1.0 - open) * 0.5);
                c = c.lerp(c * vec3(0.95, 0.78, 0.55), broad * 0.8) * (0.75 + 0.4 * fine);
                c = c.lerp(c * 1.25, worn(0.15) * 0.6);
                rough = 0.42 + 0.3 * fine;
                metal = 0.0;
            }
            Finish::Raw => {
                if src.plain {
                    c *= 0.85 + 0.3 * fine;
                    rough = m.rough * (0.85 + 0.3 * broad);
                    metal = m.metallic;
                }
                dirt *= 0.5;
            }
        }
        let dirt = (dirt * (0.4 + 0.6 * self.wear)).clamp(0.0, 0.85);
        c = c.lerp(vec3(0.075, 0.056, 0.04) * (0.7 + 0.6 * fine), dirt);
        metal *= 1.0 - dirt;
        rough += (0.92 - rough) * dirt;
        // The engine has no baked occlusion, so the colour carries most of it.
        c *= 0.38 + 0.62 * smooth(0.0, 0.9, open);
        Surface { albedo: c.max(Vec3::splat(0.004)), rough: rough.clamp(0.06, 1.0), metal: metal.clamp(0.0, 1.0) }
    }
}

/// Fine relief in metres.
fn relief(src: &Source, p: Vec3, uv: Vec2, seed: u32) -> f32 {
    let fine = |s: f32| noise(p * s, 0, seed ^ 5);
    match src.finish {
        // Blasted or forged
        Finish::Metal => {
            let k = if src.mat.name == "iron_raw" { 6.0 } else { 1.0 };
            fine(1400.0) * 0.000_012 + fbm(p * 190.0, 3, 0, seed) * 0.000_035 * k
        }
        Finish::Paint | Finish::Rust | Finish::Wood => fbm(p * 360.0, 2, 0, seed) * 0.000_03,
        Finish::Leather => {
            let (a, b) = worley(p * 620.0, 0, seed);
            (b - a).min(0.35) * 0.000_16
        }
        Finish::Rope => strands(uv) * 0.0007 + fine(2600.0) * 0.000_05,
        Finish::Plastic => fine(1900.0) * 0.000_016,
        Finish::Stone => fbm(p * 160.0, 4, 0, seed) * 0.000_22,
        Finish::Bone => fbm(p * vec3(420.0, 420.0, 60.0), 3, 0, seed) * 0.000_2,
        Finish::Raw => fbm(p * 240.0, 3, 0, seed) * 0.000_08,
        Finish::Cloth | Finish::Skin => 0.0,
    }
}

/// Twisted cord: 0 between the strands, 1 on top. The uv runs around (x) and along (y) in metres.
fn strands(uv: Vec2) -> f32 {
    ((uv.x * 0.9 + uv.y * 1.15) * 1000.0 * PI / 2.6).sin().abs().sqrt()
}

/// Thin straight scratches in a few directions.
fn scratched(p: Vec3, n: Vec3, seed: u32) -> f32 {
    let mut best: f32 = 0.0;
    for k in 0..4u32 {
        let a = k as f32 * 1.9 + (seed % 97) as f32;
        let dir = vec3(a.cos(), (a * 1.7).sin(), (a * 0.6).cos()).normalize();
        let along = dir.cross(n).normalize_or(Vec3::X);
        let (x, y) = (p.dot(along), p.dot(n.cross(along)));
        let y = y * 260.0 + noise(vec3(x * 9.0, k as f32 * 7.0, 0.0), 0, seed) * 1.5;
        let lane = y.floor();
        let on = noise(vec3(x * 24.0, lane * 3.7, k as f32 * 13.0), 0, seed ^ 77);
        best = best.max(smooth(0.09, 0.02, (y - lane - 0.5).abs()) * smooth(0.55, 0.85, on));
    }
    best
}

pub fn smooth(a: f32, b: f32, v: f32) -> f32 {
    let t = ((v - a) / (b - a)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

fn blend(v: &[Vec3; 3], w: Vec3) -> Vec3 {
    v[0] * w.x + v[1] * w.y + v[2] * w.z
}

impl Tri {
    fn normal(&self, w: Vec3) -> Vec3 {
        blend(&self.n, w.max(Vec3::ZERO)).normalize_or(self.n[0])
    }

    /// Change of the material's uv per metre along the surface.
    fn gradients(&self) -> (Vec3, Vec3) {
        let (e1, e2) = (self.p[1] - self.p[0], self.p[2] - self.p[0]);
        let n = e1.cross(e2);
        let d = n.length_squared().max(1e-18);
        // Dual basis: a·e1 = 1, a·e2 = 0 and the other way round
        let (a, b) = (e2.cross(n) / d, n.cross(e1) / d);
        let (d1, d2) = (self.uv[1] - self.uv[0], self.uv[2] - self.uv[0]);
        (a * d1.x + b * d2.x, a * d1.y + b * d2.y)
    }
}

/// Bilinear, repeating.
fn sample(image: &Image, uv: Vec2, srgb: bool) -> [f32; 4] {
    static LINEAR: LazyLock<[f32; 256]> = LazyLock::new(|| std::array::from_fn(|i| srgb_to_linear(i as f32 / 255.0)));
    let (w, h) = (image.width as i32, image.height as i32);
    let q = vec2(uv.x * w as f32 - 0.5, uv.y * h as f32 - 0.5);
    let (b, f) = (q.floor(), q - q.floor());
    let at = |dx: i32, dy: i32| {
        let (x, y) = ((b.x as i32 + dx).rem_euclid(w), (b.y as i32 + dy).rem_euclid(h));
        let i = ((y * w + x) * 4) as usize;
        let p = [image.pixels[i], image.pixels[i + 1], image.pixels[i + 2], image.pixels[i + 3]];
        if srgb { [LINEAR[p[0] as usize], LINEAR[p[1] as usize], LINEAR[p[2] as usize], 1.0] } else { p.map(|v| f32::from(v) / 255.0) }
    };
    let (p, q, r, s) = (at(0, 0), at(1, 0), at(0, 1), at(1, 1));
    std::array::from_fn(|i| (p[i] * (1.0 - f.x) + q[i] * f.x) * (1.0 - f.y) + (r[i] * (1.0 - f.x) + s[i] * f.x) * f.y)
}

/// Fills empty texels (alpha 0) from their neighbours, so mips don't bleed.
fn spread(m: &mut [[u8; 4]], n: usize) {
    let mut front: Vec<usize> = (0..m.len()).filter(|&i| m[i][3] != 0).collect();
    let (mut sum, count) = ([0u64; 3], front.len().max(1) as u64);
    for &i in &front {
        (0..3).for_each(|k| sum[k] += u64::from(m[i][k]));
    }
    for _ in 0..12 {
        let mut next = Vec::new();
        for &i in &front {
            let (x, y) = (i % n, i / n);
            for (a, b) in [(x.wrapping_sub(1), y), (x + 1, y), (x, y.wrapping_sub(1)), (x, y + 1)] {
                if a < n && b < n && m[b * n + a][3] == 0 {
                    m[b * n + a] = m[i];
                    next.push(b * n + a);
                }
            }
        }
        front = next;
    }
    // The rest gets the average, which compresses well.
    let mean = sum.map(|s| (s / count) as u8);
    for p in m.iter_mut().filter(|p| p[3] == 0) {
        *p = [mean[0], mean[1], mean[2], 255];
    }
}

/// Bounding volume tree over triangles.
struct Bvh {
    tris: Vec<[Vec3; 3]>,
    nodes: Vec<Node>,
}

struct Node {
    lo: Vec3,
    hi: Vec3,
    /// Leaf: first triangle; else the second child, the first one follows its parent.
    at: u32,
    /// 0 for inner nodes
    count: u32,
}

impl Bvh {
    fn new(mut tris: Vec<[Vec3; 3]>) -> Self {
        fn build(tris: &mut [[Vec3; 3]], first: usize, nodes: &mut Vec<Node>) {
            let (lo, hi) = tris.iter().flatten().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(a, b), p| (a.min(*p), b.max(*p)));
            let id = nodes.len();
            nodes.push(Node { lo, hi, at: first as u32, count: tris.len() as u32 });
            if tris.len() <= 4 {
                return;
            }
            let axis = (hi - lo).max_position();
            let mid = tris.len() / 2;
            let centre = |t: &[Vec3; 3]| t[0][axis] + t[1][axis] + t[2][axis];
            tris.select_nth_unstable_by(mid, |a, b| centre(a).total_cmp(&centre(b)));
            let (a, b) = tris.split_at_mut(mid);
            build(a, first, nodes);
            let second = nodes.len() as u32;
            build(b, first + mid, nodes);
            nodes[id].at = second;
            nodes[id].count = 0;
        }
        let mut nodes = Vec::new();
        build(&mut tris, 0, &mut nodes);
        Self { tris, nodes }
    }

    fn size(&self) -> f32 {
        (self.nodes[0].hi - self.nodes[0].lo).length()
    }

    /// Distance to the closest hit, negative if it is a back face, and the face's direction.
    fn cast(&self, o: Vec3, d: Vec3, max: f32) -> Option<(f32, Vec3)> {
        let inv = d.map(|v| if v.abs() < 1e-9 { 1e9f32.copysign(v) } else { 1.0 / v });
        let (mut best, mut far) = (None, max);
        let mut stack = [0u32; 64];
        let mut top = 1;
        while top > 0 {
            top -= 1;
            let id = stack[top];
            let node = &self.nodes[id as usize];
            let (a, b) = ((node.lo - o) * inv, (node.hi - o) * inv);
            if a.min(b).max_element().max(0.0) > a.max(b).min_element().min(far) {
                continue;
            }
            if node.count == 0 {
                stack[top] = node.at;
                stack[top + 1] = id + 1;
                top += 2;
                continue;
            }
            for t in &self.tris[node.at as usize..(node.at + node.count) as usize] {
                let (e1, e2) = (t[1] - t[0], t[2] - t[0]);
                let h = d.cross(e2);
                let det = e1.dot(h);
                if det.abs() < 1e-14 {
                    continue;
                }
                let s = o - t[0];
                let u = s.dot(h) / det;
                let q = s.cross(e1);
                let v = d.dot(q) / det;
                let k = e2.dot(q) / det;
                if u >= 0.0 && v >= 0.0 && u + v <= 1.0 && k > 1e-6 && k < far {
                    far = k;
                    best = Some((if det > 0.0 { k } else { -k }, e1.cross(e2)));
                }
            }
        }
        best
    }

    /// Share of the hemisphere that is free, weighted by how close things are.
    fn open(&self, p: Vec3, n: Vec3, turn: f32, reach: f32, rays: u32) -> f32 {
        let o = p + n * 0.0006;
        let free = |i| self.cast(o, around(n, i, rays, turn, true), reach).map_or(1.0, |(k, _)| (k.abs() / reach).powf(0.7));
        (0..rays).map(free).sum::<f32>() / rays as f32
    }

    /// Share of short rays into the body that come out again, and where to.
    fn edge(&self, p: Vec3, n: Vec3, turn: f32, width: f32, rays: u32) -> (f32, Vec3) {
        let o = p - n * 0.0002;
        let (mut hits, mut sum) = (0, Vec3::ZERO);
        for i in 0..rays {
            if let Some((_, to)) = self.cast(o, around(-n, i, rays, turn, false), width) {
                hits += 1;
                let to = to.normalize_or(n);
                // The far side of a thin plate doesn't count.
                if to.dot(n) > -0.5 {
                    sum += to;
                }
            }
        }
        (hits as f32 / rays as f32, sum / rays as f32)
    }

    fn buried(&self, t: &[Vec3; 3]) -> bool {
        let n = (t[1] - t[0]).cross(t[2] - t[0]).normalize_or(Vec3::Y);
        let far = self.size();
        [[1.0, 1.0, 1.0], [6.0, 1.0, 1.0], [1.0, 6.0, 1.0], [1.0, 1.0, 6.0]].iter().all(|w| {
            let p = (t[0] * w[0] + t[1] * w[1] + t[2] * w[2]) / w.iter().sum::<f32>() + n * 0.0004;
            (0..10).all(|i| self.cast(p, around(n, i, 10, 0.4, false), far).is_some_and(|(k, _)| k < 0.0))
        })
    }
}

/// Directions spread over a hemisphere, evenly or by the cosine.
fn around(n: Vec3, i: u32, count: u32, turn: f32, cosine: bool) -> Vec3 {
    let f = (i as f32 + 0.5) / count as f32;
    let z = if cosine { (1.0 - f).sqrt() } else { 0.08 + 0.92 * (1.0 - f) };
    let r = (1.0 - z * z).max(0.0).sqrt();
    let a = turn + i as f32 * 2.399_963;
    let x = n.any_orthonormal_vector();
    x * (a.cos() * r) + n.cross(x) * (a.sin() * r) + n * z
}
