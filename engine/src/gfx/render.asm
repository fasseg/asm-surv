; The scene passes. Everything visible is decided on the GPU:
;   cull what was visible last frame -> depth -> depth pyramid
;   -> cull the rest against it -> more depth -> cull and draw each shadow cascade
;   -> assign lights to clusters -> shade with equal depth -> tonemap
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

%define CULL_GROUP     64
%define PYRAMID_GROUP  8
%define CS             VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
%define FS             VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
%define VS             VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT
%define INDIRECT       VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT
%define DEPTH_STAGES   (VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT)
%define SREAD          VK_ACCESS_2_SHADER_STORAGE_READ_BIT
%define SWRITE         VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
%define SAMPLED        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT
%define DREAD          VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
%define DWRITE         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
%define ASPECT_D       VK_IMAGE_ASPECT_DEPTH_BIT
%define ASPECT_C       VK_IMAGE_ASPECT_COLOR_BIT
%define L_UNDEF        VK_IMAGE_LAYOUT_UNDEFINED
%define L_DEPTH        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL
%define L_DREAD        VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
%define L_GENERAL      VK_IMAGE_LAYOUT_GENERAL

extern viewport, scissor, begin_backbuffer, timers_begin, timer_mark

global g_draw_param, push_data, copies, shadow_att, shadow_pass, shadow_viewport, shadow_scissor
global bar_reset, bar_copied, bar_pyramid, bar_depth_new, bar_depth_read, bar_depth_more, bar_depth_done
global bar_shadow_new, bar_shadow_read, bar_level
global bar_depth_new_b, bar_depth_read_b, bar_depth_more_b, bar_depth_done_b, bar_pyramid_b, bar_shadow_new_b, bar_shadow_read_b

section .bss
alignb 8
push_data:   resb push_size
copies:      resb PHASES * VkBufferCopy_sizeof   ; blank commands for every phase

section .data
align 8
g_draw_param: dq 0
vkstruct depth_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, L_DEPTH
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
endvk                                  ; clears to 0, the far end in reverse-Z
vkstruct depth_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf pDepthAttachment, depth_att
endvk

vkstruct shadow_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, L_DEPTH
  vkf loadOp, VK_ATTACHMENT_LOAD_OP_CLEAR
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
endvk
vkstruct shadow_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf_at renderArea
  dd 0, 0, SHADOW_SIZE, SHADOW_SIZE
  vkf layerCount, 1
  vkf pDepthAttachment, shadow_att
endvk
vkstruct shadow_viewport, VkViewport
  vkf width, __float32__(2048.0)
  vkf height, __float32__(2048.0)
  vkf maxDepth, 1.0
endvk
vkstruct shadow_scissor, VkRect2D
  vkf_at extent
  dd SHADOW_SIZE, SHADOW_SIZE
endvk
vkstruct hdr_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  vkf loadOp, VK_ATTACHMENT_LOAD_OP_DONT_CARE          ; the tonemapper paints the sky itself
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
endvk
vkstruct depth_test_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, L_DREAD
  vkf loadOp, VK_ATTACHMENT_LOAD_OP_LOAD
  vkf storeOp, VK_ATTACHMENT_STORE_OP_NONE
endvk
vkstruct color_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf colorAttachmentCount, 1
  vkf pColorAttachments, hdr_att
  vkf pDepthAttachment, depth_test_att
endvk

