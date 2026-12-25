//! Worn things, fitted to the survivor's bind pose, and the scavengers' gear.

use std::collections::HashMap;
use std::f32::consts::{PI, TAU};
use std::sync::LazyLock;

use glam::{Affine3A, Quat, Vec2, Vec3, vec2, vec3};

use super::chars::{BIPED, CAST, WOMAN, on_bone};
use crate::worn::{Paint, Touch};
use crate::noise::{fbm, noise};
use crate::scan::simplify;
use crate::mats::Mat;
use crate::human::{FACE, Human, hand_bones};
use crate::made::has;
use crate::rig::{Bone, Clip, Skeleton, skin_from};
use crate::mb::{B, MeshData, Model, loft_mesh, rx, ry, rz, t};
use crate::texgen::label;

mod armor;
mod boots;
mod coat;
pub mod exo;
pub mod hazmat;
pub(super) mod hood;
mod legs;
mod sandals;
mod vest;

pub fn build(b: &mut B, name: &str) -> bool {
    if !name.starts_with("wear_") {
        return false;
    }
    let h = &CAST.survivor;
    b.skeleton = Some(BIPED);
    let _on = Wearing::new(name);
    // A file in the made set that nothing here knows changes nothing
    (has(name) && made_piece(b, h, name)) || hand_built(b, h, name)
}

pub fn hand_built(b: &mut B, h: &Human, name: &str) -> bool {
    match name {
        // Not worn, but it has a look too, see `restyle`
        "wpn_shotgun" => super::weapons::shotgun(b),
        "wear_hood" => hood(b, h, "linen"),
        "wear_helmet_scrap" => helmet_scrap(b, h),
        "wear_helmet_combat" => helmet_combat(b, h),
        "wear_helmet_sealed" => helmet_sealed(b, h),
        "wear_bandana" => bandana(b, h, "linen_red"),
        "wear_gasmask" => gasmask(b, h),
        "wear_goggles" => goggles(b, h),
        "wear_vest" => vest(b, h),
        "wear_coat" => coat(b, h),
        "wear_plate_armor" => plates(b, h),
        "wear_hazmat" => hazmat(b, h),
        "wear_exosuit" => exosuit(b, h),
        "wear_gloves" => gloves(b, h, "leather", 0.004),
        "wear_gauntlets" => gauntlets(b, h),
        "wear_trousers" => trousers(b, h),
        "wear_leg_armor" => leg_armor(b, h),
        "wear_boots" => boots(b, h, "leather", 0.3, 0.014),
        "wear_sandals" => boots(b, h, "burlap", 0.165, 0.007),
        "wear_boots_sealed" => {
            boots(b, h, "rubber", 0.42, 0.018);
            for s in ["l", "r"] {
                let knee = joint(h, &format!("lower_leg_{s}"));
                let foot = joint(h, &format!("foot_{s}"));
                let p = foot.lerp(knee, 0.72);
                on_bone(b, h, &format!("lower_leg_{s}"), |b| {
                    b.mat("plastic_yellow").at(Affine3A::from_translation(p + vec3(0.0, 0.0, 0.012)) * Affine3A::from_scale(vec3(1.0, 1.0, 1.12)), |b| {
                        b.torus(Vec3::ZERO, Vec3::Y, 0.068, 0.008, 24, 7);
                    });
                });
            }
        }
        "wear_backpack_small" => {
            pack(b, h, vec3(0.13, 0.17, 0.065), "canvas_olive");
        }
        "wear_backpack_large" => {
            let c = pack(b, h, vec3(0.17, 0.27, 0.095), "canvas_tan");
            on_bone(b, h, "chest", |b| {
                b.mat("canvas_olive").vary();
                let roll = c + vec3(0.0, 0.345, 0.0);
                b.cyl(roll - Vec3::X * 0.22, roll + Vec3::X * 0.22, 0.07, 0.07, 16);
                b.mat("leather_dark");
                for x in [-0.13f32, 0.13] {
                    b.torus(roll + Vec3::X * x, Vec3::X, 0.071, 0.005, 18, 5);
                }
                b.mat("steel").at(Affine3A::from_translation(c + vec3(0.2, -0.12, 0.0)), |b| {
                    b.lathe(&[(0.0, -0.09), (0.034, -0.088), (0.036, 0.06), (0.02, 0.075), (0.02, 0.095), (0.0, 0.096)], 16, TAU);
                });
            });
        }
        "wear_jetpack_frame" => jetpack(b, h),
        _ => return false,
    }
    true
}

/// Pieces from the made set. All of them are hard and hang on one bone; only their straps follow the body.
/// False, with nothing built, for a name it does not know.
fn made_piece(b: &mut B, h: &Human, name: &str) -> bool {
    let (c, _) = head(h);
    // Its turn, where its middle is and its size
    let mut on = |bone: &str, id: &str, triangles: usize, turn: Affine3A, at: Vec3, size: Vec3| {
        on_bone(b, h, bone, |b| {
            b.scan_fit(id, &[], triangles, turn, at, size * 0.5);
        });
    };
    match name {
        "wear_helmet_combat" | "wear_helmet_combat-composite" => {
            on("head", name, 4400, ry(180.0), c + vec3(0.0, 0.04, -0.004), vec3(0.244, 0.212, 0.276));
            chin_strap(b, h);
        }
        "wear_helmet_scrap" => on("head", name, 4500, ry(180.0), c + vec3(0.0, 0.007, -0.004), vec3(0.275, 0.29, 0.314)),
        "wear_helmet_scrap-bone" => on("head", name, 4500, ry(180.0), c + vec3(0.0, 0.018, -0.022), vec3(0.25, 0.302, 0.315)),
        "wear_helmet_combat-lamp" => {
            on("head", name, 4400, ry(180.0), c + vec3(0.0, 0.093, -0.012), vec3(0.262, 0.19, 0.325));
        }
        // With two cheek filters, as the hand-built one has. A file of its own, for it sits differently
        "wear_gasmask" if has("wear_gasmask_two") => {
            let turn = ry(180.0) * Affine3A::from_scale(Vec3::splat(0.92));
            at_eyes(b, h, "wear_gasmask_two", 5000, turn, vec3(0.0, 0.037, 0.06), -0.16, vec2(1.12, 1.1), 0.12);
            mask_straps(b, h);
        }
        // Leans back in its file. The middle between the eyes is put before those of the face.
        "wear_gasmask" => {
            at_eyes(b, h, name, 4400, ry(180.0) * rx(23.0), vec3(0.0, 0.042, -0.015), -0.162, vec2(1.2, 1.15), 0.12);
            mask_straps(b, h);
        }
        "wear_goggles" => {
            let turn = ry(180.0) * Affine3A::from_scale(Vec3::splat(0.78));
            at_eyes(b, h, name, 4500, turn, vec3(0.0, -0.005, 0.068), -0.176, Vec2::ONE, 0.06);
            goggle_strap(b, h, "leather_dark", 0.024, 0.062);
        }
        "wear_helmet_sealed" => {
            let c = c + vec3(0.0, 0.011, 0.001);
            on("head", name, 4300, ry(180.0), c, vec3(0.285, 0.32, 0.325));
            on_bone(b, h, "head", |b| {
                b.mat("glow_cyan");
                for x in [-0.1295f32, 0.1295] {
                    b.torus(c + vec3(x, 0.002, 0.021), Vec3::X, 0.035, 0.0022, 24, 5);
                }
                b.mat("glow_white").cube(c + vec3(0.0, 0.092, -0.119), vec3(0.022, 0.004, 0.005), 0.002);
                // Closes on the neck
                b.mat("rubber").at(Affine3A::from_translation(c + vec3(0.0, -0.138, 0.012)) * Affine3A::from_scale(vec3(0.84, 1.0, 1.0)), |b| {
                    b.torus(Vec3::ZERO, Vec3::Y, 0.102, 0.019, 28, 8);
                    b.torus(vec3(0.0, -0.014, 0.0), Vec3::Y, 0.084, 0.013, 28, 8);
                });
            });
        }
        "wear_gasmask-membrane" => {
            at_eyes(b, h, name, 4400, ry(180.0), vec3(0.0, 0.043, 0.044), -0.166, vec2(1.06, 1.05), 0.12);
            mask_straps(b, h);
        }
        "wear_goggles-night" => {
            // Shorter tubes than in the file, without the strap behind them
            let turn = ry(180.0) * Affine3A::from_scale(vec3(0.88, 0.88, 0.62));
            at_eyes(b, h, name, 6500, turn, vec3(0.0, -0.002, 0.001), -0.156, Vec2::ONE, 0.002);
            let eyes = h.eye(true).with_x(0.0);
            on_bone(b, h, "head", |b| {
                for x in [-0.0315f32, 0.0315] {
                    b.mat("rubber").at(Affine3A::from_translation(eyes.with_x(x).with_z(-0.153)) * Affine3A::from_scale(vec3(1.0, 1.0, 1.9)), |b| {
                        b.torus(Vec3::ZERO, Vec3::Z, 0.0205, 0.0055, 24, 8);
                    });
                    b.mat("glow_green").torus(eyes.with_x(x).with_z(-0.2045), Vec3::Z, 0.0150, 0.0009, 28, 5);
                }
            });
            goggle_strap(b, h, "canvas_olive", 0.024, 0.098);
        }
        // Packs hang on the chest bone, their middle this far above its joint and their inner side on his back
        "wear_backpack_large" => made_pack(b, h, name, 6000, vec3(0.44, 0.66, 0.33), -0.02, 0.055, "leather"),
        "wear_backpack_small-hide" => made_pack(b, h, name, 4500, vec3(0.36, 0.45, 0.19), 0.02, 0.01, "leather_dark"),
        "wear_backpack_small-basket" => made_pack(b, h, name, 4500, vec3(0.32, 0.4, 0.2), 0.01, 0.0, "rope"),
        "wear_jetpack_frame" => {
            made_pack(b, h, name, 5500, vec3(0.42, 0.53, 0.16), 0.03, 0.006, "canvas_grey");
            fitted(b, h, "canvas_grey", waist_band(h, joint(h, "spine").y, 0.012, 0.045));
            // The file's cylinders are open towards his back
            let c = pack_place(h) + vec3(0.0, 0.009, 0.094);
            on_bone(b, h, "chest", |b| {
                b.mat("paint_orange");
                for x in [-0.185f32, 0.185] {
                    b.cyl(c + vec3(x, -0.15, 0.0), c + vec3(x, 0.15, 0.0), 0.018, 0.018, 14);
                }
            });
        }
        "wear_coat" if has(coat::LONG) => coat::made_own(b, h, coat::LONG),
        "wear_coat" => made_coat(b, h, name, None),
        // A coat with a figure of its own; without it, that look is the hand-built coat (`restyle`)
        _ if coat::MADE.contains(&name) => coat::made_own(b, h, name),
        // Each a garment of its own with its own figure; a look without one is the hand-built vest (`restyle`)
        _ if vest::MADE.contains(&name) => vest::made_vest(b, h, name),
        // So are the trousers
        _ if legs::MADE.contains(&name) => legs::made_trousers(b, h, name),
        _ if boots::MADE.contains(&name) => boots::made_boots(b, h, name),
        _ if armor::can(name) => armor::made_armor(b, h, name),
        "wear_hood" => hood::made_hood(b, h, name),
        "wear_sandals" => sandals::made_sandals(b, h, name),
        hazmat::SUIT => drop(hazmat::made_suit(b, h, name, false)),
        hazmat::RUBBER_BOOTS => hazmat::made_boots(b, h, name),
        exo::SUIT if exo::can() => exo::made_suit(b, h, name),
        _ => return false,
    }
    true
}

/// How far his or her back stands behind the chest joint's height, where a pack lies on it.
fn pack_place(h: &Human) -> Vec3 {
    let chest = joint(h, "chest").y;
    vec3(0.0, chest, torso_z(h, 0.0, chest + 0.1, 1.0).max(torso_z(h, 0.08, chest + 0.12, 1.0)))
}

/// Puts a made pack of this size on the back, its middle `up` above the chest joint. Its own straps, as thick as
/// `sunk`, disappear in the back.
#[allow(clippy::too_many_arguments)]
fn made_pack(b: &mut B, h: &Human, id: &str, triangles: usize, size: Vec3, up: f32, sunk: f32, strap: &str) {
    let at = pack_place(h) + vec3(0.0, up, 0.008 - sunk + size.z * 0.5);
    on_bone(b, h, "chest", |b| {
        b.scan_fit(id, &[], triangles, Affine3A::IDENTITY, at, size * 0.5);
    });
    for x in [-0.1f32, 0.1] {
        fitted(b, h, strap, shoulder_strap(h, x, -12.0, 170.0, 0.012, 0.038));
    }
}

/// Puts a made piece on the face: `eyes` is the point between its windows in its own file, `z` where that goes.
/// Around the head it is stretched by `wide`, what sticks out in front is not. It ends `back` behind the windows, and
/// no skin comes through.
#[allow(clippy::too_many_arguments)]
fn at_eyes(b: &mut B, h: &Human, id: &str, triangles: usize, turn: Affine3A, eyes: Vec3, z: f32, wide: Vec2, back: f32) {
    let to = h.eye(true).with_x(0.0).with_z(z);
    on_bone(b, h, "head", |b| {
        for (mat, mut m) in crate::scan::parts(id, &[], triangles) {
            m.transform(&(turn * Affine3A::from_translation(-eyes)));
            m.idx = m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| m.pos[i as usize].z < back)).flatten().copied().collect();
            for p in &mut m.pos {
                p.x *= wide.x + (0.9 - wide.x) * smooth(0.01, 0.06, -p.z);
                p.z *= if p.z > 0.0 { wide.y } else { 1.0 };
                *p += to;
            }
            off_the_skin(h, &mut m, 0.008);
            b.mat_id(mat);
            b.add_raw(crate::mb::used(&m));
        }
    });
}

/// Lifts what is on the head to at least `gap` above its skin.
fn off_the_skin(h: &Human, m: &mut MeshData, gap: f32) {
    let eyes = h.eye(true).with_x(0.0);
    let skin: Vec<(Vec3, Vec3)> = h.pos.iter().zip(&h.nrm).take(13380).filter(|(p, _)| p.distance(eyes) < 0.25).map(|(p, n)| (*p, n.normalize_or(Vec3::Y))).collect();
    for p in &mut m.pos {
        if let Some((q, n)) = skin.iter().min_by(|a, b| a.0.distance_squared(*p).total_cmp(&b.0.distance_squared(*p))) {
            *p += *n * (gap - (*p - *q).dot(*n)).clamp(0.0, 0.03);
        }
    }
}

/// Texture size and painting of what is sewn.
/// `wear_coat-fur` is the coat in other materials, on the same mesh. An empty name leaves that part away.
pub fn style(name: &str) -> &'static [(&'static str, &'static str)] {
    // A made piece cannot take other materials: `restyle` puts another model in its place.
    match name.split_once('-') {
        Some((base, _)) if has(base) => match base {
            "wear_helmet_scrap" => &[("made_wear_helmet_scrap", "")],
            "wear_helmet_combat" => &[("made_wear_helmet_combat", "")],
            "wear_gasmask" if has("wear_gasmask_two") => &[("made_wear_gasmask_two", "")],
            "wear_gasmask" => &[("made_wear_gasmask", "")],
            "wear_goggles" => &[("made_wear_goggles", "")],
            // The folded coat takes these, and the hand-built coat that a look of the made one may be (`DYED`)
            "wear_coat" => hand_style(name),
            _ => hand_style(name),
        },
        _ => hand_style(name),
    }
}

