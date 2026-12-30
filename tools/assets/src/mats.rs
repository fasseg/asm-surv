//! The material library. Models name materials, only used ones reach the pak.

use std::collections::HashMap;
use std::sync::{LazyLock, RwLock};

use cooker::scene::Paint;

/// Index into the registry. Not stable between runs, the pak is sorted by name.
pub type MatId = u32;

#[derive(Clone, Debug)]
pub struct Mat {
    pub name: String,
    /// Texture keys, see `tex`.
    pub base: Option<String>,
    pub mr: Option<String>,
    pub normal: Option<String>,
    pub emissive_tex: Option<String>,
    pub tint: [f32; 3],
    pub metallic: f32,
    pub rough: f32,
    pub emissive: [f32; 3],
    pub normal_scale: f32,
    pub cutoff: f32,
    pub double: bool,
    /// `pak::FLAG_PLANT` and the like, `pak::FLAG_SKIN`
    pub plant: u32,
    /// Metres one texture repeat covers.
    pub tile: f32,
    /// Colours for dirt and worn edges, see `bake`.
    pub paint: Option<Paint>,
}

impl Default for Mat {
    fn default() -> Self {
        Self {
            name: String::new(),
            base: None,
            mr: None,
            normal: None,
            emissive_tex: None,
            tint: [1.0; 3],
            metallic: 1.0,
            rough: 1.0,
            emissive: [0.0; 3],
            normal_scale: 1.0,
            cutoff: 0.0,
            double: false,
            plant: 0,
            tile: 1.0,
            paint: None,
        }
    }
}

#[derive(Default)]
struct Registry {
    list: Vec<&'static Mat>,
    names: HashMap<String, MatId>,
}

static REGISTRY: LazyLock<RwLock<Registry>> = LazyLock::new(|| {
    let mut r = Registry::default();
    for m in library() {
        let paint = m.paint.or_else(|| paint_of(&m));
        r.add(Mat { paint, ..m });
    }
    RwLock::new(r)
});

impl Registry {
    fn add(&mut self, m: Mat) -> MatId {
        if let Some(&id) = self.names.get(&m.name) {
            return id;
        }
        let id = self.list.len() as MatId;
        self.names.insert(m.name.clone(), id);
        // Lives as long as the program.
        self.list.push(Box::leak(Box::new(m)));
        id
    }
}

impl Mat {
    pub fn get(id: MatId) -> &'static Mat {
        REGISTRY.read().expect("no panics while locked").list[id as usize]
    }

    /// Panics for unknown names: that is a typo in a model.
    pub fn by_name(name: &str) -> MatId {
        let r = REGISTRY.read().expect("no panics while locked");
        *r.names.get(name).unwrap_or_else(|| panic!("no material '{name}'"))
    }

    pub fn register(m: Mat) -> MatId {
        REGISTRY.write().expect("no panics while locked").add(m)
    }
}

