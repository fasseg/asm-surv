//! Boots off made figures (assets/MADE.md): both of a pair, cut where the figure's trousers go into them. Where
//! that is, is measured as the hem of a vest is, by colour.

use std::collections::{BTreeMap, HashMap};
use std::f32::consts::TAU;

use glam::{Vec2, Vec3, vec2, vec3};

use super::{BOOTS, CAST, ON, TROUSERS, Under, Wearing, coat_cloth, joint, made_under, smooth};
use crate::body::{Figure, Fit, Patch};
use crate::human::Human;
use crate::mats::{Mat, MatId};
use crate::mb::{B, MeshData};

/// The boots that can be made, by the names of their models; her figures have `_w` after them. A look that is not
/// named here, or has no figure in the made set, is the hand-built pair in that look's materials.
pub const MADE: [&str; 3] = ["wear_boots", "wear_boots-wool", "wear_boots-combat"];
/// How many triangles a pair may have, the lining of its shafts counted.
pub const MADE_BOOTS: usize = 3000;
/// How thick a shaft is at its rim, and how far down it is lined.
const THICK: f32 = 0.004;
const DEEP: f32 = 0.08;
/// How far a shaft stays off the legs of the made body: made trousers lie up to 15 mm off them and go inside.
const ROOM: f32 = 0.02;
/// Figures whose boots came out in another colour than was asked for: their picture times this colour. His wool was
/// orange; this brings wool and leather near to hers.
const DYED: [(&str, [f32; 3]); 1] = [("wear_boots-wool", [1.2, 1.5, 1.6])];