fn hand_style(name: &str) -> &'static [(&'static str, &'static str)] {
    match name {
        // Beside the made exosuit these are in its colours (`exo::coloured`)
        "wear_leg_armor-exo" if exo::can() => &[("rust_light", exo::PLATE), ("sheet", exo::PLATE), ("iron_raw", "titanium"), ("leather_dark", "rubber")],
        "wear_gauntlets-power" if exo::can() => &[("rust_light", exo::PLATE), ("sheet", exo::PLATE), ("iron_raw", "glow_cyan"), ("leather_dark", "rubber")],
        "wear_boots_sealed-exo" if exo::can() => &[("rubber", exo::PLATE), ("plastic_yellow", "rubber")],
        "wear_vest-fiber" => &[("canvas_olive", "burlap"), ("canvas_grey", "rope"), ("canvas_tan", "linen"), ("plastic_black", "")],
        "wear_vest-hide" => &[("canvas_olive", "leather_tan"), ("canvas_grey", "leather_dark"), ("canvas_tan", "fur_brown"), ("plastic_black", "")],
        "wear_vest-nano" => &[("canvas_olive", "neoprene"), ("canvas_grey", "composite_dark"), ("canvas_tan", "glow_cyan"), ("plastic_black", "composite")],
        "wear_coat-fur" => &[("leather_tan", "fur_dark")],
        "wear_coat-rain" => &[("leather_tan", "plastic_yellow"), ("leather_dark", "rubber"), ("brass", "plastic_black")],
        "wear_coat-parka" => &[("leather_tan", "linen_red"), ("leather_dark", "canvas_grey"), ("brass", "steel_dark")],
        "wear_gloves-wraps" => &[("leather", "linen"), ("steel_dark", "")],
        "wear_gloves-wool" => &[("leather", "wool_grey")],
        "wear_gloves-sealed" => &[("leather", "plastic_yellow"), ("steel_dark", "plastic_black")],
        "wear_boots-wool" => &[("leather", "wool_grey")],
        "wear_boots-combat" => &[("leather", "leather_dark"), ("rope", "plastic_black")],
        "wear_trousers-fiber" => &[("canvas_olive", "burlap"), ("canvas_grey", "linen"), ("leather_dark", "rope")],
        "wear_trousers-hide" => &[("canvas_olive", "leather_tan"), ("canvas_grey", "leather")],
        "wear_leg_armor-combat" => &[("rust_light", "plastic_olive"), ("sheet", "plastic_olive"), ("iron_raw", "gunmetal"), ("leather_dark", "canvas_grey")],
        "wear_leg_armor-exo" => &[("rust_light", "composite"), ("sheet", "composite_dark"), ("iron_raw", "titanium"), ("leather_dark", "rubber")],
        "wear_helmet_combat-lamp" => &[("plastic_olive", "plastic_yellow"), ("canvas_olive", "plastic_black"), ("label", "")],
        "wear_helmet_combat-composite" => &[("plastic_olive", "composite_dark"), ("canvas_olive", "plastic_black"), ("gunmetal", "titanium"), ("label", "")],
        "wear_helmet_scrap-bone" => &[("rust", "bone"), ("rust_light", "bone"), ("sheet", "bone"), ("iron_raw", "leather_dark"), ("steel_dark", "antler")],
        "wear_plate_armor-composite" => &[("rust_light", "composite"), ("sheet", "composite_dark"), ("iron_raw", "titanium"), ("canvas_grey", "neoprene")],
        "wear_hood-fur" => &[("linen", "fur_dark")],
        "wear_hazmat-cooling" => &[("hazmat", "cotton_plain"), ("paint_yellow", "plastic_blue"), ("label", "")],
        "wear_goggles-night" => &[("brass", "composite_dark"), ("lens", "glow_green"), ("leather_dark", "canvas_olive")],
        "wear_gauntlets-power" => &[("rust_light", "composite"), ("sheet", "titanium"), ("iron_raw", "glow_cyan"), ("leather_dark", "rubber")],
        "wear_gasmask-membrane" => &[("rubber", "plastic_grey"), ("paint_olive", "plastic_blue"), ("plastic_black", "plastic_white")],
        "wear_boots_sealed-exo" => &[("rubber", "composite"), ("plastic_yellow", "rubber")],
        "wear_bandana-filter" => &[("linen_red", "wool_grey")],
        "wear_backpack_small-hide" => &[("canvas_olive", "leather_tan"), ("leather", "leather_dark")],
        "wear_backpack_small-basket" => &[("canvas_olive", "straw"), ("steel", "wood_dark")],
        "arms_sleeve_coat-fur" => &[("leather_tan", "fur_dark")],
        "arms_sleeve_coat-rain" => &[("leather_tan", "plastic_yellow")],
        "arms_sleeve_coat-parka" => &[("leather_tan", "linen_red")],
        "arms_sleeve_hazmat-cooling" => &[("hazmat", "cotton_plain")],
        "arms_gloves-wraps" => &[("leather", "linen")],
        "arms_gloves-wool" => &[("leather", "wool_grey")],
        "arms_gloves-sealed" => &[("leather", "plastic_yellow")],
        "arms_gauntlets-power" => &[("leather_dark", "rubber"), ("sheet", "titanium"), ("rust_light", "composite"), ("iron_raw", "glow_cyan")],
        "wpn_shotgun-pipe" => &[("gunmetal", "rust_light"), ("steel_dark", "iron_raw"), ("steel_bright", "steel"), ("wood_handle", "wood_dark"), ("leather", "burlap"), ("leather_dark", "rope"), ("rubber", "leather"), ("plastic_black", "rust_dark")],
        _ => &[],
    }
}

/// What the looks of the made coat are (assets/MADE.md). One named here is the made coat with its cloth dyed: the
/// picture in grey times this colour, and how rough it is and how deep its relief, as shares of the coat's own.
/// Any other look (`wear_coat-fur`) is the hand-built coat in that look's materials.
const DYED: [(&str, [f32; 3], f32, f32); 2] = [("rain", [2.3, 1.55, 0.14], 0.5, 0.5), ("parka", [1.25, 0.17, 0.13], 1.0, 1.0)];

/// Which of `DYED` a coat of this name is.
fn dyed(name: &str) -> Option<usize> {
    let look = name.strip_prefix("wear_coat-")?;
    DYED.iter().position(|d| d.0 == look)
}

/// The material of the made coat `id`, as it is or in a look of `DYED`, from the material `of` its file. It is
/// named like a scan: those keep their picture where worn things are baked (`worn::bake`), and the coat's
/// hand-built looks are baked.
fn coat_cloth(id: &str, of: crate::mats::MatId, look: Option<usize>) -> crate::mats::MatId {
    let made = Mat::get(of);
    let plain = |key: &String| key.split('#').next().unwrap_or(key).to_string();
    let Some((look, tint, rough, relief)) = look.map(|l| DYED[l]) else {
        return Mat::register(Mat { name: format!("scan_{id}"), ..made.clone() });
    };
    Mat::register(Mat {
        name: format!("scan_{id}-{look}"),
        base: made.base.as_ref().map(|key| format!("{}#d100", plain(key))),
        tint,
        rough: made.rough * rough,
        normal_scale: made.normal_scale * relief,
        ..made.clone()
    })
}

pub fn restyle(model: &mut Model, style: &[(&str, &str)]) {
    // The made coat was built: a look of its own cloth only changes the material
    if let Some(look) = dyed(&model.name).filter(|_| has("wear_coat") && !has(&model.name)) {
        if has(coat::LONG) {
            // What was built is the long coat, and the dyed one is the other
            let mut b = B::new("wear_coat");
            made_coat(&mut b, &CAST.survivor, "wear_coat", Some(look));
            model.parts = b.finish(&model.name).parts;
            return;
        }
        model.parts.iter_mut().for_each(|p| p.mat = coat_cloth("wear_coat", p.mat, Some(look)));
        return;
    }
    // So does the cooling suit
    if model.name == hazmat::COOLING_SUIT && has(hazmat::SUIT) {
        let mut b = B::new(hazmat::SUIT);
        hazmat::made_suit(&mut b, &CAST.survivor, hazmat::SUIT, true);
        model.parts = b.finish(&model.name).parts;
        return;
    }
    // The folded pair is the made one, its looks are of the hand-built one
    if model.name.starts_with("fold_leg_armor-") && armor::can("wear_leg_armor") && has("wear_leg_armor") {
        armor::folded(model);
    }
    // Looks of their own in the made set, or hand-built ones of a piece that is made
    let mut style = style;
    // The made hood is the shape of the fur hood, too
    if model.name == "wear_hood-fur" && !has(&model.name) && has("wear_hood") {
        let mut b = B::new("wear_hood");
        made_piece(&mut b, &CAST.survivor, "wear_hood");
        model.parts = b.finish(&model.name).parts;
        hood::fur(&mut model.parts, &CAST.survivor);
        return;
    }
    if let Some((base, _)) = model.name.split_once('-').filter(|(base, _)| has(&model.name) || has(base)) {
        let (h, mut b) = (&CAST.survivor, B::new(base));
        // As in `build`: without it a hand-built coat is fitted to the old body and lies under the made shirt
        let _on = Wearing::new(base);
        let made = has(&model.name) && made_piece(&mut b, h, &model.name);
        if !made {
            hand_built(&mut b, h, base);
        }
        style = if made { &[] } else { hand_style(&model.name) };
        model.parts = b.finish(&model.name).parts;
    }
    model.parts.retain_mut(|p| {
        let was = Mat::get(p.mat);
        let Some((_, name)) = style.iter().find(|s| s.0 == was.name) else { return true };
        if name.is_empty() {
            return false;
        }
        p.mat = Mat::by_name(name);
        let k = was.tile / Mat::get(p.mat).tile;
        p.mesh.uv.iter_mut().for_each(|uv| *uv *= k);
        true
    });
}

pub fn paint(name: &str) -> Option<(u32, Paint, u64)> {
    // Made packs have textures of their own; the small one is only worn in its looks. Not so the coat: a look of
    // it may be the hand-built coat, and the made one keeps its picture by its material's name (`coat_cloth`)
    if (name == "wear_backpack_large" && has(name)) || (name == "wear_backpack_small" && ["hide", "basket"].iter().any(|look| has(&format!("{name}-{look}")))) {
        return None;
    }
    let h = &CAST.survivor;
    let y = |bone: &str| joint(h, bone).y;
    // Hems, where cloth ends or is doubled
    let (size, hems, body) = match name {
        "wear_coat" => (2048, vec![y("lower_leg_r") + 0.045, y("chest") + 0.17], true),
        "wear_vest" => (1024, vec![y("spine") + 0.002], true),
        // The made one has only its bottle and straps painted
        "wear_hazmat" if has(hazmat::SUIT) => (512, Vec::new(), false),
        "wear_hazmat" => (2048, vec![y("hips") + 0.08], true),
        "wear_trousers" => (1024, vec![y("foot_r") + 0.05, y("hips") + 0.03], true),
        "wear_exosuit" if exo::can() => return None,
        "wear_plate_armor" | "wear_exosuit" => (2048, Vec::new(), false),
        "wear_backpack_small" | "wear_backpack_large" | "wear_boots" | "wear_boots_sealed" | "wear_hood" => (1024, Vec::new(), false),
        _ => return None,
    };
    let c = Cut {
        hems,
        body,
        shoulder: joint(h, "upper_arm_r"),
        elbow: joint(h, "lower_arm_r"),
        wrist: joint(h, "hand_r"),
        knee: joint(h, "lower_leg_r"),
        waist: joint(h, "spine").y,
        mid: joint(h, "chest").z,
    };
    Some((size, std::sync::Arc::new(move |p, n| c.touch(p, n)), 2))
}

/// Where a garment is sewn together.
struct Cut {
    hems: Vec<f32>,
    /// With seams down the sides, along the arms and around the shoulders.
    body: bool,
    shoulder: Vec3,
    elbow: Vec3,
    wrist: Vec3,
    knee: Vec3,
    waist: f32,
    mid: f32,
}

impl Cut {
    fn touch(&self, p: Vec3, n: Vec3) -> Touch {
        let q = vec3(p.x.abs(), p.y, p.z);
        let arm = q.x > self.shoulder.x + 0.03 && p.y > self.waist;
        let bump = |d: f32, w: f32| (-(d / w).powi(2)).exp();
        let mut t = Touch { height: fbm(p * 42.0, 4, 0, 91) * 0.0016, tint: Vec3::ONE, rough: 0.0 };
        // Creases gather where the body bends.
        let bend = bump(q.distance(self.elbow), 0.09) + bump(q.distance(self.knee), 0.11) + bump(p.y - self.waist, 0.07) * 0.7 + bump(q.distance(self.shoulder), 0.09) * 0.6;
        if self.body {
            let along = if arm { p.x } else { p.y };
            let line = (noise(vec3(p.x * 9.0, p.y * 9.0, p.z * 14.0) + Vec3::splat(along * 19.0) + vec3(p.z, p.x, p.x) * 16.0, 0, 92)).abs();
            let crease = (1.0 - line * 2.6).max(0.0).powf(1.4) * (0.06 + bend).min(1.1);
            t.height -= crease * 0.0045;
            t.tint *= 1.0 - 0.2 * crease;
        }
        let mut sewn = |d: f32, run: f32| {
            let groove = bump(d, 0.0026);
            let thread = (bump(d - 0.007, 0.0017) + bump(d + 0.007, 0.0017)) * smooth(-0.3, 0.3, (run * TAU / 0.011).sin());
            t.height += thread * 0.0006 - groove * 0.0022;
            t.tint *= (1.0 - 0.5 * groove) * (1.0 + 0.4 * thread);
        };
        if self.body {
            if arm {
                let f = ((q.x - self.shoulder.x) / (self.wrist.x - self.shoulder.x)).clamp(0.0, 1.0);
                if n.y < 0.0 {
                    sewn(p.z - self.shoulder.z - (self.wrist.z - self.shoulder.z) * f, q.x);
                }
                sewn(q.x - self.wrist.x + 0.055, p.z + p.y);
            } else {
                if n.x.abs() > 0.5 {
                    sewn(p.z - self.mid, p.y);
                }
                if n.z > 0.3 {
                    sewn(p.x, p.y);
                }
                if p.y > self.shoulder.y - 0.16 {
                    sewn(q.x - self.shoulder.x + 0.005, p.y + p.z);
                }
            }
        }
        for y in &self.hems {
            sewn(p.y - y, p.x + p.z);
        }
        // Mud from below, sweat and soot in patches
        let low = smooth(0.75, 0.05, p.y) * 0.45;
        let grime = (smooth(0.05, 0.55, fbm(p * 11.0, 5, 0, 93)) * 0.4 + low * smooth(-0.35, 0.3, fbm(p * 24.0, 4, 0, 94))).min(0.8);
        t.tint *= Vec3::ONE.lerp(vec3(0.47, 0.39, 0.3), grime) * (1.0 + 0.12 * fbm(p * 150.0, 3, 0, 95));
        t.rough += grime * 0.1;
        t
    }
}

pub fn joint(h: &Human, bone: &str) -> Vec3 {
    let s = &h.skeleton;
    s.world(&s.bind())[s.find(bone)].translation.into()
}

/// Centre and half size of the skull, without hair.
fn head(h: &Human) -> (Vec3, Vec3) {
    let (lo, hi) = h.bounds_of(FACE);
    let mut c = (lo + hi) * 0.5;
    // Ears and nose stick out of the skull.
    let half = (hi - lo) * 0.5 * vec3(0.88, 1.0, 0.94);
    c.z += 0.006;
    (c, half)
}

/// Builds geometry in model space and gives it the weights of the body below.
fn fitted(b: &mut B, h: &Human, mat: &str, mut m: MeshData) {
    h.attach(&mut m);
    b.mat(mat);
    b.add(m);
}

fn keep_in<'a>(h: &Human, bones: &'a [&'a str], more: impl Fn(Vec3) -> bool + 'a) -> impl Fn(Vec3, usize) -> bool + 'a {
    let ids: Vec<usize> = bones.iter().map(|b| h.skeleton.find(b)).collect();
    move |p, bone| ids.contains(&bone) && more(p)
}

const TORSO: &[&str] = &["chest", "spine_b", "spine", "shoulder_l", "shoulder_r", "hips"];
const ARMS: &[&str] = &["upper_arm_l", "upper_arm_r", "lower_arm_l", "lower_arm_r", "twist_l", "twist_r"];
const LEGS: &[&str] = &["hips", "upper_leg_l", "upper_leg_r", "lower_leg_l", "lower_leg_r"];

