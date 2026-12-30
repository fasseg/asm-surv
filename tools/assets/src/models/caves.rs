//! Caves: the rock one sees in front of the boxes of `cave_plan`, with ledges and joints, and what grows and hangs there.

use std::collections::HashMap;
use std::f32::consts::TAU;

use glam::{Affine3A, IVec3, Quat, Vec2, Vec3, ivec3, vec2, vec3};
use rayon::prelude::*;

use super::cave_plan::{BACK, CAVES, CELL, Cell, Design, FLOOR, Grid, LAYERS, Use};
use crate::mb::{B, MeshData, planar_uv, t};
use crate::noise::{Rng, fbm, hash_bytes};
use crate::scan::simplify_by;

/// Distance between samples of the rock, and how far corners of the boxes are rounded.
const STEP: f32 = 0.1;
const SOFT: f32 = 0.16;
/// Triangles for the rock of one cave. Everything else stays below the 60,000 of a model.
const ROCK: f32 = 38_000.0;
/// Metres one picture of the rock is wide
const TILE: f32 = 6.0;
/// The picture from outside reaches this far into the mouth
const REVEAL: f32 = 0.8;

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "cave_stalagmite" => {
            for (x, z, h, r) in [(0.0f32, 0.0f32, 1.15f32, 0.2f32), (0.27, 0.12, 0.55, 0.13), (-0.2, 0.2, 0.36, 0.11), (0.05, -0.27, 0.24, 0.1)] {
                drip(b, vec3(x, -0.05, z), h, r, 1.0);
            }
        }
        "cave_rubble" => {
            for _ in 0..34 {
                let (a, r) = (b.rng.range(0.0, TAU), 0.75 * b.rng.f().sqrt());
                let s = b.rng.range(0.05, 0.2) * (1.15 - r);
                chip(b, vec3(a.cos() * r, s * 0.05, a.sin() * r), s);
            }
        }
        "cave_fungus" => fungus(b, Vec3::ZERO, 11, 0.3),
        _ => match CAVES.iter().find(|d| d.name == name) {
            Some(d) => cave(b, d),
            None => return false,
        },
    }
    true
}

/// The rock as a field: above 0 inside of it, in metres near its surface.
struct Field {
    lo: Vec3,
    size: IVec3,
    /// Distance to the rounded boxes, and how much rock there is within half a metre
    near: Vec<f32>,
    wide: Vec<f32>,
    seed: u32,
}

impl Field {
    fn new(d: &Design, g: &Grid) -> Self {
        let lo = vec3(g.lo.x as f32 * CELL, LAYERS[0] - 0.4, g.lo.z as f32 * CELL) + STEP * 0.5;
        let hi = vec3((g.lo.x + g.size.x) as f32 * CELL, LAYERS[LAYERS.len() - 1] + 0.5, (g.lo.z + g.size.z) as f32 * CELL + 0.6);
        let size = ((hi - lo) / STEP).ceil().as_ivec3();
        let rock: Vec<f32> = (0..size.z * size.y * size.x)
            .into_par_iter()
            .map(|i| {
                let p = lo + ivec3(i % size.x, i / size.x % size.y, i / (size.x * size.y)).as_vec3() * STEP;
                f32::from(p.y < LAYERS[0] || solid(g, p))
            })
            .collect();
        let near = blur(&rock, size, SOFT / STEP).into_par_iter().map(|v| depth(v) * SOFT).collect();
        let wide = blur(&rock, size, 4.0);
        Field { lo, size, near, wide, seed: d.seed }
    }

    fn at(&self, c: IVec3) -> usize {
        let c = c.clamp(IVec3::ZERO, self.size - 1);
        ((c.z * self.size.y + c.y) * self.size.x + c.x) as usize
    }

    fn mix(&self, of: &[f32], p: Vec3) -> f32 {
        let q = (p - self.lo) / STEP;
        let (c, f) = (q.floor().as_ivec3(), q - q.floor());
        let line = |y, z| {
            let (a, b) = (of[self.at(c + ivec3(0, y, z))], of[self.at(c + ivec3(1, y, z))]);
            a + (b - a) * f.x
        };
        let plane = |z| line(0, z) + (line(1, z) - line(0, z)) * f.y;
        plane(0) + (plane(1) - plane(0)) * f.z
    }

