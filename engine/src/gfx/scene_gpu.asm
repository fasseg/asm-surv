; GPU side of the scene: geometry, textures, bindless set and per-frame instance data.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "pak.inc"

%define MAX_MIPS         16
%define TRANSFORM_GRAIN  1024          ; objects per job, keeps chunks 32-byte aligned

extern g_camera, g_sun, upload_begin, upload_end

section .bss
alignb 32
global g_globals, g_scene_buffer, g_index_offset, g_mesh_table, g_set, g_set_layout
g_globals:       resb globals_size     ; CPU copy, uploaded every frame
alignb 8
g_scene_buffer:  resb gpu_buffer_size  ; vertices, indices, meshes, materials
staging:         resb gpu_buffer_size
g_index_offset:  resq 1
g_mesh_table:    resq 1                ; CPU-visible mesh structs
textures:        resb MAX_TEXTURES * gpu_image_size
texture_count:   resd 1
alignb 8
sampler:         resq 1
g_set_layout:    resq 1
pool:            resq 1
g_set:           resq 1
regions:         resb MAX_MIPS * VkBufferImageCopy_sizeof

section .rodata
align 4
binding_flags:   dd 0, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
pool_sizes:      dd VK_DESCRIPTOR_TYPE_SAMPLER, 1
                 dd VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, MAX_TEXTURES

section .data
vkstruct sampler_ci, VkSamplerCreateInfo, VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
  vkf magFilter, VK_FILTER_LINEAR
  vkf minFilter, VK_FILTER_LINEAR
  vkf mipmapMode, VK_SAMPLER_MIPMAP_MODE_LINEAR
  vkf anisotropyEnable, 1
  vkf maxAnisotropy, 8.0
  vkf maxLod, 1000.0
endvk

align 8
bindings:
vkstruct binding_sampler, VkDescriptorSetLayoutBinding
  vkf binding, 0
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLER
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_FRAGMENT_BIT
  vkf pImmutableSamplers, sampler
endvk
vkstruct binding_textures, VkDescriptorSetLayoutBinding
  vkf binding, 1
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, MAX_TEXTURES
  vkf stageFlags, VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct flags_ci, VkDescriptorSetLayoutBindingFlagsCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO
  vkf bindingCount, 2
  vkf pBindingFlags, binding_flags
endvk
vkstruct set_layout_ci, VkDescriptorSetLayoutCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO
  vkf pNext, flags_ci
  vkf bindingCount, 2
  vkf pBindings, bindings
endvk
vkstruct pool_ci, VkDescriptorPoolCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO
  vkf maxSets, 1
  vkf poolSizeCount, 2
  vkf pPoolSizes, pool_sizes
endvk
vkstruct set_ai, VkDescriptorSetAllocateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO
  vkf descriptorSetCount, 1
  vkf pSetLayouts, g_set_layout
endvk
vkstruct image_info, VkDescriptorImageInfo
  vkf imageLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
endvk
vkstruct write_texture, VkWriteDescriptorSet, VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET
  vkf dstBinding, 1
  vkf descriptorCount, 1
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf pImageInfo, image_info
endvk

vkstruct to_copy, VkImageMemoryBarrier2, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
  vkf dstStageMask, VK_PIPELINE_STAGE_2_COPY_BIT
  vkf dstAccessMask, VK_ACCESS_2_TRANSFER_WRITE_BIT
  vkf newLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1
endvk
vkstruct to_sample, VkImageMemoryBarrier2, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
  vkf srcStageMask, VK_PIPELINE_STAGE_2_COPY_BIT
  vkf srcAccessMask, VK_ACCESS_2_TRANSFER_WRITE_BIT
  vkf dstStageMask, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
  vkf dstAccessMask, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT
  vkf oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  vkf newLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1
endvk
vkstruct dep_copy, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
  vkf imageMemoryBarrierCount, 1
  vkf pImageMemoryBarriers, to_copy
endvk
vkstruct dep_sample, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
  vkf imageMemoryBarrierCount, 1
  vkf pImageMemoryBarriers, to_sample
endvk

section .text

