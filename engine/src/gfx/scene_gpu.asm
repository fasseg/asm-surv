; GPU side of the scene: geometry, textures, bindless set and per-frame instance data.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "pak.inc"

%define MAX_MIPS         16
%define TRANSFORM_GRAIN  1024          ; objects per job, keeps chunks 32-byte aligned
%define STAGING_SIZE     (64 << 20)    ; textures pass through a buffer of this size, or of the largest one's
%define WHOLE_SIZE       512           ; no texture is cut down below this
%define MAX_SKIP         2
%define STAGING_PARTS    3             ; it is filled in turns: the cores copy one while the GPU takes the others
%define COPY_SHIFT       20            ; a copy job moves this much: 1 MiB
%define MAX_MESHES       (1 << 22)     ; keeps draw slots and their tables far inside 32 bits
%define MADV_WILLNEED    3
%define MADV_DONTNEED    4

struc tex_plan                         ; what one texture takes from the file. The first three are a copy segment
  .dst      resq 1                     ; in the staging buffer
  .src      resq 1                     ; in the mapped file
  .size     resq 1
  .first    resd 1                     ; mip level of the file that becomes level 0
  .pad      resd 1
endstruc
struc copy_ctx
  .list     resq 1                     ; segments of tex_plan_size bytes
  .count    resq 1
  .bytes    resq 1                     ; in all of them
endstruc
struc portion                          ; textures that travel together
  .first    resq 1
  .end      resq 1
  .bytes    resq 1
  .part     resq 1                     ; of the staging buffer, and the slot that submits it
endstruc
struc up_slot
  .pool     resq 1
  .cmd      resq 1
  .fence    resq 1
  .pending  resq 1                     ; submitted and not waited for
endstruc

extern lighting_frame, g_lights, g_light_count, g_text, g_overlay
extern fx_prepare
extern g_camera, g_sun, cmd_create, upload_begin, upload_end, g_scene_arena, g_debug, pak_advise, gfx_idle, log_u64
extern skin_reset, g_dyn_state

section .bss
alignb 32
global g_globals, g_scene_buffer, g_index_offset, g_set, g_set_layout
global g_cull_buffer, g_commands_offset, g_template_offset, g_bin_count, g_opaque_bins, g_bin_stride
g_globals:       resb globals_size     ; CPU copy, uploaded every frame
alignb 8
g_scene_buffer:  resb gpu_buffer_size  ; vertices, indices, meshes, materials
staging:         resb gpu_buffer_size
g_index_offset:  resq 1
g_cull_buffer:   resb gpu_buffer_size  ; GPU-written: visibility, draw commands, remap
g_commands_offset: resq 1              ; in g_cull_buffer
g_template_offset: resq 1              ; blank draw commands in the per-frame buffer
lights_offset:   resq 1                ; in the per-frame buffer
text_offset:     resq 1
cluster_buffer:  resb gpu_buffer_size  ; GPU-written light lists
global g_mesh_table, g_mesh_table_gpu, g_dyn_vertex, g_dyn_vertex_end, g_dyn_mesh_end, g_dyn_bin, g_dyn_bin_end
g_mesh_table:
meshes:          resq 1                ; CPU copy of the mesh table
g_mesh_table_gpu: resq 1               ; mapped
g_dyn_vertex:    resd 1                ; DYN_VERTICES for skinned copies from here, see skin.asm
g_dyn_vertex_end: resd 1
g_dyn_mesh_end:  resd 1
g_dyn_bin:       resd 2                ; draw slots no copy has had yet: opaque, cut-out. Nothing is drawn from there on
g_dyn_bin_end:   resd 2
static_meshes:   resd 1                ; the pak's. Ids from here on are skinned copies
alignb 8
counts:          resq 1                ; u32 instances per mesh
g_bin_count:     resd 1                ; meshes * LODS
g_opaque_bins:   resd 1                ; these come first
g_bin_stride:    resd 1                ; commands a phase takes: its bins, then one bit each for those with instances
alignb 8
textures:        resb MAX_TEXTURES * gpu_image_size
texture_count:   resd 1
alignb 8
sampler:         resq 1
g_set_layout:    resq 1
pool:            resq 1
g_set:           resq 1
regions:         resb MAX_MIPS * VkBufferImageCopy_sizeof
plan:            resb MAX_TEXTURES * tex_plan_size
; Texture upload, see load_textures
up_pak:          resq 1                ; pak_header
up_size:         resq 1                ; of the file
up_whole:        resq 1                ; eng_texture_whole_fn or 0
up_skip:         resd 1                ; mips left out by this load
tex_skip:        resd 1                ; as asked for
whole:           resb MAX_TEXTURES     ; not 0: the texture stays as it is
up_part:         resq 1                ; bytes in each part of the staging buffer
up_parts:        resq 1
up_asked:        resq 1                ; textures the disk was asked for
up_ahead:        resq 1                ; bytes of them beyond the portions copied
up_now:          resb portion_size
up_next:         resb portion_size
up_copy:         resb copy_ctx_size
up_slots:        resb STAGING_PARTS * up_slot_size

section .rodata
align 4
f_half:          dd 0.5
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
  vkf stageFlags, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT
  vkf pImmutableSamplers, sampler
endvk
vkstruct binding_textures, VkDescriptorSetLayoutBinding
  vkf binding, 1
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, MAX_TEXTURES
  vkf stageFlags, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT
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
  vkf dstStageMask, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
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
vkstruct fence_ci, VkFenceCreateInfo, VK_STRUCTURE_TYPE_FENCE_CREATE_INFO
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

; copy_from n, dst offset, header offset field, bytes: one entry of the copy list at [rsp + 16]
%macro copy_from 4
  mov rax, [rel g_scene_buffer + gpu_buffer.mapped]
  add rax, %2
  mov [rsp + 16 + %1 * tex_plan_size + tex_plan.dst], rax
  mov rax, [rbx + pak_header.%3]
  add rax, rbx
  mov [rsp + 16 + %1 * tex_plan_size + tex_plan.src], rax
  mov [rsp + 16 + %1 * tex_plan_size + tex_plan.size], %4
%endmacro

; job: (const copy_ctx *, begin, end, worker). The segments laid end to end are cut into blocks
; of 1 MiB, this copies blocks [begin, end).
proc copy_job, 0, rbx, r12
  shl rsi, COPY_SHIFT
  shl rdx, COPY_SHIFT
  mov rax, [rdi + copy_ctx.bytes]
  cmp rdx, rax
  cmova rdx, rax
  mov rbx, rsi                         ; from
  mov r12, rdx                         ; to
  mov r8, [rdi + copy_ctx.list]
  mov r9, [rdi + copy_ctx.count]
  xor r10d, r10d                       ; where this segment starts
