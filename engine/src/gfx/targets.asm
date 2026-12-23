; Window-sized render targets and the descriptor set that exposes them.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "fx.inc"

extern fx_targets_create, fx_targets_destroy

section .bss
alignb 8
global g_hdr, g_shadow, g_shadow_views
g_hdr:             resb gpu_image_size
g_shadow:          resb gpu_image_size
g_shadow_views:    resq CASCADES
shadow_sampler:    resq 1
fx_samplers:       resq FX_SAMPLERS
global g_depth, g_pyramid, g_pyramid_w, g_pyramid_h, g_pyramid_levels, g_target_set, g_target_layout
g_depth:           resb gpu_image_size
g_pyramid:         resb gpu_image_size
level_views:       resq MAX_LEVELS
pool:              resq 1
g_target_set:      resq 1
g_target_layout:   resq 1
g_pyramid_w:       resd 1
g_pyramid_h:       resd 1
g_pyramid_levels:  resd 1

section .rodata
align 4
binding_flags:     times 16 dd VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
pool_sizes:        dd VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 4 + FX_IMAGES + 2 + 2
                   dd VK_DESCRIPTOR_TYPE_SAMPLER, 1 + FX_SAMPLERS
                   dd VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MAX_LEVELS + FX_IMAGES + 2 + 3
fx_anisotropy:     dd 0.0, 0.0, 4.0, 8.0, 16.0

section .data
global g_shadow_size
align 4
g_shadow_size:     dd SHADOW_SIZE
align 8
bindings:
vkstruct binding_depth, VkDescriptorSetLayoutBinding
  vkf binding, 0
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct binding_pyramid, VkDescriptorSetLayoutBinding
  vkf binding, 1
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT
endvk
vkstruct binding_levels, VkDescriptorSetLayoutBinding
  vkf binding, 2
  vkf descriptorType, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  vkf descriptorCount, MAX_LEVELS
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT
endvk
vkstruct binding_shadow, VkDescriptorSetLayoutBinding
  vkf binding, 3
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct binding_shadow_sampler, VkDescriptorSetLayoutBinding
  vkf binding, 4
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLER
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
  vkf pImmutableSamplers, shadow_sampler
endvk
vkstruct binding_hdr, VkDescriptorSetLayoutBinding
  vkf binding, 5
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, 1
  vkf stageFlags, VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct binding_fx_tex, VkDescriptorSetLayoutBinding
  vkf binding, 6
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, FX_IMAGES
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct binding_fx_img, VkDescriptorSetLayoutBinding
  vkf binding, 7
  vkf descriptorType, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  vkf descriptorCount, FX_IMAGES
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT
endvk
vkstruct binding_fx_smp, VkDescriptorSetLayoutBinding
  vkf binding, 8
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLER
  vkf descriptorCount, FX_SAMPLERS
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT
  vkf pImmutableSamplers, fx_samplers
endvk
vkstruct binding_fog_tex, VkDescriptorSetLayoutBinding
  vkf binding, 9
  vkf descriptorType, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  vkf descriptorCount, 2
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
endvk
vkstruct binding_fog_img, VkDescriptorSetLayoutBinding
  vkf binding, 10
  vkf descriptorType, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  vkf descriptorCount, 2
  vkf stageFlags, VK_SHADER_STAGE_COMPUTE_BIT
endvk
%macro gi_binding 3                      ; binding, type, stages
vkstruct binding_gi_%1, VkDescriptorSetLayoutBinding
  vkf binding, %1
  vkf descriptorType, %2
  vkf descriptorCount, 1
  vkf stageFlags, %3
endvk
%endmacro
gi_binding 11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT   ; indoor light, sprites look it up once for each corner
gi_binding 12, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT   ; its cells' closed sides
gi_binding 13, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_SHADER_STAGE_COMPUTE_BIT
gi_binding 14, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT   ; fx_cells.glsl draws into it
gi_binding 15, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_SHADER_STAGE_COMPUTE_BIT                                  ; where the sun gets
vkstruct fx_sampler_ci, VkSamplerCreateInfo, VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
  vkf magFilter, VK_FILTER_LINEAR
  vkf minFilter, VK_FILTER_LINEAR
  vkf mipmapMode, VK_SAMPLER_MIPMAP_MODE_LINEAR
  vkf maxLod, 1000.0
endvk
vkstruct shadow_sampler_ci, VkSamplerCreateInfo, VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO
  vkf magFilter, VK_FILTER_LINEAR
  vkf minFilter, VK_FILTER_LINEAR
  vkf addressModeU, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
  vkf addressModeV, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
  vkf compareEnable, 1
  vkf compareOp, VK_COMPARE_OP_GREATER_OR_EQUAL       ; reverse-Z here too
endvk
vkstruct shadow_view_ci, VkImageViewCreateInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
  vkf viewType, VK_IMAGE_VIEW_TYPE_2D
  vkf format, DEPTH_FORMAT
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1
shadow_layer:  dd 0, 1
endvk
vkstruct flags_ci, VkDescriptorSetLayoutBindingFlagsCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO
  vkf bindingCount, 16
  vkf pBindingFlags, binding_flags
