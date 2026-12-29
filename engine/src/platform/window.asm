; Wayland window and input, and the public API of both. Without a compositor window_x11.asm takes over.
%include "abi.inc"
%include "engine.inc"

%define SYS_poll              7
%define POLLIN                1
%define DESTROY_FLAG          1      ; WL_MARSHAL_FLAG_DESTROY
%define SEAT_POINTER          1
%define SEAT_KEYBOARD         2
%define BTN_LEFT              0x110
%define LIFETIME_PERSISTENT   2

extern xdg_wm_base, xdg_surface, xdg_toplevel, zwp_locked_pointer_v1
extern zwp_relative_pointer_manager_v1, zwp_relative_pointer_v1, zwp_pointer_constraints_v1
extern wl_compositor_interface, wl_seat_interface

; wlreq proxy, opcode, new interface or 0, version. Further args: r9, then [rsp]...
%macro wlreq 4
  mov rdi, %1
  mov esi, %2
  %ifidn %3, 0
    xor edx, edx
  %else
    lea rdx, [rel %3]
  %endif
  mov ecx, %4
  xor r8d, r8d
  ccall wl_proxy_marshal_flags
%endmacro

; Send a destructor request and clear the slot, if set
%macro wldestroy 2
  mov rdi, [rel %1]
  test rdi, rdi
  jz %%none
  mov esi, %2
  xor edx, edx
  mov ecx, 1
  mov r8d, DESTROY_FLAG
  ccall wl_proxy_marshal_flags
  mov qword [rel %1], 0
%%none:
%endmacro

%macro listen 2
  mov rdi, [rel %1]
  lea rsi, [rel %2]
  xor edx, edx
  ccall wl_proxy_add_listener
%endmacro

extern g_flags
extern g_x_conn, x11_init, x11_poll, x11_capture, x11_fullscreen, x11_shutdown

section .bss
alignb 8
global g_wl_display, g_wl_surface, g_win_w, g_win_h, g_win_quit, g_input, g_xkb_context, g_xkb_state
g_wl_display:   resq 1
g_wl_surface:   resq 1
registry:       resq 1
compositor:     resq 1
wm_base:        resq 1
seat:           resq 1
rel_mgr:        resq 1
constraints:    resq 1
xsurface:       resq 1
toplevel:       resq 1
pointer:        resq 1
keyboard:       resq 1
rel_pointer:    resq 1
locked:         resq 1
g_win_w:        resd 1
g_win_h:        resd 1
pending_w:      resd 1
pending_h:      resd 1
g_win_quit:     resd 1
configured:     resd 1
pointer_serial: resd 1
alignb 8
g_xkb_context:  resq 1
g_xkb_state:    resq 1
repeat_at:      resq 1                 ; ns, 0 = nothing held
repeat_delay:   resq 1
repeat_interval: resq 1
repeat_key:     resd 1
alignb 32
g_input:
input:          resb eng_input_size

section .rodata
fixed_scale:    dd 0.00390625        ; 1/256, wl_fixed_t to float
n_compositor:   db "wl_compositor", 0
n_seat:         db "wl_seat", 0
n_wm_base:      db "xdg_wm_base", 0
n_rel_mgr:      db "zwp_relative_pointer_manager_v1", 0
n_constraints:  db "zwp_pointer_constraints_v1", 0

section .data
struc bind_entry
  .name     resq 1
  .iface    resq 1
  .max_ver  resd 1
  .version  resd 1                   ; negotiated
  .slot     resq 1
endstruc
align 8
bind_table:
bind_compositor: dq n_compositor, wl_compositor_interface
                 dd 4, 0
                 dq compositor
bind_seat:       dq n_seat, wl_seat_interface
                 dd 5, 0
                 dq seat
                 dq n_wm_base, xdg_wm_base
                 dd 1, 0
                 dq wm_base
                 dq n_rel_mgr, zwp_relative_pointer_manager_v1
                 dd 1, 0
                 dq rel_mgr
                 dq n_constraints, zwp_pointer_constraints_v1
                 dd 1, 0
                 dq constraints
                 dq 0

