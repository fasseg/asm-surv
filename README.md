# ASM Surv

A survival crafting game after a climate collapse, to play alone or with up to 128 others in one world. You wake up
at an old camp with a torch, a water bag and a little food. Somewhere out there stands a climate station that can
still be repaired.

![A finished base in the evening](docs/screenshots/base_dusk.jpg)

- **Two maps, new for every seed:** the Dry Basin, 4 x 4 km of warm savanna around a lake, where new games start, and
  the Five Lands of drowned coast, dust desert, dead forest, frozen highland and toxic marsh
- **Alone or together:** up to 128 players on a dedicated server, or host a world for friends from the menu
- **A body that needs care:** hunger, thirst, body heat, wetness, toxins, radiation, bleeding, fractures, infection
- **Crafting where the material counts:** 269 items and 256 recipes. Hardness, flexibility and conductivity decide what
  you get, and weapons are built from parts
- **105 researches in five eras,** from the stone hatchet to the plasma rifle
- **98 building pieces** with stability, power, water and item networks, airtight rooms and turrets
- **Animals, mutants, scavengers and drones.** Raids follow heat and noise
- **People who differ:** men and women with their own faces, skin, hair and clothes, who wave, cheer, sit on chairs
  and sleep in beds
- **An ending**

The rules are written in C23. The hot loops and the [engine](engine) are x86-64 assembly, drawing with Vulkan 1.3 on Wayland or X11.

## Download

<!-- release: written by packaging/release.sh -->
**Version 0.4.1-1** lies at `ftp://lallafa.objecthunter.net/0.4.1-1/`:

| File | Size | SHA-256 |
|---|---|---|
| `asm-surv-0.4.1-1-x86_64.pkg.tar.zst` (the game) | 3.78 GB | `1236852830127be762a232ee39e94bf551baa96f4a33b346cbabff35eabb474d` |
| `asm-surv-server-0.4.1-1-x86_64.pkg.tar.zst` (the dedicated server) | 0.69 MB | `76a482dc430606610f135e1b5fd64283f346f3c558f0273b5d1be29cbecc54e7` |
| `asm-surv-0.4.1-1.flatpak` (the game as a Flatpak) | 3.19 GB | `dcc9f8c2995d3f2920a0ae916b0533586a17a66aa3bfaa450b666f5fdd117669` |
<!-- /release -->