; The previous frame may still be reading commands, or culling
membar bar_reset, INDIRECT | VS | FS | CS, SWRITE, VK_PIPELINE_STAGE_2_COPY_BIT | CS, VK_ACCESS_2_TRANSFER_WRITE_BIT | SREAD | SWRITE
membar bar_copied, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, CS, SREAD | SWRITE
membar bar_counted, CS, SWRITE, CS, SREAD | SWRITE
membar bar_culled, CS, SWRITE, INDIRECT | VS | CS, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | SREAD | SWRITE
membar bar_level, CS, SWRITE, CS, SREAD | SAMPLED
imgbar bar_depth_new, ASPECT_D, DEPTH_STAGES | FS | CS, DWRITE, DEPTH_STAGES, DREAD | DWRITE, L_UNDEF, L_DEPTH
imgbar bar_depth_read, ASPECT_D, DEPTH_STAGES, DWRITE, CS, SAMPLED, L_DEPTH, L_DREAD
imgbar bar_depth_more, ASPECT_D, CS, 0, DEPTH_STAGES, DREAD | DWRITE, L_DREAD, L_DEPTH
imgbar bar_depth_done, ASPECT_D, DEPTH_STAGES, DWRITE, DEPTH_STAGES | FS, DREAD | SAMPLED, L_DEPTH, L_DREAD
membar bar_clusters, CS, SWRITE, FS, SREAD
imgbar bar_shadow_new, ASPECT_D, FS, 0, DEPTH_STAGES, DREAD | DWRITE, L_UNDEF, L_DEPTH
imgbar bar_shadow_read, ASPECT_D, DEPTH_STAGES, DWRITE, FS, SAMPLED, L_DEPTH, L_DREAD
imgbar bar_hdr_new, ASPECT_C, FS, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, L_UNDEF, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
imgbar bar_hdr_read, ASPECT_C, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, FS, SAMPLED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
imgbar bar_pyramid, ASPECT_C, CS, 0, CS, SAMPLED | SREAD | SWRITE, L_UNDEF, L_GENERAL

section .text

; push_constants(cmd, phase, param)
proc push_constants
  mov [rel push_data + push.phase], esi
  mov [rel push_data + push.param], edx
  mov rsi, [rel g_layout]
  mov edx, PUSH_STAGES
  xor ecx, ecx
  mov r8d, PUSH_SIZE
  lea r9, [rel push_data]
  vkcall vkCmdPushConstants
  return
endproc

; bind_sets(cmd, bind point)
proc bind_sets, 32
  mov rax, [rel g_set]
  mov [rsp + 16], rax
  mov rax, [rel g_target_set]
  mov [rsp + 24], rax
  mov qword [rsp], 0                   ; no dynamic offsets
  mov qword [rsp + 8], 0
  mov rdx, [rel g_layout]
  xor ecx, ecx
  mov r8d, 2
  lea r9, [rsp + 16]
  vkcall vkCmdBindDescriptorSets
  return
endproc

; cull(cmd, phase)
proc cull, 0, rbx, r12
  mov rbx, rdi
  mov r12d, esi
  xor edx, edx
  call push_constants
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, [rel g_pipe_cull]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_scene + eng_scene.count]
  add rsi, CULL_GROUP - 1
  shr rsi, 6
  mov edx, 1
  mov ecx, 1
  vkcall vkCmdDispatch
  barrier rbx, bar_counted
  ; Most draws got no instance: gather those that did
  mov rdi, rbx
  mov esi, r12d
  xor edx, edx
  call push_constants
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, [rel g_pipe_pack]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, [rel g_bin_count]
  add esi, 64 * 16 - 1                 ; an invocation for every 64 bins, 16 in a group
  shr esi, 10
  mov edx, 1
  mov ecx, 1
  vkcall vkCmdDispatch
  barrier rbx, bar_culled
  return
endproc

; draw_phase(cmd, const VkPipeline[2], phase). The shaders get g_draw_param as pc.param.
; Draws what cull gathered: the opaque ones from the start, the rest from where they would start
; if every bin had instances. Their numbers follow the commands.
proc draw_phase, 16, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  mov r13d, edx
  mov esi, edx
  mov edx, [rel g_draw_param]
  call push_constants
  mov r14d, [rel g_bin_stride]
  add r13d, PHASES
  imul r14, r13
  imul r14, r14, COMMAND_SIZE
  add r14, [rel g_commands_offset]
  mov r13d, [rel g_bin_count]
  imul r13, r13, COMMAND_SIZE
  add r13, r14                         ; the two numbers
  cmp dword [rel g_dyn_bin], 0         ; the slots skinned copies have not taken yet cannot have any
  je .masked
  mov rdi, rbx
  xor esi, esi                         ; VK_PIPELINE_BIND_POINT_GRAPHICS
  mov rdx, [r12]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_cull_buffer + gpu_buffer.buffer]
  mov rdx, r14
  mov rcx, rsi
  mov r8, r13
  mov r9d, [rel g_dyn_bin]
  mov dword [rsp], COMMAND_SIZE
  vkcall vkCmdDrawIndexedIndirectCount
