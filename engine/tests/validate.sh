#!/usr/bin/env bash
# Runs headless scenes under the Vulkan validation layer, synchronization checks included.
# Usage: validate.sh OUTPUT_DIR [extra.pak ...]
set -u
out=$1; shift
mkdir -p "$out"
export VK_LAYER_VALIDATE_SYNC=1
export VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1  # off by default, and shader hazards go unseen
names=() pids=()
check() {
  local name=$1; shift
  "$@" > "$out/$name.log" 2>&1 &
  names+=("$name"); pids+=($!)
}
check asm build/bin/demo --headless --validate --overlay --path --frames 60 --stress 5000
check c build/bin/demo_c --headless --validate --shot "$out/c.ppm"
for pak in "$@"; do check "$(basename "$pak" .pak)" build/bin/demo --headless --validate --path --frames 30 --scene "$pak"; done
failed=0
for i in "${!pids[@]}"; do
  if wait "${pids[$i]}"; then echo "validation, ${names[$i]}: ok"
  else failed=1; echo "validation, ${names[$i]}: FAIL"; grep '^vulkan:' "$out/${names[$i]}.log" | cut -c1-400 | head -5; fi
done
exit $failed
