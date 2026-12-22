# Design

## Rules
- C23, 4 spaces, `const` where possible, short comments that explain why. Simulation code never allocates per tick.
- `common/core`, `common/world`, `common/phys` and `common/sim` must not include engine, audio or UI headers.
- The simulation is deterministic: only `sim->rng`, no clocks, no pointers in decisions, no uninitialised padding in saved structs.
- Content lives in `common/data/*.def`. No item, recipe or piece ids in C, except the few a rule truly needs.
- Tests are `tests/test_<name>.c` with a `main` that returns non-zero on failure, run by `make test-<name>` under ASan and UBSan.

## Players
Up to 128 (`MAX_PLAYERS`) in one simulation, `sim->players[]`. A slot is `used` for as long as it belongs to somebody and
`online` while they are in the world; bag, skills, research, bed and statistics stay in the slot while they are away.
- No function knows a "current player": everything that acts for somebody takes `u32 who`. `NOBODY` (and anything
  `>= MAX_PLAYERS`) stands for the world, a creature, a turret.
- `sim_tick(s, inputs, input_count, cmds, cmd_count)`: `inputs[i]` is what player i holds, every command carries its player
  in `cmd.who`. Commands are carried out one after the other in the order given, so two hands on one stack never both get it.
- **A game of one's own** (`rules.online == 0`) has exactly player 0, sleeping runs the clock 40 times faster, and everything
  ever built is base 0. It plays tick for tick as before there were other players: `make test-replay` holds a recording.