/// The boots off the made figure `id`: all that hangs on feet and shins up to where the trousers begin, on the
/// bones as a body is. The shafts end above the rim of the made body's own boots, which the game leaves out under
/// worn ones, and are widened for the trousers that go into them.
pub fn made_boots(b: &mut B, h: &Human, id: &str) {
    let woman = std::ptr::eq(h, CAST.woman());
    let under = if woman { "char_woman" } else { "char_man" };
    let figure = Figure::seen(id, h, Fit { under: Some(under), whole: false, skirt: false });
    let patches = figure.patches();
    let leg = Leg::new(h);
    let mean = |what: &str, of: &dyn Fn(&Patch) -> bool| -> Vec3 {
        let (sum, area) = patches.iter().filter(|p| p.region >= 2 && of(p)).fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
        assert!(area > 0.0, "{id}: the figure has no {what}");
        sum / area
    };
    // As for a vest (`made_vest`): how light, and three times as much which hue
    let feel = |c: Vec3| Vec3::new((c.x + c.y + c.z) / 3.0, (c.x - c.y) * 3.0, (c.y - c.z) * 3.0);
    let apart = |a: Vec3, b: Vec3| feel(a).distance(feel(b));
    let trousers = mean("trouser legs", &|p| (leg.knee.y - 0.1..leg.knee.y + 0.1).contains(&p.at.y));
    let cuff = mean("shafts", &|p| (0.25..0.285).contains(&p.at.y));
    // Up from there on each of twelve sides, on what is outside: a trouser leg inside a wide cuff is not. A side
    // ends where it is more like the trousers. The lowest but one counts: a patch on a knee may be as dark as a boot
    let around = figure.mesh();
    let near = around.idx.as_chunks::<3>().0.iter().zip(&patches).filter(|(_, p)| p.region >= 2 && (0.2..leg.knee.y + 0.04).contains(&p.at.y));
    let legs = MeshData { idx: near.flat_map(|(t, _)| *t).collect(), ..around.clone() };
    let outer: Vec<&Patch> = patches.iter().filter(|p| p.region >= 2 && (0.24..leg.knee.y).contains(&p.at.y))
        .filter(|p| crate::body::hit(&legs,p.at + leg.out(p.at) * 0.001, leg.out(p.at)).is_none_or(|q| q.distance(p.at) > 0.06)).collect();
    let top = [false, true].map(|right| {
        let mut ends: Vec<f32> = (0..12).map(|side| {
            let mut y = 0.27;
            while y < leg.knee.y {
                let here = outer.iter().filter(|p| (p.at.x > 0.0) == right && (p.at.y - y - 0.005).abs() < 0.008 && (leg.turn(p.at) * 12.0) as usize == side);
                let (sum, area) = here.fold((Vec3::ZERO, 0.0), |(s, a), p| (s + p.colour * p.area, a + p.area));
                if area > 0.0 && apart(sum / area, trousers) < apart(sum / area, cuff) {
                    break;
                }
                y += 0.005;
            }
            y
        }).collect();
        ends.sort_by(f32::total_cmp);
        if std::env::var_os("ASSETS_COUNT").is_some() {
            eprintln!("{id}: sides end at {ends:.3?}");
        }
        // A little lower, where the cuff is whole all around
        ends[1] - 0.012
    });
    // Of the trousers what is seen from above, inside the cuff: it has their colour and cloth of the cuff outside it
    let keep = |m: &MeshData, p: &Patch| {
        let inside = p.at.y > top[usize::from(p.at.x > 0.0)] - 0.06 && apart(p.colour, trousers) < apart(p.colour, cuff);
        !(inside && crate::body::hit(m, p.at + leg.out(p.at) * 0.001, leg.out(p.at)).is_some())
    };
    // His black boots have specks of trousers and skin, which lie beside them in the picture; nothing on them is red.
    // Of the others some part is: a strap, a sole, a buckle of brass
    let strange = |c: Vec3| id == "wear_boots-combat" && c.x - c.z > 0.12;
    let mut m = figure.below(top, MADE_BOOTS * 4 / 5, &keep, &strange);
    let _on = Wearing(ON.replace(TROUSERS | BOOTS));
    let body = made_under(h);
    let mut high = top;
    if let Some(body) = body {
        // The made trousers end where the made boots began: no shin may show there
        let ends = leg.trousers_end(woman);
        high = [0, 1].map(|s| top[s].max(ends[s] + 0.012));
        const FROM: f32 = 0.1;
        m.pos.iter_mut().filter(|p| p.y > FROM).for_each(|p| {
            let s = usize::from(p.x > 0.0);
            p.y = FROM + (p.y - FROM) * (high[s] - FROM) / (top[s] - FROM);
        });
        leg.widened(&mut m, body);
        // A fold of the made trousers may still reach further: there the shaft goes over it point by point, straight
        // out from the leg (`lifted` goes along the cloth, which a fold turns inwards)
        ON.set(TROUSERS);
        let cloth: Vec<Vec3> = made_under(h).map(|u| u.pos.iter().filter(|p| p.y < 0.45).copied().collect()).unwrap_or_default();
        for p in m.pos.iter_mut().filter(|p| p.y > 0.2) {
            let (out, far) = (leg.out(*p), leg.from_middle(*p).length());
            let beside = |q: &&Vec3| (q.x > 0.0) == (p.x > 0.0) && (q.y - p.y).abs() < 0.015 && leg.out(**q).dot(out) > 0.97;
            let reach = cloth.iter().filter(beside).map(|q| leg.from_middle(*q).length()).fold(0.0, f32::max);
            *p += out * (reach + 0.007 - far).clamp(0.0, 0.04);
        }
        if std::env::var_os("ASSETS_COUNT").is_some() {
            for from in [0.12, 0.16] {
                let mut gaps = leg.gaps(&m, body, from);
                gaps.sort_by(f32::total_cmp);
                let at = |share: usize| gaps[(gaps.len() - 1) * share / 100] * 1000.0;
                eprintln!("{id}: shafts stand {:.0} to {:.0} mm off the legs from {from} m up, {:.0} in the middle, a tenth under {:.0}", at(0), at(100), at(50), at(10));
            }
        }
    }
    if body.is_some() {
        around_foot(&mut m, &crate::models::chars::bare_foot(h, woman), id);
    }
    // What shows its back after that is turned as its neighbours are: by its own poor normals it would be a slit
    let turned = crate::body::one_side(&mut m);
    let outside = m.idx.len() / 3;
    leg.finished(&mut m, high);
    assert!(m.idx.len() / 3 <= MADE_BOOTS, "{id}: {} triangles", m.idx.len() / 3);
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: {} triangles, {} of them rims and lining, {turned} turned to the outside, {} vertices", m.idx.len() / 3, m.idx.len() / 3 - outside, m.pos.len());
        eprintln!("{id}: shafts end at {top:.3?} m on the figure, at {high:.3?} worn; cuff {cuff:.2}, trousers {trousers:.2}");
    }
    b.mat_id(leather(id, figure.mat)).add_raw(m);
}

/// The material of the made boots `id`, from the material `of` its file: named like a scan as the coat's is
/// (`coat_cloth`), and dyed if it is in `DYED`.
fn leather(id: &str, of: MatId) -> MatId {
    let Some((_, tint)) = DYED.iter().find(|d| d.0 == id) else {
        return coat_cloth(id, of, None);
    };
    Mat::register(Mat { name: format!("scan_{id}"), tint: *tint, ..Mat::get(of).clone() })
}

