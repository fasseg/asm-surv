//! Every model by name.

pub mod animals;
mod buildings;
mod carried;
pub mod cave_plan;
mod caves;
pub mod arms;
pub mod chars;
mod devices;
pub mod dress;
mod drones;
mod furniture;
pub mod hairline;
mod finds;
mod items;
pub mod kit;
mod links;
mod nature;
mod parts;
mod ruins;
mod shell;
mod structures;
mod supplies;
pub mod town;
mod vehicles;
pub mod wear;
mod weapons;

use rayon::prelude::*;

use crate::worn::{self, Options};
use crate::defs;
use crate::mb::{B, Model};
use crate::preview::stand_in;
use crate::rig::Skeleton;

pub struct Set {
    pub models: Vec<Model>,
    pub skeletons: Vec<Skeleton>,
    /// Names without a builder, these got a stand-in.
    #[cfg_attr(not(test), allow(dead_code))]
    pub missing: Vec<String>,
}

type Builder = fn(&mut B, &str) -> bool;

/// Categories in order, each returns false for names it does not know.
const BUILDERS: &[Builder] = &[structures::build, weapons::build, items::build, chars::build, animals::build, nature::build, ruins::build, devices::build, wear::build, furniture::build, arms::build, finds::build, supplies::build, parts::build, carried::build, links::build, caves::build];
/// Structures, ruins, devices and furniture, with the share of triangles that shading may add. Bases repeat their pieces often.
const WEATHERED: [(usize, f32); 4] = [(0, 0.5), (6, 1.0), (7, 0.7), (9, 0.3)];

/// Models with a texture set of their own.
fn painted(name: &str) -> Option<Options> {
    if let Some(paint) = arms::paint(name) {
        return Some(Options { near: false, paint: Some(paint), ..Options::new(2048, 0.6) });
    }
    if let Some((size, paint, version)) = wear::paint(name) {
        return Some(Options { near: false, paint: Some((paint, version)), ..Options::new(size, 0.8) });
    }
    // Posed parts of several materials, a draw each for everybody who wears them
    if matches!(name, "wear_gauntlets" | "wear_leg_armor") {
        return Some(Options { near: false, ..Options::new(1024, 0.8) });
    }
    // Scans with textures of their own are left out by the baker.
    let (size, wear) = match name {
        "tool_hatchet_metal" | "tool_pickaxe_metal" | "tool_shovel" | "tool_hammer" | "tool_knife" | "tool_wrench" | "tool_drill" | "tool_flashlight" => return None,
        "wpn_pistol" | "wpn_rifle_bolt" | "wpn_sword" | "wpn_machete" => return None,
        // No longer than a hand
        "wpn_grenade" | "wpn_mine" | "wpn_molotov" | "wpn_sling" | "tool_knife_stone" | "wpn_dagger_bone" => (1024, 0.75),
        "wpn_rifle_auto" | "wpn_shotgun" | "wpn_smg" | "wpn_crossbow" | "wpn_revolver" | "wpn_bow" => (2048, 0.7),
        _ if name.starts_with("wpn_") || name.starts_with("tool_") => (2048, 0.75),
        _ => return None,
    };
    Some(Options { paint: weapons::charred(name).map(|p| (p, 1)), ..Options::new(size, wear) })
}

/// The bare shape of a model, before dirt and textures.
pub fn raw(name: &str) -> Model {
    let mut b = B::new(name);
    assert!(BUILDERS.iter().any(|build| build(&mut b, name)), "no model {name}");
    b.finish(name)
}

pub fn build_all(names: &[&str]) -> Set {
    let mut skeletons = chars::skeletons();
    if names.iter().any(|n| ["char_", "drone_", "wear_jeans"].iter().any(|p| n.starts_with(p))) {
        dress::prepare();
    }
    wear::hood::prepare(names);
    skeletons.extend(animals::skeletons());
    skeletons.push(weapons::skeleton());
    skeletons.extend(wear::coat_skeletons());
    let defs = defs::load().unwrap_or_default();
    let (models, known): (Vec<Model>, Vec<bool>) = names
        .par_iter()
        .map(|name| {
            // Hers are made from his
            let hers = name.strip_prefix("wear_").is_some_and(|n| n.ends_with("_w") && n != "jeans_w");
            let name = &if hers { &name[..name.len() - 2] } else { *name };
            let (base, style) = name.split_once('-').map_or((*name, &[][..]), |n| (n.0, wear::style(&name.replacen("fold_", "wear_", 1))));
            // In the made coat's cloth each look is built as it is, and the fur one is the old shape in its style
            let (built, style) = match base {
                // So is what one sees of a garment with a figure of its own
                _ if arms::own(name).is_some() => (*name, &[][..]),
                "arms_sleeve_coat" | "fold_coat" if crate::made::has("wear_coat") => (*name, if arms::coat_cloth(name).is_some() { &[][..] } else { style }),
                // With any made boots a look of the folded pair is the worn one of that look (`carried::pair`)
                "fold_boots" if ["", "-wool", "-combat"].iter().any(|look| crate::made::has(&format!("wear_boots{look}"))) => (*name, &[][..]),
                "fold_boots_sealed" if crate::made::has("wear_boots_sealed") => (*name, &[][..]),
                _ => (base, style),
            };
            let mut b = B::new(base);
            if let Some(id) = name.strip_prefix("scan:") {
                // For looking at the sources in previews
                b.scan(id, &[], 20000, glam::Affine3A::IDENTITY);
                return (b.finish(name), true);
            }
            let builder = (0..BUILDERS.len()).find(|i| {
                b.wear = if WEATHERED.iter().any(|w| w.0 == *i) { 0.8 } else { 0.0 };
                BUILDERS[*i](&mut b, built)
            });
            if builder.is_none() {
                eprintln!("warning: {name} is a stand-in");
                let boxes = defs.iter().find(|d| d.name == *name).map_or(&[][..], |d| &d.boxes);
                stand_in(&mut b, boxes);
            }
            let mut model = b.finish(name);
            wear::restyle(&mut model, style);
            if std::env::var_os("ASSETS_COUNT").is_some() {
                let list: Vec<String> = model.parts.iter().map(|p| format!("{} {}", crate::mats::Mat::get(p.mat).name, p.mesh.idx.len() / 3)).collect();
                eprintln!("{name}: {} before weathering: {}", model.triangles(), list.join(", "));
            }
            // Built things gather dirt and shade themselves
            if let Some(&(_, spend)) = WEATHERED.iter().find(|w| Some(w.0) == builder) {
                crate::bake::weather(&mut model, spend);
            }
            // Her exosuit has plates of another colour than his, and what goes with it a picture of its own
            let own = wear::exo::coloured(&mut model, hers) && hers;
            if own {
                model.name.push_str("_w");
            }
            if let Some(o) = painted(built) {
                worn::bake(&mut model, o);
            }
            if own {
                model.name.truncate(name.len());
            }
            if hers {
                wear::for_her(&mut model);
            }
            (model, builder.is_some())
        })
        .unzip();
    let missing = names.iter().zip(known).filter(|(_, k)| !k).map(|(n, _)| n.to_string()).collect();
    Set { models, skeletons, missing }
}
