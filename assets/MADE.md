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

- A whole tier shares its surfaces (wood and scrap have five each, concrete four, composite three), no piece has a
  picture of its own. Wood is built in `kit.rs`, the others in `kit/<tier>.rs`. Scrap: the pictures are flat, the
  ribs of the sheets are modelled. Concrete: a wall is six lifts, each a little proud of the next, a bar of the frame
  is a box from which `Chip`s are missing; there the band of bare gravel of the frame's picture shows. Composite:
  every panel is modelled and shows another place of one picture.
- The baking of dirt adds triangles to every surface with dirt colours. `surface::bare` makes one without, for
  undersides.
- One repeat covers one module of 3 m. Flat faces take their uvs from the place in the piece, so a surface runs on
  from a piece to its neighbour and from a storey to the next. A roof's rows repeat once along its 4.24 m of slope.
- Boards are cut out of a picture one by one (`Boards` in `kit.rs`; `surface::gaps` finds its dark lines): every
  board of a wall or floor is another one, in one of a few tints. Boards run from left to right in the picture.
  What runs on across neighbours then are the heights of the rows; the joint itself lies under the posts.
- Sizes, origins, openings and collision boxes are those of the old pieces (`common/data/models.def`).
- Every wall ends in half a post: two of them cover the joint, whichever way round the neighbour stands.

To add one:

1. `make_material` with `size_metres` 3 and `resolution` `2k` (timber for beams: 1 m and `1k`). Say what the
   surface is made of, how many boards or rows there are across, "seen straight on" and "flat even light".
2. localpipe returns only the colour map's path. `make_building_pieces` with `walls` (and `floors`) set to the
   ids of one or two materials, `pieces: ["wall", "floor"]`, returns a sample GLB that carries all their maps.
   Copy that one file.
3. `assets ingest-surface <sample.glb> <_wall|_floor> <name> [side 2048] [note] [turn] [rough=P] [fade=P] [metal=P]
   [cap=P] [gain=R,G,B] [gamma=G]`. `cap` below 1 darkens glaring spots, `fade` below 1 takes colour out (rust
   comes back very orange), `metal` below 1 keeps old steel from going black in the shade, `turn` turns the picture
   a quarter: timber for `plank` needs its grain from top to bottom, `heal=TO,FROM,WIDTH` lays one upright strip of
   the picture over another (shares of its width): a strong streak comes back in every copy of a piece.
4. Look at it: `assets preview wall_wood ... out.pak`, and `assets base wood out.pak [--yaw=D] [--tilt=D] [--inside]`
   for a small house, a deck with stairs and a fence put together on the grid, both for the engine's demo.
   `--row=wall` shows five copies side by side: what stands out in each of them is a rhythm. `--stairs` shows a
   flight between two floors.

### The town

The buildings and ruins of the world share five surfaces: `town_plaster` (render outside), `town_paint` (peeling
paint inside, and ceilings), `town_concrete`, `town_floor` (cement floors) and `town_tiles`. Their shapes are built
by `buildings.rs` and `ruins.rs` as ever; `tools/assets/src/models/town.rs` then exchanges the materials of the
finished model by name and scales the uvs. Shades (warm or green paint, dark or mossy concrete) are tints of one
picture. Each surface that is missing leaves its old material in place. A test compares both looks: same bounds, same
triangles, no more draws.

- `make_material` from words alone comes out far too clean. What worked: `make_pictures`, then `edit_picture`
  ("thirty years older", with the damage named and counted), then `make_material` with that `picture`.
- `keep_photo` paints a frame of other stuff along the edges of such a picture. Leave it off.
- The pictures of walls have rain streaks at the top and dirt at the foot, so one repeat is as high as a storey.
- To try a surface without touching the shared folder, run the tool in a directory of links that has its own
  `assets/download/made/surfaces`.

## Made animals

`made/animals/char_wolf.glb`, `char_boar.glb`, `char_deer.glb` and `char_bear.glb` are whole animals of localpipe:
one mesh, its skeleton of 29 joints with weights, and its movements (`tools/assets/src/beast.rs`). Unlike a made body
such an animal brings its own bones and clips. Each file stands for itself: without it the animal is sculpted and moved
by `models/animals.rs` and `quad.rs` as before, and so are all with `ASSETS_NO_MADE=1`. The crawler has six legs and is
always the sculpted one.

1. `kind: animal` in localpipe, standing still, all four legs visible and apart. Export it as one GLB for Blender with
   the movements `idle walk gallop walk_like_horse gallop_like_horse bite headbutt hit_left head_low die`, about 12,000
   triangles (bear 14,000), level of detail 0 only.
2. `assets ingest-animal <export.glb> <id> [side 2048] [note] [gain=R,G,B] [gamma=G] [mono] [quality=1..100]`. It keeps
   the mesh as `ingest` does, the weights in bytes, the joints as they are and every movement at 30 frames a second.
   The mesh has to stand in the skeleton's rest pose. The file is 4 to 7.5 MB with 15 movements, most of it pictures.
3. `assets animals` prints for each clip its movement, its length, its stride and what was changed.

What `beast.rs` makes of it:

- **Place and size**: nose towards -z by the line from hips to shoulders, the middle between them where the sculpted
  one has it, as high as that one (the deer by its back, for its antlers). `KINDS` has these numbers, the speeds of
  `creatures.def` and which movement becomes which clip; the first one that the file has is taken, with a note if it is
  not the first choice.
- **Bones** have our names (`hips spine chest withers neck head front_upper_l ...`) and rest unturned, so a turn of the
  neck is a turn about the axes of the model as in our own rigs. `root` is up at the hips. There is no jaw and there are no ears.
