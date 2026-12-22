; ENG_FX: images, buffers, per-frame parameters and the public setters.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "fx.inc"

extern g_camera, g_splits, g_texel_scale, write_descriptor, targets_shadow_create, targets_shadow_destroy, gfx_idle
extern g_mesh_table, g_mesh_table_gpu, g_dyn_vertex, g_dyn_vertex_end, g_dyn_mesh_end, scene_gpu_changed
extern swapchain_vsync, g_dyn_bin_end

section .bss
alignb 32
global g_fx, g_fx_images, g_fog_images, g_fx_frame, g_fx_gpu, g_env, g_fx_fresh, g_fx_cut, g_terrain_n
global g_skin_job_count, g_skin_jobs, g_grass_cells, g_rw, g_rh, g_gi_images
g_fx:             resb fx_params_size    ; CPU copy, uploaded every frame
alignb 8
g_fx_images:      resb FX_IMAGES * gpu_image_size
g_fog_images:     resb 2 * gpu_image_size
g_gi_images:      resb 3 * gpu_image_size ; indoor light, closed sides of its cells, where the sun gets
g_fx_frame:       resb FRAMES_IN_FLIGHT * gpu_buffer_size
g_fx_gpu:         resb gpu_buffer_size
terrain_buffer:   resb gpu_buffer_size
skin_buffer:      resb gpu_buffer_size
sprites:          resq 1
lines:            resq 1
quads:            resq 1
g_rw:             resd 1                 ; render size, the swapchain's without ENG_FX
g_rh:             resd 1
g_fx_fresh:       resd 1                 ; images are new and in no layout yet
g_fx_cut:         resd 1                 ; the frame being recorded starts afresh, see reset
g_terrain_n:      resd 1                ; 0: no ground is drawn
g_terrain_size:   resd 1                ; what terrain_buffer was made for
g_grass_cells:    resd 1                 ; per side, a multiple of 8
frame_counter:    resd 1
bone_count:       resd 1
skin_lost:        resd 1                 ; said once
gi_live:          resd 1                 ; the cells hold light
g_skin_job_count: resd 1
alignb 32
g_env:            resb eng_env_size
g_skin_jobs:      resb MAX_SKIN_JOBS * skin_job_size
bones:            resb MAX_BONES * 48
roof:             resd 1024
cover:            resd COVER_WORDS       ; follows roof, uploaded with it
dyn_info:         resd DYN_MESHES * 4    ; src vertex, dst vertex, count, first skin vertex

