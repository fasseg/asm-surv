; Fly-through demo.
; Options: --scene FILE, --validate, --vsync, --frames N
;   --pos X Y Z YAW PITCH   start pose, integers in 1/100 units and degrees
;   --stress N              N extra spinning instances
;   --lights N              moving point lights, 64 by default, 256 at most
;   --fullscreen
;   --headless              no window, for tests and benchmarks
;   --size W H              window or headless size
;   --path                  turn the camera a full circle every 600 frames, for benchmarks
;   --overlay               start with the timing overlay on
;   --shot FILE             save frame 30 and quit, at a fixed 60 steps per second
; Keys: WASD move, Q/E down/up, Shift faster, M mouse look, F fullscreen, O overlay, Esc quits
%include "abi.inc"
%include "engine.inc"

%define SHOT_FRAME 30

section .rodata
align 32
iota:          dd 0, 1, 2, 3, 4, 5, 6, 7
phase_mask:    times 8 dd 1023         ; keeps angles small and exact
title:         db "engine-asm demo", 0
default_scene: db "build/assets/demo.pak", 0
align 4
look_speed:    dd 0.002
move_speed:    dd 4.0
shift_factor:  dd 5.0
one:           dd 1.0
pose_scale:    dd 0.01, 0.01, 0.01, 0.017453293, 0.017453293
field_size:    dd 200.0
field_min:     dd -100.0
field_height:  dd 12.0
field_floor:   dd 0.5
size_range:    dd 0.4
size_min:      dd 0.1
phase_step:    dd 0.37
path_step:     dd 0.010471976          ; 2 pi / 600
frame_step:    dd 0.016666668
align 16
light_lo:      dd -20.0, -1000.0, -20.0, 0.0   ; lights stay near the middle of big scenes
light_hi:      dd 20.0, 1000.0, 20.0, 0.0
light_height:  dd 4.0                  ; above the scene's lowest point
light_floor:   dd 0.5
light_bob:     dd 0.4
light_radius:  dd 6.0
light_power:   dd 6.0
light_dim:     dd 0.5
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

lights:        dq 64
seed:          dd 0x2545f491

section .bss
alignb 8
shot_path:     resq 1
stress:        resq 1
first_extra:   resq 1
spin_time:     resd 1
start_yaw:     resd 1
path:          resd 1
fullscreen:    resd 1
overlay:       resd 1
alignb 16
light_data:    resb 256 * eng_light_size
light_base:    resd 256                ; heights the lights bob around
light_angle:   resd 256
light_sin:     resd 256
light_cos:     resd 256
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
proc parse_args, 0, rbx, r12, r13, r14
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
  option "--scene", .shot
  value
  mov [rel scene_path], rdi
  jmp .next
.shot:
  option "--shot", .stress
  value
  mov [rel shot_path], rdi
  jmp .next
.stress:
  option "--stress", .lights
  value
  call eng_parse_u64
  mov [rel stress], rax
  jmp .next
.lights:
  option "--lights", .overlay
  value
  call eng_parse_u64
  cmp rax, 256
  ja .bad
  mov [rel lights], rax
  jmp .next
.overlay:
  option "--overlay", .full
  mov dword [rel overlay], 1
  jmp .next
.full:
  option "--fullscreen", .path
  mov dword [rel fullscreen], 1
  or dword [rel desc + eng_desc.flags], ENG_FULLSCREEN
  jmp .next
.path:
  option "--path", .headless
  mov dword [rel path], 1
  jmp .next
.headless:
  option "--headless", .size
  or dword [rel desc + eng_desc.flags], ENG_HEADLESS
  jmp .next
.size:
  option "--size", .pos
  value
  call eng_parse_u64
  mov [rel desc + eng_desc.width], eax
  value
  call eng_parse_u64
  mov [rel desc + eng_desc.height], eax
  jmp .next
.pos:
  option "--pos", .bad
  lea r12, [rel camera]
  lea r13, [rel pose_scale]
  mov r14d, 5
.number:
  value
  call parse_signed
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm0, xmm0, rax
  vmulss xmm0, xmm0, [r13]
  vmovss [r12], xmm0
  add r12, 4                           ; pos, yaw and pitch are consecutive
  add r13, 4
  dec r14d
  jnz .number
  jmp .next
.bad:
  panic "usage: demo [--scene FILE] [--pos X Y Z YAW PITCH] [--stress N] [--lights N] [--overlay] [--fullscreen] [--headless] [--size W H] [--path] [--shot FILE] [--validate] [--vsync] [--frames N]"
.done:
  return
endproc

; i64 parse_signed(const char *)
proc parse_signed, 0, rbx, r12
  xor ebx, ebx
  cmp byte [rdi], '-'
  jne .digits
  inc rdi
  dec rbx
.digits:
  call eng_parse_u64
  xor rax, rbx
  sub rax, rbx
  return