.segment:
  test r9, r9
  jz .done
  cmp r10, r12
  jae .done
  mov r11, [r8 + tex_plan.size]
  add r11, r10                         ; where it ends
  cmp r11, rbx
  jbe .next
  mov rcx, r11
  cmp rcx, r12
  cmova rcx, r12
  mov rax, r10
  cmp rax, rbx
  cmovb rax, rbx
  sub rcx, rax                         ; bytes of it in range
  sub rax, r10                         ; from this offset
  mov rdi, [r8 + tex_plan.dst]
  add rdi, rax
  mov rsi, [r8 + tex_plan.src]
  add rsi, rax
  rep movsb
.next:
  mov r10, r11
  add r8, tex_plan_size
  dec r9
  jmp .segment
.done:
  sfence                               ; the target is write-combining memory
  return
endproc

; copy_segments(const tex_plan *list, u64 count): all of them, on every core
proc copy_segments, copy_ctx_size
  mov [rsp + copy_ctx.list], rdi
  mov [rsp + copy_ctx.count], rsi
  xor edx, edx
.sum:
  test rsi, rsi
  jz .summed
  add rdx, [rdi + tex_plan.size]
  add rdi, tex_plan_size
  dec rsi
  jmp .sum
.summed:
  mov [rsp + copy_ctx.bytes], rdx
  add rdx, (1 << COPY_SHIFT) - 1
  shr rdx, COPY_SHIFT
  lea rdi, [rel copy_job]
  mov rsi, rsp
  mov ecx, 1
  call eng_parallel_for
  return
endproc

; scene_gpu_load(const pak_header *, u64 file_size). The pak has passed pak_valid.
proc scene_gpu_load, 16 + 2 * tex_plan_size, rbx, r12, r13, r14, r15
  mov rbx, rdi
  mov [rsp], rsi
  ; A draw's vertex offset is a signed 32-bit number
  mov eax, [rbx + pak_header.vertex_count]
  add rax, DYN_VERTICES
  cmp rax, 0x7fffffff
  ja .too_large
  cmp dword [rbx + pak_header.mesh_count], MAX_MESHES
  ja .too_large
  xor r12d, r12d                       ; vertices sit at 0
  mov eax, [rbx + pak_header.vertex_count]
  mov [rel g_dyn_vertex], eax
  xor ecx, ecx
  mov edx, DYN_VERTICES
  test dword [rel g_flags], ENG_FX
  cmovnz ecx, edx
  add eax, ecx
  mov [rel g_dyn_vertex_end], eax
  shl rax, 5
  place r13
  mov eax, [rbx + pak_header.index_count]
  shl rax, 2
  place r13                            ; indices
  mov eax, [rbx + pak_header.mesh_count]
  add eax, DYN_MESHES
  imul rax, rax, pak_mesh_size
  place r14                            ; meshes
  mov eax, [rbx + pak_header.material_count]
  shl rax, 6
  place r15                            ; materials
  lea rdi, [rel g_scene_buffer]
  mov rsi, r12
  mov dword [rel g_mem_kind], MEM_MESHES
  call buffer_create

  mov ecx, [rbx + pak_header.vertex_count]
  shl rcx, 5
  copy_from 0, 0, vertices_off, rcx
  mov ecx, [rbx + pak_header.index_count]
  shl rcx, 2
  copy_from 1, r13, indices_off, rcx
  lea rdi, [rsp + 16]
  mov esi, 2
  call copy_segments
  mov rdi, rbx
  call assign_bins
  mov ecx, [rbx + pak_header.mesh_count]
  imul rcx, rcx, pak_mesh_size
  mov rdi, [rel g_scene_buffer + gpu_buffer.mapped]
  add rdi, r14
  mov [rel g_mesh_table_gpu], rdi
  mov rsi, [rel meshes]
  rep movsb
  mov ecx, [rbx + pak_header.material_count]
  shl rcx, 6
  mov rdi, [rel g_scene_buffer + gpu_buffer.mapped]
  add rdi, r15
  mov rsi, [rbx + pak_header.materials_off]
  add rsi, rbx
  rep movsb
  sfence

  mov [rel g_index_offset], r13
  mov rax, [rel g_scene_buffer + gpu_buffer.address]
  mov [rel g_globals + globals.vertices], rax
  add r14, rax
  mov [rel g_globals + globals.meshes], r14
  add r15, rax
  mov [rel g_globals + globals.materials], r15

  mov rdi, rbx
  mov rsi, [rsp]
  call load_textures

  ; Shared GPU-only data. The remap needs room for every instance in each LOD, per phase.
  mov r12, [rel g_scene + eng_scene.capacity]
  mov ecx, [rel g_bin_count]
  mov [rel g_globals + globals.bin_count], ecx
  ; Behind a phase's commands: 64 bits for each 64 of them and two numbers for each 1024, in whole commands
  mov eax, [rel g_opaque_bins]
  mov [rel g_globals + globals.opaque_bins], eax
  lea eax, [rcx + 63]
  shr eax, 6
  lea edx, [rcx + 1023]
  shr edx, 10
  add eax, edx
  lea eax, [rax * 8 + COMMAND_SIZE - 1]
  xor edx, edx
  mov esi, COMMAND_SIZE
  div esi
  add ecx, eax
  mov [rel g_bin_stride], ecx
  mov [rel g_globals + globals.bin_stride], ecx
  lea rsi, [r12 * 4]                   ; visibility, capacity is a multiple of 16
  mov [rel g_commands_offset], rsi
  imul r13, rcx, 2 * PHASES * COMMAND_SIZE   ; as culled, then those with instances gathered
  lea r13, [rsi + r13 + 63]
  and r13, -64                         ; remap offset
  imul rsi, r12, LODS * 4 * PHASES
  add rsi, r13
  lea rdi, [rel g_cull_buffer]
  call buffer_create
  mov rax, [rel g_cull_buffer + gpu_buffer.address]
  mov [rel g_globals + globals.visible], rax
  add r13, rax
  mov [rel g_globals + globals.remap], r13
  add rax, [rel g_commands_offset]
  mov [rel g_globals + globals.commands], rax
  lea eax, [r12 * LODS]
  mov [rel g_globals + globals.remap_stride], eax
  mov rdi, [rel g_cull_buffer + gpu_buffer.mapped]
  mov rcx, r12
  xor eax, eax
  rep stosd                            ; nothing was visible last frame

  ; Per-frame data: globals, transforms, mesh ids, blank draw commands, lights, text
  imul r13, r12, 48 + 4 + 4            ; tints last
  add r13, FRAME_GLOBALS_SPACE
  mov [rel g_template_offset], r13
  mov eax, [rel g_bin_stride]
  imul rax, rax, COMMAND_SIZE
  lea r13, [r13 + rax + 63]
  and r13, -64
  mov [rel lights_offset], r13
  add r13, MAX_LIGHTS * eng_light_size
  mov [rel text_offset], r13
  add r13, TEXT_COLS * TEXT_ROWS * 4
  lea rdi, [rel cluster_buffer]
  mov esi, CLUSTER_COUNT * CLUSTER_STRIDE * 4
  call buffer_create
  mov rax, [rel cluster_buffer + gpu_buffer.address]
  mov [rel g_globals + globals.clusters], rax
  lea rbx, [rel g_frames]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  lea rdi, [rbx + frame_ctx.data]
  mov rsi, r13
  call buffer_create
  mov qword [rbx + frame_ctx.stale], STALE_MOVED | STALE_MESHES
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rdi, [rel g_template_offset]
  mov ecx, [rel g_bin_stride]
  imul rcx, rcx, COMMAND_SIZE
  xor eax, eax
  rep stosb                            ; slots without a mesh stay blank
  add rbx, frame_ctx_size
  dec r12d
  jnz .frame
  test dword [rel g_flags], ENG_FX
  jz .done
  call skin_reset
