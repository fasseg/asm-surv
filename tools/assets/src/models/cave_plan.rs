//! Caves as the game knows them: air cut out of a grid of cells, the boxes of the rock around it and the table of
//! shapes. `assets caves boxes` prints the entries of models.def, `assets caves shapes` common/world/cave_shapes.c.
//! `models::caves` puts the rock that is seen in front of the boxes.

use std::fmt::Write;

use glam::{IVec3, Vec2, Vec3, ivec3, vec2, vec3};

use crate::noise::{fbm, hash_bytes};

/// Side of a cell on the ground.
pub const CELL: f32 = 0.2;
/// Where layers of cells begin and end. The floor lies on 0, walls stand up to 2.4 m, above that every layer is a bed
/// of the roof that may stop short of the one below.
pub const LAYERS: [f32; 12] = [-1.8, -0.6, 0.0, 0.6, 1.4, 2.4, 2.8, 3.3, 3.9, 4.5, 5.1, 5.7];
/// The layer that stands on the floor, and the first of the roof
pub const FLOOR: i32 = 2;
const ROOF: i32 = 5;
/// Up to here the first metres stick out of a gentle slope: a crag, closed from outside. Behind it only the inside is seen.
pub const BACK: f32 = -8.8;
/// How far the crag stands beyond the opening on each side.
const BESIDE: f32 = 3.8;
/// The doorstep: rock in front of the mouth, level with the floor.
pub const STEP: f32 = 1.0;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Cell {
    Rock,
    /// Inside the cave
    Air,
    /// Under the sky
    Out,
}

pub struct Room {
    pub at: [f32; 2],
    pub half: [f32; 2],
    pub turn: f32,
    pub high: f32,
}

/// Uses of a place, in the order of `cave_use`.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Use {
    Ore,
    Loot,
    Lair,
    Prop,
    Light,
}

/// What for, x and z. It faces the middle of its room.
pub struct Spot(pub Use, pub f32, pub f32);

pub struct Design {
    pub name: &'static str,
    pub seed: u32,
    /// Half width and height of the opening
    pub mouth: [f32; 2],
    /// Passages: x, z, half width, height
    pub ways: &'static [&'static [[f32; 4]]],
    pub rooms: &'static [Room],
    /// Fallen blocks and benches: lower and upper corner
    pub blocks: &'static [[f32; 6]],
    /// Stalagmites: x, z, height, radius at the foot
    pub drips: &'static [[f32; 4]],
    pub spots: &'static [Spot],
}

use Use::{Lair, Light, Loot, Ore, Prop};

