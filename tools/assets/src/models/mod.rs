//! Every model by name.

mod animals;
pub mod chars;
mod devices;
mod items;
mod nature;
mod ruins;
mod structures;
mod wear;
mod weapons;

use rayon::prelude::*;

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
const BUILDERS: &[Builder] = &[structures::build, weapons::build, items::build, chars::build, animals::build, nature::build, ruins::build, devices::build, wear::build];

pub fn build_all(names: &[&str]) -> Set {
    let mut skeletons = chars::skeletons();
    skeletons.extend(animals::skeletons());
    let defs = defs::load().unwrap_or_default();
    let (models, known): (Vec<Model>, Vec<bool>) = names
        .par_iter()
        .map(|name| {
            let mut b = B::new(name);
            if let Some(id) = name.strip_prefix("scan:") {
                // For looking at the sources in previews
                b.scan(id, &[], 20000, glam::Affine3A::IDENTITY);
                return (b.finish(name), true);
            }
            let known = BUILDERS.iter().any(|f| f(&mut b, name));
            if !known {
                eprintln!("warning: {name} is a stand-in");
                let boxes = defs.iter().find(|d| d.name == *name).map_or(&[][..], |d| &d.boxes);
                stand_in(&mut b, boxes);
            }
            (b.finish(name), known)
        })
        .unzip();
    let missing = names.iter().zip(known).filter(|(_, k)| !k).map(|(n, _)| n.to_string()).collect();
    Set { models, skeletons, missing }
}