.done:
  return
.too_large:
  panic "pak has more vertices or meshes than draws can address"
endproc

; check_tables(const pak_header *)
; Nothing the GPU follows may point outside the file's tables: LODs, indices, textures.
proc check_tables, 0, rbx
  mov rdx, [rdi + pak_header.meshes_off]
  add rdx, rdi
  mov r8d, [rdi + pak_header.mesh_count]
.mesh:
  mov eax, [rdx + pak_mesh.lod_count]
  dec eax
  cmp eax, LODS
  jae .bad_mesh
  mov r11d, [rdi + pak_header.vertex_count]
  mov eax, [rdx + pak_mesh.vertex_offset]
  sub r11, rax                         ; vertices left for this mesh
  jbe .bad_mesh
  xor r9d, r9d
.lod:
  mov ecx, r9d
  shl ecx, 4
  mov esi, [rdx + pak_mesh.lods + rcx + pak_lod.first_index]
  mov ecx, [rdx + pak_mesh.lods + rcx + pak_lod.index_count]
  lea rax, [rsi + rcx]
  mov ebx, [rdi + pak_header.index_count]
  cmp rax, rbx
  ja .bad_mesh
  shl rsi, 2
  add rsi, rdi
  add rsi, [rdi + pak_header.indices_off]
  vpxor xmm0, xmm0, xmm0               ; largest index so far
.eight:
  cmp ecx, 8
  jb .rest
  vpmaxud ymm0, ymm0, [rsi]
  add rsi, 32
  sub ecx, 8
  jmp .eight
.rest:
  vextracti128 xmm1, ymm0, 1
  vpmaxud xmm0, xmm0, xmm1
.one:
  test ecx, ecx
  jz .reduce
  vmovd xmm1, [rsi]
  vpmaxud xmm0, xmm0, xmm1
  add rsi, 4
  dec ecx
  jmp .one
.reduce:
  vpshufd xmm1, xmm0, 0x4e
  vpmaxud xmm0, xmm0, xmm1
  vpshufd xmm1, xmm0, 0xb1
  vpmaxud xmm0, xmm0, xmm1
  vmovd eax, xmm0
  cmp rax, r11
  jae .bad_mesh
  inc r9d
  cmp r9d, LODS
  jb .lod
  add rdx, pak_mesh_size
  dec r8d
  jnz .mesh
  vzeroupper

  mov rdx, [rdi + pak_header.materials_off]
  add rdx, rdi
  mov r8d, [rdi + pak_header.material_count]
  mov ecx, [rdi + pak_header.texture_count]
.material:
  %assign i 0
  %rep 4
    mov eax, [rdx + PAK_MATERIAL_TEXTURES + i * 4]
    cmp eax, NO_TEXTURE
    je .texture_ok_%[i]
    cmp eax, ecx
    jae .bad_material
  .texture_ok_%[i]:
    %assign i i + 1
  %endrep
  add rdx, PAK_MATERIAL_SIZE
  dec r8d
  jnz .material
  return
.bad_mesh:
  panic "corrupt mesh table in pak"
.bad_material:
  panic "corrupt material table in pak"
endproc

; assign_bins(const pak_header *)
; Copies the mesh table and gives each mesh LODS consecutive draw slots. Plain opaque
; meshes come first so each material class is one contiguous indirect draw.
proc assign_bins, 8, rbx, r12, r13
  mov rbx, rdi
  call check_tables
  mov r12d, [rbx + pak_header.mesh_count]
  lea rdi, [rel g_scene_arena]
  lea rsi, [r12 + DYN_MESHES]
  imul rsi, rsi, pak_mesh_size
  mov edx, 64
  call eng_arena_alloc
  mov [rel meshes], rax
  mov r13, rax
  mov rdi, rax
  mov rsi, [rbx + pak_header.meshes_off]
  add rsi, rbx
  imul rcx, r12, pak_mesh_size
  rep movsb
  lea rdi, [rel g_scene_arena]
  lea rsi, [r12 * 4 + DYN_MESHES * 4]
  mov edx, 64
  call eng_arena_alloc
  mov [rel counts], rax

  mov r8, [rbx + pak_header.materials_off]
  add r8, rbx
  xor edx, edx                         ; next bin
  xor r9d, r9d                         ; class: 0 opaque, 1 the rest
.class:
  mov rdi, r13
  mov ecx, r12d
.mesh:
  mov eax, [rdi + pak_mesh.material]
  cmp eax, [rbx + pak_header.material_count]
  jae .corrupt
  shl rax, 6
  xor r10d, r10d
  test dword [r8 + rax + PAK_MATERIAL_FLAGS], 3
  setne r10b
  cmp r10d, r9d
  jne .next
  mov [rdi + pak_mesh.first_bin], edx
  add edx, LODS
.next:
  add rdi, pak_mesh_size
  dec ecx
  jnz .mesh
  ; Slots for skinned copies at the end of each class
  lea rdi, [rel g_dyn_bin]
  mov [rdi + r9 * 4], edx
  test dword [rel g_flags], ENG_FX
  jz .no_dynamic
  mov eax, DYN_MESHES * LODS
  mov ecx, DYN_MASKED * LODS
  test r9d, r9d
  cmovnz eax, ecx
  add edx, eax
  mov [rdi + r9 * 4 + 8], edx