; Sampler, bindless layout and set. Runs before the pipelines are built.
proc bindless_init
  mov rdi, [rel g_dev]
  lea rsi, [rel sampler_ci]
  xor edx, edx
  lea rcx, [rel sampler]
  vkcall vkCreateSampler
  vkcheck "vkCreateSampler"
  mov rdi, [rel g_dev]
  lea rsi, [rel set_layout_ci]
  xor edx, edx
  lea rcx, [rel g_set_layout]
  vkcall vkCreateDescriptorSetLayout
  vkcheck "vkCreateDescriptorSetLayout"
  mov rdi, [rel g_dev]
  lea rsi, [rel pool_ci]
  xor edx, edx
  lea rcx, [rel pool]
  vkcall vkCreateDescriptorPool
  vkcheck "vkCreateDescriptorPool"
  mov rax, [rel pool]
  mov [rel set_ai + VkDescriptorSetAllocateInfo.descriptorPool], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel set_ai]
  lea rdx, [rel g_set]
  vkcall vkAllocateDescriptorSets
  vkcheck "vkAllocateDescriptorSets"
  mov rax, [rel g_set]
  mov [rel write_texture + VkWriteDescriptorSet.dstSet], rax
  return
endproc

; place section, size expression in rax -> r13 = offset, running total in r12
%macro place 1
  mov %1, r12
  add r12, rax
  add r12, 63
  and r12, -64
%endmacro

; copy_section dst_offset_reg, header offset field, byte count expression in rcx
%macro copy_section 2
  mov rdi, [rel g_scene_buffer + gpu_buffer.mapped]
  add rdi, %1
  mov rsi, [rbx + pak_header.%2]
  add rsi, rbx
  rep movsb
%endmacro

; scene_gpu_load(const pak_header *, u64 file_size). The pak has passed pak_valid.
proc scene_gpu_load, 8, rbx, r12, r13, r14, r15
  mov rbx, rdi
  mov [rsp], rsi
  xor r12d, r12d                       ; vertices sit at 0
  mov eax, [rbx + pak_header.vertex_count]
  shl rax, 5
  place r13
  mov eax, [rbx + pak_header.index_count]
  shl rax, 2
  place r13                            ; indices
  mov eax, [rbx + pak_header.mesh_count]
  imul rax, rax, pak_mesh_size
  place r14                            ; meshes
  mov eax, [rbx + pak_header.material_count]
  shl rax, 6
  place r15                            ; materials
  lea rdi, [rel g_scene_buffer]
  mov rsi, r12
  call buffer_create

  xor eax, eax
  mov ecx, [rbx + pak_header.vertex_count]
  shl rcx, 5
  copy_section rax, vertices_off
  mov ecx, [rbx + pak_header.index_count]
  shl rcx, 2
  copy_section r13, indices_off
  mov ecx, [rbx + pak_header.mesh_count]
  imul rcx, rcx, pak_mesh_size
  copy_section r14, meshes_off
  mov ecx, [rbx + pak_header.material_count]
  shl rcx, 6
  copy_section r15, materials_off
  sfence

  mov [rel g_index_offset], r13
  mov rax, [rel g_scene_buffer + gpu_buffer.mapped]
  add rax, r14
  mov [rel g_mesh_table], rax
  mov rax, [rel g_scene_buffer + gpu_buffer.address]
  mov [rel g_globals + globals.vertices], rax
  add r14, rax
  mov [rel g_globals + globals.meshes], r14
  add r15, rax
  mov [rel g_globals + globals.materials], r15

  mov rdi, rbx
  mov rsi, [rsp]
  call load_textures

  ; Per-frame data: globals, transforms, mesh ids
  lea rbx, [rel g_frames]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  lea rdi, [rbx + frame_ctx.data]
  imul rsi, [rel g_scene + eng_scene.capacity], 48 + 4
  add rsi, FRAME_GLOBALS_SPACE
  call buffer_create
  mov qword [rbx + frame_ctx.stale], 1
  add rbx, frame_ctx_size
  dec r12d
  jnz .frame
  return
endproc

; load_textures(const pak_header *, u64 file_size)
proc load_textures, 24, rbx, r12, r13, r14, r15
  mov rbx, rdi
  mov [rsp], rsi
  mov ecx, [rbx + pak_header.texture_count]
  test ecx, ecx
  jz .done
  cmp ecx, MAX_TEXTURES
  ja .corrupt
  mov r12, [rbx + pak_header.textures_off]
  add r12, rbx                         ; current pak_texture
  mov rdx, r12
  xor esi, esi
