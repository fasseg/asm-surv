; The fx frame. Geometry goes through the same two-phase culling as render.asm, then:
;   sky and ambient -> occlusion -> fog cells -> shade into three targets
;   -> compose (sky, water, reflections, fog) -> sprites -> TAA and upscale -> bloom -> screen and UI
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "fx.inc"

%define ALL            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT
%define DEPTH_STAGES   (VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT)
%define GENERAL        VK_IMAGE_LAYOUT_GENERAL

extern viewport, scissor, begin_backbuffer, timers_begin, timer_mark
extern push_constants, bind_sets, cull, draw_phase, set_view, push_data, copies, g_draw_param
extern bar_reset, bar_copied, bar_pyramid, bar_depth_new, bar_depth_read, bar_depth_more, bar_depth_done
extern bar_shadow_new, bar_shadow_read, bar_level
extern bar_depth_new_b, bar_depth_read_b, bar_depth_more_b, bar_depth_done_b, bar_pyramid_b, bar_shadow_new_b, bar_shadow_read_b
extern shadow_att, shadow_pass, shadow_viewport, shadow_scissor, pyramid

section .data
membar bar_all, ALL, VK_ACCESS_2_MEMORY_WRITE_BIT, ALL, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT
imgbar bar_fresh, VK_IMAGE_ASPECT_COLOR_BIT, ALL, 0, ALL, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, GENERAL

vkstruct depth_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
endvk
vkstruct depth_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf pDepthAttachment, depth_att
endvk
vkstruct depth_test_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
  vkf loadOp, VK_ATTACHMENT_LOAD_OP_LOAD
  vkf storeOp, VK_ATTACHMENT_STORE_OP_NONE
endvk
color_atts:
%macro color_att 2
  vkstruct %1, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
    vkf imageLayout, GENERAL
    vkf loadOp, %2
    vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
  endvk
%endmacro
color_att att_hdr, VK_ATTACHMENT_LOAD_OP_DONT_CARE
color_att att_velocity, VK_ATTACHMENT_LOAD_OP_DONT_CARE
color_att att_normal, VK_ATTACHMENT_LOAD_OP_DONT_CARE
color_att att_scene, VK_ATTACHMENT_LOAD_OP_LOAD
vkstruct color_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf colorAttachmentCount, 3
  vkf pColorAttachments, color_atts
  vkf pDepthAttachment, depth_test_att
endvk
vkstruct sprite_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf colorAttachmentCount, 1
  vkf pColorAttachments, att_scene
  vkf pDepthAttachment, depth_test_att
endvk
vkstruct fx_viewport, VkViewport
  vkf maxDepth, 1.0
endvk
vkstruct fx_scissor, VkRect2D
endvk
vkstruct cells_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO   ; no targets: fx_cells.glsl writes an image
  vkf_at renderArea
  dd 0, 0, GI_W, GI_W
  vkf layerCount, 1
endvk
vkstruct cells_viewport, VkViewport
  vkf width, __float32__(96.0)
  vkf height, __float32__(96.0)
  vkf maxDepth, 1.0
endvk
vkstruct cells_scissor, VkRect2D
  vkf_at extent
  dd GI_W, GI_W
endvk
vkstruct draw_copy, VkBufferCopy
  vkf srcOffset, FXF_DRAWS
  vkf dstOffset, FXG_DRAWS
  vkf size, FX_DRAW_COUNT * 20
endvk

section .text

%macro mark 1
  mov rdi, rbx
  mov esi, %1
  call timer_mark
%endmacro

; run(cmd, pipeline, param, groups x, y, z): one compute pass and a full barrier
proc run, 16, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  mov r13d, ecx
  mov r14d, r8d
  mov [rsp], r9d
  xor esi, esi
  call push_constants                    ; (cmd, phase 0, param)
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, r12
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, r13d
  mov edx, r14d
  mov ecx, [rsp]
  vkcall vkCmdDispatch
  barrier rbx, bar_all
  return
endproc

; run_pass pipeline, param, x, y, z
%macro run_pass 5
  mov rdi, rbx
  mov rsi, [rel %1]
  mov edx, %2
  mov ecx, %3
  mov r8d, %4
  mov r9d, %5
  call run
%endmacro

; eax = groups of 8 covering a size
%macro groups 2
  mov %1, %2
  add %1, 7
  shr %1, 3
%endmacro

