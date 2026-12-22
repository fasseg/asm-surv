# Design

## Rules
- C23, 4 spaces, `const` where possible, short comments that explain why. Simulation code never allocates per tick.
- `src/core`, `src/world`, `src/phys` and `src/sim` must not include engine, audio or UI headers.
- The simulation is deterministic: only `sim->rng`, no clocks, no pointers in decisions, no uninitialised padding in saved structs.
- Content lives in `data/*.def`. No item, recipe or piece ids in C, except the few a rule truly needs.
- Tests are `tests/test_<name>.c` with a `main` that returns non-zero on failure, run by `make test-<name>` under ASan and UBSan.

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
`data/models.def` lists every model name and its collision boxes. The game pak has a mesh set for each name.
Handheld models have the grip at the origin and point to -z. Creatures stand on the origin and face -z.
Rig clip names: `idle walk run attack hit die`, and for `char_survivor` also `jump swing aim shoot crouch`.