.no_dynamic:
  test r9d, r9d
  jnz .done
  mov [rel g_opaque_bins], edx
  inc r9d
  jmp .class
.done:
  mov [rel g_bin_count], edx
  mov [rel static_meshes], r12d
  lea eax, [r12 + DYN_MESHES]
  test dword [rel g_flags], ENG_FX
  cmovz eax, r12d
  mov [rel g_dyn_mesh_end], eax
  return
.corrupt:
  panic "corrupt mesh table in pak"
endproc

; write_commands(void *mapped_template)
; Counts instances per mesh and lays out the remap ranges. instanceCount starts at 0.
; Skinned copies that are gone are left out, their draw slots may be another's. Those not posed yet get
; no indices: where their vertices will be is still what somebody else left.
proc write_commands, 0, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, [rel counts]
  mov r13d, [rel g_scene + eng_scene.mesh_count]
  mov rdi, r12
  mov ecx, r13d
  xor eax, eax
  rep stosd
  mov rsi, [rel g_scene + eng_scene.mesh]
  mov rcx, [rel g_scene + eng_scene.count]
  lea rsi, [rsi + rcx * 4]
  neg rcx
  jz .counted
.count:
  mov eax, [rsi + rcx * 4]
  cmp eax, r13d
  jae .no_mesh
  inc dword [r12 + rax * 4]
.next_instance:
  inc rcx
  jnz .count
.counted:
  mov rsi, [rel meshes]
  xor ecx, ecx                         ; mesh
  xor r8d, r8d                         ; remap cursor
  mov r14d, [rel static_meshes]
  lea rdx, [rel g_dyn_state]
.mesh:
  mov r9d, [r12 + rcx * 4]
  mov r10d, -1                         ; keeps the index counts
  mov eax, ecx
  sub eax, r14d
  jb .drawn
  movzx eax, byte [rdx + rax]
  cmp eax, COPY_POSED
  je .drawn
  cmp eax, COPY_NEW
  jne .gone
  xor r10d, r10d
.drawn:
  mov eax, [rsi + pak_mesh.first_bin]
  imul rdi, rax, COMMAND_SIZE
  add rdi, rbx
  %assign lod 0
  %rep LODS
    mov eax, [rsi + pak_mesh.lods + lod * pak_lod_size + pak_lod.index_count]
    and eax, r10d
    mov [rdi + VkDrawIndexedIndirectCommand.indexCount], eax
    mov dword [rdi + VkDrawIndexedIndirectCommand.instanceCount], 0
    mov eax, [rsi + pak_mesh.lods + lod * pak_lod_size + pak_lod.first_index]
    mov [rdi + VkDrawIndexedIndirectCommand.firstIndex], eax
    mov eax, [rsi + pak_mesh.vertex_offset]
    mov [rdi + VkDrawIndexedIndirectCommand.vertexOffset], eax
    mov [rdi + VkDrawIndexedIndirectCommand.firstInstance], r8d
    add r8d, r9d
    add rdi, COMMAND_SIZE
    %assign lod lod + 1
  %endrep
.next_mesh:
  add rsi, pak_mesh_size
  inc ecx
  cmp ecx, r13d
  jb .mesh
  return
.gone:
  test r9d, r9d
  jz .next_mesh
  panic "instance refers to a skinned mesh that was destroyed"
.no_mesh:
  cmp eax, ENG_NO_MESH
  je .next_instance
  panic "instance refers to a mesh that does not exist"
endproc

; level_of: r12 = pak_texture, ecx = level of the file -> eax = width, r9d = height, r10 = bytes of its 4x4 blocks
level_of:
  mov eax, [r12 + pak_texture.width]
  shr eax, cl
  mov r10d, 1
  test eax, eax                        ; shr by 0 leaves flags alone
  cmovz eax, r10d
  mov r9d, [r12 + pak_texture.height]
  shr r9d, cl
  test r9d, r9d
  cmovz r9d, r10d
  lea r10d, [rax + 3]
  shr r10d, 2
  lea edx, [r9 + 3]
  shr edx, 2
  imul r10, rdx
  shl r10, 4
  ret

; slot_wait(up_slot *): until the GPU is done with what the slot submitted
proc slot_wait, 0, rbx
  mov rbx, rdi
  cmp qword [rbx + up_slot.pending], 0
  je .done
  mov rdi, [rel g_dev]
  mov esi, 1
  lea rdx, [rbx + up_slot.fence]
  mov ecx, 1
  mov r8, -1
  vkcall vkWaitForFences
  vkcheck "vkWaitForFences"
  mov rdi, [rel g_dev]
  mov esi, 1
  lea rdx, [rbx + up_slot.fence]
  vkcall vkResetFences
  vkcheck "vkResetFences"
  mov qword [rbx + up_slot.pending], 0
.done:
  return
endproc

; portion_plan(portion *out, u64 first, u64 part): as many textures as fit into the part, at least one.
; Waits until the part is free, and has the disk read this portion and one more.
proc portion_plan, 0, rbx, r12, r13, r14
  mov rbx, rdi
  mov [rbx + portion.first], rsi
  mov [rbx + portion.part], rdx
  mov r12, rsi
  imul rdi, rdx, up_slot_size
  lea rax, [rel up_slots]
  add rdi, rax
  call slot_wait
  imul r13, r12, tex_plan_size
  lea rax, [rel plan]
  add r13, rax
  mov r8, [rbx + portion.part]
  imul r8, [rel up_part]
  add r8, [rel staging + gpu_buffer.mapped]
  xor r14d, r14d                       ; bytes so far
  mov rcx, [rel up_pak]
  mov ecx, [rcx + pak_header.texture_count]
.fit:
  mov rax, [r13 + tex_plan.size]
  add rax, r14
  cmp rax, [rel up_part]
  ja .fitted
  lea rdx, [r8 + r14]
  mov [r13 + tex_plan.dst], rdx
  mov r14, rax
  add r13, tex_plan_size
  inc r12
  cmp r12, rcx
  jb .fit
.fitted:
  mov [rbx + portion.end], r12
  mov [rbx + portion.bytes], r14
.ahead:
  mov r12, [rel up_asked]
  mov rax, [rel up_pak]
  mov eax, [rax + pak_header.texture_count]
  cmp r12, rax
  jae .asked
  cmp r12, [rbx + portion.end]
  jb .ask
  mov rax, [rel up_part]
  add rax, r14
  cmp [rel up_ahead], rax
  jae .asked
