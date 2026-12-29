; X11 window and input, for where no Wayland compositor takes windows: Steam Deck's Game Mode, X11 desktops.
; window.asm calls these. Keys, buttons and text end in the same handlers and the same eng_input.
%include "abi.inc"
%include "engine.inc"

%define BTN_LEFT          0x110
%define WHEEL_STEP        10           ; what Wayland compositors send for a notch
%define KEY_OFFSET        8            ; X keycodes over evdev's
%define USE_CORE_KBD      0x100
%define ATOM_ATOM         4
%define ATOM_STRING       31
%define ATOM_WM_NAME      39
%define ATOM_WM_CLASS     67
%define CW_EVENTS         0x800
%define CW_CURSOR         0x4000
%define POINTER_EVENTS    (4 | 8 | 0x40)               ; buttons down and up, motion
%define WINDOW_EVENTS     (1 | 2 | POINTER_EVENTS | 0x20000 | 0x200000)   ; and keys, structure, focus
%define XI_RAW_MOTION     17

%define EV_KEY_PRESS      2
%define EV_KEY_RELEASE    3
%define EV_BUTTON_PRESS   4
%define EV_BUTTON_RELEASE 5
%define EV_MOTION         6
%define EV_FOCUS_IN       9
%define EV_FOCUS_OUT      10
%define EV_CONFIGURE      22
%define EV_MESSAGE        33
%define EV_MAPPING        34
%define EV_GENERIC        35

extern g_flags, g_win_w, g_win_h, g_win_quit, g_input, g_xkb_context, g_xkb_state
extern on_key, on_ptr_button, type_key, clear_keys

section .bss
alignb 8
global g_x_conn, g_x_window
g_x_conn:       resq 1                 ; 0: the window is not on X11
g_x_window:     resd 1
root:           resd 1
root_size:      resd 1                 ; two u16
cursor:         resd 1                 ; an empty one
xi_opcode:      resd 1                 ; 0: no raw motion
xkb_event:      resd 1
xkb_device:     resd 1
keymap_stale:   resd 1
captured:       resd 1
raw_seen:       resd 1                 ; motion comes from raw events, not from the pointer's way
last_x:         resd 1
last_y:         resd 1
device_mode:    resb 256               ; by device id: 0 not asked yet, 1 relative, 2 absolute
atoms:
.protocols:     resd 1
.delete:        resd 1
.state:         resd 1
.fullscreen:    resd 1
.name:          resd 1
.utf8:          resd 1
.gamescope:     resd 1

section .rodata
atom_names:     db "WM_PROTOCOLS", 0, "WM_DELETE_WINDOW", 0, "_NET_WM_STATE", 0, "_NET_WM_STATE_FULLSCREEN", 0
                db "_NET_WM_NAME", 0, "UTF8_STRING", 0, "GAMESCOPE_XWAYLAND_SERVER_ID", 0, 0
wm_class:       db "engine-asm", 0, "engine-asm", 0
wm_class_end:
align 4
pixel:          dw 0, 0, 1, 1
raw_mask:       dw 1, 1                ; all master devices, one word
                dd 1 << XI_RAW_MOTION
align 8
fixed_32:       dq 0x3df0000000000000  ; 2^-32
buttons:        db 0, 0, 2, 1, 0, 0, 0, 0, 3, 4        ; X button to eng_input bit

section .text

; Bytes up to the terminator of rdi in rax. Clobbers nothing else.
strlen_:
  xor eax, eax
.next:
  cmp byte [rdi + rax], 0
  je .done
  inc rax
  jmp .next
.done:
  ret

; x11_init(const char *title, u32 w, u32 h, u32 flags): 1, or 0 if there is no X server
proc x11_init, 96, rbx, r12, r13, r14, r15
  mov r12, rdi
  mov r13d, esi
  mov r14d, edx
  mov r15d, ecx
  xor edi, edi
  lea rsi, [rsp + 64]
  ccall xcb_connect
  mov rbx, rax
  mov rdi, rax
  ccall xcb_connection_has_error
  test eax, eax
  jz .connected
  mov rdi, rbx
  ccall xcb_disconnect
  xor eax, eax
  return
