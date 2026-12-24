//! Buildings and ruins of the old world in tiling surfaces made with localpipe (`crate::surface`): one small set for
//! the whole town. The shapes are those of `ruins` and `buildings`; what is exchanged here is only the material of
//! a part, and its uvs are scaled to the new one. A surface that is missing leaves the old material where it was.

use std::collections::BTreeMap;
use std::collections::btree_map::Entry;

use crate::mats::{Mat, MatId};
use crate::mb::{B, Part};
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
    ("plaster_ceiling_town", "town_paint", 3.6, "plaster", [0.95, 0.94, 0.9]),
    ("tiles_town", "town_tiles", 2.0, "tiles", [1.0; 3]),
    ("concrete_floor_town", "town_floor", 4.0, "concrete_floor", [1.0; 3]),
    ("concrete_bare_town", "town_concrete", 3.0, "concrete", [0.95, 0.94, 0.9]),
    ("concrete_old_town", "town_concrete", 3.0, "concrete", [0.7, 0.68, 0.63]),
    ("concrete_dark_town", "town_concrete", 3.0, "concrete", [0.5, 0.49, 0.47]),
    ("concrete_moss_town", "town_concrete", 3.0, "concrete", [0.46, 0.48, 0.4]),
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
        if let Some(id) = instead(name, &old.name) {
            let new = Mat::get(id);
            let wall = ["plaster_town", "plaster_moss_town", "paint_peel_town", "paint_peel_warm_town"].contains(&new.name.as_str());
            let scale = old.tile / storey(name).filter(|_| wall).unwrap_or(new.tile);
            part.mesh.uv.iter_mut().for_each(|uv| *uv *= scale);
            part.mat = id;
        }
        // Two old materials may have become one: a draw less
        match done.entry((part.mat, part.bone)) {
            Entry::Occupied(mut e) => e.get_mut().mesh.append(&part.mesh),
            Entry::Vacant(e) => {
                e.insert(part);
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