    fn value(&self, p: Vec3) -> f32 {
        self.mix(&self.near, p) + relief(p, self.seed)
    }

    /// Out of the rounded boxes
    fn slope(&self, p: Vec3, e: f32) -> Vec3 {
        let side = |d: Vec3| self.mix(&self.near, p - d * e) - self.mix(&self.near, p + d * e);
        vec3(side(Vec3::X), side(Vec3::Y), side(Vec3::Z)).normalize_or(Vec3::Y)
    }

    /// Out of the rock
    fn normal(&self, p: Vec3, e: f32) -> Vec3 {
        let side = |d: Vec3| self.value(p - d * e) - self.value(p + d * e);
        vec3(side(Vec3::X), side(Vec3::Y), side(Vec3::Z)).normalize_or(Vec3::Y)
    }

    /// Surface nets over the samples.
    fn surface(&self) -> MeshData {
        let s = self.size;
        let v: Vec<f32> = (0..s.z * s.y * s.x)
            .into_par_iter()
            .map(|i| {
                let near = self.near[i as usize];
                if near.abs() > 0.3 { near } else { near + relief(self.lo + ivec3(i % s.x, i / s.x % s.y, i / (s.x * s.y)).as_vec3() * STEP, self.seed) }
            })
            .collect();
        let at = |c: IVec3| v[((c.z * s.y + c.y) * s.x + c.x) as usize];
        let mut m = MeshData::default();
        let mut known: HashMap<IVec3, u32> = HashMap::new();
        for z in 0..s.z - 1 {
            for y in 0..s.y - 1 {
                for x in 0..s.x - 1 {
                    let c = ivec3(x, y, z);
                    let corner: [f32; 8] = std::array::from_fn(|i| at(c + ivec3(i as i32 & 1, i as i32 >> 1 & 1, i as i32 >> 2)));
                    let inside = corner.iter().filter(|v| **v > 0.0).count();
                    if inside == 0 || inside == 8 {
                        continue;
                    }
                    let (mut sum, mut n) = (Vec3::ZERO, 0.0);
                    for i in 0..8usize {
                        for axis in 0..3 {
                            let j = i | 1 << axis;
                            if j != i && (corner[i] > 0.0) != (corner[j] > 0.0) {
                                let f = corner[i] / (corner[i] - corner[j]);
                                let mut p = vec3((i & 1) as f32, (i >> 1 & 1) as f32, (i >> 2) as f32);
                                p[axis] = f;
                                sum += p;
                                n += 1.0;
                            }
                        }
                    }
                    let p = self.lo + (c.as_vec3() + sum / n) * STEP;
                    known.insert(c, m.push(p, Vec3::Y, Vec2::ZERO));
                }
            }
        }
        for z in 1..s.z - 1 {
            for y in 1..s.y - 1 {
                for x in 1..s.x - 1 {
                    let c = ivec3(x, y, z);
                    let here = at(c) > 0.0;
                    for axis in 0..3 {
                        let mut e = IVec3::ZERO;
                        e[axis] = 1;
                        if here == (at(c + e) > 0.0) {
                            continue;
                        }
                        let (mut u, mut w) = (IVec3::ZERO, IVec3::ZERO);
                        u[(axis + 1) % 3] = 1;
                        w[(axis + 2) % 3] = 1;
                        let q = [c - u - w, c - w, c, c - u].map(|k| known[&k]);
                        let q = if here { q } else { [q[0], q[3], q[2], q[1]] };
                        m.idx.extend([q[0], q[1], q[2], q[0], q[2], q[3]]);
                    }
                }
            }
        }
        m
    }
}

/// Whether the boxes hold this point. Behind the crag is only hill.
fn solid(g: &Grid, p: Vec3) -> bool {
    if p.y >= LAYERS[LAYERS.len() - 1] {
        return p.z < BACK;
    }
    match g.at(Grid::cell_of(p)) {
        Cell::Rock => true,
        Cell::Air => false,
        Cell::Out => p.z < BACK,
    }
}

