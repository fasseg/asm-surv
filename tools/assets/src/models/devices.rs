//! Stations, machines, power, water, furniture. Fronts face +z, things on walls face -z.

use std::f32::consts::{PI, TAU};

use glam::{Affine3A, Vec2, Vec3, vec2, vec3};

use super::items::log;
use super::nature::{crag, mound};
use super::structures::hazard_strip;
use super::weapons::gear;
use crate::made::has as made;
use crate::mb::{B, rx, ry, rz, spline, t};
use crate::noise::fbm;
use crate::texgen::{label, screen};

pub fn build(b: &mut B, name: &str) -> bool {
    match name {
        "campfire" => campfire(b),
        "campfire_old" => {
            b.scan_fit("stone_fire_pit", &[], 1500, ry(0.0), vec3(0.0, 0.09, 0.0), vec3(0.46, 0.11, 0.46));
            for i in 0..5 {
                let a = i as f32 * 1.3;
                let d = vec3(a.cos(), 0.0, a.sin());
                log(b, d * 0.24 + Vec3::Y * 0.1, d * -0.08 + Vec3::Y * 0.13, 0.026, "bark_burnt");
            }
        }
        "workbench" if made("workbench") => {
            b.scan_fit("workbench", &[], 10000, ry(0.0), vec3(0.0, 0.5, 0.0), vec3(0.9, 0.5, 0.45));
        }
        "workbench" => workbench(b),
        "workbench_metal" if made("workbench_metal") => workbench_metal_made(b),
        "workbench_metal" => workbench_metal(b),
        "kiln" if made("kiln") => kiln_made(b),
        "kiln" => kiln(b),
        "forge" if made("forge") => forge_made(b),
        "forge" => forge(b),
        "tannery_rack" if made("tannery_rack") => {
            b.scan_fit("tannery_rack", &[], 9500, ry(0.0), vec3(0.0, 0.89, 0.0), vec3(0.9, 0.91, 0.32));
        }
        "tannery_rack" => tannery(b),
        "loom" if made("loom") => {
            b.scan_fit("loom", &[], 10000, ry(0.0), vec3(0.0, 0.8, 0.0), vec3(0.7, 0.8, 0.52));
        }
        "loom" => loom(b),
        "crusher" if made("crusher") => crusher_made(b),
        "crusher" => crusher(b),
        "arc_furnace" if made("arc_furnace") => arc_furnace_made(b),
        "arc_furnace" => arc_furnace(b),
        "machine_shop" if made("machine_shop") => {
            b.scan_fit("machine_shop", &[], 9000, ry(0.0), vec3(-0.01, 0.62, 0.0), vec3(1.19, 0.62, 0.44));
            b.scan_in("drill_press_01", &[], 4500, ry(0.0), vec3(0.82, 1.2, -0.06), vec3(0.32, 0.42, 0.36));
            sign(b, t(-0.795, 0.93, 0.2565) * rx(-15.0), 0.08, 0.04, "danger");
            b.mat("glow_green").cube(vec3(-0.84, 1.1, 0.211), vec3(0.012, 0.012, 0.006), 0.002);
            b.mat("glow_red").cube(vec3(-0.79, 1.1, 0.211), vec3(0.012, 0.012, 0.006), 0.002);
            // Lamp on a rail behind the lathe
            b.mat("paint_grey").bx([-1.15, 1.24, -0.4], [1.1, 1.32, -0.34], 0.006);
            b.bx([-1.12, 0.78, -0.4], [-1.06, 1.3, -0.35], 0.004).bx([1.02, 0.78, -0.4], [1.08, 1.3, -0.35], 0.004);
            b.at(t(-0.3, 1.3, -0.3) * rx(20.0), |b| {
                b.mat("steel_dark").bx([-0.35, 0.0, -0.05], [0.35, 0.05, 0.05], 0.01);
                b.mat("glow_white").bx([-0.33, -0.006, -0.03], [0.33, 0.0, 0.03], 0.0);
            });
        }
        "machine_shop" => machine_shop(b),
        "chem_lab" if made("chem_lab") => {
            b.scan_fit("chem_lab", &[], 6500, ry(0.0), vec3(0.0, 0.8, 0.0), vec3(1.0, 0.8, 0.48));
            b.scan_in("chemistry_set", &[], 5200, ry(0.0), vec3(0.12, 1.095, 0.12), vec3(0.62, 0.24, 0.3));
            b.at(t(0.0, 1.325, 0.0), |b| glassware(b, -0.86, 0.86, -0.31, 15));
            b.at(t(0.0, 0.854, 0.0), |b| glassware(b, -0.5, 0.86, -0.34, 9));
            sign(b, t(-0.41, 0.58, 0.4145), 0.07, 0.07, "biohazard");
            sign(b, t(0.41, 0.58, 0.4145), 0.07, 0.07, "radiation");
        }
        "chem_lab" => chem_lab(b),
        "electronics_bench" if made("electronics_bench") => electronics_bench_made(b),
        "electronics_bench" => electronics_bench(b),
        "fabricator" if made("fabricator") => fabricator_made(b),
        "fabricator" => fabricator(b),
        "assembler" => assembler(b),
        "research_table" => research_table(b),
        "research_terminal" if made("research_terminal") => research_terminal_made(b),
        "research_terminal" => research_terminal(b),
        "desk" => {
            b.scan_fit("metal_office_desk", &[], 2600, ry(0.0), vec3(0.0, 0.4, 0.0), vec3(0.8, 0.4, 0.4));
            b.at(t(-0.2, 0.803, 0.05) * ry(6.0) * rx(-90.0), |b| {
                b.mat("label").decal(Vec3::ZERO, vec3(0.24, 0.0, 0.0), vec3(0.0, 0.18, 0.0), label("blueprint"));
            });
            desk_lamp(b, t(0.6, 0.8, -0.22) * ry(-140.0));
            papers(b, vec3(0.32, 0.803, 0.1), 4);
            b.scan_in("classic_laptop", &["=classic_laptop", "=classic_laptop_screen"], 1600, ry(-9.0), vec3(-0.48, 0.92, -0.06), vec3(0.18, 0.12, 0.19));
        }
        "console_panel" if made("console_panel") => {
            b.scan_fit("console_panel", &[], 9000, ry(0.0), vec3(0.0, 0.605, 0.01), vec3(0.79, 0.605, 0.38));
            for (x, y, w, h, page) in [(-0.47f32, 0.985f32, 0.154f32, 0.09f32, 5usize), (-0.054, 1.0, 0.161, 0.092, 1)] {
                b.at(t(x, y, 0.166 - 0.274 * y) * rx(-15.3), |b| {
                    b.mat("screen").decal(Vec3::ZERO, vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), screen(page));
                });
            }
            for (x, m) in [(0.27f32, "glow_green"), (0.4, "glow_green"), (0.53, "glow_red")] {
                b.mat(m).at(t(x, 0.86, 0.161 - 0.274 * 0.86) * rx(-15.3), |b| {
                    b.cube(Vec3::ZERO, vec3(0.011, 0.011, 0.007), 0.002);
                });
            }
            sign(b, t(-0.4, 0.46, 0.199), 0.12, 0.06, "danger");
        }
        "console_panel" => console_panel(b),
        "server_rack" if made("server_rack") => server_rack_made(b),
        "server_rack" => server_rack(b),
        "vending_machine" if made("vending_machine") => {
            b.scan_fit("vending_machine", &[], 8000, ry(0.0), vec3(0.0, 0.95, 0.0), vec3(0.45, 0.95, 0.4));
            b.mat("glow_red").cube(vec3(0.34, 0.93, 0.371), vec3(0.008, 0.005, 0.003), 0.0);
            // What the looters left
            for (x, y, z, a) in [(0.25f32, 0.035f32, 0.52f32, 20.0f32), (-0.1, 0.035, 0.52, 75.0), (-0.22, 0.712, 0.22, 8.0), (-0.05, 1.13, 0.18, 100.0)] {
                b.mat("plastic_red").at(t(x, y, z) * ry(a), |b| {
                    b.cyl(Vec3::X * -0.06, Vec3::X * 0.06, 0.032, 0.032, 14);
                });
            }
        }
        "vending_machine" => vending_machine(b),
        "hospital_bed" => hospital_bed(b),
        "solar_panel" => solar_panel(b),
        "wind_turbine" => wind_turbine(b),
        "generator" => {
            b.scan_in("portable_generator", &[], 5200, ry(0.0), vec3(0.0, 0.56, 0.0), vec3(0.68, 0.5, 0.45));
            b.mat("planks").bx([-0.66, 0.0, -0.42], [0.66, 0.06, -0.14], 0.01).bx([-0.66, 0.0, 0.14], [0.66, 0.06, 0.42], 0.01);
        }
        "reactor" if made("reactor") => reactor_made(b),
        "reactor" => reactor(b),
        "battery" if made("battery") => battery_made(b),
        "battery" => battery(b),
        "battery_large" if made("battery_large") => battery_large_made(b),
        "battery_large" => battery_large(b),
        "lamp_oil" => lamp_oil(b),
        "lamp_wall" if made("lamp_wall") => {
            b.at(t(0.0, 0.1, 0.0) * ry(180.0), |b| {
                b.scan_fit("lamp_wall", &[], 2700, rz(90.0), vec3(0.0, 0.0, -0.021), vec3(0.15, 0.1, 0.079));
                // The lit glass lies over the made one, behind the bars
                b.mat("glow_white").loft(&[(-0.012f32, 1.0f32), (-0.002, 0.99), (0.01, 0.93), (0.019, 0.8), (0.025, 0.6), (0.029, 0.3)].map(|(z, k)| (0..20).map(|i| {
                    let a = i as f32 / 20.0 * TAU;
                    vec3(0.011 + a.cos() * 0.0945 * k, a.sin() * 0.073 * k, z)
                }).collect::<Vec<_>>()), true, true, 60.0);
            });
        }
        "lamp_wall" => lamp_wall(b),
        "flood_light" => flood_light(b),
        "heater" if made("heater") => heater_made(b),
        "heater" => heater(b),
        "cooler" => cooler(b),
        "water_pump" if made("water_pump") => {
            b.scan_fit("water_pump", &[], 10000, ry(0.0), vec3(0.0, 0.47, 0.0), vec3(0.42, 0.52, 0.36));
        }
        "water_pump" => water_pump(b),
        "rain_collector" if made("rain_collector") => {
            b.scan_fit("rain_collector", &[], 9000, ry(0.0), vec3(0.0, 0.6, 0.0), vec3(0.69, 0.6, 0.69));
        }
        "rain_collector" => rain_collector(b),
        "water_tank" if made("water_tank") => water_tank_made(b),
        "water_tank" => water_tank(b),
        "purifier" if made("purifier") => {
            b.scan_fit("purifier", &[], 11000, ry(0.0), vec3(0.0, 0.78, 0.0), vec3(0.48, 0.78, 0.38));
            monitor(b, t(-0.27, 0.205, 0.066), 0.075, 0.038, 2, "plastic_black");
        }
        "purifier" => purifier(b),
        "air_filter" if made("air_filter") => air_filter_made(b),
        "air_filter" => air_filter(b),
        "turret_gun" if made("turret_gun") => turret_gun_made(b),
        "turret_gun" => turret(b, false),
        "turret_laser" if made("turret_laser") => turret_laser_made(b),
        "turret_laser" => turret(b, true),
        "chest_wood" if made("chest_wood") => {
            b.scan_fit("chest_wood", &[], 5000, ry(0.0), vec3(0.0, 0.34, 0.0), vec3(0.5, 0.34, 0.31));
        }
        "chest_wood" => {
            b.scan_fit("wooden_crate_01", &[], 1800, ry(0.0), vec3(0.0, 0.34, 0.0), vec3(0.5, 0.34, 0.3));
            b.mat("rust_dark");
            for x in [-0.36f32, 0.36] {
                b.bx([x - 0.025, 0.02, 0.295], [x + 0.025, 0.66, 0.308], 0.003).bx([x - 0.025, 0.675, -0.3], [x + 0.025, 0.69, 0.305], 0.003);
            }
        }
        "crate_metal" if made("crate_metal") => {
            b.scan_fit("crate_metal", &[], 6000, ry(0.0), vec3(0.0, 0.445, 0.005), vec3(0.65, 0.445, 0.415));
            sign(b, t(-0.2, 0.2, 0.3825), 0.15, 0.075, "number");
            sign(b, t(0.24, 0.165, 0.3825), 0.16, 0.04, "atlas");
        }
        "crate_metal" => crate_metal(b),
        "locker" if made("locker") => {
            b.scan_fit("locker", &[], 6000, ry(0.0), vec3(0.0, 0.95, 0.01), vec3(0.4, 0.95, 0.31));
            sign(b, t(0.2, 1.42, 0.2625), 0.06, 0.03, "number");
            sign(b, t(-0.2, 1.38, 0.2625), 0.05, 0.05, "cross");
        }
        "locker" => locker(b),
        "conveyor" => conveyor(b),
        "sorter" if made("sorter") => sorter_made(b),
        "sorter" => sorter(b),
        "switch_box" if made("switch_box") => switch_box_made(b),
        "switch_box" => switch_box(b),
        "bed_roll" if made("bed_roll") => {
            b.scan_fit("bed_roll", &[], 7000, ry(90.0), vec3(0.0, 0.12, 0.0), vec3(0.36, 0.12, 0.93));
        }
        "bed_roll" => bed_roll(b),
        "bed" => bed(b),
        "farm_plot" => farm_plot(b),
        "alarm" if made("alarm") => alarm_made(b),
        "alarm" => alarm(b),
        "shield_generator" if made("shield_generator") => shield_generator_made(b),
        "shield_generator" => shield_generator(b),
        "climate_core" => climate_core(b),
        "spike_trap" => spike_trap(b),
        "sandbags" if made("sandbags") => {
            // A core closes the gaps between the bags
            b.mat("burlap").bx([-1.06, 0.0, -0.09], [1.06, 0.8, 0.09], 0.02);
            b.scan_fit("sandbags", &[], 12000, ry(0.0), vec3(0.0, 0.45, 0.0), vec3(1.2, 0.47, 0.35));
        }
        "sandbags" => sandbags(b),
        "table" => table(b),
        "chair" => {
            b.scan_fit("painted_wooden_chair_01", &[], 1500, ry(0.0), vec3(0.0, 0.46, 0.0), vec3(0.22, 0.46, 0.24));
        }
        "shelf" => {
            b.scan_fit("worn_metal_rack", &[], 1500, ry(0.0), vec3(0.0, 0.9, 0.0), vec3(0.6, 0.9, 0.2));
            // Simplification drops the thin boards
            for y in [0.12f32, 0.65, 1.18, 1.71] {
                b.mat("paint_olive").vary().bx([-0.585, y, -0.19], [0.585, y + 0.012, 0.19], 0.002);
                for z in [-0.185f32, 0.185] {
                    b.bx([-0.585, y - 0.025, z - 0.005], [0.585, y + 0.014, z + 0.005], 0.001);
                }
            }
            b.scan_in("cardboard_box_01", &[], 200, ry(4.0), vec3(-0.32, 0.3, 0.0), vec3(0.22, 0.165, 0.17));
            b.scan_in("metal_toolbox", &[], 700, ry(-6.0), vec3(0.28, 0.8, 0.0), vec3(0.24, 0.13, 0.16));
            for (x, z, a) in [(-0.45f32, 0.05f32, 0.0f32), (-0.36, -0.06, 60.0), (-0.3, 0.07, 130.0), (0.42, 0.0, 200.0)] {
                b.scan_in("can_rusted", &[], 160, ry(a), vec3(x, 1.25, z), vec3(0.045, 0.058, 0.045));
            }
            b.scan_in("medical_box", &[], 700, ry(5.0), vec3(0.1, 1.27, 0.0), vec3(0.2, 0.08, 0.17));
        }
        "tent" if made("tent") => {
            b.scan_fit("tent", &[], 12000, ry(0.0), vec3(0.0, 0.88, 0.0), vec3(1.5, 0.9, 1.6));
            // A bed on the floor
            b.at(t(-0.5, 0.045, 0.02), |b| {
                b.mat("wool_grey").bx([-0.36, 0.0, -0.8], [0.36, 0.05, 0.95], 0.02);
                b.mat("canvas_tan").cyl(vec3(-0.22, 0.1, -0.65), vec3(0.22, 0.1, -0.65), 0.065, 0.065, 16);
            });
        }
        "tent" => tent(b),
        "barrel_oil" => {
            b.scan_fit("Barrel_01", &[], 1500, ry(0.0), vec3(0.0, 0.45, 0.0), vec3(0.3, 0.45, 0.3));
        }
        "e_waste" if made("e_waste") => {
            b.scan_fit("e_waste", &[], 13000, ry(0.0), vec3(0.0, 0.35, 0.03), vec3(0.65, 0.38, 0.585));
        }
        "e_waste" => e_waste(b),
        _ => return false,
    }
    true
}

// --- parts ---------------------------------------------------------------------------------

/// Box with a recessed base, panel seams and corner bolts on the front.
fn cabinet(b: &mut B, mat: &str, lo: [f32; 3], hi: [f32; 3]) {
    let base = (hi[1] - lo[1]).min(0.6) * 0.12;
    b.mat("steel_dark").bx([lo[0] + 0.02, lo[1], lo[2] + 0.02], [hi[0] - 0.02, lo[1] + base, hi[2] - 0.02], 0.0);
    b.mat(mat).vary().bx([lo[0], lo[1] + base, lo[2]], hi, 0.012);
    b.mat("steel_dark");
    for x in [lo[0] + 0.03, hi[0] - 0.03] {
        for y in [lo[1] + base + 0.03, hi[1] - 0.03] {
            b.bolt(vec3(x, y, hi[2]), Vec3::Z, 0.008);
        }
    }
}

/// Slats on a plate, facing local +z.
fn vent(b: &mut B, m: Affine3A, w: f32, h: f32) {
    b.at(m, |b| {
        b.mat("plastic_black").cube(vec3(0.0, 0.0, -0.004), vec3(w, h, 0.005), 0.0);
        let n = (h * 2.0 / 0.035).max(2.0) as i32;
        for i in 0..n {
            let y = -h + (i as f32 + 0.5) * 2.0 * h / n as f32;
            b.mat("steel_dark").at(t(0.0, y, 0.006) * rx(35.0), |b| {
                b.cube(Vec3::ZERO, vec3(w, 0.011, 0.0015), 0.0);
            });
        }
        b.mat("steel_dark");
        for s in [-1.0f32, 1.0] {
            b.cube(vec3(s * w, 0.0, 0.004), vec3(0.008, h + 0.008, 0.008), 0.002).cube(vec3(0.0, s * h, 0.004), vec3(w, 0.008, 0.008), 0.002);
        }
    });
}

/// Framed screen, facing local +z.
fn monitor(b: &mut B, m: Affine3A, w: f32, h: f32, page: usize, frame: &str) {
    b.at(m, |b| {
        b.mat(frame).cube(vec3(0.0, 0.0, -0.012), vec3(w + 0.022, h + 0.022, 0.014), 0.008);
        b.mat("screen").decal(vec3(0.0, 0.0, 0.0032), vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), screen(page));
    });
}

fn sign(b: &mut B, m: Affine3A, w: f32, h: f32, name: &str) {
    b.at(m, |b| {
        b.mat("label").decal(Vec3::ZERO, vec3(w, 0.0, 0.0), vec3(0.0, h, 0.0), label(name));
    });
}

/// Rows of buttons and lamps, facing local +z.
fn buttons(b: &mut B, m: Affine3A, cols: i32, rows: i32, step: f32) {
    b.at(m, |b| {
        let mats = ["plastic_grey", "plastic_red", "plastic_grey", "glow_green", "plastic_yellow", "plastic_black", "glow_red"];
        for i in 0..cols {
            for j in 0..rows {
                let c = vec3((i as f32 - (cols - 1) as f32 * 0.5) * step, (j as f32 - (rows - 1) as f32 * 0.5) * step, 0.0);
                let m = mats[b.rng.below(mats.len())];
                b.mat(m).cube(c + Vec3::Z * 0.004, vec3(step * 0.3, step * 0.3, 0.006), step * 0.06);
            }
        }
    });
}

fn gauge(b: &mut B, m: Affine3A, r: f32) {
    b.at(m, |b| {
        b.mat("brass").at(rx(90.0), |b| {
            b.lathe(&[(r, 0.0), (r, 0.02), (r * 0.9, 0.024), (r * 0.88, 0.014)], 20, TAU);
        });
        b.mat("label").decal(Vec3::Z * 0.013, vec3(r * 0.93, 0.0, 0.0), vec3(0.0, r * 0.93, 0.0), label("gauge"));
    });
}

fn valve(b: &mut B, p: Vec3, axis: Vec3, r: f32) {
    b.mat("steel_dark").cyl(p, p + axis * r * 0.8, r * 0.13, r * 0.13, 8);
    let c = p + axis * r * 0.8;
    b.mat("paint_red").torus(c, axis, r, r * 0.12, 18, 6);
    let u = axis.any_orthonormal_vector();
    let v = axis.cross(u);
    b.cyl(c - u * r, c + u * r, r * 0.08, r * 0.08, 5).cyl(c - v * r, c + v * r, r * 0.08, r * 0.08, 5);
}

fn legs(b: &mut B, x: f32, z: f32, h: f32, w: f32, bevel: f32) {
    for sx in [-1.0f32, 1.0] {
        for sz in [-1.0f32, 1.0] {
            b.vary().cube(vec3(sx * x, h * 0.5, sz * z), vec3(w, h * 0.5, w), bevel);
        }
    }
}

fn papers(b: &mut B, c: Vec3, n: usize) {
    for i in 0..n {
        let p = c + vec3(b.rng.range(-0.1, 0.1), 0.001 * i as f32, b.rng.range(-0.06, 0.06));
        let a = b.rng.range(-40.0, 40.0);
        b.at(Affine3A::from_translation(p) * ry(a) * rx(-90.0), |b| {
            b.mat("label").decal(Vec3::ZERO, vec3(0.08, 0.0, 0.0), vec3(0.0, 0.11, 0.0), label("paper"));
        });
    }
}

fn desk_lamp(b: &mut B, m: Affine3A) {
    b.at(m, |b| {
        b.mat("steel_dark").lathe(&[(0.07, 0.0), (0.07, 0.012), (0.012, 0.022), (0.0, 0.022)], 18, TAU);
        b.tube(&[vec3(0.0, 0.02, 0.0), vec3(0.0, 0.2, -0.08), vec3(0.0, 0.37, 0.06)], 0.007, 7).sphere(vec3(0.0, 0.2, -0.08), Vec3::splat(0.013), 8);
        b.at(t(0.0, 0.37, 0.07) * rx(-28.0), |b| {
            b.mat("paint_green").lathe(&[(0.07, -0.075), (0.045, -0.02), (0.02, 0.0), (0.018, 0.03), (0.0, 0.032)], 18, TAU);
            b.lathe(&[(0.0, -0.004), (0.043, -0.022), (0.068, -0.075)].into_iter().rev().collect::<Vec<_>>(), 18, TAU);
            b.mat("glow_white").sphere(vec3(0.0, -0.04, 0.0), Vec3::splat(0.022), 10);
        });
    });
}

/// Bottles and a flask standing at y = 0.
fn glassware(b: &mut B, x0: f32, x1: f32, z: f32, n: usize) {
    let fill = ["glass_green", "glass_amber", "glass", "plastic_white", "glass_amber"];
    for i in 0..n {
        let x = x0 + (x1 - x0) * i as f32 / (n - 1).max(1) as f32;
        let (dz, s, kind) = (b.rng.range(-0.02, 0.02), b.rng.range(0.8, 1.2), b.rng.below(5));
        b.at(t(x, 0.0, z + dz), |b| {
            if i % 3 == 1 {
                b.mat(fill[kind]).lathe(&[(0.0, 0.0), (0.05 * s, 0.003), (0.048 * s, 0.02), (0.016 * s, 0.1), (0.015 * s, 0.14), (0.02 * s, 0.145), (0.0, 0.145)], 14, TAU);
            } else {
                b.mat(fill[kind]).lathe(&[(0.0, 0.0), (0.03 * s, 0.002), (0.031 * s, 0.09), (0.014 * s, 0.115), (0.014 * s, 0.14), (0.0, 0.14)], 12, TAU);
                b.mat("wood_handle").cyl(vec3(0.0, 0.138, 0.0), vec3(0.0, 0.155, 0.0), 0.012, 0.012, 8);
            }
        });
    }
}

fn hoses(b: &mut B, mat: &str, list: &[&[Vec3]], r: f32) {
    b.mat(mat);
    for p in list {
        b.cable(p, r, 8);
    }
}

fn fan(b: &mut B, m: Affine3A, r: f32) {
    b.at(m, |b| {
        b.mat("plastic_black").at(rx(90.0), |b| {
            b.lathe(&[(r + 0.02, -0.02), (r + 0.02, 0.03), (r, 0.03), (r, -0.03), (0.0, -0.03)], 28, TAU);
        });
        b.mat("steel_dark").cyl(Vec3::Z * -0.02, Vec3::Z * 0.01, r * 0.2, r * 0.18, 14);
        for i in 0..5 {
            b.at(rz(72.0 * i as f32) * t(0.0, r * 0.55, -0.008) * ry(28.0), |b| {
                b.cube(Vec3::ZERO, vec3(r * 0.22, r * 0.4, 0.002), 0.0);
            });
        }
        for k in 1..5 {
            b.torus(Vec3::Z * 0.03, Vec3::Z, r * k as f32 / 4.5, 0.003, 28, 4);
        }
        for i in 0..4 {
            let a = i as f32 * PI / 4.0;
            let d = vec3(a.cos(), a.sin(), 0.0) * r;
            b.cyl(Vec3::Z * 0.03 - d, Vec3::Z * 0.03 + d, 0.003, 0.003, 4);
        }
    });
}

// --- fire and hand work --------------------------------------------------------------------

fn campfire(b: &mut B) {
    b.scan_fit("stone_fire_pit", &[], 2200, ry(0.0), vec3(0.0, 0.08, 0.0), vec3(0.46, 0.1, 0.46));
    for i in 0..7 {
        let a = i as f32 / 7.0 * TAU;
        let d = vec3(a.cos(), 0.0, a.sin());
        log(b, d * 0.26 + Vec3::Y * 0.06, d * 0.02 + Vec3::Y * 0.27, 0.027, if i % 3 == 0 { "bark_burnt" } else { "bark_pine" });
    }
    for i in 0..22 {
        let (a, r) = (i as f32 * 2.4, 0.17 * (i as f32 / 22.0).sqrt());
        let s = b.rng.range(0.014, 0.035);
        b.mat(if i % 3 == 0 { "bark_burnt" } else { "ember" });
        crag(b, vec3(a.cos() * r, 0.075, a.sin() * r), Vec3::splat(s), 0.3);
    }
    // Spit over the flames
    b.mat("bark_dead");
    for s in [-1.0f32, 1.0] {
        b.tube_r(&[vec3(s * 0.42, -0.03, 0.0), vec3(s * 0.4, 0.42, 0.01)], &[0.016, 0.013], 6);
        b.tube_r(&[vec3(s * 0.4, 0.4, 0.01), vec3(s * 0.4, 0.5, 0.05)], &[0.011, 0.007], 5).tube_r(&[vec3(s * 0.4, 0.4, 0.01), vec3(s * 0.4, 0.5, -0.035)], &[0.011, 0.007], 5);
    }
    b.tube(&[vec3(-0.47, 0.445, 0.005), vec3(0.0, 0.437, 0.0), vec3(0.47, 0.446, 0.008)], 0.011, 6);
    b.mat("rust_dark").lathe_pot(vec3(0.0, 0.265, 0.0), 0.085);
}

