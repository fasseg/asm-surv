//! Mesh builder: primitives with normals and world-scale uvs, collected per material.

use std::collections::BTreeMap;
use std::f32::consts::{PI, TAU};

use cooker::scene::Skin;
use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use crate::worn::Mark;
use crate::mats::{Mat, MatId};
use crate::noise::Rng;

#[derive(Clone, Debug, Default)]
pub struct MeshData {
    pub pos: Vec<Vec3>,
    pub nrm: Vec<Vec3>,
    pub uv: Vec<Vec2>,
    /// Empty, or one entry per vertex.
    pub skin: Vec<Skin>,
    /// Occlusion, dirt and edge wear. Shorter than `pos` if the rest has none.
    pub paint: Vec<Vec3>,
    pub idx: Vec<u32>,
}

impl MeshData {
    pub fn push(&mut self, p: Vec3, n: Vec3, uv: Vec2) -> u32 {
        self.pos.push(p);
        self.nrm.push(n);
        self.uv.push(uv);
        self.pos.len() as u32 - 1
    }

    pub fn append(&mut self, other: &MeshData) {
        let base = self.pos.len() as u32;
        if !other.paint.is_empty() {
            self.paint.resize(self.pos.len(), Vec3::ZERO);
            self.paint.extend(&other.paint);
        }
        self.pos.extend(&other.pos);
        self.nrm.extend(&other.nrm);
        self.uv.extend(&other.uv);
        self.skin.extend(&other.skin);
        self.idx.extend(other.idx.iter().map(|i| i + base));
    }

    pub fn transform(&mut self, m: &Affine3A) {
        let normal = m.matrix3.inverse().transpose();
        for p in &mut self.pos {
            *p = m.transform_point3(*p);
        }
        for n in &mut self.nrm {
            *n = (normal * *n).normalize_or(Vec3::Y);
        }
        if m.matrix3.determinant() < 0.0 {
            self.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
        }
    }

    pub fn bounds(&self) -> (Vec3, Vec3) {
        self.pos.iter().fold((Vec3::INFINITY, Vec3::NEG_INFINITY), |(lo, hi), p| {
            (lo.min(*p), hi.max(*p))
        })
    }
}

/// The mesh without vertices that no triangle has.
pub fn used(m: &MeshData) -> MeshData {
    let mut at = vec![u32::MAX; m.pos.len()];
    let mut out = MeshData::default();
    for &i in &m.idx {
        let v = i as usize;
        if at[v] == u32::MAX {
            at[v] = out.push(m.pos[v], m.nrm[v], m.uv[v]);
            if let Some(s) = m.skin.get(v) {
                out.skin.push(*s);
            }
            if !m.paint.is_empty() {
                out.paint.push(m.paint.get(v).copied().unwrap_or(Vec3::ZERO));
            }
        }
        out.idx.push(at[v]);
    }
    out
}

/// Meshes of one model, one per material and bone.
#[derive(Clone, Debug, Default)]
pub struct Model {
    pub name: String,
    pub parts: Vec<Part>,
    /// Index into the skeleton list.
    pub skeleton: Option<usize>,
    pub marks: Vec<Mark>,
}

#[derive(Clone, Debug)]
pub struct Part {
    pub mat: MatId,
    pub mesh: MeshData,
    /// Rigid part that follows a bone.
    pub bone: Option<u32>,
    /// Coarser versions made by hand and their errors, may be empty meshes.
    pub levels: Vec<(MeshData, f32)>,
    /// Shared by parts that change level together.
    pub sphere: Option<[f32; 4]>,
}

impl Model {
    pub fn bounds(&self) -> (Vec3, Vec3) {
        self.parts.iter().map(|p| p.mesh.bounds()).fold(
            (Vec3::INFINITY, Vec3::NEG_INFINITY),
            |(lo, hi), (a, b)| (lo.min(a), hi.max(b)),
        )
    }

    pub fn triangles(&self) -> usize {
        self.parts.iter().map(|p| p.mesh.idx.len() / 3).sum()
    }
}

/// Texture coordinate scale and look are properties of the current material.
pub struct B {
    parts: BTreeMap<(MatId, Option<u32>), MeshData>,
    pub xf: Affine3A,
    stack: Vec<Affine3A>,
    mat: MatId,
    tile: f32,
    bone: Option<u32>,
    pub rng: Rng,
    /// Added to every uv of the current primitive, in metres.
    uv_shift: Vec2,
    pub skeleton: Option<usize>,
    /// Finished parts with their own levels.
    pub ready: Vec<Part>,
    /// Edge wear of the following boxes and extrusions, 0 for none.
    pub wear: f32,
    /// Engravings for models with a texture of their own, in model space.
    pub marks: Vec<Mark>,
}