/// Gauss along the three axes, `soft` in samples.
fn blur(v: &[f32], size: IVec3, soft: f32) -> Vec<f32> {
    let r = (soft * 2.6).ceil() as i32;
    let k: Vec<f32> = (-r..=r).map(|i| (-(i * i) as f32 / (2.0 * soft * soft)).exp()).collect();
    let sum: f32 = k.iter().sum();
    let (x, y) = (size.x, size.x * size.y);
    let mut out = v.to_vec();
    for (pace, count) in [(1, size.x), (x, size.y), (y, size.z)] {
        out = (0..out.len() as i32)
            .into_par_iter()
            .with_min_len(4096)
            .map(|i| {
                let c = i / pace % count;
                k.iter().zip(-r..=r).map(|(w, o)| w * out[(i + ((c + o).clamp(0, count - 1) - c) * pace) as usize]).sum::<f32>() / sum
            })
            .collect();
    }
    out
}

/// How deep in the rock a share of it all around means, in units of the blur.
fn depth(share: f32) -> f32 {
    let p = share.clamp(0.004, 0.996);
    let q = p.min(1.0 - p);
    let s = (-2.0 * q.ln()).sqrt();
    let z = s - (2.30753 + 0.27061 * s) / (1.0 + 0.99229 * s + 0.04481 * s * s);
    if p > 0.5 { z } else { -z }
}

fn dice(a: i32, b: i32, c: i32, seed: u32) -> f32 {
    let h = hash_bytes(&[a.to_le_bytes(), b.to_le_bytes(), c.to_le_bytes(), seed.to_le_bytes()].concat());
    (h >> 40) as f32 / (1u64 << 24) as f32
}

/// The block of a bed that a place belongs to, and how near the joint to the next one is.
fn joint(p: Vec2, bed: i32, seed: u32) -> (f32, f32) {
    let c = p.floor().as_ivec2();
    let (mut a, mut b, mut id) = (9.0f32, 9.0f32, 0.0);
    for x in -1..=1 {
        for z in -1..=1 {
            let k = c + glam::ivec2(x, z);
            let r = |s| dice(k.x, k.y, bed, seed + s);
            let d = p.distance(k.as_vec2() + vec2(r(1), r(2)));
            if d < a {
                (a, b, id) = (d, a, r(3));
            } else {
                b = b.min(d);
            }
        }
    }
    (id, b - a)
}

/// How far the rock stands out of its boxes: beds of different thickness, broken along joints, then the grain.
/// Never more than 0.12 m, on the floor a few centimetres.
fn relief(p: Vec3, seed: u32) -> f32 {
    let warp = fbm(vec3(p.x, p.z, 1.0) * 0.3, 2, 0, seed + 60);
    let y = p.y + 0.045 * p.x + 0.03 * p.z + warp * 0.25;
    let bed = |thick: f32, s: u32| {
        let u = y / thick;
        let u = u + 0.8 * fbm(vec3(0.5, 0.5, u * 0.7), 1, 0, seed + s);
        (u.floor() as i32, (u - u.floor()).min(1.0 - u + u.floor()) * thick)
    };
    let (i, seam) = bed(0.52, 61);
    let (id, crack) = joint(vec2(p.x, p.z) / 1.15 + dice(i, 0, 0, seed) * 9.0, i, seed);
    let (k, thin) = bed(0.13, 62);
    let mut out = (id - 0.5) * 0.15 + (dice(k, 1, (id * 97.0) as i32, seed) - 0.5) * 0.055;
    out -= 0.05 * (1.0 - seam / 0.05).max(0.0) + 0.05 * (1.0 - crack / 0.07).max(0.0) + 0.012 * (1.0 - thin / 0.03).max(0.0);
    out += 0.06 * fbm(p * 1.3, 3, 0, seed + 63) + 0.022 * fbm(p * 5.5, 2, 0, seed + 64);
    let out = out.clamp(-0.12, 0.12);
    // The air begins at 0: what lies lower would be lit like the hillside
    let floor = 0.03 + 0.022 * fbm(vec3(p.x, p.z, 3.0) * 1.1, 3, 0, seed + 65).clamp(-1.0, 1.0);
    // Outside the sill dips a little, so that the ground closes over it
    let floor = floor - 0.08 * ((p.z - 0.3) / 0.6).clamp(0.0, 1.0);
    let up = ((p.y - 0.1) / 0.3).clamp(0.0, 1.0).max(((-0.1 - p.y) / 0.3).clamp(0.0, 1.0));
    floor + (out - floor) * up
}