trait Pot {
    fn lathe_pot(&mut self, c: Vec3, r: f32);
}
impl Pot for B {
    /// Kettle hanging from a spit.
    fn lathe_pot(&mut self, c: Vec3, r: f32) {
        self.at(Affine3A::from_translation(c), |b| {
            b.lathe(&[(0.0, -r * 0.8), (r * 0.6, -r * 0.75), (r, -r * 0.2), (r * 0.95, r * 0.4), (r * 1.04, r * 0.5), (r * 0.9, r * 0.5), (r * 0.88, -r * 0.1), (0.0, -r * 0.5)], 18, TAU);
            b.tube(&spline(&[vec3(-r, r * 0.45, 0.0), vec3(-r * 0.7, r * 1.5, 0.0), vec3(0.0, r * 2.0, 0.0), vec3(r * 0.7, r * 1.5, 0.0), vec3(r, r * 0.45, 0.0)], 3), 0.004, 5);
        });
    }
}

fn workbench(b: &mut B) {
    b.mat("wood_dark");
    legs(b, 0.78, 0.34, 0.8, 0.045, 0.006);
    for z in [-0.34f32, 0.34] {
        b.mat("wood").plank(vec3(0.0, 0.73, z), vec3(0.86, 0.055, 0.018)).plank(vec3(0.0, 0.2, z), vec3(0.8, 0.04, 0.018));
    }
    for i in 0..5 {
        let z = -0.35 + 0.175 * i as f32;
        b.mat(["wood", "wood_dark", "wood"][i % 3]).rough_plank(vec3(0.0, 0.815, z), vec3(0.9, 0.027, 0.084), 0.25);
    }
    for i in 0..4 {
        b.mat("wood_dark").rough_plank(vec3(0.0, 0.25, -0.27 + 0.18 * i as f32), vec3(0.8, 0.012, 0.08), 0.6);
    }
    // Back board with tools
    b.mat("wood").plank(vec3(0.0, 0.93, -0.42), vec3(0.88, 0.07, 0.014));
    b.scan("cross_pein_hammer", &[], 500, t(-0.3, 0.865, 0.12) * ry(62.0));
    b.at(t(0.18, 0.846, -0.12) * ry(12.0), |b| {
        // Hand saw
        b.mat("steel").extrude_flat(&[vec2(0.0, 0.0), vec2(0.4, 0.035), vec2(0.4, 0.075), vec2(0.0, 0.12)], 0.002);
        b.mat("wood_handle").cube(vec3(-0.05, 0.008, -0.06), vec3(0.055, 0.011, 0.05), 0.008);
    });
    // Chopping block and shavings
    log(b, vec3(0.62, 0.84, 0.05), vec3(0.62, 0.99, 0.05), 0.095, "bark_pine");
    b.mat("flint");
    crag(b, vec3(0.62, 1.0, 0.05), vec3(0.05, 0.016, 0.03), 0.3);
    for i in 0..12 {
        let p = vec3(b.rng.range(-0.75, 0.4), 0.846, b.rng.range(-0.3, 0.35));
        let r = b.rng.range(0.008, 0.016);
        b.mat("straw").torus(p + Vec3::Y * r, vec3((i as f32).sin(), 0.2, (i as f32).cos()), r, 0.0022, 8, 3);
    }
    b.mat("rope").wrap(vec3(-0.78, 0.6, 0.34), vec3(-0.78, 0.68, 0.34), 0.068, 0.008, 4).wrap(vec3(0.78, 0.6, 0.34), vec3(0.78, 0.68, 0.34), 0.068, 0.008, 4);
    b.scan_in("wooden_bucket_01", &[], 700, ry(30.0), vec3(-0.42, 0.42, 0.02), vec3(0.17, 0.16, 0.17));
    log(b, vec3(0.1, 0.31, 0.12), vec3(0.62, 0.31, 0.15), 0.045, "bark_pine");
    log(b, vec3(0.1, 0.31, -0.02), vec3(0.6, 0.31, -0.04), 0.05, "bark_pine");
}

trait Flat {
    fn extrude_flat(&mut self, p: &[Vec2], depth: f32) -> &mut Self;
}
impl Flat for B {
    /// Thin plate in the xz plane, the outline's y goes to -z.
    fn extrude_flat(&mut self, p: &[Vec2], depth: f32) -> &mut Self {
        self.at(rx(-90.0), |b| {
            b.extrude(p, depth, 0.0);
        })
    }
}

/// The bench is made; vice, tools, press and lamp lie on it as before.
fn workbench_metal_made(b: &mut B) {
    b.scan_fit("workbench_metal", &[], 6500, ry(0.0), vec3(0.0, 0.4535, 0.0), vec3(1.0, 0.4535, 0.48));
    b.scan_in("bench_vice_01", &[], 1600, ry(180.0), vec3(-0.68, 1.0, 0.25), vec3(0.16, 0.14, 0.24));
    b.scan("metal_toolbox", &[], 1100, t(-0.35, 0.19, 0.05));
    b.scan("adjustable_wrench", &[], 500, t(0.05, 0.876, 0.18) * ry(35.0));
    for i in 0..5 {
        let x = -0.25 + 0.08 * i as f32;
        b.mat("steel").cyl(vec3(x, 0.862, -0.25), vec3(x, 0.93 + 0.012 * i as f32, -0.25), 0.012 + 0.002 * i as f32, 0.012 + 0.002 * i as f32, 10);
    }
    // Reloading press and cases
    b.at(t(0.62, 0.862, 0.12), |b| {
        b.mat("paint_red").bx([-0.05, 0.0, -0.06], [0.05, 0.02, 0.06], 0.004);
        for s in [-1.0f32, 1.0] {
            b.cyl(vec3(s * 0.045, 0.02, 0.0), vec3(s * 0.045, 0.13, 0.0), 0.009, 0.009, 8);
        }
        b.bx([-0.06, 0.12, -0.035], [0.06, 0.14, 0.035], 0.006);
        b.mat("steel").cyl(vec3(0.0, 0.02, 0.0), vec3(0.0, 0.08, 0.0), 0.014, 0.014, 10).tube(&[vec3(0.05, 0.03, 0.03), vec3(0.09, 0.1, 0.09), vec3(0.1, 0.14, 0.11)], 0.006, 6);
        b.mat("plastic_black").sphere(vec3(0.1, 0.14, 0.11), Vec3::splat(0.014), 8);
    });
    for i in 0..9 {
        let (x, z) = (0.36 + 0.022 * (i % 3) as f32, 0.28 + 0.022 * (i / 3) as f32);
        b.mat("brass").cyl(vec3(x, 0.862, z), vec3(x, 0.91, z), 0.006, 0.0055, 7);
    }
    b.at(t(0.05, 0.866, -0.1), |b| papers(b, Vec3::ZERO, 2));
    b.scan_in("metal_tool_chest", &[], 1800, ry(0.0), vec3(0.64, 1.06, -0.24), vec3(0.33, 0.2, 0.18));
    desk_lamp(b, t(-0.86, 0.862, -0.33) * ry(50.0));
}

fn workbench_metal(b: &mut B) {
    b.mat("paint_green");
    legs(b, 0.93, 0.43, 0.82, 0.03, 0.004);
    b.cube(vec3(0.0, 0.76, 0.43), vec3(0.93, 0.05, 0.012), 0.003).cube(vec3(0.0, 0.76, -0.43), vec3(0.93, 0.05, 0.012), 0.003);
    b.cube(vec3(0.0, 0.18, 0.0), vec3(0.93, 0.012, 0.42), 0.003);
    b.mat("steel_dark").bx([-1.0, 0.82, -0.48], [1.0, 0.86, 0.48], 0.006);
    b.mat("sheet").bx([-0.98, 0.86, -0.46], [0.98, 0.864, 0.46], 0.0);
    // Drawers
    for i in 0..3 {
        let y = 0.32 + 0.15 * i as f32;
        b.mat("paint_green").vary().bx([0.42, y, -0.4], [0.9, y + 0.14, 0.44], 0.006);
        b.mat("steel").bx([0.56, y + 0.09, 0.44], [0.76, y + 0.105, 0.465], 0.004);
    }
    b.scan_in("bench_vice_01", &[], 1600, ry(180.0), vec3(-0.68, 1.0, 0.25), vec3(0.16, 0.14, 0.24));
    b.scan("metal_toolbox", &[], 1100, t(-0.35, 0.19, 0.05));
    // Pegboard
    b.mat("paint_grey").bx([-0.98, 0.86, -0.47], [0.98, 1.0, -0.455], 0.003);
    b.scan("adjustable_wrench", &[], 500, t(0.05, 0.876, 0.18) * ry(35.0));
    for i in 0..5 {
        let x = -0.25 + 0.08 * i as f32;
        b.mat("steel").cyl(vec3(x, 0.864, -0.25), vec3(x, 0.93 + 0.012 * i as f32, -0.25), 0.012 + 0.002 * i as f32, 0.012 + 0.002 * i as f32, 10);
    }
    // Reloading press
    b.at(t(0.62, 0.862, 0.12), |b| {
        b.mat("paint_red").bx([-0.05, 0.0, -0.06], [0.05, 0.02, 0.06], 0.004);
        for s in [-1.0f32, 1.0] {
            b.cyl(vec3(s * 0.045, 0.02, 0.0), vec3(s * 0.045, 0.13, 0.0), 0.009, 0.009, 8);
        }
        b.bx([-0.06, 0.12, -0.035], [0.06, 0.14, 0.035], 0.006);
        b.mat("steel").cyl(vec3(0.0, 0.02, 0.0), vec3(0.0, 0.08, 0.0), 0.014, 0.014, 10).tube(&[vec3(0.05, 0.03, 0.03), vec3(0.09, 0.1, 0.09), vec3(0.1, 0.14, 0.11)], 0.006, 6);
        b.mat("plastic_black").sphere(vec3(0.1, 0.14, 0.11), Vec3::splat(0.014), 8);
    });
    for i in 0..9 {
        b.mat("brass").cyl(vec3(0.36 + 0.022 * (i % 3) as f32, 0.864, 0.28 + 0.022 * (i / 3) as f32), vec3(0.36 + 0.022 * (i % 3) as f32, 0.91, 0.28 + 0.022 * (i / 3) as f32), 0.006, 0.0055, 7);
    }
    b.at(t(0.05, 0.866, -0.1), |b| papers(b, Vec3::ZERO, 2));
    b.scan_in("metal_tool_chest", &[], 1800, ry(0.0), vec3(0.64, 1.06, -0.24), vec3(0.33, 0.2, 0.18));
    desk_lamp(b, t(-0.86, 0.864, -0.33) * ry(50.0));
}

fn kiln(b: &mut B) {
    b.mat("stonework").lathe(&[(0.7, 0.0), (0.7, 0.16), (0.66, 0.2), (0.0, 0.2)], 20, TAU);
    b.mat("brick").lathe(&[(0.62, 0.2), (0.63, 0.8), (0.58, 1.05), (0.45, 1.3), (0.26, 1.46), (0.19, 1.5), (0.17, 1.78), (0.2, 1.8), (0.12, 1.8), (0.12, 1.4)], 32, TAU);
    b.mat("clay");
    for y in [0.52f32, 1.06] {
        b.lathe(&[(0.6, y - 0.03), (0.645, y - 0.015), (0.645, y + 0.02), (0.58, y + 0.04)], 32, TAU);
    }
    // Fire box and loading mouth with brick arches
    for (y, w, h, glow) in [(0.22f32, 0.15f32, 0.2f32, "ember"), (0.64, 0.19, 0.3, "ember")] {
        let arch: Vec<Vec2> = (0..=10).map(|i| {
            let a = PI * i as f32 / 10.0;
            vec2(a.cos() * w, h * 0.55 + a.sin() * h * 0.45)
        }).chain([vec2(-w, 0.0), vec2(w, 0.0)]).collect();
        b.at(t(0.0, y, 0.605), |b| {
            b.mat("bark_burnt").extrude(&arch, 0.08, 0.0);
            let inner: Vec<Vec2> = arch.iter().map(|p| vec2(p.x * 0.8, p.y * 0.8 + 0.01)).collect();
            b.at(t(0.0, 0.0, 0.025), |b| {
                b.mat(glow).extrude(&inner, 0.035, 0.0);
            });
            b.mat("brick");
            for i in 0..11 {
                let a = PI * i as f32 / 10.0;
                b.vary().at(t(a.cos() * (w + 0.035), h * 0.55 + a.sin() * (h * 0.45 + 0.035), 0.02) * rz(a.to_degrees()), |b| {
                    b.cube(Vec3::ZERO, vec3(0.045, 0.024, 0.055), 0.006);
                });
            }
        });
    }
    b.mat("bark_burnt").at(t(0.0, 0.64, 0.62), |b| {
        for x in [-0.1f32, 0.0, 0.1] {
            b.cube(vec3(x, 0.12, 0.012), vec3(0.008, 0.11, 0.006), 0.0);
        }
    });
    // Pots next to it, split wood
    for (x, z, s) in [(0.52f32, 0.5f32, 1.0f32), (-0.56, 0.44, 0.75)] {
        b.at(t(x, 0.0, z), |b| {
            b.mat("clay").lathe(&[(0.05 * s, 0.0), (0.1 * s, 0.07 * s), (0.105 * s, 0.13 * s), (0.06 * s, 0.2 * s), (0.075 * s, 0.23 * s), (0.055 * s, 0.23 * s), (0.04 * s, 0.18 * s), (0.0, 0.05 * s)], 18, TAU);
        });
    }
    for i in 0..3 {
        log(b, vec3(-0.2 + 0.13 * i as f32, 0.05, 0.66), vec3(-0.22 + 0.14 * i as f32, 0.05, 0.98 - 0.3), 0.04, "bark_pine");
    }
    b.mat("rust").at(t(0.67, 0.0, -0.2) * rz(8.0), |b| {
        b.cyl(Vec3::ZERO, Vec3::Y * 1.0, 0.01, 0.01, 6);
    });
}

/// The made kiln is hollow: soot, fire and pots go inside.
fn kiln_made(b: &mut B) {
    b.scan_fit("kiln", &[], 9000, ry(0.0), vec3(0.0, 0.9, 0.0), vec3(0.7, 0.9, 0.7));
    b.mat("bark_burnt").lathe(&[(0.4, 0.2), (0.4, 1.0), (0.2, 1.2), (0.0, 1.2)], 20, TAU);
    b.mat("ember").cube(vec3(0.0, 0.34, 0.385), vec3(0.15, 0.1, 0.03), 0.0).cube(vec3(0.0, 0.92, 0.375), vec3(0.13, 0.07, 0.03), 0.0);
    for i in 0..26 {
        let s = b.rng.range(0.014, 0.034);
        let p = vec3(b.rng.range(-0.13, 0.13), 0.215, b.rng.range(0.42, 0.6));
        b.mat(if i % 3 == 0 { "ore_coal" } else { "ember" });
        crag(b, p, Vec3::splat(s), 0.3);
    }
    for (x, a) in [(-0.07f32, 12.0f32), (0.05, -9.0)] {
        b.at(t(x, 0.265, 0.5) * ry(a), |b| log(b, Vec3::Z * -0.12, Vec3::Z * 0.15, 0.032, "bark_burnt"));
    }
    b.at(t(0.02, 0.84, 0.47), |b| {
        b.mat("clay").lathe(&[(0.03, 0.0), (0.06, 0.04), (0.063, 0.08), (0.036, 0.12), (0.045, 0.138), (0.033, 0.138), (0.024, 0.11), (0.0, 0.03)], 18, TAU);
    });
}

fn forge(b: &mut B) {
    b.mat("brick").bx([-0.9, 0.0, -0.6], [0.35, 0.72, 0.5], 0.01);
    b.mat("stonework").bx([-0.93, 0.0, -0.63], [0.38, 0.14, 0.53], 0.02);
    b.mat("brick_old");
    b.bx([-0.92, 0.72, -0.62], [0.37, 0.82, -0.46], 0.01).bx([-0.92, 0.72, 0.38], [0.37, 0.82, 0.52], 0.01).bx([-0.92, 0.72, -0.46], [-0.76, 0.82, 0.38], 0.01).bx([0.2, 0.72, -0.46], [0.37, 0.82, 0.38], 0.01);
    b.mat("bark_burnt").at(t(-0.28, 0.72, -0.04), |b| mound(b, 0.47, 0.41, 0.07, 0.03, 3));
    for i in 0..40 {
        let (a, r) = (i as f32 * 2.4, 0.3 * (i as f32 / 40.0).sqrt());
        let s = b.rng.range(0.018, 0.045);
        b.mat(if i < 24 { "ember" } else { "ore_coal" });
        crag(b, vec3(-0.28 + a.cos() * r * 1.2, 0.78, -0.04 + a.sin() * r), Vec3::splat(s), 0.3);
    }
    b.at(t(-0.2, 0.83, 0.05) * ry(25.0), |b| {
        b.mat("glow_orange").cube(vec3(-0.1, 0.0, 0.0), vec3(0.1, 0.012, 0.014), 0.003);
        b.mat("iron_raw").cube(vec3(0.2, 0.0, 0.0), vec3(0.2, 0.012, 0.014), 0.003);
    });
    // Hood and flue
    b.mat("rust_dark");
    let ring = |x: f32, z: f32, y: f32| vec![vec3(-0.28 - x, y, -0.1 + z), vec3(-0.28 + x, y, -0.1 + z), vec3(-0.28 + x, y, -0.1 - z), vec3(-0.28 - x, y, -0.1 - z)];
    b.loft(&[ring(0.55, 0.45, 1.12), ring(0.55, 0.45, 1.16), ring(0.16, 0.14, 1.42)], true, false, 10.0);
    b.loft(&[ring(0.16, 0.14, 1.42), ring(0.55, 0.45, 1.155), ring(0.545, 0.445, 1.12)], true, false, 10.0);
    b.cyl(vec3(-0.28, 1.38, -0.1), vec3(-0.28, 1.85, -0.1), 0.13, 0.13, 18);
    for (x, z) in [(-0.8f32, -0.52f32), (0.24, -0.52)] {
        b.cube(vec3(x, 0.98, z), vec3(0.018, 0.17, 0.018), 0.002);
    }
    b.cube(vec3(-0.8, 0.98, 0.32), vec3(0.018, 0.17, 0.018), 0.002).cube(vec3(0.24, 0.98, 0.32), vec3(0.018, 0.17, 0.018), 0.002);
    // Bellows at the side
    b.at(t(0.64, 0.62, -0.32), |b| {
        for (y, a) in [(0.0f32, 0.0f32), (0.16, 13.0)] {
            b.mat("wood").at(t(0.0, y, 0.0) * rx(a), |b| {
                b.extrude_flat(&[vec2(-0.03, -0.32), vec2(0.03, -0.32), vec2(0.17, 0.05), vec2(0.14, 0.24), vec2(-0.14, 0.24), vec2(-0.17, 0.05)], 0.022);
            });
        }
        b.mat("leather");
        for i in 1..5 {
            let f = i as f32 / 5.0;
            b.at(t(0.0, 0.16 * f, 0.0) * rx(13.0 * f), |b| {
                b.extrude_flat(&[vec2(-0.03, -0.3), vec2(0.03, -0.3), vec2(0.15, 0.05), vec2(0.125, 0.22), vec2(-0.125, 0.22), vec2(-0.15, 0.05)], 0.03);
            });
        }
        b.mat("rust").cyl(vec3(0.0, 0.02, 0.3), vec3(-0.26, -0.02, 0.32), 0.022, 0.03, 10);
    });
    b.mat("wood_dark");
    for (x, z) in [(0.5f32, -0.5f32), (0.8, -0.5), (0.5, -0.1), (0.8, -0.1)] {
        b.cube(vec3(x, 0.3, z), vec3(0.025, 0.3, 0.025), 0.003);
    }
    // Anvil on a stump
    log(b, vec3(0.64, 0.0, 0.36), vec3(0.64, 0.46, 0.36), 0.17, "bark_dead");
    b.at(t(0.64, 0.46, 0.36), |b| {
        b.mat("iron_raw").bx([-0.12, 0.0, -0.08], [0.12, 0.04, 0.08], 0.008).bx([-0.055, 0.04, -0.04], [0.055, 0.12, 0.04], 0.012);
        b.bx([-0.15, 0.11, -0.05], [0.12, 0.18, 0.05], 0.006);
        b.cyl(vec3(-0.14, 0.15, 0.0), vec3(-0.27, 0.165, 0.0), 0.045, 0.006, 12);
    });
    b.scan("cross_pein_hammer", &[], 450, t(0.7, 0.655, 0.36) * ry(80.0));
    b.mat("water");
    b.at(t(0.14, 0.0, 0.62), |b| {
        b.mat("wood_dark").lathe(&[(0.13, 0.0), (0.15, 0.3), (0.135, 0.3), (0.12, 0.05), (0.0, 0.05)], 16, TAU);
        b.mat("water").lathe(&[(0.134, 0.26), (0.0, 0.26)], 16, TAU);
        b.mat("rust").lathe(&[(0.139, 0.08), (0.143, 0.08), (0.146, 0.11), (0.14, 0.11)], 16, TAU);
    });
}

/// Hearth, hood and blower are one made model; fire, anvil and tub are added.
fn forge_made(b: &mut B) {
    b.scan_fit("forge", &[], 10000, ry(0.0), vec3(-0.28, 0.925, -0.05), vec3(0.65, 0.925, 0.57));
    for i in 0..34 {
        let (a, r) = (i as f32 * 2.4, 0.2 * (i as f32 / 34.0).sqrt());
        let s = b.rng.range(0.016, 0.036);
        b.mat(if i < 20 { "ember" } else { "ore_coal" });
        crag(b, vec3(-0.2 + a.cos() * r * 1.2, 0.71, 0.12 + a.sin() * r), Vec3::splat(s), 0.3);
    }
    b.at(t(-0.12, 0.755, 0.22) * ry(-60.0), |b| {
        b.mat("glow_orange").cube(vec3(-0.1, 0.0, 0.0), vec3(0.1, 0.012, 0.014), 0.003);
        b.mat("iron_raw").cube(vec3(0.2, 0.0, 0.0), vec3(0.2, 0.012, 0.014), 0.003);
    });
    // Anvil on a stump
    log(b, vec3(0.64, 0.0, 0.36), vec3(0.64, 0.46, 0.36), 0.17, "bark_dead");
    b.at(t(0.64, 0.46, 0.36), |b| {
        b.mat("iron_raw").bx([-0.12, 0.0, -0.08], [0.12, 0.04, 0.08], 0.008).bx([-0.055, 0.04, -0.04], [0.055, 0.12, 0.04], 0.012);
        b.bx([-0.15, 0.11, -0.05], [0.12, 0.18, 0.05], 0.006);
        b.cyl(vec3(-0.14, 0.15, 0.0), vec3(-0.27, 0.165, 0.0), 0.045, 0.006, 12);
    });
    b.scan("cross_pein_hammer", &[], 450, t(0.7, 0.655, 0.36) * ry(80.0));
    b.at(t(0.64, 0.0, -0.3), |b| {
        b.mat("wood_dark").lathe(&[(0.15, 0.0), (0.17, 0.36), (0.155, 0.36), (0.14, 0.05), (0.0, 0.05)], 18, TAU);
        b.mat("water").lathe(&[(0.154, 0.31), (0.0, 0.31)], 18, TAU);
        b.mat("rust").lathe(&[(0.155, 0.08), (0.16, 0.08), (0.163, 0.11), (0.157, 0.11)], 18, TAU).lathe(&[(0.163, 0.26), (0.168, 0.26), (0.17, 0.29), (0.165, 0.29)], 18, TAU);
    });
}

fn tannery(b: &mut B) {
    b.mat("bark_dead");
    for s in [-1.0f32, 1.0] {
        b.tube_r(&[vec3(s * 0.8, -0.05, 0.22), vec3(s * 0.74, 1.8, -0.02)], &[0.04, 0.03], 8).tube_r(&[vec3(s * 0.8, -0.05, -0.24), vec3(s * 0.75, 1.45, 0.02)], &[0.036, 0.028], 8);
    }
    for (y, l) in [(1.7f32, 0.9f32), (0.32, 0.9)] {
        b.tube_r(&[vec3(-l, y, 0.03), vec3(0.0, y + 0.012, 0.035), vec3(l, y - 0.01, 0.03)], &[0.028, 0.032, 0.026], 8);
    }
    b.mat("rope");
    for s in [-1.0f32, 1.0] {
        for y in [1.7f32, 0.32] {
            b.wrap(vec3(s * 0.77 - 0.05, y, 0.03), vec3(s * 0.77 + 0.05, y, 0.03), 0.04, 0.007, 6);
        }
    }
    // Hide outline with legs, stretched by cords
    let n = 40;
    let hide: Vec<Vec2> = (0..n)
        .map(|i| {
            let a = i as f32 / n as f32 * TAU;
            let bump = 0.12 * (a * 2.0).sin().abs().powf(3.0) + 0.03 * (a * 9.0).sin();
            vec2(a.cos() * (0.46 + bump), 1.01 + a.sin() * (0.5 + bump))
        })
        .collect();
    b.at(t(0.0, 0.0, 0.045), |b| {
        b.mat("leather_tan").extrude(&hide, 0.006, 0.0);
        let fur: Vec<Vec2> = hide.iter().map(|p| vec2(p.x * 0.985, 1.01 + (p.y - 1.01) * 0.985)).collect();
        b.at(t(0.0, 0.0, -0.006), |b| {
            b.mat("fur_brown").extrude(&fur, 0.01, 0.0);
        });
    });
    b.mat("rope");
    for i in 0..20 {
        let p = hide[i * 2].extend(0.045);
        let q = if p.x.abs() > 0.42 && (p.y - 1.01).abs() < 0.4 {
            let f = p.y / 1.8;
            vec3(p.x.signum() * (0.79 - 0.05 * f), p.y + 0.03, 0.2 * (1.0 - f) * 0.9)
        } else {
            vec3(p.x * 1.1, if p.y > 1.0 { 1.68 } else { 0.35 }, 0.04)
        };
        b.cyl(p * vec3(0.95, 1.0, 1.0) + Vec3::Y * (1.01 - p.y) * 0.05, q, 0.004, 0.004, 4);
    }
    // Scraper, salt and a second hide over the top
    b.scan_in("wooden_bucket_01", &[], 800, ry(-20.0), vec3(0.5, 0.17, 0.12), vec3(0.17, 0.17, 0.17));
    b.mat("salt").at(t(0.5, 0.2, 0.12), |b| mound(b, 0.11, 0.11, 0.05, 0.02, 2));
    for flip in [false, true] {
        b.mat("leather").sheet(6, 14, vec2(0.4, 1.0), |u, v| {
            let u = if flip { 1.0 - u } else { u };
            let a = (v - 0.5) * 2.0;
            let drop = (a.abs() - 0.1).max(0.0);
            let z = 0.03 + (a * 9.0).clamp(-1.0, 1.0) * 0.036;
            vec3(-0.62 + 0.24 * u, 1.735 - drop * 0.4 - 0.02 * (u * 11.0).sin() * drop, z) + if flip { Vec3::Y * -0.004 } else { Vec3::ZERO }
        });
    }
}

