//! Cuts, layers and levels the sounds in assets/sounds.def from CC0 recordings. ffmpeg reads and writes the compressed formats.

use crate::{Error, Result};
use cooker::error::Context;
use rayon::prelude::*;
use std::collections::{BTreeMap, HashMap};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

const RATE: usize = 48000;
/// Frames repeated around an Ogg loop, so that the codec sees no edge at the seam. The game cuts them off (tag PAD).
const PAD: usize = 4096;

type Track = Vec<[f32; 2]>;

#[derive(Clone, Debug)]
struct Layer {
    key: String,
    start: f32,
    len: f32,
    opts: HashMap<String, f32>,
}

impl Layer {
    fn get(&self, name: &str, default: f32) -> f32 {
        self.opts.get(name).copied().unwrap_or(default)
    }
}

#[derive(Clone, Copy, PartialEq, Debug)]
enum Kind {
    One,
    Loop,
    Music,
}

struct Sound {
    kind: Kind,
    name: String,
    opts: HashMap<String, f32>,
    takes: Vec<Vec<Layer>>,
}

fn bad(line: usize, what: &str) -> Error {
    Error::new(format!("assets/sounds.def:{line}: {what}"))
}

fn options<'a>(words: impl Iterator<Item = &'a str>, known: &[&str], line: usize) -> Result<HashMap<String, f32>> {
    let words: Vec<&str> = words.collect();
    let mut map = HashMap::new();
    for pair in words.chunks(2) {
        let [name, value] = pair else { return Err(bad(line, &format!("{} needs a value", pair[0]))) };
        if !known.contains(name) {
            return Err(bad(line, &format!("unknown option {name}")));
        }
        map.insert((*name).to_string(), value.parse().map_err(|_| bad(line, &format!("bad number {value}")))?);
    }
    Ok(map)
}

const SOUND_OPTIONS: &[&str] = &["loud", "hp", "lp", "fade", "sat", "len", "cross", "ch", "rate", "peak", "tau", "soft", "bright", "pitch"];

fn parse(text: &str) -> Result<(HashMap<String, String>, Vec<Sound>)> {
    let (mut sources, mut sounds) = (HashMap::new(), Vec::<Sound>::new());
    for (i, line) in text.lines().enumerate() {
        let (n, line) = (i + 1, line.split('#').next().unwrap_or("").trim_end());
        let words: Vec<&str> = line.split_whitespace().collect();
        let kind = match words.first() {
            None => continue,
            Some(&"src") if words.len() == 3 => {
                sources.insert(words[1].to_string(), words[2].to_string());
                continue;
            }
            Some(&"like") => {
                // The takes of a sound above, treated in another way
                let [_, name, from, rest @ ..] = words.as_slice() else { return Err(bad(n, "a copy is: like NAME FROM [option value]...")) };
                let from = sounds.iter().find(|s| s.name == *from).ok_or_else(|| bad(n, &format!("no sound {from} above")))?;
                let mut opts = from.opts.clone();
                opts.extend(options(rest.iter().copied(), SOUND_OPTIONS, n)?);
                let copy = Sound { kind: from.kind, name: (*name).to_string(), opts, takes: from.takes.clone() };
                sounds.push(copy);
                continue;
            }
            Some(&"one") => Some(Kind::One),
            Some(&"loop") => Some(Kind::Loop),
            Some(&"music") => Some(Kind::Music),
            _ => None,
        };
        if let Some(kind) = kind.filter(|_| !line.starts_with(' ')) {
            let name = words.get(1).ok_or_else(|| bad(n, "name missing"))?.to_string();
            let opts = options(words[2..].iter().copied(), SOUND_OPTIONS, n)?;
            sounds.push(Sound { kind, name, opts, takes: Vec::new() });
            continue;
        }
        let sound = sounds.last_mut().filter(|_| line.starts_with(' ')).ok_or_else(|| bad(n, "expected src, one, loop, music or an indented take"))?;
        let mut take = Vec::new();
        for layer in line.split(" | ") {
            let w: Vec<&str> = layer.split_whitespace().collect();
            let [key, start, len, rest @ ..] = w.as_slice() else { return Err(bad(n, "a layer is: source start length [option value]...")) };
            if !sources.contains_key(*key) {
                return Err(bad(n, &format!("unknown source {key}")));
            }
            let number = |s: &str| s.parse::<f32>().map_err(|_| bad(n, &format!("bad number {s}")));
            let known = ["gain", "at", "pitch", "hp", "lp", "dn", "nf", "in", "out", "tau", "pan", "wide", "rev", "notch", "dip", "clean"];
            take.push(Layer { key: (*key).to_string(), start: number(start)?, len: number(len)?, opts: options(rest.iter().copied(), &known, n)? });
        }
        sound.takes.push(take);
    }
    Ok((sources, sounds))
}

