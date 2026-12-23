//! Which of our clips comes from where: Quaternius' animation library fitted to our bodies
//! (retarget.rs), or our own hand (biped.rs) where the library has nothing or nothing that fits.

use std::f32::consts::TAU;

use glam::Quat;

use crate::biped::{Animator, Style, TURN_DEGREES, TURN_SECONDS};
use crate::human::Human;
use crate::retarget::{self, Fit, Take, take};
use crate::rig::{Clip, FPS, Key, Skeleton};

const LOOP: bool = true;
const ONCE: bool = false;

/// Who gets which clips.
#[derive(Clone, Copy, PartialEq)]
pub enum Cast {
    /// Players, raiders and scavengers: everything
    Person,
    /// Carries a long gun across the body and only fights
    Heavy,
    Mutant,
}

const WALK: &str = "Walk_Loop";
const RUN: &str = "Jog_Fwd_Loop";
const SHAMBLE: &str = "Zombie_Walk_Fwd_Loop";
const SPRINT: &str = "Sprint_Loop";
const SNEAK: &str = "Crouch_Fwd_Loop";

/// Back and sideways from a clip that goes ahead: backwards is the same steps played back and
/// leaning less, sideways the feet travel across in shorter steps while the body keeps facing ahead.
/// Runs are not made to go sideways this way, their legs fold to the back (see the step 2 notes).
const fn ways(from: &'static str, names: [&'static str; 4], lean: f32) -> [Take; 4] {
    let ahead = take(names[0], from, LOOP);
    [ahead, ahead.named(names[1]).reverse().lean(-lean), ahead.named(names[2]).travel(90.0, 0.8).stride(0.6), ahead.named(names[3]).travel(-90.0, 0.8).stride(0.6)]
}

const WALKS: [Take; 2] = {
    let w = ways(WALK, ["walk", "walk_back", "", ""], 2.0);
    [w[0], w[1]]
};
/// What the game moves a person at who neither sneaks nor sprints (player.c), and the two beside it
const JOG: f32 = 4.0;
const DASH: f32 = 6.5;
const CREEP: f32 = 2.0;
/// Side steps are for slow going; who hurries turns the hips instead (visual.c).
const SIDE: f32 = 1.0;
const RUNS: [Take; 4] = ways(RUN, ["run", "run_back", "", ""], 9.0);
/// The library crouches on one knee, lower than the 1.2 m the game gives a crouched body: this much of it.
const LOW: f32 = 0.62;
const CROUCHED: [Take; 2] = {
    let w = ways(SNEAK, ["crouch_walk", "crouch_back", "", ""], 0.0);
    [w[0].sink(LOW), w[1].sink(LOW)]
};