pub fn t(x: f32, y: f32, z: f32) -> Affine3A {
    Affine3A::from_translation(vec3(x, y, z))
}
pub fn rx(a: f32) -> Affine3A {
    Affine3A::from_rotation_x(a.to_radians())
}
pub fn ry(a: f32) -> Affine3A {
    Affine3A::from_rotation_y(a.to_radians())
}
pub fn rz(a: f32) -> Affine3A {
    Affine3A::from_rotation_z(a.to_radians())
}

impl B {
    pub fn new(name: &str) -> Self {
        Self {
            parts: BTreeMap::new(),
            xf: Affine3A::IDENTITY,
            stack: Vec::new(),
            mat: Mat::by_name("steel"),
            tile: 1.0,
            bone: None,
            rng: Rng::from_name(name),
            uv_shift: Vec2::ZERO,
            skeleton: None,
            ready: Vec::new(),
            wear: 0.0,
            marks: Vec::new(),
        }
    }

    pub fn finish(self, name: &str) -> Model {
        let mut parts: Vec<Part> = self
            .parts
            .into_iter()
            .filter(|(_, mesh)| !mesh.idx.is_empty())
            .map(|((mat, bone), mesh)| Part { mat, mesh, bone, levels: Vec::new(), sphere: None })
            .chain(self.ready)
            .collect();
        // Ids depend on which thread was first, names do not.
        parts.sort_by(|a, b| (&Mat::get(a.mat).name, a.bone).cmp(&(&Mat::get(b.mat).name, b.bone)));
        Model { name: name.into(), parts, skeleton: self.skeleton, marks: self.marks }
    }

    pub fn mat(&mut self, name: &str) -> &mut Self {
        self.mat = Mat::by_name(name);
        self.tile = Mat::get(self.mat).tile;
        self
    }

    pub fn mat_id(&mut self, id: MatId) -> &mut Self {
        self.mat = id;
        self.tile = Mat::get(id).tile;
        self
    }

    pub fn bone(&mut self, bone: Option<u32>) -> &mut Self {
        self.bone = bone;
        self
    }

    /// Runs `f` with an extra local transform.
    pub fn at(&mut self, m: Affine3A, f: impl FnOnce(&mut Self)) -> &mut Self {
        self.stack.push(self.xf);
        self.xf *= m;
        f(self);
        self.xf = self.stack.pop().expect("balanced");
        self
    }

    /// Shifts the texture randomly, so repeated parts don't look alike.
    pub fn vary(&mut self) -> &mut Self {
        self.uv_shift = vec2(self.rng.range(0.0, 7.0), self.rng.range(0.0, 7.0));
        self
    }

    /// Adds a mesh whose uvs are in metres.
    pub fn add(&mut self, mut mesh: MeshData) {
        let (tile, shift) = (self.tile, self.uv_shift);
        mesh.uv.iter_mut().for_each(|uv| *uv = (*uv + shift) / tile);
        self.add_raw(mesh);
    }

    /// Adds a mesh whose uvs are final.
    pub fn add_raw(&mut self, mut mesh: MeshData) {
        mesh.transform(&self.xf);
        self.parts.entry((self.mat, self.bone)).or_default().append(&mesh);
    }

    /// Box from centre and half size with chamfered edges.
    pub fn cube(&mut self, c: Vec3, h: Vec3, bevel: f32) -> &mut Self {
        let mut m = if self.wear > 0.0 { worn_cube(c, h, bevel, None, self.wear) } else { cube_mesh(c, h, bevel, None) };
        m.paint.resize(m.pos.len(), Vec3::ZERO);
        self.add(m);
        self
    }

    /// Box given by its corners.
    pub fn bx(&mut self, lo: [f32; 3], hi: [f32; 3], bevel: f32) -> &mut Self {
        let (lo, hi) = (Vec3::from(lo), Vec3::from(hi));
        self.cube((lo + hi) * 0.5, (hi - lo).abs() * 0.5, bevel)
    }

    /// Board with the wood grain along its longest side, every one textured differently.
    pub fn plank(&mut self, c: Vec3, h: Vec3) -> &mut Self {
        let saved = self.uv_shift;
        self.vary();
        let axis = if h.x >= h.y && h.x >= h.z { 0 } else { usize::from(h.y < h.z) + 1 };
        let bevel = h.min_element() * 0.25;
        let bevel = bevel.min(0.012);
        self.add(if self.wear > 0.0 { worn_cube(c, h, bevel, Some(axis), self.wear) } else { cube_mesh(c, h, bevel, Some(axis)) });
        self.uv_shift = saved;
        self
    }

    /// A plank with slightly irregular placement.
    pub fn rough_plank(&mut self, c: Vec3, h: Vec3, wobble: f32) -> &mut Self {
        let r = &mut self.rng;
        let angle = |r: &mut Rng| r.range(-wobble, wobble);
        let m = Affine3A::from_translation(c)
            * rx(angle(r) * 0.3)
            * ry(angle(r) * 0.3)
            * rz(angle(r));
        self.at(m, |b| {
            b.plank(Vec3::ZERO, h);
        })
    }

