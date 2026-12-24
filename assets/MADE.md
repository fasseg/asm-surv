# Made models

Models made for this game with localpipe, an image and 3D model generator that runs on a graphics
card of one's own (TRELLIS.2 or Pixal3D for the shape, Z-Image and others for the picture it starts
from). Nothing in the set comes from a third party; `note` in each file says what was asked for.

The set is **not part of the repository** and `fetch.sh` does not know it. It lies in
`assets/download/made/<group>/<id>.glb`. A model in `tools/assets/src/models/` asks `made("<id>")`
and builds its old, hand-built shape where the file is missing, so the game builds without the set.
`ASSETS_NO_MADE=1` in the environment of the asset tool does the same, to compare old and new.

One GLB per model: one mesh at its real size in metres, colour and relief as JPEG, occlusion with
roughness and metal at half that size. `ingest` also dulls the surfaces: what the generator makes
shines like new. The name of the file is the id that model code gives to `scan`, `scan_fit`,
`scan_in` or `hold`, as for a Poly Haven scan.

To add one:

1. Make it in localpipe, look at it from all sides, then `prepare_model` with its real size,
   `levels` 1, no collision, pivot `center` and about 1.5 times the triangles the game will show.
2. Copy the prepared GLB to this computer and run
   `cargo run --release --manifest-path tools/assets/Cargo.toml -- ingest <file.glb> <group> <id> [side] [note]`.
   Side in pixels: 512 for what lies in a hand's palm, 1024 for what is held, 2048 for what one stands in front of.
3. Use the id in `tools/assets/src/models/`, in the place and size of what it replaces, in a match
   arm of its own before the old one: `"x" if made("x") => ...`. Boxes in `common/data/models.def`,
   grips and muzzles stay where they were.
4. Look at it: `assets preview <model> out.pak`, then `engine/build/bin/demo --scene out.pak --shot out.ppm --headless`.

Colours often come out of the generator darker than its picture. Settings after the note correct that:
`ingest <file.glb> <group> <id> 1024 "<note>" gain=1.7,1.6,1.5 gamma=0.9 mono quality=85`, each of them optional.
`gain` multiplies red, green and blue in linear light (what gets near white is held back, so nothing burns out),
`gamma` is the power linear light is raised to before that (below 1 lifts the dark parts), `mono` makes the colour
map grey first, so that `gain` alone gives the tint, and `quality` is the highest JPEG quality (colour has 90 and
relief 92 without it), for a file that gets too large. The file keeps them as `settings` next to its `note` in
`asset.extras`. Always start from the file localpipe prepared, never from one in the set: a second `ingest` would
dull the surfaces twice.

## Made surfaces

The pieces players build their bases from get their flat sides from tiling materials of localpipe
(`make_material`): colour, relief and occlusion with roughness and metal, three JPEGs per surface in
`assets/download/made/surfaces/<name>.{diff,nor,arm}.jpg`, with what was asked for in `<name>.txt`.
`tools/assets/src/surface.rs` reads them (texture keys `surf:<name>:<diff|nor|arm>`), and
`tools/assets/src/models/kit.rs` builds a tier from them: boards, planks and shingles are the surface, posts,
plates, frames, sills and rails are modelled around it. A tier whose surfaces are missing is built by
`structures.rs` as before, and so is everything with `ASSETS_NO_MADE=1`.

What has to hold for every tier:

- A whole tier shares its surfaces (the wood tier has five), no piece has a picture of its own.
- One repeat covers one module of 3 m and uvs come from the place in the piece, so a surface runs on from a
  piece to its neighbour and from a storey to the next. A roof's rows repeat once along its 4.24 m of slope.
- Sizes, origins, openings and collision boxes are those of the old pieces (`common/data/models.def`).
- Every wall ends in half a post: two of them cover the joint, whichever way round the neighbour stands.

To add one:

1. `make_material` with `size_metres` 3 and `resolution` `2k` (timber for beams: 1 m and `1k`). Say what the
   surface is made of, how many boards or rows there are across, "seen straight on" and "flat even light".
2. localpipe returns only the colour map's path. `make_building_pieces` with `walls` (and `floors`) set to the
   ids of one or two materials, `pieces: ["wall", "floor"]`, returns a sample GLB that carries all their maps.
   Copy that one file.
3. `assets ingest-surface <sample.glb> <_wall|_floor> <name> [side 2048] [note] [turn] [rough=P] [gain=R,G,B] [gamma=G]`.
   `turn` turns the picture a quarter: timber for `plank` needs its grain from top to bottom.
4. Look at it: `assets preview wall_wood ... out.pak`, and `assets base wood out.pak [--yaw=D] [--tilt=D] [--inside]`
   for a small house, a deck with stairs and a fence put together on the grid, both for the engine's demo.

## Made bodies

People can be made, too: a whole figure as one mesh, on one of our skeletons, so that every clip of that
skeleton plays on it (`tools/assets/src/body.rs`). The mutant is the first.

1. Picture with `kind: character`: the whole figure upright, arms straight and well away from the body, legs
   apart, fingers spread, nothing in the hands, no cloak. Then `make_3d_model`, `prepare_model` with the height
   of our `Human` (`measure: height`, pivot `bottom`), then `add_skeleton`.
2. `assets ingest-body <the file of add_skeleton> chars <id> 2048 "<note>"`. It keeps the mesh as `ingest`
   does, and the places of localpipe's 23 joints as empty nodes `joint:<name>`. Its weights are not kept.
