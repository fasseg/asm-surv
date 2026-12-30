# Game pak

`build/assets/game.pak` is an engine pak (engine-asm/docs/pak_format.md, version 2) without
instances. Its extra section is the blob below. Written by the `assets` tool in `tools/assets`,
command `build <out.pak>`, from the pinned sources in `assets/sources.txt`. `build <out.pak> [name prefix...]` bakes only
the models whose names begin so, for a quick look.

The blob is little endian, all fields are 4 bytes wide (names and skin bytes aside), so it can be
used in place through pointers to C structs. It starts 64-byte aligned, tables are 16-byte aligned.
Offsets count from the start of the blob. Texture, mesh and other indices are table indices.
0xffffffff means none.

```c
struct surv_header {              // 104 bytes
    uint32_t magic;               // 'SURV', bytes 53 55 52 56
    uint32_t version;             // 1
    uint32_t model_count, part_count, skeleton_count, clip_count, bone_count, key_count,
             skin_vertex_count, ground_texture_count, font_count, glyph_count;
    uint32_t models_off, parts_off, skeletons_off, clips_off, bones_off, keys_off,
             skin_off, ground_off, fonts_off, glyphs_off;
    uint32_t noise_texture, grass_texture, grass_normal_texture, leaf_texture;
};
struct surv_model {               // 96 bytes, same order as common/data/models.def
    char name[40];
    uint32_t first_part, part_count;
    float bounds_min[3], bounds_max[3];   // bind pose
    int32_t skeleton;             // -1 none
    uint32_t icon_texture;
    float icon_uv[4];             // u0 v0 u1 v1
};
struct surv_part {                // 16 bytes
    uint32_t mesh;                // pak mesh, brings its material
    uint32_t skin_first;          // first skin vertex, 0xffffffff if rigid
    uint32_t vertex_count;        // vertices of the mesh, from its vertex_offset
    uint32_t bone;                // bone of the model's skeleton a rigid part follows, or 0xffffffff
};
struct surv_skeleton {            // 56 bytes
    char name[40];
    uint32_t first_bone, bone_count, first_clip, clip_count;
};
struct surv_clip {                // 40 bytes
    char name[24];
    float duration;               // seconds
    uint32_t frame_count, first_key;
    uint16_t loop;                // 1 = loops
    uint16_t speed;               // loops: 1/1000 m/s over the ground it is made for, rad/s for turn_*; 0 = on the spot
                                  // blows (swing_*, punch_*, stab, attack, scratch, throw): the millisecond the hand is fastest
};
struct surv_bone {                // 116 bytes, parents come before children
    char name[32];
    int32_t parent;               // within the skeleton, -1 for the root
    float bind_pos[3], bind_rot[4], bind_scale;   // relative to the parent, quaternion xyzw
    float inverse_bind[12];       // row-major 3x4, model space to bone space
};
struct surv_key { float pos[3], rot[4], scale; };                  // 32 bytes, relative to the parent
struct surv_skin_vertex { uint8_t bones[4], weights[4]; };         // 8 bytes, weights sum to 255
struct surv_ground { uint32_t base_texture, normal_texture, mr_texture; float tile_metres; };
                                  // ten: the splat's eight, bedded rock of dry country, scree
struct surv_font {                // 44 bytes
    char name[16];                // "ui", "mono"
    uint32_t texture;
    float line_height, ascent;    // em
    float spread_px, atlas_px;    // see below
    uint32_t first_glyph, glyph_count;
};
struct surv_glyph {               // 40 bytes, sorted by codepoint within a font
    uint32_t codepoint;
    float u0, v0, u1, v1;
    float x0, y0, x1, y1;         // quad in em, y down, relative to the pen on the baseline
    float advance;                // em
};
```