fn all(lists: &[&[&'static str]]) -> Vec<&'static str> {
    lists.concat()
}

fn smooth(lo: f32, hi: f32, v: f32) -> f32 {
    let f = ((v - lo) / (hi - lo)).clamp(0.0, 1.0);
    f * f * (3.0 - 2.0 * f)
}

/// Points all over the clothes that lie under a worn piece, with the way out of them.
struct Under {
    pos: Vec<Vec3>,
    nrm: Vec<Vec3>,
}

/// What the survivor wears below everything else.
static SUIT: LazyLock<Under> = LazyLock::new(|| {
    let mut m = CAST.survivor.wear("makehuman_system/clothes/male_casualsuit01/male_casualsuit01.mhclo").expect("checked by the survivor").0;
    // As it is drawn, which is coarser. The middles of the triangles count too.
    m = crate::scan::simplify(&m, 6500);
    let middle = |of: &[Vec3], t: &[u32; 3]| t.iter().map(|&i| of[i as usize]).sum::<Vec3>() / 3.0;
    let (pos, nrm): (Vec<Vec3>, Vec<Vec3>) =
        m.idx.as_chunks::<3>().0.iter().map(|t| (middle(&m.pos, t), middle(&m.nrm, t).normalize_or(Vec3::Y))).unzip();
    m.pos.extend(pos);
    m.nrm.extend(nrm);
    Under { pos: m.pos, nrm: m.nrm }
});

/// The clothes of a player's made body (`body::Clothes`) that a worn piece lies on
const SHIRT: u8 = 1;
const TROUSERS: u8 = 2;
const BOOTS: u8 = 4;

/// What comes in place of made clothes does not lie on them: the game does not draw them under it (`dress` and
/// `leave_out` in human.c). Such a piece is built as on the old body. Worn boots are the exception: worn trousers
/// lie on the made boots, so worn boots have to be wider than those, or the trouser legs come through them.
fn lies_on(name: &str) -> u8 {
    match name.split('-').next().unwrap_or(name).trim_end_matches("_w") {
        "wear_hazmat" | "wear_exosuit" | "wear_sandals" => 0,
        "wear_boots" => BOOTS,
        "wear_boots_sealed" => TROUSERS | BOOTS,
        "wear_trousers" => BOOTS,
        _ => SHIRT | TROUSERS | BOOTS,
    }
}

thread_local! {
    /// What the piece that this thread builds lies on. Shells and straps are made on the thread that asks for them
    static ON: std::cell::Cell<u8> = const { std::cell::Cell::new(0) };
}

/// While it lives, `made_under` knows the piece that is built.
struct Wearing(u8);

impl Wearing {
    fn new(name: &str) -> Self {
        Self(ON.replace(lies_on(name)))
    }
}

impl Drop for Wearing {
    fn drop(&mut self) {
        ON.set(self.0);
    }
}

/// The made clothes under the piece that is built, his or hers: points no further apart than a finger is wide,
/// however large the triangles are. None on the old body, and for what lies on none of them.
fn made_under(h: &Human) -> Option<&'static Under> {
    static MADE: [[std::sync::OnceLock<Under>; 8]; 2] = [const { [const { std::sync::OnceLock::new() }; 8] }; 2];
    let (woman, on) = (std::ptr::eq(h, CAST.woman()), ON.get());
    let clothes = super::chars::made_player(woman).filter(|_| on != 0)?;
    Some(MADE[woman as usize][on as usize].get_or_init(|| {
        let mut u = Under { pos: Vec::new(), nrm: Vec::new() };
        for (_, m) in [(SHIRT, &clothes.shirt), (TROUSERS, &clothes.trousers), (BOOTS, &clothes.boots)].iter().filter(|p| p.0 & on != 0) {
            for t in m.idx.as_chunks::<3>().0 {
                let [a, b, c] = t.map(|i| m.pos[i as usize]);
                let n = (b - a).cross(c - a).normalize_or(Vec3::Y);
                let steps = ((a.distance(b).max(b.distance(c)).max(c.distance(a)) / 0.012).ceil() as usize).max(1);
                for i in 0..=steps {
                    for j in 0..=steps - i {
                        let (u_, v) = (i as f32 / steps as f32, j as f32 / steps as f32);
                        u.pos.push(a + (b - a) * u_ + (c - a) * v);
                        u.nrm.push(n);
                    }
                }
            }
        }
        u
    }))
}

/// Of the cloth of a worn piece, the share that lies more than `deep` under the made clothes it is worn on.
/// None where there is no made body, or the piece lies on none of its clothes.
#[cfg(test)]
pub fn sunk(model: &Model, deep: f32) -> Option<f32> {
    let woman = model.name.ends_with("_w");
    let _on = Wearing::new(&model.name);
    let under = made_under(if woman { CAST.woman() } else { &CAST.survivor })?;
    let (mut all, mut low) = (0.0f32, 0.0f32);
    for p in model.parts.iter().filter(|p| p.bone.is_none()).flat_map(|p| &p.mesh.pos) {
        let k = (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(*p).total_cmp(&under.pos[b].distance_squared(*p))).expect("clothes");
        if under.pos[k].distance(*p) < 0.05 {
            all += 1.0;
            low += ((*p - under.pos[k]).dot(under.nrm[k]) < -deep) as u32 as f32;
        }
    }
    Some(low / all.max(1.0))
}

/// Lifts cloth that was not laid on the body point by point, a hood's cape, to `gap` above the made clothes.
fn off_the_clothes(h: &Human, m: &mut MeshData, gap: f32) {
    lifted(h, m, gap, f32::INFINITY);
}

/// The same, but what lies more than `deep` under the nearest place of the clothes stays: that place is not the
/// one under it, but the other side of a leg or of a fold.
fn lifted(h: &Human, m: &mut MeshData, gap: f32, deep: f32) {
    use rayon::prelude::*;
    let Some(under) = made_under(h) else { return };
    // The way up for a place that lies too low
    let up = |p: Vec3| {
        let k = (0..under.pos.len()).min_by(|&a, &b| under.pos[a].distance_squared(p).total_cmp(&under.pos[b].distance_squared(p))).expect("clothes");
        let high = (p - under.pos[k]).dot(under.nrm[k]);
        if under.pos[k].distance(p) < 0.05 && high < gap && high > -deep { under.nrm[k] * (gap - high) } else { Vec3::ZERO }
    };
    if !deep.is_finite() {
        m.pos.par_iter_mut().for_each(|p| *p += up(*p));
        return;
    }
    let first: Vec<Vec3> = m.pos.par_iter().map(|p| up(*p)).collect();
    // Long triangles over round clothes: where their middles and edges are too low, their corners go up
    let ups: Vec<([u32; 3], Vec3)> = m.idx.as_chunks::<3>().0.par_iter().map(|t| {
        let [a, b, c] = t.map(|i| m.pos[i as usize] + first[i as usize]);
        let by = [(a + b + c) / 3.0, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5].map(up);
        (*t, by.into_iter().max_by(|a, b| a.length_squared().total_cmp(&b.length_squared())).expect("four"))
    }).collect();
    let mut most = vec![Vec3::ZERO; m.pos.len()];
    for (t, by) in ups {
        t.iter().for_each(|&i| if by.length_squared() > most[i as usize].length_squared() { most[i as usize] = by });
    }
    // The same place of the picture's seams goes the same way
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| { let next = places.len(); *places.entry(p.to_array().map(f32::to_bits)).or_insert(next) }).collect();
    let mut need = vec![Vec3::ZERO; places.len()];
    for (v, &k) in of.iter().enumerate() {
        let by = first[v] + most[v];
        if by.length_squared() > need[k].length_squared() { need[k] = by }
    }
    // And the cloth around a place that goes up goes with it, less and less: lifted place by place it crumples
    let mut around: Vec<Vec<usize>> = vec![Vec::new(); places.len()];
    for t in m.idx.as_chunks::<3>().0 {
        for k in 0..3 {
            let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
            if a != b {
                around[a].push(b);
                around[b].push(a);
            }
        }
    }
    let mut by = need.clone();
    for _ in 0..6 {
        by = (0..by.len()).map(|k| {
            let mean = (by[k] + around[k].iter().map(|&n| by[n]).sum::<Vec3>()) / (around[k].len() + 1) as f32;
            let way = need[k].normalize_or_zero();
            mean + way * (need[k].length() - mean.dot(way)).max(0.0)
        }).collect();
    }
    m.pos.iter_mut().zip(&of).for_each(|(p, &k)| *p += by[k]);
}

/// Widens cloth that goes around trunk and legs as a whole where the made clothes under it need the room, to `gap`
/// above them. How far it goes out is one measure per height and direction around the axis of the hips, evened
/// over both: the cloth keeps its folds and its layers and gets no dents, as it does pushed out place by place.
/// Up to the height `top`, and by the `share` of every vertex that is such cloth: a sleeve is none.
fn widened(h: &Human, m: &mut MeshData, gap: f32, top: f32, share: &[f32]) {
    use rayon::prelude::*;
    const AROUND: usize = 36;
    const STEP: f32 = 0.04;
    let Some(under) = made_under(h) else { return };
    let axis = (joint(h, "upper_leg_l") + joint(h, "upper_leg_r")) * 0.5;
    let low = m.pos.iter().map(|p| p.y).fold(f32::INFINITY, f32::min);
    let rows = ((top - low) / STEP).ceil().max(1.0) as usize + 1;
    // Height, direction as a share of the turn, and how far from the axis
    let round = |p: Vec3| ((p.y - low) / STEP, ((p.x - axis.x).atan2(p.z - axis.z) / TAU).rem_euclid(1.0), vec2(p.x - axis.x, p.z - axis.z).length());
    let mine: Vec<(f32, f32, f32)> = m.pos.iter().map(|p| round(*p)).collect();
    let body: Vec<(f32, f32, f32)> = under.pos.iter().filter(|p| p.y > low - STEP && p.y < top + STEP).map(|p| round(*p)).collect();
    // What every place needs: the clothes right under it, not an arm beside it nor the other leg
    let need: Vec<f32> = mine.par_iter().zip(share).map(|(&(row, turn, far), &share)| {
        if share <= 0.0 || row > rows as f32 {
            return 0.0;
        }
        let beside = |b: &&(f32, f32, f32)| (b.0 - row).abs() * STEP < 0.012 && { let d = (b.1 - turn).abs(); d.min(1.0 - d) * TAU * far < 0.012 } && b.2 < far + 0.06;
        body.iter().filter(beside).map(|b| b.2 + gap - far).fold(0.0, f32::max)
    }).collect();
    let cell = |row: usize, col: usize| row.min(rows - 1) * AROUND + col % AROUND;
    let mut grid = vec![0.0f32; rows * AROUND];
    for (&(row, turn, _), need) in mine.iter().zip(&need) {
        let at = &mut grid[cell(row.max(0.0) as usize, (turn * AROUND as f32) as usize)];
        *at = at.max(*need);
    }
    let nine = |grid: &[f32], row: usize, col: usize| [AROUND - 1, 0, 1].map(|c| [row.saturating_sub(1), row, row + 1].map(|r| grid[cell(r, col + c)]));
    let all = |grid: &[f32], with: &dyn Fn([[f32; 3]; 3]) -> f32| -> Vec<f32> { (0..rows * AROUND).map(|i| with(nine(grid, i / AROUND, i % AROUND))).collect() };
    grid = all(&grid, &|n| n.as_flattened().iter().copied().fold(0.0, f32::max));
    for _ in 0..2 {
        grid = all(&grid, &|n| n.as_flattened().iter().sum::<f32>() / 9.0);
    }
    for ((p, &(row, turn, far)), (need, share)) in m.pos.iter_mut().zip(&mine).zip(need.iter().zip(share)) {
        // Between the middles of the cells
        let (r, c) = ((row - 0.5).max(0.0), turn * AROUND as f32 - 0.5 + AROUND as f32);
        let (r0, c0, fr, fc) = (r as usize, c as usize, r.fract(), c.fract());
        let even = (grid[cell(r0, c0)] * (1.0 - fc) + grid[cell(r0, c0 + 1)] * fc) * (1.0 - fr) + (grid[cell(r0 + 1, c0)] * (1.0 - fc) + grid[cell(r0 + 1, c0 + 1)] * fc) * fr;
        let out = even.max(*need) * share * smooth(top, top - 0.08, p.y);
        if far > 1e-4 {
            *p += vec3(p.x - axis.x, 0.0, p.z - axis.z) / far * out;
        }
    }
}

/// Worn trousers go on up under the made shirt, which ends where the belt of the made trousers was. What of them
/// is higher than its hem is laid under it: the made shirt is not as wide as our skin everywhere.
fn tucked_in(h: &Human, m: &mut MeshData) {
    const GAP: f32 = 0.004;
    let _on = Wearing(ON.replace(SHIRT));
    let Some(shirt) = made_under(h) else { return };
    for p in &mut m.pos {
        // The hem above or below this point; a strip of 15 mm hangs under it (`body::hem`)
        let near = |q: &&Vec3| (q.x - p.x).powi(2) + (q.z - p.z).powi(2) < 0.05 * 0.05 && (q.y - p.y).abs() < 0.2;
        let rim = shirt.pos.iter().filter(near).map(|q| q.y).fold(f32::INFINITY, f32::min) + 0.015;
        if !rim.is_finite() || p.y < rim - 0.005 {
            continue;
        }
        let k = (0..shirt.pos.len()).min_by(|&a, &b| shirt.pos[a].distance_squared(*p).total_cmp(&shirt.pos[b].distance_squared(*p))).expect("a shirt");
        let high = (*p - shirt.pos[k]).dot(shirt.nrm[k]);
        if high > -GAP {
            *p -= shirt.nrm[k] * (high + GAP) * smooth(rim - 0.005, rim + 0.01, p.y);
        }
    }
}

/// The clothes under a worn piece: of the made body, or shirt and jeans of the old one.
fn suit(h: &Human) -> &'static Under {
    made_under(h).unwrap_or(&SUIT)
}

/// How thick the old shirt is, about: places on the made clothes are given as that far inside them, where the
/// old ones were given on the skin.
const CLOTH: f32 = 0.012;

/// Height of the clothes under a piece above the skin at a point of the body.
fn below(h: &Human, p: Vec3) -> f32 {
    let v = (0..h.pos.len()).min_by(|&a, &b| h.pos[a].distance_squared(p).total_cmp(&h.pos[b].distance_squared(p))).unwrap_or(0);
    let n = h.nrm[v].normalize_or(Vec3::Y);
    let suit = suit(h);
    suit.pos
        .iter()
        .zip(&suit.nrm)
        .filter(|(q, m)| q.distance_squared(p) < 0.01 && m.dot(n) > 0.2)
        .map(|(q, _)| (*q - p, (*q - p).dot(n)))
        .filter(|(d, up)| *up < 0.075 && (*d - n * *up).length() < 0.035)
        .map(|(d, up)| up - (d - n * up).length() * 0.25)
        .fold(0.0, f32::max)
}

/// At least `gap` above the clothes below, otherwise `out` above the skin.
fn over(h: &Human, p: Vec3, out: f32, gap: f32) -> f32 {
    // Sleeves shift against each other when the arms move.
    let shoulder = 0.018 * smooth(0.17, 0.07, p.with_x(p.x.abs()).distance(joint(h, "upper_arm_r")));
    out.max(below(h, p) + gap) + shoulder
}

/// Cloth folds
fn folds(p: Vec3, amount: f32) -> f32 {
    crate::noise::fbm(p * vec3(14.0, 7.0, 14.0), 3, 256, 9) * amount
}

/// Flat band along a path on the body; `out` is the outward direction per point.
fn ribbon(path: &[Vec3], centre: impl Fn(Vec3) -> Vec3, width: f32, thick: f32) -> MeshData {
    let n = path.len();
    let closed = path[0].distance(path[n - 1]) < 1e-4;
    let rings: Vec<Vec<Vec3>> = (0..n)
        .map(|i| {
            let prev = if i > 0 { path[i - 1] } else if closed { path[n - 2] } else { path[0] };
            let next = if i + 1 < n { path[i + 1] } else if closed { path[1] } else { path[n - 1] };
            let d = (next - prev).normalize_or(Vec3::X);
            let out = (path[i] - centre(path[i])).reject_from(d).normalize_or(Vec3::Y);
            let side = d.cross(out) * width * 0.5;
            let p = path[i];
            // This way round its faces look outwards
            vec![p - side, p - side + out * thick, p + side + out * thick, p + side]
        })
        .collect();
    loft_mesh(&rings, true, !closed, 40.0)
}

/// Band around the head at height `y`, following its outline.
fn head_band(h: &Human, y: f32, tilt: f32, out: f32, width: f32) -> MeshData {
    let (c, _) = head(h);
    let n = 32;
    let mut path: Vec<Vec3> = (0..n)
        .map(|i| {
            let a = i as f32 / n as f32 * TAU;
            let d = vec3(a.cos(), 0.0, a.sin());
            let level = |z: f32| y + (z - c.z) * tilt;
            let p = h.support(d, &|p| (p.y - level(p.z)).abs() < 0.012 && p.x.abs() < 0.12 && p.y > c.y - 0.12);
            let r = (p - c).dot(d).max(0.03) + out;
            vec3(c.x + d.x * r, level(c.z + d.z * r), c.z + d.z * r)
        })
        .collect();
    // Rounds the corners a little
    for _ in 0..2 {
        path = (0..n).map(|i| (path[(i + n - 1) % n] + path[i] * 2.0 + path[(i + 1) % n]) * 0.25).collect();
    }
    path.push(path[0]);
    ribbon(&path, |p| vec3(c.x, p.y, c.z), width, 0.004)
}

/// Where something `out` above the body lies from `c` in direction `d`, also where it curves inwards.
fn reach(h: &Human, c: Vec3, d: Vec3, out: f32, keep: &dyn Fn(Vec3) -> bool) -> f32 {
    let p = h.support(d, &|p| keep(p) && (p - c).normalize_or_zero().dot(d) > 0.95);
    let p = if p == Vec3::ZERO { h.support(d, keep) } else { p };
    let shirt = suit(h).pos.iter().filter(|p| keep(**p) && (**p - c).normalize_or_zero().dot(d) > 0.95).map(|p| (*p - c).dot(d)).fold(0.0, f32::max);
    ((p - c).dot(d) + out).max(shirt + (out - 0.012).max(0.012))
}

/// Strap from the back over a shoulder to the front. Angles are measured from the front.
fn shoulder_strap(h: &Human, x: f32, from: f32, to: f32, out: f32, width: f32) -> MeshData {
    let c = joint(h, "chest") + vec3(0.0, 0.06, 0.0);
    let c = vec3(x, c.y, c.z);
    let top = joint(h, "upper_arm_r").y + 0.075;
    let n = 26;
    let mut path: Vec<Vec3> = (0..=n)
        .map(|i| {
            let a = (from + (to - from) * i as f32 / n as f32).to_radians();
            let d = vec3(0.0, a.sin(), -a.cos());
            let r = reach(h, c, d, out, &|p| (p.x - x).abs() < 0.025 && p.y > c.y - 0.35 && p.y < top);
            c + d * r
        })
        .collect();
    for _ in 0..3 {
        for i in 1..path.len() - 1 {
            path[i] = (path[i - 1] + path[i] * 2.0 + path[i + 1]) * 0.25;
        }
    }
    ribbon(&path, |_| c, width, 0.005)
}

/// Closed band around the torso at a height.
fn waist_band(h: &Human, y: f32, out: f32, width: f32) -> MeshData {
    let n = 36;
    let c = vec3(0.0, y, joint(h, "spine").z);
    let mut path: Vec<Vec3> = (0..n)
        .map(|i| {
            let a = i as f32 / n as f32 * TAU;
            let d = vec3(a.cos(), 0.0, a.sin());
            c + d * reach(h, c, d, out, &|p| (p.y - y).abs() < 0.025 && p.x.abs() < 0.23)
        })
        .collect();
    for _ in 0..2 {
        path = (0..n).map(|i| (path[(i + n - 1) % n] + path[i] * 2.0 + path[(i + 1) % n]) * 0.25).collect();
    }
    path.push(path[0]);
    ribbon(&path, |_| c, width, 0.006)
}

