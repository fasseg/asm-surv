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
- **Online** (`sim_go_online`, no way back): people come and go by their key, see "People, crews and whose things
  are whose" below. Time never runs faster.
- Own: bag, worn things, skills, research, blueprints, insight, what was studied, bed, grave, hand queue, work queued
  at a station, statistics, the cheats of body and hands (`player_cheats`). Shared: the world, the climate station,
  `sim_cheats` (no_ai, no_weather).
- Players do not collide with each other: nobody can be walled in by people. Building into anybody is refused, doors do
  not close on anybody.
- Harm between players goes through two questions, `may_hurt` (asks `rules.pvp`) and `may_break` (asks `rules.raze`).
  Both rules are off unless the host turns them on, and a crew is never harmed by its own. A piece remembers who
  built it (`piece.owner`, a person). A grave opens for its owner only (unless pvp), a bed holds one sleeper.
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

## People, crews and whose things are whose
`common/sim/people.c`, declared in `sim.h`. Alone none of this exists: person 0 is player 0, everything is theirs, and
the recorded game (`make test-replay`) and its hash are what they were. All of it is tried in `tests/test_rules.c`.

**People.** A person (`sim->people[]`, 4,096) is somebody who was ever here; a player slot (128) is somebody in the
world or lately away. `player.person` and `person.slot` point at each other. Owners are persons: `piece.owner`,
graves (`container.player`), work at stations (`queue[].who`), projectiles, drops (`drop.from`).
- `sim_player_join(s, key, name)`: the server calls it once it has proven the 32 byte public key. Known and away: back
  as they left. Known and their body still stands there: they take it over. New: a newcomer at the shore. -1: 128 are in
  the world, or the roster has no room. A key of zeros is no key: such a visitor is new every time.
- Away players keep their slot while there is room. When a slot is needed, whoever has been away longest moves into
  their record (`person.saved`), whole, and comes back from it; somebody without a key is forgotten instead.
- A full roster makes room by forgetting somebody who is away and **built nothing**: without a key first, then who
  played least, then who was away longest. Whoever built something is never pushed out, so free keys cannot flood
  regulars away. (4,096 people who each built something fill it for good: that is what `rules.decay` is for.)
- `sim_player_logout(s, slot)`: they disconnected. The body stays 30 s, or until 5 minutes after their last fight,
  deaf to commands, and can be hurt by what the rules let hurt it. When it goes is fixed at that moment
  (`player.vanish_at`): blows afterwards keep nobody a tick longer. Killed meanwhile, the grave stays and they come
  back dead. A **fight** (`player.fight_until`, 5 minutes) is harm one player did another or to what is another's;
  with pvp and raze off there are none. `sim_player_leave` is at once: a kick.
- `rules.decay` (days of server time, 0 = never, the default): a person nobody of whose crew came for that long is
  `gone`: what they built is ruins (owner `NOBODY`), anybody's to take apart or build on, and falls apart within a
  day. The record stays; they come back with all they carried.
- Names (`sim_name_clean`): printable ASCII, single blanks, 23 letters. They are written by players, shown to others
  and may be read by a language model: never parse them.

**Crews** (`sim->crews[]`, 1,024, 16 members, `CMD_CREW` with a `crew_act`): found (a name of 3 to 23 letters, unique
whatever the case), invite (founder; one open invitation a person, 2 minutes; after a no nobody asks again for 10 s),
accept, decline, leave, remove, hand over. The founder leaving passes it to the member longest in it; a member takes a
crew over whose founder has been away 14 days. `EV_CREW` tells the members.

**Rights**, one question: `sim_may(s, who, piece, RIGHT_USE | RIGHT_CHANGE | RIGHT_LOCK)`.
- `piece.lock`: `LOCK_CREW` (owner and crew, the default), `LOCK_PRIVATE` (owner; beds are built so), `LOCK_ALL`
  (anybody may open, switch, sleep, work). `CMD_LOCK` is the owner's, or the base holder's.
- Use follows the lock. Change (take apart, upgrade, wire, filter) is for owner and crew, never for strangers,
  whatever the lock says. Repairing is for everybody. What is nobody's (the world's, a ruin) is everybody's.