.connected:
  mov [rel g_x_conn], rbx
  mov rdi, rbx
  ccall xcb_get_setup
  mov rdi, rax
  ccall xcb_setup_roots_iterator
  mov [rsp + 72], rax                  ; the iterator: screen, then two ints
  mov [rsp + 80], rdx
.screen:
  dec dword [rsp + 64]
  js .screen_found
  lea rdi, [rsp + 72]
  ccall xcb_screen_next
  jmp .screen
.screen_found:
  mov rax, [rsp + 72]
  mov ecx, [rax]                       ; xcb_screen_t: root, 20 width, 22 height
  mov [rel root], ecx
  mov ecx, [rax + 20]
  mov [rel root_size], ecx

  call intern_atoms
  call make_cursor

  ; Gamescope shows one window at a time and leaves its size alone: take the whole screen
  mov rdi, rbx
  xor esi, esi
  mov edx, [rel root]
  mov ecx, [rel atoms.gamescope]
  xor r8d, r8d
  xor r9d, r9d
  mov qword [rsp], 1
  ccall xcb_get_property
  mov rdi, rbx
  mov esi, eax
  xor edx, edx
  ccall xcb_get_property_reply
  test rax, rax
  jz .no_gamescope
  mov ecx, [rax + 8]                   ; type, 0 without such a property
  mov [rsp + 64], ecx
  mov rdi, rax
  ccall free
  cmp dword [rsp + 64], 0
  je .no_gamescope
  movzx r13d, word [rel root_size]
  movzx r14d, word [rel root_size + 2]
  or r15d, ENG_FULLSCREEN
.no_gamescope:
  mov [rel g_win_w], r13d
  mov [rel g_win_h], r14d

  mov rdi, rbx
  ccall xcb_generate_id
  mov [rel g_x_window], eax
  mov dword [rsp + 64], WINDOW_EVENTS
  mov eax, [rel cursor]
  mov [rsp + 68], eax
  mov rdi, rbx
  xor esi, esi                         ; depth and visual of the root
  mov edx, [rel g_x_window]
  mov ecx, [rel root]
  xor r8d, r8d
  xor r9d, r9d
  mov [rsp], r13
  mov [rsp + 8], r14
  mov qword [rsp + 16], 0              ; border
  mov qword [rsp + 24], 1              ; input and output
  mov qword [rsp + 32], 0
  mov eax, CW_EVENTS
  test r15d, ENG_FX                    ; those draw their own cursor
  jz .cursor_kept
  or eax, CW_CURSOR
.cursor_kept:
  mov [rsp + 40], rax
  lea rax, [rsp + 64]
  mov [rsp + 48], rax
  ccall xcb_create_window

%macro property 5                      ; atom, type, format, count, data
  mov rdi, rbx
  xor esi, esi
  mov edx, [rel g_x_window]
  mov ecx, %1
  mov r8d, %2
  mov r9d, %3
  mov rax, %4
  mov [rsp], rax
  lea rax, %5
  mov [rsp + 8], rax
  ccall xcb_change_property
%endmacro
  test r12, r12
  jnz .has_title
  lstr r12, "engine"
.has_title:
  mov rdi, r12
  call strlen_
  mov r13, rax
  property ATOM_WM_NAME, ATOM_STRING, 8, r13, [r12]
  property [rel atoms.name], [rel atoms.utf8], 8, r13, [r12]
  property ATOM_WM_CLASS, ATOM_STRING, 8, wm_class_end - wm_class, [rel wm_class]
  property [rel atoms.protocols], ATOM_ATOM, 32, 1, [rel atoms.delete]
  test r15d, ENG_FULLSCREEN
  jz .windowed
  property [rel atoms.state], ATOM_ATOM, 32, 1, [rel atoms.fullscreen]
.windowed:

  call keyboard_init
  call raw_init
  mov rdi, rbx
  mov esi, [rel g_x_window]
  ccall xcb_map_window
  mov rdi, rbx
  ccall xcb_flush
  mov eax, 1
  return