- **Steps**: a planted paw of the file goes back too slowly for the game. Its speed is measured in the middle of its
  stay on the ground, and the cycle is played as much faster as `speed` and `run_speed` need. Where that gave more than
  5 cycles a second, only the part of the gallop with a paw on the ground is played so fast, and the leap between is
  drawn out to 45 % of the cycle. Walk and run begin with the left hind paw, the game blends them.
- **Attack**: the head is at its goal after 0.3 s, when the game lands the blow, and the clip is over after 1 s. Wolf
  and boar jump up around their hind paws besides: the game shows a low animal with its jaws at the player's face. The bear
  rears up on its hind paws the same way (`leap` 1.6 m: 39 degrees) and stays on the ground.
- **Threat** is the middle of `head_low`, without the way down and up.
- **Head**: localpipe can put the head joint beside the skull (deer: half a metre, bear: 24 cm). More than 15 cm off, it
  is moved to where the skin of head and neck meet. `skull` in `KINDS` draws the line between the two by hand where the
  weights do not follow the skull (deer), and `straight` turns back a head that was made turned aside (deer).
- **The bear** is made with `model: pixal3d` from a picture recoloured to an even dark brown with `edit_picture`.
  TRELLIS.2 put a second pair of ears with dark holes on its shoulder hump, and a pale stripe in the picture becomes a
  pale band over neck and shoulders in the model.
- **Dead**: the movement `die` lies up to 17 cm in the ground. The trunk is laid on it, then neck, tail and legs are
  turned up until nothing is under it.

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
splits it by its clothes along edges of its mesh. His has 8,250 triangles in all and hers 10,450, so that the
whole player model stays within 24,000 with the head's 12,000, the beard of one of his faces and our own shins:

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

### What is worn on the players' bodies

The worn pieces (`models/wear.rs`) are still built in code, as shells over our own skin. On a made body they
are fitted to its clothes by three rules, and nothing else knows of it:

- **A piece lies on the made clothes that the game draws under it** (`lies_on`): vest, coat, plates, gloves,
  leg armour, packs and all else on shirt, trousers and boots; worn trousers on the boots, and they go on up
  into the made shirt, which ends at the belt of the made trousers; worn boots on the made boots, so that they
  are wider than worn trouser legs, and sealed boots on the made trousers too. Where the old code asked how high the old shirt and jeans stand above the skin
  (`below`, `reach`, `torso_z`), it now gets the made clothes, as points 12 mm apart. So every shell keeps its
  own distance and its folds, 3 to 18 mm above the made cloth, and pouches, buttons, buckles and packs sit on
  it. What comes in place of made clothes (hazmat, exosuit, boots, sandals) lies on none of them and is built as
  on the old body: the game does not draw shirt, trousers or boots under it.
- **Hers are his, moved over** (`for_her`), as before; then every point is put as high above her made clothes
  as it was above his (`as_high`), hard parts as a whole. The bolts of the gauntlets go where the guard beside them
  went (`carried_along`); the glove's cuff, which his guard covers, is left out.
- **Our own shins** (`SHIN` in `models/chars.rs`) are part of the player's skin, from 12 to 37 cm above the
  ground, 6 mm inside the made boots and trouser legs, seen from the middle of the made leg at each height (it
  does not hang around our bone everywhere). The shin has few, long triangles and a made trouser leg is gathered
  into its boot: the places between its points are pulled inside the trouser leg too, or a wedge of skin stands
  in front of the cloth. Worn footwear comes in place of the made boots; where it is lower than they were
  (sandals), the shin shows and not a hole.
- **Worn trousers** have their belt right under the made shirt's hem, where the made belt was, and what of them
  is higher than that hem is laid 4 mm under the made shirt (`tucked_in`): the made shirt is not as wide as our
  skin everywhere. Their knee patches are of a cloth near their own tone (grey canvas, linen, brown leather on
  hide): under a coat's hem only the patches show, and a dark one read as a hole, one of tan leather as skin.
- `as_high` leaves alone what lies beside a rim of her clothes and not over them: a glove before a cuff went
  into her hand by the length his hand is longer.

Made masks, helmets and packs (group `gear`) are hard, hang on one bone and are placed in `made_piece`; only their
straps are hand-built and follow the body. What had to be known for three of them:

- `wear_gasmask_two` is the gas mask with a filter at each cheek, as the hand-built one has. It is worn in place of
  `wear_gasmask` when it is there, but `wear_gasmask` has to be there too: that file says the piece is a made one.
  The two sit differently on the face. Filters with grooved faces became tangles; with plain discs they stay round.
- `wear_backpack_small-basket`: ask for broad flat strips pressed edge to edge, and for the broad side facing the
  camera. An open weave is a torn mesh. Its colour came out orange, hence its `gain`.
- `wear_jetpack_frame` (the servo carry frame) is a flat motor unit in a steel tube. Its two orange cylinders are
  open towards the back in the file, so a hand-built one stands in each.

The exosuit hides the made boots as the hazmat suit does (`shod` in `leave_out`, human.c): both have boots of
their own. `assets preview` leaves out the same parts as the game when a figure wears something.

The made picture is a patchwork in which shirt lies beside trousers and skin. A thinned out triangle with its
corners in two patches showed what lies between them, as a white speck on trousers or a speck of skin on a
sleeve: `body::clothes` gives such a triangle one plain place of its own cloth. It looks at the whole triangle,
edges too (two places of 28 that are not its cloth are enough), and takes the new place from its inside, where
it is most like the cloth, or else the cloth's most usual place. On the legs "not its cloth" is all that is far
lighter than the trousers and grey: the shirt beside them in the picture, and the white threads painted on torn
knees, which were white specks from a few steps away (the torn knees are still there as shape).