fn loom(b: &mut B) {
    b.mat("wood");
    for sx in [-1.0f32, 1.0] {
        b.plank(vec3(sx * 0.65, 0.8, -0.38), vec3(0.035, 0.8, 0.045)).plank(vec3(sx * 0.65, 0.42, 0.4), vec3(0.035, 0.42, 0.045));
        b.plank(vec3(sx * 0.65, 0.76, 0.0), vec3(0.03, 0.04, 0.42)).plank(vec3(sx * 0.65, 0.2, 0.0), vec3(0.03, 0.04, 0.42)).plank(vec3(sx * 0.65, 1.5, -0.18), vec3(0.03, 0.035, 0.26));
        b.plank(vec3(sx * 0.65, 1.12, 0.02), vec3(0.025, 0.36, 0.03));
    }
    b.mat("wood_dark").plank(vec3(0.0, 1.55, -0.38), vec3(0.7, 0.045, 0.035)).plank(vec3(0.0, 0.2, -0.38), vec3(0.62, 0.035, 0.03)).plank(vec3(0.0, 0.2, 0.4), vec3(0.62, 0.035, 0.03));
    for (y, z, r) in [(0.85f32, 0.42f32, 0.045f32), (0.85, -0.42, 0.05), (0.5, 0.33, 0.07)] {
        b.mat("wood_handle").cyl(vec3(-0.68, y, z), vec3(0.68, y, z), r, r, 14);
    }
    // Cloth on the take-up roll and in front, warp threads behind
    b.mat("linen_red").cyl(vec3(-0.45, 0.5, 0.33), vec3(0.45, 0.5, 0.33), 0.1, 0.1, 20);
    b.mat("linen_red").bx([-0.45, 0.893, 0.12], [0.45, 0.899, 0.42], 0.0).bx([-0.45, 0.55, 0.455], [0.45, 0.88, 0.46], 0.0);
    b.mat("straw");
    for i in 0..45 {
        let x = -0.44 + 0.02 * i as f32;
        let dy = if i % 2 == 0 { 0.05 } else { -0.05 };
        b.tube(&[vec3(x, 0.896, 0.12), vec3(x, 0.896 + dy, -0.08), vec3(x, 0.9, -0.42)], 0.0018, 3);
    }
    // Heddles, beater, treadles
    for (z, dy) in [(-0.06f32, 0.05f32), (-0.12, -0.05)] {
        b.mat("wood").plank(vec3(0.0, 1.1 + dy, z), vec3(0.54, 0.018, 0.01)).plank(vec3(0.0, 0.7 + dy, z), vec3(0.54, 0.018, 0.01));
        b.mat("linen");
        for i in 0..23 {
            let x = -0.44 + 0.04 * i as f32;
            b.cyl(vec3(x, 0.7 + dy, z), vec3(x, 1.1 + dy, z), 0.0018, 0.0018, 3);
        }
        b.mat("rope").cyl(vec3(-0.3, 1.1 + dy, z), vec3(-0.3, 1.52, z), 0.005, 0.005, 5).cyl(vec3(0.3, 1.1 + dy, z), vec3(0.3, 1.52, z), 0.005, 0.005, 5);
    }
    b.mat("wood").plank(vec3(0.0, 1.5, -0.09), vec3(0.62, 0.025, 0.025));
    b.mat("wood_dark").plank(vec3(0.0, 0.95, 0.07), vec3(0.56, 0.03, 0.015)).plank(vec3(0.0, 0.84, 0.07), vec3(0.56, 0.02, 0.015));
    for x in [-0.14f32, 0.14] {
        b.mat("wood").at(t(x, 0.14, 0.05) * rx(-12.0), |b| {
            b.plank(Vec3::ZERO, vec3(0.05, 0.012, 0.32));
        });
    }
    b.at(t(0.2, 0.92, 0.26) * ry(20.0), |b| {
        b.mat("wood_handle").loft(&[(-0.14f32, 0.003f32), (-0.08, 0.022), (0.08, 0.022), (0.14, 0.003)].map(|(x, r)| (0..8).map(|k| {
            let a = k as f32 / 8.0 * TAU;
            vec3(x, a.sin() * r * 0.6, a.cos() * r)
        }).rev().collect::<Vec<_>>()), true, true, 50.0);
        b.mat("linen_red").cyl(vec3(-0.05, 0.008, 0.0), vec3(0.05, 0.008, 0.0), 0.014, 0.014, 8);
    });
}

fn research_table(b: &mut B) {
    b.mat("wood_dark");
    legs(b, 0.8, 0.4, 0.74, 0.035, 0.005);
    b.mat("wood").plank(vec3(0.0, 0.68, 0.4), vec3(0.8, 0.045, 0.014)).plank(vec3(0.0, 0.68, -0.4), vec3(0.8, 0.045, 0.014));
    for i in 0..5 {
        b.mat("planks").rough_plank(vec3(0.0, 0.755, -0.39 + 0.195 * i as f32), vec3(0.9, 0.018, 0.095), 0.15);
    }
    let y = 0.775;
    b.at(t(-0.1, y + 0.001, 0.1) * ry(5.0) * rx(-90.0), |b| {
        b.mat("label").decal(Vec3::ZERO, vec3(0.3, 0.0, 0.0), vec3(0.0, 0.22, 0.0), label("blueprint"));
    });
    papers(b, vec3(0.32, y + 0.002, 0.22), 5);
    // Book stack, open notebook, taken apart radio, magnifier, lamp
    for (i, (m, w)) in [("leather_dark", 0.11f32), ("leather", 0.1), ("canvas_olive", 0.095), ("linen_red", 0.1)].iter().enumerate() {
        b.at(t(-0.7, y + 0.017 + 0.035 * i as f32, -0.2) * ry(b_turn(i)), |b| {
            b.mat(m).cube(Vec3::ZERO, vec3(*w, 0.0165, w * 1.35), 0.003);
            b.mat("paper").cube(vec3(0.004, 0.0, 0.003), vec3(*w, 0.0125, w * 1.35), 0.0);
        });
    }
    b.scan_in("vintage_radio_transceiver", &[], 2600, ry(12.0), vec3(0.5, y + 0.11, -0.2), vec3(0.32, 0.12, 0.22));
    b.scan_in("circuit_board", &[], 350, ry(40.0), vec3(0.62, y + 0.02, 0.3), vec3(0.1, 0.02, 0.1));
    b.at(t(-0.42, y + 0.012, 0.3) * ry(-30.0) * rx(90.0), |b| {
        b.mat("brass").torus(Vec3::ZERO, Vec3::Z, 0.045, 0.005, 20, 6).cyl(vec3(0.05, 0.0, 0.0), vec3(0.15, 0.0, 0.0), 0.007, 0.009, 8);
    });
    b.scan_in("classic_laptop", &["=classic_laptop", "=classic_laptop_screen"], 1600, ry(8.0), vec3(-0.12, y + 0.13, -0.2), vec3(0.19, 0.13, 0.2));
    desk_lamp(b, t(-0.46, y, -0.3) * ry(20.0));
    b.mat("wood_handle").cyl(vec3(0.05, y + 0.005, 0.38), vec3(0.2, y + 0.005, 0.33), 0.004, 0.004, 6);
    b.mat("ceramic").at(t(0.72, y, 0.18), |b| {
        b.lathe(&[(0.033, 0.0), (0.036, 0.09), (0.032, 0.09), (0.029, 0.01), (0.0, 0.01)], 14, TAU).torus(vec3(0.045, 0.045, 0.0), Vec3::Z, 0.022, 0.004, 12, 5);
    });
    b.mat("wood").rough_plank(vec3(0.0, 0.2, 0.0), vec3(0.78, 0.012, 0.3), 0.3);
    b.scan_in("cardboard_box_01", &[], 200, ry(12.0), vec3(-0.4, 0.38, 0.0), vec3(0.22, 0.17, 0.2));
}

fn b_turn(i: usize) -> f32 {
    [4.0, -9.0, 14.0, -3.0][i % 4]
}

// --- machines ------------------------------------------------------------------------------

fn crusher_made(b: &mut B) {
    b.scan_fit("crusher", &[], 12000, ry(0.0), vec3(0.0, 0.895, 0.02), vec3(0.67, 0.895, 0.83));
    // Rollers in the throat, stones on them
    b.mat("rust_dark").bx([-0.3, 1.0, -0.17], [0.28, 1.05, 0.4], 0.0);
    for (z, a) in [(0.0f32, 0.0f32), (0.24, 14.0)] {
        b.mat("steel_dark").cyl(vec3(-0.27, 1.12, z), vec3(0.25, 1.12, z), 0.09, 0.09, 16);
        for k in 0..4 {
            for j in 0..8 {
                let q = (a + 45.0 * j as f32 + 22.0 * (k % 2) as f32).to_radians();
                let d = vec3(0.0, q.cos(), q.sin());
                let p = vec3(-0.2 + 0.13 * k as f32, 1.12, z) + d * 0.085;
                b.cyl(p, p + d * 0.035, 0.018, 0.007, 5);
            }
        }
    }
    for i in 0..16 {
        let (a, r) = (i as f32 * 2.4, 0.24 * (i as f32 / 16.0).sqrt());
        let s = b.rng.range(0.045, 0.085);
        b.mat(if i % 4 == 0 { "ore_iron" } else { "rock_dark" }).vary();
        crag(b, vec3(a.cos() * r - 0.01, 1.24 + r * 0.4, 0.115 + a.sin() * r), Vec3::splat(s), 0.3);
    }
    b.mat("rubble").at(t(0.0, 0.0, 0.62), |b| mound(b, 0.24, 0.16, 0.13, 0.04, 5));
}

fn crusher(b: &mut B) {
    b.mat("rust_dark");
    for s in [-1.0f32, 1.0] {
        b.bx([-0.72, 0.0, s * 0.5 - 0.06], [0.72, 0.12, s * 0.5 + 0.06], 0.008);
        for x in [-0.6f32, 0.6] {
            b.bx([x - 0.05, 0.12, s * 0.45 - 0.05], [x + 0.05, 0.72, s * 0.45 + 0.05], 0.006);
        }
    }
    b.mat("paint_yellow").bx([-0.6, 0.62, -0.55], [0.6, 1.25, 0.55], 0.02);
    for z in [-0.56f32, 0.56] {
        for x in [-0.4f32, 0.0, 0.4] {
            b.bx([x - 0.025, 0.65, z - 0.02], [x + 0.025, 1.22, z + 0.02], 0.004);
        }
    }
    // Hopper
    let ring = |w: f32, y: f32| vec![vec3(-w, y, w), vec3(w, y, w), vec3(w, y, -w), vec3(-w, y, -w)];
    b.mat("rust").loft(&[ring(0.42, 1.25), ring(0.76, 1.72), ring(0.76, 1.78)], true, false, 10.0).loft(&[ring(0.75, 1.78), ring(0.75, 1.72), ring(0.41, 1.25)], true, false, 10.0);
    b.mat("rust_dark").loft(&[ring(0.78, 1.75), ring(0.78, 1.79), ring(0.74, 1.79)], true, false, 10.0);
    for (x, a) in [(-0.2f32, 0.0f32), (0.2, 14.0)] {
        b.mat("steel_dark").cyl(vec3(x, 1.24, -0.4), vec3(x, 1.24, 0.4), 0.14, 0.14, 18);
        for k in 0..5 {
            for j in 0..10 {
                let q = (a + 36.0 * j as f32 + 18.0 * (k % 2) as f32).to_radians();
                let d = vec3(q.cos(), q.sin(), 0.0);
                let p = vec3(x, 1.24, -0.32 + 0.16 * k as f32) + d * 0.13;
                b.cyl(p, p + d * 0.05, 0.022, 0.008, 5);
            }
        }
    }
    for i in 0..18 {
        let (a, r) = (i as f32 * 2.4, 0.5 * (i as f32 / 18.0).sqrt());
        let s = b.rng.range(0.05, 0.11);
        b.mat(if i % 4 == 0 { "ore_iron" } else { "rock_dark" }).vary();
        crag(b, vec3(a.cos() * r, 1.4 + r * 0.45, a.sin() * r), Vec3::splat(s), 0.3);
    }
    // Drive: motor, belt, flywheel
    b.at(t(-0.68, 0.95, 0.12) * ry(-90.0), |b| {
        b.mat("rust").at(t(0.0, 0.0, 0.05), |b| gear(b, 0.27, 0.05, 26));
        b.mat("steel").cyl(Vec3::ZERO, Vec3::Z * 0.1, 0.045, 0.045, 12);
        b.at(t(-0.29, -0.2, 0.05), |b| gear(b, 0.1, 0.05, 10));
    });
    b.mat("paint_blue").cyl(vec3(-0.6, 0.42, -0.3), vec3(-0.12, 0.42, -0.3), 0.15, 0.15, 20);
    b.mat("steel_dark");
    for i in 0..6 {
        b.lathe_ring(vec3(-0.55 + 0.08 * i as f32, 0.42, -0.3), 0.158);
    }
    // Chute
    b.mat("sheet").at(t(0.0, 0.52, 0.42) * rx(38.0), |b| {
        b.bx([-0.3, -0.01, -0.2], [0.3, 0.0, 0.48], 0.0).bx([-0.31, -0.01, -0.2], [-0.3, 0.12, 0.48], 0.0).bx([0.3, -0.01, -0.2], [0.31, 0.12, 0.48], 0.0);
    });
    b.mat("rubble").at(t(0.0, 0.0, 0.62), |b| mound(b, 0.26, 0.16, 0.14, 0.04, 5));
    cabinet(b, "paint_grey", [0.62, 0.7, -0.1], [0.78, 1.2, 0.3]);
    b.at(t(0.785, 1.0, 0.1) * ry(90.0), |b| {
        buttons(b, t(0.0, 0.06, 0.0), 3, 2, 0.05);
        b.mat("plastic_red").cyl(vec3(0.0, -0.12, 0.0), vec3(0.0, -0.12, 0.03), 0.035, 0.035, 14);
    });
    hazard_strip(b, t(0.0, 1.17, 0.5835), 0.55, 0.045);
    sign(b, t(-0.2, 0.92, 0.5815), 0.12, 0.06, "danger");
}

trait Ring {
    fn lathe_ring(&mut self, c: Vec3, r: f32) -> &mut Self;
}
impl Ring for B {
    /// Cooling rib around an axis along x.
    fn lathe_ring(&mut self, c: Vec3, r: f32) -> &mut Self {
        self.cyl(c - Vec3::X * 0.006, c + Vec3::X * 0.006, r, r, 20)
    }
}

/// Drum, brick rim and stand are made; melt, lid, electrodes and what feeds them stand around it as before.
fn arc_furnace_made(b: &mut B) {
    b.mat("steel_dark").bx([-0.95, 0.0, -0.95], [0.95, 0.12, 0.95], 0.02);
    b.scan_fit("arc_furnace", &[], 4100, ry(0.0), vec3(0.0, 0.765, 0.0), vec3(0.715, 0.65, 0.65));
    b.mat("glow_orange").lathe(&[(0.46, 1.36), (0.0, 1.36)], 20, TAU);
    b.mat("paint_grey").lathe(&[(0.0, 1.5), (0.6, 1.5), (0.62, 1.52), (0.62, 1.58), (0.42, 1.7), (0.0, 1.72)], 28, TAU);
    for i in 0..3 {
        let a = i as f32 / 3.0 * TAU + 0.5;
        let p = vec3(a.cos() * 0.22, 0.0, a.sin() * 0.22);
        b.mat("ore_coal").cyl(p + Vec3::Y * 1.42, p + Vec3::Y * 2.2, 0.06, 0.06, 12);
        b.mat("glow_blue").cyl(p + Vec3::Y * 1.37, p + Vec3::Y * 1.43, 0.03, 0.061, 8);
        b.mat("copper").cyl(p + Vec3::Y * 1.95, p + Vec3::Y * 2.07, 0.09, 0.09, 12);
        b.mat("steel_dark").cyl(p + Vec3::Y * 2.01, vec3(p.x * 0.3, 2.01, -0.75), 0.028, 0.035, 6);
        hoses(b, "rubber", &[&[vec3(p.x * 0.3, 2.01, -0.75), vec3(p.x * 0.5, 1.75, -0.9), vec3(p.x, 1.1, -0.92), vec3(p.x, 0.6, -0.85)]], 0.024);
    }
    b.mat("paint_orange").bx([-0.12, 0.12, -0.95], [0.12, 2.15, -0.72], 0.02).bx([-0.3, 1.9, -0.86], [0.3, 2.1, -0.7], 0.02);
    // Spout, transformer, control desk
    b.mat("rust").at(t(0.0, 1.3, 0.58) * rx(20.0), |b| {
        b.bx([-0.1, -0.03, 0.0], [0.1, 0.0, 0.3], 0.006).bx([-0.12, -0.03, 0.0], [-0.1, 0.08, 0.3], 0.004).bx([0.1, -0.03, 0.0], [0.12, 0.08, 0.3], 0.004);
    });
    cabinet(b, "paint_grey", [-0.55, 0.12, -0.93], [-0.16, 1.0, -0.6]);
    vent(b, t(-0.555, 0.55, -0.76) * ry(-90.0), 0.12, 0.25);
    b.at(t(0.62, 0.12, 0.76), |b| {
        b.mat("paint_grey").bx([-0.2, 0.0, -0.12], [0.2, 0.72, 0.12], 0.012);
        b.at(t(0.0, 0.8, 0.02) * rx(-50.0), |b| {
            b.bx([-0.21, -0.14, -0.05], [0.21, 0.14, 0.0], 0.01);
            buttons(b, t(0.09, 0.0, 0.0), 3, 3, 0.055);
            gauge(b, t(-0.12, 0.04, 0.0), 0.05);
        });
    });
    hazard_strip(b, t(0.0, 0.06, 0.955), 0.9, 0.045);
    sign(b, t(0.145, 0.77, 0.522) * ry(15.0), 0.11, 0.055, "danger");
}

fn arc_furnace(b: &mut B) {
    b.mat("steel_dark").bx([-0.95, 0.0, -0.95], [0.95, 0.12, 0.95], 0.02);
    for s in [-1.0f32, 1.0] {
        b.mat("paint_orange").bx([s * 0.78 - 0.07, 0.12, -0.35], [s * 0.78 + 0.07, 1.05, 0.35], 0.02);
        b.mat("steel").cyl(vec3(s * 0.62, 0.92, 0.0), vec3(s * 0.9, 0.92, 0.0), 0.09, 0.09, 18);
    }
    b.mat("rust_dark").lathe(&[(0.0, 0.22), (0.42, 0.25), (0.6, 0.45), (0.64, 0.6), (0.64, 1.35), (0.67, 1.36), (0.67, 1.42), (0.5, 1.42), (0.5, 1.3)], 32, TAU);
    b.mat("steel_dark");
    for i in 0..12 {
        b.at(ry(30.0 * i as f32), |b| {
            b.bx([-0.025, 0.6, 0.63], [0.025, 1.34, 0.68], 0.004);
        });
    }
    b.mat("glow_orange").lathe(&[(0.5, 1.36), (0.0, 1.36)], 28, TAU);
    // Lid with three electrodes, raised a little
    b.mat("paint_grey").lathe(&[(0.0, 1.5), (0.6, 1.5), (0.62, 1.52), (0.62, 1.58), (0.42, 1.7), (0.0, 1.72)], 32, TAU);
    for i in 0..3 {
        let a = i as f32 / 3.0 * TAU + 0.5;
        let p = vec3(a.cos() * 0.22, 0.0, a.sin() * 0.22);
        b.mat("ore_coal").cyl(p + Vec3::Y * 1.42, p + Vec3::Y * 2.2, 0.06, 0.06, 16);
        b.mat("glow_blue").cyl(p + Vec3::Y * 1.37, p + Vec3::Y * 1.43, 0.03, 0.061, 12);
        b.mat("copper").cyl(p + Vec3::Y * 1.95, p + Vec3::Y * 2.07, 0.09, 0.09, 16);
        b.mat("steel_dark").cyl(p + Vec3::Y * 2.01, vec3(p.x * 0.3, 2.01, -0.75), 0.028, 0.035, 8);
        hoses(b, "rubber", &[&[vec3(p.x * 0.3, 2.01, -0.75), vec3(p.x * 0.5, 1.75, -0.9), vec3(p.x, 1.1, -0.92), vec3(p.x, 0.6, -0.85)]], 0.024);
    }
    b.mat("paint_orange").bx([-0.12, 0.12, -0.95], [0.12, 2.15, -0.72], 0.02).bx([-0.3, 1.9, -0.86], [0.3, 2.1, -0.7], 0.02);
    // Spout, transformer, control desk
    b.mat("rust").at(t(0.0, 1.3, 0.6) * rx(20.0), |b| {
        b.bx([-0.1, -0.03, 0.0], [0.1, 0.0, 0.3], 0.006).bx([-0.12, -0.03, 0.0], [-0.1, 0.08, 0.3], 0.004).bx([0.1, -0.03, 0.0], [0.12, 0.08, 0.3], 0.004);
    });
    cabinet(b, "paint_grey", [-0.55, 0.12, -0.93], [-0.16, 1.0, -0.6]);
    vent(b, t(-0.555, 0.55, -0.76) * ry(-90.0), 0.12, 0.25);
    b.at(t(0.62, 0.12, 0.72), |b| {
        b.mat("paint_grey").bx([-0.2, 0.0, -0.12], [0.2, 0.72, 0.12], 0.012);
        b.at(t(0.0, 0.8, 0.02) * rx(-50.0), |b| {
            b.bx([-0.21, -0.14, -0.05], [0.21, 0.14, 0.0], 0.01);
            buttons(b, t(0.09, 0.0, 0.0), 4, 4, 0.045);
            gauge(b, t(-0.12, 0.04, 0.0), 0.05);
        });
    });
    hazard_strip(b, t(0.0, 0.06, 0.955), 0.9, 0.045);
    sign(b, t(0.0, 0.92, 0.69), 0.14, 0.07, "danger");
}

fn machine_shop(b: &mut B) {
    // Lathe on the left, drill press at the right
    b.mat("paint_green");
    b.bx([-1.18, 0.0, -0.4], [-0.68, 0.72, 0.32], 0.02).bx([0.02, 0.0, -0.4], [0.4, 0.72, 0.32], 0.02);
    b.mat("steel_dark").bx([-1.2, 0.72, -0.44], [1.18, 0.78, 0.44], 0.01);
    b.mat("paint_green");
    legs(b, 1.08, 0.36, 0.72, 0.035, 0.004);
    b.mat("steel").bx([-1.1, 0.78, -0.12], [0.35, 0.86, -0.04], 0.004).bx([-1.1, 0.78, 0.06], [0.35, 0.86, 0.14], 0.004);
    b.mat("paint_green").bx([-1.15, 0.8, -0.22], [-0.72, 1.24, 0.2], 0.03);
    b.mat("steel").cyl(vec3(-0.72, 1.04, 0.0), vec3(-0.6, 1.04, 0.0), 0.12, 0.12, 24);
    b.mat("steel_dark");
    for i in 0..3 {
        let a = i as f32 / 3.0 * TAU + 0.4;
        b.at(t(-0.6, 1.04, 0.0) * rx(a.to_degrees()), |b| {
            b.bx([0.0, 0.03, -0.022], [0.035, 0.1, 0.022], 0.004);
        });
    }
    b.mat("steel_bright").cyl(vec3(-0.6, 1.04, 0.0), vec3(0.08, 1.04, 0.0), 0.026, 0.026, 14);
    b.mat("paint_green").bx([0.12, 0.86, -0.1], [0.34, 1.12, 0.1], 0.025);
    b.mat("steel").cyl(vec3(0.05, 1.04, 0.0), vec3(0.42, 1.04, 0.0), 0.035, 0.035, 14).cyl(vec3(0.03, 1.04, 0.0), vec3(0.08, 1.04, 0.0), 0.004, 0.03, 12);
    valve(b, vec3(0.42, 1.04, 0.0), Vec3::X, 0.08);
    // Carriage
    b.mat("steel_dark").bx([-0.38, 0.86, -0.16], [-0.14, 0.92, 0.24], 0.008).bx([-0.31, 0.92, 0.02], [-0.21, 1.0, 0.16], 0.006);
    b.mat("steel").bx([-0.27, 1.0, -0.02], [-0.25, 1.02, 0.12], 0.002);
    valve(b, vec3(-0.26, 0.84, 0.24), Vec3::Z, 0.07);
    b.mat("steel").cyl(vec3(-0.7, 0.8, 0.26), vec3(0.3, 0.8, 0.26), 0.012, 0.012, 8);
    b.at(t(-0.93, 1.1, 0.202), |b| {
        buttons(b, t(0.08, 0.05, 0.0), 2, 2, 0.05);
        gauge(b, t(-0.1, 0.04, 0.0), 0.045);
        sign(b, t(0.0, -0.17, 0.001), 0.09, 0.045, "danger");
    });
    for i in 0..5 {
        let y = 0.1 + 0.12 * i as f32;
        b.mat("paint_green").vary().bx([0.04, y, 0.32], [0.38, y + 0.11, 0.335], 0.004);
        b.mat("steel").bx([0.15, y + 0.07, 0.335], [0.27, y + 0.082, 0.36], 0.003);
    }
    b.scan_in("drill_press_01", &[], 4500, ry(0.0), vec3(0.82, 1.2, -0.06), vec3(0.32, 0.42, 0.36));
    // Swarf and stock
    for i in 0..14 {
        let p = vec3(b.rng.range(-0.5, 0.1), 0.785, b.rng.range(0.16, 0.4));
        b.mat("steel_bright").torus(p, vec3((i as f32).sin(), 0.3, (i as f32).cos()), 0.012, 0.0018, 9, 3);
    }
    b.mat("sheet").bx([-0.66, 0.12, -0.36], [0.0, 0.14, 0.3], 0.0);
    for i in 0..5 {
        b.mat(["steel", "copper", "rust", "steel", "brass"][i]).cyl(vec3(-0.62, 0.17, -0.25 + 0.09 * i as f32), vec3(-0.04, 0.17, -0.25 + 0.09 * i as f32), 0.026, 0.026, 10);
    }
    b.mat("paint_grey").bx([-1.15, 1.24, -0.4], [1.1, 1.32, -0.34], 0.006);
    b.at(t(-0.3, 1.3, -0.3) * rx(20.0), |b| {
        b.mat("steel_dark").bx([-0.35, 0.0, -0.05], [0.35, 0.05, 0.05], 0.01);
        b.mat("glow_white").bx([-0.33, -0.006, -0.03], [0.33, 0.0, 0.03], 0.0);
    });
    b.mat("paint_grey").bx([-1.12, 0.78, -0.4], [-1.06, 1.3, -0.35], 0.004).bx([1.02, 0.78, -0.4], [1.08, 1.3, -0.35], 0.004);
}

fn chem_lab(b: &mut B) {
    cabinet(b, "paint_white", [-0.98, 0.0, -0.44], [-0.1, 0.84, 0.44]);
    cabinet(b, "paint_white", [0.1, 0.0, -0.44], [0.98, 0.84, 0.44]);
    for (x0, x1) in [(-0.96f32, -0.54f32), (-0.53, -0.12), (0.12, 0.53), (0.54, 0.96)] {
        b.mat("paint_white").vary().bx([x0, 0.1, 0.44], [x1, 0.8, 0.455], 0.004);
        b.mat("steel").bx([(x0 + x1) * 0.5 - 0.06, 0.7, 0.455], [(x0 + x1) * 0.5 + 0.06, 0.715, 0.475], 0.003);
    }
    b.mat("ceramic").bx([-1.0, 0.84, -0.48], [1.0, 0.89, 0.48], 0.008);
    // Sink and tap
    b.mat("steel").bx([-0.95, 0.885, 0.0], [-0.6, 0.895, 0.36], 0.0);
    b.mat("plastic_black").bx([-0.92, 0.89, 0.03], [-0.63, 0.898, 0.33], 0.0);
    b.mat("steel").tube(&spline(&[vec3(-0.77, 0.89, -0.04), vec3(-0.77, 1.12, -0.04), vec3(-0.77, 1.2, 0.05), vec3(-0.77, 1.12, 0.14)], 4), 0.011, 8);
    b.scan_in("chemistry_set", &[], 5200, ry(0.0), vec3(0.12, 1.12, 0.12), vec3(0.62, 0.24, 0.3));
    // Shelf with bottles
    b.mat("paint_white").bx([-0.98, 0.89, -0.48], [-0.94, 1.6, -0.22], 0.004).bx([0.94, 0.89, -0.48], [0.98, 1.6, -0.22], 0.004).bx([-0.98, 0.89, -0.48], [0.98, 1.6, -0.465], 0.0);
    for y in [1.27f32, 1.57] {
        b.bx([-0.96, y, -0.47], [0.96, y + 0.018, -0.22], 0.003);
    }
    b.at(t(0.0, 1.289, 0.0), |b| glassware(b, -0.86, 0.86, -0.35, 15));
    b.at(t(0.0, 0.89, 0.0), |b| glassware(b, -0.5, 0.86, -0.38, 9));
    sign(b, t(-0.33, 0.62, 0.457), 0.07, 0.07, "biohazard");
    sign(b, t(0.33, 0.62, 0.457), 0.07, 0.07, "radiation");
}