/// The outline of the inside as a line from the mouth all around and back to it, for textures without a seam.
fn outline(g: &Grid) -> Vec<(Vec2, f32)> {
    let mut next: HashMap<glam::IVec2, Vec<glam::IVec2>> = HashMap::new();
    let air = |x: i32, z: i32| z < 0 && g.at(ivec3(x, FLOOR + 1, z)) == Cell::Air;
    for z in g.lo.z..1 {
        for x in g.lo.x..g.lo.x + g.size.x {
            if !air(x, z) {
                continue;
            }
            // Air on the left of every edge
            for (there, a, b) in [((x + 1, z), (1, 0), (1, 1)), ((x - 1, z), (0, 1), (0, 0)), ((x, z + 1), (1, 1), (0, 1)), ((x, z - 1), (0, 0), (1, 0))] {
                if !air(there.0, there.1) {
                    let at = |c: (i32, i32)| glam::ivec2(x + c.0, z + c.1);
                    next.entry(at(a)).or_default().push(at(b));
                }
            }
        }
    }
    let mut line = Vec::new();
    // Starts in the middle of the mouth
    let first = glam::ivec2(0, 0);
    let mut c = first;
    while let Some(n) = next.get_mut(&c).and_then(Vec::pop) {
        line.push(c.as_vec2() * CELL);
        c = n;
        if c == first {
            break;
        }
    }
    for _ in 0..6 {
        let old = line.clone();
        for i in 1..line.len() - 1 {
            line[i] = (old[i - 1] + old[i] * 2.0 + old[i + 1]) * 0.25;
        }
    }
    let mut run = 0.0;
    (0..line.len())
        .map(|i| {
            run += if i > 0 { line[i].distance(line[i - 1]) } else { 0.0 };
            (line[i], run)
        })
        .collect()
}

/// The way along the walls to the place nearest to `p`, that stretch of the line and the distance to it.
fn along(line: &[(Vec2, f32)], p: Vec2) -> (f32, usize, f32) {
    let mut best = (f32::MAX, 0.0, 0);
    for (i, w) in line.windows(2).enumerate() {
        let (a, b) = (w[0], w[1]);
        let d = b.0 - a.0;
        let f = ((p - a.0).dot(d) / d.length_squared().max(1e-9)).clamp(0.0, 1.0);
        let away = p.distance_squared(a.0 + d * f);
        if away < best.0 {
            best = (away, a.1 + (b.1 - a.1) * f, i);
        }
    }
    (best.1, best.2, best.0.sqrt())
}

/// The way around the crag outside: along its sides and front, and at the mouth into the cave.
fn around(d: &Design, p: Vec3) -> f32 {
    let f = ((p.x.abs() - d.mouth[0] - 0.45) / 0.5).clamp(0.0, 1.0);
    let side = (f * f * (3.0 - 2.0 * f) * 2.0 - 1.0) * (p.x / 0.5).clamp(-1.0, 1.0);
    p.x + side * (0.5 - p.z)
}

