; Calls a function with sentinels in every callee-saved register.
%include "abi.inc"
%include "engine.inc"

; int abi_check(void *fn, a, b, c, d, u64 *result). 0 = registers and stack intact.
global abi_check:function
abi_check:
  push rbp
  push rbx
  push r12
  push r13
  push r14
  push r15
  sub rsp, 24
  mov [rsp], r9
  mov rax, rdi
  mov rdi, rsi
  mov rsi, rdx
  mov rdx, rcx
  mov rcx, r8
  mov rbx, 0x1111111111111111
  mov r12, 0x2222222222222222
  mov r13, 0x3333333333333333
  mov r14, 0x4444444444444444
  mov r15, 0x5555555555555555
  mov rbp, 0x6666666666666666
  mov [rsp + 8], rsp
  call rax
  mov ecx, 1
  cmp [rsp + 8], rsp
  jne .out
  mov rdx, 0x1111111111111111
  cmp rbx, rdx
  jne .out
  mov rdx, 0x2222222222222222
  cmp r12, rdx
  jne .out
  mov rdx, 0x3333333333333333
  cmp r13, rdx
  jne .out
  mov rdx, 0x4444444444444444
  cmp r14, rdx
  jne .out
  mov rdx, 0x5555555555555555
  cmp r15, rdx
  jne .out
  mov rdx, 0x6666666666666666
  cmp rbp, rdx
  jne .out
  xor ecx, ecx
.out:
  mov rdx, [rsp]
  mov [rdx], rax
  mov eax, ecx
  add rsp, 24
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  pop rbp
  ret

; Reports rsp inside bodies of differently shaped procs
proc align_probe_0
  mov rax, rsp
  return
endproc
proc align_probe_1, 8, rbx
  mov rax, rsp
  return
endproc
proc align_probe_2, 40, rbx, r12
  mov rax, rsp
  return
endproc
proc align_probe_5, 1, rbx, r12, r13, r14, r15
  mov rax, rsp
  return
endproc

; engine.inc layout as seen by NASM, compared against engine.h
section .rodata
global asm_layout
asm_layout:
  dd eng_desc_size, eng_desc.title, eng_desc.width, eng_desc.height, eng_desc.flags
  dd eng_desc.max_frames, eng_desc.init, eng_desc.update, eng_desc.shutdown, eng_desc.user
  dd eng_frame_size, eng_frame.index, eng_frame.time, eng_frame.dt, eng_frame.width, eng_frame.height
  dd eng_input_size, eng_input.keys_down, eng_input.keys_pressed, eng_input.mouse_x, eng_input.mouse_y
  dd eng_input.mouse_dx, eng_input.mouse_dy, eng_input.wheel, eng_input.buttons, eng_input.focused
  dd eng_input.buttons_pressed, eng_input.keys_released, eng_input.keys_typed, eng_input.text
  dd eng_arena_size, eng_arena.base, eng_arena.cap, eng_arena.used
  dd eng_transforms_size, eng_transforms.px, eng_transforms.qx, eng_transforms.qw, eng_transforms.scale
  dd eng_spheres_size, eng_spheres.x, eng_spheres.r
  dd eng_camera_size, eng_camera.pos, eng_camera.yaw, eng_camera.pitch, eng_camera.fov_y, eng_camera.near
  dd eng_scene_size, eng_scene.mesh, eng_scene.count, eng_scene.capacity, eng_scene.mesh_count, eng_scene.bounds_min, eng_scene.bounds_max, eng_scene.tint
  dd eng_env_size, eng_env.fog, eng_env.wind, eng_env.water_level, eng_env.rest, eng_env.tint, eng_env.sky_sun
  dd eng_gfx_size, eng_gfx.shadow_size, eng_gfx.ao, eng_gfx.grass_density, eng_gfx.lod_scale, eng_gfx.vsync, eng_gfx.debug_view, eng_gfx.indoor
  dd eng_ground_size, eng_sprite_size, eng_line_size, eng_quad_size, eng_hollow_size
  dd eng_light_size, eng_light.pos, eng_light.radius, eng_light.color
  dd eng_gpu_memory_size, eng_gpu_memory.targets, eng_gpu_memory.buffers, eng_gpu_memory.budget, eng_gpu_memory.usage
  dd eng_skin_usage_size, eng_skin_usage.cutouts, eng_skin_usage.vertices, eng_skin_usage.largest_free, eng_skin_usage.resting, eng_skin_usage.waits, eng_skin_usage.unposed, eng_skin_usage.bones
  dd ENG_VALIDATION, ENG_VSYNC, ENG_FULLSCREEN, ENG_HEADLESS, ENG_FX
global asm_layout_count
asm_layout_count: dd ($ - asm_layout) / 4