endproc

proc intern_atoms, 0, rbx, r12, r13, r14
  mov rbx, [rel g_x_conn]
  lea r12, [rel atom_names]
  lea r13, [rel atoms]
.next:
  mov rdi, r12
  call strlen_
  mov r14, rax
  test rax, rax
  jz .done
  mov rdi, rbx
  xor esi, esi
  mov edx, r14d
  mov rcx, r12
  ccall xcb_intern_atom
  mov rdi, rbx
  mov esi, eax
  xor edx, edx
  ccall xcb_intern_atom_reply
  test rax, rax
  jz .failed
  mov ecx, [rax + 8]
  mov [r13], ecx
  mov rdi, rax
  ccall free
.failed:
  lea r12, [r12 + r14 + 1]
  add r13, 4
  jmp .next
.done:
  return
endproc

; A cursor of one pixel that is not there
proc make_cursor, 48, rbx, r12, r13
  mov rbx, [rel g_x_conn]
  mov rdi, rbx
  ccall xcb_generate_id
  mov r12d, eax                        ; bitmap
  mov rdi, rbx
  ccall xcb_generate_id
  mov r13d, eax                        ; graphics context, draws zeros until told otherwise
  mov rdi, rbx
  ccall xcb_generate_id
  mov [rel cursor], eax
  mov rdi, rbx
  mov esi, 1
  mov edx, r12d
  mov ecx, [rel root]
  mov r8d, 1
  mov r9d, 1
  ccall xcb_create_pixmap
  mov rdi, rbx
  mov esi, r13d
  mov edx, r12d
  xor ecx, ecx
  xor r8d, r8d
  ccall xcb_create_gc
  mov rdi, rbx
  mov esi, r12d
  mov edx, r13d
  mov ecx, 1
  lea r8, [rel pixel]
  ccall xcb_poly_fill_rectangle
  vpxor xmm0, xmm0, xmm0               ; colours and hot spot
  vmovdqu [rsp], ymm0
  vmovdqu [rsp + 32], xmm0
  vzeroupper
  mov rdi, rbx
  mov esi, [rel cursor]
  mov edx, r12d
  mov ecx, r12d
  xor r8d, r8d
  xor r9d, r9d
  ccall xcb_create_cursor
  mov rdi, rbx
  mov esi, r13d
  ccall xcb_free_gc
  mov rdi, rbx
  mov esi, r12d
  ccall xcb_free_pixmap
  return
endproc

; The layout for text, news of its changes, and held keys that repeat without being let go
proc keyboard_init, 32, rbx
  mov rbx, [rel g_x_conn]
  mov rdi, rbx
  mov esi, 1                           ; the version libxkbcommon-x11 wants
  xor edx, edx
  xor ecx, ecx
  xor r8d, r8d
  xor r9d, r9d
  lea rax, [rsp + 16]
  mov [rsp], rax                       ; where its events begin
  mov qword [rsp + 8], 0
  mov dword [rsp + 16], 0
  ccall xkb_x11_setup_xkb_extension
  test eax, eax
  jz .done                             ; keys still work, text does not
  movzx eax, byte [rsp + 16]
  mov [rel xkb_event], eax
  mov rdi, rbx
  ccall xkb_x11_get_core_keyboard_device_id
  mov [rel xkb_device], eax
  mov rdi, rbx
  mov esi, USE_CORE_KBD
  mov edx, 3                           ; new keyboard, map
  xor ecx, ecx
  mov r8d, 3
  mov r9d, 0xff
  mov qword [rsp], 0xff
  mov qword [rsp + 8], 0
  ccall xcb_xkb_select_events
  mov rdi, rbx
  mov esi, USE_CORE_KBD
  mov edx, 1                           ; detectable auto-repeat
  mov ecx, 1
  xor r8d, r8d
  xor r9d, r9d
  mov qword [rsp], 0
  ccall xcb_xkb_per_client_flags
  mov rdi, rbx
  mov esi, eax
  xor edx, edx
  ccall xcb_xkb_per_client_flags_reply
  mov rdi, rax
  ccall free
  xor edi, edi
  ccall xkb_context_new
  mov [rel g_xkb_context], rax
  call load_keymap