/// What every person has from the library, besides the ways to go.
const PERSON: &[Take] = &[
    take("idle", "Idle_Loop", LOOP).face().tuck(6.0).stance(0.55, 0.0),
    take("sprint", SPRINT, LOOP),
    take("crouch_idle", "Crouch_Idle_Loop", LOOP).sink(LOW),
    // The game is in the air at once, so the wind-up goes.
    take("jump", "Jump_Start", ONCE).cut(0.06, 0.0),
    take("jump_start", "Jump_Start", ONCE),
    take("fall", "Jump_Loop", LOOP),
    take("land", "Jump_Land", ONCE).sink(0.4).rate(1.3),
    take("land_hard", "Jump_Land", ONCE),
    take("swim", "Swim_Fwd_Loop", LOOP),
    take("tread", "Swim_Idle_Loop", LOOP),
    take("roll", "Roll", ONCE),
    take("hit", "Hit_Chest", ONCE),
    take("hit_head", "Hit_Head", ONCE),
    take("knockback", "Hit_Knockback", ONCE),
    take("die", "Death01", ONCE),
    take("die_3", "Death01", ONCE).mirror().rate(1.15),
    // A chop with one hand, though its name sounds like two
    take("swing_1h_2", "TreeChopping_Loop", ONCE).grip(1.0),
    // A fencing lunge where it comes from; here a short step has to do.
    take("swing_1h_3", "Sword_Regular_A", ONCE).grip(1.0).stride(0.3).sink(0.3),
    take("punch_1", "Punch_Jab", ONCE).grip(1.0),
    take("punch_2", "Punch_Cross", ONCE).grip(1.0),
    take("punch_3", "Melee_Hook", ONCE).grip(1.0),
    take("throw", "OverhandThrow", ONCE).grip(1.0),
    take("reload_mag", "Pistol_Reload", ONCE).hands(1.0).grip(1.0),
    take("pickup_table", "PickUp_Table", ONCE),
    take("interact", "Interact", ONCE),
    take("open", "Chest_Open", ONCE),
    // Theirs goes down, works and gets up again in one clip.
    take("kneel_in", "Fixing_Kneeling", ONCE).cut(0.0, 1.1),
    take("work_kneel", "Fixing_Kneeling", LOOP).cut(1.1, 4.1),
    take("kneel_out", "Fixing_Kneeling", ONCE).cut(4.1, 0.0),
    take("chop", "TreeChopping_Loop", LOOP).grip(1.0),
    take("plant", "Farm_PlantSeed", ONCE),
    take("water", "Farm_Watering", ONCE),
    take("push", "Push_Loop", LOOP).grip(1.0),
    take("carry", "Walk_Carry_Loop", LOOP).grip(1.0),
    take("drive", "Driving_Loop", LOOP).grip(1.0),
    take("sit_in", "Sitting_Enter", ONCE),
    take("sit", "Sitting_Idle_Loop", LOOP),
    take("sit_talk", "Sitting_Talking_Loop", LOOP),
    take("sit_out", "Sitting_Exit", ONCE),
    take("lie_in", "LayToIdle", ONCE).reverse(),
    take("lie_out", "LayToIdle", ONCE),
    take("dance", "Dance_Loop", LOOP),
    take("talk", "Idle_Talking_Loop", LOOP),
    take("fold_arms", "Idle_FoldArms_Loop", LOOP),
];

const HEAVY: &[Take] = &[
    take("idle", "Idle_Loop", LOOP).face().tuck(6.0).stance(0.55, 0.0),
    take("hit", "Hit_Chest", ONCE),
    take("knockback", "Hit_Knockback", ONCE),
    take("die", "Death01", ONCE),
    take("die_3", "Death01", ONCE).mirror().rate(1.15),
];

const MUTANT: &[Take] = &[
    take("idle", "Zombie_Idle_Loop", LOOP).face(),
    take("walk", WALK, LOOP).lean(8.0),
    take("run", RUN, LOOP).lean(16.0),
    take("hit", "Hit_Chest", ONCE).lean(14.0),
    take("knockback", "Hit_Knockback", ONCE),
    take("die", "Death01", ONCE),
    take("die_3", "Death01", ONCE).mirror().rate(1.15),
    take("scratch", "Zombie_Scratch", ONCE),
];

/// Our own clips that stay as they are: the game times its blows and shots by them, and the
/// hands have to sit on a gun.
const OWN: &[&str] = &["attack", "swing", "aim", "shoot", "crouch"];

fn takes(cast: Cast) -> Vec<Take> {
    match cast {
        Cast::Person => [&WALKS[..], &RUNS[..2], &CROUCHED[..], PERSON].concat(),
        Cast::Heavy => [&WALKS[..], &RUNS[..2], HEAVY].concat(),
        Cast::Mutant => MUTANT.to_vec(),
    }
}

/// The library's clip behind one of ours, if it has one.
pub fn source(cast: Cast, name: &str) -> Option<&'static str> {
    takes(cast).iter().find(|t| t.name == name).map(|t| t.from)
}

/// A pose that is held, breathing.
fn resting(s: &Skeleton, name: &str, keys: &[Key], seconds: f32) -> Clip {
    let count = (seconds * FPS) as usize;
    let frames = (0..count)
        .map(|i| {
            let breath = (i as f32 / count as f32 * TAU).sin();
            let mut k = keys.to_vec();
            for (bone, degrees) in [("spine", -0.5f32), ("chest", 1.3), ("neck", -0.4)] {
                if let Some(b) = s.bones.iter().position(|b| b.name == bone) {
                    k[b].rot = (k[b].rot * Quat::from_rotation_x((degrees * breath).to_radians())).normalize();
                }
            }
            k
        })
        .collect();
    Clip { name: name.into(), looped: true, frames }
}

