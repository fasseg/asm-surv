//! Deterministic random numbers and value noise.

use glam::{Vec3, vec3};

#[derive(Clone, Debug)]
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Self {
        Self(seed ^ 0x9E37_79B9_7F4A_7C15)
    }

    pub fn from_name(name: &str) -> Self {
        Self::new(hash_bytes(name.as_bytes()))
    }

    pub fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }

    /// 0..1
    pub fn f(&mut self) -> f32 {
        (self.next() >> 40) as f32 / (1u64 << 24) as f32
    }

    pub fn range(&mut self, lo: f32, hi: f32) -> f32 {
        lo + (hi - lo) * self.f()
    }

    pub fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }

    pub fn dir(&mut self) -> Vec3 {
        loop {
            let v = vec3(self.range(-1.0, 1.0), self.range(-1.0, 1.0), self.range(-1.0, 1.0));
            if (0.01..1.0).contains(&v.length_squared()) {
                return v.normalize();
            }
        }
    }
}

/// FNV-1a over 8 byte words, good enough for cache keys.
pub fn hash_bytes(bytes: &[u8]) -> u64 {
    let mut h = 0xcbf2_9ce4_8422_2325u64 ^ bytes.len() as u64;
    let (words, rest) = bytes.as_chunks::<8>();
    for w in words {
        h = (h ^ u64::from_le_bytes(*w)).wrapping_mul(0x0000_0100_0000_01b3);
        h ^= h >> 29;
    }
    for &b in rest {
        h = (h ^ u64::from(b)).wrapping_mul(0x0000_0100_0000_01b3);
    }
    h ^ (h >> 32)
}

fn lattice(x: i32, y: i32, z: i32, seed: u32) -> f32 {
    let mut h = (x as u32).wrapping_mul(0x8da6_b343)
        ^ (y as u32).wrapping_mul(0xd816_3841)
        ^ (z as u32).wrapping_mul(0xcb1a_b31f)
        ^ seed.wrapping_mul(0x1656_67b1);
    h = (h ^ (h >> 15)).wrapping_mul(0x2c1b_3c6d);
    h = (h ^ (h >> 12)).wrapping_mul(0x297a_2d39);
    (h ^ (h >> 15)) as f32 / u32::MAX as f32
}

/// Smooth noise in -1..1. With `period` > 0 it repeats on x and y (z is free).
pub fn noise(p: Vec3, period: i32, seed: u32) -> f32 {
    let base = p.floor();
    let f = p - base;
    let s = f * f * (Vec3::splat(3.0) - 2.0 * f);
    let b = base.as_ivec3();
    let wrap = |v: i32| if period > 0 { v.rem_euclid(period) } else { v };
    let at = |x: i32, y: i32, z: i32| lattice(wrap(b.x + x), wrap(b.y + y), b.z + z, seed);
    let mix = |a: f32, b: f32, t: f32| a + (b - a) * t;
    let plane = |z| {
        mix(mix(at(0, 0, z), at(1, 0, z), s.x), mix(at(0, 1, z), at(1, 1, z), s.x), s.y)
    };
    mix(plane(0), plane(1), s.z) * 2.0 - 1.0
}

pub fn fbm(p: Vec3, octaves: u32, period: i32, seed: u32) -> f32 {
    let (mut sum, mut amp, mut scale, mut total) = (0.0, 0.5, 1, 0.0);
    for o in 0..octaves {
        sum += amp * noise(p * scale as f32, period * scale, seed + o);
        total += amp;
        amp *= 0.5;
        scale *= 2;
    }
    sum / total
}

/// Distances to the nearest and second nearest feature point, tileable like `noise`.
pub fn worley(p: Vec3, period: i32, seed: u32) -> (f32, f32) {
    let b = p.floor().as_ivec3();
    let wrap = |v: i32| if period > 0 { v.rem_euclid(period) } else { v };
    let (mut a, mut c) = (9.0f32, 9.0f32);
    for x in -1..=1 {
        for y in -1..=1 {
            for z in -1..=1 {
                let (i, j, k) = (b.x + x, b.y + y, b.z + z);
                let r = |s| lattice(wrap(i), wrap(j), k, seed + s);
                let q = vec3(i as f32 + r(0), j as f32 + r(101), k as f32 + r(202));
                let d = p.distance(q);
                if d < a {
                    (a, c) = (d, a);
                } else if d < c {
                    c = d;
                }
            }
        }
    }
    (a, c)
}
