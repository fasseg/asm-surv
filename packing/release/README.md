# ASM Surv, alpha 0.1

A survival crafting game after a climate collapse, to play alone or with up to 128 others in one world. You wake up
at an old camp with a torch, a water bag and a little food. Somewhere out there stands a climate station that can
still be repaired.

This is the first test version, for Arch Linux. Source, manual and pictures:

- Project: https://github.com/fasseg/asm-surv
- Player manual: https://github.com/fasseg/asm-surv/blob/main/docs/manual.md
- Problems and wishes: https://github.com/fasseg/asm-surv/issues

## Files

| File | What | Size | SHA-256 |
|---|---|---|---|
| `asm-surv-0.3.0-1-x86_64.pkg.tar.zst` | the game | 3.44 GB (5.2 GB installed) | `9f2ca40e47c81a05f1bc38255315a3613379a5f7307facb44a50c2f705ab23ed` |
| `asm-surv-server-0.3.0-1-x86_64.pkg.tar.zst` | the dedicated server | 0.55 MB (1.3 MB installed) | `34f597a4e4fefc3164ad0761e40a467758ebc27dc8c411b37d0538db30a7bb53` |
| `SHA256SUMS` | the hashes of the two packages, for `sha256sum -c` | | |

Alpha 0.1 is package version 0.3.0. Each package is complete by itself: the game needs no server package to host a
world for friends, and the server needs neither the game nor a graphics card.

## What you need

| | |
|---|---|
| System | Arch Linux on x86-64 with Wayland and PipeWire |
| Processor | with AVX2 (x86-64-v3) |
| Graphics | Vulkan 1.3, 8 GB of video memory |
| Server | any x86-64-v3 machine; UDP port 24642 reachable for the players |

## Install

**With a PKGBUILD,** one for the game and one for the server. Each downloads its package from this server, checks
its hash and installs it as `asm-surv-bin` or `asm-surv-server-bin`. The PKGBUILDs lie in the project on GitHub,
which comes over an encrypted connection, and they are what holds the hashes:

```
mkdir asm-surv-bin && cd asm-surv-bin                    # the game
curl -O https://raw.githubusercontent.com/fasseg/asm-surv/main/packing/arch-bin/asm-surv-bin/PKGBUILD
makepkg -si

mkdir asm-surv-server-bin && cd asm-surv-server-bin      # the dedicated server
curl -O https://raw.githubusercontent.com/fasseg/asm-surv/main/packing/arch-bin/asm-surv-server-bin/PKGBUILD
makepkg -si
```

**By hand:**

```
curl -O ftp://lallafa.objecthunter.net/alpha-0.1/SHA256SUMS
curl -O ftp://lallafa.objecthunter.net/alpha-0.1/asm-surv-0.3.0-1-x86_64.pkg.tar.zst
curl -O ftp://lallafa.objecthunter.net/alpha-0.1/asm-surv-server-0.3.0-1-x86_64.pkg.tar.zst
sha256sum -c --ignore-missing SHA256SUMS
sudo pacman -U asm-surv-0.3.0-1-x86_64.pkg.tar.zst asm-surv-server-0.3.0-1-x86_64.pkg.tar.zst
```

Give `pacman -U` the downloaded files, not the address: the packages are not signed, and pacman takes unsigned
packages only from a local file. If an older `asm-surv` (0.1 or 0.2) is installed, install both packages in one
command, because the server used to be part of the game's package.

## Check what you downloaded

FTP is not encrypted, so somebody between you and this server could change a file and `SHA256SUMS` with it. The same
hashes stand in the README of the project on GitHub, which comes over an encrypted connection. Compare with those:

```
sha256sum asm-surv-0.3.0-1-x86_64.pkg.tar.zst asm-surv-server-0.3.0-1-x86_64.pkg.tar.zst
```

Each `PKGBUILD` on GitHub holds its package's hash as well, and `makepkg` refuses a download that does not match it.

## Play

```
asm-surv                                    # the game; it is also in the menu of the desktop
asm-surv --connect HOST[:PORT] --name Ada   # join a server right away (UDP port 24642 unless given)
```

New games start in the Dry Basin, a warm savanna around a lake that is kind to newcomers. Joining and hosting are
under **Multiplayer** on the title screen. The key left of 1 opens the console, `help` lists its commands.

## Run a server

```
sudo systemctl enable --now asm-surv-server     # start it, now and at every boot
journalctl -u asm-surv-server -f                # who comes, who goes
```

- Options stand in `/etc/asm-surv/server.conf` (`asm-surv-server --help` lists them); restart the service after a change.
- The world, the server's key and its ban list lie in `/var/lib/asm-surv`. The world is written every five minutes
  and when the service stops.
- Admins: put their keys, one line of 64 hex digits each, into a file everybody may read, for example
  `/etc/asm-surv/admins.txt`, and add `--admins /etc/asm-surv/admins.txt` to the options. The game shows a player's
  own key as "this game's key" in its console and on the terminal it was started from.
- A router in front of the server has to forward UDP port 24642.

## Known limits of this alpha

- The network code has had no independent security review. Run a server for people you know, not for strangers.
- Worlds of this version may not load in the next one: the Dry Basin's land is still being worked on.
- Raids have not been tried on the Dry Basin yet.
- Tested on one machine so far (Intel Arc graphics); other graphics cards are what this test is for.

## Remove

```
sudo pacman -R asm-surv-bin asm-surv-server-bin     # or asm-surv asm-surv-server when installed by hand
```

Your saves, settings and key stay in `~/.local/share/asm-surv` and `~/.config/asm-surv`, a server's world in
`/var/lib/asm-surv`.