registry_listener:  dq on_global, on_ignore
wm_base_listener:   dq on_ping
xsurface_listener:  dq on_surface_configure
toplevel_listener:  dq on_toplevel_configure, on_close
seat_listener:      dq on_seat_caps, on_ignore
pointer_listener:   dq on_ptr_enter, on_ignore, on_ptr_motion, on_ptr_button, on_ptr_axis
                    dq on_ignore, on_ignore, on_ignore, on_ignore
keyboard_listener:  dq on_keymap, on_kb_enter, on_kb_leave, on_key, on_modifiers, on_repeat_info
rel_listener:       dq on_rel_motion

section .text

; --- libwayland callbacks: (data, proxy, args...) ---

proc on_ignore
  return
endproc

; (.., u32 name, const char *interface, u32 version)
proc on_global, 32, rbx, r12, r13, r14
  mov r12, rsi
  mov r13d, edx
  mov r14, rcx
  mov [rsp + 24], r8d
  lea rbx, [rel bind_table]
.next:
  mov rdi, [rbx + bind_entry.name]
  test rdi, rdi
  jz .done
  mov rsi, r14
  call eng_streq
  test eax, eax
  jnz .match
  add rbx, bind_entry_size
  jmp .next
.match:
  mov rax, [rbx + bind_entry.slot]
  cmp qword [rax], 0
  jne .done                          ; keep the first seat
  mov ecx, [rsp + 24]
  cmp ecx, [rbx + bind_entry.max_ver]
  cmova ecx, [rbx + bind_entry.max_ver]
  mov [rbx + bind_entry.version], ecx
  mov rdx, [rbx + bind_entry.iface]
  mov rax, [rdx]                     ; wl_interface.name
  mov [rsp], rax
  mov [rsp + 8], rcx
  mov qword [rsp + 16], 0
  mov rdi, r12
  xor esi, esi
  xor r8d, r8d
  mov r9d, r13d
  ccall wl_proxy_marshal_flags
  mov rcx, [rbx + bind_entry.slot]
  mov [rcx], rax
.done:
  return
endproc

proc on_ping
  mov r9d, edx
  wlreq rsi, 3, 0, 1
  return
endproc

; Size becomes current only once the configure sequence is acked
proc on_surface_configure
  mov r9d, edx
  wlreq rsi, 4, 0, 1
  mov eax, [rel pending_w]
  mov [rel g_win_w], eax
  mov eax, [rel pending_h]
  mov [rel g_win_h], eax
  mov dword [rel configured], 1
  return
endproc

; (.., i32 w, i32 h, states). 0 means "you choose".
proc on_toplevel_configure
  test edx, edx
  jle .done
  test ecx, ecx
  jle .done
  mov [rel pending_w], edx
  mov [rel pending_h], ecx
.done:
  return
endproc

proc on_close
  mov dword [rel g_win_quit], 1
  return
endproc

; Devices can come and go, e.g. on hotplug
proc on_seat_caps, 0, rbx
  mov ebx, edx
  test ebx, SEAT_POINTER
  jz .no_pointer
  cmp qword [rel pointer], 0
  jne .keyboard
  xor r9d, r9d
  mov rdi, [rel seat]
  xor esi, esi
  cdata rdx, wl_pointer_interface
  mov ecx, [rel bind_seat + bind_entry.version]
  xor r8d, r8d
  ccall wl_proxy_marshal_flags
  mov [rel pointer], rax
  listen pointer, pointer_listener
  cmp qword [rel rel_mgr], 0
  je .keyboard
  sub rsp, 16
  mov r9, 0
  mov rax, [rel pointer]
  mov [rsp], rax
  wlreq [rel rel_mgr], 1, zwp_relative_pointer_v1, 1
  add rsp, 16
  mov [rel rel_pointer], rax
  listen rel_pointer, rel_listener
  jmp .keyboard
.no_pointer:
  wldestroy locked, 0
  wldestroy rel_pointer, 0
  wldestroy pointer, 1