3. `body::bound("<id>", &human, Moves { .. })` gives the skinned mesh in our rest pose and its material:
   - each of our bones carries its stretch of the made body to where that bone rests: hip, knee, ankle,
     shoulder, elbow, wrist, neck and head joint of the made body land on ours, limbs get longer or shorter
     for it, the foot is laid on the ground;
   - every vertex then takes the weights our own skin has at that place, smoothed along the made mesh.
   So the body is made upright and follows whatever stoop the clips have.

What does not move as on our own bodies:
- **Fingers.** localpipe's skeleton ends at the wrist. With `fingers: false` a hand keeps the shape it was made
  in, on the hand bone. `fingers: true` takes the weights of our fingers nearby, which tears made fingers that
  do not lie where ours do: do not use it before fingers are found in the made mesh.
- **Face.** A made face is one skin with the eyes and teeth painted on. Lids, eyes and brows go with the head.
  `jaw: true` lets the chin follow the jaw bone: the painted mouth stretches, nothing opens.

So what has to move stays our own, and the made body ends there (`body::Seam`, `body::handless`,
`body::headless`). One cut does both: the triangles beyond a plane that hang on the bones of that part go, and
the hole is closed with a fan that takes the picture and the bones of its rim. Our part starts `body::LAP`
(3 cm) before the plane, inside the made sleeve or collar.
- **Hands**, for everyone who holds something: the plane lies 2 cm above the wrist joint, across the forearm.
  Our hand goes on in whole gloves (`mitts` in `models/dress.rs`); grip bone and finger poses are untouched.
- **Head**, for the players, who talk, blink and look: the plane lies half way between our neck and head
  joint, across the neck bone. Our head is `Human::part("body", ..)` with the faces of the head and neck bones
  down to 3 cm below the plane, with its own skin, eyes, lids, brows, teeth and hair as today. What has to
  match: the made body is stretched so that its neck and head joint lie on ours, so the place is right by
  itself; the made neck at the plane must be as wide as ours or wider (ours then disappears in it), which a
  collar, scarf or roll neck in the picture secures, and it also hides that the made closing fan is flat; the
  made body should show no skin of its own, or its tone will not follow the tone of our head and hands. The
  made head above the plane is thrown away, so the picture may show any head.

How a cut decides what goes: at a wrist all that lies beyond the plane within 10 cm of the forearm's line,
whatever bones it hangs on (a hand made low beside the thigh takes the thigh's weights); at the neck what hangs
on the head's bones and is of one piece with something the line through neck and head meets (a tank behind the
shoulder hangs on those bones too, and stays). The body is thinned out before it is cut, never after: thinning
tears the rim and its closing. The closing lies 3 cm behind the rim, so one looks into a sleeve.

A body's file may weigh 4 MB; `char_scavenger_heavy` is allowed 4.5 MB (its pictures, not its triangles).

### The players' bodies

`char_man` and `char_woman` in `made/chars` are the players' bodies, one per sex for all faces, skins and
shirt colours: a figure in a light grey roll-neck shirt with long sleeves, trousers and boots, no skin showing
but head and hands. `body::clothes` binds it to the man's or the woman's skeleton, cuts head and hands off and
splits it by its clothes along edges of its mesh. His has 8,800 triangles in all and hers 10,900, so that the
whole player model stays within 24,000 with the head's 12,000 and the beard of one of his faces:

- **shirt**: sleeves and trunk down to the belt. It is the part `0_shirt` of `char_{man|woman}_<face>_<skin>`,
  with the body's own picture; the game darkens it with the look's shirt colour, so the picture's shirt has to
  be light and grey (a test checks it).
- **boots**: the part `shoes_made`, in the place of `shoes_1`: the game leaves it out under worn footwear.
- **trousers** with the belt: the model `wear_jeans` / `wear_jeans_w`, which the game draws as long as nothing
  else covers the legs.

Sleeves are shirt, thighs trousers and feet boots by the bones they hang on. Between them the picture decides:
below the middle of the trunk and on the shins a triangle is what its colour is nearer to. So the three have to
differ clearly in the picture (light grey, khaki, black). Each piece has a strip under its lower rim, inside
the piece below, against cracks in the far levels of detail.

Head and hands are ours as on the old body (`Outfit::ends`): the head part of the face work with its 12,000
triangles, ended straight 3 cm inside the collar, and of the skin the hands from 3 cm before the wrist seams on.
Head and skin share no rim here, so the test `heads_end_at_the_neck_seam` asks instead that the head goes on
into the collar all around. Without the two files, or with `ASSETS_NO_MADE=1`, the old body with its MakeHuman
shirt, jeans and shoes is built.

The players' seams are cut more exactly than the enemies' (`Reach::exact`, the enemies' are as they were):

- Triangles across a seam are divided along its plane and not taken whole: collar and cuffs end straight
  however large the triangles are.
- Before the collar or cuff is widened for our part, it gets a ring of points at the seam and one 3 cm before
  it, where our part begins. Without them a collar of large triangles has no point to move and our neck comes
  through. The collar keeps 4 mm off our neck, the cuffs 1.5 mm off our wrists.
- Made skin left before a seam (a neck inside a wide collar, a chin grown into the collar's front) would show
  in the picture's tone beside our three tones: such triangles, by their colour (red more than 0.12 over blue),
  get a small plain piece of the collar's picture instead (`cover` in `body::clothes`).