    /// Cylinder or cone between two points.
    pub fn cyl(&mut self, a: Vec3, b: Vec3, ra: f32, rb: f32, seg: u32) -> &mut Self {
        let len = a.distance(b);
        let rot = Quat::from_rotation_arc(Vec3::Y, (b - a).normalize_or(Vec3::Y));
        let m = Affine3A::from_rotation_translation(rot, a);
        let c = (ra.min(rb) * 0.12).min(len * 0.2).min(0.02);
        let profile = [(0.0, 0.0), (ra - c, 0.0), (ra, c), (rb, len - c), (rb - c, len), (0.0, len)];
        self.at(m, |s| {
            s.lathe(&profile, seg, TAU);
        })
    }

    pub fn cyl_y(&mut self, c: [f32; 3], r: f32, h: f32, seg: u32) -> &mut Self {
        let c = Vec3::from(c);
        self.cyl(c, c + Vec3::Y * h, r, r, seg)
    }

    /// Open pipe with wall thickness.
    pub fn pipe(&mut self, a: Vec3, b: Vec3, r: f32, wall: f32, seg: u32) -> &mut Self {
        let len = a.distance(b);
        let rot = Quat::from_rotation_arc(Vec3::Y, (b - a).normalize_or(Vec3::Y));
        let i = r - wall;
        let profile = [(i, 0.0), (r, 0.0), (r, len), (i, len), (i, 0.0)];
        self.at(Affine3A::from_rotation_translation(rot, a), |s| {
            s.lathe(&profile, seg, TAU);
        })
    }

    /// Revolves (radius, height) pairs around y. Runs bottom to top on the outside.
    pub fn lathe(&mut self, profile: &[(f32, f32)], seg: u32, arc: f32) -> &mut Self {
        let mut m = MeshData::default();
        let mut run = 0.0;
        let normals: Vec<Vec2> = profile
            .windows(2)
            .map(|w| vec2(w[1].1 - w[0].1, w[0].0 - w[1].0).normalize_or(Vec2::ZERO))
            .collect();
        let widest = profile.iter().map(|p| p.0).fold(0.0, f32::max);
        for (i, w) in profile.windows(2).enumerate() {
            let len = vec2(w[1].0 - w[0].0, w[1].1 - w[0].1).length();
            if len < 1e-6 {
                continue;
            }
            let soft = |j: Option<usize>| {
                let other = j.and_then(|j| normals.get(j)).copied().unwrap_or(Vec2::ZERO);
                if other.dot(normals[i]) > 0.7 { (other + normals[i]).normalize() } else { normals[i] }
            };
            let (na, nb) = (soft(i.checked_sub(1)), soft(Some(i + 1)));
            let flat = normals[i].y.abs() > 0.8;
            let base = m.pos.len() as u32;
            for s in 0..=seg {
                let a = arc * s as f32 / seg as f32;
                let dir = vec3(a.cos(), 0.0, -a.sin());
                for (p, n, v) in [(w[0], na, run), (w[1], nb, run + len)] {
                    let pos = dir * p.0 + Vec3::Y * p.1;
                    let uv = if flat { vec2(pos.x, pos.z) } else { vec2(a * widest, -v) };
                    m.push(pos, dir * n.x + Vec3::Y * n.y, uv);
                }
            }
            for s in 0..seg {
                let q = base + s * 2;
                if w[0].0 > 1e-6 {
                    m.idx.extend([q, q + 2, q + 1]);
                }
                if w[1].0 > 1e-6 {
                    m.idx.extend([q + 2, q + 3, q + 1]);
                }
                if w[0].0 <= 1e-6 && w[1].0 <= 1e-6 {
                    continue;
                }
            }
            run += len;
        }
        // Collapsed rings make one of the two triangles degenerate, the cooker drops it.
        self.add(m);
        self
    }

    /// Round bar along a path, with a radius per point.
    pub fn tube_r(&mut self, path: &[Vec3], radii: &[f32], seg: u32) -> &mut Self {
        self.add(tube_mesh(path, radii, seg));
        self
    }

    pub fn tube(&mut self, path: &[Vec3], r: f32, seg: u32) -> &mut Self {
        self.tube_r(path, &vec![r; path.len()], seg)
    }

    /// Smooth cable or hose through control points.
    pub fn cable(&mut self, points: &[Vec3], r: f32, seg: u32) -> &mut Self {
        let path = spline(points, 6);
        self.tube(&path, r, seg)
    }

    pub fn sphere(&mut self, c: Vec3, r: Vec3, seg: u32) -> &mut Self {
        let rings = seg / 2;
        let profile: Vec<_> = (0..=rings)
            .map(|i| {
                let a = PI * i as f32 / rings as f32;
                (a.sin().max(0.0), -a.cos())
            })
            .collect();
        self.at(Affine3A::from_scale_rotation_translation(r, Quat::IDENTITY, c), |s| {
            s.lathe(&profile, seg, TAU);
        })
    }