.keyboard:
  test ebx, SEAT_KEYBOARD
  jz .no_keyboard
  cmp qword [rel keyboard], 0
  jne .done
  xor r9d, r9d
  mov rdi, [rel seat]
  mov esi, 1
  cdata rdx, wl_keyboard_interface
  mov ecx, [rel bind_seat + bind_entry.version]
  xor r8d, r8d
  ccall wl_proxy_marshal_flags
  mov [rel keyboard], rax
  listen keyboard, keyboard_listener
  return
.no_keyboard:
  wldestroy keyboard, 0
  call clear_keys
.done:
  return
endproc

proc on_ptr_enter
  mov [rel pointer_serial], edx
  mov ecx, r8d
  mov r8d, r9d
  call store_mouse_pos
  test dword [rel g_flags], ENG_FX     ; those draw their own
  jnz .hide
  cmp qword [rel locked], 0
  je .done
.hide:
  call hide_cursor
.done:
  return
endproc

; (.., time, x, y)
proc on_ptr_motion
  call store_mouse_pos
  return
endproc

; ecx = x, r8d = y, both wl_fixed_t
proc store_mouse_pos
  vmovd xmm0, ecx
  vpinsrd xmm0, xmm0, r8d, 1
  vcvtdq2ps xmm0, xmm0
  vbroadcastss xmm1, [rel fixed_scale]
  vmulps xmm0, xmm0, xmm1
  vmovlps [rel input + eng_input.mouse_x], xmm0
  return
endproc

; (.., serial, time, button, state)
proc on_ptr_button
  sub r8d, BTN_LEFT
  cmp r8d, 31
  ja .done
  mov eax, [rel input + eng_input.buttons]
  btr eax, r8d
  test r9d, r9d
  jz .store
  bts eax, r8d
  mov ecx, [rel input + eng_input.buttons_pressed]
  bts ecx, r8d
  mov [rel input + eng_input.buttons_pressed], ecx
.store:
  mov [rel input + eng_input.buttons], eax
.done:
  return
endproc

; (.., time, axis, value). Vertical only.
proc on_ptr_axis
  test ecx, ecx
  jnz .done
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm0, xmm0, r8d
  vmulss xmm0, xmm0, [rel fixed_scale]
  vaddss xmm0, xmm0, [rel input + eng_input.wheel]
  vmovss [rel input + eng_input.wheel], xmm0
.done:
  return
endproc

; (.., utime_hi, utime_lo, dx, dy, dx_unaccel, dy_unaccel)
proc on_rel_motion
  vmovd xmm0, [rbp + 16]
  vpinsrd xmm0, xmm0, [rbp + 24], 1
  vcvtdq2ps xmm0, xmm0
  vbroadcastss xmm1, [rel fixed_scale]
  vmulps xmm0, xmm0, xmm1
  vmovq xmm1, [rel input + eng_input.mouse_dx]
  vaddps xmm0, xmm0, xmm1
  vmovlps [rel input + eng_input.mouse_dx], xmm0
  return
endproc

; (.., format, fd, size). The layout is only used for text, key bits are raw keycodes.
proc on_keymap, 0, rbx, r12, r13
  mov r12d, ecx
  mov r13d, r8d
  xor edi, edi
  mov esi, r13d
  mov edx, 1                           ; PROT_READ
  mov r10d, 2                          ; MAP_PRIVATE
  mov r8d, r12d
  xor r9d, r9d
  syscall3 SYS_mmap
  mov rbx, rax
  mov edi, r12d
  syscall3 SYS_close
  cmp rbx, -4096
  ja .done
  cmp qword [rel g_xkb_context], 0
  jne .has_context
  xor edi, edi
  ccall xkb_context_new
  mov [rel g_xkb_context], rax
  test rax, rax
  jz .unmap
.has_context:
  mov rdi, [rel g_xkb_state]
  test rdi, rdi
  jz .no_state
  ccall xkb_state_unref
  mov qword [rel g_xkb_state], 0
.no_state:
  mov rdi, [rel g_xkb_context]
  mov rsi, rbx
  mov edx, 1                           ; XKB_KEYMAP_FORMAT_TEXT_V1
  xor ecx, ecx
  ccall xkb_keymap_new_from_string
  test rax, rax
  jz .unmap
  mov r12, rax
  mov rdi, rax
  ccall xkb_state_new
  mov [rel g_xkb_state], rax
  mov rdi, r12
  ccall xkb_keymap_unref               ; the state keeps it