/// What shows under worn edges and what gathers in corners. Stored as square roots with four bits a channel,
/// so greys need equal channels: anything between two steps turns pink or green.
fn paint_of(m: &Mat) -> Option<Paint> {
    let starts = |list: &[&str]| list.iter().any(|p| m.name.starts_with(p));
    let soot = [0.045, 0.038, 0.03];
    let paint = |edge: [f32; 3], edge_is_metal: bool, dirt: [f32; 3]| Some(Paint { edge, edge_is_metal, dirt });
    if m.cutoff > 0.0 || m.emissive != [0.0; 3] || starts(&["fur", "hide", "eye", "ore_", "crystal", "neutral", "bark", "snow", "ice", "glass", "water", "lens"]) {
        None
    } else if starts(&["paint_", "container"]) && !m.name.starts_with("paint_peel") {
        paint([0.22, 0.22, 0.22], true, [0.07, 0.042, 0.024])
    } else if starts(&["steel", "gunmetal", "titanium", "sheet", "tread", "grate"]) {
        paint([0.55, 0.55, 0.56], true, [0.06, 0.042, 0.028])
    } else if starts(&["rust", "iron_raw", "corrugated", "roofing"]) {
        paint([0.3, 0.2, 0.14], true, [0.05, 0.03, 0.018])
    } else if starts(&["copper", "brass", "gold"]) {
        paint([0.85, 0.6, 0.35], true, [0.06, 0.075, 0.05])
    } else if starts(&["wood_handle"]) {
        paint([0.3, 0.19, 0.1], false, soot)
    } else if starts(&["wood", "planks", "plywood", "osb"]) {
        paint([0.36, 0.3, 0.22], false, [0.04, 0.034, 0.024])
    } else if starts(&["concrete", "rubble", "asphalt", "stonework", "salt"]) {
        paint([0.36, 0.36, 0.36], false, [0.062, 0.062, 0.042])
    } else if starts(&["brick", "roof_tiles"]) {
        paint([0.34, 0.17, 0.11], false, [0.06, 0.055, 0.04])
    } else if starts(&["plaster", "tiles", "ceramic", "wall_", "lino"]) {
        paint([0.36, 0.33, 0.29], false, [0.085, 0.07, 0.045])
    } else if starts(&["composite", "plastic", "rubber"]) {
        paint([0.44, 0.44, 0.44], false, [0.075, 0.066, 0.052])
    } else {
        paint([0.3, 0.27, 0.22], false, soot)
    }
}

/// Poly Haven surface: base colour, roughness/metal and normal map. `ops` recolours the base.
fn ph(name: &str, id: &str, ops: &str, tile: f32, tint: [f32; 3], rough: f32) -> Mat {
    // Cloth and bark are evenly rough, their maps would only cost memory.
    let even = ["bark", "linen", "suede", "fleece", "caban"].iter().any(|k| id.contains(k));
    Mat {
        name: name.into(),
        base: Some(format!("ph:{id}:diff{ops}")),
        mr: (!even).then(|| format!("ph:{id}:arm")),
        metallic: if even { 0.0 } else { 1.0 },
        normal: Some(format!("ph:{id}:nor")),
        tile,
        tint,
        rough: if even { rough * 0.9 } else { rough },
        ..Mat::default()
    }
}

/// Flat colour with the shared fine-scratch detail maps.
fn plain(name: &str, tint: [f32; 3], metallic: f32, rough: f32) -> Mat {
    Mat {
        name: name.into(),
        base: Some("gen:grime:base".into()),
        mr: Some("gen:scratch:mr".into()),
        normal: Some("gen:scratch:nor".into()),
        tile: 0.5,
        tint,
        metallic,
        rough,
        normal_scale: 0.5,
        ..Mat::default()
    }
}

fn glow(name: &str, color: [f32; 3], strength: f32) -> Mat {
    Mat {
        name: name.into(),
        tint: color.map(|c| c * 0.3 + 0.02),
        emissive: color.map(|c| c * strength),
        metallic: 0.0,
        rough: 0.4,
        ..Mat::default()
    }
}

fn cutout(name: &str, tex: &str, tint: [f32; 3], rough: f32) -> Mat {
    Mat {
        name: name.into(),
        base: Some(format!("gen:{tex}:base")),
        normal: Some(format!("gen:{tex}:nor")),
        tint,
        metallic: 0.0,
        rough,
        cutoff: 0.4,
        double: true,
        ..Mat::default()
    }
}

/// Neutral texture (mean 0.5 in linear light) for tinting.
const GREY: &str = "#d100#m.5,.5,.5";