/// The line through ankle and knee, of the right leg; the left one is its mirror.
pub struct Leg {
    ankle: Vec3,
    knee: Vec3,
}

/// Directions around a leg, and how high a row of them is.
const AROUND: usize = 24;
const STEP: f32 = 0.02;
/// Rows from the ground to above any shaft
const ROWS: usize = 25;

/// The cell of a leg, a row and a direction in a list of all.
fn cell(side: usize, row: usize, col: usize) -> usize {
    (side * ROWS + row.min(ROWS - 1)) * AROUND + col % AROUND
}

impl Leg {
    pub fn new(h: &Human) -> Self {
        Self { ankle: joint(h, "foot_r"), knee: joint(h, "lower_leg_r") }
    }

    /// From the middle of the leg that a place is on, at its height.
    pub fn from_middle(&self, p: Vec3) -> Vec3 {
        let t = ((p.y - self.ankle.y) / (self.knee.y - self.ankle.y)).clamp(0.0, 1.0);
        let mid = self.ankle.lerp(self.knee, t);
        (p - mid.with_x(mid.x * if p.x < 0.0 { -1.0 } else { 1.0 })).with_y(0.0)
    }

    pub fn out(&self, p: Vec3) -> Vec3 {
        self.from_middle(p).normalize_or(Vec3::Z)
    }

    /// Its direction as a share of the turn.
    pub fn turn(&self, p: Vec3) -> f32 {
        let d = self.from_middle(p);
        (d.x.atan2(d.z) / TAU).rem_euclid(1.0)
    }