    pub fn torus(&mut self, c: Vec3, axis: Vec3, r: f32, tube: f32, seg: u32, sides: u32) -> &mut Self {
        let rot = Quat::from_rotation_arc(Vec3::Y, axis.normalize());
        let path: Vec<Vec3> = (0..=seg)
            .map(|i| {
                let a = TAU * i as f32 / seg as f32;
                c + rot * vec3(a.cos() * r, 0.0, a.sin() * r)
            })
            .collect();
        self.tube(&path, tube, sides)
    }

    /// Windings of cord or tape around the line a..b.
    pub fn wrap(&mut self, a: Vec3, b: Vec3, r: f32, cord: f32, turns: u32) -> &mut Self {
        let rot = Quat::from_rotation_arc(Vec3::Y, (b - a).normalize());
        let n = turns * 14;
        let path: Vec<Vec3> = (0..=n)
            .map(|i| {
                let f = i as f32 / n as f32;
                let ang = f * turns as f32 * TAU;
                a.lerp(b, f) + rot * vec3(ang.cos() * r, 0.0, ang.sin() * r)
            })
            .collect();
        self.tube(&path, cord, 6)
    }

    /// Hexagonal bolt head on a surface.
    pub fn bolt(&mut self, p: Vec3, n: Vec3, r: f32) -> &mut Self {
        self.cyl(p - n * r * 0.1, p + n * r * 0.7, r, r * 0.9, 6)
    }

    /// Polygon in the xy plane (counter-clockwise), extruded along z around 0. The rim is
    /// chamfered by `bevel`.
    pub fn extrude(&mut self, poly: &[Vec2], depth: f32, bevel: f32) -> &mut Self {
        self.add(extrude_mesh(poly, depth, bevel, 0.5));
        self
    }

    /// Extrusion whose thickness follows `half(p)`, for blades that taper to an edge.
    pub fn blade(&mut self, poly: &[Vec2], half: impl Fn(Vec2) -> f32) -> &mut Self {
        let tris = triangulate(poly);
        let mut m = MeshData::default();
        let mut soup = Soup::default();
        for side in [1.0, -1.0] {
            for t in tris.as_chunks::<3>().0 {
                let mut p = t.map(|i| {
                    let q = poly[i as usize];
                    vec3(q.x, q.y, side * half(q))
                });
                if side < 0.0 {
                    p.swap(1, 2);
                }
                soup.tri(p, p.map(|p| vec2(p.x, p.y)));
            }
        }
        for i in 0..poly.len() {
            let (a, b) = (poly[i], poly[(i + 1) % poly.len()]);
            let (ha, hb) = (half(a), half(b));
            let q = [vec3(a.x, a.y, ha), vec3(a.x, a.y, -ha), vec3(b.x, b.y, -hb), vec3(b.x, b.y, hb)];
            soup.quad(q, q.map(|p| vec2(p.x + p.z, p.y)));
        }
        m.append(&soup.smooth(35.0));
        self.add(m);
        self
    }

    /// Skins a list of rings with equal point counts, computing normals with a crease angle.
    pub fn loft(&mut self, rings: &[Vec<Vec3>], closed: bool, caps: bool, crease: f32) -> &mut Self {
        self.add(loft_mesh(rings, closed, caps, crease));
        self
    }

    /// Sheet from a height function: `f(u, v)` in 0..1 gives the point, thickness goes along -normal.
    pub fn sheet(&mut self, nu: u32, nv: u32, size: Vec2, f: impl Fn(f32, f32) -> Vec3) -> &mut Self {
        self.add(sheet_mesh(nu, nv, size, f));
        self
    }

    /// Corrugated iron in the xy plane, centred, ribs along y, seen from both sides.
    pub fn corrugated(&mut self, w: f32, h: f32, pitch: f32, amp: f32) -> &mut Self {
        let waves = (w / pitch).round().max(1.0);
        let nu = (waves as u32) * if pitch < 0.12 { 4 } else { 6 };
        for side in [1.0f32, -1.0] {
            let bend = self.rng.range(-0.004, 0.004);
            let mut m = sheet_mesh(nu, 1, vec2(w, h), |u, v| {
                let z = (u * waves * TAU).sin() * amp + side * 0.0015 + bend * (v * PI).sin();
                vec3((u - 0.5) * w, (v - 0.5) * h, z)
            });
            if side < 0.0 {
                m.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
                m.nrm.iter_mut().for_each(|n| *n = -*n);
            }
            self.add(m);
        }
        self
    }

    /// Flat card with explicit uvs; use with double sided materials.
    pub fn card(&mut self, q: [Vec3; 4], uv: [Vec2; 4], normal: Option<Vec3>) -> &mut Self {
        let n = (q[1] - q[0]).cross(q[3] - q[0]).normalize_or(Vec3::Y);
        let mut m = MeshData::default();
        for i in 0..4 {
            m.push(q[i], normal.unwrap_or(n), uv[i]);
        }
        m.idx.extend([0, 1, 2, 0, 2, 3]);
        self.add_raw(m);
        self
    }

