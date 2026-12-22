//! Mip generation and block compression.

use intel_tex_2::{RgSurface, RgbaSurface, bc5, bc7};
use rayon::prelude::*;

use crate::error::{Result, ensure};
use crate::pak::{self, BLOCK_BYTES, mip_count};
use crate::scene::{Image, Role};

/// Block rows per compression job.
const JOB_BLOCK_ROWS: usize = 16;
/// Largest side Vulkan implementations commonly accept.
const MAX_SIDE: u32 = 16384;

/// One mip level in filtering space: linear light, or a unit vector for normals.
struct Level {
    width: usize,
    height: usize,
    texels: Vec<[f32; 4]>,
}

pub fn cook(image: &Image, role: Role) -> Result<pak::Texture> {
    let (width, height) = (image.width, image.height);
    ensure!(
        (1..=MAX_SIDE).contains(&width) && (1..=MAX_SIDE).contains(&height),
        "unsupported size {width}x{height}"
    );
    ensure!(
        image.pixels.len() == width as usize * height as usize * 4,
        "pixel data does not match {width}x{height}"
    );

    let has_alpha =
        role == Role::Color && image.pixels.as_chunks::<4>().0.iter().any(|p| p[3] != 255);
    let mut level = decode(image, role);
    let mut data = Vec::with_capacity(pak::mip_chain_bytes(width, height));
    let mips = mip_count(width, height);
    for mip in 0..mips {
        if mip > 0 {
            level = downsample(&level, role);
        }
        data.extend(compress(&level, role, has_alpha));
    }
    Ok(pak::Texture { width, height, mip_count: mips, format: pak::vk_format(role), data })
}

fn decode(image: &Image, role: Role) -> Level {
    let unorm: [f32; 256] = std::array::from_fn(|i| i as f32 / 255.0);
    let linear = unorm.map(srgb_to_linear);
    let texels = image
        .pixels
        .as_chunks::<4>()
        .0
        .iter()
        .map(|p| {
            let [r, g, b, a] = p.map(usize::from);
            match role {
                Role::Color => [linear[r], linear[g], linear[b], unorm[a]],
                Role::MetallicRoughness => [unorm[r], unorm[g], unorm[b], 1.0],
                Role::Normal => unit_normal([r, g, b].map(|v| unorm[v] * 2.0 - 1.0)),
            }
        })
        .collect();
    Level { width: image.width as usize, height: image.height as usize, texels }
}

fn unit_normal(n: [f32; 3]) -> [f32; 4] {
    let [x, y, z] = crate::math::normalize(n).unwrap_or([0.0, 0.0, 1.0]);
    [x, y, z, 1.0]
}

fn srgb_to_linear(v: f32) -> f32 {
    if v <= 0.04045 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }
}

fn linear_to_srgb(v: f32) -> f32 {
    if v <= 0.003_130_8 { v * 12.92 } else { 1.055 * v.powf(1.0 / 2.4) - 0.055 }
}

/// Source texels and weights covering each destination texel. Odd sizes get three taps.
fn box_taps(src: usize, dst: usize) -> Vec<Vec<(usize, f32)>> {
    (0..dst)
        .map(|d| {
            // In units of 1/dst source texels, so everything stays integral.
            let (start, end) = (d * src, (d + 1) * src);
            (start / dst..end.div_ceil(dst))
                .map(|s| {
                    let overlap = end.min((s + 1) * dst) - start.max(s * dst);
                    (s, overlap as f32 / src as f32)
                })
                .collect()
        })
        .collect()
}