    /// The highest place of the lower edge of the made body's trousers, left and right.
    pub fn trousers_end(&self, woman: bool) -> [f32; 2] {
        let clothes = crate::models::chars::made_player(woman).expect("asked for before");
        let mut low = [[f32::INFINITY; AROUND]; 2];
        for t in clothes.trousers.idx.as_chunks::<3>().0 {
            let [a, b, c] = t.map(|i| clothes.trousers.pos[i as usize]);
            for (u, v) in [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0), (0.5, 0.5), (0.5, 0.0), (0.0, 0.5), (0.33, 0.33)] {
                let p = a + (b - a) * u + (c - a) * v;
                let at = &mut low[usize::from(p.x > 0.0)][((self.turn(p) * AROUND as f32) as usize).min(AROUND - 1)];
                *at = at.min(p.y);
            }
        }
        low.map(|l| l.into_iter().filter(|y| y.is_finite()).fold(0.0, f32::max))
    }

    /// Widens the shafts to `ROOM` off the legs under them: one measure per height and direction, evened, so that
    /// laces and folds stay as they are. Nothing below the ankle, all of it 4 cm above.
    pub(super) fn widened(&self, m: &mut MeshData, under: &Under) {
        let legs = self.legs(under);
        let around = |grid: &[f32], i: usize| -> [f32; 9] {
            let (s, r, c) = (i / AROUND / ROWS, i / AROUND % ROWS, i % AROUND);
            std::array::from_fn(|k| grid[cell(s, (r + k / 3).saturating_sub(1), c + AROUND + k % 3 - 1)])
        };
        // Evened it is too little in some places: what is left there comes with the next round
        let shaft = self.shaft(m);
        let mut by = vec![0.0f32; legs.len()];
        for _ in 0..5 {
            let mut need: Vec<f32> = (0..by.len()).map(|i| if legs[i] > 0.0 { (legs[i] + ROOM + 0.003 - shaft[i] - by[i]).max(0.0) } else { 0.0 }).collect();
            for _ in 0..2 {
                need = (0..need.len()).map(|i| around(&need, i).iter().sum::<f32>() / 9.0).collect();
            }
            by.iter_mut().zip(need).for_each(|(by, need)| *by += need);
        }
        self.moved_out(m, &by);
    }

    /// Moves every point out from its leg by what `need` says for its cell, between the middles of the cells.
    fn moved_out(&self, m: &mut MeshData, need: &[f32]) {
        for p in &mut m.pos {
            let (s, r, c) = self.place(*p);
            let (r, c) = ((r - 0.5).max(0.0), c - 0.5 + AROUND as f32);
            let (r0, c0, fr, fc) = (r as usize, c as usize, r.fract(), c.fract());
            let row = |r: usize| need[cell(s, r, c0)] * (1.0 - fc) + need[cell(s, r, c0 + 1)] * fc;
            // Over the instep it begins higher: that lies level, and pushed forward it would fold over
            let before = (-self.from_middle(*p).z).max(0.0) * 0.6;
            let up = ((p.y - self.ankle.y - before) / 0.06).clamp(0.0, 1.0);
            *p += self.out(*p) * (row(r0) * (1.0 - fr) + row(r0 + 1) * fr) * up * up * (3.0 - 2.0 * up);
        }
    }

    /// Left or right leg, row and direction, both as fractions of cells.
    fn place(&self, p: Vec3) -> (usize, f32, f32) {
        (usize::from(p.x > 0.0), (p.y / STEP).max(0.0), self.turn(p) * AROUND as f32)
    }

    /// How far the legs of the made body reach, cell by cell.
    fn legs(&self, under: &Under) -> Vec<f32> {
        let mut legs = vec![0.0f32; 2 * ROWS * AROUND];
        for p in under.pos.iter().filter(|p| p.y > 0.0 && p.y < 0.5 - STEP) {
            let (s, r, c) = self.place(*p);
            let at = &mut legs[cell(s, r as usize, c as usize)];
            *at = at.max(self.from_middle(*p).length());
        }
        legs
    }

    /// How far away the wall of the shafts is, cell by cell: a strap or a lace on it is no room inside.
    fn shaft(&self, m: &MeshData) -> Vec<f32> {
        let mut shaft: Vec<Vec<f32>> = vec![Vec::new(); 2 * ROWS * AROUND];
        for t in m.idx.as_chunks::<3>().0 {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            for i in 0..=4 {
                for j in 0..=4 - i {
                    let p = a + (b - a) * (i as f32 / 4.0) + (c - a) * (j as f32 / 4.0);
                    let (s, r, c) = self.place(p);
                    shaft[cell(s, r as usize, c as usize)].push(self.from_middle(p).length());
                }
            }
        }
        shaft.iter_mut().map(|far| {
            far.sort_by(f32::total_cmp);
            far.get(far.len() / 6).copied().unwrap_or(f32::INFINITY)
        }).collect()
    }

    /// How far the shafts stand off the legs, cell by cell from the height `from` up to their rims.
    fn gaps(&self, m: &MeshData, under: &Under, from: f32) -> Vec<f32> {
        let (legs, shaft) = (self.legs(under), self.shaft(m));
        let high = |i: usize| (i / AROUND % ROWS) as f32 * STEP >= from;
        (0..legs.len()).filter(|&i| high(i) && legs[i] > 0.0 && shaft[i].is_finite()).map(|i| shaft[i] - legs[i]).collect()
    }

    /// Closes the small holes that the figure has, and gives each shaft at its rim, `high` on the left and the
    /// right, a wall and a lining down into it that ends in a floor: one looks into it from above, past the leg.
    pub fn finished(&self, m: &mut MeshData, high: [f32; 2]) {
        let mut places: HashMap<[u32; 3], usize> = HashMap::new();
        let of: Vec<usize> = m.pos.iter().map(|p| {
            let next = places.len();
            *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
        }).collect();
        let tris: Vec<[u32; 3]> = m.idx.as_chunks::<3>().0.to_vec();
        let mut times: HashMap<(usize, usize), u32> = HashMap::new();
        let pair = |a: u32, b: u32| (of[a as usize].min(of[b as usize]), of[a as usize].max(of[b as usize]));
        tris.iter().flat_map(|t| [(t[0], t[1]), (t[1], t[2]), (t[2], t[0])]).for_each(|(a, b)| *times.entry(pair(a, b)).or_default() += 1);
        // Every open edge with the third corner of its triangle. One that three triangles share is open as well: only
        // with those does every hole come round to where it began
        let mut met: HashMap<(usize, usize), u32> = HashMap::new();
        let open: Vec<[u32; 3]> = tris.iter().flat_map(|t| [[t[0], t[1], t[2]], [t[1], t[2], t[0]], [t[2], t[0], t[1]]]).filter(|e| {
            let k = pair(e[0], e[1]);
            let nth = met.entry(k).or_default();
            *nth += 1;
            k.0 != k.1 && times[&k] % 2 == 1 && *nth == 1
        }).collect();
        let at_rim = |m: &MeshData, v: u32| { let p = m.pos[v as usize]; (p.y - high[usize::from(p.x > 0.0)]).abs() < 1e-3 };
        let (rim, holes): (Vec<[u32; 3]>, Vec<[u32; 3]>) = open.into_iter().partition(|e| at_rim(m, e[0]) && at_rim(m, e[1]));
        for ring in rings(&holes, &of) {
            let at: Vec<Vec3> = ring.iter().map(|&v| m.pos[v as usize]).collect();
            let (area, patch) = patched(&at);
            // A slit may be long, but no hole is large: that would be a strap or a cuff that ends there
            if ring.len() > 40 || area > LARGEST {
                if std::env::var_os("ASSETS_COUNT").is_some() {
                    eprintln!("hole left open: {} edges, {:.1} cm2, at {:.3}", ring.len(), area * 1e4, at.iter().sum::<Vec3>() / at.len() as f32);
                }
                continue;
            }
            for t in patch {
                let mut t = t.map(|i| ring[i]);
                let [a, b, c] = t.map(|v| m.pos[v as usize]);
                if (b - a).cross(c - a).dot(t.iter().map(|&v| m.nrm[v as usize]).sum::<Vec3>()) < 0.0 {
                    t.swap(1, 2);
                }
                // Across a seam of the picture lies anything: there it has the colour of one corner
                let uv = t.map(|v| m.uv[v as usize]);
                if uv[0].distance(uv[1]).max(uv[1].distance(uv[2])).max(uv[2].distance(uv[0])) > 0.05 {
                    t = t.map(|v| {
                        let (p, n, skin) = (m.pos[v as usize], m.nrm[v as usize], m.skin[v as usize]);
                        m.skin.push(skin);
                        m.push(p, n, uv[0])
                    });
                }
                m.idx.extend(t);
            }
        }
        let shell = m.clone();
        let mut inner: HashMap<u32, [u32; 3]> = HashMap::new();
        let floor: [Vec3; 2] = [0, 1].map(|s| {
            let of: Vec<Vec3> = rim.iter().map(|e| m.pos[e[0] as usize]).filter(|p| usize::from(p.x > 0.0) == s).collect();
            (of.iter().sum::<Vec3>() / of.len().max(1) as f32).with_y(high[s] - DEEP)
        });
        // Lined with one piece of the cuff's picture, there and back around the leg: beside the rim lie seams of it
        let near_rim = |t: &&[u32; 3]| t.iter().all(|&v| { let p = m.pos[v as usize]; (0.0..0.05).contains(&(high[usize::from(p.x > 0.0)] - p.y)) });
        let size = |t: &&[u32; 3]| { let [a, b, c] = t.map(|i| m.uv[i as usize]); (b - a).perp_dot(c - a).abs() };
        let Some(cloth) = tris.iter().filter(near_rim).max_by(|a, b| size(a).total_cmp(&size(b))).map(|t| t.map(|i| m.uv[i as usize])) else { return };
        let lining = |leg: &Self, p: Vec3, down: f32| {
            let along = 1.0 - (leg.turn(p) * 8.0 % 2.0 - 1.0).abs();
            cloth[0].lerp(cloth[1], 0.1 + 0.8 * along).lerp(cloth[2], 0.05 + 0.75 * down)
        };
        for &[a, b, _] in &rim {
            let [[a0, a1, a2], [b0, b1, b2]] = [a, b].map(|v| {
                *inner.entry(v).or_insert_with(|| {
                    let k = v as usize;
                    let (p, skin) = (m.pos[k], m.skin[k]);
                    let [uv, uv_down] = [0.0, 1.0].map(|down| lining(self, p, down));
                    let mid = floor[usize::from(p.x > 0.0)];
                    let out = (p - mid).with_y(0.0).normalize_or(Vec3::Z);
                    // Down there as near to the shaft as at the rim, however narrow it is
                    let low = crate::body::hit(&shell, mid, out).map_or((p - mid).with_y(0.0).length(), |q| (q - mid).length());
                    let down = mid + out * (low.min((p - mid).with_y(0.0).length()) - THICK);
                    m.skin.extend([skin; 3]);
                    [m.push(p, Vec3::Y, uv), m.push(p - out * THICK, (Vec3::Y - out).normalize(), uv), m.push(down, -out, uv_down)]
                })
            });
            m.idx.extend([b0, a0, a1, a1, b1, b0, b1, a1, a2, a2, b2, b1]);
            let s = usize::from(m.pos[a as usize].x > 0.0);
            m.skin.push(m.skin[a as usize]);
            let middle = m.push(floor[s], Vec3::Y, cloth[2].lerp(cloth[0], 0.3));
            m.idx.extend([b2, a2, middle]);
        }
    }
}

