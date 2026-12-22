#!/usr/bin/env bash
# Runs a command whose engine-asm windows open on the first external display without taking focus.
# Hyprland only, elsewhere the command just runs. TEST_DISPLAY=<name> picks another display.
set -u
rule() {
  hyprctl eval "hl.window_rule({ name = \"engine-asm-tests\", enabled = $1, match = { class = \"^engine-asm\$\" }, monitor = \"$display\", no_initial_focus = true, no_focus = true, float = false })" >/dev/null
}
display=${TEST_DISPLAY:-}
if [[ -n ${HYPRLAND_INSTANCE_SIGNATURE:-} ]] && command -v hyprctl >/dev/null; then
  if [[ -z $display ]]; then
    display=$(hyprctl monitors | awk '/^Monitor/ && $2 !~ /^eDP/ { print $2; exit }')
  fi
  display=${display:-$(hyprctl monitors | awk '/^Monitor/ { print $2; exit }')}
  trap 'rule false' EXIT
  rule true
fi
"$@"