Trousers may sit high: the picture decides between shirt and trousers up to 6 cm above the middle of the trunk
(`spine_b`). Below that limit her belt and a hand of her trousers were shirt at her back and right hip, in the
shirt's tint and left standing over worn trousers.

### Worn pieces cut out of a made figure: the coat

A worn piece can be made, too: not as a thing of its own, but as a figure like the players' bodies that wears it
over their clothes. `made/clothes/wear_coat.glb` and `wear_coat_w.glb` are such figures (a man and a woman in a
belted dust coat down to the knees), brought in with `ingest-body` like a body. `body::worn` cuts the piece
out of the figure and `made_coat` in `models/wear.rs` puts it on the player:

- **Only what one sees from outside** (`body::outside`): the figure is a skin with an inside, legs under the skirt,
  dark inner sides of collar and flaps, walls of folds. It is looked at from 96 sides at full detail, before it is
  thinned out, as it was made (arms spread); below the hips not from below.
- **Bound as a whole** (`body::bind` with `hangs`): through a coat localpipe guesses the joints of trunk and legs
  (her hips 17 cm too low). They are taken from the made body under it, and the coat goes from hem to neck in one
  piece (a stretch below the hips, one above, a lean, a widening to our shoulders); only the sleeves are laid along
  our arms. Bound bone by bone, cloth that stands a hand off the bones comes out in steps.
- **Cut**: head off at the neck seam, each sleeve where its cloth ends (the shirt's cuff comes out of it), a straight
  hem at the knee joints, the figure's own roll-neck inside the collar by its colour (light and grey), no scraps;
  cuffs and hem are turned in.
- **Fitted**: skirt and trunk are widened as a whole to 1 cm above the made clothes (`widened`), the rest is lifted
  along the cloth (`lifted`). Triangles that show their back afterwards, or did before (under the arms, where
  sleeve and trunk are bound apart), are turned to the outside: through them one saw the shirt as light or dark
  patches.
- **The skirt** is cut open in front and hangs on the four panels' bones of the hand-built coat (skeletons `coat`,
  `coat_woman`), which the game swings with the thighs.
- **One-sided cloth with a lining**: the material is never `double`. The engine casts the shadow of a model from a
  coarser level than it draws, with both sides of a double-sided material in it: such cloth lies in its own shadow
  in patches. The skirt gets a lining of its own triangles, 4 mm inside, from the hem up.
- At most 5,900 triangles with the lining (three quarters are asked for the outside; his has 5,036 with 905 of
  lining, hers 5,575 with 1,280), one draw, less than the hand-built coat's 6,118.

Its looks are explicit in `DYED` in `models/wear.rs`: `wear_coat-rain` and `wear_coat-parka` are the made coat
with its picture in grey times a colour (rain half as rough and with half the relief, like oilcloth);
`wear_coat-fur` is a coat of its own (below) or, without its file, the hand-built coat in fur. The made coat's
material is named `scan_…`, which the baker of worn things leaves alone, so the hand-built looks keep their baked
picture. Without the files, or with `ASSETS_NO_MADE=1`, all four are the hand-built coat.

**The fur coat** has figures of its own, `wear_coat-fur.glb` and `wear_coat-fur_w.glb` in `made/clothes/`
(`made_fur` in `models/wear/coat.rs`, whose list `MADE` names the looks that can have one). It is bound, fitted and
hung as the dust coat is (`hung_coat`). What differs:

- **The hem is found by shape**, in 24 directions around the hips: where the figure is suddenly less wide. Colour
  does not tell, his dark fur is like his trousers in the shade. The skirt is then stretched in each direction until
  it ends at one height (`Figure::moved`), and cut 1.8 cm above that: the seam along the hem stays level and the
  lumps of hers are gone. Both end 12 to 16 cm above the knee joint, the dust coat at the knee.
- **Sleeve and trunk under the arms** are spread apart on the figure and lie on each other on us. There the cloth is
  evened (`evened`), small holes are zipped (`closed`), triangles that stand across or show their back go
  (`without_folds`), and the weights are the made shirt's (`with_the_shirt`). It lies 22 mm above the shirt, fur is
  thick, the dust coat 12.
- **A second skin of fur** lies right behind the cloth, so what is torn shows fur and neither shirt nor sky: the made
  shirt itself, thinned out and blown up until it reaches the coat (`over_shirt`), and a ring for the skirt
  (`under_skirt`), which is the skirt's lining too. About 1,550 of the 5,330 triangles.
- **Pale strokes and black cracks** are painted in the figures' pictures. Triangles that show them are laid on a clean
  piece of fur of the same picture (`Fur`), but for belt and hem. A lower limit for "pale" makes patches, not less flecks.
- **The collar** has a lining (`doubled`), loses its strands (`unravelled`), and its rim is smoothed along itself.
- **Tint**: the pictures are so dark that no pelt or seam shows in daylight. The material's tint `LIFT` makes them
  1.6, 1.55 and 1.5 times as light in red, green and blue. His belt is brown then, not black.
- At most 5,600 triangles with all of that; 4,200 are asked for the outside.

