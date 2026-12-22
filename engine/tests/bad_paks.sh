#!/usr/bin/env bash
# Damaged scene files must be refused with an error, never crash or reach the GPU.
# Usage: bad_paks.sh good.pak OUTPUT_DIR
set -u
good=$1 out=$2 failed=0
mkdir -p "$out"
u64() { od -An -tu8 -j "$1" -N 8 "$good" | tr -d ' '; }
le() { local v=$1 i; for ((i = 0; i < $2; i++)); do printf "\\x$(printf %02x $((v >> (8 * i) & 255)))"; done; }

expect() { # name, expected exit code
  timeout 20 build/bin/demo --headless --frames 3 --scene "$out/bad.pak" > "$out/log" 2>&1
  local rc=$?
  if ((rc != $2)); then echo "bad pak, $1: FAIL (exit $rc)"; failed=1; fi
}
patch() { # name, offset, value, bytes
  cp "$good" "$out/bad.pak"
  le "$3" "$4" | dd of="$out/bad.pak" bs=1 seek="$2" conv=notrunc status=none
  expect "$1" 1
}

indices=$(u64 40) meshes=$(u64 48) materials=$(u64 56) textures=$(u64 64) instances=$(u64 72)
cp "$good" "$out/bad.pak"; expect "undamaged file" 0
: > "$out/bad.pak"; expect empty 1
head -c 100 "$good" > "$out/bad.pak"; expect short 1
head -c 700000 "$good" > "$out/bad.pak"; expect truncated 1
patch version 4 99 4
patch "vertex count" 8 0xffffffff 4
patch "mesh count" 16 0xffffffff 4
patch "no meshes" 16 0 4
patch "no materials" 20 0 4
patch "vertices offset" 32 $((1 << 62)) 8
patch "instances offset" 72 $(($(stat -c %s "$good") - 4)) 8
patch "vertex offset" $((meshes + 16)) 0x7fffffff 4
patch "mesh material" $((meshes + 20)) 9999 4
patch "no LODs" $((meshes + 24)) 0 4
patch "LOD count" $((meshes + 24)) 77 4
patch "LOD start" $((meshes + 32)) 0xfffffff0 4
patch "LOD size" $((meshes + 36)) 0xfffffff0 4
patch "vertex index" "$indices" 0x00ffffff 4
patch "last vertex index" $((indices + ($(od -An -tu4 -j 12 -N 4 "$good") - 1) * 4)) 0xffffffff 4
patch "material texture" $((materials + 48)) 5000 4
patch "texture width" "$textures" 0 4
patch "texture height" $((textures + 4)) 0xffffffff 4
patch "texture mips" $((textures + 8)) 15 4
patch "texture format" $((textures + 12)) 7 4
patch "texture data offset" $((textures + 16)) -8 8
patch "texture data past the end" $((textures + 16)) $(($(stat -c %s "$good") - 64)) 8
patch "texture data above 4 GiB" $((textures + 16)) $(($(u64 $((textures + 16))) + (1 << 32))) 8
patch "texture data size" $((textures + 24)) $(($(u64 $((textures + 24))) + 16)) 8
patch "texture data size above 4 GiB" $((textures + 24)) $(($(u64 $((textures + 24))) + (1 << 32))) 8
patch "texture table above 4 GiB" 64 $((textures + (1 << 32))) 8
patch "indices above 4 GiB" 40 $((indices + (1 << 32))) 8
patch "instance mesh" $((instances + ($(od -An -tu4 -j 28 -N 4 "$good") + 7) / 8 * 8 * 32)) 5000 4
rm -f "$out/bad.pak"
((failed)) || echo "bad paks: ok"
exit $failed
