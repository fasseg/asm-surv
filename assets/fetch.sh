#!/usr/bin/env bash
# Downloads the pinned CC0 sources listed in sources.txt into download/, skipping what is there.
# Every file must match its SHA-256. Archives (*.zip) are unpacked into a directory of their own.
set -euo pipefail
cd "$(dirname "$0")"
sums() { grep -vE '^(#|$)' sources.txt | awk '{print $1 "  " $2}'; }

mkdir -p download
config=$(mktemp)
trap 'rm -f "$config"' EXIT
missing=0
while read -r sum path url; do
  [[ -z $sum || $sum == \#* ]] && continue
  if [[ $path == /* || $path == *..* || $url != https://* ]]; then
    echo "bad entry: $path" >&2
    exit 1
  fi
  if [[ -f download/$path ]]; then
    [[ ${1:-} != --verify ]] && continue
    echo "$sum  download/$path" | sha256sum --check --status && continue
    echo "damaged, fetching again: $path"
    rm -f "download/$path"
  fi
  printf 'url = "%s"\noutput = "download/%s.part"\n' "$url" "$path" >> "$config"
  missing=$((missing + 1))
done < sources.txt

if ((missing)); then
  echo "fetching $missing files"
  curl --config "$config" --parallel --parallel-max 8 --create-dirs --fail --location --proto '=https' \
    --proto-redir '=https' --retry 3 --silent --show-error --user-agent 'Mozilla/5.0 (compatible; asset-fetcher)'
fi

failed=0
while read -r sum path; do
  if [[ -f download/$path.part ]]; then
    if echo "$sum  download/$path.part" | sha256sum --check --status; then
      mv "download/$path.part" "download/$path"
    else
      echo "checksum mismatch: $path" >&2
      rm -f "download/$path.part"
      failed=1
    fi
  fi
  [[ -f download/$path ]] || { echo "missing: $path" >&2; failed=1; }
done < <(sums)
((failed)) && exit 1

while read -r _ path; do
  dir=download/${path%.zip}
  if [[ $path == *.zip && ! -f $dir/.unpacked ]]; then
    rm -rf "$dir"
    mkdir -p "$dir"
    bsdtar -xf "download/$path" -C "$dir"
    touch "$dir/.unpacked"
  fi
done < <(sums)
echo "assets: $(sums | wc -l) sources present"