/// Domes from rings around the head: (height, scale, forward shift) in units of the skull.
fn dome(c: Vec3, half: Vec3, rows: &[(f32, f32, f32)], arc: impl Fn(f32) -> (f32, f32), seg: usize) -> Vec<Vec<Vec3>> {
    rows.iter()
        .map(|&(y, r, z)| {
            let (a0, a1) = arc(y);
            (0..=seg)
                .map(|i| {
                    // 0 looks to the back (+z)
                    let a = a0 + (a1 - a0) * i as f32 / seg as f32;
                    c + vec3(a.sin() * half.x * r, y * half.y, a.cos() * half.z * r - z * half.z)
                })
                .collect()
        })
        .collect()
}

/// Gives open sheets an inside.
fn two_sided(m: &MeshData, thick: f32) -> MeshData {
    let mut out = m.clone();
    let mut back = m.clone();
    for (p, n) in back.pos.iter_mut().zip(&mut back.nrm) {
        *p -= *n * thick;
        *n = -*n;
    }
    back.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
    out.append(&back);
    out
}

fn hood(b: &mut B, h: &Human, mat: &str) {
    let (c, half) = head(h);
    let rows = [
        (1.34, 0.02, 0.0), (1.33, 0.3, 0.02), (1.24, 0.72, 0.05), (1.02, 1.08, 0.08), (0.7, 1.3, 0.1), (0.3, 1.38, 0.1), (-0.15, 1.36, 0.02),
        (-0.6, 1.4, -0.12), (-0.95, 1.42, -0.16), (-1.15, 1.58, -0.22), (-1.36, 1.86, -0.18), (-1.55, 2.15, -0.12),
    ];
    // Finer than drawn, for a round opening
    let rows: Vec<(f32, f32, f32)> = crate::mb::spline(&rows.map(|(y, r, z)| vec3(y, r, z)), 2).iter().map(|p| (p.x, p.y, p.z)).collect();
    let (top, bottom) = (0.93f32, -0.82f32);
    let open = |y: f32| {
        let f = (y - (top + bottom) * 0.5) / ((top - bottom) * 0.5);
        let a = PI * (1.0 - 0.215 * (1.0 - f.abs().powf(2.4)).max(0.0).sqrt());
        (-a, a)
    };
    let mut rings = dome(c, half, &rows, open, 34);
    for ring in &mut rings {
        for p in ring {
            let f = folds(*p, 0.016);
            *p += (*p - c).normalize() * f;
        }
    }
    let mut m = two_sided(&flipped(loft_mesh(&rings, false, false, 70.0)), 0.006);
    off_the_clothes(h, &mut m, 0.004);
    fitted(b, h, mat, m);
    // Hem around the face
    let inside: Vec<usize> = (0..rows.len()).filter(|&i| rows[i].0 < top && rows[i].0 > bottom).collect();
    let edge = |right: bool| -> Vec<Vec3> { inside.iter().map(|&i| if right { rings[i][34] } else { rings[i][0] }).collect() };
    let mut rim = edge(false);
    rim.reverse();
    rim.extend(edge(true));
    rim.push(rim[0]);
    let mut m = MeshData::default();
    m.append(&crate::mb::tube_mesh(&crate::mb::spline(&rim, 3), &vec![0.007; (rim.len() - 1) * 3 + 1], 7));
    fitted(b, h, mat, m);
}

/// Lofted rings run the other way than `loft_mesh` expects when they go down.
fn flipped(mut m: MeshData) -> MeshData {
    let outward: f32 = {
        let c = m.pos.iter().sum::<Vec3>() / m.pos.len() as f32;
        m.pos.iter().zip(&m.nrm).map(|(p, n)| (*p - c).dot(*n)).sum()
    };
    if outward < 0.0 {
        m.nrm.iter_mut().for_each(|n| *n = -*n);
        m.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
    }
    m
}

/// Hard shell on the head bone from full rings.
fn helmet_shell(b: &mut B, h: &Human, mat: &str, rows: &[(f32, f32, f32)], grow: f32, thick: f32) {
    let (c, half) = head(h);
    let rings = dome(c, half + Vec3::splat(grow), rows, |_| (-PI, PI), 30);
    let m = two_sided(&flipped(loft_mesh(&rings, false, false, 50.0)), thick);
    let rim: Vec<Vec3> = rings[rings.len() - 1].clone();
    on_bone(b, h, "head", |b| {
        b.mat(mat).add(m);
        b.tube(&rim, thick * 0.9, 6);
    });
}

fn helmet_scrap(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    helmet_shell(b, h, "rust_light", &[(1.0, 0.03, 0.0), (0.97, 0.38, 0.0), (0.82, 0.68, 0.0), (0.55, 0.9, 0.0), (0.2, 1.0, 0.0), (0.02, 1.02, 0.0)], 0.03, 0.004);
    let r = half + Vec3::splat(0.034);
    on_bone(b, h, "head", |b| {
        // Neck and cheek plates
        b.mat("rust").vary();
        for i in 0..7 {
            let a = (-105.0 + 35.0 * i as f32).to_radians();
            let p = c + vec3(a.sin() * r.x * 1.03, -0.062, a.cos() * r.z * 1.03);
            b.at(Affine3A::from_rotation_translation(Quat::from_rotation_y(a), p) * rx(-7.0) * rz(b_wobble(i)), |b| {
                b.vary().cube(Vec3::ZERO, vec3(0.036, 0.06, 0.0025), 0.002);
                b.mat("iron_raw").bolt(vec3(0.0, 0.045, 0.002), Vec3::Z, 0.006);
                b.mat("rust");
            });
        }
        // Face plate with a slit
        for (y, hh) in [(0.034f32, 0.022f32), (-0.05, 0.04)] {
            for k in -2..=2 {
                let a = PI + k as f32 * 0.32;
                let p = c + vec3(a.sin() * (r.x + 0.012), y, a.cos() * (r.z + 0.014));
                b.at(Affine3A::from_rotation_translation(Quat::from_rotation_y(a), p), |b| {
                    b.mat("sheet").cube(Vec3::ZERO, vec3(0.023, hh, 0.003), 0.001);
                });
            }
        }
        b.mat("iron_raw");
        for i in 0..14 {
            let a = i as f32 / 14.0 * TAU;
            let d = vec3(a.sin(), 0.0, a.cos());
            b.bolt(c + d * r + Vec3::Y * 0.014, d, 0.0055);
        }
        // Ridge welded over the top
        let crest: Vec<Vec3> = (0..=12).map(|i| {
            let a = (12.0 + 156.0 * i as f32 / 12.0f32).to_radians();
            c + vec3(0.0, a.sin() * (half.y + 0.032), a.cos() * r.z)
        }).collect();
        b.mat("steel_dark").tube(&crest, 0.007, 6);
    });
}

fn b_wobble(i: i32) -> f32 {
    ((i * 37) % 11) as f32 - 5.0
}

const POT: &[(f32, f32, f32)] = &[(1.0, 0.03, 0.0), (0.97, 0.35, 0.0), (0.86, 0.65, 0.0), (0.62, 0.89, 0.0), (0.3, 1.0, 0.0), (0.08, 1.03, 0.0), (-0.02, 1.06, 0.0)];

fn helmet_combat(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    helmet_shell(b, h, "plastic_olive", POT, 0.032, 0.006);
    let r = half + Vec3::splat(0.036);
    on_bone(b, h, "head", |b| {
        for s in [1.0f32, -1.0] {
            // Ear covers with rails
            b.mat("plastic_olive").at(Affine3A::from_translation(c + vec3(s * r.x * 0.97, -0.03, 0.02)) * rz(90.0 * -s), |b| {
                b.lathe(&[(0.0, -0.012), (0.044, -0.012), (0.042, 0.012), (0.03, 0.021), (0.0, 0.023)], 20, TAU);
            });
            b.mat("gunmetal").cube(c + vec3(s * (r.x + 0.002), 0.045, 0.0), vec3(0.004, 0.008, 0.055), 0.002);
        }
        b.mat("gunmetal").cube(c + vec3(0.0, 0.075, -r.z - 0.001), vec3(0.02, 0.022, 0.006), 0.002);
        b.mat("canvas_olive").cube(c + vec3(0.0, 0.07, r.z), vec3(0.035, 0.02, 0.008), 0.004);
        b.mat("label").decal(c + vec3(r.x * 0.6, 0.082, -r.z * 0.83), vec3(0.012, 0.0, 0.01), vec3(-0.004, 0.012, 0.004), label("radiation"));
    });
    chin_strap(b, h);
}

/// Under the chin, from ear to ear
fn chin_strap(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    let r = half + Vec3::splat(0.036);
    let chin = h.support(Vec3::NEG_Y, &|p| p.y > c.y - half.y * 1.1 && p.z < c.z - half.z * 0.55 && p.x.abs() < 0.02);
    let strap: Vec<Vec3> = [
        vec3(-r.x, c.y - 0.03, c.z), vec3(-half.x * 1.02, c.y - 0.075, c.z - 0.03), vec3(-0.035, chin.y - 0.004, chin.z + 0.03),
        vec3(0.035, chin.y - 0.004, chin.z + 0.03), vec3(half.x * 1.02, c.y - 0.075, c.z - 0.03), vec3(r.x, c.y - 0.03, c.z),
    ].into();
    let m = ribbon(&crate::mb::spline(&strap, 4), |_| c, 0.016, 0.003);
    on_bone(b, h, "head", |b| {
        b.mat("canvas_grey").add(m);
    });
}

fn helmet_sealed(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    helmet_shell(b, h, "composite_white", &[(1.0, 0.03, 0.0), (0.97, 0.36, 0.0), (0.84, 0.68, 0.0), (0.55, 0.92, 0.0), (0.15, 1.02, 0.02), (-0.3, 1.02, 0.04), (-0.7, 0.93, 0.04), (-0.95, 0.8, 0.0)], 0.045, 0.006);
    let r = half + Vec3::splat(0.052);
    // Visor bulging out of the front
    let rows = [(0.52, 0.93, 0.02), (0.4, 1.0, 0.05), (0.1, 1.05, 0.06), (-0.2, 1.04, 0.06), (-0.36, 0.98, 0.04)];
    let rings = dome(c, r, &rows, |_| (PI * 0.62, PI * 1.38), 18);
    on_bone(b, h, "head", |b| {
        b.mat("lens").add(flip_to(loft_mesh(&rings, false, false, 80.0), Vec3::NEG_Z));
        b.mat("rubber");
        let mut rim: Vec<Vec3> = rings[0].clone();
        rim.extend(rings[1..].iter().map(|r| r[r.len() - 1]));
        rim.extend(rings[rings.len() - 1].iter().rev().skip(1));
        rim.extend(rings[..rings.len() - 1].iter().rev().map(|r| r[0]));
        b.tube(&rim, 0.007, 7);
        for s in [1.0f32, -1.0] {
            b.mat("composite_dark").cyl(c + vec3(s * r.x * 0.95, -0.03, 0.015), c + vec3(s * (r.x + 0.02), -0.03, 0.015), 0.036, 0.03, 22);
            b.mat("glow_cyan").cyl(c + vec3(s * (r.x + 0.019), -0.03, 0.015), c + vec3(s * (r.x + 0.022), -0.03, 0.015), 0.012, 0.012, 16);
            // Filters
            b.mat("composite_dark").cyl(c + vec3(s * 0.055, -0.09, -r.z * 0.72), c + vec3(s * 0.078, -0.105, -r.z - 0.03), 0.026, 0.028, 18);
            b.mat("steel_dark").cyl(c + vec3(s * 0.078, -0.105, -r.z - 0.03), c + vec3(s * 0.08, -0.106, -r.z - 0.034), 0.024, 0.02, 18);
        }
        b.mat("composite_dark").at(Affine3A::from_translation(c - Vec3::Y * r.y * 0.92), |b| {
            b.at(Affine3A::from_scale(vec3(r.x / r.z, 1.0, 1.0)), |b| {
                b.torus(Vec3::ZERO, Vec3::Y, r.z * 0.82, 0.014, 32, 8);
            });
        });
        b.mat("glow_white").cube(c + vec3(0.0, 0.092, -r.z * 0.86), vec3(0.024, 0.005, 0.006), 0.002);
    });
}

fn flip_to(mut m: MeshData, dir: Vec3) -> MeshData {
    if m.nrm.iter().sum::<Vec3>().dot(dir) < 0.0 {
        m.nrm.iter_mut().for_each(|n| *n = -*n);
        m.idx.as_chunks_mut::<3>().0.iter_mut().for_each(|t| t.swap(1, 2));
    }
    m
}

fn bandana(b: &mut B, h: &Human, mat: &str) {
    let (c, half) = head(h);
    let nose = h.eye(true).y - 0.022;
    let mouth = c.y - half.y * 0.62;
    let mut m = head_band(h, (nose + mouth) * 0.5, 0.0, 0.004, nose - mouth);
    // The lower half hangs down to a point at the front.
    let n = 14;
    let point: Vec<Vec<Vec3>> = (0..=6)
        .map(|k| {
            let f = k as f32 / 6.0;
            (0..=n)
                .map(|i| {
                    let a = PI + (i as f32 / n as f32 - 0.5) * PI * 1.1 * (1.0 - f * 0.86);
                    let r = 1.03 - 0.12 * f;
                    c + vec3(a.sin() * half.x * r, mouth - c.y + 0.006 - f * 0.115, a.cos() * half.z * (r + 0.05) - 0.004)
                })
                .collect()
        })
        .collect();
    m.append(&two_sided(&flip_to(loft_mesh(&point, false, false, 60.0), Vec3::NEG_Z), 0.003));
    let nrm = m.nrm.clone();
    m.pos.iter_mut().zip(&nrm).for_each(|(p, n)| *p += *n * folds(*p * 2.0, 0.006));
    // Room for the tip of the nose
    let tip = h.support(Vec3::NEG_Z, &|p| p.y > mouth);
    m.pos.iter_mut().for_each(|p| p.z -= 0.012 * (1.0 - p.distance(tip) / 0.045).clamp(0.0, 1.0));
    fitted(b, h, mat, m);
    on_bone(b, h, "head", |b| {
        let y = (nose + mouth) * 0.5;
        let k = vec3(c.x, y, h.support(Vec3::Z, &|p| (p.y - y).abs() < 0.012 && p.x.abs() < 0.04).z + 0.016);
        b.mat(mat).sphere(k, vec3(0.018, 0.014, 0.012), 10);
        for s in [1.0f32, -1.0] {
            b.cable(&[k, k + vec3(s * 0.018, -0.03, 0.01), k + vec3(s * 0.026, -0.08, 0.006)], 0.008, 6);
        }
    });
}

fn goggles(b: &mut B, h: &Human) {
    let eye = h.eye(true);
    on_bone(b, h, "head", |b| {
        for right in [false, true] {
            let e = h.eye(right);
            let s = if right { 1.0 } else { -1.0 };
            let front = h.support(Vec3::NEG_Z, &|p| p.distance(e) < 0.03).z;
            let d = vec3(s * 0.16, 0.0, -1.0).normalize();
            let a = vec3(e.x + s * 0.003, e.y, front + 0.012);
            b.mat("rubber").pipe(a, a + d * 0.024, 0.031, 0.006, 22);
            b.mat("brass").pipe(a + d * 0.02, a + d * 0.034, 0.0305, 0.004, 22);
            b.mat("lens").cyl(a + d * 0.024, a + d * 0.029, 0.027, 0.027, 20);
        }
        let front = h.support(Vec3::NEG_Z, &|p| (p.y - eye.y).abs() < 0.02 && p.x.abs() < 0.01).z;
        b.mat("brass").cable(&[vec3(-0.012, eye.y + 0.004, front - 0.006), vec3(0.0, eye.y + 0.009, front - 0.01), vec3(0.012, eye.y + 0.004, front - 0.006)], 0.004, 7);
    });
    goggle_strap(b, h, "leather_dark", 0.024, 0.062);
}

/// Around the head, up to the lenses
fn goggle_strap(b: &mut B, h: &Human, mat: &str, width: f32, front: f32) {
    let (c, _) = head(h);
    let band = head_band(h, h.eye(true).y + 0.004, 0.12, 0.014, width);
    // The strap ends at the lenses, `front` before the middle of the head.
    let mut cut = band.clone();
    cut.idx.clear();
    for t in band.idx.as_chunks::<3>().0 {
        if t.iter().all(|&i| band.pos[i as usize].z > c.z - front) {
            cut.idx.extend(t);
        }
    }
    on_bone(b, h, "head", |b| {
        b.mat(mat).add(cut);
    });
}

