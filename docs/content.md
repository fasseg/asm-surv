# Content files

`common/data/*.def`, one file per kind. Format: `common/core/def.h`. Loader: `common/sim/content.c`. `make test-content` loads and validates everything.
Files may refer to each other in any order. Unknown ids, keys, names and out-of-range numbers are errors with file and line.
A key may appear once unless marked *repeats*. Name lists (stats, slots, stations, devices...) are the arrays in `content.c`.

## material
`name`, `class` CLASS... (none: matches no class ingredient, used for raw ore and hide), `hardness flexibility conductivity heat_resist density insulation` 0..10, `color` r g b (linear).

## model
`box` cx cy cz hx hy hz, *repeats*. `lies` (no value): scenery of this model lies on the ground as it slopes, like wrecks and barriers, instead of standing upright.

Caves are planned in `tools/assets/src/models/cave_plan.rs`. `assets caves boxes` prints their entries for `models.def`,
`assets caves shapes` prints `common/world/cave_shapes.c`, `assets caves map` shows the plans. Change the plan and make
both again; a test compares them.

## item
- `name`, `desc`, `kind`, `era`, `model`, `weight` (kg)
- `material`: fixed material, the stats are then final. Without it the crafter's `role` input decides, and the stats are scaled by that material.
- `wear` SLOT for wearables, `part` SLOT for parts, `teaches` RESEARCH for blueprints.
- `start` COUNT: so many of it every newcomer has in the bag (the kit: water bag, clean water, jerky). The torch comes by a rule of its own.
- `attack` none melee bow gun beam throw, `damage_type`, `ammo` ITEM. A gun or beam without ammo needs `energy_use` and `slot cell required`.
- `slot` SLOT optional|required, *repeats*: what parts a modular item takes.
- Every stat in `ITEM_STATS` is a key. Units: metres, seconds, m/s, degrees, kg, `rate` attacks per second, `penetration` share of armour ignored, `noise` metres it carries, `durability` uses.
  Worn: `armor water dust toxin radiation` percent, `cold heat` degrees, `speed` m/s added, `carry` kg. Parts add their stats. A cell's `magazine` is its charge.
- `scale` STAT FACTOR, *repeats*: a part multiplies the finished item.
- `food drink heal stamina cure_toxin cure_radiation cure_infection stop_bleeding` points of 100, `warmth` degrees, `splint` 1, `spoil_hours` game hours, `fuel` seconds. Fuel of 3600 or more is for reactors only.
- `salvage` ITEM COUNT, *repeats*, up to 4. Default: half the exact inputs of the first recipe that makes it.
- `fills` ITEM and `holds` N for a vessel: E at open fresh water with it in the hand puts that item into the bag, up to N for each vessel carried.
- `insight` when first taken apart. Default by era: 3 6 10 16 24, blueprints 0.
- `stack` default: material 100, component 50, part 10, consumable and misc 20, ammo 100, else 1. `glyph` and `color`: fallback icon, default initials and the material's colour.

## recipe
- `station` NAME [TIER] (tier 1 unless given), `temperature` Celsius the station must reach, `power` watts while running, `seconds`, `skill`, `research` (none: known from the start), `name` (default: the first output's).
- `input` ITEM COUNT or `input any CLASS+CLASS COUNT`, then `hardness N`, `flexibility N`, `conductivity N`, `heat_resist N`, `insulation N` as minimums and `role` for the input that decides the material. *Repeats*, up to 6. Classes only match items of kind material.
- `output` ITEM COUNT, *repeats*, up to 3.
- `assembles 1`: the inputs are parts and stay attached. One per slot, up to 5.

## research
`name`, `desc`, `era`, `column` 0..7, `cost` insight, `needs` ID... (up to 4), `blueprint_only 1`.
The station tier needed equals the era: stone 0 (none), scrap 1, industrial 2, electronic 3, fusion 4.

## piece
- `name`, `desc`, `model`, `shape`, `tier` wood scrap concrete composite, `category` structure production power water storage defence comfort, `research`, `upgrade_to` PIECE
- `cost` ITEM COUNT, *repeats*, up to 5. No cost: the player cannot build it (the climate core).
- `hp`, `load`, `strength`, `resist` TYPE SHARE..., `weather_resist` 0..1, `airtight needs_ground needs_support` 0|1
- `device`, `station` NAME [TIER] with `device station`, `slots` up to 32, `max_temperature`, `heat` watts
- `power` watts, + makes, - uses (stations: idle use, the recipe's comes on top), `power_store` Wh, `water` litres per minute, `water_store` litres
- `light_radius`, `light_color`, `range`, `noise`, `item_rate`

## creature
`name mind model weapon_model loot biomes attack damage_type flying hp speed run_speed damage attack_rate attack_range sight hearing radius length` (from its middle to its nose) `height scale from_day` (before that day it stays in its biomes and 700 m from the start) `savanna` SHARE DAY (in the savanna: that share of `density`, and that `from_day`; 0 for either: as elsewhere; day 100, the most, keeps it 700 m from the dry basin's start for a hundred days; a kind without `savanna` in `biomes` never comes there, not called by scouts and not in raids) `group density` (per km2) `raid_cost night_factor resist bleed infect poison` (chance per hit) `tint`

## node
- `name model stump_model grounds`, `density` per hectare for coast desert forest highland marsh savanna (five numbers: none in the savanna; only the sixth may change without moving every node of the Five Lands), `min_height max_height max_slope min_scale max_scale`, `respawn_hours`
- `pickup 1`: taken whole by hand. Otherwise `tool` chop mine cut dig hammer and `min_power`; 0 also yields slowly to bare hands. Weak material and quality cost a tool up to a quarter, so keep `min_power` below 0.75 of the intended tool. `branches 1`: E breaks off a stick by hand, down to half of its `hp`.
- `hp` counts down by the tool's power. `yield` ITEM COUNT per point of power (up to 4), `finish` ITEM COUNT with the last hit (up to 3). *Both repeat.*
- The sum per biome must stay below 26.8, the limit for 45,000 nodes.

## loot
`model`, `rolls` MIN MAX, `drop` ITEM MIN MAX WEIGHT, *repeats*, up to 16. `creature_*` tables are dropped on death. Tables named like a model are its plain contents, the others are POI themes.

## Validation
`content_validate` plays the game from an empty start: with loot, without loot (blueprints aside), and with 24 random research orders. It reports whatever cannot be reached, plus missing sources, models, upgrades, ammunition and materials.
