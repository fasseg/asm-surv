//! The players' heads. The skin above the neck seam is a part of its own with its own texture, in which the
//! face has most of the room, see `Human::head`. The head stays ours on whatever body: its bones move the
//! jaw, the eyes, the lids and the brows.

use std::sync::OnceLock;

use cooker::pak::FLAG_SKIN;
use cooker::scene::Image;
use glam::{Vec2, Vec3};

use crate::mats::{Mat, MatId};
use crate::mb::MeshData;
use crate::models::chars::CAST;
use crate::models::dress;
use crate::sculpt::{Painted, Point, Texel, paint};

const SIZE: u32 = 2048;

/// A head's mesh and where each vertex lies in MakeHuman's layout.
struct Piece {
    mesh: MeshData,
    theirs: Vec<Vec3>,
}

/// His and hers: the texture is the same for all faces of a sex, as their uvs are.
static PIECES: [OnceLock<Piece>; 2] = [OnceLock::new(), OnceLock::new()];
/// By sex and tone.
static PAINTED: [OnceLock<Painted>; 6] = [const { OnceLock::new() }; 6];

fn who(woman: bool) -> &'static str {
    if woman { "woman" } else { "man" }
}

fn piece(woman: bool) -> &'static Piece {
    PIECES[usize::from(woman)].get_or_init(|| {
        let (mesh, theirs) = if woman { CAST.woman().head() } else { CAST.survivor.head() };
        Piece { mesh, theirs: theirs.into_iter().map(|uv: Vec2| uv.extend(0.0)).collect() }
    })
}

/// Skin of a player's head. Relief and shine are the same for all tones.
pub fn material(woman: bool, tone: usize) -> MatId {
    let key = |tone: usize, map: &str| Some(format!("body:head_{}_{tone}:{map}", who(woman)));
    Mat::register(Mat {
        name: format!("skin_head_{}_{tone}", who(woman)),
        base: key(tone, "base"),
        mr: key(1, "mr"),
        normal: key(1, "nor"),
        metallic: 0.0,
        rough: 1.0,
        plant: FLAG_SKIN,
        ..Mat::default()
    })
}

/// `head_man_0` to `head_woman_2`
pub fn baked(name: &str, map: &str) -> Option<Image> {
    let (sex, tone) = name.strip_prefix("head_")?.split_once('_')?;
    let (woman, tone) = (sex == "woman", tone.parse::<usize>().ok().filter(|t| *t < 3)?);
    let p = PAINTED[usize::from(woman) * 3 + tone].get_or_init(|| {
        let piece = piece(woman);
        paint(&piece.mesh, &piece.theirs, SIZE, &|at| skin(woman, tone, at))
    });
    Some(match map {
        "nor" => p.normal.clone(),
        "mr" => p.mr.clone(),
        _ => p.base.clone(),
    })
}

fn skin(woman: bool, tone: usize, at: &Point) -> Texel {
    // The body's painter gives the tone, so that head and neck match the body and the arms
    dress::texel(&format!("skin_{}_{tone}", who(woman)), &Point { pos: at.pos, nrm: at.nrm, flow: Vec3::ZERO, uv: at.flow.truncate() })
}