/// Whole file as stereo at 48 kHz. dn dB of noise reduction happens here, where ffmpeg can learn the noise floor.
fn decode(path: &Path, dn: f32, nf: f32) -> Result<Track> {
    let mut command = Command::new("ffmpeg");
    command.args(["-v", "error", "-nostdin", "-i"]).arg(path);
    if dn > 0.0 {
        command.args(["-af", &format!("afftdn=nr={dn}:nf={nf}:tn=1")]);
    }
    let out = command.args(["-ac", "2", "-ar", &RATE.to_string(), "-bitexact", "-f", "f32le", "-"]).stderr(Stdio::inherit()).output();
    let out = out.map_err(|e| Error::new(format!("ffmpeg: {e}")))?;
    if !out.status.success() || out.stdout.is_empty() {
        return Err(Error::new(format!("ffmpeg can't read {}", path.display())));
    }
    let samples = out.stdout.as_chunks::<4>().0.iter().map(|b| f32::from_le_bytes(*b)).collect::<Vec<_>>();
    Ok(samples.as_chunks::<2>().0.to_vec())
}

type Complex = [f32; 2];

/// In-place FFT of 2^n points
fn fft(x: &mut [Complex]) {
    let n = x.len();
    let bits = n.trailing_zeros();
    for i in 0..n {
        let j = i.reverse_bits() >> (usize::BITS - bits);
        if i < j {
            x.swap(i, j);
        }
    }
    let mut size = 2;
    while size <= n {
        let (s, c) = (-std::f32::consts::TAU / size as f32).sin_cos();
        for block in x.chunks_exact_mut(size) {
            let (low, high) = block.split_at_mut(size / 2);
            let mut w = [1f32, 0.0];
            for (a, b) in low.iter_mut().zip(high) {
                let t = [b[0] * w[0] - b[1] * w[1], b[0] * w[1] + b[1] * w[0]];
                *b = [a[0] - t[0], a[1] - t[1]];
                *a = [a[0] + t[0], a[1] + t[1]];
                w = [w[0] * c - w[1] * s, w[0] * s + w[1] * c];
            }
        }
        size *= 2;
    }
}