; terrain(cmd, pipeline, phase, view)
proc terrain, 8, rbx, r12, r13
  cmp dword [rel g_terrain_n], 0
  je .done
  mov rbx, rdi
  mov r12, rsi
  mov r13d, ecx
  mov esi, edx
  xor edx, edx
  call push_constants
  mov rdi, rbx
  xor esi, esi
  mov rdx, r12
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_fx_gpu + gpu_buffer.buffer]
  mov edx, FXG_INDICES
  mov ecx, VK_INDEX_TYPE_UINT32
  vkcall vkCmdBindIndexBuffer
  mov rdi, rbx
  mov rsi, [rel g_fx_gpu + gpu_buffer.buffer]
  imul edx, r13d, 20
  add edx, FXG_DRAWS
  mov ecx, 1
  mov r8d, 20
  vkcall vkCmdDrawIndexedIndirect
  mov rdi, rbx
  mov rsi, [rel g_scene_buffer + gpu_buffer.buffer]
  mov rdx, [rel g_index_offset]
  mov ecx, VK_INDEX_TYPE_UINT32
  vkcall vkCmdBindIndexBuffer
.done:
  return
endproc

; grass(cmd, pipeline, draw): blades are draw 4, tufts 5
proc grass, 0, rbx, r12, r13
  cmp dword [rel g_grass_cells], 0
  je .done
  mov rbx, rdi
  mov r12, rsi
  imul r13d, edx, 20
  xor esi, esi
  xor edx, edx
  call push_constants
  mov rdi, rbx
  xor esi, esi
  mov rdx, r12
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_fx_gpu + gpu_buffer.buffer]
  lea edx, [r13 + FXG_DRAWS]
  mov ecx, 1
  mov r8d, 16
  vkcall vkCmdDrawIndirect
.done:
  return
endproc

; draw_list(cmd, pipeline, param, quads): six vertices for each
proc draw_list, 0, rbx, r12, r13, r14
  test ecx, ecx
  jz .done
  mov rbx, rdi
  mov r12, rsi
  imul r14d, ecx, 6
  xor esi, esi
  call push_constants
  mov rdi, rbx
  xor esi, esi
  mov rdx, r12
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, r14d
  mov edx, 1
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkCmdDraw
.done:
  return
endproc

%macro image_to 3                        ; gpu_image label, field, destinations...
  mov rax, [rel %1 + gpu_image.%2]
  mov [rel %3], rax
%endmacro
%define IMG VkImageMemoryBarrier2.image
%define VIEW VkRenderingAttachmentInfo.imageView

; render_fx(frame_ctx *). Ends with the scene in the current swapchain image.
proc render_fx, 8, rbx, r12, r13, r14
  mov r12, rdi
  mov rbx, [r12 + frame_ctx.cmd]
  mov rax, [r12 + frame_ctx.data + gpu_buffer.address]
  mov [rel push_data + push.globals], rax
  image_to g_depth, image, bar_depth_new_b + IMG
  mov [rel bar_depth_read_b + IMG], rax
  mov [rel bar_depth_more_b + IMG], rax
  mov [rel bar_depth_done_b + IMG], rax
  image_to g_depth, view, depth_att + VIEW
  mov [rel depth_test_att + VIEW], rax
  image_to g_pyramid, image, bar_pyramid_b + IMG
  image_to g_shadow, image, bar_shadow_new_b + IMG
  mov [rel bar_shadow_read_b + IMG], rax
  image_to g_fx_images + FX_HDR * gpu_image_size, view, att_hdr + VIEW
  image_to g_fx_images + FX_VELOCITY * gpu_image_size, view, att_velocity + VIEW
  image_to g_fx_images + FX_NORMAL * gpu_image_size, view, att_normal + VIEW
  image_to g_fx_images + FX_SCENE * gpu_image_size, view, att_scene + VIEW
  mov eax, [rel g_rw]
  mov ecx, [rel g_rh]
%macro area 1
  mov [rel %1 + VkRenderingInfo.renderArea + VkRect2D.extent], eax
  mov [rel %1 + VkRenderingInfo.renderArea + VkRect2D.extent + 4], ecx