/// What a sleeper lies on above the floor and half its width, as the game has the bed and the roll
/// (their boxes in models.def, less the 0.1 m a mattress gives).
const BED_HEIGHT: f32 = 0.5;
const BED_HALF: f32 = 0.5;
const ROLL_HEIGHT: f32 = 0.06;
const ROLL_HALF: f32 = 0.4;

/// The same clip with left and right changed over.
fn mirrored(s: &Skeleton, clip: &Clip, name: &str) -> Clip {
    let flip = |q: Quat| Quat::from_xyzw(q.x, -q.y, -q.z, q.w);
    let n = s.bones.len();
    let partner: Vec<usize> = s
        .bones
        .iter()
        .map(|b| match (b.name.strip_suffix("_l"), b.name.strip_suffix("_r")) {
            (Some(stem), _) => s.find(&format!("{stem}_r")),
            (_, Some(stem)) => s.find(&format!("{stem}_l")),
            _ => s.find(&b.name),
        })
        .collect();
    let turned = |pose: &[Key]| -> Vec<(glam::Vec3, Quat)> { s.world(pose).iter().map(|m| (m.translation.into(), Quat::from_mat3a(&m.matrix3).normalize())).collect() };
    let bind = turned(&s.bind());
    // How a bone is turned against the mirror image of its partner when both rest
    let fix: Vec<Quat> = (0..n).map(|i| flip(bind[partner[i]].1).inverse() * bind[i].1).collect();
    let mut frames: Vec<Vec<Key>> = clip
        .frames
        .iter()
        .map(|keys| {
            let w = turned(keys);
            let m: Vec<(glam::Vec3, Quat)> = (0..n).map(|i| (w[partner[i]].0 * glam::vec3(-1.0, 1.0, 1.0), (flip(w[partner[i]].1) * fix[i]).normalize())).collect();
            (0..n)
                .map(|i| match s.bones[i].parent {
                    None => Key { pos: m[i].0, rot: m[i].1 },
                    Some(p) => Key { pos: m[p].1.inverse() * (m[i].0 - m[p].0), rot: (m[p].1.inverse() * m[i].1).normalize() },
                })
                .collect()
        })
        .collect();
    retarget::smooth_signs(&mut frames);
    Clip { name: name.into(), looped: clip.looped, frames }
}