/// Takes the hiss and hum out of an old tape, both channels as one: what a band has in the quietest seventh of the
/// recording it always has, and that goes, at most db deep. Unlike dn it leaves everything where it is in time.
fn clean(source: &[[f32; 2]], db: f32) -> Track {
    const N: usize = 1024;
    const HOP: usize = N / 4;
    const BANDS: usize = N / 2 + 1;
    let window: Vec<f32> = (0..N).map(|i| (std::f32::consts::PI * i as f32 / N as f32).sin()).collect();
    let at = |i: usize| i.checked_sub(N).and_then(|i| source.get(i)).map_or(0.0, |f| f32::midpoint(f[0], f[1]));
    let count = (source.len() + N).div_ceil(HOP);
    let spectra: Vec<Vec<Complex>> = (0..count)
        .into_par_iter()
        .map(|i| {
            let mut x: Vec<Complex> = (0..N).map(|k| [at(i * HOP + k) * window[k], 0.0]).collect();
            fft(&mut x);
            x.truncate(BANDS);
            x
        })
        .collect();
    let power: Vec<Vec<f32>> = spectra.iter().map(|s| s.iter().map(|z| z[0] * z[0] + z[1] * z[1]).collect()).collect();
    // A single bin of noise jumps up and down, so its neighbours in time and pitch have a say
    let level: Vec<Vec<f32>> = (0..count)
        .into_par_iter()
        .map(|i| {
            let rows = [&power[i.saturating_sub(1)], &power[i], &power[(i + 1).min(count - 1)]];
            (0..BANDS).map(|k| rows.iter().map(|r| r[k.saturating_sub(1)] + r[k] + r[(k + 1).min(BANDS - 1)]).sum::<f32>() / 9.0).collect()
        })
        .collect();
    // Digital silence before or after the tape says nothing about its hiss
    let live: Vec<usize> = (0..count).filter(|&i| power[i].iter().sum::<f32>() > 1e-6).collect();
    let noise: Vec<f32> = (0..BANDS)
        .into_par_iter()
        .map(|k| {
            let mut all: Vec<f32> = live.iter().map(|&i| level[i][k]).collect();
            let quiet = all.len() * 3 / 20;
            if all.is_empty() { 0.0 } else { *all.select_nth_unstable_by(quiet, f32::total_cmp).1 }
        })
        .collect();
    let floor = from_db(-db);
    let gain = |l: f32, n: f32| (1.0 - 4.0 * n / l.max(1e-20)).max(0.0).sqrt().max(floor);
    let mut out = vec![0f32; (count - 1) * HOP + N];
    let mut x = vec![[0f32; 2]; N];
    for (i, spectrum) in spectra.iter().enumerate() {
        for k in 0..BANDS {
            let g = gain(level[i][k], noise[k]);
            // Conjugated, so that the same FFT leads back
            x[k] = [spectrum[k][0] * g, -spectrum[k][1] * g];
            if k > 0 && k < N / 2 {
                x[N - k] = [x[k][0], -x[k][1]];
            }
        }
        fft(&mut x);
        for k in 0..N {
            out[i * HOP + k] += x[k][0] * window[k] / (2 * N) as f32;
        }
    }
    (N..N + source.len()).map(|i| [out.get(i).copied().unwrap_or(0.0); 2]).collect()
}

/// Second-order filter, Butterworth
struct Biquad {
    b: [f64; 3],
    a: [f64; 2],
}

impl Biquad {
    fn pass(high: bool, hz: f32) -> Self {
        let w = 2.0 * std::f64::consts::PI * f64::from(hz.min(RATE as f32 * 0.49)) / RATE as f64;
        let (s, c) = w.sin_cos();
        let alpha = s * std::f64::consts::FRAC_1_SQRT_2;
        let k = if high { 1.0 + c } else { 1.0 - c };
        let a0 = 1.0 + alpha;
        Self { b: [k / 2.0 / a0, if high { -k } else { k } / a0, k / 2.0 / a0], a: [-2.0 * c / a0, (1.0 - alpha) / a0] }
    }

    /// Bell with the given gain
    fn bell(hz: f32, q: f64, db: f64) -> Self {
        let w = 2.0 * std::f64::consts::PI * f64::from(hz) / RATE as f64;
        let (s, c) = w.sin_cos();
        let (alpha, a) = (s / (2.0 * q), 10f64.powf(db / 40.0));
        let a0 = 1.0 + alpha / a;
        Self { b: [(1.0 + alpha * a) / a0, -2.0 * c / a0, (1.0 - alpha * a) / a0], a: [-2.0 * c / a0, (1.0 - alpha / a) / a0] }
    }

    /// Lifts everything above hz by db
    fn shelf(hz: f32, db: f64) -> Self {
        let w = 2.0 * std::f64::consts::PI * f64::from(hz) / RATE as f64;
        let (s, c) = w.sin_cos();
        let a = 10f64.powf(db / 40.0);
        let beta = a.sqrt() * s * std::f64::consts::SQRT_2;
        let (up, down) = (a + 1.0, a - 1.0);
        let a0 = up - down * c + beta;
        Self {
            b: [a * (up + down * c + beta) / a0, -2.0 * a * (down + up * c) / a0, a * (up + down * c - beta) / a0],
            a: [2.0 * (down - up * c) / a0, (up - down * c - beta) / a0],
        }
    }

    fn run(&self, track: &mut [[f32; 2]]) {
        for c in 0..2 {
            let (mut z1, mut z2) = (0f64, 0f64);
            for frame in track.iter_mut() {
                let x = f64::from(frame[c]);
                let y = self.b[0] * x + z1;
                z1 = self.b[1] * x - self.a[0] * y + z2;
                z2 = self.b[2] * x - self.a[1] * y;
                frame[c] = y as f32;
            }
        }
    }
}