.unmap:
  mov rdi, rbx
  mov esi, r13d
  syscall3 SYS_munmap
.done:
  return
endproc

; (.., serial, depressed, latched, locked, group)
proc on_modifiers, 16
  mov rdi, [rel g_xkb_state]
  test rdi, rdi
  jz .done
  mov esi, ecx
  mov edx, r8d
  mov ecx, r9d
  mov eax, [rbp + 16]
  mov [rsp], rax
  xor r8d, r8d
  xor r9d, r9d
  ccall xkb_state_update_mask
.done:
  return
endproc

; (.., rate per second, delay in ms). Rate 0 turns it off.
proc on_repeat_info
  mov ecx, ecx
  imul rcx, rcx, 1000000
  mov [rel repeat_delay], rcx
  xor eax, eax
  test edx, edx
  jle .store
  mov ecx, edx
  mov eax, 1000000000
  xor edx, edx
  div rcx
.store:
  mov [rel repeat_interval], rax
  return
endproc

; type_key(u32 key): marks it typed and appends its text
proc type_key, 40, rbx
  mov ebx, edi
  mov ecx, ebx
  shr ecx, 6
  lea rdx, [rel input]
  mov rax, [rdx + eng_input.keys_typed + rcx * 8]
  bts rax, rbx
  mov [rdx + eng_input.keys_typed + rcx * 8], rax
  mov rdi, [rel g_xkb_state]
  test rdi, rdi
  jz .done
  lea esi, [rbx + 8]                   ; evdev to xkb
  mov rdx, rsp
  mov ecx, 16
  ccall xkb_state_key_get_utf8
  test eax, eax
  jle .done
  cmp eax, 15
  ja .done
  cmp byte [rsp], 0x20                 ; no control characters
  jb .done
  cmp byte [rsp], 0x7f
  je .done
  mov ecx, eax
  lea rdi, [rel input + eng_input.text]
  mov edx, 32
.end:                                  ; append at the terminator
  cmp byte [rdi], 0
  je .append
  inc rdi
  dec edx
  jnz .end
  jmp .done
.append:
  cmp ecx, edx
  jae .done
  mov rsi, rsp
  rep movsb
  mov byte [rdi], 0
.done:
  return
endproc

proc on_kb_enter
  mov dword [rel input + eng_input.focused], 1
  return
endproc

proc on_kb_leave
  mov dword [rel input + eng_input.focused], 0
  call clear_keys
  return
endproc

proc clear_keys
  vpxor xmm0, xmm0, xmm0
  vmovdqa [rel input + eng_input.keys_down], ymm0
  vzeroupper
  mov qword [rel repeat_at], 0
  return
endproc

; (.., serial, time, key, state)
proc on_key, 0, rbx
  mov ebx, r8d
  cmp r8d, 255
  ja .done
  mov ecx, r8d
  shr ecx, 6
  lea rdx, [rel input]
  mov rax, [rdx + eng_input.keys_down + rcx * 8]
  test r9d, r9d
  jz .up
  bts rax, r8
  mov [rdx + eng_input.keys_down + rcx * 8], rax
  mov rax, [rdx + eng_input.keys_pressed + rcx * 8]
  bts rax, r8
  mov [rdx + eng_input.keys_pressed + rcx * 8], rax
  mov edi, ebx
  call type_key
  mov qword [rel repeat_at], 0
  cmp qword [rel repeat_interval], 0
  je .done
  mov [rel repeat_key], ebx
  call eng_time_ns
  add rax, [rel repeat_delay]
  mov [rel repeat_at], rax
  return
.up:
  btr rax, r8
  mov [rdx + eng_input.keys_down + rcx * 8], rax
  mov rax, [rdx + eng_input.keys_released + rcx * 8]
  bts rax, r8
  mov [rdx + eng_input.keys_released + rcx * 8], rax
  cmp ebx, [rel repeat_key]
  jne .done
  mov qword [rel repeat_at], 0
