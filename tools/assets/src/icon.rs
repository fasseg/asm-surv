//! Software-rendered inventory icons.

use std::collections::HashMap;
use std::sync::Arc;

use cooker::scene::Image;
use glam::{Mat3, Vec2, Vec3, vec2, vec3};

use crate::mats::Mat;
use crate::mb::Model;
use crate::tex::{linear_to_srgb, srgb_to_linear};

pub const SIZE: usize = 128;
const SS: usize = 4;
const N: usize = SIZE * SS;

pub type Previews = HashMap<String, Arc<Image>>;

/// Columns: right, up, towards the viewer.
fn view(name: &str) -> Mat3 {
    let look = |yaw: f32, pitch: f32, roll: f32| {
        Mat3::from_rotation_y(yaw.to_radians())
            * Mat3::from_rotation_x(-pitch.to_radians())
            * Mat3::from_rotation_z(roll.to_radians())
    };
    let starts = |list: &[&str]| list.iter().any(|p| name.starts_with(p));
    if starts(&["wpn_grenade", "wpn_molotov", "wpn_mine", "wpn_sling"]) {
        look(125.0, 20.0, 0.0)
    } else if starts(&["wpn_", "tool_", "ammo_"]) {
        // From the right side, business end up and to the right.
        look(82.0, 12.0, -38.0)
    } else if starts(&["char_", "drone_", "arms_", "wear_"]) && !name.contains("pack") {
        look(180.0 - 28.0, 8.0, 0.0)
    } else if ["lamp_wall", "switch_box", "alarm"].contains(&name) {
        // Wall-mounted, these front to -z.
        look(180.0 + 32.0, 16.0, 0.0)
    } else {
        look(32.0, 24.0, 0.0)
    }
}

pub fn render(model: &Model, previews: &Previews) -> Vec<u8> {
    let basis = view(&model.name);
    let to_view = basis.transpose();
    let (mut lo, mut hi) = (Vec3::INFINITY, Vec3::NEG_INFINITY);
    // Hands are far apart in the bind pose, one glove is enough.
    let shown = |p: &Vec3| !["wear_gloves", "wear_gauntlets"].contains(&model.name.as_str()) || p.x > 0.0;
    for p in model.parts.iter().flat_map(|p| &p.mesh.pos).filter(|p| shown(p)) {
        let v = to_view * *p;
        (lo, hi) = (lo.min(v), hi.max(v));
    }
    let extent = (hi - lo).truncate().max_element().max(1e-4);
    let scale = N as f32 * 0.92 / extent;
    let centre = (lo + hi) * 0.5;
    let mut depth = vec![f32::NEG_INFINITY; N * N];
    let mut color = vec![Vec3::ZERO; N * N];
    let key = vec3(-0.45, 0.75, 0.6).normalize();
    let rim = vec3(0.7, 0.35, -0.6).normalize();

    for part in &model.parts {
        let mat = Mat::get(part.mat);
        let image = |k: &Option<String>| k.as_ref().and_then(|k| previews.get(k)).cloned();
        let (base, mr, glow) = (image(&mat.base), image(&mat.mr), image(&mat.emissive_tex));
        let mesh = &part.mesh;
        for t in mesh.idx.as_chunks::<3>().0 {
            if !shown(&mesh.pos[t[0] as usize]) {
                continue;
            }
            let v = t.map(|i| {
                let p = to_view * mesh.pos[i as usize] - centre;
                vec3(p.x * scale + N as f32 / 2.0, N as f32 / 2.0 - p.y * scale, p.z)
            });
            let area = (v[1] - v[0]).truncate().perp_dot((v[2] - v[0]).truncate());
            // y is flipped, so front faces have negative area.
            if area.abs() < 1e-9 || (area > 0.0 && !mat.double) {
                continue;
            }
            let min = v[0].min(v[1]).min(v[2]).truncate().max(Vec2::ZERO);
            let max = v[0].max(v[1]).max(v[2]).truncate().min(Vec2::splat(N as f32 - 1.0));
            for y in min.y as usize..=max.y as usize {
                for x in min.x as usize..=max.x as usize {
                    let p = vec2(x as f32 + 0.5, y as f32 + 0.5);
                    let w0 = (v[1].truncate() - p).perp_dot(v[2].truncate() - p) / area;
                    let w1 = (v[2].truncate() - p).perp_dot(v[0].truncate() - p) / area;
                    let w2 = 1.0 - w0 - w1;
                    if w0 < 0.0 || w1 < 0.0 || w2 < 0.0 {
                        continue;
                    }
                    let z = v[0].z * w0 + v[1].z * w1 + v[2].z * w2;
                    let at = y * N + x;
                    if z <= depth[at] {
                        continue;
                    }
                    let mix = |a: [Vec2; 3]| a[0] * w0 + a[1] * w1 + a[2] * w2;
                    let uv = mix(t.map(|i| mesh.uv[i as usize]));
                    let texel = base.as_ref().map_or([1.0; 4], |i| sample(i, uv, true));
                    if mat.cutoff > 0.0 && texel[3] < mat.cutoff {
                        continue;
                    }
                    let n: Vec3 = [w0, w1, w2]
                        .iter()
                        .zip(t)
                        .map(|(w, &i)| mesh.nrm[i as usize] * *w)
                        .sum();
                    let mut n = (to_view * n).normalize_or(Vec3::Z);
                    if n.z < 0.0 && mat.double {
                        n = -n;
                    }
                    let mr = mr.as_ref().map_or([1.0; 4], |i| sample(i, uv, false));
                    let rough = (mr[1] * mat.rough).clamp(0.08, 1.0);
                    let metal = mr[2] * mat.metallic;
                    let albedo = Vec3::from_slice(&texel) * Vec3::from(mat.tint);
                    let mut c = shade(albedo, metal, rough, n, key, rim);
                    let e = glow.as_ref().map_or([1.0; 4], |i| sample(i, uv, true));
                    c += Vec3::from(mat.emissive) * Vec3::from_slice(&e) * 0.6;
                    depth[at] = z;
                    color[at] = c;
                }
            }
        }
    }

    let mut out = Vec::with_capacity(SIZE * SIZE * 4);
    for y in 0..SIZE {
        for x in 0..SIZE {
            let (mut sum, mut hits) = (Vec3::ZERO, 0.0);
            for s in 0..SS * SS {
                let at = (y * SS + s / SS) * N + x * SS + s % SS;
                if depth[at] > f32::NEG_INFINITY {
                    // Tone mapped per sample, so highlights don't alias.
                    let c = color[at] * 1.5;
                    sum += c / (c + Vec3::splat(0.75)) * 1.5;
                    hits += 1.0;
                }
            }
            let c = sum / f32::max(hits, 1.0);
            let a = hits / (SS * SS) as f32;
            out.extend([c.x, c.y, c.z].map(|v| (linear_to_srgb(v) * 255.0 + 0.5) as u8));
            out.push((a * 255.0 + 0.5) as u8);
        }
    }
    out
}