.ask:
  imul rax, r12, tex_plan_size
  lea rcx, [rel plan]
  mov rdi, [rcx + rax + tex_plan.src]
  mov rsi, [rcx + rax + tex_plan.size]
  add [rel up_ahead], rsi
  mov edx, MADV_WILLNEED
  call pak_advise
  inc qword [rel up_asked]
  jmp .ahead
.asked:
  sub [rel up_ahead], r14
  return
endproc

; portion_drop(const portion *): copied, so its pages of the file need not stay in memory
proc portion_drop, 0, rbx, r12
  mov r12, [rdi + portion.end]
  sub r12, [rdi + portion.first]
  imul rbx, [rdi + portion.first], tex_plan_size
  lea rax, [rel plan]
  add rbx, rax
.texture:
  mov rdi, [rbx + tex_plan.src]
  mov rsi, [rbx + tex_plan.size]
  mov edx, MADV_DONTNEED
  call pak_advise
  add rbx, tex_plan_size
  dec r12
  jnz .texture
  return
endproc

; portion_ctx(const portion *) -> rax = up_copy, set to the portion's textures
portion_ctx:
  lea rax, [rel up_copy]
  imul rcx, [rdi + portion.first], tex_plan_size
  lea rdx, [rel plan]
  add rcx, rdx
  mov [rax + copy_ctx.list], rcx
  mov rcx, [rdi + portion.end]
  sub rcx, [rdi + portion.first]
  mov [rax + copy_ctx.count], rcx
  mov rcx, [rdi + portion.bytes]
  mov [rax + copy_ctx.bytes], rcx
  ret

; portion_submit(const portion *): creates the images and has the GPU fill them from the staging buffer
proc portion_submit, 8, rbx, r12, r13, r14, r15
  mov [rsp], rdi
  imul rbx, [rdi + portion.part], up_slot_size
  lea rax, [rel up_slots]
  add rbx, rax
  mov rdi, [rbx + up_slot.pool]
  mov rsi, [rbx + up_slot.cmd]
  call upload_begin
  mov rax, [rsp]
  mov r13, [rax + portion.first]       ; texture index
.texture:
  imul r14, r13, tex_plan_size
  lea rax, [rel plan]
  add r14, rax
  mov r12, r13
  shl r12, 5                           ; pak_texture_size
  mov rax, [rel up_pak]
  add r12, [rax + pak_header.textures_off]
  add r12, rax
  imul r15, r13, gpu_image_size
  lea rax, [rel textures]
  add r15, rax
  mov ecx, [r14 + tex_plan.first]
  call level_of
  mov rdi, r15
  mov esi, [r12 + pak_texture.format]
  mov edx, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
  mov ecx, eax
  mov r8d, r9d
  mov r9d, [r12 + pak_texture.mip_count]
  sub r9d, [r14 + tex_plan.first]
  mov dword [rel g_mem_kind], MEM_TEXTURES
  call image_create

  ; One region per level
  lea rdi, [rel regions]
  mov r8, [r14 + tex_plan.dst]
  sub r8, [rel staging + gpu_buffer.mapped]
  mov ecx, [r14 + tex_plan.first]
  xor esi, esi                         ; level of the image
.mip:
  call level_of
  mov [rdi + VkBufferImageCopy.bufferOffset], r8
  mov qword [rdi + VkBufferImageCopy.bufferRowLength], 0
  mov dword [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.aspectMask], VK_IMAGE_ASPECT_COLOR_BIT
  mov [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.mipLevel], esi
  mov dword [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.baseArrayLayer], 0
  mov dword [rdi + VkBufferImageCopy.imageSubresource + VkImageSubresourceLayers.layerCount], 1
  mov qword [rdi + VkBufferImageCopy.imageOffset], 0
  mov dword [rdi + VkBufferImageCopy.imageOffset + 8], 0
  mov [rdi + VkBufferImageCopy.imageExtent], eax
  mov [rdi + VkBufferImageCopy.imageExtent + 4], r9d
  mov dword [rdi + VkBufferImageCopy.imageExtent + 8], 1
  add r8, r10
  add rdi, VkBufferImageCopy_sizeof
  inc esi
  inc ecx
  cmp ecx, [r12 + pak_texture.mip_count]
  jb .mip
  mov r12d, esi                        ; levels

  mov rax, [r15 + gpu_image.image]
  mov [rel to_copy + VkImageMemoryBarrier2.image], rax
  mov [rel to_sample + VkImageMemoryBarrier2.image], rax
  mov rdi, [rbx + up_slot.cmd]
  lea rsi, [rel dep_copy]
  vkcall vkCmdPipelineBarrier2
  mov rdi, [rbx + up_slot.cmd]
  mov rsi, [rel staging + gpu_buffer.buffer]
  mov rdx, [r15 + gpu_image.image]
  mov ecx, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
  mov r8d, r12d
  lea r9, [rel regions]
  vkcall vkCmdCopyBufferToImage
  mov rdi, [rbx + up_slot.cmd]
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

  inc r13
  mov [rel texture_count], r13d
  mov rax, [rsp]
  cmp r13, [rax + portion.end]
  jb .texture
  mov rdi, [rbx + up_slot.cmd]
  mov rsi, [rbx + up_slot.fence]
  call upload_end
  mov qword [rbx + up_slot.pending], 1
  return
endproc

; job: (copy_ctx *up_copy, begin, end, worker). Item 0 submits the current portion, the others
; are the copy blocks of the next one, so the cores copy while one of them talks to the driver.
proc upload_job, 0, rbx, r12, r13
  mov rbx, rdi
  mov r12, rsi
  mov r13, rdx
  test r12, r12
  jnz .copy
  lea rdi, [rel up_now]
  call portion_submit
  inc r12
  cmp r12, r13
  jae .done
.copy:
  mov rdi, rbx
  lea rsi, [r12 - 1]
  lea rdx, [r13 - 1]
  call copy_job
.done:
  return
endproc

; load_textures(const pak_header *, u64 file_size)
; Checks the whole table against the file first. Then the textures go through a staging buffer of
; bounded size, a part of it at a time: while the GPU works on one part and the driver takes the
; next, the cores copy the one after, and the disk reads further ahead.
proc load_textures, 8, rbx, r12, r13, r14, r15
  mov rbx, rdi
  mov [rsp], rsi
  mov [rel up_pak], rbx
  mov [rel up_size], rsi
  mov ecx, [rbx + pak_header.texture_count]
  test ecx, ecx
  jz .done
  cmp ecx, MAX_TEXTURES
  ja .corrupt
  mov r12, [rbx + pak_header.textures_off]
  add r12, rbx                         ; current pak_texture
  xor r8d, r8d                         ; index