/// All clips of a two-legged body.
pub fn clips(h: &Human, style: Style, cast: Cast) -> Vec<Clip> {
    let library = retarget::library();
    let fits = [0, 1].map(|i| Fit::new(&library[i], h).unwrap_or_else(|e| panic!("{e}")));
    let s = &h.skeleton;
    let person = cast == Cast::Person;
    // Steps are hurried and stretched until the ground passes as fast as the game moves the body.
    let pace = |from: &'static str, want: f32, rate: f32, quickest: f32, longest: f32| {
        let made = |t: &Take| retarget::ground_speed(s, &retarget::fitted(&fits, &t.sink(if from == SNEAK { LOW } else { 1.0 }))).length();
        let speed = made(&take("", from, LOOP));
        if speed < 0.1 {
            return (1.0, 1.0);
        }
        let rate = if rate > 0.0 { rate } else { (want / speed).min(quickest) };
        let mut stride = (want / (speed * rate)).clamp(0.45, longest);
        // Legs do not stretch as told when they are at their end, so the result is measured.
        for _ in 0..3 {
            stride = (stride * want / made(&take("", from, LOOP).rate(rate).stride(stride))).clamp(0.45, longest);
        }
        (rate, stride)
    };
    let paces = [
        (WALK, pace(WALK, style.walk, 0.0, 1.5, 1.2)),
        // Their run is long leaps; ours has the steps of a person in a hurry.
        (RUN, pace(RUN, if person { JOG } else { style.run }, if person { 1.2 } else { 1.25 / style.slow }, 0.0, 1.2)),
        (SPRINT, pace(SPRINT, DASH, 1.0, 0.0, 1.2)),
        // Sneaking as fast as the game has it is a scuttle: many short steps
        (SNEAK, pace(SNEAK, CREEP, 0.0, 3.2, 1.4)),
    ];
    let mut all: Vec<Clip> = takes(cast)
        .iter()
        .map(|t| {
            let (rate, stride) = paces.iter().find(|p| p.0 == t.from).map_or((1.0, 1.0), |p| p.1);
            retarget::fitted(&fits, &t.rate(t.rate * rate).stride(t.stride * stride))
        })
        .collect();
    // The library ends these blows in the lunge and has the way back as a clip of its own.
    for (name, back) in [("swing_1h_3", "Sword_Regular_A_Rec"), ("punch_3", "Melee_Hook_Rec")] {
        if let Some(t) = takes(cast).iter().find(|t| t.name == name) {
            let rest = retarget::fitted(&fits, &Take { from: back, ..*t });
            let clip = all.iter_mut().find(|c| c.name == name).expect("was fitted above");
            clip.frames.extend(rest.frames.into_iter().skip(1));
        }
    }
    let idle = all.iter().find(|c| c.name == "idle").expect("in every list").clone();
    let own = Animator::new(h, style).based(&idle.frames[0]);
    // A mutant strikes from its fighting stance and comes back to it
    let fighter = (cast == Cast::Mutant).then(|| Animator::new(h, style).squared());
    if style.armed {
        for c in &mut all {
            if matches!(source(cast, &c.name), Some("Idle_Loop" | WALK | RUN)) {
                *c = own.carrying(c, if c.name == "idle" { 0.95 } else { 0.85 });
            }
        }
    }
    let ours = fighter.as_ref().unwrap_or(&own).clips();
    all.extend(ours.into_iter().filter(|c| OWN.contains(&&*c.name) && (cast == Cast::Person || c.name == "attack")));
    if cast != Cast::Mutant {
        let slow = style.walk / 1.6;
        all.push(own.side_step("walk_left", -1.0, SIDE * slow));
        all.push(own.side_step("walk_right", 1.0, SIDE * slow));
    } else {
        // The library's dead shuffle at half a metre a second; what hunts the player walks, with their arms and their stoop.
        all.extend(fighter.iter().map(Animator::fight));
        let arms = retarget::fitted(&fits, &take("", SHAMBLE, LOOP));
        let walk = all.iter_mut().find(|c| c.name == "walk").expect("listed");
        let n = walk.frames.len();
        for (f, keys) in walk.frames.iter_mut().enumerate() {
            let at = f as f32 / n as f32 * arms.frames.len() as f32;
            let (a, b) = (&arms.frames[at as usize % arms.frames.len()], &arms.frames[(at as usize + 1) % arms.frames.len()]);
            for (i, bone) in s.bones.iter().enumerate() {
                let upper = ["shoulder", "upper_arm", "lower_arm", "twist", "hand", "neck", "head"].iter().any(|p| bone.name.starts_with(p)) || crate::human::hand_bones().contains(&bone.name);
                if upper {
                    keys[i].rot = a[i].rot.slerp(b[i].rot, at.fract());
                }
            }
        }
    }
    let extras = own.extras(&idle);
    match cast {
        Cast::Person => {
            all.extend(extras);
            let lay = retarget::fitted(&fits, &take("", "LayToIdle", ONCE));
            all.push(resting(s, "sleep", &lay.frames[0], 4.0));
            all.push(own.sleep_ground(&lay.frames[0]));
            all.push(own.sit_ground());
            all.extend(own.sit_ground_moves());
            // A bed is got into from its side, a roll on the ground as well; from the other side the other way round.
            for (names, height, half) in [(["bed_in", "bed_out", "bed_up"], BED_HEIGHT, BED_HALF), (["roll_in", "roll_out", "roll_up"], ROLL_HEIGHT, ROLL_HALF)] {
                for clip in own.bed_moves(names, &lay.frames[0], height, half) {
                    all.push(mirrored(s, &clip, &format!("{}_l", clip.name)));
                    all.push(clip);
                }
            }
            // Who holds something in the right hand does these with the left.
            for name in ["wave", "point", "salute", "drink", "eat", "pickup", "clap_one"] {
                let clip = all.iter().find(|c| c.name == name).expect("made above");
                all.push(mirrored(s, clip, &format!("{name}_l")));
            }
            // A crouched step is short and low, and the library's slides when it is hurried along.
            for (name, way) in [("crouch_walk", 1.0), ("crouch_back", -1.0)] {
                let clip = all.iter_mut().find(|c| c.name == name).expect("listed");
                *clip = own.lock_feet(clip, way * CREEP);
            }
        }
        _ => all.extend(extras.into_iter().filter(|c| c.name.starts_with("hit_") || c.name == "die_2" || c.name == "idle_2")),
    }
    // Steps of different clips are blended by how far they are through their cycle: all start as the left foot lands.
    for c in all.iter_mut().filter(|c| c.looped) {
        if speed(s, c) > 0.05 && !c.name.starts_with("turn_") {
            let first = retarget::lands(s, c);
            c.frames.rotate_left(first);
        }
    }
    // The order the game counts on comes first.
    let first = ["idle", "walk", "run", "attack", "hit", "die", "jump", "swing", "aim", "shoot", "crouch"];
    all.sort_by_key(|c| first.iter().position(|n| *n == c.name).unwrap_or(first.len()));
    all
}

