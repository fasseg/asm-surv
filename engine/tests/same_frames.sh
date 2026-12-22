#!/usr/bin/env bash
# The assembly and C demos must render identical frames.
set -eu
out=$1
mkdir -p "$out"
for extra in 0 20000; do
  for demo in demo demo_c; do build/bin/$demo --headless --stress $extra --shot "$out/$demo.ppm" >/dev/null 2>&1; done
  cmp "$out/demo.ppm" "$out/demo_c.ppm"
  echo "same frames: ok ($extra extra instances)"
done