%endmacro
  area depth_pass
  area color_pass
  area sprite_pass
  mov [rel fx_scissor + VkRect2D.extent], eax
  mov [rel fx_scissor + VkRect2D.extent + 4], ecx
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm1, xmm0, eax
  vcvtsi2ss xmm2, xmm0, ecx
  vmovss [rel fx_viewport + VkViewport.width], xmm1
  vmovss [rel fx_viewport + VkViewport.height], xmm2
  mov edx, [rel g_shadow_size]
  mov [rel shadow_pass + VkRenderingInfo.renderArea + VkRect2D.extent], edx
  mov [rel shadow_pass + VkRenderingInfo.renderArea + VkRect2D.extent + 4], edx
  mov [rel shadow_scissor + VkRect2D.extent], edx
  mov [rel shadow_scissor + VkRect2D.extent + 4], edx
  vcvtsi2ss xmm1, xmm0, edx
  vmovss [rel shadow_viewport + VkViewport.width], xmm1
  vmovss [rel shadow_viewport + VkViewport.height], xmm1

  mov rdi, r12
  call timers_begin
  mark 0
  cmp dword [rel g_fx_fresh], 0
  je .images_ready
  mov dword [rel g_fx_fresh], 0
  lea r13, [rel g_fx_images]
  mov r14d, FX_IMAGES + 5
.fresh:
  mov rax, [r13 + gpu_image.image]
  mov [rel bar_fresh_b + IMG], rax
  barrier rbx, bar_fresh
  add r13, gpu_image_size
  dec r14d
  jnz .fresh
.images_ready:

  mov rdi, rbx
  xor esi, esi
  call bind_sets
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  call bind_sets
  mov rdi, rbx
  mov rsi, [rel g_scene_buffer + gpu_buffer.buffer]
  mov rdx, [rel g_index_offset]
  mov ecx, VK_INDEX_TYPE_UINT32
  vkcall vkCmdBindIndexBuffer
  mov rdi, rbx
  lea rsi, [rel fx_viewport]
  lea rdx, [rel fx_scissor]
  call set_view

  ; Blank draw commands
  barrier rbx, bar_all
  mov rax, [rel g_template_offset]
  mov ecx, [rel g_bin_stride]
  imul rcx, rcx, COMMAND_SIZE
  mov rdx, [rel g_commands_offset]
  lea r8, [rel copies]
  %assign i 0
  %rep PHASES
    mov [r8 + i * VkBufferCopy_sizeof + VkBufferCopy.srcOffset], rax
    mov [r8 + i * VkBufferCopy_sizeof + VkBufferCopy.dstOffset], rdx
    mov [r8 + i * VkBufferCopy_sizeof + VkBufferCopy.size], rcx
    add rdx, rcx
    %assign i i + 1
  %endrep
  mov rdi, rbx
  mov rsi, [r12 + frame_ctx.data + gpu_buffer.buffer]
  mov rdx, [rel g_cull_buffer + gpu_buffer.buffer]
  mov ecx, PHASES
  vkcall vkCmdCopyBuffer
  lea rax, [rel g_frames]
  xor ecx, ecx
  cmp r12, rax
  setne cl
  imul ecx, ecx, gpu_buffer_size
  lea rax, [rel g_fx_frame]
  mov rsi, [rax + rcx + gpu_buffer.buffer]
  mov rdi, rbx
  mov rdx, [rel g_fx_gpu + gpu_buffer.buffer]
  mov ecx, 1
  lea r8, [rel draw_copy]
  vkcall vkCmdCopyBuffer
  barrier rbx, bar_all
  barrier rbx, bar_pyramid

  ; Pose characters. Jobs write apart from each other, one barrier at the end is enough.
  cmp dword [rel g_skin_job_count], 0
  je .posed
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, [rel g_fxp_skin]
  vkcall vkCmdBindPipeline
  xor r13d, r13d
  lea r14, [rel g_skin_jobs]
.skin:
  mov rdi, rbx
  xor esi, esi
  mov edx, r13d
  call push_constants
  mov rdi, rbx
  mov esi, [r14 + skin_job.count]
  add esi, 63
  shr esi, 6
  mov edx, 1
  mov ecx, 1
  vkcall vkCmdDispatch
  add r14, skin_job_size
  inc r13d
  cmp r13d, [rel g_skin_job_count]
  jb .skin
  mov dword [rel g_skin_job_count], 0
  barrier rbx, bar_all
.posed:

  cmp dword [rel g_terrain_n], 0
  je .no_ground
  run_pass g_fxp_terrain_cull, 0, TERRAIN_LEVELS, 1, 1