/// K weighting of ITU-R BS.1770 at 48 kHz
fn weighted(track: &[[f32; 2]]) -> Track {
    let mut t = track.to_vec();
    Biquad { b: [1.535_124_859_586_97, -2.691_696_189_406_38, 1.198_392_810_852_85], a: [-1.690_659_293_182_41, 0.732_480_774_215_85] }.run(&mut t);
    Biquad { b: [1.0, -2.0, 1.0], a: [-1.990_047_454_833_98, 0.990_072_250_366_21] }.run(&mut t);
    t
}

/// Level in dB of the loudest stretch of window frames, or of everything for 0
fn loudness(track: &[[f32; 2]], window: usize) -> f32 {
    let w = weighted(track);
    let mut sums = vec![0f64];
    for f in &w {
        sums.push(sums[sums.len() - 1] + f64::from(f[0] * f[0] + f[1] * f[1]) / 2.0);
    }
    let window = if window == 0 { w.len() } else { window };
    let last = w.len().saturating_sub(window);
    let best = (0..=last).step_by(64).map(|i| (sums[(i + window).min(w.len())] - sums[i]) / window as f64).fold(1e-12, f64::max);
    10.0 * best.log10() as f32
}

fn from_db(db: f32) -> f32 {
    10f32.powf(db / 20.0)
}

/// Windowed-sinc reading at a fractional position
fn sample(source: &[[f32; 2]], pos: f64, pitch: f64) -> [f32; 2] {
    let (cut, half) = ((0.96 / pitch.max(1.0)).min(0.96), (24.0 * pitch.max(1.0)) as i64);
    let base = pos.floor() as i64;
    let mut out = [0f64; 2];
    for k in base - half + 1..=base + half {
        let Some(frame) = usize::try_from(k).ok().and_then(|k| source.get(k)) else { continue };
        let x = pos - k as f64;
        let a = std::f64::consts::PI * cut * x;
        let window = 0.5 + 0.5 * (std::f64::consts::PI * x / half as f64).cos();
        let w = cut * if a.abs() < 1e-9 { 1.0 } else { a.sin() / a } * window;
        out[0] += w * f64::from(frame[0]);
        out[1] += w * f64::from(frame[1]);
    }
    [out[0] as f32, out[1] as f32]
}

fn frames(seconds: f32) -> usize {
    (seconds * RATE as f32).round().max(0.0) as usize
}

/// len seconds of output from start, resampled, filtered and panned but not faded
fn cut(source: &[[f32; 2]], layer: &Layer, start: f32, count: usize) -> Track {
    let pitch = f64::from(layer.get("pitch", 1.0));
    let first = f64::from(start) * RATE as f64;
    // Filters settle on what came before the cut
    let lead = frames(0.05);
    let mut out: Track = (0..count + lead)
        .map(|i| {
            let at = first + (i as f64 - lead as f64) * pitch;
            if (pitch - 1.0).abs() < 1e-6 && at.fract() == 0.0 {
                usize::try_from(at as i64).ok().and_then(|k| source.get(k)).copied().unwrap_or_default()
            } else {
                sample(source, at, pitch)
            }
        })
        .collect();
    for (name, high) in [("hp", true), ("lp", false)] {
        if let Some(&hz) = layer.opts.get(name) {
            Biquad::pass(high, hz).run(&mut out);
            Biquad::pass(high, hz).run(&mut out);
        }
    }
    if let Some(&hz) = layer.opts.get("notch") {
        Biquad::bell(hz, 4.0, f64::from(layer.get("dip", -18.0))).run(&mut out);
    }
    out.drain(..lead);
    if layer.get("rev", 0.0) > 0.0 {
        out.reverse();
    }
    let gain = from_db(layer.get("gain", 0.0));
    let pan = layer.get("pan", 0.0);
    let (l, r) = (gain * (1.0 - pan.max(0.0)), gain * (1.0 + pan.min(0.0)));
    out.iter_mut().for_each(|f| *f = [f[0] * l, f[1] * r]);
    out
}