fn cave(b: &mut B, d: &Design) {
    let g = Grid::new(d);
    let field = Field::new(d, &g);
    let mut mesh = field.surface();
    let inside = |p: Vec3| {
        let c = Grid::cell_of(p);
        (-2..=2).any(|z| (-2..=2).any(|x| (-1..=1).any(|y| g.at(c + ivec3(x, y, z)) == Cell::Air)))
    };
    // Behind the crag only the inside is ever seen, and nobody sees the lowest rock
    let seen: Vec<bool> = mesh.pos.par_iter().map(|p| p.y > LAYERS[0] + 0.25 && (inside(*p) || p.z > BACK + 0.2 && (p.y > -0.4 || p.z > -2.0))).collect();
    mesh.idx = mesh.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| seen[i as usize])).flatten().copied().collect();
    let mut mesh = crate::mb::used(&mesh);
    mesh.nrm = mesh.pos.par_iter().map(|p| field.normal(*p, 0.045)).collect();
    // The roof is seen from further away than the walls
    let mesh = simplify_by(&mesh, ROCK as usize, &|p| if p.y > 3.0 && p.z < BACK { 0.55 } else { 1.0 });
    let line = outline(&g);
    // The picture goes on from outside into the cave: stretched a little, so that it fits on both sides of the mouth
    let start = around(d, vec3(-d.mouth[0], 0.0, -REVEAL));
    let length = line[line.len() - 1].1 - 2.0 * (d.mouth[0] + REVEAL);
    let turns = ((length + 2.0 * start) / TILE).round();
    let pace = (turns * TILE - 2.0 * start) / length;
    let mut parts: [(&str, MeshData, HashMap<(u32, i32), u32>); 3] = ["cave_rock", "cave_bed", "cave_floor"].map(|n| (n, MeshData::default(), HashMap::new()));
    for t in mesh.idx.as_chunks::<3>().0 {
        let p = t.map(|i| mesh.pos[i as usize]);
        let n = (p[1] - p[0]).cross(p[2] - p[0]).normalize_or(Vec3::Y);
        let middle = (p[0] + p[1] + p[2]) / 3.0;
        // From the shape without its grain, or single triangles would show another picture than those around them
        let plain = field.slope(middle, 0.1);
        let which = if n.y > 0.75 && middle.y < 0.16 { 2 } else { usize::from(plain.y.abs() > 0.68) };
        let tile = [TILE, 8.0, 2.4][which];
        let uv: [Vec2; 3] = if which > 0 {
            // Turned, so that the picture does not run with the axes
            p.map(|p| Vec2::from_angle(0.6).rotate(vec2(p.x, p.z)))
        } else if middle.z < -REVEAL && inside(middle) {
            let nearest = along(&line, vec2(middle.x, middle.z));
            let run = |s: f32| start + (s - d.mouth[0] - REVEAL) * pace;
            let mut s = p.map(|p| run(along(&line, vec2(p.x, p.z)).0));
            let wide = s.iter().fold(f32::MIN, |a, b| a.max(*b)) - s.iter().fold(f32::MAX, |a, b| a.min(*b));
            if nearest.2 > 0.8 {
                // Blocks and the beds of the roof stand away from the walls
                s = p.map(|p| if plain.x.abs() > plain.z.abs() { p.z } else { p.x });
            } else if wide > 0.8 {
                // Where the line turns sharply the nearest place jumps
                let (from, i, _) = nearest;
                let way = (line[i + 1].0 - line[i].0).normalize_or(Vec2::X);
                s = p.map(|p| run(from) + (vec2(p.x, p.z) - vec2(middle.x, middle.z)).dot(way));
            }
            [0, 1, 2].map(|k| vec2(s[k], -p[k].y))
        } else {
            p.map(|p| vec2(around(d, p), -p.y))
        };
        let (_, mesh_out, known) = &mut parts[which];
        for k in 0..3 {
            let i = t[k];
            let uv = uv[k] / tile;
            let key = (i, (uv.x * 97.0).round() as i32 ^ ((uv.y * 97.0).round() as i32) << 14);
            let v = *known.entry(key).or_insert_with(|| {
                let (p, n) = (mesh.pos[i as usize], mesh.nrm[i as usize]);
                mesh_out.paint.push(shade(&field, p, n));
                mesh_out.push(p, n, uv)
            });
            mesh_out.idx.push(v);
        }
    }
    hull(&g, &mut parts[0].1, false);
    hull(&g, &mut parts[0].1, true);
    for (name, mesh, _) in parts {
        b.mat(name).add_raw(mesh);
    }
    dress(b, d, &g, &field, &line);
}