fn downsample(src: &Level, role: Role) -> Level {
    let (width, height) = ((src.width / 2).max(1), (src.height / 2).max(1));
    let columns = box_taps(src.width, width);
    let rows = box_taps(src.height, height);
    let mut texels = Vec::with_capacity(width * height);
    for row in &rows {
        for column in &columns {
            let mut sum = [0.0f32; 4];
            for &(y, wy) in row {
                for &(x, wx) in column {
                    let texel = src.texels[y * src.width + x];
                    for (total, value) in sum.iter_mut().zip(texel) {
                        *total += value * wx * wy;
                    }
                }
            }
            texels.push(match role {
                Role::Normal => unit_normal([sum[0], sum[1], sum[2]]),
                Role::Color | Role::MetallicRoughness => sum,
            });
        }
    }
    Level { width, height, texels }
}

fn compress(level: &Level, role: Role, has_alpha: bool) -> Vec<u8> {
    let quantize = |v: f32| (v * 255.0).round() as u8;
    match role {
        Role::Color => {
            let settings =
                if has_alpha { bc7::alpha_basic_settings() } else { bc7::opaque_basic_settings() };
            let texel = |[r, g, b, a]: [f32; 4]| {
                let [r, g, b] = [r, g, b].map(|v| quantize(linear_to_srgb(v)));
                [r, g, b, quantize(a)]
            };
            compress_bc7(level, texel, &settings)
        }
        Role::MetallicRoughness => {
            compress_bc7(level, |t| t.map(quantize), &bc7::opaque_basic_settings())
        }
        Role::Normal => {
            let texel = |[x, y, ..]: [f32; 4]| [x, y].map(|v| quantize(v * 0.5 + 0.5));
            compress_blocks(level, texel, |data, width, height, out| {
                let stride = width * 2;
                bc5::compress_blocks_into(&RgSurface { data, width, height, stride }, out);
            })
        }
    }
}

fn compress_bc7(
    level: &Level,
    texel: impl Fn([f32; 4]) -> [u8; 4],
    settings: &bc7::EncodeSettings,
) -> Vec<u8> {
    compress_blocks(level, texel, |data, width, height, out| {
        let stride = width * 4;
        bc7::compress_blocks_into(settings, &RgbaSurface { data, width, height, stride }, out);
    })
}

/// Quantizes, pads to whole blocks by repeating the edge, and encodes strips in parallel.
fn compress_blocks<const N: usize>(
    level: &Level,
    texel: impl Fn([f32; 4]) -> [u8; N],
    encode: impl Fn(&[u8], u32, u32, &mut [u8]) + Sync,
) -> Vec<u8> {
    let width = level.width.next_multiple_of(4);
    let height = level.height.next_multiple_of(4);
    let mut pixels = Vec::with_capacity(width * height * N);
    for y in 0..height {
        let row = y.min(level.height - 1) * level.width;
        let start = pixels.len();
        pixels.extend(level.texels[row..row + level.width].iter().flat_map(|&t| texel(t)));
        let last: [u8; N] = texel(level.texels[row + level.width - 1]);
        while pixels.len() < start + width * N {
            pixels.extend(last);
        }
    }

    let mut blocks = vec![0; width / 4 * (height / 4) * BLOCK_BYTES];
    blocks
        .par_chunks_mut(width / 4 * BLOCK_BYTES * JOB_BLOCK_ROWS)
        .zip(pixels.par_chunks(width * N * 4 * JOB_BLOCK_ROWS))
        .for_each(|(out, strip)| {
            let rows = strip.len() / (width * N);
            encode(strip, width as u32, rows as u32, out);
        });
    blocks
}

#[cfg(test)]
mod tests {
    use super::*;

    fn image(width: u32, height: u32, f: impl Fn(u32, u32) -> [u8; 4]) -> Image {
        let pixels = (0..height).flat_map(|y| (0..width).map(move |x| (x, y)));
        Image { width, height, pixels: pixels.flat_map(|(x, y)| f(x, y)).collect() }
    }