.done:
  return
endproc

; --- internal API ---

proc hide_cursor, 32
  xor eax, eax
  mov [rsp], rax                     ; surface = none
  mov [rsp + 8], rax                 ; hotspot x, y
  mov [rsp + 16], rax
  mov r9d, [rel pointer_serial]
  wlreq [rel pointer], 0, 0, 1
  return
endproc

; window_init(const char *title, u32 w, u32 h, u32 flags)
proc window_init, 16, rbx, r12
  mov r12d, ecx
  mov rbx, rdi
  mov [rel pending_w], esi
  mov [rel pending_h], edx
  test r12d, ENG_HEADLESS
  jz .connect
  mov [rel g_win_w], esi
  mov [rel g_win_h], edx
  return
.connect:
  xor edi, edi
  ccall wl_display_connect
  test rax, rax
  jnz .connected
.x11:
  mov rdi, rbx
  mov esi, [rel pending_w]
  mov edx, [rel pending_h]
  mov ecx, r12d
  call x11_init
  test eax, eax
  jnz .on_x11
  panic "no Wayland compositor that takes windows, and no X server"
.on_x11:
  return
.connected:
  mov [rel g_wl_display], rax
  mov rdi, rax
  mov esi, 1
  cdata rdx, wl_registry_interface
  mov ecx, 1
  xor r8d, r8d
  xor r9d, r9d
  ccall wl_proxy_marshal_flags
  mov [rel registry], rax
  listen registry, registry_listener
  mov rdi, [rel g_wl_display]
  ccall wl_display_roundtrip
  cmp qword [rel compositor], 0
  je .unsupported
  cmp qword [rel wm_base], 0
  jne .supported
.unsupported:                          ; Gamescope, unless told to take Wayland windows
  mov rdi, [rel g_wl_display]
  ccall wl_display_disconnect
  mov qword [rel g_wl_display], 0
  jmp .x11
.supported:
  listen wm_base, wm_base_listener
  cmp qword [rel seat], 0
  je .no_seat
  listen seat, seat_listener
.no_seat:
  mov rdi, [rel compositor]
  xor esi, esi
  cdata rdx, wl_surface_interface
  mov ecx, [rel bind_compositor + bind_entry.version]
  xor r8d, r8d
  xor r9d, r9d
  ccall wl_proxy_marshal_flags
  mov [rel g_wl_surface], rax

  mov [rsp], rax
  xor r9d, r9d
  wlreq [rel wm_base], 2, xdg_surface, 1
  mov [rel xsurface], rax
  listen xsurface, xsurface_listener
  xor r9d, r9d
  wlreq [rel xsurface], 1, xdg_toplevel, 1
  mov [rel toplevel], rax
  listen toplevel, toplevel_listener

  test rbx, rbx
  jnz .has_title
  lstr rbx, "engine"
.has_title:
  mov r9, rbx
  wlreq [rel toplevel], 2, 0, 1
  lstr r9, "engine-asm"
  wlreq [rel toplevel], 3, 0, 1
  test r12d, ENG_FULLSCREEN
  jz .windowed
  mov edi, 1
  call eng_fullscreen
.windowed:
  wlreq [rel g_wl_surface], 6, 0, 1  ; commit, asks for the first configure
.wait:
  mov rdi, [rel g_wl_display]
  ccall wl_display_roundtrip
  test eax, eax
  js .lost
  cmp dword [rel configured], 0
  je .wait
  return
.lost:
  panic "lost the Wayland connection during startup"
endproc

; Drain events without blocking. Starts a new input frame.
proc window_poll, 16, rbx
  mov rbx, [rel g_wl_display]
  vpxor xmm0, xmm0, xmm0
  vmovdqa [rel input + eng_input.keys_pressed], ymm0
  vmovdqu [rel input + eng_input.keys_released], ymm0
  vmovdqu [rel input + eng_input.keys_typed], ymm0
  vmovdqu [rel input + eng_input.text], ymm0
  vzeroupper
  mov dword [rel input + eng_input.buttons_pressed], 0
  xor eax, eax
  mov [rel input + eng_input.mouse_dx], rax
  mov [rel input + eng_input.wheel], eax
  cmp [rel g_x_conn], rax
  je .prepare
  call x11_poll
  return