/// The largest hole that is closed, in square metres.
const LARGEST: f32 = 0.003;

/// The open edges put together to rings, whichever way each of them goes: a triangle that was turned has its edges
/// the other way round. `of` is the place of each point; a ring that meets itself in one is two.
fn rings(edges: &[[u32; 3]], of: &[usize]) -> Vec<Vec<u32>> {
    let mut at: BTreeMap<usize, Vec<(usize, u32)>> = BTreeMap::new();
    for (k, e) in edges.iter().enumerate() {
        at.entry(of[e[0] as usize]).or_default().push((k, e[1]));
        at.entry(of[e[1] as usize]).or_default().push((k, e[0]));
    }
    let mut used = vec![false; edges.len()];
    let mut out = Vec::new();
    for first in 0..edges.len() {
        let mut path = vec![edges[first][0]];
        while let Some(&(k, to)) = at[&of[path[path.len() - 1] as usize]].iter().find(|n| !used[n.0]) {
            used[k] = true;
            if let Some(from) = path.iter().position(|&v| of[v as usize] == of[to as usize]) {
                let ring: Vec<u32> = path.drain(from + 1..).collect();
                let ring: Vec<u32> = [path[from]].into_iter().chain(ring).collect();
                if ring.len() > 2 {
                    out.push(ring);
                }
            } else {
                path.push(to);
            }
        }
    }
    out
}

