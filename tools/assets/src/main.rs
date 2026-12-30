//! Builds the game pak from procedural models and CC0 sources, see assets/FORMAT.md.

mod bake;
mod beast;
mod biped;
mod blob;
mod body;
mod defs;
mod face;
mod flora;
mod font;
mod fur;
mod human;
mod icon;
mod made;
mod mats;
mod mb;
mod models;
mod moves;
mod noise;
mod pack;
mod preview;
mod quad;
mod retarget;
mod rig;
mod scan;
mod sculpt;
mod sounds;
mod strand;
mod surface;
mod tex;
mod texgen;
mod tuft;
mod worn;
#[cfg(test)]
mod tests;

use std::path::{Path, PathBuf};
use std::process::ExitCode;
use std::time::Instant;

pub use cooker::error::{Error, Result};

const USAGE: &str = "usage: assets build <out.pak> [name prefix...]
       assets preview <model|prefix*|model@clip:seconds/bone=pitch,yaw,roll>... <out.pak>
               [--yaw DEGREES] [--tilt DEGREES] [--real] [--origin] [--close BONE[:RADIUS]]
       assets texture <key|icons0|icons1|font_ui|font_mono> <out.ppm>
       assets sounds <out dir> [name prefix...]
       assets clips [<file.glb> [clip]]
       assets stats
       assets caves <boxes|shapes|map>
       assets ingest <from.glb> <group> <id> [side 1024] [note] [gain=R,G,B] [gamma=G] [mono] [quality=1..100]
       assets ingest-body <from.glb with a skeleton> <group> <id> [side 2048] [note]
       assets ingest-animal <from.glb with skeleton and movements> <id> [side 2048] [note] [gain=R,G,B] [gamma=G] [mono] [quality=1..100]
       assets animals
       assets ingest-surface <from.glb> <end of the material's name> <name> [side 2048] [note] [turn] [rough=P] [heal=TO,FROM,WIDTH] [gain=R,G,B] [gamma=G] [quality=1..100]
       assets base <wood|scrap|concrete|composite> <out.pak> [--yaw=DEGREES] [--tilt=DEGREES] [--inside] [--room=floor|roof] [--row=PIECE] [--stairs] [--zoom=1.42]";

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("error: {e}");
            ExitCode::FAILURE
        }
    }
}