fn smooth(x: f32) -> f32 {
    let x = x.clamp(0.0, 1.0);
    x * x * (3.0 - 2.0 * x)
}

fn fade(track: &mut [[f32; 2]], rise: f32, fall: f32) {
    let (n, up, down) = (track.len(), frames(rise).max(1), frames(fall).max(1));
    for (i, f) in track.iter_mut().enumerate() {
        let g = smooth(i as f32 / up as f32) * smooth((n - 1 - i) as f32 / down as f32);
        *f = [f[0] * g, f[1] * g];
    }
}

fn one(sound: &Sound, take: &[Layer], sources: &HashMap<String, Track>) -> Track {
    let mut out = Track::new();
    let pitch = sound.opts.get("pitch").copied().unwrap_or(1.0);
    for layer in take {
        let source = &sources[&source_id(layer)];
        let mut layer = layer.clone();
        *layer.opts.entry("pitch".to_string()).or_insert(1.0) *= pitch;
        let mut t = cut(source, &layer, layer.start, frames(layer.len));
        if let Some(&tau) = layer.opts.get("tau") {
            t.iter_mut().enumerate().for_each(|(i, f)| {
                let g = (-(i as f32) / (tau * RATE as f32)).exp();
                *f = [f[0] * g, f[1] * g];
            });
        }
        fade(&mut t, layer.get("in", 0.002), layer.get("out", sound.opts.get("fade").copied().unwrap_or(0.05).min(layer.len * 0.7)));
        let at = frames(layer.get("at", 0.0));
        if out.len() < at + t.len() {
            out.resize(at + t.len(), [0.0; 2]);
        }
        t.iter().zip(&mut out[at..]).for_each(|(a, b)| *b = [b[0] + a[0], b[1] + a[1]]);
    }
    out
}

/// Every layer becomes a loop of its own first: its end is blended into its start with equal power.
fn endless(sound: &Sound, take: &[Layer], sources: &HashMap<String, Track>) -> Track {
    let n = frames(sound.opts.get("len").copied().unwrap_or(40.0));
    let mut out = vec![[0f32; 2]; n];
    for layer in take {
        let source = &sources[&source_id(layer)];
        let mut add = |start: f32, gains: [f32; 2]| {
            let own = frames(layer.len / layer.get("pitch", 1.0));
            let cross = frames(sound.opts.get("cross").copied().unwrap_or(3.0)).min(own / 3);
            // A layer shorter than the loop is repeated a whole number of times
            let times = n.div_ceil(own - cross).max(1);
            let period = n / times;
            let t = cut(source, layer, start, (period + cross).min(own));
            let cross = t.len().saturating_sub(period);
            for (i, f) in out.iter_mut().enumerate() {
                let k = i % period;
                let Some(&a) = t.get(k) else { continue };
                let frame = if k < cross && period + k < t.len() {
                    let (s, c) = (k as f32 / cross as f32 * std::f32::consts::FRAC_PI_2).sin_cos();
                    let b = t[period + k];
                    [a[0] * s + b[0] * c, a[1] * s + b[1] * c]
                } else {
                    a
                };
                *f = [f[0] + frame[0] * gains[0], f[1] + frame[1] * gains[1]];
            }
        };
        // wide: the right ear hears another part of a mono recording
        match layer.opts.get("wide") {
            None => add(layer.start, [1.0, 1.0]),
            Some(&shift) => {
                add(layer.start, [0.94, 0.34]);
                add(layer.start + shift, [0.34, 0.94]);
            }
        }
    }
    out
}

/// Bends peaks above -6 dB softly under -1 dB
fn soften(track: &mut [[f32; 2]], top: f32) {
    let knee = top * 0.6;
    for x in track.iter_mut().flatten() {
        let a = x.abs();
        if a > knee {
            *x = x.signum() * (knee + (top - knee) * ((a - knee) / (top - knee)).tanh());
        }
    }
}