fn library() -> Vec<Mat> {
    let w = [1.0; 3];
    vec![
        // wood
        ph("wood", "rough_wood", "", 0.8, [1.45, 1.4, 1.32], 1.0),
        ph("wood_fresh", "rough_wood", "#d30#m.34,.22,.12", 0.8, w, 1.0),
        ph("wood_dark", "rough_wood", "", 0.8, [0.72, 0.65, 0.58], 1.0),
        ph("wood_handle", "fine_grained_wood", "#m.2,.105,.05", 0.4, w, 0.8),
        ph("wood_white", "rough_wood", "#d80#m.45,.42,.36", 0.8, w, 1.0),
        ph("planks", "weathered_planks", "", 2.0, [1.5, 1.45, 1.4], 1.0),
        ph("planks_floor", "weathered_planks", "", 1.8, [1.1, 0.95, 0.82], 1.0),
        ph("plywood", "plywood", "", 1.0, w, 1.0),
        ph("osb", "oriented_strand_board", "", 2.0, [0.75, 0.7, 0.65], 1.0),
        // metal
        ph("rust", "rusty_metal_04", "", 1.6, w, 1.0),
        ph("rust_dark", "rusty_metal_04", "", 1.6, [0.5, 0.45, 0.42], 1.0),
        ph("rust_light", "rusty_metal_04", "#d50#m.3,.24,.18", 1.4, w, 1.0),
        ph("sheet", "rusty_metal_04", "#d50#m.3,.24,.18", 1.6, [0.85, 0.9, 1.0], 0.9),
        ph("corrugated", "worn_corrugated_iron", "", 1.4, w, 1.0),
        ph("grate", "metal_grate_rusty", "#d30", 0.5, [0.6, 0.6, 0.62], 1.0),
        ph("tread", "metal_plate", "#d80#m.14,.13,.12", 0.6, w, 1.0),
        ph("paint_blue", "green_metal_rust", "#p.045,.11,.19#r14", 2.2, w, 1.0),
        ph("paint_green", "green_metal_rust", "#p.06,.12,.075#r14", 2.2, w, 1.0),
        ph("paint_olive", "green_metal_rust", "#p.10,.105,.06#r14", 2.2, w, 1.0),
        ph("paint_red", "green_metal_rust", "#p.32,.05,.035#r14", 2.2, w, 1.0),
        ph("paint_yellow", "green_metal_rust", "#p.55,.32,.05#r14", 2.2, w, 1.0),
        ph("paint_orange", "green_metal_rust", "#p.5,.17,.04#r14", 2.2, w, 1.0),
        ph("paint_white", "green_metal_rust", "#p.6,.6,.57#r14", 2.2, w, 1.0),
        ph("paint_car_blue", "green_metal_rust", "#p.07,.115,.16#r14", 2.2, w, 1.0),
        ph("paint_car_red", "green_metal_rust", "#p.2,.055,.04#r14", 2.2, w, 1.0),
        ph("paint_bus", "green_metal_rust", "#p.43,.29,.09#r14", 2.2, w, 1.0),
        ph("paint_cream", "green_metal_rust", "#p.42,.38,.29#r14", 2.2, w, 1.0),
        ph("paint_grey", "green_metal_rust", "#p.22,.23,.24#r14", 2.2, w, 1.0),
        ph("paint_black", "green_metal_rust", "#p.035,.036,.04#r14", 2.2, w, 0.9),
        ph("container", "container_side", "#d60#m.3,.1,.06", 1.8, w, 1.0),
        plain("steel", [0.42, 0.43, 0.45], 1.0, 0.55),
        plain("steel_dark", [0.13, 0.135, 0.145], 1.0, 0.6),
        plain("steel_bright", [0.62, 0.63, 0.65], 1.0, 0.35),
        plain("gunmetal", [0.075, 0.078, 0.085], 1.0, 0.5),
        plain("titanium", [0.34, 0.33, 0.32], 1.0, 0.45),
        plain("copper", [0.62, 0.23, 0.105], 1.0, 0.45),
        plain("brass", [0.66, 0.48, 0.2], 1.0, 0.42),
        plain("gold", [0.95, 0.68, 0.25], 1.0, 0.35),
        plain("iron_raw", [0.22, 0.2, 0.19], 1.0, 0.9),
        // masonry
        ph("concrete", "concrete_wall_008", "#d85#m.3,.295,.28", 2.0, w, 1.0),
        ph("concrete_dark", "concrete_wall_008", "#d85#m.3,.295,.28", 2.4, [0.5, 0.49, 0.47], 1.0),
        ph("concrete_moss", "worn_mossy_plasterwall", "#d60", 3.0, [0.42, 0.42, 0.38], 1.0),
        ph("concrete_worn", "concrete_wall_008", "#d85#m.3,.295,.28", 2.0, [0.84, 0.83, 0.79], 1.0),
        ph("concrete_old", "concrete_wall_008", "#d85#m.3,.295,.28", 2.6, [0.62, 0.6, 0.55], 1.0),
        ph("concrete_floor", "concrete_floor_worn_001", "#d20", 2.5, [1.6, 1.58, 1.52], 1.0),
        ph("concrete_cracked", "concrete_wall_008", "#d85#m.3,.295,.28", 2.0, [0.8, 0.79, 0.76], 1.0),
        ph("rubble", "concrete_debris", "#d55", 1.6, [0.5, 0.48, 0.45], 1.0),
        ph("brick", "red_brick_03", "#d25", 1.6, [0.85, 0.8, 0.78], 1.0),
        ph("brick_old", "broken_brick_wall", "#d45", 1.8, [0.66, 0.6, 0.57], 1.0),
        ph("plaster", "damaged_plaster", "#d50", 3.4, w, 1.0),
        ph("plaster_brick", "plastered_wall_04", "#d60", 2.4, [1.1, 1.05, 0.95], 1.0),
        ph("plaster_moss", "worn_mossy_plasterwall", "#d30", 3.0, [1.25, 1.2, 1.1], 1.0),
        ph("paint_peel", "peeling_painted_wall", "#d70#m.24,.3,.27", 2.4, w, 1.0),
        ph("paint_peel_warm", "peeling_painted_wall", "#d60#m.42,.36,.25", 2.4, w, 1.0),
        ph("brick_factory", "factory_brick", "#d20", 1.7, [0.8, 0.74, 0.7], 1.0),
        ph("roof_tiles", "clay_roof_tiles_02", "#d55", 2.6, [0.62, 0.58, 0.55], 1.0),
        ph("lino", "old_linoleum_flooring_01", "#d55", 1.6, [0.55, 0.53, 0.48], 1.0),
        ph("moss", "concrete_moss", "#d45", 1.6, [0.62, 0.62, 0.6], 1.0),
        ph("tiles", "dirty_tiles", "#d60#m.3,.3,.27", 1.5, w, 0.8),
        ph("asphalt", "concrete_floor_worn_001", "#d20", 3.0, [0.42, 0.42, 0.43], 1.0),
        ph("stonework", "rock_wall_08", "", 1.4, w, 1.0),
        // cloth, leather, plastics
        ph("denim", "caban", "#d100#m.05,.075,.12", 0.35, w, 1.0),
        ph("burlap", "rough_linen", "#d100#m.42,.37,.28", 0.45, [0.72, 0.62, 0.48], 1.0),
        ph("woven_fiber", "rough_linen", "#d100#m.36,.31,.18", 0.35, [0.62, 0.55, 0.4], 1.0),
        ph("linen", "rough_linen", "#d100#m.42,.37,.28", 0.3, w, 1.0),
        ph("linen_red", "rough_linen", "#d100#m.3,.04,.03", 0.3, w, 1.0),
        ph("cotton_worn", "rough_linen", "#d100#m.082,.088,.096", 0.22, w, 1.0),
        // Coloured by the instance: shirts
        ph("cotton_plain", "rough_linen", "#d100#m.5,.5,.5", 0.22, w, 1.0),
        ph("brick_clay", "rock_boulder_dry", "#d90#m.3,.105,.06", 0.8, w, 1.0),
        ph("burlap_tar", "rough_linen", "#d100#m.05,.038,.026", 0.3, w, 0.85),
        ph("stone_knapped", "rock_boulder_dry", "#d70#m.13,.125,.12", 0.5, w, 0.7),
        ph("canvas_olive", "rough_linen", "#d100#m.085,.09,.05", 0.3, w, 1.0),
        ph("canvas_tan", "rough_linen", "#d100#m.27,.2,.12", 0.3, w, 1.0),
        ph("canvas_grey", "rough_linen", "#d100#m.11,.11,.115", 0.3, w, 1.0),
        ph("wool_grey", "knitted_fleece", "#d100#m.13,.125,.12", 0.3, w, 1.0),
        ph("leather", "brown_leather", "#m.12,.055,.025", 0.4, w, 1.0),
        ph("leather_dark", "brown_leather", "#d60#m.035,.026,.02", 0.4, w, 0.9),
        ph("leather_tan", "brown_leather", "#d20#m.3,.17,.085", 0.4, w, 1.0),
        ph("neoprene", "scuba_suede", "#d100#m.022,.023,.025", 0.3, w, 1.0),
        ph("hazmat", "scuba_suede", "#d100#m.62,.42,.05", 0.3, w, 0.65),
        plain("rubber", [0.036, 0.036, 0.037], 0.0, 0.85),
        plain("plastic_black", [0.03, 0.031, 0.034], 0.0, 0.5),
        plain("plastic_grey", [0.2, 0.205, 0.21], 0.0, 0.5),
        plain("plastic_white", [0.6, 0.6, 0.58], 0.0, 0.45),
        plain("vane", [0.2, 0.035, 0.025], 0.0, 0.6),
        plain("plastic_red", [0.4, 0.03, 0.02], 0.0, 0.45),
        plain("plastic_blue", [0.035, 0.12, 0.32], 0.0, 0.4),
        plain("plastic_blue_worn", [0.07, 0.125, 0.185], 0.0, 0.62), // water pipes
        plain("plastic_yellow", [0.62, 0.4, 0.03], 0.0, 0.45),
        plain("decal_yellow", [0.62, 0.4, 0.03], 0.0, 0.45),
        plain("plastic_olive", [0.09, 0.1, 0.055], 0.0, 0.6),
        plain("plastic_tan", [0.33, 0.25, 0.16], 0.0, 0.6),
        plain("composite", [0.3, 0.32, 0.34], 0.15, 0.42),
        plain("composite_dark", [0.055, 0.06, 0.068], 0.2, 0.45),
        plain("composite_white", [0.62, 0.64, 0.65], 0.05, 0.4),
        plain("ceramic", [0.66, 0.65, 0.62], 0.0, 0.25),
        plain("glass_dusty", [0.085, 0.085, 0.078], 0.0, 0.26),
        plain("glass", [0.05, 0.065, 0.07], 0.0, 0.08),
        plain("glass_green", [0.03, 0.12, 0.06], 0.0, 0.1),
        plain("glass_amber", [0.22, 0.09, 0.015], 0.0, 0.1),
        plain("lens", [0.02, 0.03, 0.06], 0.3, 0.05),
        plain("rope", [0.3, 0.22, 0.12], 0.0, 0.95),
        plain("bone", [0.6, 0.53, 0.4], 0.0, 0.7),
        plain("flesh", [0.32, 0.06, 0.045], 0.0, 0.5),
        plain("boil", [0.2, 0.1, 0.075], 0.0, 0.35),
        plain("fat", [0.6, 0.46, 0.36], 0.0, 0.5),
        ph("meat_raw", "brown_leather", "#s512#m.13,.02,.017", 0.22, w, 0.75),
        plain("fat_cooked", [0.36, 0.2, 0.075], 0.0, 0.4),
        plain("kelp_leaf", [0.085, 0.08, 0.018], 0.0, 0.3),
        plain("herb_leaf", [0.3, 0.035, 0.03], 0.0, 0.5),
        plain("meat_cooked", [0.19, 0.085, 0.035], 0.0, 0.45),
        plain("meat_crust", [0.05, 0.022, 0.012], 0.0, 0.5),
        plain("jerky", [0.13, 0.035, 0.02], 0.0, 0.6),
        plain("egg_white", [0.72, 0.7, 0.62], 0.0, 0.35),
        plain("yolk", [0.75, 0.33, 0.02], 0.0, 0.25),
        plain("carrot", [0.55, 0.17, 0.02], 0.0, 0.5),
        plain("stew", [0.2, 0.075, 0.02], 0.0, 0.2),
        plain("tea", [0.2, 0.035, 0.01], 0.0, 0.08),
        plain("resin", [0.5, 0.2, 0.02], 0.0, 0.12),
        plain("poultice", [0.1, 0.17, 0.05], 0.0, 0.7),
        plain("leaf_green", [0.09, 0.19, 0.05], 0.0, 0.55),
        plain("sulfur", [0.7, 0.58, 0.05], 0.0, 0.85),
        plain("salt_white", [0.78, 0.77, 0.74], 0.0, 0.7),
        plain("saltpeter", [0.5, 0.47, 0.4], 0.0, 0.8),
        plain("sand_pale", [0.55, 0.4, 0.22], 0.0, 0.95),
        plain("silicon", [0.12, 0.13, 0.2], 1.0, 0.12),
        plain("aluminium", [0.72, 0.73, 0.75], 1.0, 0.42),
        plain("water_clear", [0.22, 0.45, 0.58], 0.0, 0.06),
        plain("water_dirty", [0.12, 0.078, 0.03], 0.0, 0.1),
        plain("water_mud", [0.05, 0.03, 0.014], 0.0, 0.3),
        plain("paper", [0.62, 0.56, 0.42], 0.0, 0.9),
        plain("water", [0.02, 0.045, 0.045], 0.0, 0.05),
        // light sources
        glow("glow_cyan", [0.15, 0.8, 1.0], 2.7),
        glow("glow_blue", [0.15, 0.35, 1.0], 2.7),
        glow("glow_green", [0.2, 1.0, 0.3], 1.8),
        glow("glow_red", [1.0, 0.08, 0.04], 2.2),
        glow("glow_orange", [1.0, 0.38, 0.06], 2.7),
        glow("glow_white", [1.0, 0.93, 0.8], 3.1),
        glow("glow_purple", [0.6, 0.2, 1.0], 2.7),
        glow("ember", [1.0, 0.22, 0.03], 2.2),
        // atlases
        Mat {
            name: "screen".into(),
            base: Some("gen:screen:base".into()),
            emissive_tex: Some("gen:screen:base".into()),
            tint: [0.15; 3],
            emissive: [2.5; 3],
            metallic: 0.0,
            rough: 0.25,
            ..Mat::default()
        },
        Mat {
            name: "label".into(),
            base: Some("gen:label:base".into()),
            metallic: 0.0,
            rough: 0.6,
            cutoff: 0.5,
            ..Mat::default()
        },
        Mat {
            name: "solar".into(),
            base: Some("gen:solar:base".into()),
            metallic: 0.3,
            rough: 0.18,
            ..Mat::default()
        },
        // nature
        ph("bark_pine", "pine_bark", "#d30", 1.0, w, 1.0),
        ph("bark_dead", "bark_willow", "#d60#m.2,.175,.145", 1.0, w, 1.0),
        ph("bark_burnt", "bark_willow", "#d80#m.04,.037,.035", 0.8, w, 0.9),
        ph("bark_mangrove", "bark_willow", "#d30#m.1,.085,.06", 1.0, w, 1.0),
        ph("bark_palm", "palm_bark", "#d30#m.17,.13,.09", 1.0, w, 1.0),
        ph("rock", "rock_boulder_dry", "#d40", 1.8, [0.8, 0.8, 0.8], 1.0),
        ph("rock_pale", "rock_boulder_dry", "#d50#m.34,.325,.295", 0.5, w, 1.0),
        ph("rock_chalk", "rock_boulder_dry", "#d90#m.6,.58,.52", 0.6, w, 1.0),
        ph("branch_dry", "bark_willow", "#d70#m.36,.29,.2", 0.5, w, 1.0),
        ph("rock_dark", "rock_boulder_dry", "#d100#m.07,.07,.072", 1.6, w, 1.0),
        ph("rock_brown", "rock_face_03", "#d30", 1.8, w, 1.0),
        ph("rock_red", "rock_face_03", "#m.26,.11,.055", 1.6, w, 1.0),
        // Caves, in the pictures the ground has already: bedded rock, bedding planes from above and below, scree
        ph("cave_rock", "cliff_side", "#d55#m.25,.185,.13", 6.0, w, 1.0),
        ph("cave_bed", "marble_cliff_06", "#d70#m.2,.195,.185", 8.0, [1.12, 0.87, 0.64], 1.0),
        ph("cave_floor", "rocks_ground_01", "#d20#m.21,.195,.17", 2.4, [1.0, 0.82, 0.65], 1.0),
        ph("cave_stone", "rock_boulder_dry", "#d50#m.34,.325,.295", 0.9, [0.72, 0.56, 0.42], 1.0),
        ph("cave_drip", "rock_boulder_dry", "#d50#m.34,.325,.295", 0.8, [0.86, 0.7, 0.52], 0.75),
        Mat { tint: [0.35, 0.5, 0.42], rough: 0.6, ..glow("cave_glow", [0.14, 0.62, 0.36], 0.09) },
        ph("clay", "mud_cracked_dry_riverbed_002", "#m.3,.15,.085", 1.5, w, 1.0),
        ph("soil", "brown_mud_03", "", 1.4, [0.7, 0.62, 0.55], 1.0),
        ph("snow", "snow_02", "", 2.0, [1.1, 1.1, 1.1], 1.0),
        ph("salt", "rock_boulder_dry", "#d90#m.62,.58,.54", 1.2, w, 0.8),
        Mat {
            name: "ice".into(),
            base: Some("gen:ice:base".into()),
            normal: Some("gen:ice:nor".into()),
            metallic: 0.0,
            rough: 0.24,
            tile: 1.6,
            ..Mat::default()
        },
        plain("crystal", [0.62, 0.62, 0.66], 0.0, 0.08),
        plain("crystal_pink", [0.55, 0.33, 0.42], 0.0, 0.12),
        // Plates of his made exosuit, see `wear::exo::coloured`
        plain("composite_exo", [0.403, 0.411, 0.417], 0.03, 0.44),
        plain("ore_coal", [0.012, 0.012, 0.013], 0.0, 0.3),
        plain("ore_iron", [0.36, 0.13, 0.055], 0.35, 0.55),
        plain("ore_copper", [0.08, 0.32, 0.24], 0.1, 0.55),
        plain("ore_titanium", [0.3, 0.32, 0.36], 1.0, 0.35),
        plain("ore_uranium", [0.2, 0.3, 0.05], 0.0, 0.4),
        Mat {
            name: "cactus".into(),
            base: Some("gen:cactus:base".into()),
            normal: Some("gen:cactus:nor".into()),
            metallic: 0.0,
            rough: 0.72,
            tile: 0.9,
            ..Mat::default()
        },
        plain("aloe", [0.06, 0.125, 0.05], 0.0, 0.55),
        plain("mushroom", [0.35, 0.2, 0.11], 0.0, 0.6),
        plain("mushroom_stem", [0.55, 0.48, 0.38], 0.0, 0.8),
        plain("berry", [0.18, 0.01, 0.03], 0.0, 0.25),
        plain("flower_blue", [0.12, 0.2, 0.55], 0.0, 0.7),
        plain("flower_red", [0.5, 0.05, 0.12], 0.0, 0.7),
        plain("feather", [0.17, 0.15, 0.13], 0.0, 0.7),
        plain("egg", [0.55, 0.5, 0.4], 0.0, 0.5),
        plain("flint", [0.05, 0.052, 0.056], 0.0, 0.32),
        plain("seed_red", [0.42, 0.03, 0.02], 0.0, 0.5),
        plain("straw", [0.38, 0.28, 0.13], 0.0, 0.9),
        cutout("needles", "needles", w, 0.75),
        cutout("needles_dry", "needles", [1.8, 0.95, 0.5], 0.85),
        cutout("leaves", "leaves", w, 0.65),
        cutout("leaves_dry", "leaves", [1.25, 0.8, 0.55], 0.85),
        cutout("frond", "frond", w, 0.6),
        cutout("frond_dry", "frond", [1.45, 0.98, 0.85], 0.9),
        plain("frond_stalk", [0.16, 0.16, 0.065], 0.0, 0.6),
        cutout("reed", "reed", w, 0.8),
        cutout("kelp", "kelp", w, 0.3),
        cutout("twigs", "twigs", w, 0.9),
        cutout("chainlink", "chainlink", w, 0.5),
        Mat {
            name: "fur_grey".into(),
            base: Some("gen:fur:base".into()),
            normal: Some("gen:fur:nor".into()),
            tint: [0.24, 0.215, 0.19],
            metallic: 0.0,
            rough: 0.9,
            tile: 0.45,
            ..Mat::default()
        },
        Mat { name: "fur_brown".into(), tint: [0.2, 0.115, 0.06], ..fur() },
        Mat { name: "fur_dark".into(), tint: [0.09, 0.07, 0.055], ..fur() },
        Mat { name: "fur_deer".into(), tint: [0.3, 0.19, 0.11], ..fur() },
        Mat { name: "fur_light".into(), tint: [0.4, 0.35, 0.29], ..fur() },
        Mat {
            name: "hide".into(),
            base: Some("gen:hide:base".into()),
            normal: Some("gen:hide:nor".into()),
            tint: [1.0; 3],
            metallic: 0.0,
            rough: 0.45,
            tile: 0.8,
            ..Mat::default()
        },
        Mat { name: "hide_belly".into(), tint: [1.5, 1.3, 1.1], ..hide() },
        plain("eye_dark", [0.01, 0.008, 0.007], 0.0, 0.08),
        plain("eye_amber", [0.5, 0.25, 0.03], 0.0, 0.1),
        plain("nose", [0.012, 0.011, 0.011], 0.0, 0.35),
        plain("hoof", [0.05, 0.04, 0.032], 0.0, 0.5),
        plain("tooth", [0.6, 0.54, 0.42], 0.0, 0.35),
        plain("antler", [0.24, 0.17, 0.11], 0.0, 0.6),
        plain("horn", [0.07, 0.05, 0.035], 0.0, 0.4),
        plain("tongue", [0.4, 0.1, 0.1], 0.0, 0.4),
    ]
    .into_iter()
    .chain([
        Mat { tile: 2.4, ..plain("wall_white", [0.62, 0.64, 0.65], 0.0, 0.5) },
        Mat { tile: 2.4, ..plain("wall_grey", [0.3, 0.32, 0.34], 0.0, 0.5) },
        ph("neutral_cloth", "rough_linen", GREY, 0.3, w, 1.0),
        ph("roofing", "worn_corrugated_iron", "", 1.6, [0.85, 0.8, 0.75], 1.0),
        ph("rust_corrugated", "rusty_corrugated_iron", "#d30", 2.0, [0.9, 0.9, 0.9], 1.0),
    ])
    .collect()
}

fn fur() -> Mat {
    Mat {
        base: Some("gen:fur:base".into()),
        normal: Some("gen:fur:nor".into()),
        metallic: 0.0,
        rough: 0.9,
        tile: 0.45,
        ..Mat::default()
    }
}

fn hide() -> Mat {
    Mat {
        base: Some("gen:hide:base".into()),
        normal: Some("gen:hide:nor".into()),
        metallic: 0.0,
        rough: 0.45,
        tile: 0.8,
        ..Mat::default()
    }
}