pub const CAVES: [Design; 4] = [
    Design {
        name: "cave_den",
        seed: 11,
        mouth: [1.8, 2.8],
        ways: &[&[[0.0, 1.0, 1.8, 2.8], [0.0, -2.6, 1.8, 2.8], [0.4, -5.0, 1.9, 2.8]]],
        rooms: &[Room { at: [0.6, -7.8], half: [3.7, 4.0], turn: 10.0, high: 4.0 }],
        blocks: &[[2.8, 0.0, -6.4, 4.4, 0.6, -5.4], [-3.4, 0.0, -8.6, -2.6, 0.6, -7.6]],
        drips: &[[-1.5, -10.4, 0.9, 0.16], [-1.15, -10.7, 0.4, 0.1], [4.0, -8.2, 0.6, 0.13]],
        spots: &[Spot(Ore, -2.1, -9.4), Spot(Ore, -2.3, -6.4), Spot(Ore, 3.3, -9.2), Spot(Ore, 2.2, -10.7), Spot(Loot, 0.5, -10.7), Spot(Lair, 1.0, -8.2), Spot(Prop, 3.6, -7.3), Spot(Prop, -0.7, -10.1), Spot(Light, -2.5, -7.3), Spot(Light, 1.3, -11.2)],
    },
    Design {
        name: "cave_bend",
        seed: 23,
        mouth: [1.8, 2.8],
        ways: &[&[[0.0, 1.0, 1.8, 2.8], [0.0, -3.2, 1.9, 2.8], [-1.9, -6.6, 1.9, 2.8], [-2.4, -9.6, 1.9, 2.8], [-0.4, -12.4, 2.0, 2.8]]],
        rooms: &[Room { at: [1.2, -15.2], half: [4.4, 3.7], turn: -20.0, high: 4.6 }],
        blocks: &[[4.2, 0.0, -17.0, 5.8, 0.6, -16.2]],
        drips: &[[2.9, -17.9, 1.1, 0.18], [2.5, -18.2, 0.5, 0.11], [-2.5, -13.5, 0.7, 0.14]],
        spots: &[Spot(Ore, -2.2, -16.5), Spot(Ore, 5.0, -15.2), Spot(Ore, 2.7, -13.0), Spot(Ore, 3.9, -17.6), Spot(Ore, -2.3, -14.6), Spot(Loot, 1.6, -18.1), Spot(Loot, -1.2, -17.4), Spot(Lair, 1.6, -15.6), Spot(Prop, 0.3, -17.9), Spot(Prop, 3.6, -13.9), Spot(Light, -2.8, -15.6), Spot(Light, 4.9, -14.1), Spot(Light, -1.2, -9.4)],
    },
    Design {
        name: "cave_halls",
        seed: 37,
        mouth: [2.0, 2.8],
        ways: &[&[[0.0, 1.0, 2.0, 2.8], [0.0, -2.8, 1.85, 2.8], [-0.6, -5.4, 1.9, 2.8]], &[[-1.2, -9.0, 1.95, 2.8], [1.0, -12.6, 1.9, 2.8], [2.8, -15.4, 1.95, 2.8]]],
        rooms: &[Room { at: [-1.2, -8.2], half: [4.2, 3.7], turn: 25.0, high: 4.0 }, Room { at: [2.6, -18.8], half: [5.0, 4.3], turn: 0.0, high: 5.1 }],
        blocks: &[[0.0, 0.0, -18.2, 1.4, 0.6, -17.0], [-2.6, 0.0, -18.6, -1.4, 0.6, -17.6], [-2.6, 0.6, -18.6, -2.0, 1.4, -17.8], [-3.6, 0.0, -6.4, -2.4, 0.6, -5.6]],
        drips: &[[0.2, -20.5, 2.3, 0.3], [0.65, -20.9, 0.8, 0.14], [-0.3, -20.95, 0.45, 0.11], [5.4, -17.6, 0.7, 0.14], [-3.6, -10.4, 0.9, 0.16], [-3.25, -10.7, 0.4, 0.1]],
        spots: &[Spot(Ore, -4.3, -9.2), Spot(Ore, -4.2, -7.0), Spot(Ore, -2.3, -11.3), Spot(Ore, 2.3, -7.2), Spot(Ore, -1.6, -20.0), Spot(Ore, -1.2, -16.7), Spot(Ore, 6.4, -18.9), Spot(Ore, 5.7, -16.6), Spot(Ore, 4.4, -21.7), Spot(Loot, 1.8, -21.8), Spot(Loot, 6.3, -20.7), Spot(Loot, -4.9, -8.1), Spot(Lair, 3.2, -19.4), Spot(Lair, -1.8, -8.0), Spot(Prop, 4.0, -16.2), Spot(Prop, 1.9, -6.0), Spot(Prop, 3.1, -21.9), Spot(Light, -1.8, -18.9), Spot(Light, 6.9, -19.9), Spot(Light, 2.8, -9.0)],
    },
    Design {
        name: "cave_long",
        seed: 53,
        mouth: [1.8, 2.8],
        ways: &[
            &[[0.0, 1.0, 1.8, 2.8], [0.0, -3.0, 1.9, 2.8], [1.4, -7.0, 1.9, 2.8], [0.4, -11.4, 1.9, 2.8], [-1.6, -15.4, 1.95, 3.0], [-0.6, -20.0, 1.9, 2.8], [1.8, -24.0, 1.9, 2.8], [1.4, -28.0, 1.9, 2.8]],
            &[[-1.6, -15.4, 1.9, 2.8], [-5.0, -17.0, 1.9, 2.8], [-8.0, -19.2, 1.9, 2.8]],
        ],
        rooms: &[
            Room { at: [-1.4, -15.0], half: [2.8, 2.6], turn: 0.0, high: 3.4 },
            Room { at: [0.6, -30.6], half: [4.2, 3.8], turn: 15.0, high: 5.0 },
            Room { at: [-9.0, -20.2], half: [2.7, 2.5], turn: 0.0, high: 3.4 },
        ],
        blocks: &[[-2.4, 0.0, -31.8, -1.0, 0.6, -30.8], [-10.2, 0.0, -18.6, -9.0, 0.6, -18.0], [2.8, 0.0, -29.4, 4.2, 0.6, -28.6]],
        drips: &[[2.9, -32.7, 1.0, 0.17], [3.25, -32.3, 0.5, 0.1], [-2.0, -28.7, 0.8, 0.15], [-3.6, -13.7, 0.5, 0.11], [-8.3, -21.6, 0.7, 0.14]],
        spots: &[Spot(Ore, -3.4, -14.8), Spot(Ore, -10.9, -20.0), Spot(Ore, -9.8, -21.6), Spot(Ore, -2.9, -31.9), Spot(Ore, -2.7, -29.8), Spot(Ore, 3.9, -31.6), Spot(Ore, 0.8, -33.4), Spot(Loot, -7.8, -20.8), Spot(Loot, -0.8, -33.3), Spot(Loot, 2.0, -33.0), Spot(Lair, 0.8, -30.8), Spot(Prop, 4.0, -30.2), Spot(Prop, -10.8, -18.9), Spot(Prop, -2.6, -13.6), Spot(Light, -2.1, -33.0), Spot(Light, 0.8, -14.2), Spot(Light, -7.3, -19.6)],
    },
];