/// Plain faces in the rock around the air. Shadows are cast by the sides turned away from the sun, but not onto what
/// lies right behind them: without these the sun would shine through the walls onto ledges. In the crag only seen from
/// inside, behind it from both sides, half a metre and more from the air.
fn hull(g: &Grid, m: &mut MeshData, crag: bool) {
    // In blocks of so many cells
    let n = if crag { 1 } else { 2 };
    let air = |x: i32, y: i32, z: i32| g.at(ivec3(x, y, z)) == Cell::Air;
    let part = |c: IVec3| {
        let z = (c.z * n) as f32 * CELL;
        if crag { z > BACK - 0.5 && z < -0.3 } else { z < BACK }
    };
    let full = |c: IVec3| part(c) && (-2..n + 2).any(|x| (-2..n + 2).any(|z| (-1..=0).any(|y| air(c.x * n + x, c.y + y, c.z * n + z))));
    // The cave goes on where the crag begins, and out of the mouth
    let open = |c: IVec3| (-2..4).any(|x| (-2..5).any(|z| (-1..=1).any(|y| air(c.x * 2 + x, c.y + y, c.z * 2 + z))));
    let (lo, hi) = (ivec3(g.lo.x.div_euclid(n) - 1, 0, g.lo.z.div_euclid(n) - 1), ivec3((g.lo.x + g.size.x) / n + 2, g.size.y, (g.lo.z + g.size.z) / n + 2));
    let place = |c: IVec3| {
        let i = (c.y as usize).min(LAYERS.len() - 1);
        let y = if crag { (LAYERS[i] + LAYERS[i.max(1) - 1]) * 0.5 } else { LAYERS[i] };
        vec3((c.x * n) as f32 * CELL, y, (c.z * n) as f32 * CELL)
    };
    for (axis, way) in [(0, 1), (0, -1), (1, 1), (2, 1), (2, -1)] {
        let (u, v) = ((axis + 1) % 3, (axis + 2) % 3);
        let step = IVec3::from_array(std::array::from_fn(|i| if i == axis { way } else { 0 }));
        for w in lo[axis]..hi[axis] {
            let cell = |a: i32, b: i32| {
                let mut c = IVec3::ZERO;
                (c[axis], c[u], c[v]) = (w, a, b);
                c
            };
            let mut left: Vec<Vec<bool>> = (lo[v]..hi[v]).map(|b| (lo[u]..hi[u]).map(|a| full(cell(a, b)) && !full(cell(a, b) + step) && (part(cell(a, b) + step) || !crag && !open(cell(a, b)))).collect()).collect();
            for b in 0..left.len() {
                while let Some(a) = left[b].iter().position(|l| *l) {
                    let wide = left[b][a..].iter().take_while(|l| **l).count();
                    let high = left[b..].iter().take_while(|l| l[a..a + wide].iter().all(|l| *l)).count();
                    left[b..b + high].iter_mut().for_each(|l| l[a..a + wide].fill(false));
                    let (a0, b0) = (lo[u] + a as i32, lo[v] + b as i32);
                    let corner = |da: usize, db: usize| place(cell(a0 + da as i32, b0 + db as i32) + if way > 0 { step } else { IVec3::ZERO });
                    let q = [corner(0, 0), corner(wide, 0), corner(wide, high), corner(0, high)];
                    let out = step.as_vec3();
                    let at = q.map(|p| {
                        m.paint.push(Vec3::ZERO);
                        m.push(p, out, planar_uv(p, out) / TILE)
                    });
                    let outwards = [0, 1, 2, 0, 2, 3].map(|i: usize| at[if way > 0 { i } else { (4 - i) % 4 }]);
                    m.idx.extend(outwards.iter().rev());
                    if !crag {
                        m.idx.extend(outwards);
                    }
                }
            }
        }
    }
}