/// What a looped clip is made for: metres per second over the ground for those that go
/// somewhere, radians per second for the two that turn on the spot, 0 for the rest.
pub fn speed(s: &Skeleton, clip: &Clip) -> f32 {
    let n = &*clip.name;
    let goes = ["walk", "run", "sprint", "carry", "push"].iter().any(|p| n.starts_with(p)) || (n.starts_with("crouch_") && n != "crouch_idle");
    match () {
        () if n.starts_with("turn_") => TURN_DEGREES.to_radians() / TURN_SECONDS,
        () if goes => retarget::ground_speed(s, clip).length(),
        () => 0.0,
    }
}

/// The moment of a blow that counts, in seconds: when the hand that strikes is fastest. 0 for clips without one.
pub fn mark(s: &Skeleton, clip: &Clip) -> f32 {
    let n = &*clip.name;
    if clip.looped || !["swing", "punch", "stab", "attack", "scratch", "throw"].iter().any(|p| n.starts_with(p)) {
        return 0.0;
    }
    let Some(hand) = s.bones.iter().position(|b| b.name == "hand_r") else { return 0.0 };
    let at: Vec<glam::Vec3> = clip.frames.iter().map(|f| s.world(f)[hand].translation.into()).collect();
    let fastest = (1..at.len()).max_by(|a, b| at[*a].distance(at[a - 1]).total_cmp(&at[*b].distance(at[b - 1]))).unwrap_or(0);
    (fastest as f32 + 0.5) / FPS
}

/// Every clip of the two-legged skeletons: where it is from, how long, and what it is made for.
pub fn describe() -> String {
    use std::fmt::Write;
    let cast = &*crate::models::chars::CAST;
    let mut out = String::new();
    for (h, who) in [(&cast.survivor, Cast::Person), (cast.woman(), Cast::Person), (&cast.heavy, Cast::Heavy), (&cast.mutant, Cast::Mutant)] {
        let s = &h.skeleton;
        let keys: usize = s.clips.iter().map(|c| c.frames.len() * s.bones.len()).sum();
        let _ = writeln!(out, "{}: {} bones, {} clips, {:.1} s, {:.2} MB of keys", s.name, s.bones.len(), s.clips.len(), keys as f32 / s.bones.len() as f32 / FPS, keys as f32 * 32.0 / 1e6);
        for c in &s.clips {
            let made = match speed(s, c) {
                v if c.name.starts_with("turn_") => format!("{:.0} deg/s", v.to_degrees()),
                v if v > 0.05 => format!("{v:.2} m/s"),
                _ if mark(s, c) > 0.0 => format!("hits at {:.2} s", mark(s, c)),
                _ => String::new(),
            };
            let _ = writeln!(out, "  {:16} {:22} {:5.2} s {} {made}", c.name, source(who, &c.name).unwrap_or("own"), c.duration(), if c.looped { "loop" } else { "once" });
        }
    }
    out
}