- **What one may build one may also change.** Building is refused on a stranger's ground, so no piece ever stands in
  the base of somebody who is no friend of its owner, and nothing but parting (next point) takes it from its builder.
  The console (a trusted `CMD_BUILD`) may build on a stranger's ground, but the piece is the holder's from the start,
  theirs and their crew's to change and not the admin's; it only may not make one base of two people's
  (`console_problem`). `piece_whose` says who owns a piece by this rule. A refusal says whose ground or whose piece it
  is (`claim_named`; `piece_refused` in the client). `tests/test_rules.c` (builder) and `tests/test_online_ground.c`
  hold server and clients to it.
- A base has a **holder** (`base.holder`): whoever built first on free ground. What somebody builds in a base whose
  holder is no friend (any more) is the holder's: so leaving a crew leaves what one built in its base behind, cables
  between former friends are cut, a bed there is lost (one sweep at the end of the tick, `rights_dirty`; a bed is
  kept by who may use it or set its lock, the rule that let them lie down, so the sweep after loading takes none). For 60 s
  after parting both sides still open each other's doors, to get out. `CMD_UNSTUCK` gets anybody out of anything: not
  in a fight, 15 s standing still and unharmed, then to the shore with what one carries, once in 30 minutes.
- A holder who is forgotten or decays leaves the base to whoever built most of the rest of it.
- **Refusals** have two more reasons. `REFUSE_LOCKED` (late): using what is locked, or changing something in the 5 s
  after rights moved (`sim_rights_fresh`). `REFUSE_NOT_YOURS` (early): changing what is another's with nothing having
  moved for seconds; a correct client asks `sim_may` and never offers it. `sim_cmd_changes(cmd)` tells the two kinds
  of command apart.

**Griefing** that needs no cheat, and what stands against it (`claim_problem` for the first five):
| Somebody | is stopped by |
|---|---|
| builds into or around another's base | the 3 x 3 squares (16 m) around a base are its holder's ground; a base of 6 pieces and more keeps strangers one square further off; two people's bases never grow into one |
| builds where newcomers arrive or at the climate station | nothing is built within 40 m of the start or at the station |
| fills the world with pieces | 3,000 pieces, 400 machines, 8 bases a person; the last quarter of the tables only for who has under an eighth of that |
| stands in a doorway | a stranger is moved a metre aside when the door closes; a crew mate still blocks it |
| takes what another queued at a station | a station with somebody's work is theirs until they fetched it and closed it, or 5 minutes after the last unit; only they add to it or stop it. Its owner may always open it |
| empties pockets over a base | 64 thrown things of one person lie about at a time; on a stranger's base they lie 90 s; adding to a pile gives it no new hour |
| sets turrets, spikes, mines at people | they look at players only with pvp on, and never at the owner's crew |
| burns or blasts a base | nothing breaks another's piece with raze off; with it, razing is a fight |
| makes noise at a base to call raiders | heat is for the noise of the base's own people and machines (`noise_by`); a turret's shot at a player is that player's noise |
| pokes somebody for ever so that they cannot leave | the body's last tick is fixed when they disconnect |
| walls somebody in, or leaves them in a locked house | players pass through each other, doors open 60 s after parting, `CMD_UNSTUCK` |
Not stopped: a ring of walls outside the claim (unstuck helps the one inside, the base stays reachable only through
it), luring creatures to a base, a base owner taking a guest's work out of their own station.

**The ending** is shared: `sim->climate_by[5]` keeps who brought each part (person, name as it was, tick).