/// Occlusion, dirt and worn edges from how much rock is around.
fn shade(field: &Field, p: Vec3, n: Vec3) -> Vec3 {
    let around = field.mix(&field.wide, p + n * 0.25);
    let shut = ((around - 0.27) * 1.9).clamp(0.0, 0.7);
    let seam = (-relief(p, field.seed) * 3.0).clamp(0.0, 0.25);
    let edge = ((0.22 - around) * 3.4).clamp(0.0, 0.5);
    // Damp and dust in broad patches, more of it low down
    let damp = (fbm(p * vec3(0.35, 0.6, 0.35), 3, 0, field.seed + 70) * 0.9 - 0.05).clamp(0.0, 0.4);
    let low = (1.0 - p.y / 0.5).clamp(0.0, 1.0) * 0.25;
    vec3((shut + seam).min(0.75), (shut * 0.5 + damp + low).min(0.8), edge)
}

fn dress(b: &mut B, d: &Design, g: &Grid, field: &Field, line: &[(Vec2, f32)]) {
    let mut rng = Rng::from_name(d.name);
    let free = |p: Vec2, r: f32| {
        let at = |x: f32, z: f32| g.at(Grid::cell_of(vec3(p.x + x, 0.3, p.y + z))) == Cell::Air;
        at(r, 0.0) && at(-r, 0.0) && at(0.0, r) && at(0.0, -r) && at(0.0, 0.0)
    };
    // Where the rock begins, looked for upwards or downwards
    let hit = |p: Vec2, from: f32, way: f32| (0..90).map(|i| from + way * i as f32 * 0.05).find(|y| field.value(vec3(p.x, *y, p.y)) > 0.0);
    // Rubble along the foot of the walls, in heaps rather than evenly
    let length = line[line.len() - 1].1;
    for _ in 0..(length * 5.5) as usize {
        let (a, _) = line[rng.below(line.len())];
        let c = a + vec2(rng.range(-0.45, 0.45), rng.range(-0.45, 0.45));
        let heap = fbm(vec3(a.x, a.y, 5.0) * 0.55, 2, 0, d.seed + 80);
        if a.y > -0.5 || heap < rng.range(-0.35, 0.3) || g.at(Grid::cell_of(vec3(c.x, 0.3, c.y))) != Cell::Air {
            continue;
        }
        let s = rng.range(0.25, 1.0f32).powi(2) * 0.17 + 0.02;
        if let Some(y) = hit(c, 0.5, -1.0) {
            chip(b, vec3(c.x, y, c.y), s);
        }
    }
    for &[x, z, h, r] in d.drips {
        drip(b, vec3(x, -0.06, z), h + 0.06, r, 1.0);
        // What dripped it hangs above
        if let Some(y) = hit(vec2(x, z), 1.5, 1.0) {
            drip(b, vec3(x, y + 0.08, z), (y - h - 0.25).min(h * 0.9).max(0.2), r * 0.62, -1.0);
        }
    }
    // Stalactites in groups, well above everybody's head
    for r in d.rooms.iter().filter(|r| r.high > 3.7) {
        for _ in 0..4 {
            let c = Vec2::from(r.at) + vec2(rng.range(-0.6, 0.6) * r.half[0], rng.range(-0.6, 0.6) * r.half[1]);
            for _ in 0..7 {
                let p = c + vec2(rng.range(-0.55, 0.55), rng.range(-0.55, 0.55));
                let Some(y) = hit(p, 1.5, 1.0).filter(|y| *y > 3.1 && free(p, 0.3)) else { continue };
                let l = (rng.range(0.15, 1.0f32).powi(2) * 1.1 + 0.08).min(y - 2.75);
                drip(b, vec3(p.x, y + 0.07, p.y), l + 0.07, 0.025 + l * 0.075, -1.0);
            }
        }
    }
    for s in d.spots.iter().filter(|s| s.0 == Use::Light) {
        fungus(b, vec3(s.1, hit(vec2(s.1, s.2), 0.5, -1.0).unwrap_or(0.0) - 0.01, s.2), 13, 0.32);
    }
}