.done:
  return
endproc

proc load_keymap, 0, rbx, r12
  mov dword [rel keymap_stale], 0
  mov rdi, [rel g_xkb_context]
  test rdi, rdi
  jz .done
  mov rsi, [rel g_x_conn]
  mov edx, [rel xkb_device]
  xor ecx, ecx
  ccall xkb_x11_keymap_new_from_device
  test rax, rax
  jz .done                             ; the old one stays
  mov rbx, rax
  mov rdi, rax
  mov rsi, [rel g_x_conn]
  mov edx, [rel xkb_device]
  ccall xkb_x11_state_new_from_device
  mov r12, rax
  mov rdi, rbx
  ccall xkb_keymap_unref               ; the state keeps it
  test r12, r12
  jz .done
  mov rdi, [rel g_xkb_state]
  mov [rel g_xkb_state], r12
  ccall xkb_state_unref                ; accepts null
.done:
  return
endproc

; Unaccelerated motion, which also goes on when the pointer cannot
proc raw_init, 0, rbx
  mov rbx, [rel g_x_conn]
  mov rdi, rbx
  cdata rsi, xcb_input_id
  ccall xcb_get_extension_data
  test rax, rax
  jz .done
  cmp byte [rax + 8], 0                ; present
  je .done
  movzx eax, byte [rax + 9]
  mov [rel xi_opcode], eax
  mov rdi, rbx
  mov esi, 2                           ; 2.2: raw events come during a grab as well
  mov edx, 2
  ccall xcb_input_xi_query_version
  mov rdi, rbx
  mov esi, eax
  xor edx, edx
  ccall xcb_input_xi_query_version_reply
  mov rdi, rax
  ccall free
  mov rdi, rbx
  mov esi, [rel root]
  mov edx, 1
  lea rcx, [rel raw_mask]
  ccall xcb_input_xi_select_events
.done:
  return
endproc

; Handles all that has come, without waiting
proc x11_poll, 0, rbx, r12
  mov r12, [rel g_x_conn]
.next:
  mov rdi, r12
  ccall xcb_poll_for_event
  test rax, rax
  jz .empty
  mov rbx, rax
  mov rdi, rax
  call handle
  mov rdi, rbx
  ccall free
  jmp .next
.empty:
  mov rdi, r12
  ccall xcb_flush
  mov rdi, r12
  ccall xcb_connection_has_error
  test eax, eax
  jz .done
  logln "engine: lost the X11 connection"
  mov dword [rel g_win_quit], 1
.done:
  return
endproc

; handle(xcb_generic_event_t *)
proc handle, 0, rbx
  mov rbx, rdi
  movzx eax, byte [rbx]
  and eax, 0x7f
  cmp eax, EV_MOTION
  je .motion
  cmp eax, EV_GENERIC
  je .generic
  cmp eax, EV_KEY_PRESS
  je .key
  cmp eax, EV_KEY_RELEASE
  je .key
  cmp eax, EV_BUTTON_PRESS
  je .button
  cmp eax, EV_BUTTON_RELEASE
  je .button
  cmp eax, EV_FOCUS_IN
  je .focus
  cmp eax, EV_FOCUS_OUT
  je .focus
  cmp eax, EV_CONFIGURE
  je .configure
  cmp eax, EV_MESSAGE
  je .message
  cmp eax, EV_MAPPING
  je .mapping
  test eax, eax                        ; an error
  jz .done
  cmp eax, [rel xkb_event]
  jne .done
.mapping:                              ; on-screen keyboards change the layout for a key they need
  mov dword [rel keymap_stale], 1
  return

.motion:
  mov rdi, rbx
  call moved
  return
.generic:
  mov eax, [rel xi_opcode]
  cmp al, [rbx + 1]
  jne .done
  cmp word [rbx + 8], XI_RAW_MOTION
  jne .done
  mov rdi, rbx
  call raw_moved
  return