endvk
vkstruct layout_ci, VkDescriptorSetLayoutCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO
  vkf pNext, flags_ci
  vkf bindingCount, 16
  vkf pBindings, bindings
endvk
vkstruct pool_ci, VkDescriptorPoolCreateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO
  vkf maxSets, 1
  vkf poolSizeCount, 3
  vkf pPoolSizes, pool_sizes
endvk
vkstruct set_ai, VkDescriptorSetAllocateInfo, VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO
  vkf descriptorSetCount, 1
  vkf pSetLayouts, g_target_layout
endvk
vkstruct image_info, VkDescriptorImageInfo
endvk
vkstruct write_image, VkWriteDescriptorSet, VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET
  vkf descriptorCount, 1
  vkf pImageInfo, image_info
endvk
vkstruct level_view_ci, VkImageViewCreateInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
  vkf viewType, VK_IMAGE_VIEW_TYPE_2D
  vkf format, VK_FORMAT_R32_SFLOAT
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT
level_view_mip: dd 0, 1, 0, 1
endvk

section .text

; Shadow map, layout and set. Runs once, before pipelines and the first swapchain.
proc targets_init, 0, rbx, r12
  mov rdi, [rel g_dev]
  lea rsi, [rel shadow_sampler_ci]
  xor edx, edx
  lea rcx, [rel shadow_sampler]
  vkcall vkCreateSampler
  vkcheck "vkCreateSampler"
  xor ebx, ebx
.sampler:                              ; clamped, then repeating with growing anisotropy
  mov eax, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
  xor ecx, ecx
  test ebx, ebx
  cmovnz eax, ecx
  mov [rel fx_sampler_ci + VkSamplerCreateInfo.addressModeU], eax
  mov [rel fx_sampler_ci + VkSamplerCreateInfo.addressModeV], eax
  mov [rel fx_sampler_ci + VkSamplerCreateInfo.addressModeW], eax
  lea rax, [rel fx_anisotropy]
  mov eax, [rax + rbx * 4]
  mov [rel fx_sampler_ci + VkSamplerCreateInfo.maxAnisotropy], eax
  test eax, eax
  setnz cl
  mov [rel fx_sampler_ci + VkSamplerCreateInfo.anisotropyEnable], ecx
  mov rdi, [rel g_dev]
  lea rsi, [rel fx_sampler_ci]
  xor edx, edx
  lea rcx, [rel fx_samplers]
  lea rcx, [rcx + rbx * 8]
  vkcall vkCreateSampler
  vkcheck "vkCreateSampler"
  inc ebx
  cmp ebx, FX_SAMPLERS
  jb .sampler
  mov rdi, [rel g_dev]
  lea rsi, [rel layout_ci]
  xor edx, edx
  lea rcx, [rel g_target_layout]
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
  lea rdx, [rel g_target_set]
  vkcall vkAllocateDescriptorSets
  vkcheck "vkAllocateDescriptorSets"
  mov rax, [rel g_target_set]
  mov [rel write_image + VkWriteDescriptorSet.dstSet], rax

  call targets_shadow_create
  return
endproc