.sum:
  mov rax, [rdx + pak_texture.data_off]
  add rax, [rdx + pak_texture.data_size]
  jc .corrupt
  cmp rax, [rsp]
  ja .corrupt
  add rsi, [rdx + pak_texture.data_size]
  add rdx, pak_texture_size
  dec ecx
  jnz .sum
  lea rdi, [rel staging]
  call buffer_create
  call upload_begin
  mov [rsp + 8], rax                   ; command buffer
  xor r13d, r13d                       ; texture index
  xor r14d, r14d                       ; staging cursor

.texture:
  ; staging copy
  mov rdi, [rel staging + gpu_buffer.mapped]
  add rdi, r14
  mov rsi, [r12 + pak_texture.data_off]
  add rsi, rbx
  mov rcx, [r12 + pak_texture.data_size]
  rep movsb

  imul r15d, r13d, gpu_image_size
  lea rax, [rel textures]
  add r15, rax
  mov rdi, r15
  mov esi, [r12 + pak_texture.format]
  mov edx, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
  mov ecx, [r12 + pak_texture.width]
  mov r8d, [r12 + pak_texture.height]
  mov r9d, [r12 + pak_texture.mip_count]
  lea eax, [r9 - 1]
  cmp eax, MAX_MIPS
  jae .corrupt
  call image_create

  ; One region per mip, checking the sizes add up
  lea rdi, [rel regions]
  mov r8, r14
  xor ecx, ecx
.mip:
  mov eax, [r12 + pak_texture.width]
  shr eax, cl
  mov edx, 1
  test eax, eax                        ; shr by 0 leaves flags alone
  cmovz eax, edx
  mov r9d, [r12 + pak_texture.height]
  shr r9d, cl
  test r9d, r9d
  cmovz r9d, edx
  mov [rdi + VkBufferImageCopy.bufferOffset], r8
  mov qword [rdi + VkBufferImageCopy.bufferRowLength], 0
  mov dword [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.aspectMask], VK_IMAGE_ASPECT_COLOR_BIT
  mov [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.mipLevel], ecx
  mov dword [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.baseArrayLayer], 0
  mov [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.layerCount], edx
  mov [rdi + VkBufferImageCopy.imageExtent], eax
  mov [rdi + VkBufferImageCopy.imageExtent + 4], r9d
  mov [rdi + VkBufferImageCopy.imageExtent + 8], edx
  add eax, 3
  shr eax, 2
  add r9d, 3
  shr r9d, 2
  imul rax, r9
  shl rax, 4
  add r8, rax
  add rdi, VkBufferImageCopy_sizeof
  inc ecx
  cmp ecx, [r12 + pak_texture.mip_count]
  jb .mip
  mov rax, r14
  add rax, [r12 + pak_texture.data_size]
  cmp r8, rax
  jne .corrupt
  mov [rsp + 16], r8

  mov rax, [r15 + gpu_image.image]
  mov [rel to_copy + VkImageMemoryBarrier2.image], rax
  mov [rel to_sample + VkImageMemoryBarrier2.image], rax
  mov rdi, [rsp + 8]
  lea rsi, [rel dep_copy]
  vkcall vkCmdPipelineBarrier2
  mov rdi, [rsp + 8]
  mov rsi, [rel staging + gpu_buffer.buffer]
  mov rdx, [r15 + gpu_image.image]
  mov ecx, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  mov r8d, [r12 + pak_texture.mip_count]
  lea r9, [rel regions]
  vkcall vkCmdCopyBufferToImage
  mov rdi, [rsp + 8]
  lea rsi, [rel dep_sample]
  vkcall vkCmdPipelineBarrier2

  mov rax, [r15 + gpu_image.view]
  mov [rel image_info + VkDescriptorImageInfo.imageView], rax
  mov [rel write_texture + VkWriteDescriptorSet.dstArrayElement], r13d
  mov rdi, [rel g_dev]
  mov esi, 1
  lea rdx, [rel write_texture]
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkUpdateDescriptorSets

  mov r14, [rsp + 16]
  add r12, pak_texture_size
  inc r13d
  mov [rel texture_count], r13d
  cmp r13d, [rbx + pak_header.texture_count]
  jb .texture
  sfence
  call upload_end
  lea rdi, [rel staging]
  call buffer_destroy
