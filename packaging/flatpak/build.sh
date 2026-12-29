#!/usr/bin/env bash
# Builds the Flatpak of the committed source and packs it into one file for `flatpak install`.
#   PAK=/path/to/build/assets        game.pak and sounds/, already built. Default: build/assets
#   ASSETS=/path/to/assets/download  for the fonts' licences. Default: assets/download
#   OUT=/path                        where the file goes. Default: build/release/flatpak
# Needs flatpak-builder and org.freedesktop.Platform and .Sdk 26.08 from Flathub, about 25 GB of disk while it works.
set -euo pipefail
cd "$(dirname "$0")/../.."
readonly id=io.github.fasseg.asm-surv
pak=$(realpath "${PAK:-build/assets}") assets=$(realpath "${ASSETS:-assets/download}")
out=${OUT:-build/release/flatpak}
[[ -r $pak/game.pak && -d $pak/sounds && -d $assets/fonts ]] || { echo "needs game.pak and sounds/ in PAK, and fonts/ in ASSETS"; exit 1; }
mkdir -p "$out"; out=$(realpath "$out")
version=$(sed -n 's/^pkgver=//p' packaging/arch/PKGBUILD)-$(sed -n 's/^pkgrel=//p' packaging/arch/PKGBUILD)

work=$PWD/build/flatpak
rm -rf "$work/source" "$work/assets"
mkdir -p "$work/source" "$work/assets/licenses"
git archive HEAD | tar -x -C "$work/source"
cp "$work/source/packaging/flatpak/$id.yml" "$work/"
cp --reflink=auto "$pak/game.pak" "$work/assets/"
cp -R --reflink=auto "$pak/sounds" "$work/assets/"
cp "$assets"/fonts/*-OFL.txt "$work/assets/licenses/"

cd "$work"
flatpak-builder --user --force-clean --disable-rofiles-fuse --state-dir=state --repo=repo app "$id.yml"
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo repo "$out/asm-surv-$version.flatpak" "$id"
# Does it unpack again? One object of 5 GB is much to ask of the format
rm -rf check
ostree init --repo=check --mode=bare-user-only
flatpak build-import-bundle check "$out/asm-surv-$version.flatpak"
rm -rf check
ls -l "$out/asm-surv-$version.flatpak"