## Animation
Key of bone `b` in frame `f` of a clip: `keys[first_key + f * bone_count + b]`, sampled at 30 Hz.
A looped clip goes from the last frame back to frame 0 within another 1/30 s, its duration is
`frame_count / 30`; other clips last `(frame_count - 1) / 30` and hold.
Skinning matrix of a bone: `world(b) * inverse_bind(b)`, `world(b) = world(parent) * local key`.
Skin vertex `i` of a part belongs to vertex `vertex_offset + i` of its mesh, all LODs share them.
Geometry of rigid parts with a bone is in model space too, so they use the same matrix.

`wear_*` models use the skeleton of `char_survivor` and are drawn with the pose of the wearer. `wear_jeans` is
his own pair, hidden under anything that covers the legs. `wear_coat` has the skeleton `coat`: the same bones
and then the skirt's, which `client/linux-x86_64/app/human.c` moves.

Players: `char_<man|woman>_<face>_<skin>` with four faces and three skins, and `hair_<man|woman>_<0..5>` worn like clothes.
`hair_*_cap` lies flat and goes under hoods and helmets. `wear_*_w` is the gear for her, on the skeleton `biped_woman`
(`wear_coat_w`: `coat_woman`). A name with a dash, like `wear_coat-fur`, `arms_sleeve_coat-fur` or `wpn_shotgun-pipe`,
is the model before the dash in other materials on the same mesh (`style` in `models/wear.rs`); the game treats it
like that model, and in first person the arms take the style of the garment.
`fold_X` is `wear_X` when nobody wears it: folded, or as a pair beside each other. The game shows it in the hand and
on the ground, `assets_carried()` finds it by the name; what has none (helmets, packs) is shown as it is worn.
The first parts of a player are the shirt, the irises, the brows, lashes and beard,
the whites of the eyes, teeth, tongue, mouth and shoes: the game leaves out what cannot be seen. The first three and the hair are light grey: the game tints the instances by the look (`look_of` in `common/sim/sim.h`, the colours
are in `human.c`). `arms_first_person`, `arms_bare` (her sleeve) and `arms_sleeve_shirt` are tinted in the same way.
Parts with the same geometry share it, so several meshes may name the same vertices and parts the same skin vertices.

Bipeds have extra bones `grip_r` and `grip_l`: `world(grip_r)` puts a handheld model's grip into the
fist, -z forward. The fist's axis leans 32 degrees forward, like a pistol grip.

| Skeleton | Used by | Bones | Clips |
|---|---|---|---|
| `biped`, `biped_heavy`, `mutant`, `biped_woman` | people, mutant, all `wear_*` (`biped`) and `wear_*_w` (`biped_woman`) | 63, one layout | idle walk run attack hit die jump swing aim shoot crouch, `biped` and `biped_woman` also grip_* |
| `coat`, `coat_woman` | `wear_coat`, `wear_coat_w` | those of `biped`, then skirt_fl skirt_fr skirt_bl skirt_br, each followed by its lower part `_low` | idle |
| `arms` | all `arms_*` | root, upper_arm lower_arm twist hand grip, thumb1..3 index1..3 middle1..3 ring1..3 little1..3, each with `_l` or `_r` | grip_*, idle, aim |
| `held` | weapons with moving parts | root mag slide string_u string_l limb_u limb_l arrow drum cam_u cam_l cable_a cable_b pouch | none |
| `wolf`, `boar`, `deer`, `bear`, `crawler` | `char_*` of that name | 26 or 27; 29 where the animal is made (MADE.md), without jaw and ears | idle walk run attack hit die threat |
| `drone_scout`, `drone_assault` | the drones | root body gun rotor_0..3 blur_0..3 | idle walk run attack hit die |

- Biped bones, in this order: hips spine spine_b chest neck head, on the head jaw eye_l eye_r lid_l lid_r
  brow_l brow_r; for `_l`, then `_r`: shoulder upper_arm lower_arm twist hand, thumb1..3 index1..3
  middle1..3 ring1..3 little1..3, grip; for `_l`, then `_r`: upper_leg lower_leg foot toe. `hips` is bone 0 and
  the fingers lie between `hand` and `grip`, the game relies on both.
- `spine`, `spine_b` and `chest` share the bends of the trunk. `twist` starts halfway down the forearm and takes
  about half of the hand's turn about it, `lower_arm` a fifth.
