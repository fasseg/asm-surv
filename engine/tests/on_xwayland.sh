#!/usr/bin/env bash
# Runs a command on an Xwayland of its own, so that input played to it reaches nothing else. No window manager in there.
# On Hyprland its window takes no focus. X_DISPLAY=<number> if 7 is taken.
set -u
number=${X_DISPLAY:-7}
[[ -e /tmp/.X11-unix/X$number ]] && { echo "display :$number is in use"; exit 2; }
rule() {
  [[ -n ${HYPRLAND_INSTANCE_SIGNATURE:-} ]] || return 0
  hyprctl eval "hl.window_rule({ name = \"engine-asm-xwayland\", enabled = $1, match = { class = \"^org.freedesktop.Xwayland\$\" }, no_initial_focus = true, no_focus = true, float = true })" >/dev/null
}
rule true
Xwayland ":$number" -geometry 1280x800 -noreset >/dev/null 2>&1 & server=$!
trap 'kill $server; wait $server 2>/dev/null; rule false' EXIT
for _ in $(seq 50); do [[ -S /tmp/.X11-unix/X$number ]] && break; sleep 0.1; done
sleep 0.5
DISPLAY=:$number WAYLAND_DISPLAY=none "$@"