.no_ground:
  mov eax, [rel g_grass_cells]
  test eax, eax
  jz .no_grass
  mov r13d, eax
  shr eax, 3
  mov r14d, eax
  run_pass g_fxp_grass_cull, r13d, r14d, r14d, 1
.no_grass:

  mov rdi, rbx
  xor esi, esi
  call cull
  barrier rbx, bar_depth_new
%macro depth_begin 1
  mov dword [rel depth_att + VkRenderingAttachmentInfo.loadOp], %1
  mov rdi, rbx
  lea rsi, [rel depth_pass]
  vkcall vkCmdBeginRendering
%endmacro
%macro end_rendering 0
  mov rdi, rbx
  vkcall vkCmdEndRendering
%endmacro
%macro meshes 2                          ; pipelines, phase
  mov rdi, rbx
  lea rsi, [rel %1]
  mov edx, %2
  call draw_phase
%endmacro
%macro ground 3                          ; pipeline, phase, view
  mov rdi, rbx
  mov rsi, [rel %1]
  mov edx, %2
  mov ecx, %3
  call terrain
%endmacro
  depth_begin VK_ATTACHMENT_LOAD_OP_CLEAR
  meshes g_fxp_depth, 0
  ; Hollows open the ground, which takes a fragment shader: only while there are some
  xor eax, eax
  cmp dword [rel g_fx + fx_params.hollow_count], 0
  setne al
  lea rsi, [rel g_fxp_terrain_depth]
  mov rdi, rbx
  mov rsi, [rsi + rax * 8]
  xor edx, edx
  xor ecx, ecx
  call terrain
  end_rendering
  mark 1

  barrier rbx, bar_depth_read
  mov rdi, rbx
  call pyramid
  mark 2
  mov rdi, rbx
  mov esi, 1
  call cull
  barrier rbx, bar_depth_more
  depth_begin VK_ATTACHMENT_LOAD_OP_LOAD
  meshes g_fxp_depth, 1
  mov rdi, rbx
  mov rsi, [rel g_fxp_grass_depth]
  mov edx, 4
  call grass
  mov rdi, rbx
  mov rsi, [rel g_fxp_tuft_depth]
  mov edx, 5
  call grass
  end_rendering
  barrier rbx, bar_depth_done
  mark 3

  %assign phase 2
  %rep CASCADES
    mov rdi, rbx
    mov esi, phase
    call cull
    %assign phase phase + 1
  %endrep
  barrier rbx, bar_all                   ; other passes sampled the map in compute
  barrier rbx, bar_shadow_new
  mov rdi, rbx
  lea rsi, [rel shadow_viewport]
  lea rdx, [rel shadow_scissor]
  call set_view
  xor r13d, r13d
.cascade:
  lea rax, [rel g_shadow_views]
  mov rax, [rax + r13 * 8]
  mov [rel shadow_att + VIEW], rax
  mov rdi, rbx
  lea rsi, [rel shadow_pass]
  vkcall vkCmdBeginRendering
  lea r14d, [r13 + 2]
  meshes g_fxp_shadow, r14d
  lea ecx, [r13 + 1]
  ground g_fxp_terrain_shadow, r14d, ecx
  end_rendering
  inc r13d
  cmp r13d, CASCADES
  jb .cascade
  barrier rbx, bar_shadow_read
  mark 4

  run_pass g_pipe_clusters, 0, CLUSTER_COUNT / 64, 1, 1
  barrier rbx, bar_all

  ; The clouds' shade on the ground, for everything the sun lights from here on
  cmp dword [rel g_gfx + eng_gfx.clouds], 2
  jb .no_shade
  run_pass g_fxp_clouds, 2, 512 / 8, 512 / 8, 1
  barrier rbx, bar_all
  run_pass g_fxp_clouds, 3, 1, 1, 1
  barrier rbx, bar_all
.no_shade:

  ; Indoor light: lay the cells out when they moved or the blockers changed, then let the light spread
  cmp dword [rel g_gfx + eng_gfx.indoor], 0
  je .no_gi
  test dword [rel g_fx + fx_params.gi_flags], 1
  jz .gi_laid
  ; The cells anew: the ground, then what stands on it drawn along each axis, then where the sky is open
  run_pass g_fxp_gi, 0, GI_W / 8, GI_W / 8, 1
  mov rdi, rbx
  mov esi, CELL_PHASE
  call cull
  mov rdi, rbx
  lea rsi, [rel cells_viewport]
  lea rdx, [rel cells_scissor]
  call set_view
  mov rdi, rbx
  lea rsi, [rel cells_pass]
  vkcall vkCmdBeginRendering
  xor r13d, r13d
