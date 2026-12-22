//! Offline asset cooker: glTF or a built-in procedural scene to .pak.

mod check;
mod cook;
mod error;
mod geometry;
mod import;
mod math;
mod mesh;
mod pak;
mod procedural;
mod scene;
mod texture;

use std::path::Path;
use std::process::ExitCode;
use std::time::Instant;

use error::{Context, Error, Result};
use scene::Scene;

const USAGE: &str = "usage: cooker <input.gltf|.glb> <output.pak>
       cooker --procedural <output.pak>
       cooker --check <file.pak>";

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
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    let [first, second] = args.as_slice() else {
        return Err(Error::new(USAGE));
    };
    match first.to_str() {
        Some("--check") => {
            let path = Path::new(second);
            let bytes = std::fs::read(path).context(path.display())?;
            println!("{}: {}", path.display(), check::check(&bytes).context(path.display())?);
            Ok(())
        }
        Some("--procedural") => write(&procedural::scene(), Path::new(second)),
        Some(option) if option.starts_with('-') => Err(Error::new(USAGE)),
        _ => {
            let input = Path::new(first);
            write(&import::load(input).context(input.display())?, Path::new(second))
        }
    }
}

fn write(scene: &Scene, output: &Path) -> Result<()> {
    let start = Instant::now();
    let bytes = cook::cook(scene)?.to_bytes();
    let summary = check::check(&bytes).context("internal error, cooked pak is invalid")?;
    std::fs::write(output, &bytes).context(output.display())?;
    println!("{}: {summary}, cooked in {:.2?}", output.display(), start.elapsed());
    Ok(())
}