.key:
  mov rdi, rbx
  call key
  return

.button:
  xor r9d, r9d
  cmp eax, EV_BUTTON_PRESS
  sete r9b
  movzx eax, byte [rbx + 1]
  cmp eax, 9
  ja .done
  lea ecx, [rax - 4]
  cmp ecx, 1
  jbe .wheel
  lea ecx, [rax - 1]                   ; 1 to 3, 8 and 9: 6 and 7 are a wheel sideways
  cmp ecx, 2
  jbe .known
  cmp eax, 8
  jb .done
.known:
  lea rcx, [rel buttons]
  movzx r8d, byte [rcx + rax]
  add r8d, BTN_LEFT
  call on_ptr_button
  return
.wheel:                                ; 4 is up, 5 down
  test r9d, r9d
  jz .done
  imul ecx, ecx, 2 * WHEEL_STEP
  sub ecx, WHEEL_STEP
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm0, xmm0, ecx
  vaddss xmm0, xmm0, [rel g_input + eng_input.wheel]
  vmovss [rel g_input + eng_input.wheel], xmm0
  return

.focus:
  movzx ecx, byte [rbx + 8]
  dec ecx
  cmp ecx, 1
  jbe .done                            ; a grab began or ended, the focus stays
  cmp eax, EV_FOCUS_IN
  jne .unfocus
  mov dword [rel g_input + eng_input.focused], 1
  return
.unfocus:
  mov dword [rel g_input + eng_input.focused], 0
  mov dword [rel g_input + eng_input.buttons], 0
  call clear_keys
  xor edi, edi
  call x11_capture                     ; or the pointer would be stuck in here
  return

.configure:
  movzx eax, word [rbx + 20]
  movzx ecx, word [rbx + 22]
  mov [rel g_win_w], eax
  mov [rel g_win_h], ecx
  return

.message:
  mov eax, [rbx + 8]
  cmp eax, [rel atoms.protocols]
  jne .done
  mov eax, [rbx + 12]
  cmp eax, [rel atoms.delete]
  jne .done
  mov dword [rel g_win_quit], 1
.done:
  return
endproc

; key(xcb_key_press_event_t *), pressed or let go
proc key, 16, rbx, r12
  mov rbx, rdi
  movzx r12d, byte [rbx + 1]
  sub r12d, KEY_OFFSET
  js .done
  cmp dword [rel keymap_stale], 0
  je .keymap_ok
  call load_keymap
.keymap_ok:
  mov rdi, [rel g_xkb_state]
  test rdi, rdi
  jz .no_state
  movzx eax, word [rbx + 28]           ; modifiers, the layout's number in bits 13 and 14
  movzx esi, al
  shr eax, 13
  and eax, 3
  mov [rsp], rax
  xor edx, edx
  xor ecx, ecx
  xor r8d, r8d
  xor r9d, r9d
  ccall xkb_state_update_mask
.no_state:
  xor r9d, r9d
  mov al, [rbx]
  and al, 0x7f
  cmp al, EV_KEY_PRESS
  jne .send
  mov r9d, 1
  mov ecx, r12d
  shr ecx, 6
  lea rdx, [rel g_input]
  mov rax, [rdx + eng_input.keys_down + rcx * 8]
  bt rax, r12
  jnc .send
  mov edi, r12d                        ; held: it repeats
  call type_key
  return
.send:
  mov r8d, r12d
  call on_key
.done:
  return
endproc

; moved(xcb_motion_notify_event_t *)
proc moved
  movsx ecx, word [rdi + 24]
  movsx edx, word [rdi + 26]
  cmp dword [rel captured], 0
  jne .captured
  vxorps xmm1, xmm1, xmm1
  vcvtsi2ss xmm0, xmm1, ecx
  vmovss [rel g_input + eng_input.mouse_x], xmm0
  vcvtsi2ss xmm0, xmm1, edx
  vmovss [rel g_input + eng_input.mouse_y], xmm0
  return