.gi_axis:
  mov [rel g_draw_param], r13d
  meshes g_fxp_cells, CELL_PHASE
  inc r13d
  cmp r13d, 3
  jb .gi_axis
  mov dword [rel g_draw_param], 0
  end_rendering
  barrier rbx, bar_all
  run_pass g_fxp_gi, 1, GI_W / 8, GI_W / 8, 1
.gi_laid:
  mov r14d, 1                            ; sweeps
  test dword [rel g_fx + fx_params.gi_flags], 2
  jz .gi_sun
  mov r14d, GI_BURST
.gi_sun:
  cmp dword [rel g_gfx + eng_gfx.indoor], 2
  jb .gi_sweep
  mov r13d, [rel g_fx + fx_params.frame]
  and r13d, 7
  shl r13d, 4
  or r13d, 2
  cmp r14d, 1
  je .gi_slice
  mov r13d, 2                            ; all eight slices
.gi_slice:
  run_pass g_fxp_gi, r13d, GI_W / 8, GI_H / 8, GI_W / 8
  add r13d, 16
  cmp r14d, 1
  je .gi_sweep
  cmp r13d, 8 * 16
  jb .gi_slice
.gi_sweep:
  mov r13d, [rel g_fx + fx_params.frame]
  and r13d, 1
  shl r13d, 4                            ; the cheap way: one colour a frame
  cmp r14d, 1
  jne .gi_both
  cmp dword [rel g_gfx + eng_gfx.indoor], 1
  je .gi_one
.gi_both:
  run_pass g_fxp_gi, 3, GI_W / 16, GI_H / 8, GI_W
  run_pass g_fxp_gi, 3 + 16, GI_W / 16, GI_H / 8, GI_W
  run_pass g_fxp_gi, 4, 1, 1, 1
  dec r14d
  jnz .gi_both
  jmp .no_gi
.gi_one:
  or r13d, 3
  run_pass g_fxp_gi, r13d, GI_W / 16, GI_H / 8, GI_W
  xor r13d, 3 ^ (4 + 32)
  run_pass g_fxp_gi, r13d, 1, 1, 1
.no_gi:
  mark 5

  run_pass g_fxp_sky, 0, 32, 16, 1
  cmp dword [rel g_fx_cut], 0
  je .no_cut
  run_pass g_fxp_sky, 8, 1, 1, 1         ; cubes to light the clouds and the ground with
.no_cut:
  cmp dword [rel g_gfx + eng_gfx.clouds], 2
  jb .no_clouds
  cmp dword [rel g_fx_cut], 0
  jne .all_clouds
  run_pass g_fxp_clouds, 0, 1024 / 64, 1024 / 32, 1
  jmp .no_clouds
.all_clouds:
  run_pass g_fxp_clouds, 1, 1024 / 8, 1024 / 8, 1
.no_clouds:
  ; The surroundings for reflections: one level a frame, all of them after a cut
  %define ENV_GROUPS (ENV_W + 2 + 7) / 8, ENV_H / 8, 1
  cmp dword [rel g_fx_cut], 0
  jne .all_levels
  mov eax, [rel g_fx + fx_params.frame]
  xor edx, edx
  mov ecx, ENV_LEVELS
  div ecx
  lea r13d, [rdx + 2]
  run_pass g_fxp_sky, r13d, ENV_GROUPS
  jmp .levels_done
.all_levels:
  mov r13d, 2
.level:
  run_pass g_fxp_sky, r13d, ENV_GROUPS
  inc r13d
  cmp r13d, 2 + ENV_LEVELS
  jb .level
.levels_done:
  run_pass g_fxp_sky, 1, 1, 1, 1
  cmp dword [rel g_gfx + eng_gfx.ao], 0
  je .no_ao
  groups r13d, [rel g_rw]
  groups r14d, [rel g_rh]
  inc r13d                               ; half size, rounded up
  shr r13d, 1
  inc r14d
  shr r14d, 1
  run_pass g_fxp_ao, 0, r13d, r14d, 1
  run_pass g_fxp_ao, 1, r13d, r14d, 1