fn finish(sound: &Sound, mut t: Track) -> Track {
    let get = |name: &str, default: f32| sound.opts.get(name).copied().unwrap_or(default);
    if sound.kind == Kind::Loop {
        // Twice around, so that the filters are in step at the seam
        let n = t.len();
        t.extend_from_within(..);
        Biquad::pass(true, get("hp", 30.0)).run(&mut t);
        if let Some(&hz) = sound.opts.get("lp") {
            Biquad::pass(false, hz).run(&mut t);
        }
        t.drain(..n);
    } else {
        Biquad::pass(true, get("hp", if sound.kind == Kind::Music { 24.0 } else { 40.0 })).run(&mut t);
        if let Some(&hz) = sound.opts.get("lp") {
            Biquad::pass(false, hz).run(&mut t);
        }
    }
    if sound.kind != Kind::Music && get("ch", 1.0) < 2.0 {
        t.iter_mut().for_each(|f| *f = [(f[0] + f[1]) / 2.0; 2]);
    }
    if get("sat", 0.0) > 0.0 {
        let peak = t.iter().flatten().fold(1e-6f32, |m, x| m.max(x.abs()));
        let drive = from_db(get("sat", 0.0)) / peak;
        t.iter_mut().flatten().for_each(|x| *x = (*x * drive).tanh());
        Biquad::pass(true, 24.0).run(&mut t); // lopsided waves leave an offset
    }
    if let Some(&db) = sound.opts.get("bright") {
        Biquad::shelf(1500.0, f64::from(db)).run(&mut t);
    }
    // tau lets the whole sound die away, soft blunts its first moment
    let (tau, soft) = (get("tau", 1e9), get("soft", 0.0));
    for (i, f) in t.iter_mut().enumerate() {
        let at = i as f32 / RATE as f32;
        let g = (-at / tau).exp() * if soft > 0.0 { smooth(at / soft) } else { 1.0 };
        *f = [f[0] * g, f[1] * g];
    }
    let window = if sound.kind == Kind::One { frames(0.1) } else { 0 };
    let gain = from_db(get("loud", -20.0) - loudness(&t, window));
    t.iter_mut().flatten().for_each(|x| *x *= gain);
    soften(&mut t, from_db(get("peak", -1.0)));
    if sound.kind == Kind::One {
        // The tail below -60 dB only costs memory and a voice
        let peak = t.iter().flatten().fold(0f32, |m, x| m.max(x.abs()));
        let last = t.iter().rposition(|f| f[0].abs().max(f[1].abs()) > peak * 0.001).unwrap_or(0);
        t.truncate((last + 1).max(480));
        fade(&mut t, 0.0008, 0.01);
    }
    t
}

fn wav(track: &[[f32; 2]], channels: usize) -> Vec<u8> {
    let size = (track.len() * channels * 2) as u32;
    let mut out = Vec::with_capacity(size as usize + 44);
    out.extend(b"RIFF");
    out.extend((size + 36).to_le_bytes());
    out.extend(b"WAVEfmt \x10\0\0\0\x01\0");
    out.extend((channels as u16).to_le_bytes());
    out.extend((RATE as u32).to_le_bytes());
    out.extend(((RATE * channels * 2) as u32).to_le_bytes());
    out.extend(((channels * 2) as u16).to_le_bytes());
    out.extend(b"\x10\0data");
    out.extend(size.to_le_bytes());
    // Triangular dither, always the same
    let mut seed = 0x9e37_79b9_7f4a_7c15u64;
    let mut noise = || {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        (seed >> 40) as f32 / (1u64 << 24) as f32
    };
    let last = track.len() - 1;
    for (i, f) in track.iter().enumerate() {
        for x in &f[..channels] {
            let y = if i == 0 || i == last { 0.0 } else { x * 32767.0 + noise() - noise() };
            out.extend((y.round().clamp(-32767.0, 32767.0) as i16).to_le_bytes());
        }
    }
    out
}