.check:
  mov ecx, [r12 + pak_texture.width]
  mov edx, [r12 + pak_texture.height]
  mov r9d, [r12 + pak_texture.mip_count]
  lea eax, [r9 - 1]
  cmp eax, MAX_MIPS
  jae .corrupt
  lea eax, [rcx - 1]
  cmp eax, MAX_TEXTURE_SIZE
  jae .corrupt
  lea eax, [rdx - 1]
  cmp eax, MAX_TEXTURE_SIZE
  jae .corrupt
  mov eax, ecx
  or eax, edx
  bsr eax, eax                         ; same top bit as the larger side
  inc eax
  cmp r9d, eax
  ja .corrupt                          ; more mips than the size allows
  mov esi, [r12 + pak_texture.format]
  cmp esi, VK_FORMAT_BC7_SRGB_BLOCK
  je .format_ok
  cmp esi, VK_FORMAT_BC7_UNORM_BLOCK
  je .format_ok
  cmp esi, VK_FORMAT_BC5_UNORM_BLOCK
  jne .corrupt
.format_ok:
  mov rdi, [r12 + pak_texture.data_off]
  mov rax, rdi
  add rax, [r12 + pak_texture.data_size]
  jc .corrupt
  cmp rax, [rsp]
  ja .corrupt
  ; The levels must add up to exactly the data
  xor esi, esi
  xor ecx, ecx
.sum:
  call level_of
  add rsi, r10
  inc ecx
  cmp ecx, [r12 + pak_texture.mip_count]
  jb .sum
  cmp rsi, [r12 + pak_texture.data_size]
  jne .corrupt
  add r12, pak_texture_size
  inc r8d
  cmp r8d, [rbx + pak_header.texture_count]
  jb .check

  ; The application says which textures must stay whole
  lea rdi, [rel whole]
  mov ecx, MAX_TEXTURES
  xor eax, eax
  rep stosb
  mov eax, [rel tex_skip]
  mov [rel up_skip], eax
  mov rax, [rel up_whole]
  test rax, rax
  jz .plan
  xor edi, edi
  xor esi, esi
  cmp dword [rbx + pak_header.version], 2
  jb .ask
  mov rsi, [rbx + pak_header.extra_size]
  test rsi, rsi
  jz .ask
  mov rdi, [rbx + pak_header.extra_off]
  add rdi, rbx
.ask:
  lea rdx, [rel whole]
  mov ecx, [rbx + pak_header.texture_count]
  call rax

  ; What of each texture is loaded: from the first level that up_skip leaves
.plan:
  mov r12, [rbx + pak_header.textures_off]
  add r12, rbx
  lea r15, [rel plan]
  xor r13d, r13d                       ; largest texture
  xor r14d, r14d                       ; all of them
  xor r8d, r8d
.each:
  xor esi, esi                         ; first level kept
  lea rax, [rel whole]
  cmp byte [rax + r8], 0
  jne .first
  mov eax, [r12 + pak_texture.width]
  mov edx, [r12 + pak_texture.height]
  cmp eax, edx
  cmovb eax, edx                       ; the longer side
  mov esi, [rel up_skip]
.less:
  test esi, esi
  jz .first
  mov ecx, esi
  mov edx, eax
  shr edx, cl
  cmp edx, WHOLE_SIZE
  jb .back
  cmp esi, [r12 + pak_texture.mip_count]
  jb .first
.back:
  dec esi
  jmp .less
.first:
  mov [r15 + tex_plan.first], esi
  mov rdi, [r12 + pak_texture.data_off]
  add rdi, rbx
  xor r11d, r11d                       ; bytes kept
  xor ecx, ecx
.level:
  call level_of
  cmp ecx, esi
  jae .kept
  add rdi, r10
  xor r10d, r10d
.kept:
  add r11, r10
  inc ecx
  cmp ecx, [r12 + pak_texture.mip_count]
  jb .level
  mov [r15 + tex_plan.src], rdi
  mov [r15 + tex_plan.size], r11
  cmp r11, r13
  cmova r13, r11
  add r14, r11
  add r12, pak_texture_size
  add r15, tex_plan_size
  inc r8d
  cmp r8d, [rbx + pak_header.texture_count]
  jb .each

  ; A budget too small for them is met with smaller textures, as far as that goes
  cmp dword [rel up_skip], MAX_SKIP
  jae .fits
  call mem_budget
  test rax, rax
  jz .fits
  sub rax, rdx
  jb .tight
  mov ecx, STAGING_SIZE                ; the staging buffer wants room too, at most this much
  cmp r13, rcx
  cmova rcx, r13
  cmp r14, STAGING_SIZE / STAGING_PARTS
  cmovbe rcx, r14
  add rcx, r14
  cmp rcx, rax
  jbe .fits
.tight:
  inc dword [rel up_skip]
  log "engine: textures of "
  mov rdi, r14
  shr rdi, 20
  call log_u64
  log " MiB are more than the GPU's memory budget leaves, loading smaller ones", 10
  jmp .plan
.fits:

  ; Three parts while that stays near the intended size, fewer for huge textures, one for small scenes
  mov ecx, STAGING_PARTS
.parts:
  mov eax, STAGING_SIZE
  xor edx, edx
  div ecx
  and eax, -64                         ; copies start on whole blocks of texels
  cmp rax, r13
  jae .parted                          ; the largest fits
  mov rax, r13
  mov rdx, r13
  imul rdx, rcx
  cmp rdx, STAGING_SIZE + STAGING_SIZE / 8
  jbe .parted
  dec ecx
  jnz .parts
  inc ecx
.parted:
  cmp r14, rax
  ja .sized
  mov rax, r14
  mov ecx, 1
.sized:
  mov [rel up_part], rax
  mov [rel up_parts], rcx
  mov rsi, rax
  imul rsi, rcx
  lea rdi, [rel staging]
  call buffer_create
  xor r12d, r12d
  lea r13, [rel up_slots]