endproc

; void init(void *user)
proc init, 0, rbx
  mov rdi, [rel scene_path]
  mov rsi, [rel stress]
  call eng_scene_load
  test eax, eax
  jz .ok
  panic "cannot load the scene. Build one with: make assets"
.ok:
  call eng_scene_get
  mov rbx, rax
  mov rax, [rbx + eng_scene.count]
  mov [rel first_extra], rax
  call scatter
  call place_lights
  mov eax, [rel camera + eng_camera.yaw]
  mov [rel start_yaw], eax
  mov edi, [rel overlay]
  call eng_overlay
  lea rdi, [rel camera]
  call eng_camera_set
  return
endproc

; uniform float in [0, 1) into xmm0
random:
  mov eax, [rel seed]
  mov edx, eax
  shl edx, 13
  xor eax, edx
  mov edx, eax
  shr edx, 17
  xor eax, edx
  mov edx, eax
  shl edx, 5
  xor eax, edx
  mov [rel seed], eax
  shr eax, 9
  or eax, 0x3f800000
  vmovd xmm0, eax
  vsubss xmm0, xmm0, [rel one]
  ret

; Append the --stress instances. rbx = scene.
%macro random_to 3                     ; stream, scale, offset
  call random
  vmulss xmm0, xmm0, [rel %2]
  vaddss xmm0, xmm0, [rel %3]
  mov rax, [rbx + eng_scene.transforms + eng_transforms.%1]
  vmovss [rax + r12 * 4], xmm0
%endmacro
proc scatter, 0, rbx, r12, r13
  mov r12, [rbx + eng_scene.count]
  mov r13, [rel stress]
  test r13, r13
  jz .done
  add r13, r12
.next:
  random_to px, field_size, field_min
  random_to py, field_height, field_floor
  random_to pz, field_size, field_min
  random_to scale, size_range, size_min
  xor ecx, ecx
  mov rax, [rbx + eng_scene.transforms + eng_transforms.qx]
  mov [rax + r12 * 4], ecx
  mov rax, [rbx + eng_scene.transforms + eng_transforms.qz]
  mov [rax + r12 * 4], ecx
  mov eax, r12d                        ; every mesh but the first, the ground
  mov ecx, [rbx + eng_scene.mesh_count]
  dec ecx
  mov edx, 1
  cmovz ecx, edx
  xor edx, edx
  div ecx
  inc edx
  cmp edx, [rbx + eng_scene.mesh_count]
  jb .mesh_ok
  xor edx, edx
.mesh_ok:
  mov rax, [rbx + eng_scene.mesh]
  mov [rax + r12 * 4], edx
  inc r12
  cmp r12, r13
  jb .next
  mov [rbx + eng_scene.count], r12
  vxorps xmm0, xmm0, xmm0
  call spin
  call eng_scene_changed
.done:
  return
endproc

; Random positions and hues for the lights. rbx = scene.
proc place_lights, 0, rbx, r12, r13
  vmovups xmm8, [rbx + eng_scene.bounds_min]
  vmaxps xmm8, xmm8, [rel light_lo]
  vmovups xmm9, [rbx + eng_scene.bounds_max - 4]  ; no read past the struct's vectors
  vpermilps xmm9, xmm9, 0x39
  vminps xmm9, xmm9, [rel light_hi]
  vsubps xmm9, xmm9, xmm8
  lea r12, [rel light_data]
  xor r13d, r13d
.next:
  cmp r13, [rel lights]
  jae .done
  call random
  vfmadd213ss xmm0, xmm9, xmm8
  vmovss [r12 + eng_light.pos], xmm0
  call random
  vmovss xmm1, [rel light_height]
  vfmadd213ss xmm0, xmm1, [rel light_floor]
  vmovshdup xmm1, xmm8
  vaddss xmm0, xmm0, xmm1
  lea rax, [rel light_base]
  vmovss [rax + r13 * 4], xmm0
  call random
  vunpckhps xmm1, xmm9, xmm9
  vunpckhps xmm2, xmm8, xmm8
  vfmadd213ss xmm0, xmm1, xmm2
  vmovss [r12 + eng_light.pos + 8], xmm0
  mov eax, [rel light_radius]
  mov [r12 + eng_light.radius], eax
  %assign c 0
  %rep 3
    call random
    vmulss xmm0, xmm0, xmm0            ; squared, for stronger colours
    vmulss xmm0, xmm0, [rel light_power]
    vaddss xmm0, xmm0, [rel light_dim]
    vmovss [r12 + eng_light.color + c], xmm0
    %assign c c + 4
  %endrep
  add r12, eng_light_size
  inc r13
  jmp .next
.done:
  return
endproc

; move_lights(float seconds)
proc move_lights
  vbroadcastss ymm0, xmm0
  lea rdi, [rel light_angle]
  vpxor xmm1, xmm1, xmm1               ; light index, 8 at a time
  xor eax, eax
