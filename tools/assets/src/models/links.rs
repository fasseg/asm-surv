//! What runs between devices: cables, water pipes, roller tracks. Pieces lie along z with their middle at the origin;
//! the game strings them together and picks the length that needs the least stretching (app/links.c).

use glam::{Vec3, vec3};

use crate::mb::{B, ry, t};

/// Metres, by the last word of the name.
fn length(size: &str) -> f32 {
    match size {
        "short" => 0.3,
        "third" => 0.42,
        "half" => 0.6,
        "most" => 0.85,
        _ => 1.2,
    }
}

pub fn build(b: &mut B, name: &str) -> bool {
    let Some((kind, size)) = name.strip_prefix("link_").map(|n| n.split_once('_').unwrap_or((n, ""))) else { return false };
    let half = length(size) * 0.5;
    match kind {
        // A little longer than their share, so that bends stay closed
        "cable" => {
            b.mat("rubber").tube(&[vec3(0.0, 0.0, -half - 0.008), vec3(0.0, 0.0, half + 0.008)], 0.02, 6);
        }
        "pipe" => {
            b.mat("plastic_blue_worn").tube(&[vec3(0.0, 0.0, -half - 0.01), vec3(0.0, 0.0, half + 0.01)], 0.05, 12);
            // One coupling each, over the joint with the next
            b.cyl(vec3(0.0, 0.0, half - 0.05), vec3(0.0, 0.0, half + 0.05), 0.064, 0.064, 12);
        }
        "elbow" => {
            b.mat("plastic_blue_worn").sphere(Vec3::ZERO, Vec3::splat(0.07), 12);
        }
        // Goods ride at height 0
        "track" => {
            b.mat("steel");
            for s in [-1.0f32, 1.0] {
                b.bx([s * 0.19 - 0.012, -0.07, -half], [s * 0.19 + 0.012, 0.025, half], 0.0);
            }
            let n = (half * 2.0 / 0.1).round() as i32;
            for i in 0..n {
                let z = -half + (i as f32 + 0.5) * 2.0 * half / n as f32;
                b.cyl(vec3(-0.18, -0.02, z), vec3(0.18, -0.02, z), 0.02, 0.02, 6);
            }
        }
        // Stands on y = 0, half a metre high
        "leg" => {
            b.mat("steel_dark");
            for s in [-1.0f32, 1.0] {
                b.bx([s * 0.17 - 0.015, 0.0, -0.015], [s * 0.17 + 0.015, 0.5, 0.015], 0.0);
            }
            b.bx([-0.17, 0.2, -0.01], [0.17, 0.23, 0.01], 0.0);
        }
        // The conveyor's belt while it runs: a bare one over the painted one, and the marks that move along it
        "band" => {
            b.mat("rubber").bx([-0.33, -0.002, -1.41], [0.33, 0.002, 1.41], 0.0);
        }
        "chevron" => {
            b.mat("decal_yellow");
            for s in [-1.0f32, 1.0] {
                b.at(t(s * 0.05, 0.0, 0.0) * ry(s * -45.0), |b| {
                    b.cube(Vec3::ZERO, vec3(0.055, 0.0025, 0.009), 0.0);
                });
            }
        }
        _ => return false,
    }
    true
}