.slot:
  lea rdi, [r13 + up_slot.pool]
  lea rsi, [r13 + up_slot.cmd]
  call cmd_create
  mov rdi, [rel g_dev]
  lea rsi, [rel fence_ci]
  xor edx, edx
  lea rcx, [r13 + up_slot.fence]
  vkcall vkCreateFence
  vkcheck "vkCreateFence"
  mov qword [r13 + up_slot.pending], 0
  add r13, up_slot_size
  inc r12
  cmp r12, [rel up_parts]
  jb .slot

  xor eax, eax
  mov [rel up_asked], rax
  mov [rel up_ahead], rax
  lea rdi, [rel up_now]
  xor esi, esi
  xor edx, edx
  call portion_plan
  lea rdi, [rel up_now]
  call portion_ctx
  mov rdi, [rax + copy_ctx.list]
  mov rsi, [rax + copy_ctx.count]
  call copy_segments
  lea rdi, [rel up_now]
  call portion_drop
.portion:
  mov r12, [rel up_now + portion.end]
  mov eax, [rbx + pak_header.texture_count]
  xor r13d, r13d
  cmp r12, rax
  setb r13b                            ; more to come
  mov rax, [rel up_now + portion.part]
  inc rax
  xor edx, edx
  div qword [rel up_parts]
  mov r14, rdx                         ; the next part
  cmp qword [rel up_parts], 1
  je .in_turn
  test r13d, r13d
  jz .in_turn
  ; Submit this portion and copy the next at once
  lea rdi, [rel up_next]
  mov rsi, r12
  mov rdx, r14
  call portion_plan
  lea rdi, [rel up_next]
  call portion_ctx
  mov rsi, rax
  mov rdx, [rax + copy_ctx.bytes]
  add rdx, (1 << COPY_SHIFT) - 1
  shr rdx, COPY_SHIFT
  inc rdx
  lea rdi, [rel upload_job]
  mov ecx, 1
  call eng_parallel_for
  jmp .next
.in_turn:
  lea rdi, [rel up_now]
  call portion_submit
  test r13d, r13d
  jz .uploaded
  lea rdi, [rel up_next]
  mov rsi, r12
  mov rdx, r14
  call portion_plan
  lea rdi, [rel up_next]
  call portion_ctx
  mov rdi, [rax + copy_ctx.list]
  mov rsi, [rax + copy_ctx.count]
  call copy_segments
.next:
  lea rdi, [rel up_next]
  call portion_drop
  vmovdqu ymm0, [rel up_next]
  vmovdqu [rel up_now], ymm0
  vzeroupper
  test r13d, r13d
  jnz .portion
.uploaded:
  xor r12d, r12d
  lea r13, [rel up_slots]
.close:
  mov rdi, r13
  call slot_wait
  mov rdi, [rel g_dev]
  mov rsi, [r13 + up_slot.fence]
  xor edx, edx
  vkcall vkDestroyFence
  mov rdi, [rel g_dev]
  mov rsi, [r13 + up_slot.pool]
  xor edx, edx
  vkcall vkDestroyCommandPool
  add r13, up_slot_size
  inc r12
  cmp r12, [rel up_parts]
  jb .close
  lea rdi, [rel staging]
  call buffer_destroy
.done:
  return
.corrupt:
  panic "corrupt texture table in pak"
endproc

; int eng_seen(u64 first, u64 count)
; Whether one of these instances was in view, behind nothing, when the GPU last looked. Shadows do not count.
global eng_seen
proc eng_seen
  mov eax, 1
  mov rdx, [rel g_cull_buffer + gpu_buffer.mapped]
  test rdx, rdx
  jz .done
  lea rcx, [rdi + rsi]
  cmp rcx, [rel g_scene + eng_scene.capacity]
  ja .done
  xor eax, eax
.next:
  cmp rdi, rcx
  jae .done
  or eax, [rdx + rdi * 4]
  inc rdi
  jmp .next
.done:
  return
endproc

; scene_gpu_changed(u32 STALE_* bits): every in-flight copy is out of date
proc scene_gpu_changed
  mov edi, edi
  lea rax, [rel g_frames]
  %assign i 0
  %rep FRAMES_IN_FLIGHT
    or [rax + i * frame_ctx_size + frame_ctx.stale], rdi
    %assign i i + 1
  %endrep
  return
endproc

; scene_gpu_touch(u64 first, u64 count, int moved_only). count > 0
proc scene_gpu_touch
  lea rsi, [rdi + rsi - 1]
  shr rdi, 10                          ; first chunk
  shr rsi, 10                          ; last chunk
  cmp rsi, MAX_CHUNKS
  jae .everything
  lea r8, [rel g_frames]
.chunk:
  %assign i 0
  %rep FRAMES_IN_FLIGHT
    bts qword [r8 + i * frame_ctx_size + frame_ctx.moved], rdi
    %assign i i + 1
  %endrep
  test edx, edx
  jnz .next
  %assign i 0
  %rep FRAMES_IN_FLIGHT
    bts qword [r8 + i * frame_ctx_size + frame_ctx.remeshed], rdi
    or dword [r8 + i * frame_ctx_size + frame_ctx.stale], STALE_COMMANDS
    %assign i i + 1
  %endrep
.next:
  inc rdi
  cmp rdi, rsi
  jbe .chunk
  return
.everything:
  mov edi, STALE_MOVED | STALE_MESHES
  call scene_gpu_changed
  return
endproc

; job: (void *mapped_transforms, begin, end, worker)
job_transforms:
  mov rcx, rdx
  mov rdx, rsi
  mov rsi, rdi
  lea rdi, [rel g_scene]
  jmp eng_transforms_stream

; next_chunk(u64 bits[2]) -> rax = first instance, rcx = end. ZF when there is none left.
; Takes the bit out. Chunks beyond the instance count (r12) are dropped.
next_chunk:
  bsf rax, [rdi]
  jnz .low
  bsf rax, [rdi + 8]
  jz .none
  btr qword [rdi + 8], rax
  add rax, 64
  jmp .found
.low:
  btr qword [rdi], rax
.found:
  shl rax, 10
  lea rcx, [rax + SCENE_CHUNK]
  cmp rcx, r12
  cmova rcx, r12
  cmp rax, rcx
  jae next_chunk
  test rcx, rcx                        ; not zero
.none:
  ret

