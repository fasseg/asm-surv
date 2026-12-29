#!/usr/bin/env bash
# A whole release with one command: Arch packages, Flatpak, git tag, upload, the folder on the FTP server, GitHub.
#   packaging/release.sh 0.4.0-1       the version with its package release; the folder on the FTP server has that name
# Asks before it publishes and before it pushes; sudo on the server asks for its password here. After an error or a
# "no" run it again with the same words: what is built or uploaded already is kept.
#   PAK=/path/to/build/assets        game.pak and sounds/, already built
#   ASSETS=/path/to/assets/download  for the fonts' licences
#   SSH_HOST=lallafa  FTP_DIR=/srv/ftp    where ssh and scp go, and the FTP server's root there
#   FTP_HOST=lallafa.objecthunter.net      its public name, for the addresses everybody downloads from
set -euo pipefail
cd "$(dirname "$0")/.."

say() { printf '\n\e[1m== %s\e[0m\n' "$*"; }
die() { printf '\e[31m%s\e[0m\n' "$*" >&2; exit 1; }
ask() { local a; read -rp "$1 [y/N] " a; [[ $a == [yY]* ]]; }

version=${1:-}
host=${SSH_HOST:-lallafa} ftp=${FTP_DIR:-/srv/ftp} site=${FTP_HOST:-lallafa.objecthunter.net}
arch=packaging/arch/PKGBUILD metainfo=packaging/flatpak/io.github.fasseg.asm-surv.metainfo.xml
now=$(sed -n 's/^pkgver=//p' $arch)-$(sed -n 's/^pkgrel=//p' $arch)
[[ $# == 1 && $version =~ ^[0-9]+(\.[0-9]+)*-[0-9]+$ ]] || die "Usage: $0 0.4.0-1        (the last version was $now)"
pkgver=${version%-*} pkgrel=${version##*-} tag=v$version
stage=build/wt/stage/build/assets
pak=$(realpath "${PAK:-$([[ -r $stage/game.pak ]] && echo $stage || echo build/assets)}")
assets=$(realpath "${ASSETS:-assets/download}")
out=$PWD/build/release/$version
game=asm-surv-$version-x86_64.pkg.tar.zst server=asm-surv-server-$version-x86_64.pkg.tar.zst flatpak=asm-surv-$version.flatpak

# --- what has to be right before hours of work go into it ---

[[ -t 0 && -t 1 ]] || die "Needs a terminal: it asks questions, and so does sudo on the server"
for tool in git makepkg flatpak flatpak-builder ostree curl ssh scp; do command -v $tool >/dev/null || die "$tool is missing"; done
[[ -r $pak/game.pak && -d $pak/sounds && -d $assets/fonts ]] || die "Needs game.pak and sounds/ in PAK, and fonts/ in ASSETS"
[[ $(git branch --show-current) == main ]] || die "Releases are made from main: the PKGBUILDs are fetched from there"
git diff --quiet HEAD || die "There are changes that are not committed"
git fetch -q origin main
git merge-base --is-ancestor FETCH_HEAD HEAD || die "GitHub's main has commits that are missing here: git pull --rebase"
if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
  [[ $(git rev-parse "$tag^{commit}") == $(git rev-parse HEAD) ]] || die "$tag exists already and is another commit: take the next version"
fi

tmp=$(mktemp -d)
ssh_options=(-o ControlMaster=auto -o ControlPersist=yes -o "ControlPath=$tmp/%C" -o ServerAliveInterval=30)
trap 'ssh "${ssh_options[@]}" -O exit "$host" 2>/dev/null || true; rm -rf "$tmp"' EXIT
# shellcheck disable=SC2029
remote() { ssh "${ssh_options[@]}" "$host" "$@"; }
home=$(remote "test -d '$ftp' && pwd") || die "No connection to $host, or no $ftp there"
upload=$home/asm-surv-$version

cat <<END

  Version    $version, tag $tag
  Source     $(git log -1 --format='%h %s')
  Assets     $pak/game.pak, $(date -r "$pak/game.pak" '+%F %H:%M'), $(du -h --apparent-size "$pak/game.pak" | cut -f1)
  Goes to    $host:$ftp/$version/, ftp://$site/$version/

END
ask "Build this?" || exit 0

# --- build ---

if [[ $now != "$version" ]]; then
  sed -i "s/^pkgver=.*/pkgver=$pkgver/; s/^pkgrel=.*/pkgrel=$pkgrel/" $arch
  sed -i "s|<release version=.*|<release version=\"$pkgver\" date=\"$(date +%F)\"/>|" $metainfo
  git commit -q -m "Version $version" -- $arch $metainfo
fi
source=$(git rev-parse HEAD)
mkdir -p "$out"
# Built from what is still the source? What this script writes itself doesn't count
built() { [[ -r $out/.$1 ]] && git diff --quiet "$(<"$out/.$1")" HEAD -- . ':!README.md' ':!packaging/arch-bin' ':!packaging/release*'; }

if built arch && [[ -r $out/$game && -r $out/$server ]]; then say "Arch packages: built already"; else
  say "Arch packages"
  mkdir -p build/makepkg/sources
  (cd packaging/arch && ASSETS=$assets PAK=$pak BUILDDIR=$OLDPWD/build/makepkg SRCDEST=$OLDPWD/build/makepkg/sources PKGDEST=$out makepkg -Cf)
  echo "$source" > "$out/.arch"
fi
if built flatpak && [[ -r $out/$flatpak ]]; then say "Flatpak: built already"; else
  say "Flatpak"
  ASSETS=$assets PAK=$pak OUT=$out packaging/flatpak/build.sh
  echo "$source" > "$out/.flatpak"
fi
[[ $(git rev-parse HEAD) == "$source" ]] || die "Somebody committed while this was building: run it again"

say "Hashes"
(cd "$out" && sha256sum "$game" "$server" "$flatpak" | tee SHA256SUMS)
size() { stat -c %s "$out/$1" | awk '{ if ($1 >= 1e9) printf "%.2f GB", $1 / 1e9; else printf "%.2f MB", $1 / 1e6 }'; }
sum_of() { awk -v f="$1" '$2 == f { print $1 }' "$out/SHA256SUMS"; }
row() { echo "| \`$1\` ($2) | $(size "$1") | \`$(sum_of "$1")\` |"; }
table() {
  printf '| File | Size | SHA-256 |\n|---|---|---|\n'
  row "$game" "the game"; row "$server" "the dedicated server"; row "$flatpak" "the game as a Flatpak"
}
table > "$tmp/table"
sed -e "/^@TABLE@$/{r $tmp/table" -e 'd}' -e "s/@VERSION@/$version/g" packaging/release/README.md > "$out/README.md"

echo
echo "  Everything is in $out"
ask "Tag it as $tag and publish it in $ftp/$version on $host?" || { echo "Nothing is published. Run this again to go on."; exit 0; }

# --- tag: with the hashes in it ---

{
  echo "<!-- release: written by packaging/release.sh -->"
  echo "**Version $version** lies at \`ftp://$site/$version/\`:"
  echo; cat "$tmp/table"
  echo "<!-- /release -->"
} > "$tmp/block"
awk -v block="$tmp/block" '/^<!-- release:/ { while ((getline line < block) > 0) print line; skip = 1 } !skip { print } /^<!-- \/release -->/ { skip = 0 }' README.md > "$tmp/README.md"
cat "$tmp/README.md" > README.md
# The PKGBUILDs that fetch from the FTP server: version and hash. The folder follows from the version
bin() {
  local dir=packaging/arch-bin/$1 sum info
  sum=$(sum_of "$2")
  sed -i "s/^pkgver=.*/pkgver=$pkgver/; s/^pkgrel=.*/pkgrel=$pkgrel/
    s|ftp://[^/]*/|ftp://$site/|; s/^sha256sums=.*/sha256sums=('$sum')/" "$dir/PKGBUILD"
  info=$(cd "$dir" && makepkg --printsrcinfo)
  [[ $info == *"source = ftp://$site/$version/$2"$'\n'* && $info == *"sha256sums = $sum"$'\n'* ]] || die "$dir/PKGBUILD does not fetch ftp://$site/$version/$2"
}
bin asm-surv-bin "$game"
bin asm-surv-server-bin "$server"
git diff --quiet HEAD || git commit -q -m "Release $version" -- README.md packaging/arch-bin
git rev-parse -q --verify "refs/tags/$tag" >/dev/null || git tag -a "$tag" -m "Version $version"

# --- upload to the home directory, then with sudo to the FTP server's folder ---

lies_in() { remote "cd '$1' 2>/dev/null && sha256sum --status -c -" < "$out/SHA256SUMS" 2>/dev/null; }
if lies_in "$ftp/$version"; then say "Lies in $ftp/$version already"; else
  if lies_in "$upload"; then say "Uploaded already"; else
    say "Upload to $host:$upload"
    remote "mkdir -p '$upload'"
    scp "${ssh_options[@]}" "$out/$game" "$out/$server" "$out/$flatpak" "$host:$upload/"
    lies_in "$upload" || die "What arrived in $upload is not what was sent: run this again"
  fi
  scp -q "${ssh_options[@]}" "$out/README.md" "$out/SHA256SUMS" "$host:$upload/"
  say "Into $ftp/$version, with sudo on $host"
  # The hashes come last. Files belong to whom the FTP folder belongs to
  # shellcheck disable=SC2016
  move='set -e; cd "$1"; [ -d "$2/$3" ] || { mkdir -m 755 "$2/$3"; chown --reference="$2" "$2/$3"; }; '
  # shellcheck disable=SC2016
  move+='chown --reference="$2" -- *; chmod 644 -- *; mv -f -- *.zst *.flatpak README.md "$2/$3/"; mv -f SHA256SUMS "$2/$3/"; '
  # shellcheck disable=SC2016
  move+='cd /; rmdir "$1"; ls -lh "$2/$3"'
  ssh -t "${ssh_options[@]}" "$host" "sudo bash -c ${move@Q} move '$upload' '$ftp' '$version'"
  lies_in "$ftp/$version" || die "The files in $ftp/$version are not what was built"
fi

# What the PKGBUILDs fetch has to be there for everybody
for file in "$game" "$server" "$flatpak"; do
  bytes=$(curl -sfI --max-time 30 "ftp://$site/$version/$file" | awk 'tolower($1) == "content-length:" { print $2 + 0 }') || true
  [[ $bytes == "$(stat -c %s "$out/$file")" ]] || die "ftp://$site/$version/$file cannot be downloaded. Nothing was pushed; run this again when it can"
done

# --- GitHub: only now, since the PKGBUILDs there fetch what was just published ---

say "GitHub"
git --no-pager log --oneline FETCH_HEAD..HEAD
if ask "Push main and $tag to $(git remote get-url origin)?"; then git push --atomic origin main "$tag"
else echo "Until this is pushed the PKGBUILDs on GitHub fetch the old release: git push --atomic origin main $tag"; fi

say "Version $version: ftp://$site/$version/"