fn electronics_bench_made(b: &mut B) {
    b.scan_fit("electronics_bench", &[], 5000, ry(0.0), vec3(0.0, 0.5685, 0.0), vec3(1.0, 0.5685, 0.48));
    // Light under the shelf
    b.mat("steel_dark").bx([-0.85, 1.07, -0.29], [0.85, 1.095, -0.21], 0.004);
    b.mat("glow_white").bx([-0.82, 1.064, -0.28], [0.82, 1.07, -0.22], 0.0);
    // Instruments on the shelf
    for (x, w, h, page) in [(-0.7f32, 0.15f32, 0.1f32, 1usize), (-0.28, 0.17, 0.11, 3), (0.62, 0.13, 0.09, 6)] {
        b.at(t(x, 1.113 + h + 0.03, -0.31), |b| {
            b.mat("plastic_tan").bx([-w - 0.03, -h - 0.03, -0.12], [w + 0.03, h + 0.02, 0.06], 0.01);
            monitor(b, t(-w * 0.28, 0.0, 0.062), w * 0.6, h * 0.75, page, "plastic_black");
            buttons(b, t(w * 0.72, 0.0, 0.062), 2, 4, 0.036);
        });
    }
    // Spools of wire
    for (i, m) in ["copper", "plastic_red", "plastic_blue", "copper"].iter().enumerate() {
        b.at(t(0.07 + 0.075 * i as f32, 1.163, -0.3), |b| {
            b.mat("plastic_black").cyl(vec3(-0.03, 0.0, 0.0), vec3(-0.025, 0.0, 0.0), 0.05, 0.05, 16).cyl(vec3(0.025, 0.0, 0.0), vec3(0.03, 0.0, 0.0), 0.05, 0.05, 16);
            b.mat(m).cyl(vec3(-0.025, 0.0, 0.0), vec3(0.025, 0.0, 0.0), 0.04, 0.04, 16);
        });
    }
    // What lies on the mat
    b.at(t(0.0, 0.719, 0.0), |b| {
        b.scan_in("circuit_board", &[], 700, ry(12.0), vec3(-0.08, 0.03, 0.18), vec3(0.17, 0.03, 0.17));
        b.scan_in("industrial_microscope", &[], 1700, ry(200.0), vec3(0.66, 0.18, 0.12), vec3(0.18, 0.18, 0.24));
        b.scan_in("retro_multimeter", &[], 1100, ry(-15.0), vec3(-0.33, 0.12, 0.12), vec3(0.12, 0.12, 0.12));
        desk_lamp(b, t(0.35, 0.0, -0.1) * ry(-30.0));
        for i in 0..18 {
            let p = vec3(b.rng.range(0.18, 0.38), 0.004, b.rng.range(0.15, 0.35));
            b.mat(["plastic_black", "copper", "ceramic", "plastic_blue"][i % 4]).cube(p, vec3(0.006, 0.004, 0.004), 0.001);
        }
    });
    // Soldering station
    b.at(t(-0.72, 0.719, 0.05), |b| {
        b.mat("plastic_blue").bx([-0.08, 0.0, -0.09], [0.08, 0.1, 0.09], 0.01);
        b.mat("screen").decal(vec3(-0.02, 0.065, 0.0905), vec3(0.035, 0.0, 0.0), vec3(0.0, 0.02, 0.0), screen(6));
        b.mat("plastic_black").cyl(vec3(0.05, 0.03, 0.09), vec3(0.05, 0.03, 0.105), 0.014, 0.012, 12);
        let spring: Vec<Vec3> = (0..50).map(|i| {
            let a = i as f32 / 10.0 * TAU;
            vec3(0.17 + a.cos() * 0.018, 0.05 + 0.002 * i as f32 + a.sin() * 0.012, 0.04 + 0.0012 * i as f32)
        }).collect();
        b.mat("steel").tube(&spring, 0.0016, 4).bx([0.12, 0.0, 0.0], [0.22, 0.01, 0.12], 0.003);
        b.mat("plastic_yellow").cyl(vec3(0.17, 0.12, 0.08), vec3(0.17, 0.2, 0.13), 0.011, 0.014, 10);
        hoses(b, "rubber", &[&[vec3(0.17, 0.2, 0.13), vec3(0.17, 0.24, 0.2), vec3(0.08, 0.03, 0.24), vec3(0.03, 0.02, 0.1)]], 0.004);
    });
}

fn electronics_bench(b: &mut B) {
    b.mat("steel_dark");
    legs(b, 0.94, 0.42, 0.74, 0.025, 0.003);
    b.mat("plastic_grey").bx([-1.0, 0.74, -0.48], [1.0, 0.78, 0.48], 0.008);
    b.mat("rubber").bx([-0.5, 0.78, -0.05], [0.4, 0.784, 0.42], 0.0);
    b.mat("steel_dark").bx([-0.98, 0.78, -0.47], [-0.95, 1.38, -0.44], 0.003).bx([0.95, 0.78, -0.47], [0.98, 1.38, -0.44], 0.003);
    b.mat("plastic_grey").bx([-0.98, 1.05, -0.47], [0.98, 1.07, -0.2], 0.004);
    b.mat("steel_dark").bx([-0.9, 1.34, -0.46], [0.9, 1.39, -0.32], 0.008);
    b.mat("glow_white").bx([-0.85, 1.334, -0.43], [0.85, 1.341, -0.35], 0.0);
    // Instruments on the shelf
    for (x, w, h, page) in [(-0.7f32, 0.15f32, 0.1f32, 1usize), (-0.28, 0.17, 0.11, 3), (0.62, 0.13, 0.09, 6)] {
        b.at(t(x, 1.07 + h + 0.03, -0.3), |b| {
            b.mat("plastic_tan").bx([-w - 0.03, -h - 0.03, -0.12], [w + 0.03, h + 0.02, 0.06], 0.01);
            monitor(b, t(-w * 0.28, 0.0, 0.062), w * 0.6, h * 0.75, page, "plastic_black");
            buttons(b, t(w * 0.72, 0.0, 0.062), 2, 4, 0.036);
        });
    }
    b.at(t(0.16, 1.07, -0.3), |b| {
        // Spools of wire
        for (i, m) in ["copper", "plastic_red", "plastic_blue", "copper"].iter().enumerate() {
            let x = -0.09 + 0.075 * i as f32;
            b.mat("plastic_black").cyl(vec3(x - 0.03, 0.05, 0.0), vec3(x - 0.025, 0.05, 0.0), 0.05, 0.05, 16).cyl(vec3(x + 0.025, 0.05, 0.0), vec3(x + 0.03, 0.05, 0.0), 0.05, 0.05, 16);
            b.mat(m).cyl(vec3(x - 0.025, 0.05, 0.0), vec3(x + 0.025, 0.05, 0.0), 0.04, 0.04, 16);
        }
    });
    b.scan_in("circuit_board", &[], 700, ry(12.0), vec3(-0.08, 0.8, 0.18), vec3(0.17, 0.03, 0.17));
    b.scan_in("industrial_microscope", &[], 2400, ry(200.0), vec3(0.66, 0.96, 0.12), vec3(0.18, 0.18, 0.24));
    // Soldering station
    b.at(t(-0.72, 0.78, 0.05), |b| {
        b.mat("plastic_blue").bx([-0.08, 0.0, -0.09], [0.08, 0.1, 0.09], 0.01);
        b.mat("screen").decal(vec3(-0.02, 0.065, 0.0905), vec3(0.035, 0.0, 0.0), vec3(0.0, 0.02, 0.0), screen(6));
        b.mat("plastic_black").cyl(vec3(0.05, 0.03, 0.09), vec3(0.05, 0.03, 0.105), 0.014, 0.012, 12);
        let spring: Vec<Vec3> = (0..50).map(|i| {
            let a = i as f32 / 10.0 * TAU;
            vec3(0.17 + a.cos() * 0.018, 0.05 + 0.002 * i as f32 + a.sin() * 0.012, 0.04 + 0.0012 * i as f32)
        }).collect();
        b.mat("steel").tube(&spring, 0.0016, 4).bx([0.12, 0.0, 0.0], [0.22, 0.01, 0.12], 0.003);
        b.mat("plastic_yellow").cyl(vec3(0.17, 0.12, 0.08), vec3(0.17, 0.2, 0.13), 0.011, 0.014, 10);
        hoses(b, "rubber", &[&[vec3(0.17, 0.2, 0.13), vec3(0.17, 0.24, 0.2), vec3(0.08, 0.03, 0.24), vec3(0.03, 0.02, 0.1)]], 0.004);
    });
    b.at(t(0.28, 0.784, 0.25), |b| {
        for i in 0..18 {
            let p = vec3(b.rng.range(-0.1, 0.1), 0.004, b.rng.range(-0.1, 0.1));
            b.mat(["plastic_black", "copper", "ceramic", "plastic_blue"][i % 4]).cube(p, vec3(0.006, 0.004, 0.004), 0.001);
        }
    });
    desk_lamp(b, t(0.35, 0.78, -0.12) * ry(-30.0));
    b.scan_in("retro_multimeter", &[], 1800, ry(-15.0), vec3(-0.33, 0.9, 0.12), vec3(0.12, 0.12, 0.12));
    // Drawers under the top
    for i in 0..4 {
        for x in [0.55f32, 0.77] {
            let y = 0.28 + 0.112 * i as f32;
            b.mat("plastic_blue").bx([x - 0.1, y, -0.1], [x + 0.1, y + 0.105, 0.4], 0.006);
            b.mat("plastic_white").bx([x - 0.03, y + 0.06, 0.4], [x + 0.03, y + 0.075, 0.415], 0.002);
        }
    }
}

/// The case is made; gantry, print, lights and controls are put into it.
fn fabricator_made(b: &mut B) {
    b.scan_fit("fabricator", &[], 5000, ry(0.0), vec3(0.0, 1.09, 0.0), vec3(1.0, 1.09, 0.78));
    // The made roof has slits
    b.mat("composite_white").bx([-0.93, 2.02, -0.7], [0.93, 2.05, 0.65], 0.0);
    b.mat("glow_cyan").bx([-0.6, 0.76, 0.7], [-0.588, 1.86, 0.72], 0.0).bx([0.588, 0.76, 0.7], [0.6, 1.86, 0.72], 0.0).bx([-0.5, 1.85, -0.4], [0.5, 1.865, -0.36], 0.0).bx([-0.5, 1.85, 0.4], [0.5, 1.865, 0.44], 0.0);
    b.mat("steel_dark");
    for s in [-1.0f32, 1.0] {
        b.cyl(vec3(s * 0.53, 0.7, -0.4), vec3(s * 0.53, 1.88, -0.4), 0.02, 0.02, 8).cyl(vec3(s * 0.53, 0.7, 0.45), vec3(s * 0.53, 1.88, 0.45), 0.02, 0.02, 8);
        b.cube(vec3(s * 0.53, 1.42, 0.02), vec3(0.035, 0.04, 0.5), 0.008);
    }
    b.cube(vec3(0.0, 1.42, 0.05), vec3(0.52, 0.03, 0.04), 0.008);
    b.mat("composite").cube(vec3(0.12, 1.38, 0.05), vec3(0.09, 0.12, 0.09), 0.02);
    b.mat("copper").cyl(vec3(0.12, 1.26, 0.05), vec3(0.12, 1.2, 0.05), 0.03, 0.006, 12);
    b.mat("glow_cyan").sphere(vec3(0.12, 1.195, 0.05), Vec3::splat(0.014), 8);
    hoses(b, "rubber", &[&[vec3(0.12, 1.5, 0.05), vec3(0.1, 1.72, -0.1), vec3(-0.3, 1.76, -0.3), vec3(-0.4, 1.88, -0.3)], &[vec3(0.16, 1.5, 0.02), vec3(0.3, 1.74, -0.2), vec3(0.42, 1.88, -0.3)]], 0.014);
    // Half printed part, layers visible
    for i in 0..9 {
        let f = i as f32 / 9.0;
        b.mat("composite").at(t(0.08, 0.713 + 0.052 * i as f32, 0.02), |b| layer(b, 0.24 - 0.09 * f, 0.044));
    }
    monitor(b, t(0.36, 0.36, 0.774), 0.2, 0.14, 4, "composite_dark");
    buttons(b, t(-0.02, 0.36, 0.764), 3, 3, 0.06);
    sign(b, t(0.0, 1.965, 0.752), 0.2, 0.05, "atlas");
    vent(b, t(-1.0, 0.9, -0.28) * ry(-90.0), 0.4, 0.2);
}

fn fabricator(b: &mut B) {
    b.mat("composite_dark").bx([-0.98, 0.0, -0.78], [0.98, 0.62, 0.78], 0.04);
    b.mat("composite_white");
    for x in [-0.86f32, 0.86] {
        b.bx([x - 0.12, 0.6, -0.76], [x + 0.12, 2.08, 0.74], 0.04);
    }
    b.bx([-0.98, 1.92, -0.78], [0.98, 2.18, 0.78], 0.05).bx([-0.8, 0.6, -0.76], [0.8, 2.0, -0.68], 0.0);
    // Build chamber
    b.mat("steel").bx([-0.62, 0.62, -0.5], [0.62, 0.66, 0.55], 0.01);
    b.mat("glow_cyan").bx([-0.74, 0.7, 0.7], [-0.725, 1.9, 0.72], 0.0).bx([0.725, 0.7, 0.7], [0.74, 1.9, 0.72], 0.0).bx([-0.6, 1.905, -0.4], [0.6, 1.92, -0.36], 0.0).bx([-0.6, 1.905, 0.4], [0.6, 1.92, 0.44], 0.0);
    b.mat("steel_dark");
    for s in [-1.0f32, 1.0] {
        b.cyl(vec3(s * 0.68, 0.66, -0.4), vec3(s * 0.68, 1.92, -0.4), 0.02, 0.02, 10).cyl(vec3(s * 0.68, 0.66, 0.45), vec3(s * 0.68, 1.92, 0.45), 0.02, 0.02, 10);
        b.cube(vec3(s * 0.68, 1.42, 0.02), vec3(0.04, 0.04, 0.5), 0.008);
    }
    b.cube(vec3(0.0, 1.42, 0.05), vec3(0.66, 0.03, 0.04), 0.008);
    b.mat("composite").cube(vec3(0.12, 1.38, 0.05), vec3(0.09, 0.12, 0.09), 0.02);
    b.mat("copper").cyl(vec3(0.12, 1.26, 0.05), vec3(0.12, 1.18, 0.05), 0.03, 0.006, 12);
    b.mat("glow_cyan").sphere(vec3(0.12, 1.165, 0.05), Vec3::splat(0.014), 8);
    hoses(b, "rubber", &[&[vec3(0.12, 1.5, 0.05), vec3(0.1, 1.75, -0.1), vec3(-0.3, 1.8, -0.3), vec3(-0.4, 1.92, -0.3)], &[vec3(0.16, 1.5, 0.02), vec3(0.3, 1.78, -0.2), vec3(0.42, 1.92, -0.3)]], 0.014);
    // Half printed part, layers visible
    for i in 0..13 {
        let f = i as f32 / 13.0;
        b.mat("composite").at(t(0.08, 0.68 + 0.036 * i as f32, 0.02), |b| layer(b, 0.24 - 0.09 * f, 0.03));
    }
    // Front desk
    b.at(t(0.45, 0.62, 0.78), |b| {
        b.mat("composite_dark").at(rx(-35.0), |b| {
            b.bx([-0.42, -0.02, -0.12], [0.42, 0.04, 0.08], 0.012);
        });
    });
    monitor(b, t(0.6, 0.38, 0.785), 0.2, 0.14, 4, "composite_dark");
    buttons(b, t(0.2, 0.38, 0.782), 5, 4, 0.05);
    vent(b, t(-0.5, 0.35, 0.784), 0.32, 0.14);
    sign(b, t(0.0, 2.05, 0.782), 0.28, 0.07, "atlas");
    for s in [-1.0f32, 1.0] {
        vent(b, t(s * 0.984, 1.3, -0.2) * ry(s * 90.0), 0.3, 0.3);
    }
    for i in 0..3 {
        let x = -0.55 + 0.24 * i as f32;
        b.mat(["composite_dark", "copper", "plastic_yellow"][i]).cyl(vec3(x, 2.17, -0.45), vec3(x, 2.21, -0.45), 0.1, 0.1, 20);
    }
}

/// Ring, one printed layer.
fn layer(b: &mut B, r: f32, h: f32) {
    b.lathe(&[(r * 0.5, 0.0), (r, 0.004), (r, h), (r * 0.5, h + 0.004), (r * 0.5, 0.0)], 24, TAU);
}

fn arm(b: &mut B, base: Affine3A, bend: [f32; 3], tool: &str) {
    b.at(base, |b| {
        b.mat("steel_dark").lathe(&[(0.2, 0.0), (0.2, 0.05), (0.15, 0.07), (0.15, 0.16), (0.0, 0.16)], 24, TAU);
        b.mat("paint_orange").bx([-0.11, 0.14, -0.09], [0.11, 0.4, 0.09], 0.03);
        b.mat("steel_dark").cyl(vec3(-0.14, 0.34, 0.0), vec3(0.14, 0.34, 0.0), 0.075, 0.075, 18);
        b.at(t(0.0, 0.34, 0.0) * rx(bend[0]), |b| {
            b.mat("paint_orange").bx([-0.055, 0.0, -0.06], [0.055, 0.56, 0.06], 0.025);
            b.mat("steel_dark").cyl(vec3(-0.1, 0.56, 0.0), vec3(0.1, 0.56, 0.0), 0.06, 0.06, 16);
            hoses(b, "rubber", &[&[vec3(0.07, 0.02, -0.05), vec3(0.1, 0.25, -0.12), vec3(0.08, 0.52, -0.08), vec3(0.06, 0.7, 0.04)]], 0.012);
            b.at(t(0.0, 0.56, 0.0) * rx(bend[1]), |b| {
                b.mat("paint_orange").bx([-0.045, -0.02, -0.05], [0.045, 0.42, 0.045], 0.02);
                b.mat("steel_dark").cyl(vec3(-0.06, 0.44, 0.0), vec3(0.06, 0.44, 0.0), 0.04, 0.04, 14);
                b.at(t(0.0, 0.44, 0.0) * rx(bend[2]), |b| {
                    b.mat("steel").cyl(Vec3::ZERO, Vec3::Y * 0.1, 0.03, 0.03, 12);
                    if tool == "grip" {
                        for s in [-1.0f32, 1.0] {
                            b.mat("steel_dark").tube(&[vec3(s * 0.02, 0.1, 0.0), vec3(s * 0.055, 0.14, 0.0), vec3(s * 0.035, 0.21, 0.0)], 0.011, 6);
                        }
                    } else {
                        b.mat("copper").cyl(Vec3::Y * 0.1, Vec3::Y * 0.2, 0.015, 0.004, 10);
                        b.mat("glow_blue").sphere(Vec3::Y * 0.205, Vec3::splat(0.012), 8);
                    }
                });
            });
        });
    });
}

fn assembler(b: &mut B) {
    b.mat("steel_dark").bx([-1.38, 0.0, -1.18], [1.38, 0.14, 1.18], 0.02);
    b.mat("tread").bx([-1.34, 0.14, -1.14], [1.34, 0.15, 1.14], 0.0);
    // Cage
    b.mat("paint_yellow");
    for x in [-1.33f32, 1.33] {
        for z in [-1.13f32, 1.13] {
            b.bx([x - 0.045, 0.14, z - 0.045], [x + 0.045, 2.36, z + 0.045], 0.006);
        }
        b.bx([x - 0.04, 2.28, -1.13], [x + 0.04, 2.36, 1.13], 0.006).bx([x - 0.03, 1.02, -1.1], [x + 0.03, 1.08, 1.1], 0.004);
    }
    for z in [-1.13f32, 1.13] {
        b.bx([-1.33, 2.28, z - 0.04], [1.33, 2.36, z + 0.04], 0.006);
    }
    b.bx([-1.33, 1.02, -1.16], [1.33, 1.08, -1.1], 0.004);
    for (m, w) in [(t(-1.33, 1.68, 0.0) * ry(90.0), 1.08f32), (t(1.33, 1.68, 0.0) * ry(90.0), 1.08), (t(0.0, 1.68, -1.13), 1.28)] {
        b.at(m, |b| {
            let (h, u, v) = (0.59, w * 2.0, 1.2);
            b.mat("chainlink").card([vec3(-w, -h, 0.0), vec3(w, -h, 0.0), vec3(w, h, 0.0), vec3(-w, h, 0.0)], [vec2(0.0, v), vec2(u, v), vec2(u, 0.0), vec2(0.0, 0.0)], None);
        });
    }
    // Bed, belt through the middle
    b.mat("paint_grey").bx([-0.95, 0.14, -0.35], [0.95, 0.72, 0.35], 0.02);
    b.mat("rubber").bx([-1.3, 0.72, -0.28], [1.3, 0.76, 0.28], 0.01);
    for i in 0..14 {
        let x = -1.24 + 0.19 * i as f32;
        b.mat("steel").cyl(vec3(x, 0.69, -0.32), vec3(x, 0.69, 0.32), 0.028, 0.028, 8);
    }
    for (x, s) in [(-0.75f32, 1.0f32), (-0.1, 0.8), (0.55, 1.1)] {
        b.mat("composite").bx([x - 0.12 * s, 0.76, -0.1], [x + 0.12 * s, 0.76 + 0.1 * s, 0.1], 0.015);
        b.mat("copper").cyl(vec3(x, 0.76 + 0.1 * s, 0.0), vec3(x, 0.81 + 0.1 * s, 0.0), 0.04, 0.04, 14);
    }
    if made("assembler_arm") {
        // Each reaches 0.97 m from the middle of its foot, to one of the parts on the belt
        for (x, z, turn, weld) in [(0.93f32, -0.72f32, -23.0f32, true), (-0.3, 0.72, 208.0, false)] {
            b.at(t(x, 0.15, z) * ry(turn), |b| {
                b.scan_fit("assembler_arm", &[], 2500, ry(0.0), vec3(0.0, 0.76, 0.35), vec3(0.337, 0.76, 0.715));
                if weld {
                    b.mat("copper").cyl(vec3(0.0, 0.74, 0.97), vec3(0.0, 0.655, 0.97), 0.015, 0.004, 8);
                    b.mat("glow_blue").sphere(vec3(0.0, 0.65, 0.97), Vec3::splat(0.012), 8);
                }
            });
        }
    } else {
        arm(b, t(-0.6, 0.15, -0.78), [32.0, 78.0, 62.0], "grip");
        arm(b, t(0.6, 0.15, -0.78) * ry(-12.0), [20.0, 92.0, 60.0], "weld");
        arm(b, t(0.05, 0.15, 0.82) * ry(188.0), [26.0, 88.0, 58.0], "grip");
    }
    // Overhead rail, lights, console
    b.mat("steel_dark").bx([-1.3, 2.12, -0.08], [1.3, 2.24, 0.08], 0.01).bx([-0.3, 1.9, -0.12], [0.05, 2.12, 0.12], 0.02);
    b.mat("glow_white").bx([-1.0, 2.24, 0.4], [1.0, 2.255, 0.46], 0.0);
    b.at(t(1.02, 0.14, 0.95), |b| {
        b.mat("composite_dark").bx([-0.2, 0.0, -0.12], [0.2, 0.86, 0.12], 0.015);
        monitor(b, t(0.0, 1.06, 0.06) * rx(-18.0), 0.19, 0.14, 4, "composite_dark");
        b.at(t(0.0, 0.86, 0.02) * rx(-70.0), |b| buttons(b, t(0.0, 0.0, 0.01), 6, 3, 0.045));
    });
    for (x, m) in [(-1.33f32, "glow_green"), (1.33, "glow_orange")] {
        b.mat("steel_dark").cyl(vec3(x, 2.36, 1.13), vec3(x, 2.39, 1.13), 0.03, 0.03, 10);
        b.mat(m).cyl(vec3(x, 2.39, 1.13), vec3(x, 2.46, 1.13), 0.027, 0.027, 12);
    }
    hazard_strip(b, t(0.0, 0.07, 1.182), 1.3, 0.05);
}

fn research_terminal_made(b: &mut B) {
    b.scan_fit("research_terminal", &[], 7500, ry(0.0), vec3(0.0, 0.88, 0.0), vec3(0.62, 0.88, 0.36));
    // Pages just before the glass, which leans back; the wings turn inwards
    for (x, z, w, h, turn, page) in [(0.0f32, -0.007f32, 0.325f32, 0.27f32, 0.0f32, 0usize), (-0.4975, 0.029, 0.085, 0.265, -0.483, 1), (0.49, 0.025, 0.085, 0.265, 0.48, 7)] {
        b.mat("screen").decal(vec3(x, 1.41, z), vec3(w, 0.0, turn * w), vec3(0.0, h, -0.14 * h), screen(page));
    }
    b.mat("composite_dark").bx([-0.28, 1.742, -0.1], [0.28, 1.76, -0.02], 0.004);
    b.mat("glow_white").bx([-0.26, 1.736, -0.045], [0.26, 1.742, -0.025], 0.0);
    b.mat("glow_cyan").bx([-0.15, 0.075, 0.032], [0.15, 0.09, 0.038], 0.0);
    b.mat("glow_green").cyl(vec3(0.13, 0.7, 0.032), vec3(0.13, 0.7, 0.04), 0.01, 0.01, 10);
    sign(b, t(0.0, 0.5, 0.0365), 0.12, 0.03, "atlas");
}

fn research_terminal(b: &mut B) {
    b.mat("composite_dark").bx([-0.58, 0.0, -0.36], [0.58, 0.1, 0.36], 0.02);
    b.mat("composite_white").bx([-0.5, 0.1, -0.28], [0.5, 0.78, 0.12], 0.03);
    b.at(t(0.0, 0.82, 0.14) * rx(-68.0), |b| {
        b.mat("composite_dark").bx([-0.56, -0.2, -0.04], [0.56, 0.2, 0.0], 0.015);
        for r in 0..4 {
            for c in 0..13 {
                b.mat("plastic_grey").cube(vec3(-0.2 + 0.034 * c as f32, -0.1 + 0.036 * r as f32, 0.004), vec3(0.014, 0.014, 0.006), 0.003);
            }
        }
        buttons(b, t(-0.4, -0.02, 0.0), 4, 4, 0.045);
        b.mat("steel").cyl(vec3(0.42, 0.0, 0.0), vec3(0.42, 0.0, 0.02), 0.05, 0.045, 20);
    });
    b.mat("composite_dark").bx([-0.08, 0.78, -0.26], [0.08, 1.3, -0.16], 0.02);
    monitor(b, t(0.0, 1.38, -0.12) * rx(-6.0), 0.36, 0.3, 0, "composite_dark");
    for (s, p) in [(-1.0f32, 1usize), (1.0, 7)] {
        monitor(b, t(s * 0.47, 1.36, 0.0) * ry(-s * 38.0) * rx(-6.0), 0.13, 0.26, p, "composite_dark");
    }
    b.mat("glow_cyan").bx([-0.46, 0.14, 0.121], [0.46, 0.155, 0.126], 0.0);
    b.mat("composite_white").at(t(0.0, 1.73, -0.12), |b| {
        b.bx([-0.3, -0.015, -0.06], [0.3, 0.03, 0.1], 0.012);
    });
    b.mat("glow_white").bx([-0.26, 1.708, -0.06], [0.26, 1.716, -0.04], 0.0);
    sign(b, t(0.0, 0.5, 0.122), 0.2, 0.05, "atlas");
    vent(b, t(0.0, 0.3, 0.122), 0.36, 0.08);
    hoses(b, "rubber", &[&[vec3(0.05, 1.1, -0.24), vec3(0.2, 0.9, -0.34), vec3(0.3, 0.4, -0.33), vec3(0.3, 0.12, -0.3)], &[vec3(-0.03, 1.1, -0.24), vec3(-0.22, 0.8, -0.35), vec3(-0.25, 0.12, -0.3)]], 0.013);
    b.mat("glow_green").cyl(vec3(0.46, 0.7, 0.12), vec3(0.46, 0.7, 0.128), 0.012, 0.012, 10);
}