; scene_gpu_frame(frame_ctx *, const eng_frame *, float aspect)
; Writes globals and, if needed, instances into this frame's buffer.
proc scene_gpu_frame, 32, rbx, r12, r13, r14, r15
  mov rbx, rdi
  mov [rsp + 16], rsi
  vmovss [rsp], xmm0
  mov rax, [rsi + eng_frame.time]
  vmovq xmm1, rax
  vcvtsd2ss xmm1, xmm1, xmm1
  vmovss [rel g_globals + globals.time], xmm1
  lea rdi, [rel g_camera]
  lea rsi, [rel g_globals + globals.matrices]
  call eng_camera_matrix
  vmovss xmm0, [rel g_camera + eng_camera.fov_y]
  vmulss xmm0, xmm0, [rel f_half]
  vmovss [rsp + 4], xmm0
  lea rdi, [rsp + 4]
  lea rsi, [rsp + 8]
  lea rdx, [rsp + 12]
  mov ecx, 1
  call eng_sincos
  vmovss xmm0, [rsp + 12]
  vdivss xmm0, xmm0, [rsp + 8]         ; 1 / tan(fov / 2)
  vdivss xmm1, xmm0, [rsp]
  vmovss [rel g_globals + globals.proj], xmm1
  vmovss [rel g_globals + globals.proj + 4], xmm0
  mov eax, [rel g_rh]
  vxorps xmm1, xmm1, xmm1
  vcvtsi2ss xmm1, xmm1, eax
  vmulss xmm1, xmm1, [rel f_half]
  vmulss xmm0, xmm0, xmm1
  vmovss [rel g_globals + globals.lod_scale], xmm0
  mov eax, [rel g_camera + eng_camera.near]
  mov [rel g_globals + globals.near], eax
  mov eax, [rel g_debug]
  mov [rel g_globals + globals.debug], eax
  lea rdi, [rel g_globals + globals.matrices]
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
  lea rdi, [rel g_globals]
  call lighting_frame
  mov r12, [rel g_scene + eng_scene.count]
  mov [rel g_globals + globals.instance_count], r12d
  mov rax, [rbx + frame_ctx.data + gpu_buffer.address]
  mov rcx, rax
  add rax, [rel lights_offset]
  mov [rel g_globals + globals.lights], rax
  add rcx, [rel text_offset]
  mov [rel g_globals + globals.text], rcx
  mov eax, [rel g_light_count]
  mov [rel g_globals + globals.light_count], eax
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rdi, [rel lights_offset]
  lea rsi, [rel g_lights]
  mov ecx, eax
  shl ecx, 5
  rep movsb
  mov eax, [rel g_overlay]
  mov [rel g_globals + globals.overlay], eax
  test eax, eax
  jz .instances
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rdi, [rel text_offset]
  lea rsi, [rel g_text]
  mov ecx, TEXT_COLS * TEXT_ROWS
  rep movsd
.instances:
  mov rax, [rbx + frame_ctx.data + gpu_buffer.address]
  add rax, FRAME_GLOBALS_SPACE
  mov [rel g_globals + globals.transforms], rax
  imul r13, [rel g_scene + eng_scene.capacity], 48
  add rax, r13
  mov [rel g_globals + globals.mesh_ids], rax

  mov r14, [rbx + frame_ctx.stale]
  mov qword [rbx + frame_ctx.stale], 0
  test r14d, STALE_MOVED
  jz .moved_chunks
  vpxor xmm0, xmm0, xmm0
  vmovdqu [rbx + frame_ctx.moved], xmm0
  lea rdi, [rel job_transforms]
  mov rsi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rsi, FRAME_GLOBALS_SPACE
  mov rdx, r12
  mov ecx, TRANSFORM_GRAIN
  call eng_parallel_for
  jmp .meshes
.moved_chunks:
  lea rdi, [rbx + frame_ctx.moved]
  call next_chunk
  jz .meshes
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rdi, FRAME_GLOBALS_SPACE
  mov rsi, rax
  mov rdx, rcx
  call job_transforms
  jmp .moved_chunks

.meshes:
  imul r15, [rel g_scene + eng_scene.capacity], 4      ; tints follow the mesh ids
  add r13, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add r13, FRAME_GLOBALS_SPACE
  test r14d, STALE_MESHES
  jz .mesh_chunks
  vpxor xmm0, xmm0, xmm0
  vmovdqu [rbx + frame_ctx.remeshed], xmm0
  mov rdi, r13
  mov rsi, [rel g_scene + eng_scene.mesh]
  mov rcx, r12
  rep movsd
  lea rdi, [r13 + r15]
  mov rsi, [rel g_scene + eng_scene.tint]
  mov rcx, r12
  rep movsd
  jmp .commands
.mesh_chunks:
  lea rdi, [rbx + frame_ctx.remeshed]
  call next_chunk
  jz .commands
  mov rdx, rcx
  sub rdx, rax
  lea rdi, [r13 + rax * 4]
  mov rsi, [rel g_scene + eng_scene.mesh]
  lea rsi, [rsi + rax * 4]
  mov rcx, rdx
  rep movsd
  lea rdi, [r13 + r15]
  lea rdi, [rdi + rax * 4]
  mov rsi, [rel g_scene + eng_scene.tint]
  lea rsi, [rsi + rax * 4]
  mov rcx, rdx
  rep movsd
  jmp .mesh_chunks
.commands:
  test r14d, STALE_MESHES | STALE_COMMANDS
  jz .globals
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  add rdi, [rel g_template_offset]
  call write_commands
.globals:
  test dword [rel g_flags], ENG_FX
  jz .upload
  mov rdi, rbx
  mov rsi, [rsp + 16]
  call fx_prepare
.upload:
  mov rdi, [rbx + frame_ctx.data + gpu_buffer.mapped]
  lea rsi, [rel g_globals]
  mov ecx, globals_size
  rep movsb
  sfence
  return
endproc

; The GPU must be idle
proc textures_unload, 0, rbx, r12
  lea rbx, [rel textures]
  mov r12d, [rel texture_count]
.texture:
  test r12d, r12d
  jz .done
  mov rdi, rbx
  call image_destroy
  add rbx, gpu_image_size
  dec r12d
  jmp .texture
.done:
  mov dword [rel texture_count], 0
  return
endproc

; void eng_texture_detail(u32 skip, eng_texture_whole_fn *whole)
; With a scene loaded its textures are loaded again: nothing may be recording, so not from a job.
proc eng_texture_detail
  mov eax, MAX_SKIP
  cmp edi, eax
  cmova edi, eax
  mov [rel up_whole], rsi
  mov eax, [rel tex_skip]
  mov [rel tex_skip], edi
  cmp qword [rel up_pak], 0
  je .done
  cmp eax, edi
  je .done                             ; as they are
  call gfx_idle
  call textures_unload
  mov rdi, [rel up_pak]
  mov rsi, [rel up_size]
  call load_textures
.done:
  return
endproc

proc scene_gpu_shutdown, 0, rbx, r12
  call textures_unload
  lea rdi, [rel g_scene_buffer]
  call buffer_destroy
  lea rdi, [rel g_cull_buffer]
  call buffer_destroy
  lea rdi, [rel cluster_buffer]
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
