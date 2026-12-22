# ASM Surv

Single-player survival crafting after a climate collapse. Game rules in C23, hot loops and the
[engine](../engine-asm) in x86-64 assembly, Vulkan 1.3, Wayland.

- 4 x 4 km region from a seed: drowned coast, dust desert, dead forest, frozen highland, toxic marsh
- Hunger, thirst, body heat, wetness, toxins, radiation, bleeding, fractures, infection
- 268 items, 255 recipes, 105 researches over five eras, from stone hatchet to plasma rifle
- Materials decide what you get: hardness, flexibility, conductivity, heat resistance. Weapons are built from parts
- 98 building pieces: structure with stability, power, water and item networks, airtight rooms, turrets
- Animals, mutants, scavengers and drones. Raids follow heat and noise
- An ending: repair the climate station

## Build and run

Needs `../engine-asm` on branch `game-features`, `nasm`, `gcc`, `glslc`, `cargo`, and the headers of
Vulkan, Wayland, xkbcommon, PipeWire, libvorbis and libsodium (the network code in `src/net`, see
`docs/net_protocol.md`). `ffmpeg` and `bsdtar` prepare the assets.

```
make assets      # once, downloads about 1.4 GB of pinned CC0 sources
make run
```

Arch package: `cd packing/arch && makepkg`.

## Playing together (first part)

One server owns the world, up to 128 players. So far: joining, seeing each other, walking, building, hitting.
`docs/net_protocol.md` says how, and what is missing.

```
build/asm-surv-server --seed 7                  # dedicated: no window, no sound; --help lists the rest
build/asm-surv --connect HOST[:PORT] --name Ada # join it (UDP port 24642 unless given)
build/asm-surv --host --seed 7                  # play and let up to 8 others join
```

The server's key is made on first start (`~/.local/share/asm-surv/server.key`), the player's too (`identity.key`):
the key is who you are on a server. On the dedicated server `--pvp` and `--raze` allow fights and damage to what others built.

## Controls

| Key | |
|---|---|
| W A S D, Shift, Ctrl, Space | move, run, crouch, jump |
| Mouse left / right | hit or shoot / aim |
| E, F, R, G | use, eat or apply, reload, drop |
| 1 to 8, wheel | hotbar |
| Tab, C, B, N, M | inventory, crafting, building, research, map |
| V | third person |
| F5, F9, F11, F12 | save, load, fullscreen, screenshot |
| key left of 1 | console |

## Console

`help` lists everything, Tab completes. Cheats must be allowed first: `cheats 1`.

- Cheats: `give spawn god noclip tp time weather season research insight heal kill raid climate build.free craft.free place connect crowd`
- Looking inside: `inspect net.dump prof mem stat show.model show.boxes show.nets show.ai show.cull freeze`
- Settings: every `r.* ui.* in.* snd.*` variable, `find r.` shows them, `reset <name>` restores one
- `exec <file>`, `bind <key> <command>`, `alias`, `defs.reload`, `screenshot [file]`
- Measuring: `crowd 40` or `crowd 128` puts dressed people ahead of you; in a script `measure <frames> [name]` prints medians of frame and pass times, see `tools/showcase/crowd.cfg`

## Files

| | |
|---|---|
| `~/.config/asm-surv/config.cfg` | settings, binds |
| `~/.local/share/asm-surv/saves/` | saves, three older copies each |
| `~/.local/share/asm-surv/screenshots/` | F12 |
| `data/*.def` | all content, see `docs/content.md` |

## Tests

```
make test         # rules, content, saves, audio, with address and undefined-behaviour checks
make check-data   # content only
build/asm-surv --bench                          # frame times of every preset
build/asm-surv --headless --seed 7 --exec FILE  # scripted run, see the comment in src/app/main.c
```
