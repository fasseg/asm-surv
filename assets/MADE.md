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