**What the server calls:** `sim_set_secret`, `sim_go_online`, set `players[0].id` to the host's key (a record without
a key is never handed to one), then per connection `sim_player_join` / `sim_player_logout` (or `sim_player_leave` to
kick); per tick `sim_tick` with `CMD_LOCK`, `CMD_CREW` (`cmd.text` is the crew's name), `CMD_UNSTUCK` among the
commands; `sim_copy_state` + `sim_save`, `sim_load`. Clients need, to offer only what is allowed: owner and lock of
pieces, holder of bases, their own person, crew and the crews' names, and `EV_LOCK`, `EV_CREW`, `EV_PLAYER_GONE`.

## Multiplayer screens
- `ui/online.c` draws them, `ui/online_data.c` (addresses, `multiplayer.cfg`, chat log, error texts) and `ui/textedit.c`
  have no graphics and are tested by `make test-online_ui`. `app/lobby.c` asks servers how they are, on a socket and
  with a key of its own, so asking tells nobody who the player is.
- The screens read one struct, `online_now` (`ui/online.h`), filled once a frame by `online_feed_frame` in `app/online.c`.
  What is empty there is not shown. Chat comes in through `online_heard`; the server sends a player's own line back too.
- Texts from the network pass `text_clean` before anything keeps them: one line, only letters the font has.
- `ui.demo` puts made-up data into the same struct (`ui/online_demo.c`).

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
  number, an index that cannot exist, a place 10 m beyond reach, a flood, changing what has long been another's),
  `late == 1` is what delay explains (dead, gone, too far, out of sight, not open, locked). The sim only reports;
  judging players is `server/guard`.
- Dice: the map comes from `seed`, which every client knows. Everything rolled while playing comes from `secret`
  (`sim_set_secret` right after `sim_create`, `sim_stir` for fresh randomness now and then); a game of one's own and old
  saves have secret = seed. The secret is in the save file and in nothing that is sent: not in events, not in refusals.
  The generator is PCG32, which is not made to withstand somebody who watches enough rolls: hence `sim_stir`.

## Material from the chests
Crafting, building, upgrading and repairing take from the bag, then from the chests around: storage within 40 m of the
player, at most 32 chests, nearest first. `stock_chests` in `common/sim/stock.c` says which count, for the simulation, the
server that tells a client of them and the screens alike. Online the chest stands in a base of theirs or their crew's and
its lock lets them use it; the holder of a base may open a crew mate's private chest, but nothing is taken from it by
itself. Chests are kept in squares of 40 m, so that finding those around does not depend on how many the world has.
Orders are carried out one after another, so two crafters never get the same stack.

## Save
Chunks with tag, size and checksum. Version 3 has one `PERS` chunk per person (the record, and the player in their slot
or put away), a `CREW` chunk, holders of bases, locks of pieces, whose work a station holds, who threw a drop, who
brought the climate parts. What is counted or follows from the rest is not saved; every load ends with the sweep of
who owns what. Version 2 (one `PLR2` chunk per slot) still loads: everybody is the person of their slot, whoever's
piece comes first holds a base, people who built in one base become a crew ("Crew 1"), beds are private, decay is off.
Version 1 still loads: its player is person 0 and owns everything built, the secret is the seed. Whatever a file
says is checked and mended (`mend_people`); `tests/test_rules.c` and `tests/test_save.c` damage files of all three
versions, with the sums made right, and play what is let in. The file holds the secret: it is not for clients.

Version 5 says which map the world is (`world_map`): four bytes at the end of the `HEAD` chunk, behind seed, tick,
content hash and time, so `save_peek` knows what to make before anything is loaded. Files of versions 1 to 4 are
`MAP_REGION`, the only map there was. The weather's fourth byte, a spare one until then, holds the same value: a copy
of the state to save from has no terrain to ask. A file whose map is not the one of the world it is loaded into is
refused like one with another seed. Version 6: the header is 40 bytes and ends with `gen` (u32), which making of the map
the world has (see World). Older files are gen 0.

Trees and rocks: the `NODE` chunk holds only those that are not as the map makes them (felled, cleared, damaged), each
with its number in the layout, its kind and its place; a record whose number no longer fits is found by its place.
Version 4 ends the chunk with the count of nodes the world had when it was written. A file without that count (versions
1 to 3, and a version 4 from before the count) knew the nodes in front of the trees of the woods only. After loading,
every node behind the count that stands in or through something built is cleared away (`nodes_cover_all`,
`NODE_CLEARED`: no stump, no body, back after its usual time once nothing is built there), so that a later version
never grows a tree into a house.

## World
Right-handed, y up, metres. The region spans -2048..2048 on x and z, sea level is y = 0. Yaw 0 looks down -z and grows to the left.
A game day lasts 1440 s. Seasons: Thaw, Scorch, Storm, Frost, six days each. Those are the ids (console, `season_names`);
what is shown comes from `season_name(map, season)`: in the dry basin Bloom, Scorch, Rains, Cool.

The weather knows its map (`weather.map`, `weather_begin`; `weather_init` is the region's) and rolls that map's dice:
`odds[map][season][kind]` and `lasts[map][kind]` in `weather.c`. The region's are what they always were, and its recorded
game and hashes hold them to it. The dry basin is fair three quarters of the time, has rain in the Rains (two fifths of
the time) and a little in the Bloom and Cool, a dust storm of 60 to 110 s about once a season, a heat wave only in the
Scorch, and never a blizzard, acid rain or a flood. Its water level never moves (`weather.flood` stays 0: no sea, and
neither rain nor the wet season raise the lake), also when the console calls a flood.

The savanna's climate is made for a bare body (`temperature_tick` in `survival.c`: 15 to 33 degrees at rest, ten less
when soaked, wind chill only below 20): its air is never below 22 nor above 30.5 (32 in its heat wave), its rain cools by 1.5 degrees where
the region's cools by 3, and its heat wave adds 1.5 where the forest's adds 7. So nobody takes cold or heat damage
there, is woken or slowed, in any weather it has, wet or dry, as long as they drink; `tests/test_dry_life.c` runs a
year of its dice over four bodies and four days of a newcomer in every season to hold it to that.

Creatures have numbers of their own for the savanna (`savanna SHARE DAY` in `creatures.def`): the share of their density
that lives there and their `from_day` there. Until that day a kind keeps 700 m from the start (`too_early`), and day 100
is how mutants and heavy scavengers are kept out there until nobody is a newcomer. What does not live in the savanna is
never called in by scouts and never raids there. Later the basin is not empty of danger, only thinner than the Five
Lands: two groups of wildlife are about a player at a time and about one in five of them hunts (one in four at night),
and every place but the start is held by scavengers or scout drones from their day on. `tests/test_dry_life.c` walks
the whole basin on days 10 and 11 to hold it to that. A newcomer has a kit that the content names (`start COUNT` on an item): today a water
bag, four clean water and three jerky beside the torch, which is still found by its rule.

Two maps, both 4096 m and a pure function of seed, map (`world_map`, carried by `terrain.map`) and `gen`: `MAP_REGION`
("Five Lands": coast, desert, forest, highland, marsh, the sea in the south and east), which every world was before
there were others and which must come out bit for bit as it always did (`tests/test_world.c` holds seed 3 to its
hashes), and `MAP_DRY` ("Dry Basin"), where new games start: one biome, the savanna, no sea, an escarpment on all
four sides, and a lake in the middle third that all water runs to. Its water is fresh.

`gen` says which making of a map a world has: 0 up to version 0.4, 1 since (`WORLD_GEN`). It is saved with the world and
never changes, so nobody's base is ever buried by a later version. In gen 1 the Dry Basin's land between carries downs of
10 to 30 m, koppies in three grids (large ones 14 to 47 m) and, where there is room, a third ridge of 50 to 64 m.

**Caves** (gen 1, `common/world/caves.c`) are air under the ground. A cave shape names boxes of air; where the hill's surface
runs through one, grown by 0.3 m, there is no ground, for the picture, for rays and for bodies alike. Below the surface
everything else is rock. The hole is drawn up to 200 m and is gone by 240 m; from further away the ground is whole and
dark where the mouth is. Light and the sun get in through the mouth only. `terrain_floor` is the ground for whatever may
be inside a cave: the cave's floor in it, the surface everywhere else, and what gets into the rock comes up to the
surface. `caves_place` puts 14 on a map, at least 640 m apart, with 1.5 m of ground over their rock and a level court cut
before each mouth; the one nearest to the start never has a lair. What lies in them comes last in the lists of the layout.
Lairs (`spawn_in_caves`) keep the first days' rules, and nothing wider than 0.6 m lives in one: a bear gets stuck. Only a
campfire, a bedroll and a wooden chest are built there. `tests/test_cave_worlds.c` walks every cave of 20 worlds a map.

The height and lean of rocks, logs and outcrops follow from the ground (`node_up`): they lean with the slope up to 20
degrees and are dug in until no lower edge shows. Saves know nodes by number, type, x and z only, so this holds in worlds
of any age. `tests/test_rocks.c` holds twenty worlds of each gen to it.

The dry country (`shape_dry` in `terrain.c`, parameters in `dry_land`, all by the seed): a lake of 200 to 350 m on a
plain 1 to 6 m above the water that reaches out in a lobe along each main bed and leaves bays of dry ground between
them; on one side a range of rocky hills of 100 to 140 m, left and right of it mesa country and a dune field, on the
side of the widest gap a lower back of rock of 50 to 70 m; between all of these land of 15 to 40 m with shallow
valleys, groups of koppies and one or two dead level pans of pale sand. The five weights in a sample's splat are
those of these lands (`ZONE_` in `plan.h`), not of biomes. Mesas keep inside the squares of a grid, so they wall
nothing in; the only wall is the rim.

All water lies at the plane y = 0. Three to five main beds (wadis) run to the lake, from the hills, the mesas and down
the widest gaps, each with one to three side arms (`wadis` in `plan.c`: laid out from chosen heads by the cheapest
way, since water finds no way of its own over land this even). A bed holds water for its last 150 to 300 m before the
lake; above that its sandy floor lies just over the plane and dips under it for a pool every 300 to 500 m. On the
plain lie up to sixteen waterholes (`pans`): two or three of 60 to 80 m, small ones at random and in pairs, and as
many more as it takes that nowhere on the plain water is further than 300 m. Their banks stay under 12 degrees. A
flood would raise the plane and fill the beds, but the basin's weather has none. Grass grows within 70 m of open
water and in a fringe along dry beds (`moisture`), in tufts on the plain, and nowhere else; `tests/test_dry.c` holds
twenty seeds to all of this and writes maps of seeds 1, 3 and 7 into the folder `DRY_PICTURES` names.

Everything the game has can be got there: `tests/test_dry_life.c` takes out of the content what the basin lacks
(plants and ores without a savanna density, creatures that do not live there, crates no place of it holds) and asks
`content_validate` the same as of the whole game. Kelp grows in its lake, and ice, which no warm land has, is frozen
in a chemistry lab (`frozen_water`).

Whatever looks like a tree is one. The layout's nodes come in two parts: first what the map scatters and sets down
(`nature` and the steps before `woods` in `populate.c`, 28,600 to 31,200 on ten seeds), then the trees of the woods
(`wood_count`, 31,000 to 36,000): the tall kinds of the decoration (`decor_trees` in `decor.c`) from about head height
on, each where the decoration had it, less those on roads and yards, in or against a prop, a loot spot or another node,
and within 3 m of where one arrives. The second part is always behind the first, so that a node's number in an older
world keeps its meaning; `tests/test_world.c` holds the first part of three seeds to what it was. A new kind of node
goes to the end of `nodes.def` without a density, a new model to the end of `models.def`, or the first part changes.
What is left of the decoration is undergrowth: bushes, saplings, grass. `MAX_NODES` is 98,304; the scatter is still
thinned against `OLD_NODES`. The client draws the trees of the woods as it drew that decoration: in a ring of their own
with the reach and the colours of the tall decoration (`RING_WOOD` in `visual.c`), counted against its budget.

What a tree or a rock gives goes to the bag as far as one can carry it (`carry_max`); the rest lies there as a pile
(`give` in `nodes.c`), so that a big tree never loads anybody beyond the limit. A pile is fetched load by load: E takes
what one has room for, and one more piece whatever it weighs (`take_drop` in `player.c`), so that a single heavy thing
can always be taken. Crafting, crates and trade still load a player as far as they like.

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
