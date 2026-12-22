; The scene passes. Everything visible is decided on the GPU:
;   cull what was visible last frame -> depth -> depth pyramid
;   -> cull the rest against it -> more depth -> shade with equal depth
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

extern viewport, scissor

section .bss
alignb 8
push_data:   resb push_size

section .data
align 8
copy_regions:                          ; blank commands for both phases
vkstruct copy_early, VkBufferCopy
endvk
vkstruct copy_late, VkBufferCopy
endvk

vkstruct depth_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, L_DEPTH
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
endvk                                  ; clears to 0, the far end in reverse-Z
vkstruct depth_pass, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf pDepthAttachment, depth_att
endvk

; The previous frame may still be reading commands, or culling
membar bar_reset, INDIRECT | VS | CS, SWRITE, VK_PIPELINE_STAGE_2_COPY_BIT | CS, VK_ACCESS_2_TRANSFER_WRITE_BIT | SREAD | SWRITE
membar bar_copied, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, CS, SREAD | SWRITE
membar bar_culled, CS, SWRITE, INDIRECT | VS | CS, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | SREAD | SWRITE
membar bar_level, CS, SWRITE, CS, SREAD | SAMPLED
imgbar bar_depth_new, ASPECT_D, DEPTH_STAGES | FS | CS, DWRITE, DEPTH_STAGES, DREAD | DWRITE, L_UNDEF, L_DEPTH
imgbar bar_depth_read, ASPECT_D, DEPTH_STAGES, DWRITE, CS, SAMPLED, L_DEPTH, L_DREAD
imgbar bar_depth_more, ASPECT_D, CS, 0, DEPTH_STAGES, DREAD | DWRITE, L_DREAD, L_DEPTH
imgbar bar_depth_done, ASPECT_D, DEPTH_STAGES, DWRITE, DEPTH_STAGES | FS, DREAD | SAMPLED, L_DEPTH, L_DREAD
imgbar bar_pyramid, ASPECT_C, CS, 0, CS, SWRITE, L_UNDEF, L_GENERAL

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
proc cull, 0, rbx
  mov rbx, rdi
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
  barrier rbx, bar_culled
  return
endproc

; draw_phase(cmd, const VkPipeline[2], phase)
proc draw_phase, 0, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  mov r13d, edx
  mov esi, edx
  xor edx, edx
  call push_constants
  mov r14d, [rel g_bin_count]
  imul r14, r13
  imul r14, r14, COMMAND_SIZE
  add r14, [rel g_commands_offset]
  mov r13d, [rel g_opaque_bins]
  test r13d, r13d
  jz .masked
  mov rdi, rbx
  xor esi, esi                         ; VK_PIPELINE_BIND_POINT_GRAPHICS
  mov rdx, [r12]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_cull_buffer + gpu_buffer.buffer]
  mov rdx, r14
  mov ecx, r13d
  mov r8d, COMMAND_SIZE
  vkcall vkCmdDrawIndexedIndirect
.masked:
  mov eax, [rel g_bin_count]
  sub eax, r13d
  jz .done
  imul r13, r13, COMMAND_SIZE
  add r14, r13
  mov r13d, eax
  mov rdi, rbx
  xor esi, esi
  mov rdx, [r12 + 8]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  mov rsi, [rel g_cull_buffer + gpu_buffer.buffer]
  mov rdx, r14
  mov ecx, r13d
  mov r8d, COMMAND_SIZE
  vkcall vkCmdDrawIndexedIndirect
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

; render_depth(frame_ctx *): culling and depth, up to a finished depth buffer
proc render_depth, 0, rbx, r12, r13, r14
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
  mov eax, [rel g_sc_w]
  mov ecx, [rel g_sc_h]
  mov [rel depth_pass + VkRenderingInfo.renderArea + VkRect2D.extent], eax
  mov [rel depth_pass + VkRenderingInfo.renderArea + VkRect2D.extent + 4], ecx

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
  xor esi, esi
  mov edx, 1
  lea rcx, [rel viewport]
  vkcall vkCmdSetViewport
  mov rdi, rbx
  xor esi, esi
  mov edx, 1
  lea rcx, [rel scissor]
  vkcall vkCmdSetScissor

  ; Blank draw commands for both phases
  barrier rbx, bar_reset
  mov rax, [rel g_template_offset]
  mov [rel copy_early + VkBufferCopy.srcOffset], rax
  mov [rel copy_late + VkBufferCopy.srcOffset], rax
  mov eax, [rel g_bin_count]
  imul rax, rax, COMMAND_SIZE
  mov [rel copy_early + VkBufferCopy.size], rax
  mov [rel copy_late + VkBufferCopy.size], rax
  mov rcx, [rel g_commands_offset]
  mov [rel copy_early + VkBufferCopy.dstOffset], rcx
  add rcx, rax
  mov [rel copy_late + VkBufferCopy.dstOffset], rcx
  mov rdi, rbx
  mov rsi, [r12 + frame_ctx.data + gpu_buffer.buffer]
  mov rdx, [rel g_cull_buffer + gpu_buffer.buffer]
  mov ecx, 2
  lea r8, [rel copy_regions]
  vkcall vkCmdCopyBuffer
  barrier rbx, bar_copied

  mov rdi, rbx
  xor esi, esi
  call cull
  barrier rbx, bar_depth_new
  mov rdi, rbx
  xor esi, esi
  mov edx, VK_ATTACHMENT_LOAD_OP_CLEAR
  call depth_phase

  ; Depth pyramid, one dispatch per level
  barrier rbx, bar_depth_read
  barrier rbx, bar_pyramid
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

  mov rdi, rbx
  mov esi, 1
  call cull
  barrier rbx, bar_depth_more
  mov rdi, rbx
  mov esi, 1
  xor edx, edx                         ; VK_ATTACHMENT_LOAD_OP_LOAD
  call depth_phase
  barrier rbx, bar_depth_done
  return
endproc

; render_color(frame_ctx *): inside the colour pass begun by the caller
proc render_color, 0, rbx
  mov rbx, [rdi + frame_ctx.cmd]
  mov rdi, rbx
  lea rsi, [rel g_pipe_color]
  xor edx, edx
  call draw_phase
  mov rdi, rbx
  lea rsi, [rel g_pipe_color]
  mov edx, 1
  call draw_phase
  return
endproc