.captured:                             ; the pointer is kept near the middle, or it would stop at an edge
  mov r8d, [rel g_win_w]
  shr r8d, 1
  mov r9d, [rel g_win_h]
  shr r9d, 1
  mov eax, ecx
  xor eax, r8d
  mov esi, edx
  xor esi, r9d
  or eax, esi
  jz .store                            ; put there by us
  cmp dword [rel raw_seen], 0
  jne .far
  vxorps xmm1, xmm1, xmm1
  mov eax, ecx
  sub eax, [rel last_x]
  vcvtsi2ss xmm0, xmm1, eax
  vaddss xmm0, xmm0, [rel g_input + eng_input.mouse_dx]
  vmovss [rel g_input + eng_input.mouse_dx], xmm0
  mov eax, edx
  sub eax, [rel last_y]
  vcvtsi2ss xmm0, xmm1, eax
  vaddss xmm0, xmm0, [rel g_input + eng_input.mouse_dy]
  vmovss [rel g_input + eng_input.mouse_dy], xmm0
.far:
  mov [rel last_x], ecx
  mov [rel last_y], edx
  sub ecx, r8d
  mov eax, ecx
  neg eax
  cmovs eax, ecx
  shr r8d, 1
  cmp eax, r8d
  ja .back
  sub edx, r9d
  mov eax, edx
  neg eax
  cmovs eax, edx
  shr r9d, 1
  cmp eax, r9d
  ja .back
  return
.back:
  call warp_middle
  return
.store:
  mov [rel last_x], ecx
  mov [rel last_y], edx
  return
endproc

proc warp_middle, 32
  mov rdi, [rel g_x_conn]
  xor esi, esi
  mov edx, [rel g_x_window]
  xor ecx, ecx
  xor r8d, r8d
  xor r9d, r9d
  mov qword [rsp], 0
  mov eax, [rel g_win_w]
  shr eax, 1
  mov [rsp + 8], rax
  mov eax, [rel g_win_h]
  shr eax, 1
  mov [rsp + 16], rax
  ccall xcb_warp_pointer
  return
endproc

; raw_moved(xcb_input_raw_motion_event_t *): a mask of the axes at 36, then for each axis in it a number as the
; pointer moves, then for each one as the device sent it. Numbers are a whole i32 and a u32 fraction.
proc raw_moved, 0, rbx
  mov rbx, rdi
  cmp dword [rel g_input + eng_input.focused], 0
  je .done
  movzx edi, word [rbx + 20]           ; the device it comes from
  cmp edi, 255
  ja .done
  lea rax, [rel device_mode]
  movzx eax, byte [rax + rdi]
  test eax, eax
  jnz .known
  call ask_device
.known:
  cmp eax, 1
  jne .done                            ; a place, not a way
  mov dword [rel raw_seen], 1
  movzx ecx, word [rbx + 22]           ; words of the mask
  test ecx, ecx
  jz .done
  lea rsi, [rbx + 36]
  lea rdi, [rsi + rcx * 4]
  xor edx, edx
.count:                                ; axes, to step over the first set of numbers
  popcnt eax, [rsi + rcx * 4 - 4]
  add edx, eax
  dec ecx
  jnz .count
  lea rdi, [rdi + rdx * 8]
  vxorps xmm3, xmm3, xmm3
  mov ecx, [rsi]
%macro axis 2                          ; bit, field
  test ecx, 1 << %1
  jz %%none
  mov rax, [rdi]
  rol rax, 32
  vcvtsi2sd xmm0, xmm3, rax
  vmulsd xmm0, xmm0, [rel fixed_32]
  vcvtsd2ss xmm0, xmm0, xmm0
  vaddss xmm0, xmm0, [rel g_input + eng_input.%2]
  vmovss [rel g_input + eng_input.%2], xmm0
  add rdi, 8
%%none:
%endmacro
  axis 0, mouse_dx
  axis 1, mouse_dy
.done:
  return
endproc