    /// Decodes mip 0 back to N channels per texel, without the padding.
    fn decode_mip0<const N: usize>(texture: &pak::Texture) -> Vec<[u8; N]> {
        let (w, h) = (texture.width as usize, texture.height as usize);
        let mut out = vec![[0; N]; w * h];
        for (i, block) in
            texture.data.as_chunks::<16>().0.iter().take(w.div_ceil(4) * h.div_ceil(4)).enumerate()
        {
            let mut texels = [0u8; 64];
            if N == 2 {
                bcdec_rs::bc5(block, &mut texels, 8, false);
            } else {
                bcdec_rs::bc7(block, &mut texels, 16);
            }
            let (bx, by) = (i % w.div_ceil(4) * 4, i / w.div_ceil(4) * 4);
            for (t, texel) in texels.as_chunks::<N>().0.iter().take(16).enumerate() {
                let (x, y) = (bx + t % 4, by + t / 4);
                if x < w && y < h {
                    out[y * w + x].copy_from_slice(texel);
                }
            }
        }
        out
    }

    fn assert_similar<const N: usize>(texture: &pak::Texture, source: &Image, tolerance: i32) {
        let decoded = decode_mip0::<N>(texture);
        for (i, (got, want)) in
            decoded.iter().zip(source.pixels.as_chunks::<4>().0.iter()).enumerate()
        {
            for c in 0..N {
                let diff = (i32::from(got[c]) - i32::from(want[c])).abs();
                assert!(diff <= tolerance, "texel {i} channel {c}: {got:?} vs {want:?}");
            }
        }
    }

    #[test]
    fn odd_sized_color_survives_compression() {
        let source = image(37, 21, |x, y| [(x * 6) as u8, (y * 11) as u8, 90, (255 - x * 3) as u8]);
        let texture = cook(&source, Role::Color).unwrap();
        assert_eq!((texture.format, texture.mip_count), (146, 6));
        assert_eq!(texture.data.len(), pak::mip_chain_bytes(37, 21));
        assert_similar::<4>(&texture, &source, 12);
    }

    #[test]
    fn metallic_roughness_ignores_alpha() {
        let source = image(16, 16, |x, y| [255, (x * 12) as u8, (y * 12) as u8, 255]);
        let mut transparent = source.clone();
        transparent.pixels.iter_mut().skip(3).step_by(4).for_each(|a| *a = 0);
        let texture = cook(&transparent, Role::MetallicRoughness).unwrap();
        assert_eq!(texture.format, 145);
        assert_similar::<4>(&texture, &source, 12);
    }

    #[test]
    fn normals_are_unit_length_in_bc5() {
        let source = image(10, 6, |x, _| {
            let angle = (x as f32 - 5.0) * 0.1;
            [angle.sin(), 0.0, angle.cos(), 1.0].map(|v| ((v * 0.5 + 0.5) * 255.0).round() as u8)
        });
        let texture = cook(&source, Role::Normal).unwrap();
        assert_eq!(texture.format, 141);
        assert_similar::<2>(&texture, &source, 4);
    }

    #[test]
    fn box_filter_covers_every_source_texel_equally() {
        for (src, dst) in [(8, 4), (7, 3), (13, 6), (1, 1), (3, 1)] {
            let mut coverage = vec![0.0; src];
            for taps in box_taps(src, dst) {
                assert!((taps.iter().map(|t| t.1).sum::<f32>() - 1.0).abs() < 1e-6);
                taps.iter().for_each(|&(s, w)| coverage[s] += w);
            }
            let share = dst as f32 / src as f32;
            assert!(coverage.iter().all(|c| (c - share).abs() < 1e-6), "{src} -> {dst}");
        }
    }

    #[test]
    fn color_mips_average_in_linear_light() {
        let source = image(2, 2, |x, _| if x == 0 { [0, 0, 0, 255] } else { [255; 4] });
        let half = downsample(&decode(&source, Role::Color), Role::Color);
        assert_eq!((half.width, half.height), (1, 1));
        assert_eq!((linear_to_srgb(half.texels[0][0]) * 255.0).round(), 188.0);
    }
}