fn run() -> Result<()> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let args: Vec<&str> = args.iter().map(String::as_str).collect();
    // Works from the source tree the tool was built in, or any directory that looks like it.
    if Path::new("common/data/models.def").exists() {
        tex::set_root(PathBuf::from("."));
    }
    let start = Instant::now();
    match args.as_slice() {
        // With names only those models: such a pak starts the game to look at them, much is missing
        ["build", out, only @ ..] => {
            init()?;
            let mut defs = defs::load()?;
            defs.retain(|d| only.is_empty() || only.iter().any(|o| d.name.starts_with(o)));
            let set = models::build_all(&defs.iter().map(|d| d.name.as_str()).collect::<Vec<_>>());
            defs::check_bounds(&defs, &set.models).iter().for_each(|w| eprintln!("warning: {w}"));
            println!("models built in {:.1?}", start.elapsed());
            write(Path::new(out), &pack::game(&set)?)?;
            println!("done in {:.1?}", start.elapsed());
            Ok(())
        }
        ["sounds", out, only @ ..] => sounds::build(Path::new(out), only),
        // The rig and the clips of a foreign animation file
        ["clips"] => {
            init()?;
            print!("{}", moves::describe());
            Ok(())
        }
        ["clips", file] => {
            print!("{}", retarget::Source::load(Path::new(file))?.describe());
            Ok(())
        }
        ["clips", file, clip] => {
            print!("{}", retarget::Source::load(Path::new(file))?.trace(clip)?);
            Ok(())
        }
        ["preview", rest @ .., _] if !rest.is_empty() => {
            init()?;
            let (out, bytes) = preview::build(&args[1..])?;
            write(Path::new(&out), &bytes)
        }
        ["texture", key, out] => {
            init()?;
            let image = if let Some(page) = key.strip_prefix("icons") {
                let defs = defs::load()?;
                pack::icon_sheet(&models::build_all(&defs.iter().map(|d| d.name.as_str()).collect::<Vec<_>>()), page.parse().unwrap_or(0))?
            } else if let Some(font) = font::atlases().into_iter().find(|a| *key == format!("font_{}", a.name)) {
                font.image
            } else {
                tex::load(key)?
            };
            let mut ppm = format!("P6\n{} {}\n255\n", image.width, image.height).into_bytes();
            for p in image.pixels.as_chunks::<4>().0 {
                // Transparency shows as magenta, icons lie on a slot.
                let a = u32::from(p[3]);
                let over = |v: u8, b: u32| ((u32::from(v) * a + b * (255 - a)) / 255) as u8;
                let [r, g, b] = if key.starts_with("icons") { [38, 41, 44] } else { [200, 0, 200] };
                ppm.extend([over(p[0], r), over(p[1], g), over(p[2], b)]);
            }
            write(Path::new(out), &ppm)
        }
        // A model from localpipe becomes assets/download/made/<group>/<id>.glb
        ["ingest", from, group, id, rest @ ..] => {
            let side = rest.first().map_or(Ok(1024), |s| s.parse()).map_err(|_| Error::new(USAGE))?;
            made::ingest(Path::new(from), group, id, side, rest.get(1).copied().unwrap_or(""), rest.get(2..).unwrap_or_default())
        }
        // The same for a body with a skeleton, whose joints are kept
        ["ingest-body", from, group, id, rest @ ..] if rest.len() <= 2 => {
            let side = rest.first().map_or(Ok(2048), |s| s.parse()).map_err(|_| Error::new(USAGE))?;
            made::ingest_body(Path::new(from), group, id, side, rest.get(1).copied().unwrap_or(""))
        }
        // An animal with its skeleton and movements becomes assets/download/made/animals/<id>.glb
        ["ingest-animal", from, id, rest @ ..] => {
            let side = rest.first().map_or(Ok(2048), |s| s.parse()).map_err(|_| Error::new(USAGE))?;
            made::ingest_animal(Path::new(from), id, side, rest.get(1).copied().unwrap_or(""), rest.get(2..).unwrap_or_default())
        }
        // Clips of the made animals: length, measured stride, how they stand on the ground
        ["animals"] => {
            scan::init()?;
            print!("{}", beast::describe());
            Ok(())
        }
        // A material of localpipe becomes assets/download/made/surfaces/<name>.{diff,nor,arm}.jpg
        ["ingest-surface", from, material, name, rest @ ..] => {
            let side = rest.first().map_or(Ok(2048), |s| s.parse()).map_err(|_| Error::new(USAGE))?;
            surface::ingest(Path::new(from), material, name, side, rest.get(1).copied().unwrap_or(""), rest.get(2..).unwrap_or_default())
        }
        // Pieces of one tier put together on the grid, for the engine demo's camera
        ["base", tier, out, rest @ ..] if rest.iter().all(|a| a.starts_with("--")) => {
            init()?;
            write(Path::new(out), &models::kit::base(tier, rest)?)
        }
        // Boxes and shapes of the caves as the game's files have them, or how one looks from above
        ["caves", "boxes"] => {
            print!("{}", models::cave_plan::print_boxes());
            Ok(())
        }
        ["caves", "shapes"] => {
            print!("{}", models::cave_plan::print_shapes());
            Ok(())
        }
        ["caves", "map"] => {
            models::cave_plan::CAVES.iter().for_each(|d| print!("{}", models::cave_plan::map(d)));
            Ok(())
        }
        ["stats"] => {
            init()?;
            let defs = defs::load()?;
            let set = models::build_all(&defs.iter().map(|d| d.name.as_str()).collect::<Vec<_>>());
            for m in &set.models {
                let (lo, hi) = m.bounds();
                println!("{:24} {:6} tris {:2} parts  {lo:.2} .. {hi:.2}", m.name, m.triangles(), m.parts.len());
            }
            for (bytes, key) in pack::texture_list(&set)? {
                println!("{:7.2} MiB  {key}", bytes as f64 / 1048576.0);
            }
            Ok(())
        }
        _ => Err(Error::new(USAGE)),
    }
}

fn init() -> Result<()> {
    font::init()?;
    human::init()?;
    scan::init()?;
    flora::init()?;
    tuft::init()
}

fn write(path: &Path, bytes: &[u8]) -> Result<()> {
    let fail = |e: std::io::Error| Error::new(format!("{}: {e}", path.display()));
    if let Some(dir) = path.parent() {
        std::fs::create_dir_all(dir).map_err(fail)?;
    }
    // The game may have the old file mapped, so replace it instead of writing into it.
    let part = path.with_extension("part");
    std::fs::write(&part, bytes).map_err(fail)?;
    std::fs::rename(&part, path).map_err(fail)?;
    println!("{}: {:.1} MiB", path.display(), bytes.len() as f64 / 1048576.0);
    Ok(())
}