fn gasmask(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    let top = h.eye(true).y + 0.045;
    let face = keep_in(h, FACE, |p| p.z < c.z - 0.012 && p.y < top && p.y > c.y - half.y * 0.98 && p.x.abs() < half.x * 1.02);
    let m = lighter(&h.shell("body", &face, &|_| 0.012, 14), 2600);
    b.mat("rubber").add(m);
    let mouth = vec3(0.0, c.y - half.y * 0.5, h.support(Vec3::NEG_Z, &|p| (p.y - (c.y - half.y * 0.5)).abs() < 0.02 && p.x.abs() < 0.02).z);
    on_bone(b, h, "head", |b| {
        for right in [false, true] {
            let e = h.eye(right);
            let s = if right { 1.0 } else { -1.0 };
            let front = h.support(Vec3::NEG_Z, &|p| p.distance(e) < 0.03).z;
            let d = vec3(s * 0.22, 0.0, -1.0).normalize();
            let a = vec3(e.x + s * 0.004, e.y, front + 0.004);
            b.mat("steel_dark").pipe(a, a + d * 0.022, 0.032, 0.005, 24);
            b.mat("lens").cyl(a + d * 0.01, a + d * 0.018, 0.028, 0.028, 22);
            let f = mouth + vec3(s * 0.03, -0.008, 0.002);
            let d = vec3(s * 0.85, -0.25, -0.75).normalize();
            b.mat("rubber").cyl(f, f + d * 0.03, 0.026, 0.024, 16);
            b.mat("paint_olive").cyl(f + d * 0.026, f + d * 0.065, 0.036, 0.036, 22);
            b.mat("steel_dark").cyl(f + d * 0.064, f + d * 0.068, 0.031, 0.027, 20);
        }
        b.mat("steel_dark").cyl(mouth + vec3(0.0, 0.0, 0.004), mouth + vec3(0.0, -0.002, -0.024), 0.02, 0.018, 18);
        b.mat("plastic_black").cyl(mouth + vec3(0.0, -0.002, -0.023), mouth + vec3(0.0, -0.002, -0.026), 0.014, 0.014, 14);
    });
    mask_straps(b, h);
}

/// Two around the back of the head
fn mask_straps(b: &mut B, h: &Human) {
    let (c, half) = head(h);
    for (y, tilt) in [(h.eye(true).y + 0.033, 0.35), (c.y - half.y * 0.35, 0.12)] {
        let band = head_band(h, y, tilt, 0.016, 0.018);
        let mut cut = band.clone();
        cut.idx.clear();
        for t in band.idx.as_chunks::<3>().0 {
            if t.iter().all(|&i| band.pos[i as usize].z > c.z - 0.02) {
                cut.idx.extend(t);
            }
        }
        on_bone(b, h, "head", |b| {
            b.mat("canvas_grey").add(cut);
        });
    }
}

/// Outer surface of the torso at a height, front (-1) or back (1).
fn torso_z(h: &Human, x: f32, y: f32, side: f32) -> f32 {
    let near = |p: Vec3| (p.x - x).abs() < 0.025 && (p.y - y).abs() < 0.025;
    let skin = h.support(Vec3::Z * side, &near).z;
    // A made shirt is as thick as it likes
    let cloth = made_under(h).into_iter().flat_map(|u| &u.pos).filter(|p| near(**p)).map(|p| (p.z - side * CLOTH) * side);
    cloth.fold(skin * side, f32::max) * side
}

#[allow(clippy::too_many_arguments)]
fn pouch(b: &mut B, h: &Human, bone: &str, mat: &str, x: f32, y: f32, half: Vec3, out: f32) {
    let z = torso_z(h, x, y, -1.0) - out;
    let turn = x * 220.0;
    on_bone(b, h, bone, |b| {
        b.at(t(x, y, z) * ry(-turn), |b| {
            b.mat(mat).vary().cube(vec3(0.0, 0.0, -half.z), half, half.z * 0.4);
            b.cube(vec3(0.0, half.y * 0.55, -half.z * 1.12), vec3(half.x * 1.05, half.y * 0.5, half.z), half.z * 0.3);
            b.mat("steel_dark").cyl(vec3(0.0, half.y * 0.25, -half.z * 2.1), vec3(0.0, half.y * 0.25, -half.z * 2.22), 0.006, 0.005, 10);
        });
    });
}

fn vest(b: &mut B, h: &Human) {
    let (shoulder, waist) = (joint(h, "upper_arm_r"), joint(h, "spine").y - 0.03);
    let neck = joint(h, "neck").y;
    let keep = keep_in(h, TORSO, |p| p.y > waist && p.x.abs() < shoulder.x - 0.015 && (p.y < neck - 0.005 || p.x.abs() > 0.085));
    let m = h.shell("helper-tights", &keep, &|p| over(h, p, 0.02, 0.008) + folds(p, 0.004), 3);
    b.mat("canvas_olive").add(m);
    let chest = joint(h, "chest").y;
    for x in [-0.095f32, 0.0, 0.095] {
        pouch(b, h, "spine", "canvas_olive", x, chest - 0.035, vec3(0.038, 0.055, 0.018), 0.02);
    }
    pouch(b, h, "chest", "canvas_tan", 0.085, chest + 0.12, vec3(0.045, 0.04, 0.012), 0.02);
    // Hard plate on the chest and a radio
    let z = torso_z(h, 0.0, chest + 0.1, -1.0);
    on_bone(b, h, "chest", |b| {
        b.mat("plastic_black").cube(vec3(-0.1, chest + 0.13, z - 0.035), vec3(0.022, 0.045, 0.014), 0.004);
        b.cyl(vec3(-0.112, chest + 0.17, z - 0.035), vec3(-0.112, chest + 0.27, z - 0.035), 0.004, 0.003, 7);
    });
    for x in [-0.1f32, 0.1] {
        fitted(b, h, "canvas_grey", shoulder_strap(h, x, 35.0, 150.0, 0.026, 0.042));
    }
    fitted(b, h, "canvas_grey", waist_band(h, waist + 0.05, 0.026, 0.04));
}

/// Panels of the coat's skirt: front and back of each side, upper and lower part.
const PANELS: [&str; 4] = ["skirt_fl", "skirt_fr", "skirt_bl", "skirt_br"];
/// How far below the hip joint the lower part begins.
const SKIRT_FOLD: f32 = 0.2;

/// Comes last, after what the hands hold.
fn coat_index() -> usize {
    super::weapons::held() + 1
}