    /// Rectangle showing the region (x, y, w, h in 0..1) of an atlas. `c` is the centre,
    /// `u` and `v` are the half axes to the right and up.
    pub fn decal(&mut self, c: Vec3, u: Vec3, v: Vec3, r: [f32; 4]) -> &mut Self {
        let q = [c - u - v, c + u - v, c + u + v, c - u + v];
        let (a, b) = (vec2(r[0], r[1]), vec2(r[0] + r[2], r[1] + r[3]));
        self.card(q, [vec2(a.x, b.y), b, vec2(b.x, a.y), a], None)
    }
}

/// Uv axes of a box face. With a grain axis, v runs along it.
fn face_uv(p: Vec3, axis: usize, grain: Option<usize>) -> Vec2 {
    let (mut u, mut v) = match axis {
        0 => (2, 1),
        1 => (0, 2),
        _ => (0, 1),
    };
    if let Some(g) = grain
        && g == u
    {
        std::mem::swap(&mut u, &mut v);
    }
    vec2(p[u], -p[v])
}

pub fn cube_mesh(c: Vec3, h: Vec3, bevel: f32, grain: Option<usize>) -> MeshData {
    let mut m = MeshData::default();
    let bev = bevel.min(h.min_element() * 0.49).max(0.0);
    let inner = h - Vec3::splat(bev);
    // Corner of a face: on the face plane, inset by the bevel in the other two axes.
    let corner = |axis: usize, s: Vec3| {
        let mut p = inner * s;
        p[axis] = h[axis] * s[axis];
        p + c
    };
    let unit = |axis: usize, s: f32| {
        let mut n = Vec3::ZERO;
        n[axis] = s;
        n
    };
    for axis in 0..3 {
        let (a, b) = ((axis + 1) % 3, (axis + 2) % 3);
        for side in [1.0f32, -1.0] {
            let sign = |x: f32, y: f32| {
                let mut s = Vec3::ZERO;
                s[axis] = side;
                s[a] = x * side;
                s[b] = y;
                s
            };
            let q = [sign(-1.0, -1.0), sign(1.0, -1.0), sign(1.0, 1.0), sign(-1.0, 1.0)]
                .map(|s| corner(axis, s));
            let base = m.pos.len() as u32;
            for p in q {
                m.push(p, unit(axis, side), face_uv(p, axis, grain));
            }
            m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
        }
    }
    if bev <= 1e-5 {
        return m;
    }
    // Edges between face `axis` and face `a`, running along `b`.
    for axis in 0..3 {
        let (a, b) = ((axis + 1) % 3, (axis + 2) % 3);
        for sx in [1.0f32, -1.0] {
            for sy in [1.0f32, -1.0] {
                let mut s = Vec3::ZERO;
                s[axis] = sx;
                s[a] = sy;
                let at = |z: f32| {
                    let mut s = s;
                    s[b] = z;
                    s
                };
                let base = m.pos.len() as u32;
                for (ax, z) in [(axis, -1.0), (a, -1.0), (a, 1.0), (axis, 1.0)] {
                    let p = corner(ax, at(z));
                    m.push(p, unit(ax, s[ax]), face_uv(p, axis, grain));
                }
                if sx * sy > 0.0 {
                    m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
                } else {
                    m.idx.extend([base, base + 2, base + 1, base, base + 3, base + 2]);
                }
            }
        }
    }
    for i in 0..8 {
        let s = vec3(
            if i & 1 == 0 { 1.0 } else { -1.0 },
            if i & 2 == 0 { 1.0 } else { -1.0 },
            if i & 4 == 0 { 1.0 } else { -1.0 },
        );
        let base = m.pos.len() as u32;
        for axis in 0..3 {
            let p = corner(axis, s);
            m.push(p, unit(axis, s[axis]), face_uv(p, 1, grain));
        }
        if s.x * s.y * s.z > 0.0 {
            m.idx.extend([base, base + 1, base + 2]);
        } else {
            m.idx.extend([base, base + 2, base + 1]);
        }
    }
    m
}