fn ogg(track: &[[f32; 2]], channels: usize, rate: u32, quality: &str, pad: usize, out: &Path) -> Result<()> {
    use std::io::Write;
    let mut child = Command::new("ffmpeg")
        .args(["-v", "error", "-nostdin", "-y", "-f", "f32le", "-ar", &RATE.to_string(), "-ac", "2", "-i", "-"])
        .args(["-ac", &channels.to_string(), "-ar", &rate.to_string(), "-c:a", "libvorbis", "-q:a", quality])
        .args(["-metadata", &format!("PAD={pad}"), "-fflags", "+bitexact", "-flags:a", "+bitexact", "-serial_offset", "1", "-f", "ogg"])
        .arg(out)
        .stdin(Stdio::piped())
        .spawn()
        .map_err(|e| Error::new(format!("ffmpeg: {e}")))?;
    let bytes: Vec<u8> = track.iter().flatten().flat_map(|x| x.to_le_bytes()).collect();
    let fed = child.stdin.take().is_some_and(|mut pipe| pipe.write_all(&bytes).is_ok());
    let done = child.wait().is_ok_and(|s| s.success());
    if fed && done { Ok(()) } else { Err(Error::new(format!("ffmpeg can't write {}", out.display()))) }
}

fn source_id(layer: &Layer) -> String {
    format!("{} {} {} {}", layer.key, layer.get("dn", 0.0), layer.get("nf", -50.0), layer.get("clean", 0.0))
}

fn build_one(sound: &Sound, sources: &HashMap<String, Track>, dir: &Path) -> Result<()> {
    let get = |name: &str, default: f32| sound.opts.get(name).copied().unwrap_or(default);
    if sound.takes.is_empty() || (sound.kind == Kind::Loop && sound.takes.len() != 1) {
        return Err(Error::new(format!("{}: wrong number of takes", sound.name)));
    }
    let channels = if get("ch", 1.0) < 2.0 { 1 } else { 2 };
    for (i, take) in sound.takes.iter().enumerate() {
        let base = if sound.takes.len() == 1 { sound.name.clone() } else { format!("{}_{}", sound.name, i + 1) };
        match sound.kind {
            Kind::One => {
                let name = format!("{base}.wav");
                let mut t = finish(sound, one(sound, take, sources));
                if t.iter().flatten().all(|x| x.abs() < 1e-4) {
                    return Err(Error::new(format!("{name} is silent")));
                }
                t.iter_mut().flatten().for_each(|x| *x = if x.is_finite() { *x } else { 0.0 });
                std::fs::write(dir.join(&name), wav(&t, channels)).context(&name)?;
            }
            Kind::Loop => {
                let t = finish(sound, endless(sound, take, sources));
                let rate = get("rate", RATE as f32) as u32;
                // The pad counts frames of the file, so it has to fit both rates
                let pad = PAD * RATE / rate as usize;
                let round: Track = (0..t.len() + 2 * pad).map(|i| t[(i + t.len() - pad % t.len()) % t.len()]).collect();
                ogg(&round, channels, rate, "5", PAD, &dir.join(format!("{}_loop.ogg", sound.name)))?;
            }
            Kind::Music => {
                let t = finish(sound, one(sound, take, sources));
                ogg(&t, 2, 44100, "5", 0, &dir.join(format!("{base}.ogg")))?;
            }
        }
    }
    Ok(())
}