- Face, all relative to a calm face with open eyes. Turns about x: `jaw` opens with negative angles, `lid_*` (upper
  lids, around the eyeball) close with negative ones, `eye_*` look up and `brow_*` rise with positive ones. `eye_*`
  look to the side about y. A brow turns about a point behind it in the skull, so x slides it up and z tilts it.
- Beast bones: root hips spine chest neck head jaw tail tail_tip, and front_, back_ (crawler also
  mid_) upper, lower, foot with `_l` or `_r`. All but the crawler also have a toe per leg, ear_l and ear_r.
- The `blur_` bones of a drone carry the streaks of its rotors and drop far below once the motors stand.
- `char_scavenger_b`, `char_scavenger_c` and `char_scavenger_heavy_b` are other looks of the same
  creatures. The game picks one per creature and falls back to the plain name.
- Walk and run are made for the creature's `speed` and `run_speed`, the survivor's for 1.6 and 5 m/s.
  The game blends them by the real speed and advances them by the ground covered.
- idle, walk, run, aim and crouch loop. The clips do not move the model, that is up to the game.

### First person
`arms_first_person` is the skin, `arms_gloves`, `arms_gauntlets` and `arms_sleeve_*` go over it in the
same pose. Each `grip_*` clip is one way to hold something, both hands at once: haft, thick, pistol,
fore (under a barrel), bow, string, wide, fist, open, palm. The key of `grip_r` or `grip_l` is where the
item's origin lies in that hand and how it is turned. `client/linux-x86_64/app/hands.c` places the hands and bends the
elbows, `client/linux-x86_64/app/human.c` does the same for people seen from outside with the `grip_*` clips of `biped`, which has
the same finger bones. Every item of `held.c` has a clip with its own name besides (`tool_torch`, `wpn_pistol`), in which both hands are
closed around its real shape at the places in `ITEMS` of `models/arms.rs`; `grip_stick_NN` and `grip_carry_NN`
are for anything else, round and NN millimetres in radius, `grip_flat_NN` for flat things taken by the edge. `client/linux-x86_64/app/held.c` knows how each thing is held and moves the bones of `held`; a part
that is out of sight is scaled down. Models without moving parts have no skeleton.

`item_*` models lie on the ground around the origin, y = 0 is the ground.

## Orientation
Metres, y up, right-handed. Handhelds have the grip at the origin and point to -z, creatures stand at
the origin facing -z, their right is +x. Standing devices, furniture and buildings front to +z.
`lamp_wall`, `switch_box` and `alarm` front to -z with the wall behind them at +z. Turrets aim to -z,
conveyors carry towards -z.

## Textures
- Bodies, clothes and hulls are painted by the asset tool (`body:<piece>:<map>` keys). Bodies, faces and clothes
  are 2k, smaller pieces 1k.
- Ground layers: beach sand, cracked dust, dry grass, forest floor, rock, snow, mud, rubble.
- `noise_texture` (tileable, linear): r soft fractal noise, g foam cells, b fine noise.
- `grass_texture`, `grass_normal_texture`: tufts for `eng_grass_set`, eight variants side by side in
  rows for dry, green, forest and wet ground, roots at the bottom of each cell. `leaf_texture`: four twigs in a 2 x 2 grid, roots at the bottom centre. Both are
  alpha masked.
- Fonts: signed distance in rgb, alpha 1, linear (BC7 UNORM). 0.5 is the outline, larger is inside.
  One em covers `atlas_px` texels, the value changes by 0.5 over `spread_px` texels:
  `coverage = clamp((d - 0.5) * 2 * spread_px * pixels_per_em / atlas_px + 0.5, 0, 1)`.
- `worn:<model>` in the asset tool is a texture set of the model's own: unwrapped, then painted with worn
  edges, dirt, engravings and occlusion (`tools/assets/src/worn.rs`). Hands, sleeves and held weapons have 2048 px, small and
  worn things 1024.
- Icons: sRGB with straight alpha, 128 x 128 px each.