.masked:
  mov eax, [rel g_opaque_bins]
  cmp eax, [rel g_dyn_bin + 4]
  je .done
  imul rax, rax, COMMAND_SIZE
  add r14, rax
  mov rdi, rbx
  xor esi, esi
  mov rdx, [r12 + 8]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_cull_buffer + gpu_buffer.buffer]
  mov rdx, r14
  mov rcx, rsi
  lea r8, [r13 + 4]
  mov r9d, [rel g_dyn_bin + 4]
  sub r9d, [rel g_opaque_bins]
  mov dword [rsp], COMMAND_SIZE
  vkcall vkCmdDrawIndexedIndirectCount
.done:
  return
endproc

; depth_phase(cmd, phase, load op)
proc depth_phase, 0, rbx, r12
  mov rbx, rdi
  mov r12d, esi
  mov [rel depth_att + VkRenderingAttachmentInfo.loadOp], edx
  lea rsi, [rel depth_pass]
  vkcall vkCmdBeginRendering
  mov rdi, rbx
  lea rsi, [rel g_pipe_depth]
  mov edx, r12d
  call draw_phase
  mov rdi, rbx
  vkcall vkCmdEndRendering
  return
endproc

%macro mark 1
  mov rdi, rbx
  mov esi, %1
  call timer_mark
%endmacro

; set_view(cmd, const VkViewport *, const VkRect2D *)
proc set_view, 8, rbx, r12, r13
  mov rbx, rdi
  mov r12, rdx
  mov rcx, rsi
  xor esi, esi
  mov edx, 1
  vkcall vkCmdSetViewport
  mov rdi, rbx
  xor esi, esi
  mov edx, 1
  mov rcx, r12
  vkcall vkCmdSetScissor
  return
endproc

; pyramid(cmd): one dispatch per level
proc pyramid, 0, rbx, r13
  mov rbx, rdi
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, [rel g_pipe_pyramid]
  vkcall vkCmdBindPipeline
  xor r13d, r13d
.level:
  mov rdi, rbx
  xor esi, esi
  mov edx, r13d
  call push_constants
  mov ecx, r13d
  mov esi, [rel g_pyramid_w]
  shr esi, cl
  add esi, PYRAMID_GROUP
  dec esi
  shr esi, 3
  mov edx, [rel g_pyramid_h]
  shr edx, cl
  add edx, PYRAMID_GROUP
  dec edx
  shr edx, 3
  mov eax, 1
  test esi, esi
  cmovz esi, eax
  test edx, edx
  cmovz edx, eax
  mov rdi, rbx
  mov ecx, 1
  vkcall vkCmdDispatch
  barrier rbx, bar_level
  inc r13d
  cmp r13d, [rel g_pyramid_levels]
  jb .level
  return
endproc