/// Like `cube_mesh`, with a band along the edges where paint and dirt have rubbed off.
pub fn worn_cube(c: Vec3, h: Vec3, bevel: f32, grain: Option<usize>, wear: f32) -> MeshData {
    let mut m = cube_mesh(c, h, bevel, grain);
    let bev = bevel.min(h.min_element() * 0.49).max(0.0);
    let mid = h.x + h.y + h.z - h.min_element() - h.max_element();
    m.paint = vec![Vec3::Z * wear; m.pos.len()];
    if mid < 0.03 {
        return m;
    }
    // The first 24 vertices are the faces: give each a rim and a clean middle
    let faces: Vec<u32> = m.idx.drain(..36).collect();
    for f in faces.as_chunks::<6>().0 {
        let q = [f[0], f[1], f[2], f[5]].map(|i| i as usize);
        let p = q.map(|i| m.pos[i]);
        let (u, v) = (p[1] - p[0], p[3] - p[0]);
        let band = |l: f32| (0.022f32 + bev).min(l * 0.3) / l.max(1e-5);
        let (fu, fv) = (band(u.length()), band(v.length()));
        let base = m.pos.len() as u32;
        for (x, y) in [(fu, fv), (1.0 - fu, fv), (1.0 - fu, 1.0 - fv), (fu, 1.0 - fv)] {
            let uv = m.uv[q[0]] + (m.uv[q[1]] - m.uv[q[0]]) * x + (m.uv[q[3]] - m.uv[q[0]]) * y;
            let n = m.nrm[q[0]];
            m.push(p[0] + u * x + v * y, n, uv);
            m.paint.push(Vec3::ZERO);
        }
        m.idx.extend([base, base + 1, base + 2, base, base + 2, base + 3]);
        for k in 0..4 {
            let j = (k + 1) % 4;
            let (a, b) = (q[k] as u32, q[j] as u32);
            m.idx.extend([a, b, base + j as u32, a, base + j as u32, base + k as u32]);
        }
    }
    m
}

pub fn tube_mesh(path: &[Vec3], radii: &[f32], seg: u32) -> MeshData {
    let mut m = MeshData::default();
    let n = path.len();
    let closed = n > 3 && path[0].distance(path[n - 1]) < 1e-5;
    let dir = |i: usize| {
        let a = if i > 0 { path[i - 1] } else if closed { path[n - 2] } else { path[0] };
        let b = if i + 1 < n { path[i + 1] } else if closed { path[1] } else { path[n - 1] };
        (b - a).normalize_or(Vec3::Y)
    };
    let mut side = dir(0).any_orthonormal_vector();
    let mut run = 0.0;
    let widest = radii.iter().copied().fold(0.0, f32::max);
    for i in 0..n {
        let d = dir(i);
        side = (side - d * d.dot(side)).normalize_or(d.any_orthonormal_vector());
        let up = d.cross(side);
        if i > 0 {
            run += path[i].distance(path[i - 1]);
        }
        for s in 0..=seg {
            let a = TAU * s as f32 / seg as f32;
            let r = side * a.cos() + up * a.sin();
            m.push(path[i] + r * radii[i], r, vec2(a * widest, -run));
        }
    }
    let ring = seg + 1;
    for i in 0..n as u32 - 1 {
        for s in 0..seg {
            let q = i * ring + s;
            m.idx.extend([q, q + 1, q + ring, q + 1, q + ring + 1, q + ring]);
        }
    }
    if !closed {
        for (i, flip) in [(0, true), (n - 1, false)] {
            if radii[i] < 1e-4 {
                continue;
            }
            let normal = if flip { -dir(i) } else { dir(i) };
            let base = m.pos.len() as u32;
            for s in 0..seg {
                let p = m.pos[i * ring as usize + s as usize];
                let rel = p - path[i];
                m.push(p, normal, vec2(rel.x + rel.y, rel.z + rel.y));
            }
            for s in 1..seg - 1 {
                let (a, b) = if flip { (s + 1, s) } else { (s, s + 1) };
                m.idx.extend([base, base + a, base + b]);
            }
        }
    }
    m
}

/// Catmull-Rom through all points.
pub fn spline(points: &[Vec3], steps: u32) -> Vec<Vec3> {
    let n = points.len();
    let mut out = Vec::new();
    for i in 0..n - 1 {
        let p0 = points[i.saturating_sub(1)];
        let (p1, p2) = (points[i], points[i + 1]);
        let p3 = points[(i + 2).min(n - 1)];
        for s in 0..steps {
            let f = s as f32 / steps as f32;
            let (f2, f3) = (f * f, f * f * f);
            out.push(
                (p1 * 2.0
                    + (p2 - p0) * f
                    + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * f2
                    + (p1 * 3.0 - p0 - p2 * 3.0 + p3) * f3)
                    * 0.5,
            );
        }
    }
    out.push(points[n - 1]);
    out
}

/// Ear clipping of a simple counter-clockwise polygon.
pub fn triangulate(poly: &[Vec2]) -> Vec<u32> {
    let cross = |a: Vec2, b: Vec2, c: Vec2| (b - a).perp_dot(c - a);
    let mut left: Vec<u32> = (0..poly.len() as u32).collect();
    let mut out = Vec::new();
    while left.len() > 3 {
        let n = left.len();
        let ear = (0..n).find(|&i| {
            let [a, b, c] = [left[(i + n - 1) % n], left[i], left[(i + 1) % n]];
            let [pa, pb, pc] = [a, b, c].map(|i| poly[i as usize]);
            cross(pa, pb, pc) > 1e-12
                && left.iter().all(|&k| {
                    let p = poly[k as usize];
                    k == a
                        || k == b
                        || k == c
                        || cross(pa, pb, p) < 0.0
                        || cross(pb, pc, p) < 0.0
                        || cross(pc, pa, p) < 0.0
                })
        });
        let i = ear.unwrap_or(0);
        out.extend([left[(i + n - 1) % n], left[i], left[(i + 1) % n]]);
        left.remove(i);
    }
    out.extend(&left);
    out
}