It is an early test version; what it needs stands under [What you need](#what-you-need). On Arch Linux each of the two
packages has a `PKGBUILD` here that downloads it, checks it against its hash and installs it. The Flatpak is for
[Steam Deck](#steam-deck) and every other Linux: `flatpak install --user ./asm-surv-*.flatpak`.

```
mkdir asm-surv-bin && cd asm-surv-bin                    # the game
curl -O https://raw.githubusercontent.com/fasseg/asm-surv/main/packaging/arch-bin/asm-surv-bin/PKGBUILD
makepkg -si

mkdir asm-surv-server-bin && cd asm-surv-server-bin      # the dedicated server
curl -O https://raw.githubusercontent.com/fasseg/asm-surv/main/packaging/arch-bin/asm-surv-server-bin/PKGBUILD
makepkg -si
```

FTP is not encrypted: trust a download only when its hash is the one on this page. The `PKGBUILD`s come from here
over an encrypted connection and hold the hashes, so `makepkg` does the check by itself. By hand it is
`sha256sum asm-surv-*.pkg.tar.zst`, then `sudo pacman -U` with the files.

## Pictures

**The base from inside**

<img src="docs/screenshots/base_living.jpg" alt="Living room of concrete" width="49%"> <img src="docs/screenshots/base_workshop.jpg" alt="Workshop of scrap metal" width="49%">

**Sites**

<img src="docs/screenshots/site_drowned.jpg" alt="Drowned houses" width="49%"> <img src="docs/screenshots/site_bunker.jpg" alt="Bunker in the desert" width="49%">
<img src="docs/screenshots/site_hospital.jpg" alt="Hospital" width="49%"> <img src="docs/screenshots/site_radio_tower.jpg" alt="Radio tower" width="49%">
<img src="docs/screenshots/site_climate_station.jpg" alt="Climate station in the highland" width="49%"> <img src="docs/screenshots/site_gas_station.jpg" alt="Gas station" width="49%">

**Research, crafting, building, map**

<img src="docs/screenshots/research.jpg" alt="Research tree" width="49%"> <img src="docs/screenshots/crafting.jpg" alt="Crafting window" width="49%">
<img src="docs/screenshots/building.jpg" alt="Building menu" width="49%"> <img src="docs/screenshots/map.jpg" alt="Map of the region" width="49%">

**Out there**

<img src="docs/screenshots/mutants.jpg" alt="Mutants at the factory" width="49%"> <img src="docs/screenshots/title.jpg" alt="Title screen" width="49%">

**People**

<img src="docs/screenshots/people.jpg" alt="Survivors in different gear" width="49%"> <img src="docs/screenshots/wave.jpg" alt="A survivor waves" width="49%">

## What you need

| | |
|---|---|
| System | Linux on x86-64 with Wayland or X11, and PipeWire |
| Processor | with AVX2 (x86-64-v3) |
| Graphics | Vulkan 1.3, **8 GB of video memory** |
| Disk | about 5.2 GB for the game. Building the assets also needs about 3 GB of downloads and several GB of cache |

Measured on an Intel Arc 140T at 2560 x 1440: Low 134, Medium 88, High 65, Ultra 42 frames per second. With 128 people in view Low stays at about 90.

## Build

Install these first. The names are those of Arch Linux, other distributions call the headers `-dev` or `-devel`:

| For | Packages |
|---|---|
| Compiling | `base-devel` `nasm` `shaderc` `spirv-tools` `rust` |
| Graphics and input | `vulkan-headers` `vulkan-icd-loader` `wayland` `libxkbcommon` `libxkbcommon-x11` `libxcb` |
| Sound and network | `libpipewire` `libvorbis` `libsodium` |
| Preparing assets | `ffmpeg` `libarchive` `curl` |

Then:

```
make assets      # once: downloads pinned, freely licensed sources, builds models, textures and sounds
make run         # builds engine and game, starts it
```

`make assets` needs a lot of memory, because it works on many large textures at once. With 16 GB or less free, let it do
fewer at a time: `RAYON_NUM_THREADS=4 make assets`. Later runs only rebuild what changed.

**Arch packages:** run `makepkg` in `packaging/arch`. It makes two packages, each complete by itself: `asm-surv`, the
game with a menu entry, and `asm-surv-server`, the dedicated server with its systemd service. Set
`ASSETS=/path/to/assets/download` to use sources you already have, and `PAK=/path/to/build/assets` as well to pack a
`game.pak` and `sounds/` that are already built. `packaging/arch-bin/asm-surv-bin` and
`packaging/arch-bin/asm-surv-server-bin` install the same two packages as they lie on the FTP server, without
building: `makepkg -si` there.

**Flatpak:** `packaging/flatpak/build.sh` makes one `.flatpak` file from the committed source and a `game.pak` and
`sounds/` that are already built. It needs `flatpak-builder` and, from Flathub, `org.freedesktop.Platform` and
`org.freedesktop.Sdk` 26.08.

**A release:** `packaging/release.sh 0.4.0-1` builds both, tags the source, uploads everything and pushes.

## Steam Deck

The Flatpak is made for it. In Desktop Mode, with the file on the Deck:

```
flatpak install --user ./asm-surv-*.flatpak      # fetches the runtime from Flathub, so be online
```

1. Start ASM Surv once from the menu, under Games.
2. In Steam choose *Games, Add a Non-Steam Game* and tick ASM Surv. It is then in the library in Game Mode too.
3. The game knows no gamepads yet. In Game Mode open its controller settings and take the template
   *Keyboard (WASD) and Mouse*. Then give the keys you need most a button of their own, the ones on the back for
   example: E use, Tab inventory, C crafting, B building, F eat, Ctrl crouch, T run on by itself. Wheel up and down goes through the hotbar.
4. Steam + X opens the keyboard for names and chat.

It takes the whole screen by itself in Game Mode. Medium, the default, uses about 2 GB of video memory at the Deck's
1280 x 800, High almost 6 GB. Saves lie in `~/.var/app/io.github.fasseg.asm-surv/data/asm-surv/saves`.

## Your first hour

The [player manual](docs/manual.md) explains everything. In short:

1. Pick up branches, stones, flint and plants with **E**. Small dots mark them, and enough for the first tools lies around the camp. The box on the right counts what is still missing.
2. Craft a stone hatchet (**C**), take it in your hand (**1** to **8**) and fell two or three trees.
3. Place a campfire (**B**, Production) and boil water. Don't drink from ponds.
4. Build a small wooden hut around the fire before it gets dark, about ten minutes after the start. Sleep in a bedroll.
5. Dismantle one of each thing you can make. That gives insight for research (**N**).
6. Kiln, then forge, then electricity. Make fur clothes before the first Frost on day 19.
7. The blue marker leads to the climate station. It takes one part from each era.

| Key | | Key | |
|---|---|---|---|
| W A S D, Shift, Ctrl, Space | move, run, crouch, jump | Tab, C, B, N, M | inventory, crafting, building, research, map |
| Mouse left, right | hit or shoot, aim | 1 to 8, wheel | hotbar |
| E, F, R, G | use, eat or apply, reload, drop | V, X | third person, wave (hold for more emotes) |
| F5, F9 | save, load | F11, F12 | fullscreen, screenshot |
| T | run on by itself | Middle click | split a stack |

The key left of 1 opens the console. With others, **Enter** opens the chat holding **Tab** shows who is here, **O** opens your crew and **L** changes who may use the door or crate you look at.

## Playing together

Up to 128 players in one world: found crews, share doors, crates and machines, trade, fight if the host allows it. One
server owns the world and decides everything. It is tested with bots and two real games on one machine, not yet with
many people over the internet, and the network code has had no independent security review: get one **before you open
a server to strangers**. `docs/net_protocol.md` says how it works and what is missing, `docs/cheating.md` how cheaters
are found.

```
build/asm-surv-server --seed 7                  # dedicated: no window, no sound; --help lists the rest
build/asm-surv-server --seed 7 --map region     # the older map of five lands instead of the dry basin
build/asm-surv --connect HOST[:PORT] --name Ada # join it (UDP port 24642 unless given)
build/asm-surv --host --seed 7                  # play and let up to 8 others join
```

In the game all of this is under **Multiplayer** on the title screen: address, favourites, servers in the local
network, and hosting a new world or a save. A router needs its UDP port forwarded before friends elsewhere can join.

The server's key is made on first start (`~/.local/share/asm-surv/server.key`), the player's too (`identity.key`):
the key is who you are on a server. On the dedicated server `--pvp` and `--raze` allow fights and damage to what others built.

The dedicated server keeps its world in `world.sav` beside its key (`--world FILE`): loaded on start, written every
five minutes and when the server is stopped with Ctrl-C or `SIGTERM`; `world.sav.1` to `.3` are the ones before.
Next to it lie `bans.txt`, `guard.dat` and `cases.jsonl`. For a server open to strangers:

```
build/asm-surv-server --name "Shore" --admins admins.txt --decay 30 --newcomers 8
```

- `--admins FILE`, `--wardens FILE`: a line of 64 hex digits per key (the game logs one's own as "this game's key").
  Admins type the console's cheats and `kick PLACE`, `ban PLACE|NUMBER|KEY`, `unban NUMBER|KEY`, `bans`, `cases`,
  `case N`, `clear N` in their own console (the key left of 1); the players screen has kick and ban as buttons. Wardens are sent
  the guard's cases and are players in all else.
- `--decay DAYS`: what somebody built falls to ruins when nobody of their crew came for that long. Off by default.
- `--newcomers N`: keys never seen here that one address may bring in a day (8), so that nobody fills the server's
  4,096 records of people with made-up players.

The `asm-surv-server` package brings a systemd service that runs the server as a user of its own, locked in its folder. Options stand in
`/etc/asm-surv/server.conf`, the world in `/var/lib/asm-surv`. As root:

```
systemctl enable --now asm-surv-server      # start it, now and at every boot
systemctl restart asm-surv-server           # after changing options; the world is saved first
journalctl -u asm-surv-server -f            # who comes, who goes, what the guard finds
```

`make load-test` puts 128 bots on a server on this machine, cheats among them, and reports ticks, traffic, memory and
whom the guard found (`LOAD_TIME=1800` for half an hour).

## Console

`help` lists everything, Tab completes. Cheats must be allowed first: `cheats 1`.

- Cheats: `give spawn god noclip tp time weather season research insight heal kill raid climate build.free craft.free place connect crowd`
- `ui.demo 1` fills the multiplayer screens with made-up people and servers; `ui.demo error 5`, `ui.demo key`, `ui.demo chat`, `ui.demo crowd 40`
- Looking inside: `inspect net.dump prof mem stat show.model show.boxes show.nets show.ai show.cull freeze`
- `--gen 0` with `--seed N` starts a world on the ground of versions up to 0.4
- `cave [number [out side up turn pitch]]` goes to a cave: metres in front of its mouth (less than 0: inside), to the side and above its floor, turned by degrees; without arguments it lists them. `cave.air 0` leaves the ground whole over them, to compare
- `new [seed] [dry|region]` starts a game on a map, `map` says which map and world this is
- Settings: every `r.* ui.* in.* snd.*` variable, `find r.` shows them, `reset <name>` restores one
- `exec <file>`, `bind <key> <command>`, `alias`, `defs.reload`, `screenshot [file]`
- Measuring: `crowd 40` or `crowd 128` puts dressed people ahead of you; in a script `measure <frames> [name]` prints medians of frame and pass times, see `tools/showcase/crowd.cfg`

## Your files

| | |
|---|---|
| `~/.config/asm-surv/config.cfg` | settings, binds |
| `~/.config/asm-surv/multiplayer.cfg` | your name, servers and their keys, muted players; passwords only if you said so |
| `~/.local/share/asm-surv/saves/` | saves, three older copies each |
| `~/.local/share/asm-surv/screenshots/` | F12 |

## Tests

```
make test         # rules, content, saves, audio, network, with address and undefined-behaviour checks
make test-engine  # the engine's own suites, need a Vulkan driver
make check-data   # content only
make bench-sim    # what a tick costs with 128 players
build/asm-surv --bench                          # frame times of every preset
build/asm-surv --headless --seed 7 --exec FILE  # scripted run, see the comment in client/linux-x86_64/app/main.c
```

The pictures of the sites and the base are made by the scripts in `tools/showcase/`.

## Where things are

| Folder | |
|---|---|
| `engine/` | the Vulkan engine in assembly, with its own [README](engine/README.md) |
| `client/linux-x86_64/` | window, menus, sound, the player's side of the network |
| `server/` | dedicated server, what each player gets to know, cheat protection |
| `common/` | world, physics, rules, shared network code, and `common/data/` with all content |
| `tools/`, `assets/` | asset builder, list of sources with checksums |
| `docs/` | [manual](docs/manual.md), [design](docs/design.md), [content files](docs/content.md), [network](docs/net_protocol.md), [cheating](docs/cheating.md) |

## Licence

All rights reserved. Models, textures, sounds and music come from free sources, see [CREDITS](assets/CREDITS.md).