/// `wear_*_w` is the same thing with the same textures, moved over to her body.
pub fn for_her(model: &mut Model) {
    let (him, her) = (&CAST.survivor, CAST.woman());
    let _on = Wearing::new(&model.name);
    // A coat made for her is not his, moved over, and its looks of dyed cloth are hers dyed, but for those that
    // have a figure of her
    let look = dyed(&model.name);
    let own = format!("{}_w", model.name);
    let long = model.name == "wear_coat" && has(coat::LONG_W);
    if !long && (model.name == "wear_coat" || (look.is_some() && !has(&own))) && has("wear_coat_w") {
        let mut b = B::new("wear_coat");
        made_coat(&mut b, her, "wear_coat_w", look);
        model.parts = b.finish("wear_coat_w").parts;
        model.name.push_str("_w");
        model.skeleton = Some(coat_index() + 1);
        return;
    }
    // So is a coat or a vest of its own: each look that has a figure of her is cut out of that one
    if long || (coat::MADE.contains(&model.name.as_str()) && has(&own)) {
        let mut b = B::new("wear_coat");
        coat::made_own(&mut b, her, if long { coat::LONG_W } else { &own });
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(coat_index() + 1);
        return;
    }
    if vest::MADE.contains(&model.name.as_str()) && has(&own) {
        let mut b = B::new("wear_vest");
        vest::made_vest(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    // And trousers
    if legs::MADE.contains(&model.name.as_str()) && has(&own) {
        let mut b = B::new("wear_trousers");
        legs::made_trousers(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    // And a hood
    if hood::MADE.contains(&model.name.as_str()) && has(&own) {
        let mut b = B::new("wear_hood");
        hood::made_hood(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    if model.name == "wear_hood-fur" && !has(&own) && has("wear_hood_w") {
        let mut b = B::new("wear_hood");
        hood::made_hood(&mut b, her, "wear_hood_w");
        model.parts = b.finish(&own).parts;
        hood::fur(&mut model.parts, her);
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    // And sandals
    if sandals::MADE.contains(&model.name.as_str()) && has(&own) {
        let mut b = B::new("wear_sandals");
        sandals::made_sandals(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    // And a pair of boots
    if boots::MADE.contains(&model.name.as_str()) && has(&own) {
        let mut b = B::new("wear_boots");
        boots::made_boots(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    if model.name == hazmat::RUBBER_BOOTS && has(&own) {
        let mut b = B::new(hazmat::RUBBER_BOOTS);
        hazmat::made_boots(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    // The cooling suit is the same suit in other cloth
    let cooling = model.name == hazmat::COOLING_SUIT;
    if (model.name == hazmat::SUIT || cooling) && has("wear_hazmat_w") {
        let mut b = B::new(hazmat::SUIT);
        hazmat::made_suit(&mut b, her, "wear_hazmat_w", cooling);
        *model = b.finish(&own);
        model.skeleton = Some(WOMAN);
        // His was painted already, what hers carries is not
        if let Some(o) = super::painted(hazmat::SUIT) {
            crate::worn::bake(model, o);
        }
        return;
    }
    if model.name == exo::SUIT && exo::can() {
        let mut b = B::new(exo::SUIT);
        exo::made_suit(&mut b, her, &own);
        *model = b.finish(&own);
        model.skeleton = Some(WOMAN);
        return;
    }
    if armor::can(&model.name) && has(&own) {
        let mut b = B::new(&model.name);
        armor::made_armor(&mut b, her, &own);
        model.parts = b.finish(&own).parts;
        model.name = own;
        model.skeleton = Some(WOMAN);
        return;
    }
    model.name.push_str("_w");
    model.skeleton = Some(if model.skeleton == Some(coat_index()) { coat_index() + 1 } else { WOMAN });
    // A hard shell keeps its shape. How far it is off his skull, and how much of that is left on hers
    let made = has(model.name.trim_end_matches("_w"));
    let shell = match model.name.as_str() {
        n if made && n.starts_with("wear_helmet_") => Some((0.035, 0.9)),
        "wear_helmet_sealed_w" => Some((0.05, 0.6)),
        "wear_helmet_combat_w" | "wear_helmet_scrap_w" => Some((0.032, 0.72)),
        _ => None,
    };
    if let Some((gap, left)) = shell {
        let ((from, his), (to, hers)) = (head(him), head(her));
        let size = (hers + Vec3::splat(gap * left)) / (his + Vec3::splat(gap));
        for m in model.parts.iter_mut().map(|p| &mut p.mesh) {
            m.pos.iter_mut().for_each(|p| *p = to + (*p - from) * size);
            m.nrm.iter_mut().for_each(|n| *n = (*n / size).normalize_or(*n));
        }
        return;
    }
    // Of the gauntlets the guard first: what sits on it goes with it
    let gauntlets = model.name.starts_with("wear_gauntlets");
    if gauntlets {
        model.parts.sort_by_key(|p| p.bone.is_some());
    }
    let mut guard: Vec<(Vec3, Vec3)> = Vec::new();
    let steel = model.parts.iter().find(|p| gauntlets && p.bone.is_none()).map(|p| p.mesh.clone()).unwrap_or_default();
    for p in &mut model.parts {
        // A made pack goes over as it is, only its straps follow her
        if made && p.bone.is_some() && ["wear_backpack_", "wear_jetpack_"].iter().any(|n| model.name.starts_with(n)) {
            let way = pack_place(her) - pack_place(him);
            p.mesh.pos.iter_mut().for_each(|p| *p += way);
            continue;
        }
        // Steel on the back of the hand stays as high as on his, snug it sinks into the glove, which is open under it
        let hands = ["hand_l", "hand_r"].map(|b| Some(her.skeleton.find(b) as u32));
        if gauntlets && hands.contains(&p.bone) {
            him.refit(her, &mut p.mesh, 0.05, 0.0);
            continue;
        }
        // What is hard keeps more of its shape
        let his = p.mesh.pos.clone();
        // Bolts on the forearm stay on the steel as on his: they go where that went beside them. The glove's cuff and
        // its stud lie under it, unseen, and would come through hers, which is narrower
        if gauntlets && p.bone.is_some() {
            let side = if his[0].x > 0.0 { "r" } else { "l" };
            let (elbow, wrist) = (joint(him, &format!("lower_arm_{side}")), joint(him, &format!("hand_{side}")));
            let way = (wrist - elbow).normalize();
            let under: Vec<bool> = his.iter().map(|q| {
                let out = (*q - elbow).reject_from(way).normalize_or(Vec3::Y);
                crate::body::hit(&steel, *q + out * 1e-4, out).is_some_and(|s| s.distance(*q) < 0.03)
            }).collect();
            p.mesh.idx = p.mesh.idx.as_chunks::<3>().0.iter().filter(|t| !t.iter().all(|&i| under[i as usize])).flatten().copied().collect();
            him.refit(her, &mut p.mesh, 0.05, 0.0);
            p.mesh.pos = his.iter().map(|q| *q + carried_along(*q, &guard)).collect();
            p.mesh = crate::mb::used(&p.mesh);
            continue;
        }
        him.refit(her, &mut p.mesh, if p.bone.is_some() { 0.05 } else { 0.012 }, 0.014);
        if let (Some(from), Some(to)) = (made_under(him), made_under(her)) {
            as_high(&his, &mut p.mesh, from, to, p.bone.is_some());
        }
        if p.bone.is_none() && model.name.starts_with("wear_trousers") {
            tucked_in(her, &mut p.mesh);
        }
        if made && ["wear_gasmask", "wear_goggles"].iter().any(|n| model.name.starts_with(n)) {
            off_the_skin(her, &mut p.mesh, 0.008);
        }
        if gauntlets {
            guard.extend(his.iter().zip(&p.mesh.pos).map(|(from, to)| (*from, *to - *from)));
        }
    }
    if gauntlets {
        model.parts.retain(|p| !p.mesh.idx.is_empty());
    }
}

/// How far the points nearest to `p` went, of places and their ways, evened over a bolt's width.
fn carried_along(p: Vec3, on: &[(Vec3, Vec3)]) -> Vec3 {
    const EVEN: f32 = 0.008;
    let near = on.iter().map(|q| q.0.distance(p)).fold(f32::INFINITY, f32::min);
    let (sum, all) = on.iter().fold((Vec3::ZERO, 0.0), |(sum, all), q| {
        let w = ((near - q.0.distance(p)) / EVEN).exp();
        (sum + q.1 * w, all + w)
    });
    sum / all
}

/// What was `his` and has been moved over to her skin comes to lie as high above her made clothes as it lay above
/// his: her made body is not his with her skin's measures. Cloth point by point; what is `hard` as a whole, by
/// its point nearest to his clothes.
fn as_high(his: &[Vec3], m: &mut MeshData, from: &Under, to: &Under, hard: bool) {
    use rayon::prelude::*;
    // Height above the nearest point of the clothes, the way out there, and how far that point is
    // Beside a rim nothing lies under the point: a glove before a cuff is as far before hers as her hand is long,
    // not as his is. Such a point counts as far away
    let over = |u: &Under, p: Vec3| {
        let k = (0..u.pos.len()).min_by(|&a, &b| u.pos[a].distance_squared(p).total_cmp(&u.pos[b].distance_squared(p))).expect("clothes");
        let (to, n) = (p - u.pos[k], u.nrm[k]);
        let beside = (to - n * to.dot(n)).length();
        (to.dot(n), n, to.length().max(beside * 4.0))
    };
    let lift = |was: Vec3, is: Vec3| {
        let ((high, _, far), (now, out, far_now)) = (over(from, was), over(to, is));
        // Nothing for what is far from both: a hood, a tank behind the back
        (out * (high - now).clamp(-0.05, 0.05) * smooth(0.1, 0.06, far.max(far_now)), far)
    };
    if hard {
        let lifts: Vec<(Vec3, f32)> = his.par_iter().zip(&m.pos).map(|(a, b)| lift(*a, *b)).collect();
        if let Some(by) = lifts.iter().min_by(|a, b| a.1.total_cmp(&b.1)).map(|l| l.0) {
            m.pos.iter_mut().for_each(|p| *p += by);
        }
    } else {
        let lifts: Vec<Vec3> = his.par_iter().zip(&m.pos).map(|(a, b)| lift(*a, *b).0).collect();
        // Evened out along the cloth, one point per place: her boots end where his do not, her belt is not his, and
        // the cloth would stand off there in wings
        let mut places: HashMap<[u32; 3], usize> = HashMap::new();
        let of: Vec<usize> = his.iter().map(|p| {
            let next = places.len();
            *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
        }).collect();
        let mut around = vec![Vec::new(); places.len()];
        for t in m.idx.as_chunks::<3>().0 {
            for k in 0..3 {
                let (a, b) = (of[t[k] as usize], of[t[(k + 1) % 3] as usize]);
                around[a].push(b);
                around[b].push(a);
            }
        }
        let mut even = vec![Vec3::ZERO; places.len()];
        let mut count = vec![0.0f32; places.len()];
        for (v, by) in of.iter().zip(&lifts) {
            even[*v] += *by;
            count[*v] += 1.0;
        }
        even.iter_mut().zip(&count).for_each(|(by, n)| *by /= n.max(1.0));
        for _ in 0..6 {
            even = (0..even.len()).map(|v| if around[v].is_empty() { even[v] } else { (even[v] + around[v].iter().map(|&n| even[n]).sum::<Vec3>() / around[v].len() as f32) * 0.5 }).collect();
        }
        m.pos.iter_mut().zip(&of).for_each(|(p, v)| *p += even[*v]);
        // Evened out, it may dip into her clothes again: no deeper than on him, and 4 mm above them where it was that
        let up: Vec<Vec3> = his.par_iter().zip(&m.pos).map(|(a, b)| {
            let ((high, _, far), (now, out, far_now)) = (over(from, *a), over(to, *b));
            out * (high.min(0.004) - now).max(0.0) * smooth(0.08, 0.05, far.max(far_now))
        }).collect();
        m.pos.iter_mut().zip(up).for_each(|(p, by)| *p += by);
    }
}

/// The body's bones and the skirt's, which the game moves. His and hers.
pub fn coat_skeletons() -> [Skeleton; 2] {
    [coat_skeleton(&CAST.survivor, "coat"), coat_skeleton(CAST.woman(), "coat_woman")]
}

fn coat_skeleton(h: &Human, name: &str) -> Skeleton {
    let mut s = Skeleton { name: name.into(), clips: Vec::new(), ..h.skeleton.clone() };
    for p in PANELS {
        let leg = s.bones[s.find(if p.ends_with('l') { "upper_leg_l" } else { "upper_leg_r" })].pos;
        s.bones.push(Bone { name: p.into(), parent: Some(0), pos: leg, rot: Quat::IDENTITY });
        s.bones.push(Bone { name: format!("{p}_low"), parent: Some(s.bones.len() - 1), pos: vec3(0.0, -SKIRT_FOLD, 0.0), rot: Quat::IDENTITY });
    }
    s.clips.push(Clip { name: "idle".into(), looped: true, frames: vec![s.bind(); 2] });
    s
}

/// Cuts the skirt open below the belt, in the middle of the front. Which side each vertex is on: -1, 1.
fn open_front(h: &Human, m: &mut MeshData) -> Vec<f32> {
    let hip = joint(h, "upper_leg_r");
    let front = |p: Vec3| p.z < hip.z - 0.03 && p.y < hip.y + 0.06;
    let mut side: Vec<f32> = m.pos.iter().map(|p| p.x.signum()).collect();
    let mut cut: HashMap<(u32, u32, bool), u32> = HashMap::new();
    for t in std::mem::take(&mut m.idx).as_chunks::<3>().0 {
        let p = t.map(|i| m.pos[i as usize]);
        let crosses = p.iter().any(|p| p.x > 0.0) && p.iter().any(|p| p.x <= 0.0);
        if !crosses || !p.iter().all(|p| front(*p)) {
            m.idx.extend(t);
            continue;
        }
        for right in [false, true] {
            let mut rim = Vec::new();
            for k in 0..3 {
                let (i, j) = (t[k], t[(k + 1) % 3]);
                let (a, b) = (p[k].x, p[(k + 1) % 3].x);
                if (a > 0.0) == right {
                    rim.push(i);
                }
                if (a > 0.0) != (b > 0.0) {
                    rim.push(*cut.entry((i.min(j), i.max(j), right)).or_insert_with(|| {
                        let (i, j, f) = (i as usize, j as usize, a / (a - b));
                        let n = m.nrm[i].lerp(m.nrm[j], f).normalize_or(m.nrm[i]);
                        side.push(if right { 1.0 } else { -1.0 });
                        // Cloth and lining meet at the edge
                        m.push(m.pos[i].lerp(m.pos[j], f) - n * 0.002, n, m.uv[i].lerp(m.uv[j], f))
                    }));
                }
            }
            for k in 2..rim.len() {
                m.idx.extend([rim[0], rim[k - 1], rim[k]]);
            }
        }
    }
    side
}

/// Gives the skirt to its own bones, softly from the hips down and around. The front opens, so that either half can
/// go with its leg.
fn hang(h: &Human, m: &mut MeshData) {
    let side = open_front(h, m);
    h.attach(m);                                               // at the waist it moves like jacket and belt
    hung(h, m, &side);
}

/// The skirt's weights for a mesh that has the body's already, with the `side` of every vertex from `open_front`.
fn hung(h: &Human, m: &mut MeshData, side: &[f32]) {
    let first = h.skeleton.bones.len();
    let hip = joint(h, "upper_leg_r");
    m.skin = m
        .pos
        .iter()
        .zip(&m.skin)
        .zip(side)
        .map(|((p, waist), &side)| {
            let free = smooth(hip.y + 0.07, hip.y - 0.07, p.y);
            let low = smooth(hip.y - SKIRT_FOLD + 0.1, hip.y - SKIRT_FOLD - 0.1, p.y);
            let (soft, back) = (smooth(-0.05, 0.05, p.x), smooth(hip.z - 0.06, hip.z + 0.06, p.z));
            let open = smooth(hip.y + 0.06, hip.y - 0.02, p.y) * smooth(hip.z - 0.03, hip.z - 0.07, p.z);
            let right = soft + (side.max(0.0) - soft) * open;
            let mut w: Vec<(usize, f32)> =
                waist.bones.iter().zip(waist.weights).map(|(b, x)| (*b as usize, x as f32 / 255.0 * (1.0 - free))).collect();
            for i in 0..4 {
                let side = if i % 2 == 1 { right } else { 1.0 - right } * if i > 1 { back } else { 1.0 - back } * free;
                w.push((first + i * 2, side * (1.0 - low)));
                w.push((first + i * 2 + 1, side * low));
            }
            skin_from(&w)
        })
        .collect();
}

/// How many triangles a made coat may have: no more than the hand-built one.
const MADE_COAT: usize = 5900;

/// The coat off the made figure `id`, which wears it over the clothes of his or her made body (`body::worn`): the
/// sleeves and the trunk but the figure's own neck and roll-neck, and the skirt down to the knees. Below the hips
/// it hangs on the skirt's bones as the hand-built coat does, open in front. In its own cloth or a `look` of `DYED`.
fn made_coat(b: &mut B, h: &Human, id: &str, look: Option<usize>) {
    let (knee, chest) = (joint(h, "lower_leg_r").y, joint(h, "chest").y);
    let neck = crate::body::Seam::neck(h);
    let hips = joint(h, "upper_leg_r").y;
    let keep = |region: usize, p: Vec3, c: Vec3| match region {
        0 => true,
        // The skirt goes with the hips, and the legs in it are gone, see `body::worn`
        1 if p.y < hips => true,
        1 => {
            // Its shirt inside the collar is light and grey, not a shadow on the coat, and what is right at the
            // neck is no coat
            let grey = c.max_element() - c.min_element() < 0.2 * c.max_element() && c.min_element() > 0.4;
            let at_neck = neck.beyond(p) > -0.1 && (p - neck.at).reject_from(neck.dir).length() < 0.062;
            !(p.y > chest + 0.05 && ((grey && p.x.abs() < 0.12) || at_neck))
        }
        // Where skirt and trunk meet, cloth hangs on the thighs too
        2 | 3 => true,
        _ => false,
    };
    // The made body under it, and room for the skirt's lining
    let under = if std::ptr::eq(h, CAST.woman()) { "char_woman" } else { "char_man" };
    let fit = crate::body::Fit { under: Some(under), whole: true, skirt: true };
    let (mat, m) = crate::body::worn(id, h, MADE_COAT * 3 / 4, knee, fit, &keep);
    let m = hung_coat(h, id, m, MADE_COAT, &|_| ());
    b.mat_id(coat_cloth(id, mat, look)).add_raw(m);
    b.skeleton = Some(coat_index());
}

/// What was cut out of the figure `id` as a coat, fitted over our clothes and hung on the skirt's bones, with a
/// lining in the skirt as far as `most` triangles in all go. `fitted` may mend the coat that lies on our
/// clothes, before it is cut open and hung.
fn hung_coat(h: &Human, id: &str, mut m: MeshData, most: usize, fitted: &dyn Fn(&mut MeshData)) -> MeshData {
    let hips = joint(h, "upper_leg_r").y;
    // The sleeves end lower than the hips begin, and are no skirt
    let regions = crate::body::regions(&h.skeleton);
    let arms = |s: &cooker::scene::Skin| s.bones.iter().zip(s.weights).filter(|b| regions[usize::from(*b.0)] == 0).map(|b| u32::from(b.1)).sum::<u32>();
    let arm = |s: &cooker::scene::Skin| arms(s) > 127;
    // Which triangles show their back to where the normals of their corners point
    let over = |m: &MeshData| -> Vec<bool> {
        let back = |t: &[u32; 3]| {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            (b - a).cross(c - a).dot(t.iter().map(|&i| m.nrm[i as usize]).sum::<Vec3>()) < 0.0
        };
        m.idx.as_chunks::<3>().0.iter().map(back).collect()
    };
    let before = over(&m);
    // Skirt and trunk go around our trousers and shirt as a whole
    let trunk: Vec<f32> = m.skin.iter().map(|s| 1.0 - (arms(s) as f32 / 255.0).min(1.0)).collect();
    widened(h, &mut m, 0.01, joint(h, "upper_arm_r").y - 0.08, &trunk);
    // Its triangles are a few centimetres long and the sleeves under it round: the middle of one lies lower
    lifted(h, &mut m, 0.012, 0.08);
    // What that folded over is a hole from outside: the cloth has one side. So is what lay folded over before,
    // under the arms, where the sleeves are laid along our arms and the trunk is not (`body::bind`): one sees the
    // shirt through it, lit or in the coat's shadow. Not the rims that `body::worn` turned in at cuffs and hem:
    // their new corners have the direction of the seam for a normal, which says no side
    let after = over(&m);
    let seams = [Vec3::NEG_Y, crate::body::Seam::wrist(h, true).dir, crate::body::Seam::wrist(h, false).dir];
    let cloth: Vec<bool> = m.idx.as_chunks::<3>().0.iter().map(|t| !t.iter().any(|&i| seams.iter().any(|s| s.distance(m.nrm[i as usize]) < 1e-4))).collect();
    let mut turned = 0;
    for (((t, was), is), cloth) in m.idx.as_chunks_mut::<3>().0.iter_mut().zip(before).zip(after).zip(cloth) {
        if is && (!was || cloth) {
            t.swap(1, 2);
            turned += 1;
        }
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {turned} triangles turned to the outside, {} left that show their back", over(&m).iter().filter(|o| **o).count());
    }
    fitted(&mut m);
    let whole = m.pos.len();
    let side = open_front(h, &mut m);
    for v in whole..m.pos.len() {
        let near = (0..whole).min_by(|&a, &b| m.pos[a].distance_squared(m.pos[v]).total_cmp(&m.pos[b].distance_squared(m.pos[v]))).expect("a coat");
        m.skin.push(m.skin[near]);
    }
    let body = m.skin.clone();
    hung(h, &mut m, &side);
    m.skin.iter_mut().zip(&body).filter(|s| arm(s.1)).for_each(|(s, body)| *s = *body);
    // The skirt is seen from inside too and gets a lining, from the hem up as far as the triangles go. Not the
    // same triangles drawn from both sides: such cloth casts its shadow from a coarser level than the one that
    // is drawn (cull.comp takes the level for a shadow by the size of its texels), with both sides in it, and
    // lies in its own shadow in patches. Cloth of one side does not.
    let mut skirt: Vec<[u32; 3]> =
        m.idx.as_chunks::<3>().0.iter().filter(|t| t.iter().all(|&i| m.pos[i as usize].y < hips + 0.05 && !arm(&body[i as usize]))).copied().collect();
    let top = |t: &[u32; 3]| t.iter().map(|&i| m.pos[i as usize].y).fold(f32::MIN, f32::max);
    skirt.sort_by(|a, b| top(a).total_cmp(&top(b)));
    skirt.truncate(most.saturating_sub(m.idx.len() / 3));
    let lining = skirt.len();
    let mut inner: HashMap<u32, u32> = HashMap::new();
    for t in skirt {
        let [a, b, c] = t.map(|i| {
            *inner.entry(i).or_insert_with(|| {
                let (p, n, uv, skin) = (m.pos[i as usize], m.nrm[i as usize], m.uv[i as usize], m.skin[i as usize]);
                m.skin.push(skin);
                m.push(p - n * 0.004, -n, uv)
            })
        });
        m.idx.extend([a, c, b]);
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles, {lining} of them the skirt's lining", m.idx.len() / 3);
    }
    m
}

fn coat(b: &mut B, h: &Human) {
    let neck = joint(h, "neck").y;
    let knee = joint(h, "lower_leg_r").y;
    let hips = joint(h, "hips").y;
    let wrist = joint(h, "hand_r");
    let bones = all(&[TORSO, ARMS]);
    let keep = keep_in(h, &bones, move |p| {
        p.y > hips - 0.01 && (p.y < neck - 0.01 || p.x.abs() > 0.085) && p.x.abs() < wrist.x - 0.025
    });
    let mat = "leather_tan";
    // Clear of the trousers' belt. The jacket goes on inside the skirt, so that bending opens no gap.
    let belt = |p: Vec3| 0.012 * smooth(hips + 0.2, hips + 0.12, p.y) * smooth(0.26, 0.22, p.x.abs());
    let inside = |p: Vec3| belt(p) * smooth(hips + 0.05, hips + 0.09, p.y);
    b.mat(mat).add(h.shell("helper-tights", &keep, &|p| over(h, p, 0.026, 0.01) + inside(p) + folds(p, 0.01), 4));
    let skirt = h.shell("helper-skirt", &|p, _| p.y > knee + 0.02, &|p| over(h, p, 0.036, 0.018) + belt(p) + (hips - p.y).max(0.0) * 0.05 + folds(p, 0.012), 2);
    let mut skirt = two_sided(&skirt, 0.004);
    hang(h, &mut skirt);
    b.mat(mat).add(skirt);
    b.skeleton = Some(coat_index());
    fitted(b, h, "leather_dark", waist_band(h, hips + 0.08, 0.065, 0.055));
    let z = torso_z(h, 0.0, hips + 0.08, -1.0);
    let chest = joint(h, "chest").y;
    on_bone(b, h, "spine", |b| {
        b.mat("brass").at(t(0.0, hips + 0.08, z - 0.076), |b| {
            b.cube(Vec3::ZERO, vec3(0.026, 0.028, 0.004), 0.002);
            b.mat("leather_dark").cube(vec3(0.0, 0.0, -0.002), vec3(0.016, 0.017, 0.0035), 0.0);
        });
    });
    for i in 0..4 {
        let y = chest - 0.08 + 0.075 * i as f32;
        let z = torso_z(h, 0.03, y, -1.0);
        on_bone(b, h, if i < 1 { "spine" } else { "chest" }, |b| {
            b.mat("steel_dark").cyl(vec3(0.03, y, z - 0.026), vec3(0.03, y, z - 0.036), 0.009, 0.008, 12);
        });
    }
    // Raised collar
    let c = vec3(0.0, neck + 0.02, joint(h, "neck").z + 0.004);
    let rings: Vec<Vec<Vec3>> = [(-0.045f32, 0.105f32), (0.0, 0.088), (0.03, 0.09), (0.052, 0.095)]
        .iter()
        .map(|&(y, r)| (0..=20).map(|i| {
            let a = (i as f32 / 20.0 - 0.5) * TAU * 0.86;
            c + vec3(a.sin() * r, y - a.cos() * -0.012, a.cos() * r * 0.98)
        }).collect())
        .collect();
    fitted(b, h, mat, two_sided(&flipped(loft_mesh(&rings, false, false, 60.0)), 0.008));
    for (x, y) in [(-0.11f32, chest + 0.09), (0.11, chest + 0.09)] {
        pouch(b, h, "chest", mat, x, y, vec3(0.042, 0.04, 0.007), 0.026);
    }
}

fn plates(b: &mut B, h: &Human) {
    let shoulder = joint(h, "upper_arm_r");
    let (waist, neck, chest) = (joint(h, "spine").y, joint(h, "neck").y, joint(h, "chest").y);
    // Padding below the plates
    let keep = keep_in(h, TORSO, |p| p.y > waist - 0.04 && p.x.abs() < shoulder.x + 0.01 && (p.y < neck - 0.01 || p.x.abs() > 0.08));
    b.mat("canvas_grey").add(h.shell("helper-tights", &keep, &|p| over(h, p, 0.014, 0.006) + folds(p, 0.003), 3));
    let mid = joint(h, "chest").z;
    let plate = |lo: f32, hi: f32, wide: f32, front: bool| {
        keep_in(h, TORSO, move |p| p.y > lo && p.y < hi && p.x.abs() < wide && (p.z < mid - 0.035) == front && (p.z - mid).abs() > 0.03)
    };
    for (lo, hi, wide, front, mat, out) in [
        (chest + 0.005, neck - 0.055, 0.15, true, "rust_light", 0.034), (chest - 0.075, chest + 0.02, 0.145, true, "sheet", 0.027),
        (waist - 0.03, chest - 0.06, 0.14, true, "rust_light", 0.022), (chest - 0.03, neck - 0.04, 0.15, false, "sheet", 0.03),
    ] {
        b.mat(mat).vary().add(h.shell("helper-tights", &plate(lo, hi, wide, front), &|p| over(h, p, out, out - 0.008), 6));
    }
    for s in ["l", "r"] {
        let sign = if s == "l" { -1.0 } else { 1.0 };
        let p = joint(h, &format!("upper_arm_{s}"));
        on_bone(b, h, &format!("upper_arm_{s}"), |b| {
            b.at(Affine3A::from_translation(p + vec3(sign * 0.012, -0.005, 0.0)) * rz(-sign * 38.0), |b| {
                for (i, (y, r)) in [(0.0f32, 0.088f32), (-0.045, 0.082), (-0.085, 0.075)].iter().enumerate() {
                    b.mat(if i == 1 { "sheet" } else { "rust_light" }).vary().at(t(0.0, *y, 0.0), |b| {
                        b.lathe(&[(r * 1.02, -0.03), (r * 0.98, 0.0), (r * 0.8, 0.04), (r * 0.45, 0.062), (0.0, 0.07)][..if i == 0 { 5 } else { 3 }], 20, TAU);
                        b.lathe(&[(r * 0.76, 0.04), (r * 0.95, 0.0), (r * 0.99, -0.03), (r * 1.02, -0.03)], 20, TAU);
                    });
                }
                b.mat("iron_raw");
                for k in 0..6 {
                    let a = k as f32 / 6.0 * TAU;
                    b.bolt(vec3(a.cos() * 0.085, -0.005, a.sin() * 0.085), vec3(a.cos(), 0.2, a.sin()).normalize(), 0.006);
                }
            });
        });
        let x = sign * 0.09;
        fitted(b, h, "leather_dark", shoulder_strap(h, x, 28.0, 152.0, 0.036, 0.034));
    }
    fitted(b, h, "leather_dark", waist_band(h, waist + 0.01, 0.034, 0.034));
    on_bone(b, h, "chest", |b| {
        b.mat("iron_raw");
        for (x, y) in [(-0.11f32, 0.03f32), (0.11, 0.03), (-0.12, 0.13), (0.12, 0.13), (0.0, 0.03)] {
            let z = torso_z(h, x, chest + y, -1.0);
            b.bolt(vec3(x, chest + y, z - 0.034), vec3(x, 0.0, -0.4).normalize(), 0.007);
        }
    });
}

fn hazmat(b: &mut B, h: &Human) {
    let neck = joint(h, "neck").y;
    let wrist = joint(h, "hand_r").x;
    let ankle = joint(h, "foot_r").y;
    let bones = all(&[TORSO, ARMS, LEGS]);
    let keep = keep_in(h, &bones, |p| p.y > ankle + 0.12 && (p.y < neck || p.x.abs() > 0.08) && p.x.abs() < wrist - 0.015);
    b.mat("hazmat").add(h.shell("helper-tights", &keep, &|p| over(h, p, 0.028, 0.01) + folds(p, 0.01), 5));
    gloves(b, h, "rubber", 0.006);
    boots(b, h, "rubber", 0.3, 0.016);
    // Zip and tape
    let hips = joint(h, "hips").y;
    let zip: Vec<Vec3> = (0..14)
        .map(|i| {
            let y = hips + 0.05 + (neck - 0.1 - hips) * i as f32 / 13.0;
            vec3(0.0, y, torso_z(h, 0.0, y, -1.0) - 0.044)
        })
        .collect();
    fitted(b, h, "plastic_black", ribbon(&zip, |p| vec3(0.0, p.y, 0.2), 0.026, 0.004));
    let chest = joint(h, "chest").y;
    let z = torso_z(h, 0.09, chest + 0.1, -1.0) - 0.04;
    on_bone(b, h, "chest", |b| {
        b.mat("label").at(t(0.09, chest + 0.1, z) * ry(-16.0), |b| {
            b.decal(Vec3::ZERO, vec3(-0.032, 0.0, 0.0), vec3(0.0, 0.032, 0.0), label("biohazard"));
        });
    });
    // Air bottle on the back
    let back = torso_z(h, 0.0, chest + 0.08, 1.0) + 0.075;
    on_bone(b, h, "chest", |b| {
        b.mat("paint_yellow").at(t(0.0, chest + 0.04, back), |b| {
            b.lathe(&[(0.0, -0.17), (0.04, -0.165), (0.058, -0.14), (0.058, 0.12), (0.04, 0.155), (0.015, 0.165), (0.015, 0.185), (0.0, 0.186)], 20, TAU);
            b.mat("steel_dark").cube(vec3(0.0, 0.2, 0.0), vec3(0.026, 0.012, 0.012), 0.003);
            for y in [-0.09f32, 0.07] {
                b.torus(vec3(0.0, y, 0.0), Vec3::Y, 0.0585, 0.005, 20, 6);
            }
        });
        b.mat("rubber").cable(&[vec3(0.02, chest + 0.24, back), vec3(0.09, chest + 0.28, back - 0.02), vec3(0.13, neck - 0.01, 0.03), vec3(0.09, neck - 0.09, -0.12)], 0.01, 8);
    });
    for x in [-0.1f32, 0.1] {
        fitted(b, h, "rubber", shoulder_strap(h, x, 20.0, 165.0, 0.036, 0.034));
    }
    // Collar that a sealed helmet locks onto
    let c = vec3(0.0, neck + 0.004, joint(h, "neck").z);
    let mut m = B::new("collar");
    m.mat("rubber").torus(c, Vec3::Y, 0.088, 0.015, 28, 8);
    for part in m.finish("collar").parts {
        let mut mesh = part.mesh;
        h.attach(&mut mesh);
        b.mat("rubber").add_raw(mesh);
    }
}

fn exosuit(b: &mut B, h: &Human) {
    let neck = joint(h, "neck").y;
    let shoulder = joint(h, "upper_arm_r");
    let waist = joint(h, "hips").y;
    let bones = all(&[TORSO, ARMS, LEGS]);
    let (wrist, ankle) = (joint(h, "hand_r").x, joint(h, "foot_r").y);
    let keep = keep_in(h, &bones, |p| p.y > ankle + 0.03 && (p.y < neck || p.x.abs() > 0.08) && p.x.abs() < wrist - 0.02);
    b.mat("neoprene").add(h.shell("helper-tights", &keep, &|p| over(h, p, 0.008, 0.005), 2));
    // Armour panels
    let mid = joint(h, "chest").z;
    let chest = joint(h, "chest").y;
    for (front, out) in [(true, 0.03), (false, 0.028)] {
        let keep = keep_in(h, TORSO, move |p| p.y > chest - 0.02 && p.y < neck - 0.045 && p.x.abs() < 0.15 && (p.z < mid) == front && (p.z - mid).abs() > 0.035);
        b.mat("composite").add(h.shell("helper-tights", &keep, &|p| over(h, p, out, 0.014), 6));
    }
    let abdomen = keep_in(h, TORSO, move |p| p.y > waist + 0.06 && p.y < chest - 0.035 && p.x.abs() < 0.12 && p.z < mid - 0.03);
    b.mat("composite_dark").add(h.shell("helper-tights", &abdomen, &|p| over(h, p, 0.022, 0.011), 6));
    let z = torso_z(h, 0.0, chest + 0.09, -1.0);
    on_bone(b, h, "chest", |b| {
        b.mat("composite_dark").cyl(vec3(0.0, chest + 0.09, z - 0.02), vec3(0.0, chest + 0.09, z - 0.045), 0.036, 0.031, 26);
        b.mat("glow_cyan").cyl(vec3(0.0, chest + 0.09, z - 0.044), vec3(0.0, chest + 0.09, z - 0.048), 0.021, 0.02, 22);
        // Power pack and spine
        let back = torso_z(h, 0.0, chest + 0.06, 1.0);
        b.mat("composite").cube(vec3(0.0, chest + 0.08, back + 0.065), vec3(0.12, 0.13, 0.04), 0.018);
        b.mat("composite_dark").cube(vec3(0.0, chest + 0.08, back + 0.105), vec3(0.08, 0.09, 0.012), 0.006);
        b.mat("glow_cyan");
        for i in 0..3 {
            b.cube(vec3(0.0, chest + 0.13 - 0.05 * i as f32, back + 0.118), vec3(0.05, 0.005, 0.002), 0.0);
        }
        b.mat("titanium").cable(&[vec3(-shoulder.x, shoulder.y + 0.055, 0.03), vec3(-0.09, neck - 0.03, back + 0.03), vec3(0.09, neck - 0.03, back + 0.03), vec3(shoulder.x, shoulder.y + 0.055, 0.03)], 0.014, 9);
    });
    let hips_back = torso_z(h, 0.0, waist, 1.0);
    on_bone(b, h, "hips", |b| {
        let r = joint(h, "upper_leg_r");
        b.mat("titanium").cable(&[vec3(-r.x - 0.12, r.y + 0.05, 0.0), vec3(-0.12, waist + 0.03, hips_back + 0.025), vec3(0.12, waist + 0.03, hips_back + 0.025), vec3(r.x + 0.12, r.y + 0.05, 0.0)], 0.016, 9);
    });
    for (s, x) in [("l", -1.0f32), ("r", 1.0)] {
        let j = |n: &str| joint(h, &format!("{n}_{s}"));
        let side = |b: &mut B, from: Vec3, to: Vec3, out: f32, bone: &str| {
            let d = (to - from).normalize();
            let o = Vec3::X * x - d * d.x * x;
            let o = (o.normalize() + Vec3::Z * 0.25).normalize() * out;
            let (a, c) = (from + o, to + o);
            on_bone(b, h, &format!("{bone}_{s}"), |b| {
                b.mat("titanium").cyl(a, c, 0.013, 0.013, 10);
                b.mat("composite_dark").cyl(a.lerp(c, 0.2), a.lerp(c, 0.62), 0.021, 0.021, 14);
                b.mat("steel_bright").cyl(a.lerp(c, 0.6), a.lerp(c, 0.86), 0.009, 0.009, 8);
                // Joint motor
                let axis = o.normalize();
                b.mat("composite").cyl(a - axis * 0.022, a + axis * 0.026, 0.034, 0.031, 20);
                b.mat("glow_cyan").cyl(a + axis * 0.025, a + axis * 0.028, 0.012, 0.011, 14);
            });
        };
        side(b, j("upper_leg") + Vec3::Y * 0.02, j("lower_leg"), 0.118, "upper_leg");
        side(b, j("lower_leg"), j("foot") + Vec3::Y * 0.02, 0.082, "lower_leg");
        side(b, j("upper_arm"), j("lower_arm"), 0.078, "upper_arm");
        side(b, j("lower_arm"), j("hand"), 0.062, "lower_arm");
        for (bone, a, c, out) in [("upper_leg", 0.25, 0.75, 0.024), ("lower_leg", 0.12, 0.7, 0.022), ("lower_arm", 0.2, 0.8, 0.018), ("upper_arm", 0.05, 0.6, 0.02)] {
            let end = match bone { "upper_leg" => "lower_leg", "lower_leg" => "foot", "upper_arm" => "lower_arm", _ => "hand" };
            let (p, q) = (j(bone), j(end));
            let d = q - p;
            let name = format!("{bone}_{s}");
            let bones = [name.as_str(), if bone != "lower_arm" { name.as_str() } else if s == "l" { "twist_l" } else { "twist_r" }];
            let front = bone.ends_with("leg");
            let keep = keep_in(h, &bones, move |v| {
                let f = (v - p).dot(d) / d.length_squared();
                f > a && f < c && if front { v.z < p.lerp(q, f).z + 0.01 } else { (v - p.lerp(q, f)).x * x > -0.012 }
            });
            b.mat("composite").add(h.shell("helper-tights", &keep, &|p| over(h, p, out, 0.012), 4));
        }
    }
    boots(b, h, "composite_dark", 0.2, 0.016);
}

/// A shell with fewer triangles. Its corners are apart, for flat uvs, and are joined to do it.
fn lighter(m: &MeshData, target: usize) -> MeshData {
    let mut whole = MeshData::default();
    let mut known: HashMap<([i32; 3], [i32; 3]), u32> = HashMap::new();
    for &i in &m.idx {
        let (p, n) = (m.pos[i as usize], m.nrm[i as usize]);
        let at = *known.entry(((p * 20_000.0).round().as_ivec3().to_array(), (n * 50.0).round().as_ivec3().to_array())).or_insert_with(|| {
            whole.skin.push(m.skin[i as usize]);
            whole.push(p, n, Vec2::ZERO)
        });
        whole.idx.push(at);
    }
    let few = simplify(&whole, target);
    let mut out = MeshData::default();
    for t in few.idx.as_chunks::<3>().0 {
        let v = t.map(|i| i as usize);
        let c = (few.pos[v[1]] - few.pos[v[0]]).cross(few.pos[v[2]] - few.pos[v[0]]).normalize_or(Vec3::Y);
        for v in v {
            out.skin.push(few.skin[v]);
            let at = out.push(few.pos[v], few.nrm[v], crate::mb::planar_uv(few.pos[v], c));
            out.idx.push(at);
        }
    }
    out
}

fn gloves(b: &mut B, h: &Human, mat: &str, thick: f32) {
    let wrist = joint(h, "hand_r");
    let elbow = joint(h, "lower_arm_r");
    let arm = wrist - elbow;
    let hands = hand_bones();
    let bones: Vec<&str> = hands.iter().map(String::as_str).chain(["lower_arm_l", "lower_arm_r", "twist_l", "twist_r"]).collect();
    // Beyond the cuff, measured along the arm: the thumb hangs further in than the wrist.
    let keep = keep_in(h, &bones, |p| (p.with_x(p.x.abs()) - elbow).dot(arm) > 0.82 * arm.length_squared());
    // His bare hand has more detail than leather shows
    let m = lighter(&h.shell("body", &keep, &|_| thick, 1), 2800);
    b.mat(mat).add(m);
    for (s, x) in [("l", -1.0f32), ("r", 1.0)] {
        let p = joint(h, &format!("hand_{s}")).lerp(joint(h, &format!("lower_arm_{s}")), 0.14);
        let d = (joint(h, &format!("hand_{s}")) - joint(h, &format!("lower_arm_{s}"))).normalize();
        on_bone(b, h, &format!("twist_{s}"), |b| {
            b.mat(mat).pipe(p - d * 0.016, p + d * 0.014, 0.037 + thick, 0.004, 20);
            b.mat("steel_dark").cube(p + vec3(x * 0.036, 0.012, 0.0), Vec3::splat(0.007), 0.002);
        });
    }
}

fn gauntlets(b: &mut B, h: &Human) {
    gloves(b, h, "leather_dark", 0.005);
    for s in ["l", "r"] {
        let (elbow, wrist) = (joint(h, &format!("lower_arm_{s}")), joint(h, &format!("hand_{s}")));
        let hand = h.hand(s == "r");
        let d = wrist - elbow;
        let names = [format!("lower_arm_{s}"), format!("twist_{s}")];
        let bones = [names[0].as_str(), names[1].as_str()];
        let keep = keep_in(h, &bones, move |v| {
            let f = (v - elbow).dot(d) / d.length_squared();
            f > 0.3 && f < 0.93
        });
        b.mat("rust_light").vary().add(h.shell("helper-tights", &keep, &|_| 0.017, 3));
        for i in 0..4 {
            on_bone(b, h, &names[i / 2], |b| {
                b.mat("iron_raw");
                let p = elbow.lerp(wrist, 0.38 + 0.15 * i as f32) - hand.palm * (0.058 - 0.004 * i as f32);
                b.bolt(p, -hand.palm, 0.007);
            });
        }
        // Plates over the back of the hand and the knuckles
        on_bone(b, h, &format!("hand_{s}"), |b| {
            let c = hand.wrist.lerp(hand.knuckles, 0.55) - hand.palm * 0.021;
            let m = glam::Mat3A::from_cols(hand.up.into(), (-hand.palm).into(), hand.up.cross(-hand.palm).into());
            b.at(Affine3A { matrix3: m, translation: c.into() }, |b| {
                b.mat("sheet").vary().cube(Vec3::ZERO, vec3(0.038, 0.0025, 0.034), 0.002);
                b.mat("iron_raw");
                for (x, z) in [(-0.028, -0.024), (0.028, -0.024), (-0.028, 0.024), (0.028, 0.024)] {
                    b.bolt(vec3(x, 0.002, z), Vec3::Y, 0.0045);
                }
            });
            b.mat("steel_dark");
            for i in 0..4 {
                let p = hand.knuckles + hand.up * (0.03 - 0.02 * i as f32) - hand.palm * 0.014;
                b.sphere(p, Vec3::splat(0.0115), 8);
            }
        });
    }
}

fn trousers(b: &mut B, h: &Human) {
    let hips = joint(h, "hips").y;
    let ankle = joint(h, "foot_r").y;
    let bones = all(&[LEGS, &["spine", "spine_b"]]);
    // A made shirt ends at the belt of the made trousers, which are not there: these go on up into it, thin
    let hem = super::chars::made_player(false).map(|c| c.shirt.pos.iter().filter(|p| p.x.abs() < 0.15).map(|p| p.y).fold(f32::INFINITY, f32::min));
    let top = hem.map_or(hips + 0.075, |y| (y + 0.07).max(hips + 0.075));
    // And they end on the shaft of the made boots: around the foot they would come through worn boots, which are
    // only as wide as the made ones from there up
    let low = if hem.is_some() { 0.17 } else { ankle + 0.01 };
    // The belt right under that hem, where the made belt was: lower, a hand of trouser cloth shows above it
    let waist = hem.map_or(hips + 0.06, |y| (y - 0.022).max(hips + 0.06));
    let keep = keep_in(h, &bones, |p| p.y < top && p.y > low);
    let mut cloth = h.shell("helper-tights", &keep, &|p| {
        // Narrow at the bottom, boots go over it.
        let wide = smooth(0.2, 0.42, p.y);
        let tucked = smooth(waist + 0.015, waist + 0.05, p.y);
        (over(h, p, 0.01 + 0.01 * wide, 0.003 + 0.005 * wide) + folds(p, 0.008) * wide) * (1.0 - tucked) + 0.004 * tucked
    }, 3);
    tucked_in(h, &mut cloth);
    b.mat("canvas_olive").add(cloth);
    fitted(b, h, "leather_dark", waist_band(h, waist, 0.024, 0.036));
    let z = torso_z(h, 0.0, waist, -1.0);
    on_bone(b, h, if hem.is_some() { "spine" } else { "hips" }, |b| {
        b.mat("steel").cube(vec3(0.0, waist, z - 0.036), vec3(0.024, 0.024, 0.004), 0.002);
    });
    for (s, x) in [("l", -1.0f32), ("r", 1.0)] {
        let (hip, knee) = (joint(h, &format!("upper_leg_{s}")), joint(h, &format!("lower_leg_{s}")));
        on_bone(b, h, &format!("upper_leg_{s}"), |b| {
            let p = hip.lerp(knee, 0.55);
            // Flat enough for a coat over it
            let p = p.with_x(h.support(Vec3::X * x, &|v| (v.y - p.y).abs() < 0.03 && (v.z - p.z).abs() < 0.03).x + x * 0.012);
            b.mat("canvas_olive").vary().at(t(p.x, p.y, p.z) * rz(x * 3.0), |b| {
                b.cube(Vec3::ZERO, vec3(0.009, 0.075, 0.055), 0.006);
                b.cube(vec3(x * 0.002, 0.055, 0.0), vec3(0.01, 0.026, 0.058), 0.005);
            });
        });
        // A patch near the cloth's own tone: under a coat's hem only the patches show, a dark one as a hole, one
        // of tan leather as bare skin
        knee_pad(b, h, s, knee, "canvas_grey", 0.03, 0.085);
    }
}

fn leg_armor(b: &mut B, h: &Human) {
    for s in ["l", "r"] {
        let j = |n: &str| joint(h, &format!("{n}_{s}"));
        for (bone, end, a, c, out, mat) in [("upper_leg", "lower_leg", 0.2, 0.8, 0.03, "sheet"), ("lower_leg", "foot", 0.14, 0.85, 0.026, "rust_light")] {
            let (p, q) = (j(bone), j(end));
            let d = q - p;
            let name = format!("{bone}_{s}");
            let bones = [name.as_str()];
            let keep = keep_in(h, &bones, move |v| {
                let f = (v - p).dot(d) / d.length_squared();
                f > a && f < c && v.z < p.lerp(q, f).z + 0.012
            });
            b.mat(mat).vary().add(h.shell("helper-tights", &keep, &|p| over(h, p, out, 0.01), 5));
            on_bone(b, h, &name, |b| {
                for f in [a + 0.12, c - 0.12] {
                    let m = p.lerp(q, f);
                    let near = |d: Vec3| h.support(d, &|v| (v.y - m.y).abs() < 0.04 && (v.x - m.x).abs() < 0.12 && v.x * m.x > 0.0);
                    let (l, r) = (near(Vec3::NEG_X).x, near(Vec3::X).x);
                    let (f, k) = (near(Vec3::NEG_Z).z, near(Vec3::Z).z);
                    let c = vec3((l + r) * 0.5, m.y, (f + k) * 0.5);
                    let (rx, rz) = ((r - l) * 0.5 + 0.022, (k - f) * 0.5 + 0.022);
                    let mut path: Vec<Vec3> = (0..24).map(|i| {
                        let a = i as f32 / 24.0 * TAU;
                        c + vec3(a.cos() * rx, 0.0, a.sin() * rz)
                    }).collect();
                    path.push(path[0]);
                    b.mat("leather_dark").add(ribbon(&path, |_| c, 0.026, 0.005));
                    b.mat("iron_raw").bolt(c - Vec3::Z * (rz + 0.01), Vec3::NEG_Z, 0.008);
                }
            });
        }
        let knee = j("lower_leg");
        let z = h.support(Vec3::NEG_Z, &|p| p.distance(knee) < 0.09).z - 0.012;
        knee_pad(b, h, s, knee, "sheet", 0.042, 0.075);
        let mut bolt = B::new("bolt");
        bolt.mat("iron_raw").bolt(vec3(knee.x, knee.y, z - 0.031), Vec3::NEG_Z, 0.01);
        fitted(b, h, "iron_raw", bolt.finish("bolt").parts.remove(0).mesh);
    }
}

/// Bends with the knee
fn knee_pad(b: &mut B, h: &Human, s: &str, knee: Vec3, mat: &str, out: f32, tall: f32) {
    let names = [format!("lower_leg_{s}"), format!("upper_leg_{s}")];
    let bones = [names[0].as_str(), names[1].as_str()];
    let keep = keep_in(h, &bones, move |p| (p.y - knee.y).abs() < tall && p.z < knee.z - 0.012);
    b.mat(mat).vary().add(h.shell("helper-tights", &keep, &|p| over(h, p, out, out - 0.012) - (p.y - knee.y).powi(2) * 1.5, 4));
}

/// `height` of the shaft in metres, wall `thick`. Sandals are straw soles tied on over cloth that is wound around the foot.
fn boots(b: &mut B, h: &Human, mat: &str, height: f32, thick: f32) {
    let sandals = mat == "burlap";
    let bones = ["foot_l", "foot_r", "toe_l", "toe_r", "lower_leg_l", "lower_leg_r"];
    let keep = keep_in(h, &bones, move |p| p.y < height);
    // Of made boots only the shaft counts, for worn trouser legs that lie on it: the foot keeps its sole and laces
    let shaft = |p: Vec3| if made_under(h).is_some() { smooth(0.1, 0.18, p.y) } else { 1.0 };
    b.mat(mat).add(h.shell("helper-tights", &keep, &|p| if p.y < 0.02 { thick * 0.4 } else if sandals { over(h, p, thick, 0.004) + 0.0016 * (p.y * 260.0 + p.z * 90.0).sin() } else { (thick + smooth(0.07, 0.16, p.y) * 0.02).max((below(h, p) + 0.012) * shaft(p)) }, 2));
    for (s, x) in [("l", -1.0f32), ("r", 1.0)] {
        let foot = joint(h, &format!("foot_{s}"));
        let toe = joint(h, &format!("toe_{s}"));
        let side = |p: Vec3| p.x * x > 0.0 && p.y < 0.06;
        let d = (toe - foot).with_y(0.0).normalize();
        let across = vec3(-d.z, 0.0, d.x);
        // Sole outline from the foot's own
        let outline = |lo: f32, hi: f32| -> Vec<Vec2> {
            let from = h.support(-d, &side).dot(d);
            let to = h.support(d, &side).dot(d);
            let n = 9;
            let mut left = Vec::new();
            let mut right = Vec::new();
            for i in 0..=n {
                let f = lo + (hi - lo) * i as f32 / n as f32;
                let along = from + (to - from) * f;
                let near = |p: Vec3| side(p) && (p.dot(d) - along).abs() < 0.02;
                let round = (1.0 - ((f - 0.5).abs() * 2.0).powi(6) * 0.5) * 0.012;
                let (l, r) = (h.support(-across, &near).dot(across) - round, h.support(across, &near).dot(across) + round);
                let reach = along + (f - 0.5) * 0.034;
                left.push(vec2(l, reach));
                right.push(vec2(r, reach));
            }
            right.reverse();
            left.extend(right);
            left
        };
        let m = Affine3A::from_mat3_translation(glam::Mat3::from_cols(across, d, across.cross(d)), Vec3::ZERO);
        let up = across.cross(d).y;
        let solid = |b: &mut B, poly: Vec<Vec2>, y0: f32, y1: f32| {
            let area: f32 = (0..poly.len()).map(|i| poly[i].perp_dot(poly[(i + 1) % poly.len()])).sum();
            let poly = if area < 0.0 { poly.into_iter().rev().collect() } else { poly };
            b.at(m * t(0.0, 0.0, (y0 + y1) * 0.5 * up), |b| {
                b.extrude(&poly, y1 - y0, 0.003);
            });
        };
        on_bone(b, h, &format!("foot_{s}"), |b| {
            b.mat(if sandals { "straw" } else { "rubber" });
            solid(b, outline(0.0, 0.62), -0.004, if sandals { 0.012 } else { 0.022 });
            if !sandals {
                solid(b, outline(0.0, 0.3), -0.012, 0.002);
            }
        });
        on_bone(b, h, &format!("toe_{s}"), |b| {
            b.mat(if sandals { "straw" } else { "rubber" });
            solid(b, outline(0.6, 1.0), -0.004, if sandals { 0.011 } else { 0.02 });
        });
        if sandals {
            // Cords from edge to edge of the sole: over the toes, crossed over the instep, around the ankle
            let from = h.support(-d, &side).dot(d);
            let long = h.support(d, &side).dot(d) - from;
            let axis = foot.dot(across);
            let cord = |lo: f32, hi: f32, high: f32| -> Vec<Vec3> {
                (0..=14)
                    .map(|i| i as f32 / 14.0)
                    .map(|k| {
                        let (l, a) = (from + long * (lo + (hi - lo) * k), k * PI);
                        let out = across * -a.cos() + Vec3::Y * a.sin();
                        let c = d * l + across * axis + Vec3::Y * (0.012 + high * a.sin());
                        let near = |p: Vec3| p.x * x > 0.0 && (p.dot(d) - l).abs() < 0.026 && p.y < 0.13;
                        c + out * ((h.support(out, &near) - c).dot(out).max(0.0) + thick + 0.0075)
                    })
                    .collect()
            };
            on_bone(b, h, &format!("toe_{s}"), |b| {
                b.mat("leather_dark").cable(&cord(0.8, 0.77, 0.0), 0.0046, 8);
            });
            on_bone(b, h, &format!("foot_{s}"), |b| {
                b.mat("leather_dark");
                b.cable(&cord(0.64, 0.42, 0.0), 0.0046, 8);
                b.cable(&cord(0.42, 0.64, 0.0), 0.0046, 8);
            });
            on_bone(b, h, &format!("lower_leg_{s}"), |b| {
                for (y, lean) in [(0.105f32, 0.012f32), (0.117, -0.01)] {
                    let c = vec3(foot.x, y, foot.z);
                    let near = |p: Vec3| p.x * x > 0.0 && (p.y - y).abs() < 0.016;
                    let mut ring: Vec<Vec3> = (0..20).map(|i| i as f32 / 20.0 * TAU).map(|a| vec3(a.cos(), 0.0, a.sin())).map(|out| {
                        let r = (h.support(out, &near) - c).dot(out);
                        c + out * (over(h, c + out * r, thick, 0.004) + r + 0.004) + Vec3::Y * lean * out.z
                    }).collect();
                    ring.push(ring[0]);
                    b.mat("leather_dark").cable(&ring, 0.0046, 8);
                }
            });
        }
        if mat != "leather" {
            continue;
        }
        // Laces
        on_bone(b, h, &format!("foot_{s}"), |b| {
            b.mat("rope");
            for i in 0..5 {
                let c = foot.lerp(toe, 0.12 + 0.15 * i as f32);
                let near = |p: Vec3| p.x * x > 0.0 && (p - c).dot(d).abs() < 0.012 && p.y < foot.y + 0.06;
                let y = h.support(Vec3::Y, &near).y + thick + 0.002;
                let p = c.with_y(y);
                b.cable(&[p - across * 0.024 - Vec3::Y * 0.007, p + Vec3::Y * 0.001, p + across * 0.024 - Vec3::Y * 0.007], 0.0025, 5);
            }
        });
    }
}

/// Backpack on the chest bone. Returns its centre.
fn pack(b: &mut B, h: &Human, half: Vec3, mat: &str) -> Vec3 {
    let chest = joint(h, "chest").y;
    let y = chest + 0.17 - half.y;
    let back = torso_z(h, 0.0, chest + 0.1, 1.0).max(torso_z(h, 0.08, chest + 0.12, 1.0));
    let c = vec3(0.0, y, back + 0.012 + half.z);
    // Soft body from rounded rings
    let n = 28;
    let rings: Vec<Vec<Vec3>> = (0..=10)
        .map(|k| {
            let v = k as f32 / 10.0 * 2.0 - 1.0;
            let puff = (1.0 - v.abs().powi(5)).max(0.0).powf(0.4).max(0.25);
            (0..n)
                .rev()
                .map(|i| {
                    let a = i as f32 / n as f32 * TAU;
                    let e = |x: f32| x.signum() * x.abs().powf(0.45);
                    let p = c + vec3(e(a.cos()) * half.x * puff, v * half.y, e(a.sin()) * half.z * puff);
                    p + (p - c).normalize() * folds(p, 0.012)
                })
                .collect()
        })
        .collect();
    let mut m = B::new("pack");
    m.mat(mat).loft(&rings, true, true, 60.0);
    let mesh = m.finish("pack").parts.remove(0).mesh;
    on_bone(b, h, "chest", |b| {
        b.mat(mat).add_raw(mesh);
        // Lid, pocket and straps
        b.vary().cube(c + vec3(0.0, half.y * 0.86, 0.006), vec3(half.x * 1.02, half.y * 0.17, half.z * 1.08), half.z * 0.3);
        b.vary().cube(c + vec3(0.0, -half.y * 0.38, half.z * 1.05), vec3(half.x * 0.72, half.y * 0.42, half.z * 0.32), half.z * 0.16);
        b.cube(c + vec3(0.0, -half.y * 0.06, half.z * 1.12), vec3(half.x * 0.75, half.y * 0.12, half.z * 0.32), half.z * 0.1);
        for x in [-0.5f32, 0.5] {
            b.mat("leather").cube(c + vec3(x * half.x, half.y * 0.45, half.z * 1.06), vec3(0.011, half.y * 0.55, 0.004), 0.001);
            b.mat("steel").cube(c + vec3(x * half.x, half.y * 0.28, half.z * 1.1), vec3(0.015, 0.012, 0.004), 0.001);
        }
        b.mat("rope").cable(&[c + vec3(-0.03, half.y * 1.0, -half.z * 0.7), c + vec3(0.0, half.y + 0.045, -half.z * 0.7), c + vec3(0.03, half.y * 1.0, -half.z * 0.7)], 0.005, 7);
    });
    for x in [-0.1f32, 0.1] {
        fitted(b, h, "leather", shoulder_strap(h, x, -12.0, 170.0, 0.012, 0.038));
    }
    c
}

fn jetpack(b: &mut B, h: &Human) {
    let chest = joint(h, "chest").y;
    let back = torso_z(h, 0.0, chest + 0.1, 1.0);
    on_bone(b, h, "chest", |b| {
        b.mat("steel_dark");
        for x in [-0.06f32, 0.06] {
            b.cyl(vec3(x, chest - 0.2, back + 0.03), vec3(x, chest + 0.24, back + 0.03), 0.011, 0.011, 10);
        }
        for y in [-0.17f32, 0.02, 0.2] {
            b.cyl(vec3(-0.17, chest + y, back + 0.04), vec3(0.17, chest + y, back + 0.04), 0.01, 0.01, 10);
        }
        for s in [1.0f32, -1.0] {
            let c = vec3(s * 0.105, chest + 0.03, back + 0.11);
            b.mat("paint_orange").vary().at(Affine3A::from_translation(c), |b| {
                b.lathe(&[(0.0, -0.18), (0.05, -0.17), (0.072, -0.14), (0.072, 0.14), (0.052, 0.185), (0.02, 0.21), (0.0, 0.212)], 22, TAU);
                b.mat("steel_dark");
                for y in [-0.12f32, 0.02, 0.13] {
                    b.torus(vec3(0.0, y, 0.0), Vec3::Y, 0.073, 0.005, 24, 6);
                }
                // Nozzle
                b.mat("titanium").lathe(&[(0.058, -0.32), (0.05, -0.27), (0.03, -0.22), (0.034, -0.17)], 22, TAU);
                b.lathe(&[(0.028, -0.17), (0.024, -0.22), (0.045, -0.27), (0.054, -0.32), (0.058, -0.32)], 22, TAU);
                b.mat("glow_orange").cyl(vec3(0.0, -0.225, 0.0), vec3(0.0, -0.215, 0.0), 0.022, 0.022, 14);
            });
            b.mat("copper").cable(&[c + vec3(0.0, 0.2, 0.0), vec3(s * 0.05, chest + 0.29, back + 0.1), vec3(0.0, chest + 0.24, back + 0.09)], 0.007, 7);
            // Hand controls
            b.mat("steel_dark").cable(&[vec3(s * 0.17, chest - 0.17, back + 0.04), vec3(s * 0.25, chest - 0.18, back - 0.05), vec3(s * 0.25, chest - 0.17, -0.12)], 0.009, 8);
            b.mat("rubber").cyl(vec3(s * 0.25, chest - 0.17, -0.12), vec3(s * 0.25, chest - 0.165, -0.21), 0.015, 0.015, 12);
        }
        b.mat("composite_dark").cube(vec3(0.0, chest + 0.06, back + 0.09), vec3(0.028, 0.12, 0.035), 0.008);
        b.mat("glow_green").cube(vec3(0.0, chest + 0.12, back + 0.126), vec3(0.012, 0.004, 0.002), 0.0);
        b.mat("label").decal(vec3(0.0, chest + 0.03, back + 0.1262), vec3(0.018, 0.0, 0.0), vec3(0.0, 0.018, 0.0), label("danger"));
    });
    for x in [-0.1f32, 0.1] {
        fitted(b, h, "canvas_grey", shoulder_strap(h, x, -14.0, 170.0, 0.012, 0.042));
    }
    fitted(b, h, "canvas_grey", waist_band(h, joint(h, "spine").y, 0.012, 0.045));
}