fn extrude_mesh(poly: &[Vec2], depth: f32, bevel: f32, anchor: f32) -> MeshData {
    let n = poly.len();
    // Inset along the averaged edge normals.
    let normal = |i: usize| {
        let (a, b) = (poly[i], poly[(i + 1) % n]);
        let d = (b - a).normalize_or(Vec2::X);
        vec2(d.y, -d.x)
    };
    let inset: Vec<Vec2> = (0..n)
        .map(|i| {
            let (a, b) = (normal((i + n - 1) % n), normal(i));
            let miter = (a + b).normalize_or(b);
            poly[i] - miter * (bevel / miter.dot(b).max(0.4))
        })
        .collect();
    let (front, back) = (depth * anchor, -depth * (1.0 - anchor));
    let mut soup = Soup::default();
    let tris = triangulate(poly);
    for t in tris.as_chunks::<3>().0 {
        let p = t.map(|i| inset[i as usize]);
        soup.tri(p.map(|p| p.extend(front)), p);
        let r = [p[0], p[2], p[1]];
        soup.tri(r.map(|p| p.extend(back)), r);
    }
    let mut run = 0.0;
    for i in 0..n {
        let j = (i + 1) % n;
        let len = poly[i].distance(poly[j]);
        let rows = [
            (inset[i], inset[j], front),
            (poly[i], poly[j], front - bevel),
            (poly[i], poly[j], back + bevel),
            (inset[i], inset[j], back),
        ];
        for w in rows.windows(2) {
            let (hi, lo) = (w[0], w[1]);
            if hi.2 - lo.2 < 1e-6 {
                continue;
            }
            soup.quad(
                [hi.0.extend(hi.2), lo.0.extend(lo.2), lo.1.extend(lo.2), hi.1.extend(hi.2)],
                [vec2(run, -hi.2), vec2(run, -lo.2), vec2(run + len, -lo.2), vec2(run + len, -hi.2)],
            );
        }
        run += len;
    }
    soup.smooth(50.0)
}

pub fn loft_mesh(rings: &[Vec<Vec3>], closed: bool, caps: bool, crease: f32) -> MeshData {
    let mut soup = Soup::default();
    let n = rings[0].len();
    let count = if closed { n } else { n - 1 };
    let mut run = 0.0;
    // Perimeter coordinates of the longest ring keep the texture scale sane.
    let perimeter = |r: &Vec<Vec3>| -> Vec<f32> {
        let mut acc = vec![0.0];
        for i in 0..count {
            acc.push(acc[i] + r[i].distance(r[(i + 1) % n]));
        }
        acc
    };
    let longest = rings
        .iter()
        .map(perimeter)
        .max_by(|a, b| a[count].total_cmp(&b[count]))
        .expect("at least one ring");
    let centre = |r: &Vec<Vec3>| r.iter().sum::<Vec3>() / n as f32;
    for w in rings.windows(2) {
        let len = centre(&w[0]).distance(centre(&w[1])).max(1e-4);
        for i in 0..count {
            let j = (i + 1) % n;
            soup.quad(
                [w[0][i], w[0][j], w[1][j], w[1][i]],
                [
                    vec2(longest[i], -run),
                    vec2(longest[i + 1], -run),
                    vec2(longest[i + 1], -run - len),
                    vec2(longest[i], -run - len),
                ],
            );
        }
        run += len;
    }
    if caps && closed {
        for (ring, flip) in [(&rings[0], true), (&rings[rings.len() - 1], false)] {
            let c = centre(ring);
            for i in 0..n {
                let j = (i + 1) % n;
                let p = if flip { [c, ring[j], ring[i]] } else { [c, ring[i], ring[j]] };
                let nrm = (p[1] - p[0]).cross(p[2] - p[0]).normalize_or(Vec3::Y);
                soup.tri(p, p.map(|p| planar_uv(p, nrm)));
            }
        }
    }
    soup.smooth(crease)
}

/// Box projection for a surface with this normal.
pub fn planar_uv(p: Vec3, n: Vec3) -> Vec2 {
    let a = n.abs();
    if a.y >= a.x && a.y >= a.z {
        vec2(p.x, p.z)
    } else if a.x >= a.z {
        vec2(p.z, -p.y)
    } else {
        vec2(p.x, -p.y)
    }
}