fn console_panel(b: &mut B) {
    b.mat("paint_grey").bx([-0.78, 0.0, -0.36], [0.78, 0.72, 0.28], 0.02);
    b.mat("steel_dark").bx([-0.74, 0.0, 0.28], [0.74, 0.08, 0.3], 0.0);
    b.at(t(0.0, 0.76, 0.22) * rx(-62.0), |b| {
        b.mat("paint_grey").bx([-0.79, -0.2, -0.05], [0.79, 0.24, 0.0], 0.012);
        buttons(b, t(-0.5, 0.05, 0.0), 8, 4, 0.05);
        buttons(b, t(0.48, 0.08, 0.0), 9, 3, 0.05);
        for i in 0..5 {
            let x = -0.16 + 0.08 * i as f32;
            b.mat("plastic_black").bx([x - 0.006, -0.12, 0.0], [x + 0.006, 0.16, 0.002], 0.0);
            let y = b.rng.range(-0.1, 0.12);
            b.mat("steel").cube(vec3(x, y, 0.012), vec3(0.018, 0.01, 0.012), 0.003);
        }
        b.mat("plastic_red").cyl(vec3(0.66, -0.1, 0.0), vec3(0.66, -0.1, 0.03), 0.035, 0.035, 16);
    });
    b.mat("paint_grey").at(t(0.0, 0.95, -0.2) * rx(-12.0), |b| {
        b.bx([-0.78, -0.12, -0.12], [0.78, 0.26, 0.06], 0.015);
        monitor(b, t(-0.5, 0.07, 0.066), 0.2, 0.13, 5, "plastic_black");
        monitor(b, t(0.0, 0.07, 0.066), 0.2, 0.13, 1, "plastic_black");
        for i in 0..3 {
            gauge(b, t(0.36 + 0.14 * i as f32, 0.13, 0.062), 0.055);
        }
        buttons(b, t(0.5, -0.02, 0.062), 8, 2, 0.05);
    });
    for x in [-0.4f32, 0.4] {
        b.mat("paint_grey").vary().bx([x - 0.34, 0.12, 0.28], [x + 0.34, 0.6, 0.292], 0.005);
        vent(b, t(x, 0.22, 0.296), 0.2, 0.05);
        b.mat("steel_dark").cube(vec3(x + 0.28, 0.4, 0.3), vec3(0.014, 0.04, 0.01), 0.004);
    }
    sign(b, t(-0.4, 0.45, 0.294), 0.12, 0.06, "danger");
}

fn server_rack_made(b: &mut B) {
    b.scan_fit("server_rack", &[], 10000, ry(0.0), vec3(0.0, 1.0, -0.01), vec3(0.35, 1.0, 0.44));
    b.mat("steel_dark").bx([-0.32, 1.972, -0.42], [0.32, 1.984, 0.4], 0.0);
    // Lamps on the units that still run
    for y in [1.82f32, 1.73, 1.635, 1.43, 1.32, 1.03, 0.945, 0.84, 0.64, 0.54, 0.37, 0.28] {
        for x in [0.12f32, 0.145, 0.17, 0.195] {
            if b.rng.f() < 0.6 {
                let m = ["glow_green", "glow_green", "glow_orange", "glow_red"][b.rng.below(4)];
                b.mat(m).cube(vec3(x, y, 0.301), vec3(0.005, 0.005, 0.003), 0.0);
            }
        }
    }
    sign(b, t(0.0, 1.968, 0.4155), 0.08, 0.02, "atlas");
}

fn server_rack(b: &mut B) {
    b.mat("composite_dark").bx([-0.35, 0.0, -0.45], [-0.31, 2.0, 0.43], 0.005).bx([0.31, 0.0, -0.45], [0.35, 2.0, 0.43], 0.005).bx([-0.35, 1.94, -0.45], [0.35, 2.0, 0.43], 0.005).bx([-0.35, 0.0, -0.45], [0.35, 0.08, 0.43], 0.005).bx([-0.31, 0.08, -0.45], [0.31, 1.94, -0.43], 0.0);
    let mut y = 0.1;
    let mut i = 0;
    while y < 1.86 {
        let h = [0.085f32, 0.045, 0.13][b.rng.below(3)];
        let out = if i == 5 { 0.12 } else { 0.0 };
        if b.rng.f() < 0.88 {
            b.mat(["steel_dark", "plastic_black", "composite"][i % 3]).bx([-0.3, y, -0.38], [0.3, y + h - 0.006, 0.38 + out], 0.003);
            let n = 6;
            for k in 0..n {
                let x = -0.24 + 0.075 * k as f32;
                b.mat("plastic_black").bx([x - 0.03, y + 0.008, 0.38 + out], [x + 0.03, y + h - 0.014, 0.386 + out], 0.0);
                if b.rng.f() < 0.35 {
                    let m = ["glow_green", "glow_green", "glow_orange", "glow_red"][b.rng.below(4)];
                    b.mat(m).cube(vec3(x + 0.022, y + 0.018, 0.388 + out), vec3(0.004, 0.004, 0.002), 0.0);
                }
            }
            b.mat("steel").bx([0.24, y + 0.01, 0.38 + out], [0.25, y + h - 0.016, 0.402 + out], 0.0);
        }
        y += h;
        i += 1;
    }
    for k in 0..8 {
        let (x0, y0, y1) = (b.rng.range(-0.25, 0.25), b.rng.range(0.4, 1.8), b.rng.range(0.1, 1.2));
        let m = ["plastic_blue", "plastic_yellow", "rubber", "plastic_red"][k % 4];
        hoses(b, m, &[&[vec3(x0, y0, 0.385), vec3(x0 + 0.03, y0 - 0.03, 0.43), vec3(0.28, (y0 + y1) * 0.5, 0.42), vec3(0.26, y1, 0.4)]], 0.005);
    }
    sign(b, t(0.0, 1.97, 0.4315), 0.1, 0.025, "atlas");
}

fn vending_machine(b: &mut B) {
    b.mat("paint_red").bx([-0.45, 0.05, -0.4], [0.45, 1.9, 0.33], 0.02);
    b.mat("steel_dark").bx([-0.42, 0.0, -0.36], [0.42, 0.06, 0.3], 0.0);
    b.mat("paint_red").bx([-0.45, 0.05, 0.33], [0.45, 0.32, 0.4], 0.015).bx([-0.45, 1.84, 0.33], [0.45, 1.9, 0.4], 0.01).bx([-0.45, 0.3, 0.33], [-0.41, 1.86, 0.4], 0.008).bx([0.41, 0.3, 0.33], [0.45, 1.86, 0.4], 0.008);
    sign(b, t(0.0, 1.08, 0.345), 0.41, 0.76, "vending");
    b.mat("plastic_black").bx([-0.32, 0.36, 0.34], [0.14, 0.5, 0.35], 0.004);
    b.mat("steel").bx([-0.32, 0.49, 0.345], [0.14, 0.52, 0.365], 0.005);
    b.at(t(0.31, 1.15, 0.35), |b| {
        b.mat("steel").bx([-0.06, -0.24, 0.0], [0.06, 0.2, 0.02], 0.006);
        for i in 0..12 {
            b.mat("plastic_black").cube(vec3(-0.032 + 0.032 * (i % 3) as f32, 0.14 - 0.034 * (i / 3) as f32, 0.022), vec3(0.012, 0.012, 0.005), 0.003);
        }
        b.mat("plastic_black").bx([-0.035, -0.08, 0.018], [0.035, -0.07, 0.022], 0.0).bx([-0.03, -0.2, 0.012], [0.03, -0.13, 0.022], 0.004);
        b.mat("glow_red").cube(vec3(0.03, -0.04, 0.021), vec3(0.008, 0.005, 0.003), 0.0);
    });
    // Smashed glass
    b.mat("glass").at(t(-0.1, 0.0, 0.392), |b| {
        b.extrude(&[vec2(-0.3, 0.55), vec2(0.28, 0.55), vec2(0.3, 0.9), vec2(0.1, 0.72), vec2(-0.05, 0.98), vec2(-0.12, 0.7), vec2(-0.3, 1.2)], 0.005, 0.0);
        b.extrude(&[vec2(0.3, 1.82), vec2(-0.3, 1.82), vec2(-0.3, 1.5), vec2(-0.1, 1.72), vec2(0.12, 1.45), vec2(0.3, 1.62)], 0.005, 0.0);
    });
    for (x, a) in [(0.25f32, 20.0f32), (-0.1, 75.0)] {
        b.mat("plastic_red").at(t(x, 0.035, 0.52) * ry(a), |b| {
            b.cyl(Vec3::X * -0.06, Vec3::X * 0.06, 0.032, 0.032, 14);
        });
    }
}

fn hospital_bed(b: &mut B) {
    b.mat("paint_white");
    for s in [-1.0f32, 1.0] {
        b.tube(&[vec3(s * 0.44, 0.42, -1.0), vec3(s * 0.44, 0.42, 1.0)], 0.022, 8);
        for z in [-0.75f32, 0.75] {
            b.tube(&[vec3(s * 0.4, 0.42, z), vec3(s * 0.4, 0.1, z)], 0.018, 8);
        }
    }
    for (z, h) in [(-1.02f32, 0.98f32), (1.02, 0.78)] {
        b.tube(&spline(&[vec3(-0.44, 0.35, z), vec3(-0.44, h - 0.1, z), vec3(-0.36, h, z), vec3(0.36, h, z), vec3(0.44, h - 0.1, z), vec3(0.44, 0.35, z)], 4), 0.02, 8);
        for i in 0..5 {
            b.cyl(vec3(-0.28 + 0.14 * i as f32, 0.42, z), vec3(-0.28 + 0.14 * i as f32, h, z), 0.009, 0.009, 6);
        }
        b.cyl(vec3(-0.44, 0.42, z), vec3(0.44, 0.42, z), 0.018, 0.018, 8);
    }
    for (x, z) in [(-0.4f32, -0.75f32), (0.4, -0.75), (-0.4, 0.75), (0.4, 0.75)] {
        b.mat("rubber").cyl(vec3(x - 0.014, 0.055, z + 0.02), vec3(x + 0.014, 0.055, z + 0.02), 0.055, 0.055, 16);
        b.mat("steel").cube(vec3(x, 0.1, z), vec3(0.022, 0.02, 0.03), 0.004);
    }
    mattress(b, 0.41, 0.98, 0.44, 0.13, "linen", 28.0);
    b.mat("steel");
    for y in [0.62f32, 0.74] {
        b.cyl(vec3(0.46, y, -0.5), vec3(0.46, y, 0.35), 0.01, 0.01, 7);
    }
    for z in [-0.5f32, 0.35] {
        b.cyl(vec3(0.46, 0.42, z), vec3(0.46, 0.75, z), 0.011, 0.011, 7);
    }
    b.mat("label").decal(vec3(0.0, 0.62, 1.045), vec3(0.1, 0.0, 0.0), vec3(0.0, 0.14, 0.0), label("paper"));
}

/// Mattress with a dent, a pillow and a rumpled blanket. The head is at -z.
fn mattress(b: &mut B, w: f32, l: f32, y: f32, h: f32, cloth: &str, stripes: f32) {
    if made("mattress") {
        b.scan_fit("mattress", &[], 5000, ry(-90.0), vec3(0.0, y + h - 0.045, 0.0), vec3(w + 0.01, 0.144, l));
        return;
    }
    b.mat("linen").vary();
    let top = |x: f32, z: f32| y + h - 0.02 * (1.0 - (x / w).powi(2)).max(0.0) * (z * 2.2 + 0.6).cos().max(0.0) + 0.004 * (z * stripes).sin();
    b.bx([-w, y, -l], [w, y + h - 0.03, l], 0.03);
    b.sheet(14, 26, vec2(w * 2.0, l * 2.0), |u, v| {
        let (x, z) = ((u - 0.5) * 2.0 * w, (0.5 - v) * 2.0 * l);
        let edge = ((1.0 - (x / w).abs()).min((1.0 - (z / l).abs()) * l / w) * 9.0).clamp(0.0, 1.0);
        vec3(x * 0.995, top(x, z) - 0.05 * (1.0 - edge).powi(2), z * 0.998)
    });
    b.at(t(0.02, y + h + 0.035, -l + 0.2) * ry(5.0), |b| {
        b.mat("linen").vary().loft(&(0..=8).map(|i| {
            let f = (i as f32 / 8.0 - 0.5) * 2.0;
            let r = (1.0 - f.abs().powf(5.0)).max(0.02);
            (0..16).map(|k| {
                let a = -(k as f32) / 16.0 * TAU;
                vec3(f * w * 0.72, a.sin() * 0.05 * r.sqrt(), a.cos().signum() * a.cos().abs().powf(0.6) * 0.15 * (0.9 + 0.1 * r))
            }).collect::<Vec<_>>()
        }).collect::<Vec<_>>(), true, true, 70.0);
    });
    b.mat(cloth).vary().sheet(22, 22, vec2(w * 2.4, l * 1.25), |u, v| {
        let (x, z) = ((u - 0.5) * 2.0 * (w + 0.02), l - 0.02 - v * l * 1.22);
        let fold = 0.012 * (z * 13.0 + x * 5.0).sin() + 0.009 * (x * 17.0 - z * 6.0).sin();
        let side = ((x.abs() - w + 0.05) / 0.07).clamp(0.0, 1.0);
        let hem = if v > 0.9 { 0.03 * ((v - 0.9) * 31.0).sin() } else { 0.0 };
        vec3(x + x.signum() * side * 0.012, top(x, z) + 0.022 + fold.max(-0.012) + hem - side * side * (h + 0.05), z + 0.05 * (x * 3.0).sin() * v)
    });
}

fn bed(b: &mut B) {
    b.scan_fit("old_bed_frame", &[], 3400, ry(180.0), vec3(0.0, 0.5, 0.0), vec3(0.5, 0.5, 1.05));
    mattress(b, 0.45, 0.94, 0.34, 0.14, "wool_grey", 9.0);
}

fn bed_roll(b: &mut B) {
    b.mat("canvas_olive").loft(&(0..=14).map(|i| {
        let f = i as f32 / 14.0;
        let z = -0.93 + 1.86 * f;
        let round = (1.0 - (2.0 * f - 1.0).abs().powf(8.0)).max(0.05);
        (0..18).map(|k| {
            let a = -(k as f32) / 18.0 * TAU;
            let puff = 1.0 + 0.1 * (f * 40.0).sin() * a.sin().max(0.0);
            vec3(a.cos().signum() * a.cos().abs().powf(0.5) * 0.36 * (0.86 + 0.14 * round), 0.045 + a.sin() * 0.045 * puff * round.sqrt(), z)
        }).collect::<Vec<_>>()
    }).rev().collect::<Vec<_>>(), true, true, 60.0);
    b.mat("wool_grey").vary().sheet(12, 12, vec2(0.7, 0.9), |u, v| {
        let (x, z) = ((u - 0.5) * 0.68, 0.86 - v * 1.05 + 0.05 * (u * 5.0).sin());
        vec3(x, 0.098 + 0.01 * (z * 16.0 + x * 8.0).sin() - 0.03 * (x / 0.34).powi(4), z)
    });
    // Rolled jacket for a pillow
    b.mat("canvas_tan").cyl(vec3(-0.24, 0.13, -0.74), vec3(0.24, 0.13, -0.74), 0.066, 0.062, 18);
    b.mat("leather");
    for x in [-0.13f32, 0.13] {
        b.torus(vec3(x, 0.13, -0.74), Vec3::X, 0.066, 0.006, 20, 5);
    }
}

// --- power ---------------------------------------------------------------------------------

fn solar_panel(b: &mut B) {
    b.mat("steel_dark");
    for s in [-1.0f32, 1.0] {
        b.tube(&[vec3(s * 0.7, 0.0, 0.5), vec3(s * 0.7, 0.38, 0.42)], 0.02, 8).tube(&[vec3(s * 0.7, 0.0, -0.45), vec3(s * 0.7, 1.12, -0.33)], 0.02, 8).tube(&[vec3(s * 0.7, 0.05, 0.49), vec3(s * 0.7, 0.05, -0.44)], 0.016, 7);
        b.mat("rust").cube(vec3(s * 0.7, 0.01, 0.5), vec3(0.07, 0.012, 0.07), 0.003).cube(vec3(s * 0.7, 0.01, -0.45), vec3(0.07, 0.012, 0.07), 0.003);
        b.mat("steel_dark");
    }
    b.tube(&[vec3(-0.7, 0.5, -0.4), vec3(0.7, 0.5, -0.4)], 0.014, 7);
    b.at(t(0.0, 0.78, 0.02) * rx(45.0), |b| {
        // The panel lies in xz here, facing +y
        b.mat("steel").bx([-0.95, -0.025, -0.58], [0.95, -0.01, 0.58], 0.002);
        for s in [-1.0f32, 1.0] {
            b.bx([-0.95, -0.025, s * 0.57 - 0.012], [0.95, 0.018, s * 0.57 + 0.012], 0.003).bx([s * 0.94 - 0.012, -0.025, -0.58], [s * 0.94 + 0.012, 0.018, 0.58], 0.003);
        }
        b.mat("solar").card([vec3(-0.93, 0.004, 0.56), vec3(0.93, 0.004, 0.56), vec3(0.93, 0.004, -0.56), vec3(-0.93, 0.004, -0.56)], [vec2(0.0, 1.0), vec2(1.0, 1.0), vec2(1.0, 0.0), vec2(0.0, 0.0)], None);
        b.mat("plastic_black").bx([-0.1, -0.07, -0.3], [0.1, -0.02, -0.18], 0.008);
    });
    hoses(b, "rubber", &[&[vec3(0.0, 0.9, -0.24), vec3(0.2, 0.6, -0.42), vec3(0.6, 0.5, -0.4), vec3(0.72, 0.2, -0.45), vec3(0.8, 0.02, -0.5)]], 0.009);
}

fn wind_turbine(b: &mut B) {
    b.mat("concrete").bx([-0.32, -0.1, -0.32], [0.32, 0.12, 0.32], 0.02);
    b.mat("paint_white").lathe(&[(0.16, 0.12), (0.16, 0.15), (0.095, 0.16), (0.05, 4.9), (0.0, 4.9)], 16, TAU);
    for i in 0..4 {
        let a = i as f32 * PI / 2.0 + PI / 4.0;
        b.mat("rust").bolt(vec3(a.cos() * 0.13, 0.15, a.sin() * 0.13), Vec3::Y, 0.018);
        // Guy wires
        b.mat("steel_dark").cyl(vec3(a.cos() * 0.28, 0.12, a.sin() * 0.28), vec3(a.cos() * 0.05, 3.4, a.sin() * 0.05), 0.004, 0.004, 4);
    }
    b.mat("paint_grey").bx([-0.09, 0.9, 0.07], [0.09, 1.25, 0.16], 0.01);
    sign(b, t(0.0, 1.1, 0.162), 0.06, 0.06, "bolt");
    b.at(t(0.0, 5.0, 0.0), |b| {
        b.mat("paint_white").at(rx(90.0), |b| {
            b.lathe(&[(0.0, -0.3), (0.07, -0.28), (0.12, -0.12), (0.12, 0.18), (0.07, 0.25), (0.0, 0.26)], 18, TAU);
        });
        // Tail vane towards -z, rotor at +z
        b.mat("steel_dark").cyl(vec3(0.0, 0.0, -0.25), vec3(0.0, 0.05, -1.05), 0.018, 0.014, 8);
        b.mat("paint_red").at(t(0.0, 0.05, -1.05) * ry(90.0), |b| {
            b.extrude(&[vec2(-0.14, -0.1), vec2(0.26, -0.22), vec2(0.3, 0.3), vec2(-0.08, 0.13)], 0.012, 0.003);
        });
        b.mat("steel_dark").at(t(0.0, 0.0, 0.3) * rx(90.0), |b| {
            b.lathe(&[(0.085, -0.05), (0.085, 0.03), (0.05, 0.1), (0.0, 0.13)], 18, TAU);
        });
        for i in 0..3 {
            b.at(t(0.0, 0.0, 0.3) * rz(120.0 * i as f32 + 20.0), |b| {
                let rings: Vec<Vec<Vec3>> = (0..=9).map(|k| {
                    let f = k as f32 / 9.0;
                    let (y, c) = (0.06 + 0.92 * f, 0.085 * (1.0 - 0.62 * f) * if k == 0 { 0.5 } else { 1.0 });
                    let tw = 0.5 * (1.0 - f) + 0.08;
                    (0..10).rev().map(|j| {
                        let a = j as f32 / 10.0 * TAU;
                        let (u, v) = (a.cos() * c, a.sin() * c * 0.16);
                        vec3(u * tw.cos() - v * tw.sin(), y, u * tw.sin() + v * tw.cos())
                    }).collect()
                }).collect();
                b.mat("composite_white").loft(&rings, true, true, 40.0);
            });
        }
    });
    hoses(b, "rubber", &[&[vec3(0.06, 1.0, 0.1), vec3(0.14, 0.6, 0.14), vec3(0.13, 0.2, 0.2), vec3(0.3, 0.13, 0.3)]], 0.01);
}

/// Vessel, coils, solenoid and pipes are made; the foot plate, both glowing rings, the control post and the warning sign are added.
fn reactor_made(b: &mut B) {
    b.mat("composite_dark").lathe(&[(1.18, 0.0), (1.18, 0.05), (1.15, 0.08), (0.0, 0.08)], 40, TAU).bx([-0.3, 0.0, 0.9], [0.3, 0.07, 1.22], 0.01);
    b.scan_fit("reactor", &[], 12500, Affine3A::IDENTITY, vec3(0.0, 1.345, 0.0), vec3(1.08, 1.275, 1.08));
    // Along the seam of the vessel, behind the coils, and on the cap
    b.mat("glow_purple").torus(vec3(0.0, 0.775, 0.0), Vec3::Y, 0.945, 0.016, 48, 6);
    b.mat("glow_blue").lathe(&[(0.41, 2.55), (0.41, 2.6)], 32, TAU);
    b.mat("composite_white").lathe(&[(0.41, 2.6), (0.36, 2.625), (0.2, 2.64), (0.0, 2.645)], 32, TAU);
    b.at(t(0.0, 0.07, 1.1), |b| {
        b.mat("composite_white").bx([-0.26, 0.0, -0.07], [0.26, 0.74, 0.09], 0.025);
        monitor(b, t(0.0, 0.54, 0.105), 0.16, 0.1, 1, "composite_dark");
        buttons(b, t(0.0, 0.3, 0.09), 7, 2, 0.05);
    });
    b.at(t(0.506, 0.19, 1.016) * ry(26.5), |b| {
        b.mat("steel_dark").cube(vec3(0.0, 0.0, -0.006), vec3(0.1, 0.11, 0.005), 0.002);
        sign(b, Affine3A::IDENTITY, 0.095, 0.095, "radiation");
    });
}

fn reactor(b: &mut B) {
    b.mat("composite_dark").lathe(&[(1.18, 0.0), (1.18, 0.12), (1.08, 0.18), (0.0, 0.18)], 40, TAU);
    // Torus vessel with coils and a glowing gap
    b.mat("composite").torus(vec3(0.0, 1.2, 0.0), Vec3::Y, 0.72, 0.3, 40, 18);
    b.mat("glow_purple").torus(vec3(0.0, 1.2, 0.0), Vec3::Y, 0.72, 0.304, 40, 3);
    for i in 0..10 {
        b.at(ry(36.0 * i as f32) * t(0.72, 1.2, 0.0), |b| {
            b.mat("copper").torus(Vec3::ZERO, Vec3::Z, 0.335, 0.035, 22, 7);
            b.mat("steel_dark").torus(vec3(0.0, 0.0, 0.05), Vec3::Z, 0.33, 0.02, 22, 5).torus(vec3(0.0, 0.0, -0.05), Vec3::Z, 0.33, 0.02, 22, 5);
            if i % 2 == 0 {
                b.bx([-0.05, -1.03, -0.05], [0.05, -0.33, 0.05], 0.01);
            }
        });
    }
    // Central solenoid
    b.mat("steel").lathe(&[(0.24, 0.18), (0.24, 0.3), (0.17, 0.34), (0.17, 2.1), (0.24, 2.14), (0.24, 2.3), (0.0, 2.34)], 24, TAU);
    b.mat("copper");
    for i in 0..18 {
        b.torus(vec3(0.0, 0.45 + 0.092 * i as f32, 0.0), Vec3::Y, 0.18, 0.026, 22, 5);
    }
    b.mat("composite_white").lathe(&[(0.0, 2.3), (0.42, 2.32), (0.46, 2.38), (0.4, 2.5), (0.2, 2.62), (0.0, 2.64)], 32, TAU);
    b.mat("glow_blue").lathe(&[(0.3, 2.585), (0.36, 2.545)].map(|(r, y)| (r, y)).into_iter().rev().collect::<Vec<_>>(), 32, TAU);
    for i in 0..4 {
        let a = i as f32 * PI / 2.0 + PI / 4.0;
        let d = vec3(a.cos(), 0.0, a.sin());
        b.mat("paint_grey").tube(&spline(&[d * 0.4 + Vec3::Y * 2.45, d * 0.8 + Vec3::Y * 2.4, d * 1.1 + Vec3::Y * 2.0, d * 1.12 + Vec3::Y * 1.0, d * 1.1 + Vec3::Y * 0.12], 4), 0.045, 10);
        b.mat("steel_dark").cyl(d * 1.12 + Vec3::Y * 1.35, d * 1.12 + Vec3::Y * 1.45, 0.065, 0.065, 12);
    }
    // Control post at the front
    b.at(t(0.0, 0.18, 1.0), |b| {
        b.mat("composite_white").bx([-0.26, 0.0, -0.1], [0.26, 0.62, 0.12], 0.025);
        monitor(b, t(0.0, 0.42, 0.135), 0.16, 0.1, 1, "composite_dark");
        buttons(b, t(0.0, 0.18, 0.12), 7, 2, 0.05);
    });
    b.at(t(0.45, 0.4, 1.06) * ry(20.0), |b| {
        b.mat("steel_dark").cube(vec3(0.0, 0.0, -0.006), vec3(0.1, 0.1, 0.005), 0.002);
        sign(b, Affine3A::IDENTITY, 0.095, 0.095, "radiation");
    });
}

/// Rack and batteries are made; the charge controller with its lamp hangs on the back sheet.
fn battery_made(b: &mut B) {
    b.scan_fit("battery", &[], 10500, ry(0.0), vec3(0.0, 0.4, 0.0), vec3(0.39, 0.4, 0.28));
    b.at(t(0.13, 0.7, -0.19), |b| {
        b.mat("plastic_olive").bx([-0.1, -0.03, -0.04], [0.1, 0.07, 0.03], 0.008);
        gauge(b, t(-0.045, 0.02, 0.031), 0.028);
        b.mat("glow_green").cube(vec3(0.05, 0.035, 0.032), vec3(0.008, 0.008, 0.003), 0.0);
        b.mat("plastic_black").cyl(vec3(0.05, 0.0, 0.03), vec3(0.05, 0.0, 0.042), 0.011, 0.01, 10);
    });
    hoses(b, "plastic_red", &[&[vec3(0.2, 0.68, -0.18), vec3(0.24, 0.65, -0.17), vec3(0.3, 0.7, -0.08), vec3(0.31, 0.65, 0.0)]], 0.006);
}