**The long dust coat, the rain coat and the parka** are cut out as the fur coat is (`cut_out` in
`models/wear/coat.rs`; what one coat needs otherwise than the next is in `Kind`). `wear_coat-rain.glb`,
`wear_coat-parka.glb` and hers with `_w` are coats of their own; without such a file the look is the dyed dust coat
as before. The long dust coat is `wear_coat_long.glb` and `wear_coat_long_w.glb`: with them the model `wear_coat` is
cut out of those, without them out of `wear_coat.glb` as before. That one stays needed for dyed looks, sleeve and
folded coat. **Only the parka is good enough so far.** The long dust coat has threads at his front hem and a ragged belt
on her, the rain coat dark patches on him: their files are not in the set. What differs from the fur coat:

- **The hem** (`level_hem`): one direction alone takes a pocket or a fold for it. All 24 say first at about what
  height the figure gets less wide, then each one looks 7 cm around that.
- **Sleeves** are cut 2.5 cm and more behind the end of their cloth. `to_the_wrists` draws them out along the
  forearm to the seam of our wrists. Their rims have teeth, so each gets a built cuff of its own cloth around it (`cuffs`).
- **The picture stays in its islands**, as for the trousers (`body::islands`, `body::within`): no slivers of skin or
  boot in the cloth.
- **The second skin** is pushed back in where it came through the cloth (`tucked`): the coat's flat parts have large
  triangles and a waist is hollow. Not in the armpits, where it holds the shirt in.
- **Holes are closed in the colour of the cloth**, not of the belt beside them.
- **His dust coat** has a flap standing off the back that is none of the coat: that place is laid flat and gets a
  clean piece of the picture (`laid_flat`), and so do the grey stripes above it. Black there is a fault but for the belt,
  whose height is measured by its colour.
- **The parka's hood** is torn where the figure's head goes off. All of it is cut away, with whatever stands more than
  4.5 cm off the shoulders (`clipped`), the second skin goes up to the neck, and a built roll in the hood's own light
  fur lies around it (`rolled`), his white, hers cream. The rain coat's ends 6 cm above the neck seam.
- **Armpits**: triangles at a rim there whose corners hang on arm and trunk are spikes when the arm goes up, and go.
- **Tints**: his rain coat came out olive and hers brown; both are drawn to one yellow.

The sleeves one sees of oneself (`arms_sleeve_coat`) and the folded coat (`fold_coat`) are in its cloth, too:
`coat_cloth` in `models/arms.rs` takes a patch of 128 texels without seams and creases from his picture
(`#t96,1152,128`) and lays it there and back. With another `wear_coat.glb` look for a new patch, and set the tints in `COAT` there until `own_arms_are_the_bodys`
passes. There is one sleeve for him and her, in the colour of his coat; hers is lighter. For the long dust coat and the rain
coat this is **not done yet**: with a figure of their own, sleeve and folded coat are still the short-sleeved
coat's cloth, plain or dyed, and the test leaves them out.

Parka, fur coat and hazmat suit (and its cooling look) have rows of their own in `OWN` there, each chosen by its
file: patch, tint, roughness, metal, and how wide the sleeve is and where it ends, measured on his garment (the test
prints both). Their relief is the picture's own, cut out with `#n`, which turns the slopes round where the picture
is laid back. With another file look for a new patch and set the row again until the test passes.
- **Parka**: 112 texels from seam to seam of its quilting, so that the squares go on evenly. The body's cuff is a band
  of the red cloth, so the own one is, too; only the folded one has light fur, the roll that its hood is.
- **Fur coat**: 96 texels without a pale seam between pelts; the hairs are drawn (`own_paint`). It ends above the
  wrist in a plain edge like the body's.
- **Hazmat suit**: 160 texels, coloured as `made_suit` colours the picture. The glove in first person is the game's
  `arms_gloves`, tinted dark by the client, and not the suit's own.

What the figure has to look like, for this piece and the next: the same person as the made body, same height and
stance, arms straight and well away from the body so that sleeves and trunk do not touch; the piece closed
and belted, nothing flying, no hood up, no scarf; sleeves down to the wrists (hers end a hand above them, and the
shirt shows); under it the body's own clothes in their colours, clearly other than the piece's (the roll-neck is
found by its colour); no black holes and no pockets standing open painted on it; a collar that lies down.
To try a piece without touching the shared folder, run the tool in a directory whose `assets/download` has links
to everything in the real one and a `made` folder of its own with links to the groups plus the new files.

### Worn pieces cut out of a made figure: the vests

The three vests are garments of their own, each with a figure for him and one for her in `made/clothes/`, brought
in with `ingest-body`: `wear_vest.glb` and `wear_vest_w.glb` (the combat vest, a charcoal plate carrier),
`wear_vest-fiber.glb` and `wear_vest-fiber_w.glb` (the fibre tunic), `wear_vest-hide.glb` and `wear_vest-hide_w.glb`
(the hide vest). The file is named like the model. `made_vest` in `models/wear/vest.rs` cuts them out; its list
`MADE` names the looks that can be made. A look without a file, and `wear_vest-nano` always (it glows), is the
hand-built vest in that look's materials, as before; with `ASSETS_NO_MADE=1` all of them are.

What is the same as the coat: only what one sees from outside, the joints from the made body under it, the trunk
as a whole, widened to 1 cm above the made shirt and lifted by 12 mm, triangles that show their back turned,
one-sided cloth in one draw, a material named `scan_…`. What differs:

- **How it is bound** is said piece by piece (`body::Fit`): a vest takes the joints of the made body and goes on
  as a whole from hips to neck, but has no skirt. It stays on the body's skeleton and its weights are our skin's.