/// A broken stone, few faces and no two alike. Half of it belongs in the ground, and it widens down to
/// there: a side that looks down would have its light from below the floor, where the cave's air ends.
fn chip(b: &mut B, c: Vec3, s: f32) {
    let h = vec3(s, s * b.rng.range(0.45, 0.75), s * b.rng.range(0.6, 0.95));
    let turn = Quat::from_rotation_y(b.rng.range(0.0, TAU)) * Quat::from_rotation_x(b.rng.range(-0.2, 0.2));
    let rings: Vec<Vec<Vec3>> = [(-1.0f32, 1.75f32), (0.0, 1.0), (1.0, 0.55)]
        .iter()
        .map(|&(y, r)| {
            (0..6)
                .rev()
                .map(|i| {
                    let a = (i as f32 + b.rng.range(-0.3, 0.3)) / 6.0 * TAU;
                    let k = r * b.rng.range(0.75, 1.15);
                    vec3(a.cos() * k, y + b.rng.range(-0.25, 0.25), a.sin() * k) * h
                })
                .collect()
        })
        .collect();
    b.mat("cave_stone").vary().at(Affine3A::from_rotation_translation(turn, c), |b| {
        b.loft(&rings, true, true, 24.0);
    });
}

/// Dripstone standing on `foot` (up 1) or hanging from it (up -1).
fn drip(b: &mut B, foot: Vec3, h: f32, r: f32, up: f32) {
    let (rings, seg) = (((h * if up > 0.0 { 14.0 } else { 9.0 }) as i32).clamp(4, 20), if r > 0.09 { 12 } else { 6 });
    let seed = b.rng.next() as u32 & 0xffff;
    let lean = vec2(b.rng.range(-0.05, 0.05), b.rng.range(-0.05, 0.05)) * h;
    let list: Vec<Vec<Vec3>> = (0..=rings)
        .map(|i| {
            let f = i as f32 / rings as f32;
            // Standing ones are blunt, hanging ones run out in a tip
            let k = if up > 0.0 { (1.0 - f.powi(5)).max(0.0).sqrt() * (1.0 - 0.62 * f.powf(0.7)) + 0.02 } else { (1.0 - f).powf(1.25) + 0.03 };
            let flare = 1.0 + (1.0 - f * 5.0).max(0.0).powi(2);
            (0..seg)
                .map(|j| {
                    let a = j as f32 / seg as f32 * TAU * if up > 0.0 { -1.0 } else { 1.0 };
                    let d = vec3(a.cos(), 0.0, a.sin());
                    let bulge = 1.0 + (f * 8.0).min(1.0) * 0.5 * fbm(d * 0.8 + Vec3::Y * f * h * 4.0, 2, 0, seed) + 0.06 * (f * h * 23.0 + seed as f32 + d.x * 1.5).sin();
                    d * r * k * flare * bulge + vec3(lean.x * f, f * h * up, lean.y * f)
                })
                .collect()
        })
        .collect();
    b.mat("cave_drip").vary().at(Affine3A::from_translation(foot), |b| {
        b.loft(&list, true, true, 50.0);
    });
}

/// Pale mushrooms that glow faintly.
fn fungus(b: &mut B, at: Vec3, count: usize, wide: f32) {
    for i in 0..count {
        let (a, r) = (i as f32 * 2.4 + b.rng.range(-0.4, 0.4), wide * (i as f32 / count as f32).sqrt());
        let h = b.rng.range(0.05, 0.17) * (1.3 - r / wide * 0.6);
        let cap = h * b.rng.range(0.35, 0.6);
        let lean = Quat::from_rotation_z(b.rng.range(-0.3, 0.3)) * Quat::from_rotation_x(b.rng.range(-0.3, 0.3));
        b.at(t(at.x + a.cos() * r, at.y, at.z + a.sin() * r) * Affine3A::from_quat(lean), |b| {
            b.mat("mushroom_stem").lathe(&[(cap * 0.26, -0.03), (cap * 0.16, h * 0.4), (cap * 0.13, h * 0.95)], 6, TAU);
            b.mat("cave_glow").lathe(&[(cap * 0.12, h * 0.86), (cap * 0.98, h * 0.8), (cap, h * 0.84), (cap * 0.8, h * 1.0), (cap * 0.42, h * 1.12), (0.0, h * 1.16)], 10, TAU);
        });
    }
}