fn battery(b: &mut B) {
    // Six car batteries on a rack
    b.mat("rust_dark");
    legs(b, 0.37, 0.26, 0.72, 0.016, 0.002);
    for y in [0.05f32, 0.42] {
        b.mat("planks").bx([-0.38, y, -0.27], [0.38, y + 0.02, 0.27], 0.003);
        for i in 0..3 {
            let x = -0.245 + 0.245 * i as f32;
            b.at(t(x, y + 0.02, 0.0), |b| {
                b.mat("plastic_black").bx([-0.105, 0.0, -0.2], [0.105, 0.2, 0.2], 0.01);
                b.mat(["plastic_grey", "plastic_red", "plastic_blue"][i]).bx([-0.107, 0.2, -0.203], [0.107, 0.235, 0.203], 0.008);
                for (z, m) in [(-0.13f32, "plastic_red"), (0.13, "plastic_blue")] {
                    b.mat("steel").cyl(vec3(0.05, 0.235, z), vec3(0.05, 0.262, z), 0.014, 0.012, 10);
                    b.mat(m).cyl(vec3(0.05, 0.236, z), vec3(0.05, 0.248, z), 0.024, 0.024, 10);
                }
                sign(b, t(0.0, 0.11, 0.201), 0.045, 0.045, "bolt");
            });
        }
        b.mat("rubber");
        for i in 0..2 {
            let x = -0.195 + 0.245 * i as f32;
            b.cable(&[vec3(x, y + 0.275, 0.13), vec3(x + 0.08, y + 0.31, 0.06), vec3(x + 0.17, y + 0.31, -0.06), vec3(x + 0.245, y + 0.275, -0.13)], 0.009, 7);
        }
    }
    b.mat("paint_grey").bx([-0.37, 0.7, -0.15], [0.37, 0.72, 0.27], 0.004);
    b.at(t(0.18, 0.72, 0.05), |b| {
        b.mat("plastic_olive").bx([-0.12, 0.0, -0.08], [0.12, 0.08, 0.08], 0.008);
        gauge(b, t(-0.05, 0.04, 0.081), 0.028);
        b.mat("glow_green").cube(vec3(0.05, 0.05, 0.082), vec3(0.008, 0.008, 0.003), 0.0);
    });
    hoses(b, "plastic_red", &[&[vec3(0.3, 0.72, 0.13), vec3(0.37, 0.76, 0.16), vec3(0.16, 0.77, 0.05)]], 0.008);
}

/// The cabinet is made; its screen and the level lights of the drawers are added.
fn battery_large_made(b: &mut B) {
    b.scan_fit("battery_large", &[], 9000, ry(0.0), vec3(0.0, 0.95, -0.015), vec3(0.62, 0.95, 0.425));
    for i in 0..5 {
        let y = 0.17 + 0.282 * i as f32;
        for (k, x) in [-0.374f32, 0.0, 0.374].into_iter().enumerate() {
            b.mat("composite_dark").bx([x - 0.1, y - 0.028, 0.355], [x + 0.1, y + 0.028, 0.376], 0.004);
            for j in 0..5 {
                b.mat(if j < 4 - (i + k) % 3 { "glow_cyan" } else { "plastic_black" }).cube(vec3(x - 0.076 + 0.038 * j as f32, y, 0.376), vec3(0.012, 0.018, 0.003), 0.0);
            }
        }
    }
    monitor(b, t(-0.367, 1.652, 0.378), 0.085, 0.064, 6, "composite_dark");
    sign(b, t(0.0, 1.65, 0.374), 0.09, 0.045, "danger");
}

fn battery_large(b: &mut B) {
    cabinet(b, "paint_grey", [-0.6, 0.0, -0.4], [0.6, 1.8, 0.36]);
    b.mat("composite_dark").bx([-0.54, 0.16, 0.355], [0.54, 1.5, 0.366], 0.0);
    // Service panels at the back, a hazard band around the foot, lifting lugs
    for x in [-0.29f32, 0.29] {
        b.mat("paint_grey").vary().bx([x - 0.265, 0.3, -0.416], [x + 0.265, 1.68, -0.396], 0.008);
        for (sx, y) in [(-0.23f32, 0.36f32), (0.23, 0.36), (-0.23, 1.62), (0.23, 1.62)] {
            b.mat("steel_dark").bolt(vec3(x + sx, y, -0.418), Vec3::NEG_Z, 0.011);
        }
        for k in 0..9 {
            b.mat("steel_dark").bx([x - 0.18, 1.18 + 0.042 * k as f32, -0.424], [x + 0.18, 1.2 + 0.042 * k as f32, -0.414], 0.003);
        }
        b.mat("steel_dark").cube(vec3(x, 0.78, -0.43), vec3(0.06, 0.012, 0.012), 0.004);
    }
    b.mat("paint_yellow").bx([-0.606, 0.14, -0.406], [0.606, 0.22, 0.352], 0.004);
    sign(b, t(0.0, 1.0, -0.42) * ry(180.0), 0.09, 0.07, "danger");
    for i in 0..5 {
        for x in [-0.27f32, 0.27] {
            let y = 0.18 + 0.262 * i as f32;
            b.mat("composite").bx([x - 0.255, y, 0.36], [x + 0.255, y + 0.25, 0.39], 0.012);
            b.mat("steel_dark").bx([x - 0.08, y + 0.18, 0.39], [x + 0.08, y + 0.2, 0.41], 0.004);
            for k in 0..5 {
                b.mat(if k < 4 - i % 3 { "glow_cyan" } else { "plastic_black" }).cube(vec3(x - 0.08 + 0.04 * k as f32, y + 0.08, 0.391), vec3(0.013, 0.022, 0.003), 0.0);
            }
        }
    }
    monitor(b, t(-0.35, 1.65, 0.365), 0.13, 0.085, 6, "composite_dark");
    sign(b, t(0.05, 1.65, 0.362), 0.09, 0.045, "danger");
    b.mat("plastic_red").cyl(vec3(0.4, 1.65, 0.36), vec3(0.4, 1.65, 0.385), 0.05, 0.05, 18);
    b.mat("plastic_black").cube(vec3(0.4, 1.65, 0.395), vec3(0.012, 0.045, 0.012), 0.004);
    for s in [-1.0f32, 1.0] {
        vent(b, t(s * 0.604, 1.0, -0.02) * ry(s * 90.0), 0.25, 0.5);
        b.mat("steel_dark").cyl(vec3(s * 0.4, 1.79, -0.2), vec3(s * 0.4, 1.86, -0.2), 0.05, 0.05, 14);
    }
    hoses(b, "rubber", &[&[vec3(-0.4, 1.85, -0.2), vec3(-0.3, 1.94, -0.25), vec3(0.3, 1.94, -0.25), vec3(0.4, 1.85, -0.2)]], 0.024);
}

fn lamp_oil(b: &mut B) {
    // Hurricane lantern. The glass is left out so the flame shows.
    b.scan_fit("Lantern_01", &["=Lantern_01"], 3200, ry(0.0), vec3(0.0, 0.18, 0.0), vec3(0.083, 0.18, 0.07));
    b.mat("glow_orange").lathe(&[(0.0, 0.085), (0.008, 0.09), (0.014, 0.108), (0.009, 0.13), (0.0, 0.155)], 12, TAU);
}
fn lamp_wall(b: &mut B) {
    // Bulkhead light, faces -z
    b.at(t(0.0, 0.1, 0.0) * ry(180.0), |b| {
        b.mat("paint_grey").bx([-0.15, -0.1, -0.1], [0.15, 0.1, -0.04], 0.015);
        b.mat("glow_white").loft(&[(-0.05f32, 1.0f32), (-0.02, 0.99), (0.005, 0.93), (0.022, 0.8), (0.034, 0.6), (0.041, 0.3)].map(|(z, k)| (0..28).map(|i| {
            let a = i as f32 / 28.0 * TAU;
            vec3(a.cos() * 0.115 * k, a.sin() * 0.07 * k, z)
        }).collect::<Vec<_>>()), true, true, 60.0);
        b.mat("steel_dark");
        for x in [-0.07f32, 0.0, 0.07] {
            b.tube(&spline(&[vec3(x, -0.085, -0.04), vec3(x, -0.07, 0.035), vec3(x, 0.0, 0.058), vec3(x, 0.07, 0.035), vec3(x, 0.085, -0.04)], 5), 0.004, 6);
        }
        b.tube(&spline(&[vec3(-0.13, 0.0, -0.04), vec3(-0.1, 0.0, 0.035), vec3(0.0, 0.0, 0.06), vec3(0.1, 0.0, 0.035), vec3(0.13, 0.0, -0.04)], 5), 0.004, 6);
        for (x, y) in [(-0.13f32, -0.08f32), (0.13, -0.08), (-0.13, 0.08), (0.13, 0.08)] {
            b.bolt(vec3(x, y, -0.04), Vec3::Z, 0.008);
        }
        b.mat("rubber").cyl(vec3(0.0, 0.09, -0.075), vec3(0.0, 0.105, -0.075), 0.014, 0.012, 10);
    });
}

fn flood_light(b: &mut B) {
    b.mat("steel_dark");
    for i in 0..3 {
        let a = i as f32 / 3.0 * TAU + PI / 2.0;
        let d = vec3(a.cos(), 0.0, a.sin());
        b.cyl(d * 0.36, d * 0.03 + Vec3::Y * 0.72, 0.014, 0.014, 8).cyl(d * 0.2 + Vec3::Y * 0.32, Vec3::Y * 0.3, 0.008, 0.008, 6);
        b.mat("rubber").sphere(d * 0.36 + Vec3::Y * 0.015, Vec3::splat(0.022), 8);
        b.mat("steel_dark");
    }
    b.cyl(vec3(0.0, 0.25, 0.0), vec3(0.0, 1.72, 0.0), 0.021, 0.021, 12).cyl(vec3(0.0, 0.7, 0.0), vec3(0.0, 0.78, 0.0), 0.032, 0.032, 12).cyl(vec3(0.0, 1.2, 0.0), vec3(0.0, 1.26, 0.0), 0.028, 0.028, 12);
    b.cube(vec3(0.0, 1.73, 0.0), vec3(0.32, 0.02, 0.02), 0.004);
    for s in [-1.0f32, 1.0] {
        b.at(t(s * 0.17, 1.94, 0.02) * ry(-s * 7.0) * rx(12.0), |b| {
            b.mat("steel_dark").cube(vec3(-0.15, -0.09, 0.0), vec3(0.005, 0.12, 0.015), 0.0).cube(vec3(0.15, -0.09, 0.0), vec3(0.005, 0.12, 0.015), 0.0).cube(vec3(0.0, -0.21, 0.0), vec3(0.155, 0.005, 0.015), 0.0);
            b.mat("paint_yellow").bx([-0.14, -0.15, -0.06], [0.14, 0.15, 0.05], 0.015);
            for k in 0..7 {
                b.mat("steel_dark").bx([-0.12 + 0.038 * k as f32, -0.13, -0.09], [-0.115 + 0.038 * k as f32, 0.13, -0.055], 0.0);
            }
            b.mat("glow_white").bx([-0.115, -0.125, 0.05], [0.115, 0.125, 0.054], 0.0);
            b.mat("steel_dark");
            for k in 0..5 {
                b.bx([-0.13, -0.1 + 0.05 * k as f32, 0.062], [0.13, -0.096 + 0.05 * k as f32, 0.066], 0.0);
            }
        });
    }
    hoses(b, "rubber", &[&[vec3(0.12, 1.85, -0.05), vec3(0.06, 1.6, -0.08), vec3(0.03, 1.2, 0.04), vec3(0.04, 0.6, 0.05), vec3(0.15, 0.03, 0.1), vec3(0.28, 0.01, -0.1)]], 0.008);
}

// --- air and water -------------------------------------------------------------------------

/// Case, reflector and handle are made; glowing rods and guard wires stand before the reflector.
fn heater_made(b: &mut B) {
    b.scan_fit("heater", &[], 6000, ry(180.0), vec3(0.0, 0.46, -0.021), vec3(0.4, 0.46, 0.169));
    for i in 0..4 {
        let y = 0.265 + 0.127 * i as f32;
        b.mat("glow_orange").cyl(vec3(-0.285, y, 0.14), vec3(0.285, y, 0.14), 0.014, 0.014, 10);
        b.mat("ceramic").cyl(vec3(-0.312, y, 0.14), vec3(-0.285, y, 0.14), 0.022, 0.022, 10).cyl(vec3(0.285, y, 0.14), vec3(0.312, y, 0.14), 0.022, 0.022, 10);
        b.mat("steel_dark").cyl(vec3(-0.3, y, 0.1), vec3(-0.3, y, 0.14), 0.008, 0.008, 6).cyl(vec3(0.3, y, 0.1), vec3(0.3, y, 0.14), 0.008, 0.008, 6);
    }
    b.mat("steel_dark");
    for i in 0..15 {
        let x = -0.35 + 0.05 * i as f32;
        b.tube(&[vec3(x, 0.17, 0.11), vec3(x, 0.19, 0.18), vec3(x, 0.73, 0.18), vec3(x, 0.75, 0.11)], 0.003, 4);
    }
    for y in [0.3f32, 0.46, 0.62] {
        b.cyl(vec3(-0.36, y, 0.183), vec3(0.36, y, 0.183), 0.003, 0.003, 4);
    }
    b.mat("glow_red").cube(vec3(0.3, 0.77, 0.113), vec3(0.006, 0.006, 0.004), 0.0);
    sign(b, t(-0.25, 0.772, 0.1165), 0.04, 0.02, "danger");
}

fn heater(b: &mut B) {
    b.mat("paint_grey").bx([-0.4, 0.1, -0.16], [0.4, 0.86, 0.1], 0.03);
    b.mat("steel_dark").bx([-0.34, 0.2, 0.098], [0.34, 0.72, 0.104], 0.0);
    for i in 0..4 {
        let y = 0.27 + 0.127 * i as f32;
        b.mat("glow_orange").cyl(vec3(-0.31, y, 0.13), vec3(0.31, y, 0.13), 0.014, 0.014, 10);
        b.mat("steel").at(t(0.0, y, 0.105) * rx(90.0), |b| {
            b.sheet(2, 6, vec2(0.6, 0.2), |u, v| {
                let a = (v - 0.5) * 2.4;
                vec3((u - 0.5) * 0.64, 0.055 - a.cos() * 0.055, a.sin() * -0.055)
            });
        });
        b.mat("ceramic").cyl(vec3(-0.34, y, 0.13), vec3(-0.31, y, 0.13), 0.022, 0.022, 10).cyl(vec3(0.31, y, 0.13), vec3(0.34, y, 0.13), 0.022, 0.022, 10);
    }
    b.mat("steel_dark");
    for i in 0..15 {
        let x = -0.35 + 0.05 * i as f32;
        b.tube(&[vec3(x, 0.17, 0.11), vec3(x, 0.19, 0.18), vec3(x, 0.73, 0.18), vec3(x, 0.75, 0.11)], 0.003, 4);
    }
    for y in [0.3f32, 0.46, 0.62] {
        b.cyl(vec3(-0.36, y, 0.183), vec3(0.36, y, 0.183), 0.003, 0.003, 4);
    }
    for s in [-1.0f32, 1.0] {
        b.mat("steel_dark").bx([s * 0.32 - 0.02, 0.02, -0.19], [s * 0.32 + 0.02, 0.1, 0.19], 0.008);
        b.mat("rubber").cyl(vec3(s * 0.32 - 0.015, 0.025, 0.17), vec3(s * 0.32 + 0.015, 0.025, 0.17), 0.026, 0.026, 12);
    }
    b.mat("steel").tube(&spline(&[vec3(-0.15, 0.85, -0.03), vec3(-0.13, 0.9, -0.03), vec3(0.13, 0.9, -0.03), vec3(0.15, 0.85, -0.03)], 4), 0.009, 8);
    b.mat("plastic_black").cyl(vec3(0.28, 0.8, 0.1), vec3(0.28, 0.8, 0.125), 0.024, 0.02, 14).cyl(vec3(0.2, 0.8, 0.1), vec3(0.2, 0.8, 0.125), 0.024, 0.02, 14);
    b.mat("glow_red").cube(vec3(0.13, 0.8, 0.102), vec3(0.006, 0.006, 0.003), 0.0);
    sign(b, t(-0.25, 0.8, 0.1015), 0.045, 0.022, "danger");
}

fn cooler(b: &mut B) {
    b.scan_fit("exterior_aircon_unit", &["=exterior_aircon_unit"], 2200, ry(0.0), vec3(0.0, 0.54, 0.0), vec3(0.5, 0.45, 0.28));
    b.mat("steel_dark");
    for s in [-1.0f32, 1.0] {
        b.bx([s * 0.33 - 0.03, 0.0, -0.28], [s * 0.33 + 0.03, 0.05, 0.28], 0.008);
        for z in [-0.2f32, 0.2] {
            b.bx([s * 0.33 - 0.02, 0.05, z - 0.02], [s * 0.33 + 0.02, 0.42, z + 0.02], 0.004);
        }
    }
}

fn water_pump(b: &mut B) {
    b.mat("concrete").bx([-0.39, 0.0, -0.39], [0.39, 0.1, 0.39], 0.02);
    b.mat("paint_blue").cyl(vec3(-0.3, 0.34, 0.05), vec3(0.08, 0.34, 0.05), 0.15, 0.15, 24);
    b.mat("steel_dark");
    for i in 0..9 {
        b.lathe_ring(vec3(-0.27 + 0.04 * i as f32, 0.34, 0.05), 0.163);
    }
    b.bx([-0.26, 0.1, -0.06], [0.0, 0.2, 0.16], 0.01).cyl(vec3(-0.34, 0.34, 0.05), vec3(-0.3, 0.34, 0.05), 0.13, 0.15, 24);
    b.mat("plastic_grey").bx([-0.2, 0.48, -0.02], [-0.02, 0.56, 0.12], 0.012);
    // Volute and pipes
    b.mat("rust").cyl(vec3(0.09, 0.34, 0.05), vec3(0.24, 0.34, 0.05), 0.19, 0.19, 28).cyl(vec3(0.24, 0.34, 0.05), vec3(0.27, 0.34, 0.05), 0.12, 0.12, 20);
    b.bx([0.1, 0.1, -0.05], [0.23, 0.2, 0.15], 0.01);
    b.mat("paint_grey").tube(&spline(&[vec3(0.26, 0.34, 0.05), vec3(0.34, 0.34, 0.05), vec3(0.345, 0.3, 0.05), vec3(0.345, -0.05, 0.05)], 4), 0.05, 14);
    b.tube(&[vec3(0.165, 0.45, -0.08), vec3(0.165, 0.95, -0.08)], 0.045, 14);
    b.mat("rust").cyl(vec3(0.165, 0.94, -0.08), vec3(0.165, 0.985, -0.08), 0.075, 0.075, 18).cyl(vec3(0.165, 0.56, -0.08), vec3(0.165, 0.59, -0.08), 0.07, 0.07, 18);
    valve(b, vec3(0.165, 0.75, -0.04), Vec3::Z, 0.075);
    // Pressure vessel
    b.mat("paint_blue").at(t(-0.16, 0.66, -0.2), |b| {
        b.lathe(&[(0.0, -0.2), (0.09, -0.18), (0.14, -0.1), (0.14, 0.14), (0.09, 0.22), (0.0, 0.24)], 24, TAU);
    });
    b.mat("steel_dark").cyl(vec3(-0.16, 0.1, -0.2), vec3(-0.16, 0.48, -0.2), 0.035, 0.035, 10);
    b.mat("copper").tube(&spline(&[vec3(-0.16, 0.42, -0.2), vec3(0.0, 0.42, -0.2), vec3(0.1, 0.6, -0.14), vec3(0.165, 0.62, -0.08)], 4), 0.014, 8);
    gauge(b, t(-0.16, 0.7, -0.06), 0.05);
    b.at(t(-0.11, 0.52, 0.121), |b| buttons(b, Affine3A::IDENTITY, 2, 1, 0.04));
}

fn rain_collector(b: &mut B) {
    b.scan_fit("Barrel_02", &[], 1500, ry(0.0), vec3(0.0, 0.43, 0.0), vec3(0.29, 0.43, 0.29));
    b.mat("wood_dark");
    for (x, z) in [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, 1.0), (-1.0, -1.0)] {
        b.tube_r(&[vec3(x * 0.6, 0.0, z * 0.6), vec3(x * 0.66, 1.2, z * 0.66)], &[0.026, 0.022], 8);
    }
    for s in [-1.0f32, 1.0] {
        b.tube(&[vec3(-0.66, 1.12, s * 0.65), vec3(0.66, 1.12, s * 0.65)], 0.018, 7).tube(&[vec3(s * 0.65, 1.12, -0.66), vec3(s * 0.65, 1.12, 0.66)], 0.018, 7);
        b.tube(&[vec3(s * 0.6, 0.3, -0.6), vec3(s * 0.6, 0.3, 0.6)], 0.015, 6);
    }
    // Tarp that funnels into the barrel
    for flip in [false, true] {
        b.mat("canvas_tan").sheet(20, 20, vec2(1.4, 1.4), |u, v| {
            let u = if flip { 1.0 - u } else { u };
            let (x, z) = ((u - 0.5) * 1.36, (0.5 - v) * 1.36);
            let r = (x.abs().powi(4) + z.abs().powi(4)).powf(0.25) / 0.68;
            let y = 0.9 + 0.23 * r.powf(1.5) + 0.012 * ((x.atan2(z)) * 12.0).sin() * r;
            vec3(x, y + if flip { -0.004 } else { 0.0 }, z)
        });
    }
    b.mat("rope");
    for (x, z) in [(1.0f32, 1.0f32), (1.0, -1.0), (-1.0, 1.0), (-1.0, -1.0)] {
        b.wrap(vec3(x * 0.655, 1.09, z * 0.655), vec3(x * 0.655, 1.16, z * 0.655), 0.032, 0.006, 5);
    }
    b.mat("water").lathe(&[(0.1, 0.918), (0.0, 0.918)], 16, TAU);
    b.mat("brass").cyl(vec3(0.0, 0.16, 0.29), vec3(0.0, 0.16, 0.36), 0.014, 0.014, 8).cyl(vec3(0.0, 0.17, 0.35), vec3(0.0, 0.12, 0.37), 0.012, 0.012, 8).cube(vec3(0.0, 0.195, 0.33), vec3(0.028, 0.004, 0.007), 0.002);
}

/// Tank, lid, tap and base are made; gauge glass, inlet pipe and label are added.
fn water_tank_made(b: &mut B) {
    b.scan_fit("water_tank", &[], 8000, ry(0.0), vec3(0.0, 1.075, 0.025), vec3(0.8, 1.075, 0.845));
    let (gx, gz) = (0.26f32, 0.615f32);
    b.mat("steel_dark").bx([gx - 0.025, 0.3, 0.54], [gx + 0.025, 0.34, gz + 0.02], 0.004).bx([gx - 0.025, 1.5, 0.54], [gx + 0.025, 1.54, gz + 0.02], 0.004);
    b.mat("glass").cyl(vec3(gx, 0.32, gz), vec3(gx, 1.52, gz), 0.014, 0.014, 10);
    b.mat("glow_blue").cyl(vec3(gx, 0.32, gz), vec3(gx, 1.02, gz), 0.0145, 0.0145, 10);
    b.mat("paint_grey").tube(&spline(&[vec3(0.0, 0.0, -0.785), vec3(0.0, 1.5, -0.79), vec3(0.0, 2.0, -0.72), vec3(0.0, 2.05, -0.5), vec3(0.0, 1.88, -0.42)], 5), 0.03, 10);
    b.mat("steel_dark");
    for y in [0.7f32, 1.3] {
        b.bx([-0.042, y - 0.015, -0.822], [0.042, y + 0.015, -0.72], 0.004);
    }
    let l = label("water");
    let at = |f: f32, y: f32| {
        let q = (f - 0.5) * 0.9 - 0.2;
        vec3(0.708 * q.sin(), y, 0.708 * q.cos() - 0.07)
    };
    for i in 0..10 {
        let (f, g) = (i as f32 / 10.0, (i + 1) as f32 / 10.0);
        b.mat("label").card([at(f, 1.24), at(g, 1.24), at(g, 1.41), at(f, 1.41)], [vec2(l[0] + l[2] * f, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1]), vec2(l[0] + l[2] * f, l[1])], None);
    }
}

fn water_tank(b: &mut B) {
    b.mat("rust_dark").lathe(&[(0.8, 0.0), (0.8, 0.09), (0.0, 0.09)], 32, TAU);
    b.mat("plastic_blue");
    let mut p = vec![(0.74f32, 0.09f32)];
    for i in 0..6 {
        let y = 0.22 + 0.24 * i as f32;
        p.extend([(0.74, y), (0.775, y + 0.03), (0.775, y + 0.09), (0.74, y + 0.12)]);
    }
    p.extend([(0.74, 1.66), (0.68, 1.8), (0.42, 1.98), (0.26, 2.02), (0.0, 2.02)]);
    b.lathe(&p, 40, TAU);
    b.mat("plastic_black").lathe(&[(0.24, 2.02), (0.24, 2.1), (0.2, 2.14), (0.0, 2.15)], 24, TAU);
    for i in 0..10 {
        let a = i as f32 / 10.0 * TAU;
        b.cube(vec3(a.cos() * 0.235, 2.07, a.sin() * 0.235), vec3(0.018, 0.03, 0.018), 0.004);
    }
    // Gauge glass, tap, inlet
    b.mat("steel_dark").bx([0.2, 0.3, 0.74], [0.25, 0.34, 0.8], 0.004).bx([0.2, 1.5, 0.72], [0.25, 1.54, 0.8], 0.004);
    b.mat("glass").cyl(vec3(0.225, 0.32, 0.785), vec3(0.225, 1.52, 0.785), 0.014, 0.014, 10);
    b.mat("glow_blue").cyl(vec3(0.225, 0.32, 0.785), vec3(0.225, 1.02, 0.785), 0.0145, 0.0145, 10);
    b.mat("brass").cyl(vec3(-0.12, 0.2, 0.72), vec3(-0.12, 0.2, 0.84), 0.028, 0.028, 12).cyl(vec3(-0.12, 0.22, 0.82), vec3(-0.12, 0.12, 0.85), 0.022, 0.02, 10);
    valve(b, vec3(-0.12, 0.22, 0.8), Vec3::Y, 0.05);
    b.mat("paint_grey").tube(&spline(&[vec3(0.0, 0.0, -0.76), vec3(0.0, 1.5, -0.79), vec3(0.0, 2.0, -0.72), vec3(0.0, 2.05, -0.5), vec3(0.0, 1.88, -0.42)], 5), 0.03, 10);
    b.at(t(-0.12, 1.12, 0.0), |b| {
        let l = label("water");
        for i in 0..8 {
            let at = |f: f32, y: f32| {
                let q = (f - 0.5) * 0.9 - 0.25;
                vec3(0.779 * q.sin() + 0.12, y, 0.779 * q.cos())
            };
            let (f, g) = (i as f32 / 8.0, (i + 1) as f32 / 8.0);
            b.mat("label").card([at(f, -0.09), at(g, -0.09), at(g, 0.09), at(f, 0.09)], [vec2(l[0] + l[2] * f, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1] + l[3]), vec2(l[0] + l[2] * g, l[1]), vec2(l[0] + l[2] * f, l[1])], None);
        }
    });
}