- **Where it ends is measured on the figure, not said** (`body::Figure::patches`). The sleeves between elbow and
  wrist are the shirt, the thighs the trousers, belly and small of the back the vest: three mean colours. Colours
  are compared by how light they are and, three times as strongly, by their hue (red less green, green less
  blue): dirt and shade change the first, and grey against straw or charcoal against dark khaki differ only in
  the second. The hem is straight: ring by ring of 2 cm down from the chest, the last ring whose mean colour is
  the vest's, and 1 cm above it. A triangle is shirt, and left out, if its colour is nearer the shirt's than the
  vest's and it lies less than 25 cm below the shoulder joints: armholes and neck. Below that a light seam is a
  seam. Of what the arms carry only the vest's shoulders stay (above the spread arm, at most 5 cm outside the
  shoulder joint); nothing between arm and trunk down to 12 cm under the arm, nothing higher than 3 cm above the
  neck joint (a tail of hair that the 3D model invented hangs there).
- **Holes are closed** (`Cut::mended`): what `keep` left out inside the cloth, less than a fortieth of the piece
  and with cloth all around, stays. Lacing, toggles and stains in the colour of the shirt are such holes.
- **Rims**: none is turned in, armholes and neck are not straight cuts. What hangs there one or two triangles wide goes
  (`without_strands`), but not in the middle, where laces and toggles are as narrow. `lined` gives every rim a wall 6 mm deep
  and behind it a lining of the vest's own triangles turned over, up to four edges from the rim, as many as the
  limit leaves.
- **At most 4,000 triangles** with walls and lining; 3,000 are asked for the outside, and all six use the 4,000
  (1,100 to 1,350 of them walls and lining). The hand-built vest has about 2,900.
- **A figure whose cloth came out in the wrong colour** is dyed: `DYED` in `vest.rs`, the picture in grey times a
  colour. His hide vest came out nearly black and is dyed to the dark reddish brown of hers.

What a vest's figure has to look like, beyond what the coat's needs: the shirt under it in one plain colour
that is clearly lighter or of another hue than the vest, with the sleeves visible down to the wrists; the vest
clearly other than the trousers too (charcoal on dark khaki works by hue only); a closed front (toggles or an
overlap, lacing leaves gaps), clear edges at neck and armholes, a straight level hem; no trim in the colour of
the shirt (white fur beside a pale sleeve cannot be told from it); hair cropped, nothing hanging down the back;
pouches flat on the vest, none at the sides under the arms.

### Worn pieces cut out of a made figure: the trousers

The three trousers are garments of their own as the vests are, each with a figure for him and one for her in
`made/clothes/`: `wear_trousers.glb` and `wear_trousers_w.glb` (insulated, quilted slate blue),
`wear_trousers-fiber.glb` and `wear_trousers-fiber_w.glb` (woven plant fibre), `wear_trousers-hide.glb` and
`wear_trousers-hide_w.glb` (buckskin with patches). `made_trousers` in `models/wear/legs.rs` cuts them out; its
list `MADE` names the looks that can be made. A look without a file is the hand-built pair in that look's
materials; with `ASSETS_NO_MADE=1` all of them are.

The game does not draw the made body's own trousers under worn ones, so nothing lies under this piece: it has to
be whole, and it takes the place of those trousers. What differs from the vests:

- **All of the figure's skin** (`body::Figure::all`), not only what one sees from outside: the valley of a fold
  that is left out is a hole one looks through. Bound bone by bone with the joints of the made body under it
  (`Fit` with `under` alone): the legs bend at hip and knee with our skin's weights.
- **One side** (`body::one_side`): neighbours across an edge show the same side, and all of the piece the side
  that most of it shows by its normals. Turned triangle by triangle, each by its own normals, some thirty long
  thin triangles of a piece were turned away where those normals are poor, and one looked through the cloth
  there: slits along thighs and shins. No triangle was missing: `body::rims` finds no rim between belt and leg
  end, in the figure and in the piece.
- **Inside its islands** (`body::islands`, `body::within`): a figure's picture is many small islands, shirt
  beside cloth beside skin, with nothing between them. A thinned triangle whose picture reaches into an island
  that is not trousers draws its picture together until it does not: no sliver of shirt in the cloth.
- **Where it ends is measured.** Sleeves are the shirt, thighs the cloth, the shafts above the ankles the boots.
  The legs end where, ring by ring down from the thighs, a ring is nearer the boots' colour than the cloth's,
  2.5 cm above that and higher if the leg still puffs out over the boot there. The belt's top is found down the
  front of the shirt (a roll or a fold of cloth above the belt at the back is not asked), and the piece is cut
  straight there (`body::topped`). What is shirt by its colour in the belt's height, where the figure's shirt
  hangs over its belt, takes the colour of the belt beside it (`strapped`): left out it is a hole beside the
  buckle.
- **The belt closes around the made shirt.** That shirt ends where the made belt was, and a strip hangs under
  its hem. Neither that hem nor the figure's belt is level: direction by direction around the hips the cloth
  above the crotch is stretched until the belt's top lies 2 cm above the hem (`belted`). Lower, one sees the
  strip or through the gap.
- **The legs go on down** to 8 cm above the ankle joints, onto the shafts of the made boots (`longer`), in plain
  cloth: a tube around each leg of the made body, 8 mm wider than that leg, on the bones that the made body's
  legs and boots hang on. It begins 5 cm inside the figure's cloth, and the rim of that cloth, which is higher
  where a fold of it goes into the figure's boot, is turned in onto it: a closed ring. Its picture is a square
  of 4 cm of the figure's cloth (`plain`: one on the legs that has the usual colour of the thighs, is as even
  as the evener ones are and lies wholly in the cloth's islands), turned over at each edge: no seam, and no patch or boot
  lace of the figure comes a second time.
