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
    } else if ["item_meat", "item_meat_cooked", "item_kelp", "item_aloe", "item_herb", "item_stick", "item_bone", "item_blade", "item_feather", "item_glass", "item_plastic", "item_paper", "item_book", "item_tool_head", "item_splint", "item_egg_fried", "item_stew", "item_tea", "item_silicon", "item_scrap", "item_berries", "item_jerky", "item_charcoal_pills", "item_receiver", "item_grip", "item_haft", "item_nails"].contains(&name) {
        // Flat things are seen from further above.
        look(28.0, 56.0, 0.0)
    } else {
        look(32.0, 24.0, 0.0)
    }
}

pub fn render(model: &Model, previews: &Previews) -> Vec<u8> {
    let basis = view(&model.name);
    let to_view = basis.transpose();
    let (mut lo, mut hi) = (Vec3::INFINITY, Vec3::NEG_INFINITY);
    // Hands are far apart in the bind pose, one glove is enough.
    let shown = |p: &Vec3| !["wear_gloves", "wear_gauntlets"].iter().any(|n| model.name.starts_with(n)) || p.x > 0.0;
    // Boots stand beside each other, not as wide as in the bind pose.
    let feet = ["wear_boots", "wear_sandals"].iter().any(|n| model.name.starts_with(n));
    let apart = if feet { model.parts.iter().flat_map(|p| &p.mesh.pos).map(|p| p.x.abs()).fold(f32::INFINITY, f32::min) - 0.008 } else { 0.0 };
    let stand = |p: Vec3| p - Vec3::X * p.x.signum() * apart;
    for p in model.parts.iter().flat_map(|p| &p.mesh.pos).filter(|p| shown(p)) {
        let v = to_view * stand(*p);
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
        let (base, mr, glow, relief) = (image(&mat.base), image(&mat.mr), image(&mat.emissive_tex), image(&mat.normal));
        let mesh = &part.mesh;
        for t in mesh.idx.as_chunks::<3>().0 {
            if !shown(&mesh.pos[t[0] as usize]) {
                continue;
            }
            let v = t.map(|i| {
                let p = to_view * stand(mesh.pos[i as usize]) - centre;
                vec3(p.x * scale + N as f32 / 2.0, N as f32 / 2.0 - p.y * scale, p.z)
            });
            let area = (v[1] - v[0]).truncate().perp_dot((v[2] - v[0]).truncate());
            // y is flipped, so front faces have negative area.
            if area.abs() < 1e-9 || (area > 0.0 && !mat.double) {
                continue;
            }
            // Directions of the texture in view space, for the relief
            let (e1, e2) = (mesh.pos[t[1] as usize] - mesh.pos[t[0] as usize], mesh.pos[t[2] as usize] - mesh.pos[t[0] as usize]);
            let (d1, d2) = (mesh.uv[t[1] as usize] - mesh.uv[t[0] as usize], mesh.uv[t[2] as usize] - mesh.uv[t[0] as usize]);
            let turn = d1.perp_dot(d2).signum();
            let along = to_view * ((e1 * d2.y - e2 * d1.y) * turn).normalize_or_zero();
            let up = to_view * ((e1 * d2.x - e2 * d1.x) * turn).normalize_or_zero();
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
                    if let Some(i) = &relief {
                        let q = sample(i, uv, false);
                        let q = (vec2(q[0], q[1]) * 2.0 - 1.0) * 1.15;
                        n = (n + along * q.x + up * q.y).normalize_or(n);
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

    occlude(&depth, &mut color, scale);
    // Dark and pale things get the same share of attention.
    let (sum, count) = depth.iter().zip(&color).filter(|(d, _)| **d > f32::NEG_INFINITY).fold((0.0, 0.0), |(s, n), (_, c)| (s + c.element_sum().min(3.0) / 3.0, n + 1.0));
    let exposure = 1.5 * (0.14 / (sum / f32::max(count, 1.0)).max(0.01)).clamp(0.4, 5.0).powf(0.68);

    let mut out = Vec::with_capacity(SIZE * SIZE * 4);
    for y in 0..SIZE {
        for x in 0..SIZE {
            let (mut sum, mut hits) = (Vec3::ZERO, 0.0);
            for s in 0..SS * SS {
                let at = (y * SS + s / SS) * N + x * SS + s % SS;
                if depth[at] > f32::NEG_INFINITY {
                    // Tone mapped per sample, so highlights don't alias.
                    let c = color[at] * exposure;
                    sum += c / (c + Vec3::splat(0.75)) * 1.5;
                    hits += 1.0;
                }
            }
            let c = sum / f32::max(hits, 1.0);
            let c = (c + (c - Vec3::splat(c.dot(vec3(0.21, 0.72, 0.07)))) * 0.18).clamp(Vec3::ZERO, Vec3::ONE);
            let a = hits / (SS * SS) as f32;
            out.extend([c.x, c.y, c.z].map(|v| (linear_to_srgb(v) * 255.0 + 0.5) as u8));
            out.push((a * 255.0 + 0.5) as u8);
        }
    }
    out
}

/// Darkens creases and contacts by what stands in front nearby.
fn occlude(depth: &[f32], color: &mut [Vec3], scale: f32) {
    const RAYS: usize = 20;
    let reach = N as f32 * 0.055;
    for y in 0..N {
        for x in 0..N {
            let z = depth[y * N + x];
            if z == f32::NEG_INFINITY {
                continue;
            }
            let turn = ((x * 7 + y * 13) % 16) as f32 * 0.39;
            let mut hidden = 0.0;
            for i in 0..RAYS {
                let far = reach * (i as f32 + 0.7) / RAYS as f32;
                let d = Vec2::from_angle(i as f32 * 2.4 + turn) * far;
                let (px, py) = (x as f32 + d.x, y as f32 + d.y);
                if px < 0.0 || py < 0.0 || px >= N as f32 || py >= N as f32 {
                    continue;
                }
                let rise = (depth[py as usize * N + px as usize] - z) * scale;
                if rise > far * 0.35 + 1.0 {
                    hidden += (1.0 - (rise / (reach * 3.0)).min(1.0)) * 1.2;
                }
            }
            color[y * N + x] *= 1.0 - 0.62 * (hidden / RAYS as f32).min(1.0);
        }
    }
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
    // A studio: large soft box above to the left, a strip on the right, dark floor.
    let r = 2.0 * n.dot(view) * n - view;
    let soft = 0.12 + rough * 0.5;
    let lit = |x: f32, at: f32| ((x - at) / soft + 0.5).clamp(0.0, 1.0);
    let studio = 0.1 + 0.22 * (0.5 + 0.5 * r.y) + 1.15 * lit(r.dot(key), 0.62) * (1.0 - rough * 0.45) + 0.6 * lit(r.dot(rim), 0.55) + 0.25 * lit(r.y, 0.0);
    let fresnel = f0 + (Vec3::ONE - f0) * (1.0 - n.z.max(0.0)).powi(5) * (1.0 - rough * 0.8);
    diffuse * (vec3(1.0, 0.95, 0.88) * wrap * 1.9 + vec3(0.5, 0.56, 0.64) * (0.25 + 0.5 * sky))
        + fresnel * studio * 1.2
        + f0 * (spec(key) * 1.6 + spec(rim) * 1.2)
        + diffuse * n.dot(rim).max(0.0) * 0.9
}

/// Nearest texel of the preview, repeating.
fn sample(image: &Image, uv: Vec2, srgb: bool) -> [f32; 4] {
    let wrap = |v: f32, n: u32| (((v - v.floor()) * n as f32) as u32).min(n - 1);
    let (x, y) = (wrap(uv.x, image.width), wrap(uv.y, image.height));
    let at = ((y * image.width + x) * 4) as usize;
    let p: [f32; 4] = std::array::from_fn(|i| f32::from(image.pixels[at + i]) / 255.0);
    if srgb { [srgb_to_linear(p[0]), srgb_to_linear(p[1]), srgb_to_linear(p[2]), p[3]] } else { p }
}