fn purifier(b: &mut B) {
    b.mat("steel_dark").bx([-0.48, 0.0, -0.38], [0.48, 0.07, 0.38], 0.01);
    b.mat("paint_blue");
    legs(b, 0.45, 0.33, 1.55, 0.02, 0.003);
    b.bx([-0.47, 1.5, -0.35], [0.47, 1.56, 0.35], 0.008).bx([-0.47, 0.8, -0.35], [0.47, 0.83, 0.35], 0.004);
    // Three filter columns
    for i in 0..3 {
        let x = -0.29 + 0.29 * i as f32;
        b.at(t(x, 0.92, 0.12), |b| {
            b.mat(["glass_amber", "glass", "glass_green"][i]).lathe(&[(0.0, 0.0), (0.1, 0.01), (0.115, 0.05), (0.115, 0.42), (0.1, 0.46)], 22, TAU);
            b.mat("steel").lathe(&[(0.122, 0.42), (0.122, 0.5), (0.05, 0.54), (0.0, 0.54)], 22, TAU).lathe(&[(0.0, -0.05), (0.122, -0.04), (0.122, 0.05)], 22, TAU);
        });
        b.mat("copper").tube(&spline(&[vec3(x, 1.44, 0.12), vec3(x, 1.52, 0.1), vec3(x + 0.08, 1.52, -0.1), vec3(x + 0.12, 1.3, -0.2), vec3(x + 0.1, 0.85, -0.2)], 4), 0.014, 8);
    }
    b.mat("plastic_white").at(t(0.18, 0.09, -0.02), |b| {
        b.lathe(&[(0.2, 0.0), (0.22, 0.03), (0.22, 0.56), (0.18, 0.64), (0.07, 0.68), (0.0, 0.68)], 26, TAU);
    });
    sign(b, t(0.18, 0.42, 0.203), 0.13, 0.035, "water");
    cabinet(b, "paint_grey", [-0.45, 0.07, -0.2], [-0.1, 0.72, 0.28]);
    monitor(b, t(-0.275, 0.56, 0.285), 0.1, 0.07, 2, "plastic_black");
    buttons(b, t(-0.275, 0.4, 0.281), 4, 1, 0.05);
    gauge(b, t(-0.36, 0.26, 0.281), 0.045);
    gauge(b, t(-0.2, 0.26, 0.281), 0.045);
    valve(b, vec3(0.42, 0.6, 0.1), Vec3::X, 0.05);
    b.mat("brass").cyl(vec3(0.18, 0.2, 0.19), vec3(0.18, 0.2, 0.27), 0.016, 0.016, 10).cyl(vec3(0.18, 0.21, 0.26), vec3(0.18, 0.14, 0.285), 0.013, 0.012, 8);
    hoses(b, "plastic_blue", &[&[vec3(-0.29, 0.88, 0.12), vec3(-0.3, 0.8, 0.0), vec3(-0.05, 0.78, -0.25), vec3(0.18, 0.77, -0.02)]], 0.016);
}

/// The cabinet is made, its better side to the front; fan, lamp and knob are added.
fn air_filter_made(b: &mut B) {
    b.scan_fit("air_filter", &[], 9000, ry(180.0), vec3(0.0, 0.8, 0.005), vec3(0.51, 0.8, 0.37));
    // The opening is a little higher than wide
    fan(b, t(0.0, 1.06, 0.362) * Affine3A::from_scale(vec3(1.0, 1.17, 1.0)), 0.185);
    b.at(t(0.36, 0.71, 0.364), |b| {
        b.mat("glow_green").cube(vec3(0.0, 0.0, 0.004), vec3(0.01, 0.01, 0.006), 0.0);
        b.mat("plastic_black").cyl(vec3(-0.06, 0.0, -0.005), vec3(-0.06, 0.0, 0.014), 0.018, 0.015, 12);
    });
    sign(b, t(-0.32, 0.71, 0.367), 0.1, 0.025, "atlas");
}

fn air_filter(b: &mut B) {
    cabinet(b, "paint_white", [-0.48, 0.0, -0.36], [0.48, 1.5, 0.34]);
    fan(b, t(0.0, 1.08, 0.345), 0.28);
    vent(b, t(0.0, 0.42, 0.345), 0.36, 0.2);
    for s in [-1.0f32, 1.0] {
        b.at(t(s * 0.484, 0.8, 0.0) * ry(s * 90.0), |b| {
            b.mat("plastic_black").cube(Vec3::ZERO, vec3(0.24, 0.5, 0.004), 0.0);
            for i in 0..16 {
                b.mat("paper").at(t(-0.225 + 0.03 * i as f32, 0.0, 0.008) * ry(if i % 2 == 0 { 50.0 } else { -50.0 }), |b| {
                    b.cube(Vec3::ZERO, vec3(0.019, 0.48, 0.001), 0.0);
                });
            }
            b.mat("steel_dark").bx([-0.25, -0.51, 0.0], [0.25, -0.49, 0.024], 0.003).bx([-0.25, 0.49, 0.0], [0.25, 0.51, 0.024], 0.003).bx([-0.25, -0.01, 0.0], [0.25, 0.01, 0.024], 0.0);
        });
    }
    b.mat("sheet").cyl(vec3(0.0, 1.5, -0.05), vec3(0.0, 1.6, -0.05), 0.17, 0.17, 24);
    b.mat("steel_dark").torus(vec3(0.0, 1.55, -0.05), Vec3::Y, 0.172, 0.012, 24, 6);
    b.at(t(0.34, 0.72, 0.341), |b| {
        b.mat("glow_green").cube(vec3(0.0, 0.0, 0.002), vec3(0.01, 0.01, 0.003), 0.0);
        b.mat("plastic_black").cyl(vec3(-0.06, 0.0, 0.0), vec3(-0.06, 0.0, 0.02), 0.018, 0.015, 12);
    });
    sign(b, t(-0.3, 0.71, 0.342), 0.1, 0.025, "atlas");
}

// --- defence -------------------------------------------------------------------------------

/// Stand, gun and ammunition boxes are made; the eye with its lamp, the antenna and the hazard strip are added.
fn turret_gun_made(b: &mut B) {
    b.scan_fit("turret_gun", &[], 8800, ry(180.0), vec3(0.0, 0.585, -0.091), vec3(0.39, 0.585, 0.515));
    b.mat("lens").cyl(vec3(0.016, 1.115, 0.03), vec3(0.016, 1.115, 0.014), 0.022, 0.02, 14);
    b.mat("glow_green").sphere(vec3(0.045, 1.14, 0.029), Vec3::splat(0.008), 8);
    b.mat("steel_dark").cyl(vec3(0.02, 1.16, 0.15), vec3(0.02, 1.35, 0.17), 0.003, 0.002, 5);
    hazard_strip(b, t(0.1, 0.88, 0.4205), 0.045, 0.018);
}

/// Stand and laser head are made; muzzle, side strips, the eye with its lamp, the antenna and the hazard strip are added.
fn turret_laser_made(b: &mut B) {
    // The head stands a little askew on its stand
    b.scan_fit("turret_laser", &[], 7900, ry(172.3), vec3(0.0, 0.55, 0.0), vec3(0.39, 0.55, 0.445));
    b.mat("glow_red").cyl(vec3(0.014, 0.942, -0.38), vec3(0.014, 0.942, -0.406), 0.03, 0.027, 16);
    b.bx([-0.075, 0.965, 0.03], [-0.0695, 0.98, 0.31], 0.0).bx([0.104, 0.965, 0.03], [0.1095, 0.98, 0.31], 0.0);
    b.mat("composite_dark").bx([-0.036, 1.05, -0.02], [0.064, 1.16, 0.15], 0.012);
    b.mat("lens").cyl(vec3(0.002, 1.115, -0.02), vec3(0.002, 1.115, -0.04), 0.027, 0.024, 14);
    b.mat("glow_blue").sphere(vec3(0.046, 1.135, -0.022), Vec3::splat(0.008), 8);
    b.mat("composite_dark").cyl(vec3(0.03, 1.16, 0.1), vec3(0.03, 1.35, 0.12), 0.003, 0.002, 5);
    hazard_strip(b, t(0.014, 0.856, 0.368), 0.045, 0.018);
}

fn turret(b: &mut B, laser: bool) {
    let (skin, trim) = if laser { ("composite_white", "composite_dark") } else { ("paint_olive", "steel_dark") };
    b.mat(trim);
    for i in 0..4 {
        let a = i as f32 * PI / 2.0 + PI / 4.0;
        let d = vec3(a.cos(), 0.0, a.sin());
        b.tube(&[d * 0.1 + Vec3::Y * 0.48, d * 0.34 + Vec3::Y * 0.25, d * 0.42 + Vec3::Y * 0.02], 0.024, 8);
        b.cyl(d * 0.42, d * 0.42 + Vec3::Y * 0.02, 0.05, 0.045, 12).cyl(d * 0.12 + Vec3::Y * 0.2, d * 0.35 + Vec3::Y * 0.22, 0.011, 0.011, 6);
    }
    b.mat(trim).lathe(&[(0.09, 0.15), (0.11, 0.2), (0.11, 0.5), (0.17, 0.54), (0.17, 0.62), (0.0, 0.62)], 24, TAU);
    b.mat("steel").lathe(&[(0.15, 0.62), (0.15, 0.65), (0.0, 0.65)], 24, TAU);
    // Yoke
    for s in [-1.0f32, 1.0] {
        b.mat(skin).bx([s * 0.17 - 0.02, 0.65, -0.09], [s * 0.17 + 0.02, 1.02, 0.11], 0.012);
        b.mat("steel").cyl(vec3(s * 0.15, 0.95, 0.0), vec3(s * 0.205, 0.95, 0.0), 0.04, 0.04, 16);
    }
    b.mat(skin).bx([-0.19, 0.65, -0.1], [0.19, 0.69, 0.12], 0.01);
    b.at(t(0.0, 0.95, 0.0), |b| {
        if laser {
            b.mat(skin).bx([-0.13, -0.11, -0.22], [0.13, 0.12, 0.27], 0.03);
            b.mat(trim).cyl(vec3(0.0, 0.0, -0.22), vec3(0.0, 0.0, -0.5), 0.07, 0.055, 20);
            b.mat("copper");
            for i in 0..5 {
                b.torus(vec3(0.0, 0.0, -0.25 - 0.05 * i as f32), Vec3::Z, 0.075 - 0.003 * i as f32, 0.011, 20, 6);
            }
            b.mat("glow_red").cyl(vec3(0.0, 0.0, -0.5), vec3(0.0, 0.0, -0.512), 0.034, 0.03, 16);
            b.mat("glow_red").bx([-0.133, 0.02, -0.1], [-0.13, 0.035, 0.18], 0.0).bx([0.13, 0.02, -0.1], [0.133, 0.035, 0.18], 0.0);
            for i in 0..7 {
                b.mat(trim).bx([-0.1, 0.12, -0.1 + 0.045 * i as f32], [0.1, 0.17, -0.09 + 0.045 * i as f32], 0.002);
            }
            hoses(b, "rubber", &[&[vec3(0.06, -0.08, 0.26), vec3(0.08, -0.16, 0.34), vec3(0.06, -0.36, 0.26), vec3(0.04, -0.45, 0.1)], &[vec3(-0.06, -0.08, 0.26), vec3(-0.09, -0.2, 0.33), vec3(-0.05, -0.38, 0.22), vec3(-0.04, -0.45, 0.1)]], 0.014);
        } else {
            b.mat("gunmetal").bx([-0.09, -0.09, -0.2], [0.09, 0.09, 0.3], 0.015);
            for s in [-1.0f32, 1.0] {
                let x = s * 0.045;
                b.mat("gunmetal").cyl(vec3(x, 0.01, -0.2), vec3(x, 0.01, -0.66), 0.014, 0.013, 12).cyl(vec3(x, 0.01, -0.62), vec3(x, 0.01, -0.7), 0.022, 0.022, 12);
                b.mat("steel_dark").pipe(vec3(x, 0.01, -0.2), vec3(x, 0.01, -0.46), 0.026, 0.005, 12);
                for k in 0..5 {
                    b.mat("gunmetal").cyl(vec3(x - 0.028, 0.01, -0.24 - 0.045 * k as f32), vec3(x + 0.028, 0.01, -0.24 - 0.045 * k as f32), 0.007, 0.007, 6);
                }
            }
            // Magazine boxes and belts
            for s in [-1.0f32, 1.0] {
                b.mat("steel_dark").bx([s * 0.255 - 0.06, -0.08, -0.03], [s * 0.255 + 0.06, -0.04, 0.03], 0.004);
                b.mat("paint_olive").bx([s * 0.29 - 0.075, -0.17, -0.08], [s * 0.29 + 0.075, 0.04, 0.16], 0.01);
                for k in 0..7 {
                    let f = k as f32 / 6.0;
                    let p = vec3(s * (0.27 - 0.18 * f), 0.05 + 0.045 * (f * PI).sin(), 0.04);
                    b.mat("brass").cyl(p + Vec3::Z * 0.045, p - Vec3::Z * 0.015, 0.007, 0.007, 7);
                    b.mat("copper").cyl(p - Vec3::Z * 0.015, p - Vec3::Z * 0.035, 0.0055, 0.002, 7);
                }
            }
        }
        // Eye
        b.mat(trim).bx([-0.05, 0.13, -0.18], [0.05, 0.22, 0.02], 0.012);
        b.mat("lens").cyl(vec3(-0.012, 0.175, -0.18), vec3(-0.012, 0.175, -0.2), 0.027, 0.024, 14);
        b.mat(if laser { "glow_blue" } else { "glow_green" }).sphere(vec3(0.032, 0.195, -0.182), Vec3::splat(0.008), 8);
        b.mat(trim).cyl(vec3(0.03, 0.22, 0.0), vec3(0.03, 0.4, 0.02), 0.003, 0.002, 5);
    });
    hazard_strip(b, t(0.0, 0.58, 0.1715), 0.05, 0.02);
}

/// Box, horn and lamp socket are made; beacon, its guard and the motion sensor are added. Front at -z.
fn alarm_made(b: &mut B) {
    b.at(ry(180.0), |b| {
        b.scan_fit("alarm", &[], 4500, ry(0.0), vec3(0.0, 0.1625, 0.0175), vec3(0.13, 0.1625, 0.1275));
        b.mat("glow_red").at(t(0.0, 0.32, -0.005), |b| {
            b.lathe(&[(0.055, 0.0), (0.055, 0.07), (0.04, 0.105), (0.0, 0.12)], 18, TAU);
        });
        b.mat("steel_dark");
        for i in 0..4 {
            let a = i as f32 / 4.0 * TAU + 0.4;
            let d = vec3(a.cos(), 0.0, a.sin()) * 0.064;
            b.tube(&spline(&[vec3(0.0, 0.32, -0.005) + d, vec3(0.0, 0.41, -0.005) + d, vec3(0.0, 0.455, -0.005)], 3), 0.003, 4);
        }
        b.mat("plastic_white").sphere(vec3(0.0, 0.045, 0.073), vec3(0.03, 0.026, 0.024), 12);
        sign(b, t(0.075, 0.05, 0.0745), 0.035, 0.0175, "danger");
    });
}

fn alarm(b: &mut B) {
    // Siren box with a beacon, front at -z
    b.at(ry(180.0), |b| {
        b.mat("paint_yellow").bx([-0.13, 0.0, -0.11], [0.13, 0.3, 0.05], 0.015);
        b.mat("plastic_black").at(t(0.0, 0.17, 0.05) * rx(90.0), |b| {
            b.lathe(&[(0.035, 0.0), (0.045, 0.03), (0.1, 0.09), (0.105, 0.095), (0.095, 0.09), (0.03, 0.02), (0.0, 0.02)], 24, TAU);
        });
        b.mat("glow_red").at(t(0.0, 0.32, -0.03), |b| {
            b.lathe(&[(0.055, 0.0), (0.055, 0.07), (0.04, 0.105), (0.0, 0.12)], 18, TAU);
        });
        b.mat("steel_dark").cyl(vec3(0.0, 0.3, -0.03), vec3(0.0, 0.325, -0.03), 0.068, 0.062, 18);
        for i in 0..4 {
            let a = i as f32 / 4.0 * TAU + 0.4;
            let d = vec3(a.cos(), 0.0, a.sin()) * 0.064;
            b.tube(&spline(&[vec3(0.0, 0.32, -0.03) + d, vec3(0.0, 0.41, -0.03) + d, vec3(0.0, 0.455, -0.03)], 3), 0.003, 4);
        }
        // Motion sensor
        b.mat("plastic_white").sphere(vec3(0.0, 0.045, 0.05), vec3(0.03, 0.026, 0.024), 12);
        sign(b, t(0.075, 0.055, 0.0505), 0.035, 0.0175, "danger");
        for (x, y) in [(-0.115f32, 0.015f32), (0.115, 0.285), (-0.115, 0.285)] {
            b.mat("steel_dark").bolt(vec3(x, y, 0.05), Vec3::Z, 0.006);
        }
    });
}

/// Box and lever are made; lamps and sign are added. Front at -z.
fn switch_box_made(b: &mut B) {
    b.at(ry(180.0), |b| {
        b.scan_fit("switch_box", &[], 4500, ry(0.0), vec3(0.0, 0.2, 0.02), vec3(0.14, 0.2, 0.1));
        for (x, m) in [(0.085f32, "glow_green"), (-0.085, "plastic_red")] {
            b.mat("steel_dark").cyl(vec3(x, 0.305, 0.1), vec3(x, 0.305, 0.112), 0.016, 0.014, 14);
            b.mat(m).sphere(vec3(x, 0.305, 0.112), Vec3::splat(0.0105), 10);
        }
        sign(b, t(0.0, 0.06, 0.1095), 0.06, 0.03, "danger");
    });
}

fn switch_box(b: &mut B) {
    // Front at -z
    b.at(ry(180.0), |b| {
        b.mat("paint_grey").bx([-0.14, 0.0, -0.08], [0.14, 0.38, 0.03], 0.012);
        b.mat("steel_dark").bx([-0.115, 0.03, 0.028], [0.115, 0.35, 0.036], 0.006);
        b.mat("steel").cyl(vec3(-0.03, 0.17, 0.05), vec3(0.03, 0.17, 0.05), 0.017, 0.017, 12);
        for s in [-1.0f32, 1.0] {
            b.bx([s * 0.03 - 0.006, 0.15, 0.03], [s * 0.03 + 0.006, 0.19, 0.06], 0.002);
        }
        b.mat("plastic_red").at(t(0.0, 0.17, 0.05) * rx(32.0), |b| {
            b.bx([-0.012, 0.0, -0.006], [0.012, 0.11, 0.006], 0.003).cyl(vec3(-0.035, 0.115, 0.0), vec3(0.035, 0.115, 0.0), 0.012, 0.012, 10);
        });
        b.mat("glow_green").sphere(vec3(0.075, 0.31, 0.036), Vec3::splat(0.011), 10);
        b.mat("plastic_red").sphere(vec3(-0.075, 0.31, 0.036), Vec3::splat(0.011), 10);
        sign(b, t(0.0, 0.07, 0.0365), 0.06, 0.03, "danger");
        b.mat("steel_dark").cyl(vec3(-0.06, 0.38, -0.03), vec3(-0.06, 0.4, -0.03), 0.018, 0.018, 10).cyl(vec3(0.06, 0.38, -0.03), vec3(0.06, 0.4, -0.03), 0.018, 0.018, 10);
    });
}

/// Base, coil, socket and fins are made; the glowing ball in its rings, the light strips, the screen and the antenna are added.
fn shield_generator_made(b: &mut B) {
    // The file has 8,593 triangles, all are used: with fewer the smooth fins tear
    b.scan_fit("shield_generator", &[], 8600, ry(-90.0), vec3(0.0, 1.0, 0.0), vec3(0.78, 1.0, 0.78));
    // Along the crease of each fin; they do not stand at even angles
    b.mat("glow_cyan");
    for a in [30.0f32, 150.0, 208.0, 330.0] {
        let d = vec3(a.to_radians().cos(), 0.0, a.to_radians().sin());
        let path = [(0.785f32, 0.5f32), (0.822, 0.7), (0.85, 0.95), (0.832, 1.2), (0.79, 1.4)].map(|(r, y)| d * r + Vec3::Y * y);
        b.tube(&path, 0.011, 6);
    }
    b.mat("composite_dark").lathe(&[(0.09, 1.7), (0.11, 1.78), (0.16, 1.85), (0.12, 1.85), (0.0, 1.8)], 20, TAU);
    b.mat("glow_blue").sphere(vec3(0.0, 1.98, 0.0), Vec3::splat(0.17), 20);
    b.mat("steel_dark");
    for a in [Vec3::X, Vec3::Z, vec3(1.0, 1.0, 0.4)] {
        b.torus(vec3(0.0, 1.98, 0.0), a, 0.24, 0.012, 28, 5);
    }
    b.cyl(vec3(0.0, 2.21, 0.0), vec3(0.0, 2.36, 0.0), 0.014, 0.006, 8);
    monitor(b, t(0.005, 0.338, 0.556) * rx(-34.0), 0.18, 0.09, 6, "composite_dark");
}

fn shield_generator(b: &mut B) {
    b.mat("composite_dark").lathe(&[(0.78, 0.0), (0.78, 0.1), (0.7, 0.16), (0.45, 0.2), (0.42, 0.55), (0.3, 0.62), (0.0, 0.62)], 8, TAU);
    for i in 0..4 {
        b.at(ry(90.0 * i as f32 + 22.5), |b| {
            // Fins that lean in around the emitter
            b.mat("composite_white").at(ry(-90.0), |b| {
                b.extrude(&[vec2(0.42, 0.12), vec2(0.74, 0.12), vec2(0.72, 0.9), vec2(0.5, 1.6), (vec2(0.42, 1.62)), vec2(0.56, 0.9)], 0.11, 0.02);
            });
            b.at(ry(-90.0) * t(0.0, 0.0, 0.0), |b| {
                b.mat("glow_cyan").at(t(0.0, 0.0, 0.0575), |b| {
                    b.extrude(&[vec2(0.62, 0.3), vec2(0.65, 0.3), vec2(0.64, 0.88), vec2(0.56, 1.2), vec2(0.53, 1.2), vec2(0.61, 0.88)], 0.004, 0.0);
                });
            });
            b.mat("steel_dark").cyl(vec3(0.0, 1.5, 0.46), vec3(0.0, 1.72, 0.3), 0.022, 0.012, 8);
        });
    }
    b.mat("copper");
    for i in 0..7 {
        b.torus(vec3(0.0, 0.7 + 0.085 * i as f32, 0.0), Vec3::Y, 0.24 - 0.014 * i as f32, 0.028, 28, 7);
    }
    b.mat("steel").cyl(vec3(0.0, 0.6, 0.0), vec3(0.0, 1.42, 0.0), 0.14, 0.09, 18);
    b.mat("composite_dark").lathe(&[(0.0, 1.38), (0.16, 1.4), (0.2, 1.46), (0.16, 1.52), (0.0, 1.52)], 24, TAU);
    b.mat("glow_blue").sphere(vec3(0.0, 1.8, 0.0), Vec3::splat(0.17), 20);
    b.mat("steel_dark");
    for a in [Vec3::X, Vec3::Z, vec3(1.0, 1.0, 0.4)] {
        b.torus(vec3(0.0, 1.8, 0.0), a, 0.25, 0.012, 32, 6);
    }
    b.cyl(vec3(0.0, 1.5, 0.0), vec3(0.0, 1.58, 0.0), 0.05, 0.03, 12).cyl(vec3(0.0, 2.04, 0.0), vec3(0.0, 2.36, 0.0), 0.016, 0.006, 8);
    b.at(t(0.0, 0.32, 0.43), |b| {
        monitor(b, t(0.0, 0.04, 0.02), 0.13, 0.09, 6, "composite_dark");
    });
    hoses(b, "rubber", &[&[vec3(0.3, 0.5, 0.25), vec3(0.42, 0.55, 0.4), vec3(0.56, 0.25, 0.5), vec3(0.6, 0.12, 0.46)], &[vec3(-0.3, 0.5, -0.25), vec3(-0.42, 0.56, -0.4), vec3(-0.55, 0.25, -0.5), vec3(-0.58, 0.12, -0.46)]], 0.022);
}

fn climate_core(b: &mut B) {
    b.mat("composite_dark").lathe(&[(1.48, 0.0), (1.48, 0.18), (1.35, 0.26), (1.1, 0.28), (1.05, 0.55), (0.8, 0.7), (0.0, 0.7)], 40, TAU);
    b.mat("glow_cyan").lathe(&[(1.362, 0.256), (1.32, 0.268)], 40, TAU);
    // Glowing column held between two crowns
    b.mat("glow_blue").lathe(&[(0.3, 0.72), (0.24, 1.2), (0.32, 2.0), (0.24, 2.8), (0.3, 3.28)], 24, TAU);
    b.mat("glow_white").lathe(&[(0.1, 0.72), (0.12, 2.0), (0.1, 3.28)], 10, TAU);
    b.mat("composite_white").lathe(&[(0.62, 0.68), (0.62, 0.86), (0.4, 0.98), (0.33, 0.98), (0.33, 0.7)], 32, TAU).lathe(&[(0.33, 3.3), (0.33, 3.02), (0.4, 3.02), (0.7, 3.145), (0.7, 3.4), (0.45, 3.7), (0.0, 3.76)], 32, TAU);
    for (y, r, a) in [(1.45f32, 0.62f32, 6.0f32), (2.0, 0.74, -5.0), (2.55, 0.62, 4.0)] {
        b.at(t(0.0, y, 0.0) * rz(a), |b| {
            b.mat("steel").torus(Vec3::ZERO, Vec3::Y, r, 0.045, 44, 8);
            b.mat("copper");
            for i in 0..12 {
                let q = i as f32 / 12.0 * TAU;
                b.at(ry(q.to_degrees()) * t(r, 0.0, 0.0), |b| {
                    b.torus(Vec3::ZERO, Vec3::Z, 0.066, 0.016, 12, 5);
                });
            }
        });
    }
    for i in 0..4 {
        b.at(ry(90.0 * i as f32 + 45.0), |b| {
            b.mat("composite_white").at(ry(-90.0), |b| {
                b.extrude(&[vec2(0.98, 0.25), vec2(1.4, 0.25), vec2(1.42, 1.4), vec2(1.3, 2.9), vec2(0.72, 3.62), vec2(0.6, 3.42), vec2(1.08, 2.75), vec2(1.18, 1.4)], 0.2, 0.03);
            });
            b.mat("composite_dark").at(ry(-90.0), |b| {
                b.extrude(&[vec2(1.36, 0.5), vec2(1.45, 0.5), vec2(1.47, 1.4), vec2(1.36, 2.7), vec2(1.28, 2.7), vec2(1.37, 1.4)], 0.09, 0.01);
            });
            for s in [-1.0f32, 1.0] {
                b.mat("glow_cyan").cube(vec3(s * 0.102, 1.4, 1.3), vec3(0.002, 0.5, 0.012), 0.0);
            }
            b.mat("steel_dark").cyl(vec3(0.0, 2.0, 1.2), vec3(0.0, 2.0, 0.76), 0.03, 0.02, 8);
        });
        let a = i as f32 * PI / 2.0;
        let d = vec3(a.cos(), 0.0, a.sin());
        let u = vec3(-a.sin(), 0.0, a.cos()) * 0.12;
        for k in [-1.0f32, 0.0, 1.0] {
            hoses(b, "rubber", &[&[d * 0.5 + u * k + Vec3::Y * 3.35, d * 0.95 + u * k * 1.6 + Vec3::Y * 3.1, d * 1.15 + u * k * 1.6 + Vec3::Y * 1.8, d * 1.18 + u * k + Vec3::Y * 0.4]], 0.028);
        }
    }
    // Consoles between the ribs
    for (i, p) in [(0, 0usize), (1, 1), (2, 5), (3, 7)] {
        b.at(ry(90.0 * i as f32) * t(0.0, 0.0, 1.3), |b| {
            b.mat("composite_dark").bx([-0.3, 0.2, -0.12], [0.3, 0.92, 0.12], 0.03);
            monitor(b, t(0.0, 1.0, 0.02) * rx(-35.0), 0.24, 0.15, p, "composite_dark");
            buttons(b, t(0.0, 0.7, 0.12), 8, 2, 0.05);
        });
    }
    b.mat("composite_dark").lathe(&[(0.4, 3.74), (0.4, 3.84), (0.12, 3.92), (0.0, 3.99)], 24, TAU);
    for i in 0..3 {
        sign(b, ry(120.0 * i as f32 + 45.0) * t(0.0, 3.27, 0.705), 0.2, 0.05, "atlas");
    }
}