.prepare:
  test rbx, rbx
  jz .done                             ; headless
  mov rdi, rbx
  ccall wl_display_prepare_read
  test eax, eax
  jz .prepared
  mov rdi, rbx
  ccall wl_display_dispatch_pending
  test eax, eax
  js .lost
  jmp .prepare
.prepared:
  mov rdi, rbx
  ccall wl_display_flush
  mov rdi, rbx
  ccall wl_display_get_fd
  mov [rsp], eax
  mov dword [rsp + 4], POLLIN        ; events, revents = 0
  mov rdi, rsp
  mov esi, 1
  xor edx, edx
  syscall3 SYS_poll
  mov rdi, rbx
  cmp eax, 1
  jne .cancel
  ccall wl_display_read_events
  jmp .dispatch
.cancel:
  ccall wl_display_cancel_read
.dispatch:
  mov rdi, rbx
  ccall wl_display_dispatch_pending
  test eax, eax
  js .lost
  cmp qword [rel repeat_at], 0
  je .done
  call eng_time_ns
  mov rbx, rax
.repeat:
  mov rax, [rel repeat_at]
  cmp rbx, rax
  jb .done
  mov rcx, rbx
  sub rcx, rax
  cmp rcx, 250000000                   ; after a stall, do not catch up
  cmova rax, rbx
  add rax, [rel repeat_interval]
  mov [rel repeat_at], rax
  mov edi, [rel repeat_key]
  call type_key
  jmp .repeat
.done:
  return
.lost:
  logln "engine: lost the Wayland connection"
  mov dword [rel g_win_quit], 1
  return
endproc

proc window_shutdown
  mov rax, [rel g_wl_display]
  or rax, [rel g_x_conn]
  jz .done
  mov rdi, [rel g_xkb_state]
  ccall xkb_state_unref                ; both accept null
  mov rdi, [rel g_xkb_context]
  ccall xkb_context_unref
  cmp qword [rel g_x_conn], 0
  je .wayland
  call x11_shutdown
  return
.wayland:
  wldestroy locked, 0
  wldestroy rel_pointer, 0
  wldestroy toplevel, 0
  wldestroy xsurface, 0
  wldestroy g_wl_surface, 0
  mov rdi, [rel g_wl_display]
  ccall wl_display_disconnect
  mov qword [rel g_wl_display], 0
.done:
  return
endproc

; --- public API ---

proc eng_quit
  mov dword [rel g_win_quit], 1
  return
endproc

proc eng_input_get
  lea rax, [rel input]
  return
endproc

; void eng_fullscreen(int on)
proc eng_fullscreen
  cmp qword [rel g_x_conn], 0
  je .wayland
  call x11_fullscreen
  return
.wayland:
  cmp qword [rel toplevel], 0
  je .done
  xor r9d, r9d                       ; compositor picks the output
  test edi, edi
  jz .off
  wlreq [rel toplevel], 11, 0, 1
  return
.off:
  wlreq [rel toplevel], 12, 0, 1
.done:
  return
endproc

; void eng_mouse_capture(int on). No-op without pointer-constraints.
proc eng_mouse_capture, 32
  cmp qword [rel g_x_conn], 0
  je .wayland
  test edi, edi
  setnz dil
  movzx edi, dil
  call x11_capture
  return
.wayland:
  test edi, edi
  jz .off
  cmp qword [rel locked], 0
  jne .done
  cmp qword [rel constraints], 0
  je .done
  mov rax, [rel pointer]
  test rax, rax
  jz .done
  mov [rsp + 8], rax
  mov rax, [rel g_wl_surface]
  mov [rsp], rax
  mov qword [rsp + 16], 0            ; whole surface
  mov qword [rsp + 24], LIFETIME_PERSISTENT
  xor r9d, r9d
  wlreq [rel constraints], 1, zwp_locked_pointer_v1, 1
  mov [rel locked], rax
  call hide_cursor
  return
.off:
  wldestroy locked, 0
.done:
  return
endproc
