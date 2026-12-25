//! Buildings and ruins of the old world in tiling surfaces made with localpipe (`crate::surface`): one small set for
//! the whole town. The shapes are those of `ruins` and `buildings`; what is exchanged here is only the material of
//! a part, and its uvs are scaled to the new one. A surface that is missing leaves the old material where it was.

use std::collections::btree_map::Entry;
use std::collections::{BTreeMap, HashMap};

use glam::{Vec2, Vec3, vec2};

use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData, Part};
use crate::surface;

/// (shade, picture, metres one repeat covers, material whose dirt and worn edges it gets, tint). Shades of one
/// picture cost a draw each and no memory. They are called after the old materials: parts are sorted by name, and
/// `bake::weather` spends its triangles in that order.
type Shade = (&'static str, &'static str, f32, &'static str, [f32; 3]);

const SHADES: &[Shade] = &[
    ("plaster_town", "town_plaster", 3.0, "plaster", [1.04, 1.0, 0.94]),
    ("plaster_moss_town", "town_plaster", 3.0, "plaster", [1.16, 1.03, 0.86]),
    ("paint_peel_town", "town_paint", 3.0, "plaster", [0.72, 0.86, 0.78]),
    ("paint_peel_warm_town", "town_paint", 3.0, "plaster", [1.05, 0.94, 0.72]),
    // Not the paint of the walls: its water streaks would run across a ceiling
    ("plaster_ceiling_town", "town_floor", 4.6, "plaster", [1.75, 1.7, 1.58]),
    ("tiles_town", "town_tiles", 2.0, "tiles", [1.0; 3]),
    ("concrete_floor_town", "town_floor", 4.0, "concrete_floor", [1.0; 3]),
    ("concrete_bare_town", "town_concrete", 3.0, "concrete", [0.95, 0.94, 0.9]),
    ("concrete_old_town", "town_concrete", 3.0, "concrete", [0.7, 0.68, 0.63]),
    ("concrete_dark_town", "town_concrete", 3.0, "concrete", [0.5, 0.49, 0.47]),
    ("concrete_moss_town", "town_concrete", 3.0, "concrete", [0.46, 0.48, 0.4]),
    // Wide level faces of the four above, see `without_line`
    ("concrete_bare_flat_town", "town_floor", 4.0, "concrete", [1.24, 1.22, 1.17]),
    ("concrete_old_flat_town", "town_floor", 4.0, "concrete", [0.91, 0.88, 0.82]),
    ("concrete_dark_flat_town", "town_floor", 4.0, "concrete", [0.65, 0.64, 0.61]),
];

/// Models built from the set.
pub const TOWN: &[&str] = &[
    "house_ruin",
    "shop_ruin",
    "factory_hall",
    "hospital_block",
    "apartment_block",
    "bunker_shell",
    "climate_station_hall",
    "overpass",
    "ruin_wall",
    "ruin_wall_broken",
    "ruin_pillar",
    "ruin_floor",
];

fn shade(name: &str) -> Option<MatId> {
    let (name, picture, tile, like, tint) = SHADES.iter().find(|s| s.0 == name)?;
    surface::has(picture).then(|| surface::tinted(name, picture, *tile, like, *tint))
}

/// Name of a material of the set for `B::mat`, or `old` while its picture is missing.
pub fn or<'a>(name: &'a str, old: &'a str) -> &'a str {
    if shade(name).is_some() { name } else { old }
}

/// What takes the place of an old material: a shade of the set or another material of the library.
fn instead(model: &str, old: &str) -> Option<MatId> {
    shade(match old {
        // Mould and crumbling bricks suit a wall that stands alone better than streaks and straight courses
        "plaster_moss" | "brick_old" if model.starts_with("ruin_wall") => return None,
        // Bricks show through the old plaster of the hospital: as good, and another look in the street
        "plaster" if model == "hospital_block" => return None,
        "plaster_moss" | "plaster" if model == "house_ruin" => "plaster_moss_town",
        "plaster_moss" | "plaster" => "plaster_town",
        "paint_peel" => "paint_peel_town",
        "paint_peel_warm" => "paint_peel_warm_town",
        "tiles" => "tiles_town",
        "concrete_floor" => "concrete_floor_town",
        "concrete" => "concrete_bare_town",
        "concrete_old" => "concrete_old_town",
        "concrete_dark" => "concrete_dark_town",
        // Elsewhere it is the foot of a wall, where the moss of the old one looks right
        "concrete_moss" if model == "bunker_shell" => "concrete_moss_town",
        // The softer of the two old brick walls gives way to the sharper one, in its own warm red
        "brick_old" if surface::has("town_plaster") => {
            return Some(Mat::register(Mat { name: "brick_old_town".into(), tint: [1.05, 0.72, 0.6], ..Mat::get(Mat::by_name("brick")).clone() }));
        }
        _ => return None,
    })
}

/// Metres one repeat of a wall's surface covers in a model: the pictures have rain streaks at the top and splashed
/// dirt at the foot, so they fit when they are as high as a storey.
fn storey(model: &str) -> Option<f32> {
    Some(match model {
        "house_ruin" => 3.2,
        "shop_ruin" | "hospital_block" => 3.6,
        "ruin_wall" | "ruin_wall_broken" => 3.4,
        _ => return None,
    })
}

/// `town_concrete` has a hard line at v = 0.07, right below it dark drops. Faces keep to the part from the first to the
/// last of these; those that are too tall for it keep below the drops too: up to twice as tall they stretch the picture,
/// above that they run up and down it in turn.
const CLEAR: [f32; 2] = [0.085, 1.06];
const CALM: [f32; 2] = [0.17, 1.06];

/// Triangles that hang together, with the range of their uvs and the share of their area that lies level.
struct Island {
    tris: Vec<[u32; 3]>,
    lo: Vec2,
    hi: Vec2,
    level: f32,
    area: f32,
}

fn islands(m: &MeshData) -> Vec<Island> {
    fn root(of: &mut [u32], mut i: u32) -> u32 {
        while of[i as usize] != i {
            of[i as usize] = of[of[i as usize] as usize];
            i = of[i as usize];
        }
        i
    }
    let mut of: Vec<u32> = (0..m.pos.len() as u32).collect();
    // Vertices in one place with the same uv are one, whatever their normals
    let mut same: HashMap<[i32; 5], u32> = HashMap::new();
    for i in 0..m.pos.len() {
        let (p, uv) = (m.pos[i], m.uv[i]);
        let first = *same.entry([p.x, p.y, p.z, uv.x, uv.y].map(|v| (v * 2000.0).round() as i32)).or_insert(i as u32);
        of[i] = first;
    }
    for t in m.idx.as_chunks::<3>().0 {
        let a = root(&mut of, t[0]);
        for &i in &t[1..] {
            let b = root(&mut of, i);
            of[b as usize] = a;
        }
    }
    let mut found: BTreeMap<u32, Island> = BTreeMap::new();
    for t in m.idx.as_chunks::<3>().0 {
        let own = found.entry(root(&mut of, t[0])).or_insert(Island { tris: Vec::new(), lo: Vec2::INFINITY, hi: Vec2::NEG_INFINITY, level: 0.0, area: 0.0 });
        let [a, b, c] = t.map(|i| m.pos[i as usize]);
        let n = (b - a).cross(c - a);
        own.tris.push(*t);
        own.area += n.length();
        own.level += n.y.abs();
        for uv in t.map(|i| m.uv[i as usize]) {
            (own.lo, own.hi) = (own.lo.min(uv), own.hi.max(uv));
        }
    }
    found.into_values().collect()
}

/// Copies triangles, with new uvs.
fn copy(from: &MeshData, tris: &[[u32; 3]], to: &mut MeshData, uv: impl Fn(Vec2) -> Vec2) {
    let mut known: HashMap<u32, u32> = HashMap::new();
    for &i in tris.as_flattened() {
        let at = *known.entry(i).or_insert_with(|| {
            let i = i as usize;
            to.paint.push(from.paint.get(i).copied().unwrap_or_default());
            to.push(from.pos[i], from.nrm[i], uv(from.uv[i]))
        });
        to.idx.push(at);
    }
}

/// The same for a tall face: cut at every height of the calm part, the picture turns back there.
fn copy_folded(from: &MeshData, own: &Island, to: &mut MeshData) {
    type Corner = (Vec3, Vec3, Vec2, Vec3);
    let tall = CALM[1] - CALM[0];
    let mut known: HashMap<[i32; 7], u32> = HashMap::new();
    for t in &own.tris {
        let whole: [Corner; 3] = t.map(|i| {
            let i = i as usize;
            (from.pos[i], from.nrm[i], from.uv[i], from.paint.get(i).copied().unwrap_or_default())
        });
        let height = |c: &Corner| (c.2.y - own.lo.y) / tall;
        let (lo, hi) = whole.iter().map(height).fold((f32::INFINITY, f32::NEG_INFINITY), |r, h| (r.0.min(h), r.1.max(h)));
        for band in (lo + 1e-3).floor() as i32..(hi - 1e-3).ceil().max((lo + 1e-3).floor() + 1.0) as i32 {
            let mut poly: Vec<Corner> = whole.to_vec();
            // Below the upper limit and above the lower one
            for (sign, limit) in [(1.0f32, band as f32), (-1.0, band as f32 + 1.0)] {
                let inside = |c: &Corner| (height(c) - limit) * sign;
                let mut out: Vec<Corner> = Vec::with_capacity(5);
                for k in 0..poly.len() {
                    let (a, b) = (poly[k], poly[(k + 1) % poly.len()]);
                    let (x, y) = (inside(&a), inside(&b));
                    if x >= -1e-4 {
                        out.push(a);
                    }
                    if x.min(y) < -1e-4 && x.max(y) > 1e-4 {
                        let s = x / (x - y);
                        out.push((a.0.lerp(b.0, s), a.1.lerp(b.1, s).normalize_or(a.1), a.2.lerp(b.2, s), a.3.lerp(b.3, s)));
                    }
                }
                poly = out;
            }
            if poly.len() < 3 {
                continue;
            }
            let ids: Vec<u32> = poly
                .iter()
                .map(|c| {
                    let ((p, n, uv, paint), up) = (*c, height(c) - band as f32);
                    let key = [p.x, p.y, p.z].map(|v| (v * 2000.0).round() as i32);
                    let look = [n.x, n.y, n.z].map(|v| (v * 100.0).round() as i32);
                    *known.entry([key[0], key[1], key[2], look[0], look[1], look[2], band]).or_insert_with(|| {
                        to.paint.push(paint);
                        to.push(p, n, vec2(uv.x, CALM[0] + tall * if band % 2 == 0 { up } else { 1.0 - up }))
                    })
                })
                .collect();
            for k in 1..ids.len() - 1 {
                to.idx.extend([ids[0], ids[k], ids[k + 1]]);
            }
        }
    }
}

/// Lays the faces of a part in `town_concrete` so that the line in the picture shows on none. Wide level faces
/// come back apart: rain does not run down on them, they take the picture of a floor.
fn without_line(m: &mut MeshData, split: bool) -> MeshData {
    let (mut kept, mut wide) = (MeshData::default(), MeshData::default());
    let (room, calm) = (CLEAR[1] - CLEAR[0], CALM[1] - CALM[0]);
    for own in islands(m) {
        let size = own.hi - own.lo;
        if split && own.level > own.area * 0.7 && size.max_element() > room {
            copy(m, &own.tris, &mut wide, |uv| uv);
        } else if size.y <= room {
            // To the nearest place where all of it fits
            let start = CLEAR[0] + (own.lo.y - CLEAR[0]).rem_euclid(1.0);
            let shift = start.min(CLEAR[1] - size.y) - own.lo.y;
            copy(m, &own.tris, &mut kept, |uv| uv + Vec2::Y * shift);
        } else if size.y <= calm * 1.9 {
            // A pier: the streaks only get longer
            copy(m, &own.tris, &mut kept, |uv| vec2(uv.x, CALM[0] + (uv.y - own.lo.y) / size.y * calm));
        } else {
            copy_folded(m, &own, &mut kept);
        }
    }
    *m = kept;
    wide
}

/// Builds a model with `shapes` and exchanges its materials for those of the set.
pub fn dress(b: &mut B, name: &str, shapes: fn(&mut B, &str) -> bool) -> bool {
    if !TOWN.contains(&name) {
        return shapes(b, name);
    }
    let mut own = B::new(name);
    own.wear = b.wear;
    if !shapes(&mut own, name) {
        return false;
    }
    let mut done: BTreeMap<(MatId, Option<u32>), Part> = BTreeMap::new();
    for mut part in own.finish(name).parts {
        let old = Mat::get(part.mat);
        let mut level = None;
        if let Some(id) = instead(name, &old.name) {
            let new = Mat::get(id);
            let wall = ["plaster_town", "plaster_moss_town", "paint_peel_town", "paint_peel_warm_town"].contains(&new.name.as_str());
            let scale = old.tile / storey(name).filter(|_| wall).unwrap_or(new.tile);
            part.mesh.uv.iter_mut().for_each(|uv| *uv *= scale);
            part.mat = id;
            if new.base.as_deref() == Some("surf:town_concrete:diff") {
                // The mossy one goes with the dark one: a draw less
                let flat = shade(&new.name.replace("_moss", "_dark").replace("_town", "_flat_town"));
                let mut mesh = without_line(&mut part.mesh, flat.is_some());
                if let Some(mat) = flat.filter(|_| !mesh.idx.is_empty()) {
                    let scale = new.tile / Mat::get(mat).tile;
                    mesh.uv.iter_mut().for_each(|uv| *uv *= scale);
                    level = Some(Part { mat, mesh, bone: part.bone, levels: Vec::new(), sphere: None });
                }
            }
        }
        // Two old materials may have become one: a draw less
        for part in [part].into_iter().chain(level).filter(|p| !p.mesh.idx.is_empty()) {
            match done.entry((part.mat, part.bone)) {
                Entry::Occupied(mut e) => e.get_mut().mesh.append(&part.mesh),
                Entry::Vacant(e) => {
                    e.insert(part);
                }
            }
        }
    }
    b.ready.extend(done.into_values());
    true
}

/// The same model with the old materials, for the tests.
#[cfg(test)]
pub fn bare(name: &str) -> crate::mb::Model {
    let mut b = B::new(name);
    assert!(super::ruins::shapes(&mut b, name), "no model {name}");
    b.finish(name)
}