/// The triangles between the corners of a ring that have the least area together, and that area.
fn patched(at: &[Vec3]) -> (f32, Vec<[usize; 3]>) {
    let n = at.len();
    let area = |a: usize, b: usize, c: usize| (at[b] - at[a]).cross(at[c] - at[a]).length() * 0.5;
    let mut best = vec![vec![(0.0f32, 0usize); n]; n];
    for span in 2..n {
        for a in 0..n - span {
            let c = a + span;
            best[a][c] = (a + 1..c).map(|b| (best[a][b].0 + best[b][c].0 + area(a, b, c), b)).min_by(|x, y| x.0.total_cmp(&y.0)).expect("one between");
        }
    }
    let (mut out, mut todo) = (Vec::new(), vec![(0, n - 1)]);
    while let Some((a, c)) = todo.pop() {
        if c - a > 1 {
            let b = best[a][c].1;
            out.push([a, b, c]);
            todo.extend([(a, b), (b, c)]);
        }
    }
    (best[0][n - 1].0, out)
}

/// The place on a triangle that is nearest to `p`.
fn nearest(p: Vec3, [a, b, c]: [Vec3; 3]) -> Vec3 {
    let edge = |a: Vec3, b: Vec3| a + (b - a) * ((p - a).dot(b - a) / (b - a).length_squared().max(1e-12)).clamp(0.0, 1.0);
    let n = (b - a).cross(c - a);
    if n.length_squared() > 1e-14 {
        let n = n.normalize();
        let q = p - n * (p - a).dot(n);
        if [(a, b), (b, c), (c, a)].iter().all(|(u, v)| (*v - *u).cross(q - *u).dot(n) >= 0.0) {
            return q;
        }
    }
    [edge(a, b), edge(b, c), edge(c, a)].into_iter().min_by(|a, b| a.distance_squared(p).total_cmp(&b.distance_squared(p))).expect("three")
}

/// How far a boot stays off the foot in it.
const OFF: f32 = 0.005;