- **Online** (`sim_go_online`, no way back): `sim_player_add` puts a newcomer at the shore, clear of the others,
  `sim_player_leave` takes somebody out of the world at once (the delay before that is the server's business) and
  `sim_player_return` puts them back where they left or next to what was built there. Time never runs faster.
- Own: bag, worn things, skills, research, blueprints, insight, what was studied, bed, grave, hand queue, work queued
  at a station, statistics, the cheats of body and hands (`player_cheats`). Shared: the world, the climate station,
  `sim_cheats` (no_ai, no_weather).
- Players do not collide with each other: nobody can be walled in by people. Building into anybody is refused, doors do
  not close on anybody.
- Harm between players goes through two questions, `may_hurt` (asks `rules.pvp`) and `may_break` (asks `rules.raze`).
  Both rules are off unless the host turns them on. A piece remembers who built it (`piece.owner`); only they can
  take it down. A grave opens for its owner only (unless pvp), a bed holds one sleeper.
- Events say whom they are about (`who`) and who gets to know (`to`: one player, `TO_NEAR` within 160 m of `pos`,
  `TO_ALL`). `sim_event_for` decides; in a game of one's own everything is for player 0. Messages go to one player.
- Creatures keep the player they are busy with (`creature.target`): the one they notice, the one who struck them, for
  raiders the one the raid came for. Only the three nearest are sensed properly, so a crowd costs no more rays.
- Wildlife is spawned per area: people within 140 m of somebody with a lower number share that one's ring, so a crowd
  has no more animals around it than one person, and people far apart each have their own.
- Bases: once online, pieces in the same or touching 16 m cells are one base (`base_state`, up to 16,384: as many as
  can exist, since no two share a block of 2 x 2 cells; bases grow together, they never split). Heat, warning and raid belong to a base; raiders come for somebody who built there and
  is within 150 m, and the news of a raid reaches who is near.
- The app shows one of them: `g.me` and `me()` in `client/linux-x86_64/app/app.h` are the only way app and UI name a player.

## A full server
Built and measured for 128 players, 30,000 pieces and 500 creatures: `make bench-sim` (`tests/bench_sim.c`) builds that
town on the real world and fails above 6 ms a tick on average or 14 ms in the worst tick.

| | alone | server |
|---|---|---|
| pieces, devices, links, containers | 65,536, 16,384, 32,768, 16,384 | the same |
| creatures alive, of them wildlife, bodies | 72, 34, 32 | 880, 640 shared between the places where people are, 128 |
| drops, projectiles, rooms, bases, physics bodies | 4,096, 2,048, 4,096, 1, 262,144 | bases 16,384 |

- Loops stop at the highest used slot (`piece_top`, `device_top`, `creature_top`, `drop_top`, `projectile_top`,
  `base_top`), free slots are searched from a hint (`piece_free`, ...). Whoever fills or empties a slot by hand
  (tests) calls `sim_tops`.
- **Groups.** Stability and rooms are worked out for one group of pieces at a time: alone that is everything, as it
  always was; on a server each base (the world's own piece carries in every one). So a wall put up costs what its
  base costs. `structure_dirty` and `rooms_dirty`: 0 nothing to do, 1 everything (anybody may set it, loading does),
  2 the groups that `build.c` and `rooms.c` have marked.
- **Stability** of a group is solved from a copy of it, 1,024 steps a tick, and written back to the pieces that did not
  change meanwhile; a group that changed is solved again. Loose pieces fall in portions (an eighth of what is left of a
  group, 6 to 64, 96 a tick in all). Alone the copy is solved in one tick and the result is the old one.
- **Rooms** of a group are mapped when it has settled. A base of 16,000 pieces and more is mapped over several ticks
  (12,000 pieces a tick) from a copy; until it is through the old rooms stand, and no other base is mapped. Room slots
  have holes now: `rooms[i].used`, `room_count` is one past the highest.
- What these two keep beside the saved state (`sim->build_work`, `rooms_work`, also `near_work`) is theirs, made when
  needed and thrown away by `sim_rebuild`. Their scratch memory is shared by all games of a process: tick them on one
  thread.
- `near.c`: creatures and drops by 16 m square, made again when they moved; used for what a player looks at and for
  drops that merge. `near_creatures` and `near_drops` give slots in rising order, so "the first wins" stays true.
- Creatures take turns in blocks of 128 slots, each block with a path and a choice of prey a tick.
- **Stamps** (`stamps.c`, `sim_stamps_on`): for every piece, device, container, drop, node, creature and link the tick of
  its last change that others can see, for whoever sends the world. Taken at the end of a tick by comparing a mark of
  what shows with the last one, so no code has to report a change. Not saved; a game alone has none.
- **Saving while the game goes on:** `sim_copy_state` copies the state between two ticks (2.5 ms with the world full,
  under 1 ms for the town) into memory that was written to once before; `sim_save` of the copy gives the same file and
  can run on another thread.
- Still in one go: mapping the rooms of everything alone in the world (20 ms for the bench town of 30,000 pieces in
  120 houses, which nobody builds alone; 2 ms for one house of 12,000), `network.c` (every sixth tick over all
  devices: 0.9 ms with 16,384), loading (about 65 ms for the town).

## What comes from outside
A server takes inputs and commands from programs it does not know. `common/sim/check.c` is the one door:
- `sim_input_clean`: every number finite and in range, movement at most 1 long, flags 0 or 1. What had to be mended
  is reported; two keys at once (1, 1) are no fault.
- `sim_cmd_check`: before any module acts, a command is measured against the server's own state: kind and numbers,
  every index, reach (the modules' own formulas, `piece_reach`, `build_reach`), line of sight for everything that names
  a piece, device or place (what the server itself found under the player's crosshair passes at once, else rays to the
  boxes of the thing; a place to build may lie 1.9 m behind what is seen, as far as a ghost snaps), slots of a container
  only while it is open, nothing from the dead. `cmd.trusted` (the host's own console) skips this, not the modules' rules.
- At most 64 commands a tick for each player, 8 of them such that cost rays.
- What is turned away changes nothing and is listed in `sim->refusals` (cleared each tick, 4 entries a player, the
  rest counted in `refusals_lost`) with a reason and a class: `late == 0` is what no correct client can send (not a
  number, an index that cannot exist, a place 10 m beyond reach, a flood), `late == 1` is what delay explains (dead,
  gone, too far, out of sight, not open). The sim only reports; judging players is `server/guard`.
- Dice: the map comes from `seed`, which every client knows. Everything rolled while playing comes from `secret`
  (`sim_set_secret` right after `sim_create`, `sim_stir` for fresh randomness now and then); a game of one's own and old
  saves have secret = seed. The secret is in the save file and in nothing that is sent: not in events, not in refusals.
  The generator is PCG32, which is not made to withstand somebody who watches enough rolls: hence `sim_stir`.

## Save
Chunks with tag, size and checksum. Version 2 has one `PLR2` chunk per used player, a `BASE` chunk, owners and bases of
pieces, who queued what at a station, whose grave a container is. Version 1 files still load: their player becomes
number 0 and owns everything built, the secret is the seed. The file holds the secret: it is not for clients.

## World
Right-handed, y up, metres. The region spans -2048..2048 on x and z, sea level is y = 0. Yaw 0 looks down -z and grows to the left.
A game day lasts 1440 s. Seasons: Thaw, Scorch, Storm, Frost, six days each.

## Building module
- Grid module 3 x 3 m, storey height 3 m.
- Foundation and floor: `pos` is the centre of the **top** surface. A foundation reaches 1.5 m down, a floor is 0.2 m thick.
- Wall, doorway, window, half wall, fence: `pos` is the bottom centre, on the edge between two modules. They run along local x, 0.2 m thick, 2.9 m high.
- Door: `pos` is that of its doorway. The leaf's hinge is at local x = -0.6, so the model's origin is the hinge and spans x 0..1.18. The game rotates it about that hinge.
- Roof and stairs: `pos` is the module centre at floor level. They rise 3 m from local +z to -z.
- Pillar: `pos` is the bottom centre, at a module corner.
- Everything else: `pos` is the bottom centre.

## Models
`common/data/models.def` lists every model name and its collision boxes. The game pak has a mesh set for each name.
Handheld models have the grip at the origin and point to -z. Creatures stand on the origin and face -z.
Rig clip names: `idle walk run attack hit die`, and for `char_survivor` also `jump swing aim shoot crouch` and the `grip_*` ways to hold something.