; ask_device(u32 id) -> eax = 1 if its first axis is relative, else 2. Remembered in device_mode.
proc ask_device, 0, rbx, r12
  mov r12d, edi
  mov rdi, [rel g_x_conn]
  mov esi, r12d
  ccall xcb_input_xi_query_device
  mov rdi, [rel g_x_conn]
  mov esi, eax
  xor edx, edx
  ccall xcb_input_xi_query_device_reply
  mov rbx, rax
  mov r8d, 2
  test rax, rax
  jz .store
  mov rdi, rax
  ccall xcb_input_xi_query_device_infos_iterator
  mov r8d, 2
  test edx, edx                        ; devices left
  jle .store
  movzx ecx, word [rax + 6]            ; classes
  movzx edx, word [rax + 8]            ; bytes of the name, filled up to four
  add edx, 3
  and edx, -4
  lea rax, [rax + rdx + 12]
.class:
  dec ecx
  js .store
  cmp word [rax], 2                    ; a valuator: 6 its number, 40 its mode
  jne .next
  cmp word [rax + 6], 0
  jne .next
  cmp byte [rax + 40], 0
  jne .store
  mov r8d, 1
  jmp .store
.next:
  movzx edx, word [rax + 2]
  lea rax, [rax + rdx * 4]
  jmp .class
.store:
  lea rax, [rel device_mode]
  mov [rax + r12], r8b
  mov r12d, r8d
  mov rdi, rbx
  ccall free                           ; accepts null
  mov eax, r12d
  return
endproc

; x11_capture(int on). The game asks every frame, so a grab that fails is tried again.
proc x11_capture, 32, rbx
  mov rbx, [rel g_x_conn]
  cmp edi, [rel captured]
  je .done
  test edi, edi
  jz .off
  cmp dword [rel g_input + eng_input.focused], 0
  je .done
  mov rdi, rbx
  xor esi, esi                         ; events for the grab alone, or raw ones come twice
  mov edx, [rel g_x_window]
  mov ecx, POINTER_EVENTS
  mov r8d, 1                           ; neither pointer nor keyboard stops
  mov r9d, 1
  mov eax, [rel g_x_window]            ; confined to it
  mov [rsp], rax
  mov eax, [rel cursor]
  mov [rsp + 8], rax
  mov qword [rsp + 16], 0
  ccall xcb_grab_pointer
  mov rdi, rbx
  mov esi, eax
  xor edx, edx
  ccall xcb_grab_pointer_reply
  test rax, rax
  jz .done
  xor ecx, ecx
  cmp byte [rax + 1], 0                ; status
  sete cl
  mov [rel captured], ecx
  mov rdi, rax
  ccall free
  cmp dword [rel captured], 0
  je .done
  mov eax, [rel g_win_w]
  shr eax, 1
  mov [rel last_x], eax
  mov eax, [rel g_win_h]
  shr eax, 1
  mov [rel last_y], eax
  call warp_middle
  return
.off:
  mov dword [rel captured], 0
  mov rdi, rbx
  xor esi, esi
  ccall xcb_ungrab_pointer
  mov rdi, rbx
  ccall xcb_flush
.done:
  return
endproc

; x11_fullscreen(int on): asks the window manager
proc x11_fullscreen, 32
  xor eax, eax
  test edi, edi
  setnz al
  mov dword [rsp], EV_MESSAGE | 32 << 8
  mov ecx, [rel g_x_window]
  mov [rsp + 4], ecx
  mov ecx, [rel atoms.state]
  mov [rsp + 8], ecx
  mov [rsp + 12], eax
  mov ecx, [rel atoms.fullscreen]
  mov [rsp + 16], ecx
  mov dword [rsp + 20], 0
  mov dword [rsp + 24], 1              ; asked for by the program itself
  mov dword [rsp + 28], 0
  mov rdi, [rel g_x_conn]
  xor esi, esi
  mov edx, [rel root]
  mov ecx, 0x80000 | 0x100000          ; substructure notify and redirect
  mov r8, rsp
  ccall xcb_send_event
  mov rdi, [rel g_x_conn]
  ccall xcb_flush
  return
endproc

proc x11_shutdown
  mov rdi, [rel g_x_conn]
  ccall xcb_disconnect
  mov qword [rel g_x_conn], 0
  return
endproc