// --- logistics and storage -----------------------------------------------------------------

fn conveyor(b: &mut B) {
    // Carries towards -z
    b.mat("paint_yellow");
    for s in [-1.0f32, 1.0] {
        b.bx([s * 0.37 - 0.025, 0.5, -1.5], [s * 0.37 + 0.025, 0.68, 1.5], 0.008);
        b.mat("steel_dark");
        for z in [-1.2f32, 0.0, 1.2] {
            b.bx([s * 0.36 - 0.025, 0.0, z - 0.03], [s * 0.36 + 0.025, 0.52, z + 0.03], 0.004).bx([s * 0.36 - 0.05, 0.0, z - 0.06], [s * 0.36 + 0.05, 0.015, z + 0.06], 0.003);
        }
        for i in 0..8 {
            b.bolt(vec3(s * 0.396, 0.59, -1.35 + 0.385 * i as f32), Vec3::X * s, 0.013);
        }
        b.mat("paint_yellow");
    }
    b.mat("steel_dark").cyl(vec3(-0.35, 0.25, -1.2), vec3(0.35, 0.25, -1.2), 0.015, 0.015, 6).cyl(vec3(-0.35, 0.25, 1.2), vec3(0.35, 0.25, 1.2), 0.015, 0.015, 6);
    // Belt loop
    let r = 0.065;
    let mut path = Vec::new();
    for i in 0..=8 {
        let a = PI * i as f32 / 8.0;
        path.push(vec2(-1.41 - a.sin() * r, 0.6 + a.cos() * r));
    }
    for i in 0..=8 {
        let a = PI + PI * i as f32 / 8.0;
        path.push(vec2(1.41 - a.sin() * r, 0.6 + a.cos() * r));
    }
    path.push(path[0]);
    let edge = |x: f32| path.iter().map(|p| vec3(x, p.y, p.x)).collect::<Vec<_>>();
    b.mat("rubber").loft(&[edge(-0.33), edge(0.33)], false, false, 40.0);
    // The inside, a belt's thickness further in
    let inner = |x: f32| path.iter().map(|p| vec3(x, 0.6 + (p.y - 0.6) * 0.9, p.x)).collect::<Vec<_>>();
    b.loft(&[inner(0.33), inner(-0.33)], false, false, 40.0);
    for i in 0..14 {
        let z = -1.35 + 0.2 * i as f32;
        // Chevrons show the way
        b.mat("decal_yellow");
        for s in [-1.0f32, 1.0] {
            b.at(t(s * 0.05, 0.667, z) * ry(s * -45.0), |b| {
                b.cube(Vec3::ZERO, vec3(0.055, 0.0025, 0.009), 0.0);
            });
        }
    }
    b.mat("steel");
    for z in [-1.41f32, 1.41] {
        b.cyl(vec3(-0.35, 0.6, z), vec3(0.35, 0.6, z), 0.06, 0.06, 16);
    }
    for i in 0..9 {
        b.cyl(vec3(-0.35, 0.62, -1.1 + 0.275 * i as f32), vec3(0.35, 0.62, -1.1 + 0.275 * i as f32), 0.022, 0.022, 8);
    }
    b.mat("paint_grey").bx([-0.2, 0.28, 0.75], [0.12, 0.5, 1.05], 0.015);
    b.mat("steel_dark").cyl(vec3(0.12, 0.39, 0.9), vec3(0.36, 0.39, 0.9), 0.03, 0.03, 10);
}

/// Base, posts and head are made; the belt on its bed, paddle, scanner, curtains, screen and lamps are added.
fn sorter_made(b: &mut B) {
    b.scan_fit("sorter", &[], 8500, ry(180.0), vec3(0.0, 0.495, 0.0), vec3(0.5, 0.495, 0.5));
    b.mat("steel_dark").bx([-0.34, 0.255, -0.485], [0.34, 0.42, 0.485], 0.006);
    for s in [-1.0f32, 1.0] {
        b.mat("paint_grey").bx([s * 0.355 - 0.012, 0.25, -0.49], [s * 0.355 + 0.012, 0.47, 0.49], 0.004);
    }
    b.mat("rubber").bx([-0.33, 0.42, -0.5], [0.33, 0.45, 0.5], 0.004);
    b.mat("steel");
    for z in [-0.47f32, 0.47] {
        b.cyl(vec3(-0.35, 0.43, z), vec3(0.35, 0.43, z), 0.03, 0.03, 12);
    }
    b.at(t(0.1, 0.55, 0.05) * ry(38.0), |b| {
        b.mat("paint_red").bx([-0.02, -0.08, -0.3], [0.02, 0.08, 0.3], 0.008);
        b.mat("steel").cyl(vec3(0.0, -0.09, 0.3), vec3(0.0, 0.25, 0.3), 0.022, 0.022, 10);
    });
    b.mat("composite_dark").bx([-0.36, 0.71, 0.2], [0.36, 0.8, 0.3], 0.01);
    b.mat("glow_red").bx([-0.32, 0.706, 0.24], [0.32, 0.71, 0.26], 0.0);
    for i in 0..9 {
        let x = -0.36 + 0.081 * i as f32;
        b.mat("rubber").bx([x, 0.47, -0.478], [x + 0.075, 0.8, -0.471], 0.0).bx([x, 0.64, 0.471], [x + 0.075, 0.8, 0.478], 0.0);
    }
    monitor(b, t(-0.25, 0.89, 0.506), 0.1, 0.055, 7, "plastic_black");
    buttons(b, t(0.2, 0.895, 0.499), 6, 2, 0.05);
    for (x, m) in [(0.3f32, "glow_green"), (0.36, "glow_red")] {
        b.mat(m).cyl(vec3(x, 0.965, -0.4), vec3(x, 1.0, -0.4), 0.014, 0.012, 10);
    }
    hazard_strip(b, t(0.0, 0.335, 0.4865), 0.33, 0.04);
}

fn sorter(b: &mut B) {
    b.mat("paint_yellow").bx([-0.5, 0.0, -0.5], [0.5, 0.42, 0.5], 0.02);
    b.mat("paint_grey").bx([-0.5, 0.78, -0.5], [0.5, 0.98, 0.5], 0.025);
    b.mat("steel_dark");
    for x in [-0.45f32, 0.45] {
        for z in [-0.45f32, 0.45] {
            b.bx([x - 0.045, 0.42, z - 0.045], [x + 0.045, 0.78, z + 0.045], 0.006);
        }
    }
    b.mat("rubber").bx([-0.33, 0.42, -0.5], [0.33, 0.45, 0.5], 0.004);
    b.mat("steel");
    for z in [-0.47f32, 0.47] {
        b.cyl(vec3(-0.36, 0.43, z), vec3(0.36, 0.43, z), 0.03, 0.03, 12);
    }
    // Diverter paddle, scanner bar
    b.at(t(0.1, 0.55, 0.05) * ry(38.0), |b| {
        b.mat("paint_red").bx([-0.02, -0.08, -0.3], [0.02, 0.08, 0.3], 0.008);
        b.mat("steel").cyl(vec3(0.0, -0.09, 0.3), vec3(0.0, 0.22, 0.3), 0.022, 0.022, 10);
    });
    b.mat("composite_dark").bx([-0.38, 0.7, 0.2], [0.38, 0.77, 0.3], 0.01);
    b.mat("glow_red").bx([-0.32, 0.696, 0.24], [0.32, 0.7, 0.26], 0.0);
    b.mat("plastic_black").bx([-0.36, 0.55, 0.49], [0.36, 0.78, 0.495], 0.0);
    for i in 0..9 {
        b.mat("rubber").bx([-0.36 + 0.081 * i as f32, 0.47, -0.497], [-0.285 + 0.081 * i as f32, 0.78, -0.49], 0.0);
    }
    monitor(b, t(-0.25, 0.88, 0.505), 0.1, 0.06, 7, "plastic_black");
    buttons(b, t(0.2, 0.88, 0.502), 6, 2, 0.05);
    for (x, m) in [(0.38f32, "glow_green"), (0.44, "glow_red")] {
        b.mat(m).cyl(vec3(x, 0.98, -0.4), vec3(x, 1.0, -0.4), 0.014, 0.012, 10);
    }
    hazard_strip(b, t(0.0, 0.36, 0.5015), 0.48, 0.04);
    for s in [-1.0f32, 1.0] {
        vent(b, t(s * 0.502, 0.2, 0.0) * ry(s * 90.0), 0.25, 0.08);
    }
}

fn crate_metal(b: &mut B) {
    b.mat("paint_olive").bx([-0.58, 0.05, -0.38], [0.58, 0.7, 0.38], 0.015);
    b.bx([-0.6, 0.71, -0.4], [0.6, 0.88, 0.4], 0.025);
    b.mat("rubber").bx([-0.575, 0.695, -0.375], [0.575, 0.715, 0.375], 0.0);
    b.mat("steel_dark");
    for x in [-1.0f32, 1.0] {
        for z in [-1.0f32, 1.0] {
            b.bx([x * 0.55 - 0.045, 0.0, z * 0.35 - 0.045], [x * 0.55 + 0.045, 0.16, z * 0.35 + 0.045], 0.012).bx([x * 0.565 - 0.04, 0.8, z * 0.365 - 0.04], [x * 0.565 + 0.04, 0.89, z * 0.365 + 0.04], 0.012);
        }
        // Side handles
        b.tube(&spline(&[vec3(x * 0.58, 0.5, -0.12), vec3(x * 0.63, 0.44, -0.1), vec3(x * 0.63, 0.44, 0.1), vec3(x * 0.58, 0.5, 0.12)], 4), 0.011, 7);
    }
    for z in [-1.0f32, 1.0] {
        for x in [-0.3f32, 0.3] {
            b.mat("paint_olive").bx([x - 0.03, 0.08, z * 0.385 - 0.012], [x + 0.03, 0.68, z * 0.385 + 0.012], 0.006);
        }
    }
    for x in [-0.42f32, 0.42] {
        b.mat("steel").bx([x - 0.035, 0.6, 0.385], [x + 0.035, 0.8, 0.405], 0.005).bx([x - 0.022, 0.66, 0.4], [x + 0.022, 0.75, 0.42], 0.006);
    }
    sign(b, t(0.0, 0.42, 0.3815), 0.2, 0.1, "number");
    sign(b, t(0.0, 0.2, 0.3815), 0.2, 0.05, "atlas");
}

fn locker(b: &mut B) {
    b.mat("paint_grey").bx([-0.4, 0.06, -0.3], [0.4, 1.9, 0.26], 0.012);
    b.mat("steel_dark").bx([-0.37, 0.0, -0.27], [0.37, 0.07, 0.24], 0.0);
    for s in [-1.0f32, 1.0] {
        b.mat("paint_grey").vary().bx([s * 0.198 - 0.19, 0.09, 0.26], [s * 0.198 + 0.19, 1.87, 0.285], 0.008);
        for i in 0..5 {
            for y in [1.6f32, 0.28] {
                b.mat("plastic_black").bx([s * 0.198 - 0.1, y + 0.035 * i as f32, 0.284], [s * 0.198 + 0.1, y + 0.01 + 0.035 * i as f32, 0.2865], 0.0);
            }
        }
        b.mat("steel").bx([s * 0.05 - 0.012, 0.92, 0.285], [s * 0.05 + 0.012, 1.08, 0.3], 0.005);
        b.mat("steel_dark");
        for y in [0.25f32, 0.97, 1.7] {
            b.cyl(vec3(s * 0.393, y - 0.04, 0.285), vec3(s * 0.393, y + 0.04, 0.285), 0.009, 0.009, 8);
        }
    }
    b.mat("brass").bx([-0.075, 0.9, 0.3], [-0.03, 0.94, 0.316], 0.004).torus(vec3(-0.052, 0.945, 0.306), Vec3::Z, 0.015, 0.003, 14, 5);
    sign(b, t(0.2, 1.42, 0.2865), 0.06, 0.03, "number");
    sign(b, t(-0.2, 1.38, 0.2865), 0.05, 0.05, "cross");
}

fn farm_plot(b: &mut B) {
    for s in [-1.0f32, 1.0] {
        for (k, y) in [0.09f32, 0.27].iter().enumerate() {
            b.mat(["planks", "wood"][k]).rough_plank(vec3(0.0, *y, s * 0.97), vec3(0.99, 0.086, 0.022), 0.25);
            b.rough_plank(vec3(s * 0.97, *y, 0.0), vec3(0.022, 0.086, 0.94), 0.25);
        }
    }
    b.mat("wood_dark");
    for x in [-0.92f32, 0.0, 0.92] {
        for z in [-0.92f32, 0.92] {
            b.cube(vec3(x, 0.19, z), vec3(0.03, 0.2, 0.03), 0.005);
        }
    }
    // Furrows
    b.mat("soil").sheet(40, 24, vec2(1.9, 1.9), |u, v| {
        let (x, z) = ((u - 0.5) * 1.9, (0.5 - v) * 1.9);
        let clod = crate::noise::fbm(vec3(x, 0.0, z) * 6.0, 3, 256, 5) * 0.03;
        vec3(x, 0.28 + 0.032 * (x * TAU / 0.38).cos() + clod, z)
    });
    b.mat("plastic_black");
    for i in 0..4 {
        let x = -0.57 + 0.38 * i as f32;
        b.tube(&[vec3(x, 0.262, -0.92), vec3(x + 0.01, 0.272, 0.0), vec3(x, 0.262, 0.92)], 0.011, 6);
    }
    b.tube(&[vec3(-0.9, 0.27, -0.9), vec3(0.9, 0.27, -0.9)], 0.015, 7);
    b.mat("brass").cyl(vec3(0.9, 0.27, -0.9), vec3(0.98, 0.3, -0.94), 0.014, 0.014, 8);
    for (x, z) in [(-0.76f32, 0.8f32), (0.76, 0.8)] {
        b.mat("wood").at(t(x, 0.34, z) * rz(4.0), |b| {
            b.cube(Vec3::ZERO, vec3(0.04, 0.09, 0.005), 0.001);
        });
    }
}

fn spike_trap(b: &mut B) {
    for s in [-1.0f32, 1.0] {
        log(b, vec3(-1.35, 0.1, s * 0.22), vec3(1.35, 0.1, s * 0.22), 0.07, "bark_dead");
    }
    for x in [-1.05f32, 0.0, 1.05] {
        log(b, vec3(x, 0.17, -0.36), vec3(x, 0.17, 0.36), 0.05, "bark_dead");
        b.mat("rope").wrap(vec3(x, 0.13, 0.16), vec3(x, 0.13, 0.28), 0.085, 0.01, 6);
    }
    for i in 0..15 {
        let x = -1.28 + 0.183 * i as f32;
        let side = if i % 2 == 0 { 1.0f32 } else { -1.0 };
        let l = b.rng.range(0.58, 0.72);
        let foot = vec3(x, 0.05, side * -0.24);
        let tip = vec3(x + b.rng.range(-0.05, 0.05), l, side * 0.34);
        let neck = foot.lerp(tip, 0.78);
        b.mat("bark_dead").vary().cyl(foot, neck, 0.034, 0.03, 8);
        b.mat("wood_fresh").vary().cyl(neck, tip, 0.03, 0.002, 8);
    }
}

fn sandbags(b: &mut B) {
    for row in 0..6 {
        let n = if row % 2 == 0 { 5 } else { 4 };
        for i in 0..n {
            let depth: &[f32] = if row < 4 { &[-0.16, 0.16] } else { &[0.0] };
            for &z in depth {
                let x = (i as f32 - (n - 1) as f32 * 0.5) * 0.465;
                let (y, a) = (0.085 + 0.15 * row as f32, b.rng.range(-5.0, 5.0));
                let m = t(x + b.rng.range(-0.015, 0.015), y, z + b.rng.range(-0.012, 0.012)) * ry(a);
                let sag = b.rng.range(0.0, 0.02);
                b.vary().at(m, |b| {
                    let rings: Vec<Vec<Vec3>> = (0..=10).map(|k| {
                        let f = (k as f32 / 10.0 - 0.5) * 2.0;
                        let r = (1.0 - f.abs().powf(4.0)).max(0.0).powf(0.45);
                        (0..12).rev().map(|j| {
                            let a = j as f32 / 12.0 * TAU;
                            let (c, s) = (a.cos(), a.sin());
                            let w = 1.0 + 0.025 * (f * 9.0 + a * 2.0).sin();
                            vec3(f * 0.255, s.signum() * s.abs().powf(0.75) * (0.035 + 0.062 * r) * w - sag * (1.0 - f * f), c.signum() * c.abs().powf(0.7) * (0.1 + 0.085 * r) * w)
                        }).collect()
                    }).collect();
                    b.mat(["burlap", "canvas_tan"][(row + i as usize) % 4 / 3]).loft(&rings, true, true, 60.0);
                });
            }
        }
    }
}

fn table(b: &mut B) {
    b.mat("wood_dark");
    legs(b, 0.7, 0.4, 0.74, 0.035, 0.006);
    b.mat("wood").plank(vec3(0.0, 0.69, 0.4), vec3(0.68, 0.045, 0.013)).plank(vec3(0.0, 0.69, -0.4), vec3(0.68, 0.045, 0.013)).plank(vec3(0.7, 0.69, 0.0), vec3(0.013, 0.045, 0.38)).plank(vec3(-0.7, 0.69, 0.0), vec3(0.013, 0.045, 0.38));
    for i in 0..5 {
        b.mat(["wood", "planks", "wood"][i % 3]).rough_plank(vec3(0.0, 0.77, -0.4 + 0.2 * i as f32), vec3(0.8, 0.02, 0.097), 0.2);
    }
    b.mat("wood_dark").plank(vec3(0.0, 0.2, 0.0), vec3(0.7, 0.03, 0.02)).plank(vec3(-0.7, 0.2, 0.0), vec3(0.02, 0.03, 0.38)).plank(vec3(0.7, 0.2, 0.0), vec3(0.02, 0.03, 0.38));
}

fn tent(b: &mut B) {
    // Ridge along z, the opening at +z
    let (w, h, l) = (1.36f32, 1.72f32, 1.55f32);
    b.mat("bark_dead");
    for z in [-l, l] {
        b.tube_r(&[vec3(0.0, -0.05, z * 0.98), vec3(0.0, h + 0.06, z * 0.98)], &[0.026, 0.02], 7);
    }
    b.tube(&[vec3(0.0, h, -l - 0.05), vec3(0.0, h - 0.012, 0.0), vec3(0.0, h, l + 0.05)], 0.021, 7);
    let skin = |u: f32, v: f32| {
        // u across from left ground over the ridge to the right, v along
        let s = (u - 0.5) * 2.0;
        let down = s.abs();
        // The cloth hangs between the poles and is drawn tight to the pegs
        let span = (v * PI).sin();
        let belly = (down * PI).sin() * (0.075 + 0.05 * span);
        let peg = (v * TAU * 2.0).cos();
        let fold = (0.018 * (v * 31.0 + down * 5.0).sin() * down + 0.02 * peg * down * down) * (1.0 - 0.4 * span);
        let wrinkle = 0.03 * fbm(vec3(s * 2.2, v * 3.4, 0.5), 4, 256, 17) * (0.3 + down);
        let dip = 0.085 * span * (1.0 - down).powi(2);
        let out = belly * -0.62 + fold + wrinkle;
        vec3(s * w + s.signum() * out * 0.8, h * (1.0 - down) - dip + out * 0.62 + 0.02 + 0.03 * (peg * 0.5 - 0.5) * -down.powi(8), (0.5 - v) * 2.0 * l * (1.0 - 0.035 * (down * PI).sin()))
    };
    for flip in [false, true] {
        b.mat("canvas_olive").sheet(56, 44, vec2(4.2, 3.1), |u, v| skin(if flip { 1.0 - u } else { u }, v) - if flip { Vec3::Y * 0.006 } else { Vec3::ZERO });
    }
    // Hems with rope, a seam along the ridge
    for u in [0.004f32, 0.996] {
        b.mat("canvas_olive").tube(&(0..=40).map(|k| skin(u, k as f32 / 40.0)).collect::<Vec<_>>(), 0.011, 6);
    }
    for v in [0.0f32, 1.0] {
        b.tube(&(0..=48).map(|k| skin(k as f32 / 48.0, v)).collect::<Vec<_>>(), 0.01, 6);
    }
    b.mat("rope").tube(&(0..=30).map(|k| skin(0.5, k as f32 / 30.0) + Vec3::Y * 0.004).collect::<Vec<_>>(), 0.006, 5);
    // Back wall and one tied back flap
    let tri = [vec2(-w * 0.97, 0.01), vec2(w * 0.97, 0.01), vec2(0.0, h - 0.02)];
    b.at(t(0.0, 0.0, -l + 0.04), |b| {
        b.mat("canvas_olive").extrude(&tri, 0.006, 0.0);
    });
    b.at(t(0.0, 0.0, l - 0.04), |b| {
        b.mat("canvas_olive").extrude(&[vec2(-w * 0.97, 0.01), vec2(-0.12, 0.01), vec2(-0.04, h * 0.5), vec2(0.0, h - 0.02)], 0.006, 0.0);
        b.extrude(&[vec2(0.0, h - 0.02), vec2(0.48, 0.9), vec2(0.72, 0.5), vec2(w * 0.97, 0.01)].into_iter().rev().collect::<Vec<_>>(), 0.03, 0.01);
    });
    // Patches sewn onto the cloth
    for (u, v) in [(0.31f32, 0.34f32), (0.7, 0.62)] {
        b.mat("canvas_tan").vary().sheet(6, 6, vec2(0.3, 0.26), |x, y| {
            let (u, v) = (u + (x - 0.5) * 0.085, v + (y - 0.5) * 0.085);
            let out = vec3((u - 0.5).signum() * 0.78, 0.62, 0.0);
            skin(u, v) + out * 0.006
        });
    }
    b.mat("canvas_grey").bx([-w * 0.9, 0.0, -l * 0.95], [w * 0.9, 0.012, l * 0.95], 0.0);
    for s in [-1.0f32, 1.0] {
        for z in [-1.4f32, 0.0, 1.4] {
            b.mat("rope").cyl(vec3(s * w * 0.72, h * 0.3, z), vec3(s * (w + 0.12), 0.03, z * 1.06), 0.005, 0.005, 5);
            b.mat("wood").cyl(vec3(s * (w + 0.09), 0.1, z * 1.05), vec3(s * (w + 0.13), -0.08, z * 1.07), 0.014, 0.006, 6);
        }
    }
    b.at(t(-0.55, 0.012, -0.35), |b| {
        b.mat("wool_grey").bx([-0.36, 0.0, -0.85], [0.36, 0.05, 0.95], 0.02);
        b.mat("canvas_tan").cyl(vec3(-0.22, 0.1, -0.7), vec3(0.22, 0.1, -0.7), 0.065, 0.065, 16);
    });
}

fn e_waste(b: &mut B) {
    b.mat("plastic_black").at(t(0.0, -0.02, 0.0), |b| mound(b, 0.6, 0.52, 0.2, 0.08, 12));
    let place = |b: &mut B, i: usize, n: usize, lift: f32| {
        let (a, f) = (i as f32 * 2.4, (i as f32 / n as f32).sqrt());
        let y = 0.3 * (1.0 - f * f) + lift;
        let (p, q, r) = (b.rng.range(0.0, 360.0), b.rng.range(-35.0, 35.0), b.rng.range(-35.0, 35.0));
        t(a.cos() * 0.5 * f, y, a.sin() * 0.42 * f) * ry(p) * rx(q) * rz(r)
    };
    for i in 0..13 {
        let m = place(b, i, 13, 0.1);
        let kind = i % 5;
        b.at(m, |b| match kind {
            0 => {
                // Old monitor
                b.mat("plastic_tan").bx([-0.17, -0.13, 0.0], [0.17, 0.13, 0.06], 0.012);
                let ring = |k: f32, z: f32| vec![vec3(-0.16 * k, -0.12 * k, z), vec3(0.16 * k, -0.12 * k, z), vec3(0.16 * k, 0.12 * k, z), vec3(-0.16 * k, 0.12 * k, z)];
                b.loft(&[ring(0.55, -0.16), ring(1.0, 0.0)], true, true, 20.0);
                b.mat("glass").bx([-0.14, -0.1, 0.055], [0.14, 0.1, 0.064], 0.006);
            }
            1 => {
                b.mat("plastic_grey").bx([-0.09, -0.19, -0.2], [0.09, 0.19, 0.2], 0.008);
                vent(b, t(0.0, -0.08, 0.203), 0.06, 0.06);
                b.mat("plastic_black").bx([-0.07, 0.08, 0.2], [0.07, 0.11, 0.206], 0.0);
            }
            2 => {
                b.mat("plastic_black").bx([-0.2, -0.012, -0.07], [0.2, 0.012, 0.07], 0.004);
                for k in 0..36 {
                    b.mat("plastic_grey").cube(vec3(-0.176 + 0.032 * (k % 12) as f32, 0.014, -0.04 + 0.035 * (k / 12) as f32), vec3(0.013, 0.004, 0.013), 0.002);
                }
            }
            3 => {
                b.mat("plastic_white").bx([-0.14, -0.05, -0.12], [0.14, 0.05, 0.12], 0.012);
                b.mat("copper").torus(Vec3::Y * 0.06, Vec3::Y, 0.06, 0.018, 18, 6);
            }
            _ => {
                b.mat("steel").bx([-0.1, -0.02, -0.07], [0.1, 0.02, 0.07], 0.004);
                b.mat("glow_green").cube(vec3(0.08, 0.0, 0.071), vec3(0.005, 0.004, 0.002), 0.0);
            }
        });
    }
    b.scan_in("Television_01", &[], 1300, ry(28.0) * rx(-16.0), vec3(0.16, 0.36, 0.22), vec3(0.24, 0.2, 0.22));
    b.scan_in("vintage_microwave", &[], 800, ry(-40.0) * rz(14.0), vec3(-0.26, 0.32, 0.1), vec3(0.24, 0.18, 0.22));
    b.scan_in("classic_laptop", &["=classic_laptop", "=classic_laptop_screen"], 1200, ry(150.0) * rx(24.0), vec3(-0.02, 0.56, -0.16), vec3(0.17, 0.12, 0.18));
    for i in 0..6 {
        let m = place(b, i * 2 + 1, 13, 0.2);
        b.scan("circuit_board", &[], 260, m);
    }
    for i in 0..9 {
        let a = i as f32 * 0.7;
        let d = vec3(a.cos() * 0.5, 0.0, a.sin() * 0.42);
        hoses(b, ["rubber", "plastic_red", "plastic_blue", "plastic_yellow"][i % 4], &[&[d + Vec3::Y * 0.05, d * 0.7 + Vec3::Y * 0.34, d * -0.1 + vec3(0.1, 0.44, 0.0), d * -0.7 + Vec3::Y * 0.2, d * -1.05 + Vec3::Y * 0.02]], 0.006);
    }
}