- **Laid on the made body** (`pressed`, then `lifted`): at most 7 mm off its own clothes above the knees (a made
  coat's skirt and a made vest's hem lie 1 cm off them), 2 cm on the shins, 1.2 cm over the lowest 12 cm above
  the ankles, which go into worn boots (their shafts keep 2 cm), and at least 3 mm everywhere.
- **No lining**: the upper rim lies around the shirt, the lower on the boots. At most 4,000 triangles, about a
  sixth of them below the figure's own legs.
- **Dyed** where the cloth came out wrong (`DYED` in `legs.rs`): the colour the thighs are to have is said, and
  the tint follows from what they have. Both fibre figures are dyed to one straw.

What a figure for trousers has to look like, beyond the above: the shirt tucked in, plain and clearly other
than cloth and belt, and not hanging over the belt (what hangs over is painted as belt, flat); a belt as the
upper edge; legs clearly apart; boots of another colour than the cloth, as low as they can be, because what is
below their tops is plain cloth without folds; a hand's width of cloth without patch somewhere on the legs.

### Worn pieces cut out of a made figure: the boots

The three pairs of boots are made the same way, each off a figure for him and one for her in `made/clothes/`:
`wear_boots` (pale hide), `wear_boots-wool`, `wear_boots-combat`, hers with `_w`. The figures wear trousers, too: those
are pieces of their own. `made_boots` in `models/wear/boots.rs` cuts them out, its list `MADE` names them. A look
without a file is the hand-built pair in that look's materials, as before; `wear_boots_sealed` and `wear_sandals`
always are. The game leaves the made body's own boots out under worn ones; its trousers stay.

- **Bound bone by bone** as the made body is (`Fit { under, .. }` alone): ankle and toe bend.
- **Where they end is measured**: on twelve sides of each leg, up from the cuff, where the colour is more like the
  trousers than like the cuff; the lowest side but one counts, less 12 mm. Only what is outside is asked: in a wide
  cuff one sees the trouser leg inside. `Figure::below` cuts there, straight, and takes no trousers inside the cuff.
- **High enough**: a shaft that ends lower than the lower edge of the made body's trousers plus 12 mm is stretched from
  10 cm up (his wool and hide boots by up to 4 cm), or the shin shows.
- **Room for trousers**: made trousers go inside and lie up to 15 mm off the made body's legs; the shafts are widened to
  23 mm (`Leg::widened`), one measure per 2 cm of height and 15 degrees, evened. It begins at the ankle and is whole
  6 cm above, over the instep higher. Counted cell by cell it is 20 mm and more nearly everywhere; at the tongue of the
  body's own boots, which are not drawn, less.
- **Closed**: soles are kept by the 96 views, holes up to 30 cm2 are closed with the least area between their edges
  (`rings`, `patched`), and triangles are turned as their neighbours are (`body::one_side`, as for the trousers): by
  their own normals some were slits in the shin. Each shaft has a wall of 4 mm at its rim, a lining
  8 cm down and a floor there, in one patch of the cuff's picture.
- **Colours**: a triangle that got its corners in two patches of the picture when it was thinned out takes the picture
  of its neighbour (`own_colours`). His wool came out orange: `DYED` multiplies his picture.
- **At most 3,000 triangles** for the pair, one draw, one-sided; the outside gets four fifths of it.
- **Around our foot** (`around_foot`): the bare foot of the player stands in every worn boot, and the feet of a figure point
  elsewhere (up to 5 cm aside at the toes). Below 7 cm the boot is moved, slice by slice, over our foot and made as long
  and wide as that wants, then pushed to 5 mm off it; below the ankle it hangs on the same bones as the foot. Test:
  `bare_feet_stay_in_footwear`, which runs alone in a minute.
- **On the ground** (`fold_boots` and its looks, `pair` in `models/carried.rs`) lies his worn pair of that look: the made
  one, or without a file the hand-built one in its style.

What a figure for boots has to look like: trousers of another colour than the cuff, tucked in, legs apart; a cuff with a
level edge; laces and straps that lie on the shaft, bows stand off as loops of a few triangles.

### Hard pieces cut out of a made figure: the armour

