#!/usr/bin/env bash
# Texture upload in portions, and offsets beyond 4 GiB. Builds a sparse pak of more than 4 GiB from
# a good one: its real textures move above the 4 GiB mark and behind large empty ones, so they
# travel in later portions. The picture must stay the same, the validation layer silent.
# Then the same file at every texture detail, on a device declared full, and with damage above 4 GiB.
# Usage: big_pak.sh good.pak OUTPUT_DIR
set -u
good=$1 out=$2 failed=0
mkdir -p "$out"
big="$out/big.pak"
u32() { od -An -tu4 -j "$2" -N 4 "$1" | tr -d ' '; }
u64() { od -An -tu8 -j "$2" -N 8 "$1" | tr -d ' '; }
le() { local v=$1 i; for ((i = 0; i < $2; i++)); do printf "\\x$(printf %02x $((v >> (8 * i) & 255)))"; done; }
put() { le "$2" "$3" | dd of="$big" bs=1 seek="$1" conv=notrunc status=none; }   # offset, value, bytes
chain() { local w=$1 h=$1 n=0; while :; do n=$((n + (w + 3) / 4 * ((h + 3) / 4) * 16)); ((w == 1 && h == 1)) && break; w=$((w > 1 ? w / 2 : 1)); h=$((h > 1 ? h / 2 : 1)); done; echo $n; }
mips() { local s=$1 n=1; while ((s > 1)); do s=$((s / 2)); n=$((n + 1)); done; echo $n; }

count=$(u32 "$good" 24) materials=$(u32 "$good" 20) materials_off=$(u64 "$good" 56) textures_off=$(u64 "$good" 64)
run() { timeout 120 build/bin/demo --headless --scene "$big" "$@" > "$out/big.log" 2>&1; }
build/bin/demo --headless --shot "$out/good.ppm" > /dev/null 2>&1

build() { # name, sizes of empty textures, with a 0 where the real ones go
  local name=$1; shift
  local at=$(((1 << 32) + 4096)) table=() shift_by=0 seen=0 s n i e off row w h m f k o t
  cp "$good" "$big"
  for s in "$@"; do
    if ((s)); then
      n=$(chain "$s")
      table+=("$s $s $(mips "$s") 145 $at $n")
      at=$((at + n))
      ((seen)) || shift_by=$((shift_by + 1))
      continue
    fi
    seen=1
    for ((i = 0; i < count; i++)); do
      e=$((textures_off + i * 32))
      off=$(u64 "$good" $((e + 16))) n=$(u64 "$good" $((e + 24)))
      dd if="$good" of="$big" bs=1M iflag=skip_bytes,count_bytes oflag=seek_bytes skip="$off" count="$n" seek="$at" conv=notrunc status=none
      table+=("$(u32 "$good" "$e") $(u32 "$good" $((e + 4))) $(u32 "$good" $((e + 8))) $(u32 "$good" $((e + 12))) $at $n")
      at=$((at + n))
    done
  done
  at=$(((at + 63) / 64 * 64))
  new_table=$at
  for row in "${table[@]}"; do
    read -r w h m f off n <<< "$row"
    put "$at" "$w" 4; put $((at + 4)) "$h" 4; put $((at + 8)) "$m" 4; put $((at + 12)) "$f" 4; put $((at + 16)) "$off" 8; put $((at + 24)) "$n" 8
    at=$((at + 32))
  done
  size=$(((at + 63) / 64 * 64)) total=${#table[@]}
  truncate -s "$size" "$big"
  put 24 "$total" 4
  put 64 "$new_table" 8
  put 80 "$size" 8
  for ((i = 0; i < materials; i++)); do
    for k in 48 52 56 60; do
      o=$((materials_off + i * 64 + k)) t=$(u32 "$good" $((materials_off + i * 64 + k)))
      ((t == 0xffffffff)) || put "$o" $((t + shift_by)) 4
    done
  done
  if run --validate --shot "$out/big.ppm" && cmp -s "$out/good.ppm" "$out/big.ppm"; then echo "big pak, $name, $((size >> 20)) MiB: same picture"
  else failed=1; echo "big pak, $name: FAIL"; grep -m 3 '^vulkan:\|fatal' "$out/big.log" | cut -c1-300; fi
}
# Each 4096 fills a part of the staging buffer, so the parts go round more than once, before and after the real ones
build "three parts in turn" 4096 4096 2048 4096 0 2048 4096 2048 4096 4096 1024
# Its large textures are cut down and come back, in place. A device declared tight gets smaller ones, a full one the reason
if build/bin/test_textures "$big" "$out" > "$out/detail.log" 2>&1; then echo "big pak, texture detail: ok"
else failed=1; echo "big pak, texture detail: FAIL"; grep -m 5 '^vulkan:\|fatal\|FAIL' "$out/detail.log" | cut -c1-300; fi
if build/bin/test_textures "$big" "$out" --tight > "$out/tight.log" 2>&1 && grep -q 'loading smaller ones' "$out/tight.log"; then echo "big pak, tight device: ok"
else failed=1; echo "big pak, tight device: FAIL"; grep -m 5 '^vulkan:\|fatal\|FAIL' "$out/tight.log" | cut -c1-300; fi
build/bin/test_textures "$big" "$out" --full > "$out/full.log" 2>&1; rc=$?
if ((rc == 1)) && grep -q 'no room for .* more of ' "$out/full.log" && grep -q 'fatal: out of GPU memory' "$out/full.log"; then echo "big pak, full device: ok"
else failed=1; echo "big pak, full device: FAIL (exit $rc)"; tail -n 3 "$out/full.log" | cut -c1-300; fi
# One texture larger than the staging buffer: a single part, grown to hold it
build "one grown part" 4096 0 8192 2048

# Damage above 4 GiB must be seen too. Patched in place and put back, the file is too large to copy around
expect_refused() { # name, offset, value, bytes
  local old; old=$(od -An -tu"$4" -j "$2" -N "$4" "$big" | tr -d ' ')
  put "$2" "$3" "$4"
  run --frames 3; local rc=$?
  ((rc == 1)) || { echo "big pak, $1: FAIL (exit $rc)"; failed=1; }
  put "$2" "$old" "$4"
}
last=$((new_table + (total - 1) * 32))
expect_refused "texture data past the end" $((last + 16)) $((size - 64)) 8
expect_refused "texture data wraps around" $((last + 16)) $(((1 << 64) - 64)) 8
expect_refused "texture data size" $((new_table + 24)) $(($(u64 "$big" $((new_table + 24))) + 16)) 8
expect_refused "texture data size above 4 GiB" $((last + 24)) $(((1 << 32) + $(u64 "$big" $((last + 24))))) 8
expect_refused "texture table above the file" 64 $((new_table + (1 << 32))) 8
expect_refused "texture count" 24 $((total + 1)) 4
expect_refused "file size below 4 GiB" 80 $((size - (1 << 32))) 8
expect_refused "indices above the file" 40 $(($(u64 "$big" 40) + (1 << 33))) 8
run --frames 3 || { echo "big pak, restored: FAIL"; failed=1; }
rm -f "$big"
((failed)) || echo "big pak: ok"
exit $failed