/// The bare foot of the player stands in every worn boot (`chars::barefoot`), and a figure has feet of its own: the
/// boot becomes as long and, slice by slice, as wide as ours wants, goes off it where it is still too near, and
/// bends with it.
pub(super) fn around_foot(m: &mut MeshData, foot: &MeshData, id: &str) {
    const SLICES: usize = 14;
    let (mut longer, mut wider, mut aside) = (0.0f32, 0.0f32, 0.0f32);
    for side in [-1.0f32, 1.0] {
        let on = |p: &Vec3| p.x * side > 0.0;
        let feet: Vec<Vec3> = foot.pos.iter().copied().filter(|p| on(p) && p.y < 0.07).collect();
        // Along the foot from the heel to its farthest point
        let heel = feet.iter().copied().fold(Vec3::NEG_INFINITY, |a, p| if p.z > a.z { p } else { a });
        let tip = feet.iter().copied().fold(Vec3::INFINITY, |a, p| if p.z < a.z { p } else { a });
        let d = (tip - heel).with_y(0.0).normalize_or(Vec3::NEG_Z);
        let across = vec3(-d.z, 0.0, d.x);
        let flat = |p: Vec3| vec2(p.dot(across), p.dot(d));
        let feet: Vec<Vec2> = feet.into_iter().map(flat).collect();
        let mut boot: Vec<Vec2> = Vec::new();
        for t in m.idx.as_chunks::<3>().0 {
            for (a, b) in [(0, 1), (1, 2), (2, 0)] {
                let (a, b) = (m.pos[t[a] as usize], m.pos[t[b] as usize]);
                boot.extend((0..8).map(|k| a.lerp(b, k as f32 / 8.0)).filter(|p| on(p) && p.y < 0.07).map(flat));
            }
        }
        let ends = |of: &[Vec2]| of.iter().fold((f32::INFINITY, f32::NEG_INFINITY), |e, p| (e.0.min(p.y), e.1.max(p.y)));
        let ((lo, hi), (foot_lo, foot_hi)) = (ends(&boot), ends(&feet));
        let to = (lo.min(foot_lo - OFF - 0.001), hi.max(foot_hi + OFF + 0.009));
        longer = longer.max(to.1 - hi).max(lo - to.0);
        let along = |a: f32| to.0 + (a - lo) / (hi - lo) * (to.1 - to.0);
        let slice = |of: &[Vec2], at: f32, half: f32| of.iter().filter(|p| (p.y - at).abs() < half).fold((f32::INFINITY, f32::NEG_INFINITY), |e, p| (e.0.min(p.x), e.1.max(p.x)));
        let step = (hi - lo) / (SLICES - 1) as f32;
        let edges: Vec<(f32, f32)> = (0..SLICES).map(|k| slice(&boot, lo + step * k as f32, step * 0.75)).collect();
        // As wide as it is, or as our foot wants, with the foot in its middle: our feet do not point where a figure's
        // do. How far the left and the right edge move; before the toes and behind the heel as the next slice
        let mut need: Vec<Option<(f32, f32)>> = edges.iter().enumerate().map(|(k, e)| {
            let f = slice(&feet, along(lo + step * k as f32), step * 0.75);
            let half = ((f.1 - f.0) * 0.5 + OFF).max((e.1 - e.0) * 0.5);
            let middle = (f.0 + f.1) * 0.5;
            (f.0 < f.1 && e.0 < e.1).then_some((middle - half - e.0, middle + half - e.1))
        }).collect();
        for k in 1..SLICES {
            need[k] = need[k].or(need[k - 1]);
        }
        for k in (0..SLICES - 1).rev() {
            need[k] = need[k].or(need[k + 1]);
        }
        let need: Vec<(f32, f32)> = need.into_iter().map(|n| n.expect("a slice with foot and boot")).collect();
        // No steps between the slices
        let even = |of: &dyn Fn(usize) -> f32| -> Vec<f32> {
            let near = |k: usize, by: isize| of(k.saturating_add_signed(by).min(SLICES - 1));
            (0..SLICES).map(|k| (near(k, -1) + near(k, 0) * 2.0 + near(k, 1)) / 4.0).collect()
        };
        let (left, right) = (even(&|k| need[k].0), even(&|k| need[k].1));
        wider = left.iter().zip(&right).map(|(l, r)| r - l).fold(wider, f32::max);
        aside = left.iter().chain(&right).map(|by| by.abs()).fold(aside, f32::max);
        for p in m.pos.iter_mut().filter(|p| on(p) && p.y < 0.15) {
            let q = flat(*p);
            let f = ((q.y - lo) / step).clamp(0.0, (SLICES - 1) as f32 - 0.001);
            let (k, f) = (f as usize, f.fract());
            let mix = |a: f32, b: f32| a + (b - a) * f;
            let (l, r) = (mix(edges[k].0, edges[k + 1].0), mix(edges[k].1, edges[k + 1].1));
            let u = ((q.x - l) / (r - l).max(0.001)).clamp(0.0, 1.0);
            let out = mix(right[k], right[k + 1]) * u + mix(left[k], left[k + 1]) * (1.0 - u);
            *p += (across * out + d * (along(q.y) - q.y)) * (1.0 - smooth(0.07, 0.15, p.y));
        }
    }
    // Off the foot, the middles of the triangles, too. Points at one place stay together
    let mut places: HashMap<[u32; 3], usize> = HashMap::new();
    let of: Vec<usize> = m.pos.iter().map(|p| {
        let next = places.len();
        *places.entry(p.to_array().map(f32::to_bits)).or_insert(next)
    }).collect();
    let need = |s: Vec3| {
        let near = (0..foot.pos.len()).min_by(|&a, &b| foot.pos[a].distance_squared(s).total_cmp(&foot.pos[b].distance_squared(s))).expect("a foot");
        let (off, n) = (s - foot.pos[near], foot.nrm[near]);
        let gap = off.dot(n);
        // What lies under the foot is the sole, it does not go aside
        if off.y > -0.006 && gap < OFF && (off - n * gap).length() < 0.016 { n * (OFF - gap).min(0.02) } else { Vec3::ZERO }
    };
    let mut most = 0.0f32;
    for _ in 0..10 {
        let mut by = vec![Vec3::ZERO; places.len()];
        for t in m.idx.as_chunks::<3>().0 {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            if a.y.min(b.y).min(c.y) > 0.13 {
                continue;
            }
            let more = |by: &mut Vec<Vec3>, i: u32, n: Vec3| { let at = &mut by[of[i as usize]]; if n.length_squared() > at.length_squared() { *at = n; } };
            for (p, i) in [a, b, c].into_iter().zip(t) {
                more(&mut by, *i, need(p));
            }
            for p in [(a + b + c) / 3.0, (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5] {
                let n = need(p);
                t.iter().for_each(|i| more(&mut by, *i, n));
            }
        }
        // And seen from the foot: a triangle may be longer than what comes through it, at the arch above all. What is
        // outside of the nearest one takes that out with it
        let tris: Vec<([usize; 3], [Vec3; 3], Vec3)> = m.idx.as_chunks::<3>().0.iter().filter_map(|t| {
            let [a, b, c] = t.map(|i| m.pos[i as usize]);
            let n = (b - a).cross(c - a).normalize_or_zero();
            let out = t.iter().map(|&i| m.nrm[i as usize]).sum::<Vec3>().dot(n);
            (a.y.min(b.y).min(c.y) < 0.13 && n != Vec3::ZERO).then_some((t.map(|i| of[i as usize]), [a, b, c], if out < 0.0 { -n } else { n }))
        }).collect();
        for q in foot.pos.iter().filter(|q| q.y < 0.12) {
            let near = tris.iter().map(|t| (nearest(*q, t.1), t)).min_by(|a, b| a.0.distance_squared(*q).total_cmp(&b.0.distance_squared(*q)));
            let Some((s, (t, _, n))) = near else { continue };
            let through = (*q - s).dot(*n);
            if through > 0.7 * q.distance(s) && through > 1e-5 && through < 0.03 {
                let out = *n * (through + OFF).min(0.015);
                t.iter().for_each(|k| if out.length_squared() > by[*k].length_squared() { by[*k] = out; });
            }
        }
        // What is beside goes along half the way, or the rim gets teeth
        let first = by.clone();
        for t in m.idx.as_chunks::<3>().0 {
            let far = t.iter().map(|&i| first[of[i as usize]]).max_by(|a, b| a.length_squared().total_cmp(&b.length_squared())).expect("three") * 0.5;
            t.iter().for_each(|&i| if far.length_squared() > by[of[i as usize]].length_squared() { by[of[i as usize]] = far; });
        }
        most = by.iter().map(|n| n.length()).fold(most, f32::max);
        for (p, k) in m.pos.iter_mut().zip(&of) {
            // Not into the ground
            let low = p.y.min(0.0);
            *p += by[*k];
            p.y = p.y.max(low);
        }
    }
    for i in 0..m.pos.len() {
        let p = m.pos[i];
        let share = 1.0 - smooth(0.08, 0.13, p.y);
        if share > 0.0 {
            let near = (0..foot.pos.len()).min_by(|&a, &b| foot.pos[a].distance_squared(p).total_cmp(&foot.pos[b].distance_squared(p))).expect("a foot");
            let mut mix: BTreeMap<usize, f32> = BTreeMap::new();
            for (s, share) in [(foot.skin[near], share), (m.skin[i], 1.0 - share)] {
                s.bones.iter().zip(s.weights).for_each(|(b, w)| *mix.entry(usize::from(*b)).or_default() += f32::from(w) * share);
            }
            m.skin[i] = crate::rig::skin_from(&mix.into_iter().collect::<Vec<_>>());
        }
    }
    if std::env::var_os("ASSETS_COUNT").is_some() {
        eprintln!("{id}: for our foot longer by {:.0} mm, wider by {:.0}, aside by {:.0}, then off it by {:.0}", longer * 1000.0, wider * 1000.0, aside * 1000.0, most * 1000.0);
    }
}