fn shade(albedo: Vec3, metal: f32, rough: f32, n: Vec3, key: Vec3, rim: Vec3) -> Vec3 {
    let view = Vec3::Z;
    let f0 = Vec3::splat(0.04).lerp(albedo, metal);
    let diffuse = albedo * (1.0 - metal);
    let wrap = ((n.dot(key) + 0.25) / 1.25).max(0.0);
    let sky = 0.5 + 0.5 * n.y;
    let spec = |l: Vec3| {
        let h = (l + view).normalize();
        let a = rough * rough;
        let d = n.dot(h).max(0.0).powi(2) * (a * a - 1.0) + 1.0;
        (a * a / (d * d * 4.0)).min(12.0) * n.dot(l).max(0.0)
    };
    // A soft studio: bright above and in front, dark below.
    let r = 2.0 * n.dot(view) * n - view;
    let studio = 0.18 + 0.75 * (0.5 + 0.5 * r.y).powi(2) + 0.35 * r.dot(key).max(0.0).powi(3);
    let fresnel = f0 + (Vec3::ONE - f0) * (1.0 - n.z.max(0.0)).powi(5) * (1.0 - rough * 0.8);
    diffuse * (vec3(1.0, 0.95, 0.88) * wrap * 1.9 + vec3(0.5, 0.56, 0.64) * (0.25 + 0.5 * sky))
        + fresnel * studio * 1.2
        + f0 * (spec(key) * 1.6 + spec(rim) * 1.2)
        + diffuse * n.dot(rim).max(0.0) * 0.5
}

/// Nearest texel of the preview, repeating.
fn sample(image: &Image, uv: Vec2, srgb: bool) -> [f32; 4] {
    let wrap = |v: f32, n: u32| (((v - v.floor()) * n as f32) as u32).min(n - 1);
    let (x, y) = (wrap(uv.x, image.width), wrap(uv.y, image.height));
    let at = ((y * image.width + x) * 4) as usize;
    let p: [f32; 4] = std::array::from_fn(|i| f32::from(image.pixels[at + i]) / 255.0);
    if srgb { [srgb_to_linear(p[0]), srgb_to_linear(p[1]), srgb_to_linear(p[2]), p[3]] } else { p }
}