/// Builds all sounds, or those whose names start with one of only.
pub fn build(dir: &Path, only: &[&str]) -> Result<()> {
    let (paths, mut sounds) = parse(&std::fs::read_to_string("assets/sounds.def").context("assets/sounds.def")?)?;
    sounds.retain(|s| only.is_empty() || only.iter().any(|o| s.name.starts_with(o)));
    std::fs::create_dir_all(dir).context(dir.display())?;
    // Sounds are built in groups by what they are cut from, or every recording would sit in memory at once
    let mut groups: BTreeMap<String, Vec<&Sound>> = BTreeMap::new();
    for s in &sounds {
        groups.entry(s.takes.first().map_or(String::new(), |t| t[0].key.clone())).or_default().push(s);
    }
    let pool = rayon::ThreadPoolBuilder::new().num_threads(8).build().map_err(|e| Error::new(e.to_string()))?;
    pool.install(|| {
        groups.par_iter().try_for_each(|(_, group)| {
            let mut sources = HashMap::new();
            for layer in group.iter().flat_map(|s| &s.takes).flatten() {
                let id = source_id(layer);
                if !sources.contains_key(&id) {
                    let path = PathBuf::from("assets/download").join(&paths[&layer.key]);
                    let mut track = decode(&path, layer.get("dn", 0.0), layer.get("nf", -50.0))?;
                    if layer.get("clean", 0.0) > 0.0 {
                        track = clean(&track, layer.get("clean", 0.0));
                    }
                    sources.insert(id, track);
                }
            }
            group.iter().try_for_each(|s| build_one(s, &sources, dir))
        })
    })?;
    println!("{} sounds", sounds.len());
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tone(seconds: f32) -> Track {
        (0..frames(seconds)).map(|i| [(i as f32 * 0.05).sin() * 0.5; 2]).collect()
    }

    #[test]
    fn recipe_is_sound() {
        let text = std::fs::read_to_string(concat!(env!("CARGO_MANIFEST_DIR"), "/../../assets/sounds.def")).unwrap();
        let (sources, sounds) = parse(&text).unwrap();
        let mut names: Vec<&str> = sounds.iter().map(|s| s.name.as_str()).collect();
        names.sort_unstable();
        assert!(names.windows(2).all(|w| w[0] != w[1]), "a name appears twice");
        for key in sources.keys() {
            assert!(sounds.iter().flat_map(|s| &s.takes).flatten().any(|l| l.key == *key), "{key} is never used");
        }
        assert!(parse("one x bogus 1").is_err() && parse("one x\n  nothing 0 1").is_err());
    }

    #[test]
    fn loops_close() {
        let text = "src a a\nloop x len 4 cross 1 hp 20\n  a 0.3 5";
        let (_, sounds) = parse(text).unwrap();
        // A frequency that doesn't fit the loop, so an uncrossed seam would jump
        let sources = HashMap::from([(source_id(&sounds[0].takes[0][0]), tone(8.0))]);
        let t = finish(&sounds[0], endless(&sounds[0], &sounds[0].takes[0], &sources));
        assert_eq!(t.len(), frames(4.0));
        let step = |a: usize, b: usize| (t[a][0] - t[b][0]).abs();
        let usual = (1..t.len()).map(|i| step(i, i - 1)).fold(0.0, f32::max);
        assert!(step(0, t.len() - 1) <= usual);
    }

    #[test]
    fn cleaning_takes_the_hiss_and_leaves_the_step() {
        // Steady hiss, and a burst of 440 Hz at one second
        let mut seed = 1u32;
        let mut hiss = || {
            seed = seed.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
            ((seed >> 8) as f32 / (1 << 23) as f32 - 1.0) * 0.017
        };
        let burst = |i: usize| if (48000..52800).contains(&i) { (i as f32 * 0.0576).sin() * 0.5 } else { 0.0 };
        let t = clean(&(0..96000).map(|i| [burst(i) + hiss(); 2]).collect::<Track>(), 30.0);
        let rms = |a: usize, b: usize| (t[a..b].iter().map(|f| f[0] * f[0]).sum::<f32>() / (b - a) as f32).sqrt();
        assert_eq!(t.len(), 96000);
        let hisses = rms(10000, 40000).max(rms(60000, 90000));
        assert!(hisses < 0.002, "still hisses at {hisses} of 0.0098");
        assert!((49000..52000).all(|i| (t[i][0] - burst(i)).abs() < 0.08), "moved or bent");
    }

    #[test]
    fn copies_take_over_and_change() {
        let text = "src a a\none x loud -20 lp 3000\n  a 0 1\nlike y x loud -30 soft 0.02";
        let (_, sounds) = parse(text).unwrap();
        assert_eq!((sounds[1].name.as_str(), sounds[1].takes.len(), sounds[1].opts["loud"], sounds[1].opts["lp"]), ("y", 1, -30.0, 3000.0));
        assert!(parse("like y x").is_err());
    }

    #[test]
    fn one_shots_are_level_and_closed() {
        let text = "src a a\none x loud -20\n  a 0 1 pitch 0.8";
        let (_, sounds) = parse(text).unwrap();
        let sources = HashMap::from([(source_id(&sounds[0].takes[0][0]), tone(3.0))]);
        let t = finish(&sounds[0], one(&sounds[0], &sounds[0].takes[0], &sources));
        assert!((loudness(&t, frames(0.1)) + 20.0).abs() < 0.5);
        assert!(t[0][0].abs() < 1e-3 && t[t.len() - 1][0].abs() < 1e-3);
    }
}