.done:
  return
.corrupt:
  panic "corrupt texture table in pak"
endproc

; Every in-flight copy of the instance data is out of date
proc scene_gpu_changed
  lea rax, [rel g_frames]
  %assign i 0
  %rep FRAMES_IN_FLIGHT
    mov qword [rax + i * frame_ctx_size + frame_ctx.stale], 1
    %assign i i + 1
  %endrep
  return
endproc

; job: (void *mapped_transforms, begin, end, worker)
job_transforms:
  mov rcx, rdx
  mov rdx, rsi
  mov rsi, rdi
  lea rdi, [rel g_scene]
  jmp eng_transforms_stream

; scene_gpu_frame(frame_ctx *, const eng_frame *, float aspect)
; Writes globals and, if needed, instances into this frame's buffer.
proc scene_gpu_frame, 0, rbx, r12, r13
  mov rbx, rdi
  mov rax, [rsi + eng_frame.time]
  vmovq xmm1, rax
  vcvtsd2ss xmm1, xmm1, xmm1
  vmovss [rel g_globals + globals.time], xmm1
  lea rdi, [rel g_camera]
  lea rsi, [rel g_globals + globals.view_proj]
  call eng_camera_matrix
  lea rdi, [rel g_globals + globals.view_proj]
  lea rsi, [rel g_globals + globals.planes]
  call eng_frustum_planes
  mov rax, [rel g_camera + eng_camera.pos]
  mov ecx, [rel g_camera + eng_camera.pos + 8]
  mov [rel g_globals + globals.cam_pos], rax
  mov [rel g_globals + globals.cam_pos + 8], ecx
  mov rax, [rel g_sun]
  mov ecx, [rel g_sun + 8]
  mov [rel g_globals + globals.sun_dir], rax
  mov [rel g_globals + globals.sun_dir + 8], ecx
  mov r12, [rel g_scene + eng_scene.count]
  mov [rel g_globals + globals.instance_count], r12d
  mov rax, [rbx + frame_ctx.data + gpu_buffer.address]
  add rax, FRAME_GLOBALS_SPACE
  mov [rel g_globals + globals.transforms], rax
  imul r13, [rel g_scene + eng_scene.capacity], 48
  add rax, r13
  mov [rel g_globals + globals.mesh_ids], rax

  cmp qword [rbx + frame_ctx.stale], 0
  je .globals
  mov qword [rbx + frame_ctx.stale], 0
  lea rdi, [rel job_transforms]
  mov rsi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rsi, FRAME_GLOBALS_SPACE
  add r13, rsi
  mov rdx, r12
  mov ecx, TRANSFORM_GRAIN
  call eng_parallel_for
  mov rdi, r13
  mov rsi, [rel g_scene + eng_scene.mesh]
  mov rcx, r12
  rep movsd
.globals:
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  lea rsi, [rel g_globals]
  mov ecx, globals_size
  rep movsb
  sfence
  return
endproc

proc scene_gpu_shutdown, 0, rbx, r12
  lea rbx, [rel textures]
  mov r12d, [rel texture_count]
.texture:
  test r12d, r12d
  jz .textures_done
  mov rdi, rbx
  call image_destroy
  add rbx, gpu_image_size
  dec r12d
  jmp .texture
.textures_done:
  lea rdi, [rel g_scene_buffer]
  call buffer_destroy
  lea rbx, [rel g_frames]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  lea rdi, [rbx + frame_ctx.data]
  call buffer_destroy
  add rbx, frame_ctx_size
  dec r12d
  jnz .frame
  mov rdi, [rel g_dev]
  mov rsi, [rel pool]
  xor edx, edx
  vkcall vkDestroyDescriptorPool
  mov rdi, [rel g_dev]
  mov rsi, [rel g_set_layout]
  xor edx, edx
  vkcall vkDestroyDescriptorSetLayout
  mov rdi, [rel g_dev]
  mov rsi, [rel sampler]
  xor edx, edx
  vkcall vkDestroySampler
  return
endproc