; render_scene(frame_ctx *). Ends with the scene in the current swapchain image.
proc render_scene, 0, rbx, r12, r13, r14
  mov r12, rdi
  mov rbx, [r12 + frame_ctx.cmd]
  mov rax, [r12 + frame_ctx.data + gpu_buffer.address]
  mov [rel push_data + push.globals], rax
  mov rax, [rel g_depth + gpu_image.image]
  mov [rel bar_depth_new_b + VkImageMemoryBarrier2.image], rax
  mov [rel bar_depth_read_b + VkImageMemoryBarrier2.image], rax
  mov [rel bar_depth_more_b + VkImageMemoryBarrier2.image], rax
  mov [rel bar_depth_done_b + VkImageMemoryBarrier2.image], rax
  mov rax, [rel g_depth + gpu_image.view]
  mov [rel depth_att + VkRenderingAttachmentInfo.imageView], rax
  mov rax, [rel g_pyramid + gpu_image.image]
  mov [rel bar_pyramid_b + VkImageMemoryBarrier2.image], rax
  mov rax, [rel g_shadow + gpu_image.image]
  mov [rel bar_shadow_new_b + VkImageMemoryBarrier2.image], rax
  mov [rel bar_shadow_read_b + VkImageMemoryBarrier2.image], rax
  mov rax, [rel g_hdr + gpu_image.image]
  mov [rel bar_hdr_new_b + VkImageMemoryBarrier2.image], rax
  mov [rel bar_hdr_read_b + VkImageMemoryBarrier2.image], rax
  mov rax, [rel g_hdr + gpu_image.view]
  mov [rel hdr_att + VkRenderingAttachmentInfo.imageView], rax
  mov rax, [rel g_depth + gpu_image.view]
  mov [rel depth_test_att + VkRenderingAttachmentInfo.imageView], rax
  mov eax, [rel g_sc_w]
  mov ecx, [rel g_sc_h]
  mov [rel depth_pass + VkRenderingInfo.renderArea + VkRect2D.extent], eax
  mov [rel depth_pass + VkRenderingInfo.renderArea + VkRect2D.extent + 4], ecx
  mov [rel color_pass + VkRenderingInfo.renderArea + VkRect2D.extent], eax
  mov [rel color_pass + VkRenderingInfo.renderArea + VkRect2D.extent + 4], ecx
  mov rdi, r12
  call timers_begin
  mark MARK_START

  ; State shared by every pass of the frame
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
  lea rsi, [rel viewport]
  lea rdx, [rel scissor]
  call set_view

  ; Blank draw commands for both phases
  barrier rbx, bar_reset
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
  barrier rbx, bar_copied
  barrier rbx, bar_pyramid             ; every cull pass has it bound, so before the first

  mov rdi, rbx
  xor esi, esi
  call cull
  barrier rbx, bar_depth_new
  mov rdi, rbx
  xor esi, esi
  mov edx, VK_ATTACHMENT_LOAD_OP_CLEAR
  call depth_phase
  mark MARK_EARLY

  ; Depth pyramid, one dispatch per level
  barrier rbx, bar_depth_read
  mov rdi, rbx
  call pyramid
  mark MARK_PYRAMID

  mov rdi, rbx
  mov esi, 1
  call cull
  barrier rbx, bar_depth_more
  mov rdi, rbx
  mov esi, 1
  xor edx, edx                         ; VK_ATTACHMENT_LOAD_OP_LOAD
  call depth_phase
  barrier rbx, bar_depth_done
  mark MARK_LATE

  ; Shadow cascades
  %assign phase 2
  %rep CASCADES
    mov rdi, rbx
    mov esi, phase
    call cull
    %assign phase phase + 1
  %endrep
  barrier rbx, bar_shadow_new
  mov rdi, rbx
  lea rsi, [rel shadow_viewport]
  lea rdx, [rel shadow_scissor]
  call set_view
  xor r13d, r13d
.cascade:
  lea rax, [rel g_shadow_views]
  mov rax, [rax + r13 * 8]
  mov [rel shadow_att + VkRenderingAttachmentInfo.imageView], rax
  mov rdi, rbx
  lea rsi, [rel shadow_pass]
  vkcall vkCmdBeginRendering
  mov rdi, rbx
  lea rsi, [rel g_pipe_shadow]
  lea edx, [r13 + 2]
  call draw_phase
  mov rdi, rbx
  vkcall vkCmdEndRendering
  inc r13d
  cmp r13d, CASCADES
  jb .cascade
  barrier rbx, bar_shadow_read
  mark MARK_SHADOW

  ; Light clusters
  mov rdi, rbx
  mov esi, VK_PIPELINE_BIND_POINT_COMPUTE
  mov rdx, [rel g_pipe_clusters]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, CLUSTER_COUNT / 64
  mov edx, 1
  mov ecx, 1
  vkcall vkCmdDispatch
  barrier rbx, bar_clusters
  mark MARK_LIGHTS

  ; Shading
  barrier rbx, bar_hdr_new
  mov rdi, rbx
  lea rsi, [rel viewport]
  lea rdx, [rel scissor]
  call set_view
  mov rdi, rbx
  lea rsi, [rel color_pass]
  vkcall vkCmdBeginRendering
  mov rdi, rbx
  lea rsi, [rel g_pipe_color]
  xor edx, edx
  call draw_phase
  mov rdi, rbx
  lea rsi, [rel g_pipe_color]
  mov edx, 1
  call draw_phase
  mov rdi, rbx
  vkcall vkCmdEndRendering
  barrier rbx, bar_hdr_read
  mark MARK_SHADE

  ; Tonemap into the swapchain
  mov rdi, rbx
  call begin_backbuffer
  mov rdi, rbx
  xor esi, esi
  mov rdx, [rel g_pipe_tonemap]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov esi, 3
  mov edx, 1
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkCmdDraw
  mov rdi, rbx
  vkcall vkCmdEndRendering
  mark MARK_POST
  return
endproc
