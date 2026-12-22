; Fly-through demo.
; Options: --scene FILE, --validate, --vsync, --frames N
; Keys: WASD move, Q/E down/up, Shift faster, M mouse look, F fullscreen, Esc quits
%include "abi.inc"
%include "engine.inc"

section .rodata
title:         db "engine-asm demo", 0
default_scene: db "build/assets/demo.pak", 0
align 4
look_speed:    dd 0.002
move_speed:    dd 4.0
shift_factor:  dd 5.0
max_pitch:     dd 1.55
min_pitch:     dd -1.55

section .data
align 8
desc:
istruc eng_desc
  at .title,  dq title
  at .width,  dd 1280
  at .height, dd 720
  at .init,   dq init
  at .update, dq update
iend
scene_path:    dq default_scene
camera:
istruc eng_camera
  at .pos,    dd 0.0, 3.0, 14.0
  at .yaw,    dd 0.0
  at .pitch,  dd 0.0
  at .fov_y,  dd 1.1
  at .near,   dd 0.05
iend

section .bss
fullscreen:    resd 1
captured:      resd 1

section .text
global _start:function
_start:
  xor ebp, ebp
  mov rdi, [rsp]
  lea rsi, [rsp + 8]
  and rsp, -16
  call parse_args
  lea rdi, [rel desc]
  call eng_run
  mov edi, eax
  ccall exit                           ; run libc and driver atexit handlers

; option "--name", label : jump to label unless the current argument matches
%macro option 2
  mov rdi, [rbx - 8]
  lstr rsi, %1
  call eng_streq
  test eax, eax
  jz %2
%endmacro
; Next argument in rdi, or usage
%macro value 0
  mov rdi, [rbx]
  test rdi, rdi
  jz .bad
  add rbx, 8
%endmacro

; parse_args(argc, argv). argv is NULL terminated.
proc parse_args, 0, rbx
  lea rbx, [rsi + 8]
.next:
  cmp qword [rbx], 0
  je .done
  add rbx, 8
  option "--validate", .vsync
  or dword [rel desc + eng_desc.flags], ENG_VALIDATION
  jmp .next
.vsync:
  option "--vsync", .frames
  or dword [rel desc + eng_desc.flags], ENG_VSYNC
  jmp .next
.frames:
  option "--frames", .scene
  value
  call eng_parse_u64
  mov [rel desc + eng_desc.max_frames], rax
  jmp .next
.scene:
  option "--scene", .bad
  value
  mov [rel scene_path], rdi
  jmp .next
.bad:
  panic "usage: demo [--scene FILE] [--validate] [--vsync] [--frames N]"
.done:
  return
endproc

; void init(void *user)
proc init
  mov rdi, [rel scene_path]
  xor esi, esi
  call eng_scene_load
  test eax, eax
  jz .ok
  panic "cannot load the scene. Build one with: make assets"
.ok:
  lea rdi, [rel camera]
  call eng_camera_set
  return
endproc

; void update(void *user, const eng_frame *frame)
proc update, 0, rbx, r12
  mov r12, rsi
  call eng_input_get
  mov rbx, rax
  mov rax, [rbx + eng_input.keys_pressed]
  bt rax, KEY_ESC
  jnc .fullscreen
  call eng_quit
.fullscreen:
  mov rax, [rbx + eng_input.keys_pressed]
  bt rax, KEY_F
  jnc .capture
  mov edi, [rel fullscreen]
  xor edi, 1
  mov [rel fullscreen], edi
  call eng_fullscreen
.capture:
  mov rax, [rbx + eng_input.keys_pressed]
  bt rax, KEY_M
  jnc .move
  mov edi, [rel captured]
  xor edi, 1
  mov [rel captured], edi
  call eng_mouse_capture
.move:
  mov rdi, rbx
  vmovss xmm0, [r12 + eng_frame.dt]
  call fly
  lea rdi, [rel camera]
  call eng_camera_set
  return
endproc

; axis xmm, positive key, negative key : -1, 0 or 1
%macro axis 3
  xor eax, eax
  bt rcx, %2
  adc eax, 0
  bt rcx, %3
  sbb eax, 0
  vcvtsi2ss %1, xmm15, eax
%endmacro

; fly(const eng_input *, float dt)
proc fly, 32, rbx
  mov rbx, rdi
  vmovss [rsp + 16], xmm0
  cmp dword [rel captured], 0
  je .angles
  vmovss xmm1, [rbx + eng_input.mouse_dx]
  vmulss xmm1, xmm1, [rel look_speed]
  vmovss xmm2, [rel camera + eng_camera.yaw]
  vsubss xmm2, xmm2, xmm1
  vmovss [rel camera + eng_camera.yaw], xmm2
  vmovss xmm1, [rbx + eng_input.mouse_dy]
  vmulss xmm1, xmm1, [rel look_speed]
  vmovss xmm2, [rel camera + eng_camera.pitch]
  vsubss xmm2, xmm2, xmm1
  vminss xmm2, xmm2, [rel max_pitch]
  vmaxss xmm2, xmm2, [rel min_pitch]
  vmovss [rel camera + eng_camera.pitch], xmm2
.angles:
  lea rdi, [rel camera + eng_camera.yaw]  ; yaw, pitch
  mov rsi, rsp
  lea rdx, [rsp + 8]
  mov ecx, 2
  call eng_sincos                      ; [rsp] sy sp, [rsp + 8] cy cp

  mov rcx, [rbx + eng_input.keys_down]
  vxorps xmm15, xmm15, xmm15
  axis xmm0, KEY_D, KEY_A              ; right
  axis xmm1, KEY_E, KEY_Q              ; up
  axis xmm2, KEY_W, KEY_S              ; forward
  vmovss xmm3, [rsp + 16]
  vmulss xmm3, xmm3, [rel move_speed]
  bt rcx, KEY_SHIFT
  jnc .step
  vmulss xmm3, xmm3, [rel shift_factor]
.step:
  vmulss xmm0, xmm0, xmm3
  vmulss xmm1, xmm1, xmm3
  vmulss xmm2, xmm2, xmm3
  vmovss xmm4, [rsp]                   ; sin yaw
  vmovss xmm5, [rsp + 8]               ; cos yaw
  vmulss xmm6, xmm2, [rsp + 12]        ; forward along the ground
  vfmadd231ss xmm1, xmm2, [rsp + 4]    ; up += forward * sin pitch
  vmulss xmm7, xmm0, xmm5
  vfnmadd231ss xmm7, xmm6, xmm4        ; x = right cy - forward sy cp
  vmulss xmm8, xmm0, xmm4
  vfmadd231ss xmm8, xmm6, xmm5         ; -z = right sy + forward cy cp
  vaddss xmm7, xmm7, [rel camera + eng_camera.pos]
  vaddss xmm1, xmm1, [rel camera + eng_camera.pos + 4]
  vmovss xmm9, [rel camera + eng_camera.pos + 8]
  vsubss xmm9, xmm9, xmm8
  vmovss [rel camera + eng_camera.pos], xmm7
  vmovss [rel camera + eng_camera.pos + 4], xmm1
  vmovss [rel camera + eng_camera.pos + 8], xmm9
  return
endproc