pub fn sheet_mesh(nu: u32, nv: u32, size: Vec2, f: impl Fn(f32, f32) -> Vec3) -> MeshData {
    let mut m = MeshData::default();
    let e = 1e-3;
    for j in 0..=nv {
        for i in 0..=nu {
            let (u, v) = (i as f32 / nu as f32, j as f32 / nv as f32);
            let du = f(u + e, v) - f(u - e, v);
            let dv = f(u, v + e) - f(u, v - e);
            m.push(f(u, v), du.cross(dv).normalize_or(Vec3::Y), vec2(u * size.x, -v * size.y));
        }
    }
    let row = nu + 1;
    for j in 0..nv {
        for i in 0..nu {
            let q = j * row + i;
            m.idx.extend([q, q + 1, q + row + 1, q, q + row + 1, q + row]);
        }
    }
    m
}

/// Loose triangles that get smooth normals up to a crease angle.
#[derive(Default)]
pub struct Soup {
    tris: Vec<([Vec3; 3], [Vec2; 3])>,
}

impl Soup {
    pub fn tri(&mut self, p: [Vec3; 3], uv: [Vec2; 3]) {
        self.tris.push((p, uv));
    }

    pub fn quad(&mut self, p: [Vec3; 4], uv: [Vec2; 4]) {
        self.tri([p[0], p[1], p[2]], [uv[0], uv[1], uv[2]]);
        self.tri([p[0], p[2], p[3]], [uv[0], uv[2], uv[3]]);
    }

    pub fn smooth(&self, crease_degrees: f32) -> MeshData {
        use std::collections::HashMap;
        let key = |p: Vec3| (p * 20000.0).round().as_ivec3();
        let limit = crease_degrees.to_radians().cos();
        let faces: Vec<(Vec3, f32)> = self
            .tris
            .iter()
            .map(|(p, _)| {
                let c = (p[1] - p[0]).cross(p[2] - p[0]);
                (c.normalize_or(Vec3::ZERO), c.length())
            })
            .collect();
        let mut around: HashMap<_, Vec<usize>> = HashMap::new();
        for (i, (p, _)) in self.tris.iter().enumerate() {
            for p in p {
                around.entry(key(*p)).or_default().push(i);
            }
        }
        let mut m = MeshData::default();
        for (i, (p, uv)) in self.tris.iter().enumerate() {
            if faces[i].1 < 1e-12 {
                continue;
            }
            for k in 0..3 {
                let n: Vec3 = around[&key(p[k])]
                    .iter()
                    .filter(|&&j| faces[j].0.dot(faces[i].0) >= limit)
                    .map(|&j| faces[j].0 * faces[j].1)
                    .sum();
                let at = m.push(p[k], n.normalize_or(faces[i].0), uv[k]);
                m.idx.push(at);
            }
        }
        m
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Triangles must wind with their normals.
    fn assert_outward(m: &MeshData) {
        for t in m.idx.as_chunks::<3>().0 {
            let p = t.map(|i| m.pos[i as usize]);
            let face = (p[1] - p[0]).cross(p[2] - p[0]);
            let n: Vec3 = t.iter().map(|&i| m.nrm[i as usize]).sum();
            assert!(face.length() < 1e-9 || face.dot(n) > 0.0, "{p:?} {n:?}");
        }
    }

    fn volume(m: &MeshData) -> f32 {
        let p = |i: u32| m.pos[i as usize];
        m.idx.as_chunks::<3>().0.iter().map(|t| p(t[0]).dot(p(t[1]).cross(p(t[2]))) / 6.0).sum()
    }

    #[test]
    fn primitives_are_closed_and_face_outwards() {
        let cube = cube_mesh(vec3(3.0, 0.0, 0.0), vec3(1.0, 0.5, 2.0), 0.05, Some(2));
        assert_outward(&cube);
        assert!((volume(&cube) - 8.0).abs() < 0.1, "{}", volume(&cube));

        let mut b = B::new("t");
        b.cyl(Vec3::X, vec3(1.0, 0.0, 3.0), 1.0, 1.0, 48);
        let m = b.finish("t").parts.remove(0).mesh;
        assert_outward(&m);
        assert!((volume(&m) - 3.0 * PI).abs() < 0.2, "{}", volume(&m));

        let l = [vec2(0.0, 0.0), vec2(2.0, 0.0), vec2(2.0, 1.0), vec2(1.0, 1.0), vec2(1.0, 2.0), vec2(0.0, 2.0)];
        let m = extrude_mesh(&l, 1.0, 0.01, 0.5);
        assert_outward(&m);
        assert!((volume(&m) - 3.0).abs() < 0.1, "{}", volume(&m));

        let m = tube_mesh(&[Vec3::ZERO, Vec3::X, vec3(1.0, 1.0, 0.0)], &[0.1; 3], 8);
        assert_outward(&m);
        assert!(volume(&m) > 0.0);
    }

    #[test]
    fn mirrored_transforms_keep_front_faces() {
        let mut m = cube_mesh(Vec3::ZERO, Vec3::ONE, 0.1, None);
        m.transform(&Affine3A::from_scale(vec3(-1.0, 2.0, 1.0)));
        assert_outward(&m);
        assert!(volume(&m) > 0.0);
    }
}