One armoured figure for him and one for her carry both pieces. It lies in `made/clothes/` once for each, brought in
with `ingest-body`: `wear_plate_armor.glb` and `wear_plate_armor_w.glb` (breastplate and back plate with their
straps, shoulder plates, forearm guards), `wear_leg_armor.glb` and `wear_leg_armor_w.glb` (knee caps and shin guards;
the figure's straps around thigh and calf are left out). `made_armor` in `models/wear/armor.rs` cuts them out; its list `MADE` names them with
their triangles. Their looks (`-composite`, `-combat`, `-exo`), and all of it without the files or with
`ASSETS_NO_MADE=1`, are the hand-built armour. So are the looks of the folded leg armour (`armor::folded`); the plain
folded one is the made one.

Steel does not bend, so nothing of it is laid on our body point by point as cloth is:

- **Taken where the figure stood** (`body::Stood`): the figure with its arms spread, only what one sees from outside,
  at full detail, with no weights.
- **Cut by colour**, by a table (`COLOURS`): steel and leather stay; shirt, trousers, skin and boots go. Both figures
  have the same colours within a few hundredths. Another figure's have to be measured first. Triangles in which armour ends
  are divided twice, so that a rim follows the picture; rims are evened out; what is thinner than 1 cm goes (the
  brown edge of a boot), gaps under 4 cm² are closed and take the colour of the steel beside them (`stained`).
- **Taken apart** (`parted`): the shoulder plates touch the straps of the breastplate, a strap above the knee touches
  the knee cap. They move on their own.
- **Brought over as a whole** (`placed`). The trunk goes as the vests do, a stretch, a lean and a widening, and leans
  with the four bones of the spine by height alone, so that front and back stay parallel. A shoulder plate hangs on the
  upper arm, turned 0.4 of the way from the spread arm to the resting one: turned all the way it slides off the
  shoulder. Forearm guards and shin guards with their knee caps hang on their one bone and are laid off the clothes
  by a cone's six numbers (`around`: wider, wider to one end, moved, tilted), so that nine tenths of them are clear.
- **Shin guards** are one plate for each leg, cut straight (`clipped`) along the middle of the shin and open behind, hers
  too, which close around the calf on her figure: a whole tube around loose trousers is a bucket. The knee cap ends
  3.8 cm above the knee joint, or it stands up off a bent knee. The guards are laid 2 cm off the trousers and 5 mm
  off the made hide boots, whose cuffs are the widest; where a cuff still comes through they are up to 2.2 cm wider
  all around. So the leg armour comes out narrower in a set without `wear_boots`, and boots go under it.
- **Walls and lining**: 5 mm at every rim, and the inner side of the plate's own triangles. Whole for the small plates,
  one looks into them when an arm goes up; trunk and shin guards get what is left, from the rims inwards.
- One draw, one-sided, 5,000 triangles for the plate armour, 3,000 for the leg armour.

What such a figure has to look like: every plate named with its place and clearly apart from the next; steel grey
and matte, leather dark brown, the shirt nearly white, trousers khaki, boots black; no plates on the thighs.

### Hood and sandals

`clothes/wear_hood[_w].glb` and `clothes/wear_sandals[_w].glb`, figures of him and her who wear nothing else of note
(`wear/hood.rs`, `wear/sandals.rs`). Each file stands for itself; without it that piece is hand-built.

The hood (at most 3,000 triangles, one draw, one-sided):

- **By colour**: cloth, shirt and skin of the figure are told apart triangle by triangle, small holes in the cloth are
  closed. The figure's face (nose, chin) says where its head is; the head part of the hood is moved to ours and made
  8 (her) or 11 % (his) larger, then pushed off all four heads of that sex, 13 mm.
- **Opening**: warped to an ellipse from the brows to 2 cm below the chin. A strip of lining goes from its rim to the
  face. The game wears `hair_*_cap` under it; between that and the hood is a coif of plain cloth, open in front.
- **Cape**: 26 mm (his) or 34 mm (hers, her coat is thicker) off the made shirt, with its underside where one sees it
  and a yoke of plain cloth on the shirt below it. Then it goes over every made coat of that sex (`over_coats`: up from
  the shirt on the shoulders, away from the neck at a collar), 7 mm, and moves as the fur coat does under it
  (`as_the_coat`). There is one hood for all of them, so on the bare shirt it stands off by that much. Layers close to
  each other go up as one (`together`), or folds and trims come apart, and nothing is pushed off the neck in front. The
  coats are built once in a run for all hoods (`hood::prepare`). The test counts what of each coat and of the bare shirt shows.
- **Stains**: flat pale or black paint on the cape gets the picture of cloth beside it (`unstretched`), but not near the
  hem. A trim's triangles are mended with trim.
- **Weights by height**, not by the figure's: head above the chin, neck between, trunk and arms at the cape. Behind,
  the way from cape to head is 8 cm longer.
- **`wear_hood-fur`** is the same shape in the tool's `fur_dark`, wrapped around the head (`hood::fur`), unless it has a
  file of its own.

The sandals (at most 2,000 triangles for the pair, one draw):

- **Bare feet are ours**, in the tone of the skin: `Outfit::ends` in `models/chars.rs` keeps them, without their soles,
  with the shins in the player's skin part. They always stand in the footwear: raised by 1 cm (`raised`) and 4 mm
  inside the made boots (`barefoot`). That is 876 triangles of a man and 804 of a woman more; she has 95 left of 24,000.
- **Sole and straps** are what is not skin below the ankle. Scraps go, torn edges are smoothed (`tidy`, in a fixed order: sums
  over a HashMap made another pair, and another hood of hers, every time), the sole is
  scaled to our foot with a rim of 1 cm, straps lie 3 to 8 mm off the foot. A level insole closes the place where the
  figure's foot stood.

What such figures have to look like: cloth of another colour than shirt and skin (the light trim of his hood is taken
for shirt in places); the hood on the head, its face free, no knot under the chin; bare feet, straps that are no
nearer to the colour of skin than leather is, nothing wound up the shin.

### Worn pieces cut out of a made figure: the hazmat suit and the rubber boots

One figure for him and one for her wears both (`models/wear/hazmat.rs`). Each piece has its own file:
`wear_hazmat`, `wear_boots_sealed`, hers with `_w`. Any that is missing is the hand-built piece.

- **The suit** is bound bone by bone like a body and comes in place of shirt, trousers and boots. `Figure::whole` ends
  it at the seams of neck and wrists: nothing is left beyond them, and what lay inside collar and cuffs goes, the
  figure's own neck and arms with it. The rim gets a wall and a lining down to a floor just above where our own part begins.
- **No holes**: what is still open and less than 20 cm across is closed with a fan. Points at one place share their
  weights, or a seam of the picture opens when the head nods.
- **Gloves** are a shell of our own hands in the rubber of the figure's boots, 2,000 of at most 8,600 triangles.
- **Colour**: both are dyed to one yellow (`DYED`). A triangle that shows a stain, skin or a nick in the belt gets a
  plain square of cloth, belt or rubber. Patches of more than 32 cm² stay.
- **The cooling suit** is the same suit: its picture in grey, with a pale tint.
- **The boots** go the way of the other pairs. They end where the yellow legs begin, are pulled up to 0.66 of the knee's
  height, his and hers, and go over the made trousers and over the suit's own shafts. The exo look is hand-built.
- **One island for each triangle** (`Sheets`): thinned out, a triangle runs over the edge of its island of the picture
  into the next one. That is wrong where both are the same cloth, too: the edge is a ragged line across it.
- **The seat is filled** (`without_crease`): the figure has a crease there whose walls lie on each other, and the sun
  leaked in between them as a ragged bright line. Seen from behind, valleys less than 8 cm wide are closed. Creases of
  the sleeves are drawn tight (`tightened`). What moved gets plain cloth: in the picture it is dark.
- **Bottle, straps, hose, zip and label** are the hand-built suit's, laid on the made cloth (`equipment`): the figures
  have none. The way of a strap is the cloth under its middle, evened over a few centimetres; from there both edges and
  the middle go to the cloth, and up where a fold would come through. It has the cloth's weights, so that it goes where
  the cloth goes. A test measures how far it is off the cloth, at rest and as the body moves. The cooling suit has a
  blue bottle and no label. They have a picture of 512 texels.
- **The bottle stays inside of packs**, which nothing hides it under: it is as far off the body (not off the loose
  cloth) as the hand-built one, and hangs on the chest bone alone, as packs do. It is 10 cm
  shorter at its top, or its valve stands above the small packs. A test looks at them from behind.
- Still open: her straps sink up to 15 mm into the cloth in the crouch walk.
- With them the suit has three draws, the cooling suit two, and at most 10,500 triangles.
- **The shafts of her boots** are filled to one even tube: pushed out point by point they got dents. At last both pairs
  go around our own bare foot as the leather pairs do (`around_foot`).
- Not clean yet: his glove comes through the inner side of his cuff in a small spot, and straps of packs, made for the
  body and not for this suit, sink into its loose cloth at the shoulders and the hips.

### Hard parts on a suit, cut out of a made figure: the exosuit

`wear_exosuit` and `wear_exosuit_w` (`models/wear/exo.rs`), brought in with `ingest-body` at 2048 px. Only both files
together make the made suit, or his and hers would not match; else both are the hand-built one. The looks `-exo` and
`-power` of other pieces have nothing to do with these files.

- **One skin, stiff in places.** The figure is of one piece, plates, struts and black suit, so nothing is cut apart.
  It is bound like a body (`Figure::standing`), then every place that is a hard part gets one bone and goes where that
  bone brings it (`Figure::stiffened`). The black cloth up to 3.5 cm around a part goes with it, less and less. So a
  plate keeps its shape in every pose, and the cloth between two plates stretches.
- **What is hard** (`hard`): what is light, and on arms and legs what stands more than 22 mm off our skin. **Its bone**
  is told by where it stood, arms spread: forearm, upper arm, thigh, shin with the knee cap, hips, and chest for all
  above the lowest rib. A strut across a joint is divided at the joint and hinges there. A plate is of one piece, and
  so is a joint within 4 cm of its light.
- **Lights** are discs of the tool's `glow_cyan`, as on the made sealed helmet: a second draw. Where they are is
  measured on the two figures (`JOINTS`, `UNITS`); another figure has to be measured again. Screens and other blue
  places become plain plate or cloth.
- **Colour**: a tint for each brings both plates to one light grey (`TINT`).
- **The picture of a thinned out triangle** that ran into another island is taken anew from the triangle of the figure
  that lay there (`redrawn`), then drawn together (`Sheets`). What is still a speck gets a plain square of plate or cloth.
- **An arm part is near the arm**: what stands out at the waist is as far from the middle as the shoulder. Told by that
  alone it went with the upper arm and was drawn right through the body.
- **Feet**: around our bare foot as all boots go. The soles are first divided where our toes bend (`split`): long
  triangles stay straight there and let the toes out.
- **Shins**: ours are drawn under the suit, as they are one part with hands and neck. The legs are widened until the
  plates are outside of them (`around_shin`), and the same triangles, down to the instep, lie 3 mm over them once more
  in black.
- **Gloves** are those of the hazmat suit in the figure's black cloth; the plates on the hands of the figures are lost.
- Two draws, at most 11,000 triangles.
- **Knees**: his caps go half with the thigh and half with the shin. What is around a knee's light hangs on one bone,
  and a light of the picture that still lies between two bones gets plain plate or cloth (`made_suit`): it was drawn long.
- **The hand-built pieces of the set** (`wear_leg_armor-exo`, `wear_boots_sealed-exo`, `wear_gauntlets-power`) take the
  measured colour, roughness and metal of the suit's plates (`coloured`), his and hers, so hers have a picture of their
  own. Without the made suit they are as before. `arms_gauntlets-power` in first person keeps its old colours.
- **Still open**, seen close up only: some plates are crumpled where they were thinned out, notches in the
  front of her collar, one or two short orange lines on her calves. The two figures differ in boots, calves and in
  where the lights are.
- **Tied by one triangle** (`fixed`): thinned out, a place of the cloth high over a joint may share a light triangle with
  the plate below it. It keeps its own bone and the triangle becomes cloth, or it comes through the plate in front.