.angles:
  vmovd xmm1, eax
  vpbroadcastd ymm1, xmm1
  vpaddd ymm1, ymm1, [rel iota]
  vcvtdq2ps ymm1, ymm1
  vaddps ymm1, ymm1, ymm0
  vmovups [rdi + rax * 4], ymm1
  add eax, 8
  cmp eax, 256
  jb .angles
  vzeroupper
  lea rsi, [rel light_sin]
  lea rdx, [rel light_cos]
  mov ecx, 256
  call eng_sincos
  lea rdi, [rel light_data]
  lea rsi, [rel light_sin]
  lea rdx, [rel light_base]
  xor ecx, ecx
.bob:
  vmovss xmm0, [rsi + rcx * 4]
  vmulss xmm0, xmm0, [rel light_bob]
  vaddss xmm0, xmm0, [rdx + rcx * 4]
  vmovss [rdi + eng_light.pos + 4], xmm0
  add rdi, eng_light_size
  inc ecx
  cmp ecx, 256
  jb .bob
  lea rdi, [rel light_data]
  mov esi, [rel lights]
  call eng_lights_set
  return
endproc

; spin(float seconds): turn the --stress instances about y, each with its own phase
proc spin
  vmovss [rel spin_time], xmm0
  mov rdx, [rel stress]
  test rdx, rdx
  jz .done
  lea rdi, [rel spin_job]
  xor esi, esi
  mov ecx, 1024
  call eng_parallel_for
.done:
  return
endproc

; job: (ctx, begin, end, worker) over stress instances
proc spin_job, 40, rbx, r12, r13, r14, r15
  mov r12, rsi
  mov r13, rdx
  call eng_scene_get
  mov r14, [rax + eng_scene.transforms + eng_transforms.qy]
  mov r15, [rax + eng_scene.transforms + eng_transforms.qw]
  mov rax, [rel first_extra]
  lea r14, [r14 + rax * 4]
  lea r15, [r15 + rax * 4]
.batch:                                ; 8 angles: index * 0.37 + time
  vmovd xmm0, r12d
  vpbroadcastd ymm0, xmm0
  vpaddd ymm0, ymm0, [rel iota]
  vpand ymm0, ymm0, [rel phase_mask]
  vcvtdq2ps ymm0, ymm0
  vbroadcastss ymm1, [rel phase_step]
  vbroadcastss ymm2, [rel spin_time]
  vfmadd213ps ymm0, ymm1, ymm2
  vmovups [rsp], ymm0
  mov rcx, r13
  sub rcx, r12
  mov eax, 8
  cmp rcx, rax
  cmova rcx, rax
  mov rbx, rcx
  mov rdi, rsp
  lea rsi, [r14 + r12 * 4]
  lea rdx, [r15 + r12 * 4]
  call eng_sincos
  add r12, rbx
  cmp r12, r13
  jb .batch
  vzeroupper
  return
endproc

; void update(void *user, const eng_frame *frame)
proc update, 16, rbx, r12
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
  jnc .overlay
  mov edi, [rel captured]
  xor edi, 1
  mov [rel captured], edi
  call eng_mouse_capture
.overlay:
  mov rax, [rbx + eng_input.keys_pressed]
  bt rax, KEY_O
  jnc .move
  mov edi, [rel overlay]
  xor edi, 1
  mov [rel overlay], edi
  call eng_overlay
.move:
  mov rdi, rbx
  vmovss xmm0, [r12 + eng_frame.dt]
  call fly
  cmp dword [rel path], 0
  je .camera
  mov rax, [r12 + eng_frame.index]
  xor edx, edx
  mov ecx, 600
  div rcx
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm0, xmm0, edx
  vmulss xmm0, xmm0, [rel path_step]
  vaddss xmm0, xmm0, [rel start_yaw]
  vmovss [rel camera + eng_camera.yaw], xmm0
.camera:
  lea rdi, [rel camera]
  call eng_camera_set
  vxorps xmm1, xmm1, xmm1
  vcvtsd2ss xmm0, xmm1, [r12 + eng_frame.time]
  cmp qword [rel shot_path], 0
  je .timed
  vcvtsi2ss xmm0, xmm1, qword [r12 + eng_frame.index]
  vmulss xmm0, xmm0, [rel frame_step]
.timed:
  vmovss [rsp], xmm0
  call move_lights
  cmp qword [rel stress], 0
  je .shot
  vmovss xmm0, [rsp]
  call spin
  call eng_scene_moved
.shot:
  mov rdi, [rel shot_path]
  test rdi, rdi
  jz .done
  mov rax, [r12 + eng_frame.index]
  cmp rax, SHOT_FRAME
  jb .done
  je .save
  call eng_quit
  jmp .done
.save:
  call eng_screenshot
.done:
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
