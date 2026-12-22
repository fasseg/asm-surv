; wl_interface tables for protocols libwayland-client does not ship.
; Order defines the opcodes, so it must match the protocol XML.
%include "abi.inc"

extern wl_surface_interface, wl_pointer_interface

; iface name, version, method count, methods, event count, events
%macro iface 6
  global %1
  align 8
%1:
  dq %%n
  dd %2, %3
  dq %4
  dd %5, 0
  dq %6
  [section .rodata]
%%n: db %str(%1), 0
  __SECT__
%endmacro

; msg "name", "signature" [, types]
%macro msg 2-3 no_types
  dq %%n, %%s, %3
  [section .rodata]
%%n: db %1, 0
%%s: db %2, 0
  __SECT__
%endmacro

section .data
align 8
no_types:            times 8 dq 0
t_get_xdg_surface:   dq xdg_surface, wl_surface_interface
t_get_toplevel:      dq xdg_toplevel
t_get_relative:      dq zwp_relative_pointer_v1, wl_pointer_interface
t_lock_pointer:      dq zwp_locked_pointer_v1, wl_surface_interface, wl_pointer_interface, 0, 0

wm_base_req:
  msg "destroy", ""
  msg "create_positioner", "n"                 ; unused
  msg "get_xdg_surface", "no", t_get_xdg_surface
  msg "pong", "u"
wm_base_evt:
  msg "ping", "u"

xdg_surface_req:
  msg "destroy", ""
  msg "get_toplevel", "n", t_get_toplevel
  msg "get_popup", "n?oo"                      ; unused
  msg "set_window_geometry", "iiii"
  msg "ack_configure", "u"
xdg_surface_evt:
  msg "configure", "u"

toplevel_req:
  msg "destroy", ""
  msg "set_parent", "?o"
  msg "set_title", "s"
  msg "set_app_id", "s"
  msg "show_window_menu", "ouii"
  msg "move", "ou"
  msg "resize", "ouu"
  msg "set_max_size", "ii"
  msg "set_min_size", "ii"
  msg "set_maximized", ""
  msg "unset_maximized", ""
  msg "set_fullscreen", "?o"
  msg "unset_fullscreen", ""
  msg "set_minimized", ""
toplevel_evt:
  msg "configure", "iia"
  msg "close", ""

rel_mgr_req:
  msg "destroy", ""
  msg "get_relative_pointer", "no", t_get_relative
rel_ptr_req:
  msg "destroy", ""
rel_ptr_evt:
  msg "relative_motion", "uuffff"

constraints_req:
  msg "destroy", ""
  msg "lock_pointer", "noo?ou", t_lock_pointer
  msg "confine_pointer", "noo?ou"              ; unused
locked_req:
  msg "destroy", ""
  msg "set_cursor_position_hint", "ff"
  msg "set_region", "?o"
locked_evt:
  msg "locked", ""
  msg "unlocked", ""

; Version 1 everywhere: nothing newer is used
iface xdg_wm_base, 1, 4, wm_base_req, 1, wm_base_evt
iface xdg_surface, 1, 5, xdg_surface_req, 1, xdg_surface_evt
iface xdg_toplevel, 1, 14, toplevel_req, 2, toplevel_evt
iface zwp_relative_pointer_manager_v1, 1, 2, rel_mgr_req, 0, 0
iface zwp_relative_pointer_v1, 1, 1, rel_ptr_req, 1, rel_ptr_evt
iface zwp_pointer_constraints_v1, 1, 3, constraints_req, 0, 0
iface zwp_locked_pointer_v1, 1, 3, locked_req, 2, locked_evt