; The shadow map at g_shadow_size, its descriptor and one view per cascade
proc targets_shadow_create, 0, rbx, r12
  mov dword [rel g_image_layers], CASCADES
  mov dword [rel g_mem_kind], MEM_SHADOWS
  lea rdi, [rel g_shadow]
  mov esi, DEPTH_FORMAT
  mov edx, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
  mov ecx, [rel g_shadow_size]
  mov r8d, ecx
  mov r9d, 1
  call image_create
  mov dword [rel g_image_layers], 1
  mov rdi, [rel g_shadow + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
  mov edx, 3
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor
  mov rax, [rel g_shadow + gpu_image.image]
  mov [rel shadow_view_ci + VkImageViewCreateInfo.image], rax
  lea r12, [rel g_shadow_views]
  xor ebx, ebx
.cascade:
  mov [rel shadow_layer], ebx
  mov rdi, [rel g_dev]
  lea rsi, [rel shadow_view_ci]
  xor edx, edx
  lea rcx, [r12 + rbx * 8]
  vkcall vkCreateImageView
  vkcheck "vkCreateImageView"
  inc ebx
  cmp ebx, CASCADES
  jb .cascade
  return
endproc

; write_descriptor(view, layout, binding, element, type)
proc write_descriptor
  mov [rel image_info + VkDescriptorImageInfo.imageView], rdi
  mov [rel image_info + VkDescriptorImageInfo.imageLayout], esi
  mov [rel write_image + VkWriteDescriptorSet.dstBinding], edx
  mov [rel write_image + VkWriteDescriptorSet.dstArrayElement], ecx
  mov [rel write_image + VkWriteDescriptorSet.descriptorType], r8d
  mov rdi, [rel g_dev]
  mov esi, 1
  lea rdx, [rel write_image]
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkUpdateDescriptorSets
  return
endproc

; Called with the new swapchain size and an idle device
proc targets_create, 0, rbx, r12
  lea rdi, [rel g_depth]
  mov esi, DEPTH_FORMAT
  mov edx, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
  mov ecx, [rel g_rw]
  mov r8d, [rel g_rh]
  mov r9d, 1
  call image_create
  mov rdi, [rel g_depth + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
  xor edx, edx
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor

  lea rdi, [rel g_hdr]
  mov esi, HDR_FORMAT
  mov edx, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
  mov ecx, [rel g_rw]
  mov r8d, [rel g_rh]
  mov r9d, 1
  call image_create
  mov rdi, [rel g_hdr + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
  mov edx, 5
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor

  ; Power of two at or below the window size, so every later level halves exactly
  mov edx, 1
  mov eax, [rel g_rw]
  bsr ecx, eax
  shl edx, cl
  mov [rel g_pyramid_w], edx
  mov r9d, ecx
  mov edx, 1
  mov eax, [rel g_rh]
  bsr ecx, eax
  shl edx, cl
  mov [rel g_pyramid_h], edx
  ; 1024 across are enough to tell what is hidden, more only costs
  cmp dword [rel g_pyramid_w], 1024
  jbe .pyramid_sized
  shr dword [rel g_pyramid_w], 1
  shr dword [rel g_pyramid_h], 1
  dec r9d
  dec ecx
.pyramid_sized:
  cmp r9d, ecx
  cmovb r9d, ecx
  inc r9d
  mov ecx, MAX_LEVELS
  cmp r9d, ecx
  cmova r9d, ecx
  mov [rel g_pyramid_levels], r9d
  lea rdi, [rel g_pyramid]
  mov esi, VK_FORMAT_R32_SFLOAT
  mov edx, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
  mov ecx, [rel g_pyramid_w]
  mov r8d, [rel g_pyramid_h]
  call image_create
  mov rdi, [rel g_pyramid + gpu_image.view]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 1
  xor ecx, ecx
  mov r8d, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
  call write_descriptor

  mov rax, [rel g_pyramid + gpu_image.image]
  mov [rel level_view_ci + VkImageViewCreateInfo.image], rax
  xor ebx, ebx
.level:
  mov [rel level_view_mip], ebx
  mov rdi, [rel g_dev]
  lea rsi, [rel level_view_ci]
  xor edx, edx
  lea r12, [rel level_views]
  lea r12, [r12 + rbx * 8]
  mov rcx, r12
  vkcall vkCreateImageView
  vkcheck "vkCreateImageView"
  mov rdi, [r12]
  mov esi, VK_IMAGE_LAYOUT_GENERAL
  mov edx, 2
  mov ecx, ebx
  mov r8d, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
  call write_descriptor
  inc ebx
  cmp ebx, [rel g_pyramid_levels]
  jb .level
  test dword [rel g_flags], ENG_FX
  jz .done
  call fx_targets_create
.done:
  return
endproc

proc targets_destroy, 0, rbx
  xor ebx, ebx
.level:
  lea rax, [rel level_views]
  mov rsi, [rax + rbx * 8]
  mov rdi, [rel g_dev]
  xor edx, edx
  vkcall vkDestroyImageView
  inc ebx
  cmp ebx, [rel g_pyramid_levels]
  jb .level
  lea rdi, [rel g_pyramid]
  call image_destroy
  lea rdi, [rel g_depth]
  call image_destroy
  lea rdi, [rel g_hdr]
  call image_destroy
  test dword [rel g_flags], ENG_FX
  jz .done
  call fx_targets_destroy
.done:
  return
endproc

proc targets_shadow_destroy, 0, rbx
  xor ebx, ebx
.cascade:
  lea rax, [rel g_shadow_views]
  mov rsi, [rax + rbx * 8]
  mov rdi, [rel g_dev]
  xor edx, edx
  vkcall vkDestroyImageView
  inc ebx
  cmp ebx, CASCADES
  jb .cascade
  lea rdi, [rel g_shadow]
  call image_destroy
  return
endproc

proc targets_shutdown, 0, rbx
  call targets_shadow_destroy
  xor ebx, ebx
.sampler:
  lea rax, [rel fx_samplers]
  mov rsi, [rax + rbx * 8]
  mov rdi, [rel g_dev]
  xor edx, edx
  vkcall vkDestroySampler
  inc ebx
  cmp ebx, FX_SAMPLERS
  jb .sampler
  mov rdi, [rel g_dev]
  mov rsi, [rel shadow_sampler]
  xor edx, edx
  vkcall vkDestroySampler
  mov rdi, [rel g_dev]
  mov rsi, [rel pool]
  xor edx, edx
  vkcall vkDestroyDescriptorPool
  mov rdi, [rel g_dev]
  mov rsi, [rel g_target_layout]
  xor edx, edx
  vkcall vkDestroyDescriptorSetLayout
  return
endproc