fn smooth(lo: f32, hi: f32, v: f32) -> f32 {
    let t = ((v - lo) / (hi - lo)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

/// -1..1, one value for each joint block of `side` metres
fn chance(p: Vec2, side: f32, seed: u32) -> f32 {
    let c = (p / side).floor().as_ivec2();
    let h = hash_bytes(&[c.x.to_le_bytes(), c.y.to_le_bytes(), seed.to_le_bytes(), [7; 4]].concat());
    (h >> 40) as f32 / (1u64 << 23) as f32 - 1.0
}

impl Design {
    /// How far a place is from the walls, negative in the rock, and the height of the roof there.
    pub fn plan(&self, p: Vec2) -> (f32, f32) {
        let (mut open, mut high) = (f32::MIN, 0.0f32);
        let calm = smooth(-0.6, -2.4, p.y);
        let q = vec3(p.x, p.y, 0.5) * 0.45;
        for way in self.ways {
            for w in way.windows(2) {
                let ([ax, az, aw, ah], [bx, bz, bw, bh]) = (w[0], w[1]);
                let (a, ab) = (vec2(ax, az), vec2(bx - ax, bz - az));
                let t = ((p - a).dot(ab) / ab.length_squared()).clamp(0.0, 1.0);
                let d = aw + (bw - aw) * t - p.distance(a + ab * t) + calm * 0.5 * (0.35 + fbm(q * 1.2, 2, 0, self.seed)).max(0.0);
                open = open.max(d);
                if d > 0.0 {
                    high = high.max(ah + (bh - ah) * t);
                }
            }
        }
        for r in self.rooms {
            let half = Vec2::from(r.half);
            let q2 = Vec2::from_angle(-r.turn.to_radians()).rotate(p - Vec2::from(r.at)) / half;
            // Between a circle and a square, as jointed rock breaks
            let l = (q2.x.abs().powf(2.6) + q2.y.abs().powf(2.6)).powf(1.0 / 2.6);
            let d = (1.0 - l) * half.min_element() + 0.6 * fbm(q, 3, 0, self.seed + 9);
            open = open.max(d);
            if d > 0.0 {
                high = high.max(2.4 + (r.high - 2.4) * smooth(-0.3, half.min_element() * 0.62, d));
            }
        }
        (open, high)
    }

    /// The way a thing on a spot faces: the middle of the nearest room, animals the way out.
    fn faces(&self, s: &Spot) -> f32 {
        let p = vec2(s.1, s.2);
        let middle = self.rooms.iter().map(|r| Vec2::from(r.at)).min_by(|a, b| a.distance(p).total_cmp(&b.distance(p))).unwrap_or(Vec2::ZERO);
        let to = if s.0 == Lair { vec2(0.0, 4.0) - p } else { middle - p };
        to.x.atan2(to.y)
    }

    /// How far the crag reaches beyond the opening on the left and on the right, never the same.
    fn beside(&self, x: f32) -> f32 {
        let long = (self.seed & 2 == 0) == (x > 0.0);
        if long { BESIDE } else { 2.3 }
    }

    /// The crag around the mouth, from outside: whether there is rock. Beds of its own depth lie on each other, broken
    /// into blocks, higher on one side and running out into the slope.
    fn crag(&self, p: Vec3) -> bool {
        let beside = p.x.abs() - self.mouth[0];
        let reach = self.beside(p.x);
        let long = reach >= BESIDE;
        let ground = vec2(p.x, p.z);
        let bed = (p.y * 10.0) as u32;
        // The top dips to one side and is broken into blocks
        let dip = p.x * if (self.seed & 2 == 0) == (self.seed & 4 == 0) { 0.16 } else { -0.16 };
        let top = self.mouth[1] + 1.2 + dip + chance(ground + 0.7, 2.2, self.seed + 5) * 0.4 + 0.5 * fbm(vec3(p.x, p.z, 2.0) * 0.5, 2, 0, self.seed + 6);
        // Each bed ends somewhere else, the lower ones further out
        let jut = |along: f32, s: u32| 0.34 * chance(vec2(along + bed as f32 * 0.37, 0.0), 1.3, self.seed + s + bed * 7) + 0.3 * fbm(vec3(along * 0.6, p.y * 0.4, 7.0), 2, 0, self.seed + s);
        let brow = beside < 0.5 && p.y > self.mouth[1];
        let front = 0.75 + jut(p.x, 40) * smooth(0.0, 0.6, beside.max(p.y - self.mouth[1])) - p.y * 0.3 - (beside - 0.8).max(0.0) * 0.3 + if brow { p.y * 0.12 } else { 0.0 };
        let side = reach + jut(p.z, 50) - p.y * if long { 0.62 } else { 0.34 } + (-p.z - 2.0).max(0.0) * if long { 0.12 } else { 0.05 };
        p.y < top && p.z < front && beside < side
    }
}

pub struct Grid {
    pub lo: IVec3,
    pub size: IVec3,
    cells: Vec<Cell>,
}

impl Grid {
    pub fn new(d: &Design) -> Self {
        let mut lo = vec2(-d.mouth[0] - BESIDE, 0.0);
        let mut hi = vec2(d.mouth[0] + BESIDE, 2.4);
        let mut take = |a: Vec2, r: f32| {
            lo = lo.min(a - r);
            hi = hi.max((a + r).with_y(2.4));
        };
        d.ways.iter().copied().flatten().for_each(|w| take(vec2(w[0], w[1]), w[2]));
        d.rooms.iter().for_each(|r| take(Vec2::from(r.at), r.half[0].max(r.half[1])));
        let cells = |v: Vec2, side: f32| ((v / CELL).round().as_ivec2(), side);
        let ((lo, _), (hi, _)) = (cells(lo - 2.0, 0.0), cells(hi + vec2(2.0, 0.0), 0.0));
        let lo = ivec3(lo.x, 0, lo.y);
        let size = ivec3(hi.x, LAYERS.len() as i32 - 1, hi.y) - lo;
        let mut g = Grid { lo, size, cells: vec![Cell::Rock; (size.x * size.y * size.z) as usize] };
        for y in 0..size.y {
            for z in 0..size.z {
                for x in 0..size.x {
                    let c = lo + ivec3(x, y, z);
                    let v = g.first(d, c);
                    g.set(c, v);
                }
            }
            for _ in 0..3 {
                g.settle(y);
            }
        }
        // No pillars on top: what is narrower than a metre goes
        for y in ROOF..g.size.y {
            let rock = |c: IVec3| g.at(c) == Cell::Rock || c.z as f32 * CELL < BACK;
            let broad = |c: IVec3| (-4..=0).any(|x| (-4..=0).any(|z| (0..5).all(|i| (0..5).all(|k| rock(c + ivec3(x + i, 0, z + k))))));
            let gone: Vec<IVec3> = g.all().into_iter().filter(|&c| c.y == y && c.z as f32 * CELL >= BACK && (g.at(c) == Cell::Rock) && (!broad(c) || g.at(c - IVec3::Y) == Cell::Out)).collect();
            gone.into_iter().for_each(|c| g.set(c, Cell::Out));
        }
        // At least 0.8 m of rock around the air where the crag is seen from outside
        let thin: Vec<IVec3> = g.all().into_iter().filter(|&c| g.at(c) == Cell::Out && c.z < 0 && g.close(c, Cell::Air, 4, 1)).collect();
        thin.into_iter().for_each(|c| g.set(c, Cell::Rock));
        // No trenches between the blocks on top
        for _ in 0..2 {
            let narrow = |c: IVec3| [IVec3::X, IVec3::Z].iter().any(|e| [-1, 1].iter().all(|k| (1..=3).any(|i| g.at(c + *e * (i * k)) == Cell::Rock)));
            let gaps: Vec<IVec3> = g.all().into_iter().filter(|&c| g.at(c) == Cell::Out && c.z < -2 && c.y >= ROOF && g.at(c - IVec3::Y) == Cell::Rock && narrow(c)).collect();
            gaps.into_iter().for_each(|c| g.set(c, Cell::Rock));
        }
        for b in d.blocks {
            g.fill(vec3(b[0], b[1], b[2]), vec3(b[3], b[4], b[5]));
        }
        g
    }

    fn first(&self, d: &Design, c: IVec3) -> Cell {
        let p = self.middle(c);
        let ground = vec2(p.x, p.z);
        let (open, _) = d.plan(ground);
        let y = c.y as usize;
                if c.y < FLOOR {
            // The sill stands on rock, should the ground fall away in front of it. It runs back into the slope at the sides
            let beside = p.x.abs() - d.mouth[0];
            let front = STEP - 0.12 * (1.0 + chance(vec2(p.x, 0.0), 0.7, d.seed)) - 0.45 * (beside - 0.1).max(0.0) * (1.0 + 0.5 * chance(vec2(p.x, 3.0), 1.1, d.seed + 8));
            let side = d.beside(p.x) + 0.2 * chance(vec2(0.0, p.z), 0.9, d.seed + 8);
            return if p.z > BACK && (beside > side || p.z > front) { Cell::Out } else { Cell::Rock };
        }
        // From the mouth outwards there is no cave any more
        if p.z > 0.0 {
            let way = p.x.abs() < d.mouth[0] + p.z * 0.35 && LAYERS[y + 1] <= d.mouth[1] + 0.01;
            return if !way && d.crag(p) { Cell::Rock } else { Cell::Out };
        }
        let air = match c.y {
            ..ROOF => {
                // Lower beds stand out here and there as a bench, narrow places keep their width
                let wide = smooth(-7.0, -8.0, p.z).min(1.0);
                let bench = [0.4, 0.2, 0.0][(c.y - FLOOR) as usize] * wide;
                let here = fbm(vec3(ground.x, ground.y, 9.0) * 0.4, 2, 0, d.seed + 31) > 0.12 && d.rooms.iter().any(|r| ground.distance(Vec2::from(r.at)) < r.half[0].max(r.half[1]) + 0.6);
                // The opening is an arch rather than a door: its upper corners are filled, one more than the other
                let lean = if (d.seed & 2 == 0) == (p.x > 0.0) { 0.3 } else { 0.1 };
                let arch = if c.y == ROOF - 1 { lean * smooth(-2.6, -1.0, p.z) } else { 0.0 };
                // Further in one wall leans over, the other one has a foot
                let uneven = fbm(vec3(ground.x, ground.y, 4.0) * 0.32, 1, 0, d.seed + 23) * if c.y == FLOOR { 1.0 } else { -1.0 };
                let arch = if c.y != FLOOR + 1 && p.z < -1.6 { arch.max(if uneven > 0.06 { 0.2 } else { 0.0 }) } else { arch };
                open > if here { bench.max(arch) } else { arch }
            }
            _ => {
                // Beds of the roof break along joints
                let block = ((ground / (CELL * 2.0)).floor() + 0.5) * CELL * 2.0;
                let (open, high) = d.plan(block);
                let jitter = if high > 2.85 { chance(block + 0.31 * y as f32, 1.2, d.seed + 17) * 0.3 } else { 0.0 };
                // The opening is an arch rather than a door
                let arch = 0.12 + 0.55 * smooth(-3.0, -1.0, p.z) * (1.0 + 0.6 * chance(ground, 0.8, d.seed + 19));
                open > arch && high + jitter > (LAYERS[y] + LAYERS[y + 1]) * 0.5 && self.at(c - IVec3::Y) == Cell::Air
            }
        };
        if air {
            Cell::Air
        } else if p.z > BACK && !d.crag(p) {
            Cell::Out
        } else {
            Cell::Rock
        }
    }

    /// Takes away single cells that stick out, and rock that only touches other rock with an edge.
    fn settle(&mut self, y: i32) {
        for z in 0..self.size.z {
            for x in 0..self.size.x {
                let c = self.lo + ivec3(x, y, z);
                let side = |dx, dz| self.at(c + ivec3(dx, 0, dz));
                let near = [side(1, 0), side(-1, 0), side(0, 1), side(0, -1)];
                let count = |what| near.iter().filter(|n| **n == what).count();
                match self.at(c) {
                    Cell::Rock if count(Cell::Air) >= 3 && y >= FLOOR && (y == FLOOR || self.at(c - IVec3::Y) == Cell::Air) => self.set(c, Cell::Air),
                    Cell::Air if count(Cell::Rock) >= 3 => self.set(c, Cell::Rock),
                    Cell::Out if count(Cell::Rock) >= 3 => self.set(c, Cell::Rock),
                    Cell::Rock if count(Cell::Out) >= 3 => self.set(c, Cell::Out),
                    _ => {}
                }
            }
        }
    }

    pub fn middle(&self, c: IVec3) -> Vec3 {
        vec3((c.x as f32 + 0.5) * CELL, (LAYERS[c.y as usize] + LAYERS[c.y as usize + 1]) * 0.5, (c.z as f32 + 0.5) * CELL)
    }

    fn index(&self, c: IVec3) -> Option<usize> {
        let q = c - self.lo;
        (q.cmpge(IVec3::ZERO).all() && q.cmplt(self.size).all()).then(|| ((q.y * self.size.z + q.z) * self.size.x + q.x) as usize)
    }

    /// Beyond the grid is rock, in front of it the open.
    pub fn at(&self, c: IVec3) -> Cell {
        self.index(c).map_or(if c.z as f32 * CELL > BACK { Cell::Out } else { Cell::Rock }, |i| self.cells[i])
    }

    fn set(&mut self, c: IVec3, v: Cell) {
        if let Some(i) = self.index(c) {
            self.cells[i] = v;
        }
    }

    fn fill(&mut self, lo: Vec3, hi: Vec3) {
        for c in self.all() {
            let p = self.middle(c);
            if p.cmpgt(lo).all() && p.cmplt(hi).all() && self.at(c) == Cell::Air {
                self.set(c, Cell::Rock);
            }
        }
    }

    pub fn all(&self) -> Vec<IVec3> {
        let (lo, s) = (self.lo, self.size);
        (0..s.y).flat_map(|y| (0..s.z).flat_map(move |z| (0..s.x).map(move |x| lo + ivec3(x, y, z)))).collect()
    }

    /// What is at a point, layers and all.
    pub fn cell_of(p: Vec3) -> IVec3 {
        let y = LAYERS.iter().rposition(|l| p.y >= *l).unwrap_or(0).min(LAYERS.len() - 1);
        ivec3((p.x / CELL).floor() as i32, y as i32, (p.z / CELL).floor() as i32)
    }

    fn close(&self, c: IVec3, what: Cell, r: i32, up: i32) -> bool {
        (-up..=up).any(|y| (-r..=r).any(|z| (-r..=r).any(|x| self.index(c + ivec3(x, y, z)).is_some_and(|i| self.cells[i] == what))))
    }

    /// Few boxes that hold every cell of `must` and none outside of `may`. They overlap, so no ray slips between them.
    fn cover(&self, must: &[bool], may: &[bool], tries: usize) -> Vec<(IVec3, IVec3)> {
        let s = self.size;
        let idx = |q: IVec3| ((q.y * s.z + q.z) * s.x + q.x) as usize;
        let mut left = must.to_vec();
        let mut out = Vec::new();
        let ok = |lo: IVec3, hi: IVec3| (lo.y..=hi.y).all(|y| (lo.z..=hi.z).all(|z| (lo.x..=hi.x).all(|x| may[idx(ivec3(x, y, z))])));
        let gain = |left: &[bool], lo: IVec3, hi: IVec3| {
            let mut n = 0;
            for y in lo.y..=hi.y {
                for z in lo.z..=hi.z {
                    for x in lo.x..=hi.x {
                        n += usize::from(left[idx(ivec3(x, y, z))]);
                    }
                }
            }
            n
        };
        loop {
            // Grown from the first cell left, or from many all over, in every order of the axes
            let open: Vec<usize> = left.iter().enumerate().filter(|l| *l.1).map(|l| l.0).collect();
            if open.is_empty() {
                break;
            }
            let mut best = (0usize, IVec3::ZERO, IVec3::ZERO);
            for (at, order) in open.iter().step_by(open.len().div_ceil(tries)).flat_map(|at| {
                [[0, 1, 2], [0, 2, 1], [1, 0, 2], [1, 2, 0], [2, 0, 1], [2, 1, 0]].map(|o| (*at as i32, o))
            }) {
                let seed = ivec3(at % s.x, at / (s.x * s.z), at / s.x % s.z);
                for by in [1, 2, 4] {
                    let (mut lo, mut hi) = (seed, seed);
                    // Alternating growth gives blocks, one axis at a time gives long ones
                    let mut going = true;
                    while going {
                        going = false;
                        for axis in order {
                            for _ in 0..by * by * by {
                                let mut e = IVec3::ZERO;
                                e[axis] = 1;
                                let mut grew = false;
                                for (l, h) in [(lo, hi + e), (lo - e, hi)] {
                                    let (l, h) = if grew && h == hi + e { (l, h) } else { (l.min(lo), h.max(hi)) };
                                    let slab = if h != hi { (ivec3(l.x, l.y, l.z).with_axis(axis, h[axis]), h) } else { (l, h.with_axis(axis, l[axis])) };
                                    if l.cmpge(IVec3::ZERO).all() && h.cmplt(s).all() && ok(slab.0, slab.1) && gain(&left, l, h) > 0 {
                                        (lo, hi) = (l, h);
                                        grew = true;
                                    }
                                }
                                if !grew {
                                    break;
                                }
                                going = true;
                            }
                        }
                    }
                    let g = gain(&left, lo, hi);
                    if g > best.0 {
                        best = (g, lo, hi);
                    }
                }
            }
            let (_, mut lo, mut hi) = best;
            // Sides that hold nothing new are drawn in again
            for axis in 0..3 {
                loop {
                    let (mut l, mut h) = (lo, hi);
                    if hi[axis] > lo[axis] && gain(&left, lo.with_axis(axis, hi[axis]), hi) == 0 {
                        h[axis] -= 1;
                    } else if hi[axis] > lo[axis] && gain(&left, lo, hi.with_axis(axis, lo[axis])) == 0 {
                        l[axis] += 1;
                    } else {
                        break;
                    }
                    (lo, hi) = (l, h);
                }
            }
            for y in lo.y..=hi.y {
                for z in lo.z..=hi.z {
                    for x in lo.x..=hi.x {
                        left[idx(ivec3(x, y, z))] = false;
                    }
                }
            }
            out.push((lo + self.lo, hi + self.lo));
        }
        out
    }

    fn bounds(&self, (lo, hi): (IVec3, IVec3)) -> (Vec3, Vec3) {
        (
            vec3(lo.x as f32 * CELL, LAYERS[lo.y as usize], lo.z as f32 * CELL),
            vec3((hi.x + 1) as f32 * CELL, LAYERS[hi.y as usize + 1], (hi.z + 1) as f32 * CELL),
        )
    }

    /// The rock as boxes: lower and upper corners.
    pub fn boxes(&self) -> Vec<(Vec3, Vec3)> {
        let all = self.all();
        let must: Vec<bool> = all
            .iter()
            .map(|&c| self.at(c) == Cell::Rock && (self.close(c, Cell::Air, 1, 1) || c.z as f32 * CELL >= BACK.max(if c.y == 0 { -2.4 } else { BACK }) && self.close(c, Cell::Out, 1, 1)))
            .collect();
        // The hill lies around the cave: walls may be as thick as they like there, but not reach out of it
        let may: Vec<bool> = all.iter().map(|&c| self.at(c) == Cell::Rock && (c.z as f32 * CELL >= BACK || self.close(c, Cell::Air, 5, 1))).collect();
        self.cover(&must, &may, 1).into_iter().map(|b| self.bounds(b)).collect()
    }

    /// The air as boxes that reach a little into the walls. The game leaves the ground out in them and 0.3 m around, so
    /// they stay below the skin of the crag.
    pub fn volumes(&self) -> Vec<(Vec3, Vec3)> {
        let all = self.all();
        let top = all.iter().filter(|c| self.at(**c) == Cell::Air).map(|c| c.y).max().unwrap_or(ROOF);
        let inside = |c: IVec3| c.z < 0 && c.y >= FLOOR && c.y <= top && self.at(c) != Cell::Out;
        let must: Vec<bool> = all.iter().map(|&c| self.at(c) == Cell::Air).collect();
        // The grown box ends in the next cell but one and in the layer above: neither may be the open
        let skin = |c: IVec3| self.close(c, Cell::Out, 2, 0) || self.at(c + IVec3::Y) == Cell::Out;
        let may: Vec<bool> = all.iter().zip(&must).map(|(&c, must)| *must || inside(c) && self.close(c, Cell::Air, 7, 3) && !skin(c)).collect();
        self.cover(&must, &may, 40).into_iter().map(|b| self.bounds(b)).collect()
    }
}

trait WithAxis {
    fn with_axis(self, axis: usize, v: i32) -> Self;
}
impl WithAxis for IVec3 {
    fn with_axis(mut self, axis: usize, v: i32) -> Self {
        self[axis] = v;
        self
    }
}

/// All boxes of a cave: the rock, and the stalagmites one can walk into.
pub fn boxes(d: &Design) -> Vec<(Vec3, Vec3)> {
    let stand = |&[x, z, h, r]: &[f32; 4]| (vec3(x - r * 0.7, 0.0, z - r * 0.7), vec3(x + r * 0.7, h * 0.85, z + r * 0.7));
    Grid::new(d).boxes().into_iter().chain(d.drips.iter().map(stand)).collect()
}

fn number(v: f32) -> String {
    let s = format!("{v:.3}");
    let s = s.trim_end_matches('0').trim_end_matches('.');
    if s == "-0" { "0".into() } else { s.into() }
}

/// The caves' entries of models.def.
pub fn print_boxes() -> String {
    let mut out = String::new();
    for d in &CAVES {
        let _ = writeln!(out, "model {} {{", d.name);
        for (lo, hi) in boxes(d) {
            let (c, h) = ((lo + hi) * 0.5, (hi - lo) * 0.5);
            let _ = writeln!(out, "  box {}", [c.x, c.y, c.z, h.x, h.y, h.z].map(number).join(" "));
        }
        out.push_str("}\n");
    }
    out
}

/// common/world/cave_shapes.c
pub fn print_shapes() -> String {
    let mut out = String::from(
        "/* Made by `assets caves shapes` from tools/assets/src/models/cave_plan.rs, like the boxes of these models in\n \
         * common/data/models.def: change the plan there and make both again. */\n#include \"world/caves.h\"\n",
    );
    let mut table = String::new();
    for d in &CAVES {
        let g = Grid::new(d);
        let short = d.name.trim_start_matches("cave_");
        let (volumes, boxes) = (g.volumes(), boxes(d));
        let _ = write!(out, "\nstatic const cave_volume {short}_air[] = {{\n");
        for (lo, hi) in &volumes {
            let list = |v: &Vec3| v.to_array().map(float).join(", ");
            let _ = writeln!(out, "    {{ {{ {} }}, {{ {} }} }},", list(lo), list(hi));
        }
        let _ = write!(out, "}};\nstatic const cave_spot {short}_spots[] = {{\n");
        for s in d.spots {
            let name = ["ORE", "LOOT", "LAIR", "PROP", "LIGHT"][s.0 as usize];
            let _ = writeln!(out, "    {{ CAVE_{name}, {{ {}, 0, {} }}, {} }},", float(s.1), float(s.2), float((d.faces(s) * 100.0).round() / 100.0));
        }
        out.push_str("};\n");
        let half = boxes.iter().map(|(lo, hi)| hi.x.max(-lo.x)).fold(0.0, f32::max);
        let depth = boxes.iter().map(|(lo, _)| -lo.z).fold(0.0, f32::max);
        let top = volumes.iter().map(|v| v.1.y).fold(0.0, f32::max);
        let size = [half, depth, top, d.mouth[0], d.mouth[1]].map(float).join(", ");
        let _ = writeln!(table, "    {{ \"{}\", {short}_air, COUNT({short}_air), {short}_spots, COUNT({short}_spots), {size} }},", d.name);
    }
    let _ = write!(
        out,
        "\n/* top: of the air. The crag around the mouth is closed from outside down to z = {:.1}, reaches up to {:.1} m beyond the\n * opening to the sides and 2 m above it. */\n",
        BACK, BESIDE
    );
    let _ = write!(out, "const cave_shape cave_shapes[] = {{\n{table}}};\nconst int cave_shape_count = COUNT(cave_shapes);\n");
    out
}

fn float(v: f32) -> String {
    let s = number(v);
    if s.contains('.') { s + "f" } else { s }
}

/// From above, for placing things: `#` rock, digits the height of the roof, `=` a bench.
pub fn map(d: &Design) -> String {
    let g = Grid::new(d);
    let mut out = format!("{}: {} boxes, {} volumes\n", d.name, boxes(d).len(), g.volumes().len());
    for z in g.lo.z..g.lo.z + g.size.z {
        let _ = write!(out, "{:6.1} ", (z as f32 + 0.5) * CELL);
        for x in g.lo.x..g.lo.x + g.size.x {
            let at = |y| g.at(ivec3(x, y, z));
            let p = vec2((x as f32 + 0.5) * CELL, (z as f32 + 0.5) * CELL);
            let near = |q: Vec2| (p - q).abs().max_element() <= CELL * 0.5 + 1e-3;
            let spot = d.spots.iter().find(|s| near(vec2(s.1, s.2)));
            out.push(if let Some(s) = spot {
                ['O', 'L', 'B', 'P', '*'][s.0 as usize]
            } else if d.drips.iter().any(|s| near(vec2(s[0], s[1]))) {
                '^'
            } else if at(FLOOR + 1) == Cell::Air && at(FLOOR) == Cell::Rock {
                '='
            } else if at(FLOOR) == Cell::Air {
                let top = (FLOOR..g.size.y).take_while(|y| at(*y) == Cell::Air).last().unwrap_or(1);
                char::from(b'0' + LAYERS[top as usize + 1] as u8)
            } else if at(FLOOR) == Cell::Rock {
                '#'
            } else if at(FLOOR - 1) == Cell::Rock {
                '_'
            } else {
                ' '
            });
        }
        out.push('\n');
    }
    let _ = writeln!(out, "x from {:.1} to {:.1}", g.lo.x as f32 * CELL, (g.lo.x + g.size.x) as f32 * CELL);
    out
}