section .rodata
align 4
; format, size class, usage: 0 render, 1 half render, 2 output, 3 sky, 32 cloud map, 33 surroundings,
; 34 the clouds' shade, 4+n output >> (n + 1)
%define U_ATT  (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
%define U_COMP (VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
image_table:
  dd VK_FORMAT_B10G11R11_UFLOAT_PACK32, 0, U_ATT
  dd VK_FORMAT_R16G16_SFLOAT, 0, U_ATT | U_COMP
  dd VK_FORMAT_A2B10G10R10_UNORM_PACK32, 0, U_ATT
  dd VK_FORMAT_R8_UNORM, 1, U_COMP
  dd VK_FORMAT_R8_UNORM, 1, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 0, U_ATT | U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 2, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 2, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 4, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 5, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 6, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 7, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 8, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 9, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 3, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 32, U_COMP
  dd VK_FORMAT_R16G16B16A16_SFLOAT, 33, U_COMP
  dd VK_FORMAT_R8_UNORM, 34, U_COMP
gi_table:
  dd VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_UINT, VK_FORMAT_R8_UNORM
one:              dd 1.0
two:              dd 2.0
half:             dd 0.5
min_scale:        dd 0.35
split_near:       dd 0.07                ; cascade ends as shares of the shadow distance
split_mid:        dd 0.27
sphere_slack:     dd 1.6                 ; poses reach beyond the bind pose
halton_third:     dd 0.33333334
align 16
gi_half:          dd 0.5, 0.5, 0.5, 0.5
gi_extent:        dd 48.0, 16.0, 48.0, 0.0        ; the window in metres: GI_W, GI_H cells of half a metre
align 16
gi_low:           dd GI_W / 2, 12, GI_W / 2, 0   ; cells from the window's corner to the camera's block of four

section .data
align 32
bones_before:     dd -1                  ; first bone of the last eng_skin_pose
align 32
global g_gfx
g_gfx:                                   ; medium settings until the game says otherwise
  dd 1.0, 1, 2048
  dd 120.0
  dd 2, 1, 1, 1, 1, 1
  dd 12.0, 40.0
  dd 1.0, 0.3, 0.0
  dd 0, 2
  dd 0.0, 1.0
  dd 0
  dd 2, 0
draw_templates:                          ; indexCount, instances, firstIndex, vertexOffset, firstInstance
  times 4 dd BLOCK_QUADS * BLOCK_QUADS * 6, 0, 0, 0, 0
  dd 15, 0, 0, 0, 0                      ; blades: vertexCount, instances, firstVertex, firstInstance
  dd 12, 0, 0, MAX_BLADES / 2, 0         ; tufts

section .text

; fx_init: buffers that do not depend on the window
proc fx_init, 0, rbx, r12
  lea rbx, [rel g_fx_frame]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  mov rdi, rbx
  mov esi, FXF_SIZE
  call buffer_create
  add rbx, gpu_buffer_size
  dec r12d
  jnz .frame
  lea rdi, [rel g_fx_gpu]
  mov esi, FXG_SIZE
  call buffer_create
  mov rdi, [rel g_fx_gpu + gpu_buffer.mapped]
  mov ecx, FXG_INDICES / 4
  xor eax, eax
  rep stosd
  ; Block indices, 33 vertices per row, split along (x+1, z)-(x, z+1)
  xor edx, edx                           ; z
.row:
  imul eax, edx, BLOCK_QUADS + 1
  mov ecx, BLOCK_QUADS
.quad:
  lea r8d, [rax + 1]
  lea r9d, [rax + BLOCK_QUADS + 1]
  lea r10d, [rax + BLOCK_QUADS + 2]
  mov [rdi], eax
  mov [rdi + 4], r9d
  mov [rdi + 8], r8d
  mov [rdi + 12], r8d
  mov [rdi + 16], r9d
  mov [rdi + 20], r10d
  add rdi, 24
  inc eax
  dec ecx
  jnz .quad
  inc edx
  cmp edx, BLOCK_QUADS
  jb .row
  sfence
  mov rax, [rel g_fx_gpu + gpu_buffer.address]
  mov [rel g_fx + fx_params.state], rax
  lea rcx, [rax + FXG_DRAWS]
  mov [rel g_fx + fx_params.draws], rcx
  lea rcx, [rax + FXG_BLOCKS]
  mov [rel g_fx + fx_params.blocks], rcx
  lea rcx, [rax + FXG_BLADES]
  mov [rel g_fx + fx_params.blades], rcx
  mov dword [rel g_fx + fx_params.reset], 1
  mov dword [rel g_fx + fx_params.grass_tex], -1
  mov dword [rel g_fx + fx_params.noise_tex], -1
  return
endproc

proc fx_shutdown, 0, rbx, r12
  lea rbx, [rel g_fx_frame]
  mov r12d, FRAMES_IN_FLIGHT + 3         ; the other buffers follow
.buffer:
  mov rdi, rbx
  call buffer_destroy
  add rbx, gpu_buffer_size
  dec r12d
  jnz .buffer
  return
endproc

; fx_render_size: from the swapchain size. Called before the targets are created.
proc fx_render_size
  mov eax, [rel g_sc_w]
  mov ecx, [rel g_sc_h]
  test dword [rel g_flags], ENG_FX
  jz .store
  vxorps xmm3, xmm3, xmm3
  vmovss xmm2, [rel g_gfx + eng_gfx.render_scale]
  vmaxss xmm2, xmm2, [rel min_scale]
  vminss xmm2, xmm2, [rel one]
  vcvtsi2ss xmm0, xmm3, eax
  vcvtsi2ss xmm1, xmm3, ecx
  vmulss xmm0, xmm0, xmm2
  vmulss xmm1, xmm1, xmm2
  vcvtss2si eax, xmm0
  vcvtss2si ecx, xmm1
  mov edx, 16
  cmp eax, edx
  cmovb eax, edx
  cmp ecx, edx
  cmovb ecx, edx
.store:
  mov [rel g_rw], eax
  mov [rel g_rh], ecx
  return
endproc

; fx_targets_create: window-sized images and their descriptors
proc fx_targets_create, 0, rbx, r12, r13, r14
  xor ebx, ebx
  lea r12, [rel image_table]
  lea r13, [rel g_fx_images]
.image:
  mov eax, [r12 + 4]
  mov ecx, [rel g_rw]
  mov r8d, [rel g_rh]
  cmp eax, 0
  je .sized
  cmp eax, 1
  jne .not_half
  inc ecx
  shr ecx, 1
  inc r8d
  shr r8d, 1
  jmp .sized
.not_half:
  cmp eax, 3
  jne .output
  mov ecx, 256
  mov r8d, 128
  jmp .sized
.output:
  cmp eax, 32
  jne .surroundings
  mov ecx, 1024                          ; CLOUD_SIZE, three slots
  mov r8d, 3 * 1024
  jmp .sized
.surroundings:
  cmp eax, 33
  jne .shade
  mov ecx, ENV_W + 2
  mov r8d, ENV_H * ENV_LEVELS
  jmp .sized
.shade:
  cmp eax, 34
  jne .by_output
  mov ecx, 512                           ; SHADE_SPAN / SHADE_TEXEL
  mov r8d, 512
  jmp .sized
.by_output:
  mov ecx, [rel g_sc_w]
  mov r8d, [rel g_sc_h]
  cmp eax, 2
  je .sized
  mov r9d, ecx
  lea ecx, [rax - 3]
  shr r9d, cl
  shr r8d, cl
  mov ecx, r9d
  mov eax, 1
  test ecx, ecx
  cmovz ecx, eax
  test r8d, r8d
  cmovz r8d, eax
.sized:
  mov rdi, r13
  mov esi, [r12]
  mov edx, [r12 + 8]
  mov r9d, 1
  call image_create
  mov r14, [r13 + gpu_image.view]
  mov rdi, r14
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 6
  mov ecx, ebx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor
  test dword [r12 + 8], VK_IMAGE_USAGE_STORAGE_BIT
  jz .next
  mov rdi, r14
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 7
  mov ecx, ebx
  mov r8d, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  call write_descriptor
.next:
  add r12, 12
  add r13, gpu_image_size
  inc ebx
  cmp ebx, FX_IMAGES
  jb .image

  mov dword [rel g_image_depth], FOG_D
  xor ebx, ebx
.fog:
  lea r13, [rel g_fog_images]
  imul eax, ebx, gpu_image_size
  add r13, rax
  mov rdi, r13
  mov esi, VK_FORMAT_R16G16B16A16_SFLOAT
  mov edx, U_COMP
  mov ecx, FOG_W
  mov r8d, FOG_H
  mov r9d, 1
  call image_create
  mov rdi, [r13 + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 9
  mov ecx, ebx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor
  mov rdi, [r13 + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 10
  mov ecx, ebx
  mov r8d, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  call write_descriptor
  inc ebx
  cmp ebx, 2
  jb .fog
  ; Indoor light
  mov dword [rel g_image_depth], GI_W
  lea r12, [rel gi_table]
  lea r13, [rel g_gi_images]
  xor ebx, ebx
.gi:
  mov rdi, r13
  mov esi, [r12]
  mov edx, U_COMP
  mov ecx, GI_W
  mov r8d, GI_H
  mov r9d, 1
  call image_create
  mov rdi, [r13 + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 13
  add edx, ebx
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  call write_descriptor
  cmp ebx, 2
  je .gi_next
  mov rdi, [r13 + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 11
  add edx, ebx
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor
.gi_next:
  add r12, 4
  add r13, gpu_image_size
  inc ebx
  cmp ebx, 3
  jb .gi
  mov dword [rel gi_live], 0
  mov dword [rel g_image_depth], 1
  mov dword [rel g_fx_fresh], 1
  mov dword [rel g_fx + fx_params.reset], 1
  return
endproc

proc fx_targets_destroy, 0, rbx, r12
  lea rbx, [rel g_fx_images]             ; the fog and indoor images follow
  mov r12d, FX_IMAGES + 5
.image:
  mov rdi, rbx
  call image_destroy
  add rbx, gpu_image_size
  dec r12d
  jnz .image
  return
endproc

; halton(u32 index, xmm1 = 1 / base, u32 base) -> xmm0 in 0..1. Clobbers eax, ecx, edx, xmm1-3.
halton:
  vxorps xmm0, xmm0, xmm0
  vxorps xmm3, xmm3, xmm3
  vmovaps xmm2, xmm1
  mov eax, edi
  mov ecx, esi
.digit:
  test eax, eax
  jz .done
  xor edx, edx
  div ecx
  vcvtsi2ss xmm3, xmm3, edx
  vfmadd231ss xmm0, xmm3, xmm2
  vmulss xmm2, xmm2, xmm1
  jmp .digit
.done:
  ret

; fx_prepare(frame_ctx *, const eng_frame *): fills this frame's parameters and jitters the
; camera matrix. The engine's globals are complete but not uploaded yet.
proc fx_prepare, 16, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  lea r13, [rel g_fx]

  ; Last frame's view moves back
  vmovups ymm0, [r13 + fx_params.view]
  vmovups ymm1, [r13 + fx_params.view + 32]
  vmovups [r13 + fx_params.prev_view], ymm0
  vmovups [r13 + fx_params.prev_view + 32], ymm1
  vmovups ymm0, [rel g_globals + globals.matrices]
  vmovups ymm1, [rel g_globals + globals.matrices + 32]
  vmovups [r13 + fx_params.view], ymm0
  vmovups [r13 + fx_params.view + 32], ymm1
  vzeroupper
  cmp dword [rel frame_counter], 0
  jne .has_previous
  mov rsi, r13
  lea rdi, [r13 + fx_params.prev_view]
  mov ecx, 16
  rep movsd
  mov eax, [rel g_globals + globals.time]
  mov [r13 + fx_params.prev_time], eax
.has_previous:
  mov rax, [r13 + fx_params.jitter]
  mov [r13 + fx_params.prev_jitter], rax
  inc dword [rel frame_counter]
  mov eax, [rel frame_counter]
  mov [r13 + fx_params.frame], eax

  vxorps xmm4, xmm4, xmm4
  vcvtsi2ss xmm0, xmm4, dword [rel g_rw]
  vcvtsi2ss xmm1, xmm4, dword [rel g_rh]
  vmovss [r13 + fx_params.render_size], xmm0
  vmovss [r13 + fx_params.render_size + 4], xmm1
  vcvtsi2ss xmm0, xmm4, dword [rel g_sc_w]
  vcvtsi2ss xmm1, xmm4, dword [rel g_sc_h]
  vmovss [r13 + fx_params.output_size], xmm0
  vmovss [r13 + fx_params.output_size + 4], xmm1

  ; Sub-pixel offset of this frame, in ndc
  mov qword [r13 + fx_params.jitter], 0
  cmp dword [rel g_gfx + eng_gfx.taa], 0
  je .no_jitter
  mov edi, [rel frame_counter]
  and edi, 31
  inc edi
  mov r14d, edi
  mov esi, 2
  vmovss xmm1, [rel half]
  call halton
  vsubss xmm0, xmm0, [rel half]
  vaddss xmm0, xmm0, xmm0
  vdivss xmm0, xmm0, [r13 + fx_params.render_size]
  vmovss [r13 + fx_params.jitter], xmm0
  mov edi, r14d
  mov esi, 3
  vmovss xmm1, [rel halton_third]
  call halton
  vsubss xmm0, xmm0, [rel half]
  vaddss xmm0, xmm0, xmm0
  vdivss xmm0, xmm0, [r13 + fx_params.render_size + 4]
  vmovss [r13 + fx_params.jitter + 4], xmm0
.no_jitter:
  ; clip.xy += jitter * clip.w, column by column
  vmovss xmm0, [r13 + fx_params.jitter]
  vmovss xmm1, [r13 + fx_params.jitter + 4]
  lea rdi, [rel g_globals + globals.matrices]
  mov ecx, 4
.column:
  vmovss xmm2, [rdi + 12]
  vmovss xmm3, [rdi]
  vfmadd231ss xmm3, xmm2, xmm0
  vmovss [rdi], xmm3
  vmovss xmm3, [rdi + 4]
  vfmadd231ss xmm3, xmm2, xmm1
  vmovss [rdi + 4], xmm3
  add rdi, 16
  dec ecx
  jnz .column

  vmovss xmm0, [rel g_globals + globals.lod_scale]
  vmulss xmm0, xmm0, [rel g_gfx + eng_gfx.lod_scale]
  vmovss [rel g_globals + globals.lod_scale], xmm0
  mov eax, [r12 + eng_frame.dt]
  mov [r13 + fx_params.dt], eax
  xor dword [r13 + fx_params.history], 1

  lea rsi, [rel g_env]
  lea rdi, [r13 + fx_params.env]
  mov ecx, eng_env_size / 4
  rep movsd
  lea rsi, [rel g_gfx]
  mov ecx, eng_gfx_size / 4
  rep movsd

  ; Grass cells: side = 2 * distance * sqrt(density), at most what 32-bit slots hold
  vmovss xmm0, [rel g_gfx + eng_gfx.grass_density]
  vsqrtss xmm0, xmm0, xmm0
  vmulss xmm0, xmm0, [rel g_gfx + eng_gfx.grass_distance]
  vmulss xmm0, xmm0, [rel two]
  vcvtss2si eax, xmm0
  add eax, 7
  and eax, -8
  mov ecx, 2048
  cmp eax, ecx
  cmova eax, ecx
  cmp dword [rel g_terrain_n], 0
  jne .grass
  xor eax, eax
.grass:
  mov [rel g_grass_cells], eax

  ; This frame's upload buffer
  mov rax, rbx
  lea rcx, [rel g_frames]
  xor r14d, r14d
  sub rax, rcx
  setnz r14b                             ; slot 0 or 1
  lea rcx, [rel g_frames]
  mov eax, r14d
  xor eax, 1
  imul eax, eax, frame_ctx_size
  mov rax, [rcx + rax + frame_ctx.data + gpu_buffer.address]
  add rax, FRAME_GLOBALS_SPACE
  mov [r13 + fx_params.prev_transforms], rax
  mov rax, [rel g_globals + globals.mesh_ids]
  mov rcx, [rel g_scene + eng_scene.capacity]
  lea rax, [rax + rcx * 4]
  mov [r13 + fx_params.tints], rax
  lea rdx, [rel g_fx_frame]
  imul eax, r14d, gpu_buffer_size
  add rdx, rax
  mov r14, rdx
  mov rax, [r14 + gpu_buffer.address]
  lea rcx, [rax + FXF_SPRITES]
  mov [r13 + fx_params.sprites], rcx
  lea rcx, [rax + FXF_LINES]
  mov [r13 + fx_params.lines], rcx
  lea rcx, [rax + FXF_QUADS]
  mov [r13 + fx_params.quads], rcx
  lea rcx, [rax + FXF_JOBS]
  mov [r13 + fx_params.skin_jobs], rcx
  lea rcx, [rax + FXF_BONES]
  mov [r13 + fx_params.bones], rcx
  add rcx, FXF_ROOF - FXF_BONES
  mov [r13 + fx_params.roof], rcx
  call gi_window
  mov ecx, [rel g_skin_job_count]
  mov [r13 + fx_params.skin_count], ecx

  mov rdx, [r14 + gpu_buffer.mapped]
  lea rdi, [rdx + FXF_DRAWS]
  lea rsi, [rel draw_templates]
  mov ecx, FX_DRAW_COUNT * 5
  rep movsd
%macro upload 4                          ; source, count, size of one, offset
  mov rsi, %1
  mov ecx, %2
  imul ecx, ecx, %3 / 4
  lea rdi, [rdx + %4]
  rep movsd
%endmacro
  upload [rel sprites], [r13 + fx_params.sprite_count], eng_sprite_size, FXF_SPRITES
  upload [rel lines], [r13 + fx_params.line_count], eng_line_size, FXF_LINES
  upload [rel quads], [r13 + fx_params.quad_count], eng_quad_size, FXF_QUADS
  lea rax, [rel g_skin_jobs]
  upload rax, [rel g_skin_job_count], skin_job_size, FXF_JOBS
  lea rax, [rel bones]
  upload rax, [rel bone_count], 48, FXF_BONES
  lea rax, [rel roof]
  upload rax, 1024 + COVER_WORDS, 4, FXF_ROOF
  mov dword [rel bone_count], 0          ; g_skin_job_count is cleared once recorded
  mov dword [rel bones_before], -1

  mov rdi, rdx
  mov rsi, r13
  mov ecx, fx_params_size / 4
  rep movsd
  ; The link shaders follow
  mov rax, [rbx + frame_ctx.data + gpu_buffer.mapped]
  mov rcx, [r14 + gpu_buffer.address]
  mov [rax + FX_LINK], rcx

  ; Ready for the next frame
  mov rax, [rel g_globals + globals.cam_pos]
  mov ecx, [rel g_globals + globals.cam_pos + 8]
  mov [r13 + fx_params.prev_cam], rax
  mov [r13 + fx_params.prev_cam + 8], ecx
  mov eax, [rel g_globals + globals.time]
  mov [r13 + fx_params.prev_time], eax
  mov eax, [r13 + fx_params.reset]
  mov [rel g_fx_cut], eax                ; for the passes recorded after this
  mov dword [r13 + fx_params.reset], 0
  return
endproc

; --- public API ---

; gi_window: where the indoor light's cells lie this frame and whether they have to be laid out again:
; when the window has moved, and a few times a second for what was built, opened or moved meanwhile.
; r13 = g_fx. The window moves in steps of four cells, or it would be laid out at every step.
gi_window:
  vmovups xmm0, [rel g_globals + globals.cam_pos]
  vmulps xmm0, xmm0, [rel gi_half]       ; a block of four cells is 2 m
  vroundps xmm0, xmm0, 1
  vcvtps2dq xmm0, xmm0
  vpslld xmm0, xmm0, 2
  vpsubd xmm0, xmm0, [rel gi_low]
  vmovdqu xmm1, [r13 + fx_params.gi_origin]
  vmovdqu [r13 + fx_params.gi_before], xmm1  ; the fourth lanes are set below
  vmovdqu [r13 + fx_params.gi_origin], xmm0
  vpcmpeqd xmm1, xmm1, xmm0
  vmovmskps edx, xmm1
  and edx, 7
  xor ecx, ecx
  cmp edx, 7
  setne cl                               ; moved
  ; Its box as six planes, for the culling of what is drawn into the cells
  vcvtdq2ps xmm1, xmm0
  vmulps xmm1, xmm1, [rel gi_half]       ; a cell is half a metre
  vaddps xmm2, xmm1, [rel gi_extent]
  lea rdx, [rel g_globals + globals.planes + 96 * (1 + CASCADES)]
  %assign axis 0
  %rep 3
    mov dword [rdx + axis * 36], 0x3f800000
    vextractps eax, xmm1, axis
    btc eax, 31
    mov [rdx + axis * 32 + 12], eax
    mov dword [rdx + axis * 36 + 16], 0xbf800000
    vextractps dword [rdx + axis * 32 + 28], xmm2, axis
    %assign axis axis + 1
  %endrep
  mov eax, [rel g_dyn_mesh_end]
  sub eax, DYN_MESHES
  mov [rel g_globals + globals.static_meshes], eax
  mov eax, GI_EVERY - 1
  cmp dword [rel g_gfx + eng_gfx.indoor], 1
  jne .often
  mov eax, GI_EVERY * 2 - 1              ; the cheap way looks half as often
.often:
  and eax, [r13 + fx_params.frame]
  jnz .same
  mov ecx, 1
.same:
  mov eax, [rel gi_live]
  cmp dword [r13 + fx_params.reset], 0
  je .kept
  xor eax, eax
.kept:
  cmp dword [rel g_gfx + eng_gfx.indoor], 0
  jne .on
  mov dword [rel gi_live], 0             ; nothing is kept up while it is off
  xor ecx, ecx
  jmp .store
.on:
  mov dword [rel gi_live], 1
  test eax, eax
  jnz .store
  mov ecx, 3
.store:
  mov [r13 + fx_params.gi_flags], ecx
  mov dword [r13 + fx_params.gi_pad], 0
  ret

; float *eng_roof_get(void)
proc eng_roof_get
  lea rax, [rel roof]
  return
endproc

; uint32_t *eng_cover_get(void)
proc eng_cover_get
  lea rax, [rel cover]
  return
endproc

proc eng_env_get
  lea rax, [rel g_env]
  return
endproc

proc eng_gfx_reset_history
  mov dword [rel g_fx + fx_params.reset], 1
  return
endproc

; void eng_gfx_set(const eng_gfx *)
proc eng_gfx_set, 0, rbx
  mov rbx, rdi
  mov eax, [rbx + eng_gfx.render_scale]
  cmp eax, [rel g_gfx + eng_gfx.render_scale]
  je .same_size
  mov dword [rel g_sc_dirty], 1
.same_size:
  mov eax, [rbx + eng_gfx.vsync]
  cmp eax, [rel g_gfx + eng_gfx.vsync]
  je .same_vsync
  mov dword [rel g_sc_dirty], 1
.same_vsync:
  lea rdi, [rel g_gfx]
  mov rsi, rbx
  mov ecx, eng_gfx_size / 4
  rep movsd
  mov edi, [rel g_gfx + eng_gfx.vsync]
  call swapchain_vsync

  ; Cascade ranges
  vmovss xmm0, [rel g_gfx + eng_gfx.shadow_distance]
  vmulss xmm1, xmm0, [rel split_near]
  vmovss [rel g_splits + 4], xmm1
  vmulss xmm1, xmm0, [rel split_mid]
  vmovss [rel g_splits + 8], xmm1
  vmovss [rel g_splits + 12], xmm0

  mov eax, [rel g_gfx + eng_gfx.shadow_size]
  mov ecx, 512
  cmp eax, ecx
  cmovb eax, ecx
  mov ecx, 4096
  cmp eax, ecx
  cmova eax, ecx
  cmp eax, [rel g_shadow_size]
  je .done
  mov [rel g_shadow_size], eax
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm0, xmm0, eax
  vmovss xmm1, [rel two]
  vdivss xmm1, xmm1, xmm0
  vmovss [rel g_texel_scale], xmm1
  call gfx_idle
  call targets_shadow_destroy
  call targets_shadow_create
.done:
  return
endproc

; void eng_terrain_set(const float *heights, const u32 *splat, u32 n, float step, const eng_ground[10])
proc eng_terrain_set, 24, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  mov r13d, edx
  mov r14, rcx
  test edx, edx
  jnz .some
  mov [rel g_terrain_n], edx              ; the buffer stays for the next one
  mov [rel g_fx + fx_params.terrain_n], edx
  return
.some:
  vmovss [rel g_fx + fx_params.terrain_step], xmm0
  mov eax, [rel g_terrain_size]
  mov [rsp], eax
  test eax, eax
  jz .size_ok
  cmp eax, edx
  je .size_ok
  panic "eng_terrain_set: the size cannot change"
.size_ok:
  mov [rel g_terrain_size], edx
  mov [rel g_terrain_n], edx
  mov [rel g_fx + fx_params.terrain_n], edx
  mov rsi, r14
  lea rdi, [rel g_fx + fx_params.ground]
  mov ecx, 10 * eng_ground_size / 4
  rep movsd
  imul r13, r13
  shl r13, 2                             ; bytes in one layer
  cmp dword [rsp], 0
  jne .replace
  lea rdi, [rel terrain_buffer]
  lea rsi, [r13 * 2]
  call buffer_create
  jmp .copy
.replace:
  call gfx_idle
.copy:
  mov rdi, [rel terrain_buffer + gpu_buffer.mapped]
  mov rsi, rbx
  mov rcx, r13
  rep movsb
  mov rsi, r12
  mov rcx, r13
  rep movsb
  sfence
  mov rax, [rel terrain_buffer + gpu_buffer.address]
  mov [rel g_fx + fx_params.heights], rax
  add rax, r13
  mov [rel g_fx + fx_params.splat], rax
  return
endproc

; void eng_noise_set(u32 texture)
proc eng_noise_set
  mov [rel g_fx + fx_params.noise_tex], edi
  return
endproc

; void eng_grass_set(u32 texture, u32 normal_texture)
proc eng_grass_set
  mov [rel g_fx + fx_params.grass_tex], edi
  mov [rel g_fx + fx_params.grass_normal], esi
  return
endproc

%macro list_setter 4                     ; name, pointer, count field, limit
proc %1
  mov eax, %4
  cmp esi, eax
  cmova esi, eax
  mov [rel %2], rdi
  mov [rel g_fx + fx_params.%3], esi
  return
endproc
%endmacro
list_setter eng_sprites_set, sprites, sprite_count, MAX_SPRITES
list_setter eng_lines_set, lines, line_count, MAX_LINES
list_setter eng_quads_set, quads, quad_count, MAX_QUADS

; void eng_skin_vertices_set(const eng_skin_vertex *, u32 count)
proc eng_skin_vertices_set, 0, rbx, r12
  mov rbx, rdi
  mov r12d, esi
  shl r12, 3
  jz .done
  lea rdi, [rel skin_buffer]
  mov rsi, r12
  mov dword [rel g_mem_kind], MEM_MESHES
  call buffer_create
  mov rdi, [rel skin_buffer + gpu_buffer.mapped]
  mov rsi, rbx
  mov rcx, r12
  rep movsb
  sfence
  mov rax, [rel skin_buffer + gpu_buffer.address]
  mov [rel g_fx + fx_params.skin_vertices], rax
.done:
  return
endproc

; u32 eng_skin_create(u32 mesh, u32 skin_first, u32 vertex_count)
; Copies the mesh entry, pointing it at fresh vertices and reserved draw slots.
proc eng_skin_create, 0, rbx, r12
  mov eax, [rel g_scene + eng_scene.mesh_count]
  cmp eax, [rel g_dyn_mesh_end]
  jae .full
  cmp edi, eax
  jae .full
  mov ecx, [rel g_dyn_vertex]
  mov r8d, ecx
  add r8d, edx
  cmp r8d, [rel g_dyn_vertex_end]
  ja .full
  mov ebx, eax
  mov r9, [rel g_mesh_table]
  imul r10d, edi, 96
  imul r11d, ebx, 96
  lea r10, [r9 + r10]                    ; source entry
  lea r11, [r9 + r11]                    ; new entry
  mov eax, [r10 + 28]
  cmp eax, [rel g_opaque_bins]
  jb .has_slots
  mov eax, [rel g_dyn_bin + 4]
  cmp eax, [rel g_dyn_bin_end + 4]
  jae .full
.has_slots:
  ; dyn_info
  mov eax, [rel g_dyn_mesh_end]
  sub eax, ebx
  dec eax
  shl eax, 4
  lea r12, [rel dyn_info]
  add r12, rax
  mov eax, [r10 + 16]
  mov [r12], eax
  mov [r12 + 4], ecx
  mov [r12 + 8], edx
  mov [r12 + 12], esi
  mov [rel g_dyn_vertex], r8d
  lea rsi, [rel g_dyn_bin]
  mov eax, [rsi]
  add dword [rsi], LODS
  mov edi, [r10 + 28]
  cmp edi, [rel g_opaque_bins]
  jb .slots
  sub dword [rsi], LODS
  mov eax, [rsi + 4]
  add dword [rsi + 4], LODS
.slots:
  mov rsi, r10
  mov rdi, r11
  mov r8d, ecx
  mov ecx, 24
  rep movsd
  mov [r11 + 28], eax
  mov [r11 + 16], r8d
  vmovss xmm0, [r11 + 12]
  vmulss xmm0, xmm0, [rel sphere_slack]
  vmovss [r11 + 12], xmm0
  mov rdi, [rel g_mesh_table_gpu]
  imul eax, ebx, 96
  add rdi, rax
  mov rsi, r11
  mov ecx, 24
  rep movsd
  sfence
  inc dword [rel g_scene + eng_scene.mesh_count]
  mov edi, STALE_MOVED | STALE_MESHES
  call scene_gpu_changed
  mov eax, ebx
  return
.full:
  mov eax, ENG_NO_MESH
  return
endproc

; void eng_skin_pose(const u32 *meshes, u32 mesh_count, const float *bones, u32 bone_count)
; bones 0: those of the call before, as for clothes on a body.
proc eng_skin_pose, 0, rbx, r12
  mov r8, rdi
  mov r11d, esi
  mov r9d, [rel g_skin_job_count]
  lea r10d, [r9 + rsi]
  cmp r10d, MAX_SKIN_JOBS
  ja .lost
  mov ebx, [rel bones_before]            ; first bone
  test rdx, rdx
  jz .jobs
  mov ebx, [rel bone_count]
  lea eax, [rbx + rcx]
  cmp eax, MAX_BONES
  ja .lost
  mov [rel bone_count], eax
  mov [rel bones_before], ebx
  mov rsi, rdx
  imul eax, ebx, 48
  lea rdi, [rel bones]
  add rdi, rax
  imul ecx, ecx, 12
  rep movsd
.jobs:
  cmp ebx, -1
  je .done
  mov [rel g_skin_job_count], r10d
  shl r9d, 5
  lea rdi, [rel g_skin_jobs]
  add rdi, r9
.mesh:
  test r11d, r11d
  jz .done
  mov eax, [rel g_dyn_mesh_end]
  sub eax, [r8]
  dec eax
  cmp eax, DYN_MESHES
  jae .bad
  shl eax, 4
  lea r12, [rel dyn_info]
  vmovups xmm0, [r12 + rax]
  vmovups [rdi], xmm0
  mov [rdi + skin_job.first_bone], ebx
  add rdi, skin_job_size
  add r8, 4
  dec r11d
  jmp .mesh
.done:
  return
.lost:                                   ; what follows must not take somebody else's bones
  mov dword [rel bones_before], -1
  cmp dword [rel skin_lost], 0
  jne .done
  mov dword [rel skin_lost], 1
  log "eng_skin_pose: too many meshes or bones in one frame, some keep their pose"
  return
.bad:
  panic "eng_skin_pose: not a skinned mesh"
endproc