.no_ao:
  mark 6
  cmp dword [rel g_gfx + eng_gfx.fog], 0
  je .no_fog
  run_pass g_fxp_fog, 0, FOG_W / 8, FOG_H / 8, FOG_D
  run_pass g_fxp_fog, 1, FOG_W / 8, FOG_H / 8, 1
.no_fog:
  mark 7

  mov rdi, rbx
  lea rsi, [rel fx_viewport]
  lea rdx, [rel fx_scissor]
  call set_view
  mov rdi, rbx
  lea rsi, [rel color_pass]
  vkcall vkCmdBeginRendering
  meshes g_fxp_color, 0
  meshes g_fxp_color, 1
  ground g_fxp_terrain, 0, 0
  mov rdi, rbx
  mov rsi, [rel g_fxp_grass]
  mov edx, 4
  call grass
  mov rdi, rbx
  mov rsi, [rel g_fxp_tuft]
  mov edx, 5
  call grass
  end_rendering
  barrier rbx, bar_all
  mark 8

  groups r13d, [rel g_rw]
  groups r14d, [rel g_rh]
  run_pass g_fxp_compose, 0, r13d, r14d, 1
  mark 9

  mov rdi, rbx
  lea rsi, [rel sprite_pass]
  vkcall vkCmdBeginRendering
%macro list 3                            ; pipeline, param, count
  mov ecx, %3
  mov rdi, rbx
  mov rsi, [rel %1]
  mov edx, %2
  call draw_list
%endmacro
  vmovss xmm0, [rel g_env + eng_env.rest + 8]    ; rain
  vaddss xmm0, xmm0, [rel g_env + eng_env.rest + 12]   ; snow
  vaddss xmm0, xmm0, [rel g_env + eng_env.rest + 24]   ; dust
  vxorps xmm1, xmm1, xmm1
  vucomiss xmm0, xmm1
  jbe .dry
  list g_fxp_sprite, 1, WEATHER_PARTICLES
.dry:
  list g_fxp_sprite, 0, [rel g_fx + fx_params.sprite_count]
  list g_fxp_sprite, 2, [rel g_fx + fx_params.line_count]
  end_rendering
  barrier rbx, bar_all
  mark 10

  groups r13d, [rel g_sc_w]
  groups r14d, [rel g_sc_h]
  run_pass g_fxp_taa, 0, r13d, r14d, 1
  mark 11

  ; Level n is the output halved n + 1 times. The exposure needs the way down even without bloom.
  xor r13d, r13d
.down:
  mov ecx, r13d
  mov eax, [rel g_sc_w]
  shr eax, cl
  mov edx, [rel g_sc_h]
  shr edx, cl
  add eax, 15
  shr eax, 4
  add edx, 15
  shr edx, 4
  mov ecx, eax
  mov r8d, edx
  mov rdi, rbx
  mov rsi, [rel g_fxp_bloom]
  mov edx, r13d
  mov r9d, 1
  call run
  inc r13d
  cmp r13d, BLOOM_LEVELS
  jb .down
  run_pass g_fxp_bloom, 16, 1, 1, 1
  cmp dword [rel g_gfx + eng_gfx.bloom], 0
  je .no_bloom
  mov r13d, BLOOM_LEVELS - 2
.up:
  mov ecx, r13d
  mov eax, [rel g_sc_w]
  shr eax, cl
  mov edx, [rel g_sc_h]
  shr edx, cl
  add eax, 15
  shr eax, 4
  add edx, 15
  shr edx, 4
  mov ecx, eax
  mov r8d, edx
  mov rdi, rbx
  mov rsi, [rel g_fxp_bloom]
  lea edx, [r13 + 8]
  mov r9d, 1
  call run
  dec r13d
  jns .up
.no_bloom:
  mark 12

  mov rdi, rbx
  lea rsi, [rel viewport]
  lea rdx, [rel scissor]
  call set_view
  mov rdi, rbx
  call begin_backbuffer
  mov rdi, rbx
  xor esi, esi
  xor edx, edx
  call push_constants
  mov rdi, rbx
  xor esi, esi
  mov rdx, [rel g_fxp_final]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, 3
  mov edx, 1
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkCmdDraw
  list g_fxp_ui, 0, [rel g_fx + fx_params.quad_count]
  end_rendering
  mark 13
  return
endproc
