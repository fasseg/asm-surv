; Buffers and images. Every resource gets its own allocation: there are only a few
; buffers, and texture counts stay far below the driver's allocation limit.
%include "abi.inc"
%include "gfx.inc"

%define HOST_FLAGS (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)

section .bss
alignb 8
mem_props:   resb VkPhysicalDeviceMemoryProperties_sizeof
alignb 8
reqs:        resb VkMemoryRequirements_sizeof

section .data
global g_image_layers, g_image_depth
g_image_depth:  dd 1                    ; above 1 makes a 3D image
g_image_layers: dd 1                    ; for the next image_create, above 1 makes an array view
vkstruct buffer_ci, VkBufferCreateInfo, VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO
  vkf usage, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
endvk
vkstruct alloc_flags, VkMemoryAllocateFlagsInfo, VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO
  vkf flags, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT
endvk
vkstruct alloc_info, VkMemoryAllocateInfo, VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO
endvk
vkstruct address_info, VkBufferDeviceAddressInfo, VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO
endvk
vkstruct image_ci, VkImageCreateInfo, VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO
  vkf imageType, VK_IMAGE_TYPE_2D
  vkf_at extent
  dd 0, 0, 1
  vkf arrayLayers, 1
  vkf samples, VK_SAMPLE_COUNT_1_BIT
endvk
vkstruct view_ci, VkImageViewCreateInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
  vkf viewType, VK_IMAGE_VIEW_TYPE_2D
  vkf_at subresourceRange
view_aspect: dd 0, 0                   ; aspect, base mip
view_mips:   dd 0, 0                   ; mips, base layer
view_layers: dd 1
endvk

section .text

proc memory_init
  mov rdi, [rel g_phys]
  lea rsi, [rel mem_props]
  vkcall vkGetPhysicalDeviceMemoryProperties
  return
endproc

; allocate(u32 required_flags, const void *pNext, VkDeviceMemory *out), sized by reqs
proc allocate
  mov [rel alloc_info + VkMemoryAllocateInfo.pNext], rsi
  mov r8, rdx
  xor ecx, ecx
  lea rsi, [rel mem_props + VkPhysicalDeviceMemoryProperties.memoryTypes]
.type:
  cmp ecx, [rel mem_props + VkPhysicalDeviceMemoryProperties.memoryTypeCount]
  jae .none
  bt [rel reqs + VkMemoryRequirements.memoryTypeBits], ecx
  jnc .next
  mov eax, [rsi + rcx * VkMemoryType_sizeof + VkMemoryType.propertyFlags]
  and eax, edi
  cmp eax, edi
  je .found
.next:
  inc ecx
  jmp .type
.none:
  panic "GPU has no suitable memory type (host-visible device memory is required)"
.found:
  mov [rel alloc_info + VkMemoryAllocateInfo.memoryTypeIndex], ecx
  mov rax, [rel reqs + VkMemoryRequirements.size]
  mov [rel alloc_info + VkMemoryAllocateInfo.allocationSize], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel alloc_info]
  xor edx, edx
  mov rcx, r8
  vkcall vkAllocateMemory
  vkcheck "vkAllocateMemory"
  return
endproc

; buffer_create(gpu_buffer *out, u64 size)
proc buffer_create, 0, rbx
  mov rbx, rdi
  mov [rbx + gpu_buffer.size], rsi
  mov [rel buffer_ci + VkBufferCreateInfo.size], rsi
  mov rdi, [rel g_dev]
  lea rsi, [rel buffer_ci]
  xor edx, edx
  lea rcx, [rbx + gpu_buffer.buffer]
  vkcall vkCreateBuffer
  vkcheck "vkCreateBuffer"
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_buffer.buffer]
  lea rdx, [rel reqs]
  vkcall vkGetBufferMemoryRequirements
  mov edi, HOST_FLAGS
  lea rsi, [rel alloc_flags]
  lea rdx, [rbx + gpu_buffer.memory]
  call allocate
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_buffer.buffer]
  mov rdx, [rbx + gpu_buffer.memory]
  xor ecx, ecx
  vkcall vkBindBufferMemory
  vkcheck "vkBindBufferMemory"
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_buffer.memory]
  xor edx, edx
  mov rcx, VK_WHOLE_SIZE
  xor r8d, r8d
  lea r9, [rbx + gpu_buffer.mapped]
  vkcall vkMapMemory
  vkcheck "vkMapMemory"
  mov rax, [rbx + gpu_buffer.buffer]
  mov [rel address_info + VkBufferDeviceAddressInfo.buffer], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel address_info]
  vkcall vkGetBufferDeviceAddress
  mov [rbx + gpu_buffer.address], rax
  return
endproc

; buffer_destroy(gpu_buffer *). Fine on an empty one.
proc buffer_destroy, 0, rbx
  mov rbx, rdi
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_buffer.buffer]
  xor edx, edx
  vkcall vkDestroyBuffer
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_buffer.memory]
  xor edx, edx
  vkcall vkFreeMemory
  mov rdi, rbx
  mov ecx, gpu_buffer_size
  xor eax, eax
  rep stosb
  return
endproc

; image_create(gpu_image *out, u32 format, u32 usage, u32 w, u32 h, u32 mips)
proc image_create, 0, rbx
  mov rbx, rdi
  mov [rel image_ci + VkImageCreateInfo.format], esi
  mov [rel view_ci + VkImageViewCreateInfo.format], esi
  mov [rel image_ci + VkImageCreateInfo.usage], edx
  mov [rel image_ci + VkImageCreateInfo.extent], ecx
  mov [rel image_ci + VkImageCreateInfo.extent + 4], r8d
  mov [rel image_ci + VkImageCreateInfo.mipLevels], r9d
  mov [rel view_mips], r9d
  mov eax, [rel g_image_layers]
  mov [rel image_ci + VkImageCreateInfo.arrayLayers], eax
  mov [rel view_layers], eax
  cmp eax, 1
  mov eax, VK_IMAGE_VIEW_TYPE_2D
  mov ecx, VK_IMAGE_VIEW_TYPE_2D_ARRAY
  cmova eax, ecx
  mov ecx, VK_IMAGE_TYPE_2D
  mov edx, [rel g_image_depth]
  mov [rel image_ci + VkImageCreateInfo.extent + 8], edx
  cmp edx, 1
  jbe .flat
  mov ecx, VK_IMAGE_TYPE_3D
  mov eax, VK_IMAGE_VIEW_TYPE_3D
.flat:
  mov [rel image_ci + VkImageCreateInfo.imageType], ecx
  mov [rel view_ci + VkImageViewCreateInfo.viewType], eax
  mov eax, VK_IMAGE_ASPECT_COLOR_BIT
  mov ecx, VK_IMAGE_ASPECT_DEPTH_BIT
  cmp esi, DEPTH_FORMAT
  cmove eax, ecx
  mov [rel view_aspect], eax
  mov rdi, [rel g_dev]
  lea rsi, [rel image_ci]
  xor edx, edx
  lea rcx, [rbx + gpu_image.image]
  vkcall vkCreateImage
  vkcheck "vkCreateImage"
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_image.image]
  lea rdx, [rel reqs]
  vkcall vkGetImageMemoryRequirements
  mov edi, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
  xor esi, esi
  lea rdx, [rbx + gpu_image.memory]
  call allocate
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_image.image]
  mov rdx, [rbx + gpu_image.memory]
  xor ecx, ecx
  vkcall vkBindImageMemory
  vkcheck "vkBindImageMemory"
  mov rax, [rbx + gpu_image.image]
  mov [rel view_ci + VkImageViewCreateInfo.image], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel view_ci]
  xor edx, edx
  lea rcx, [rbx + gpu_image.view]
  vkcall vkCreateImageView
  vkcheck "vkCreateImageView"
  return
endproc

; image_destroy(gpu_image *)
proc image_destroy, 0, rbx
  mov rbx, rdi
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_image.view]
  xor edx, edx
  vkcall vkDestroyImageView
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_image.image]
  xor edx, edx
  vkcall vkDestroyImage
  mov rdi, [rel g_dev]
  mov rsi, [rbx + gpu_image.memory]
  xor edx, edx
  vkcall vkFreeMemory
  xor eax, eax
  mov [rbx + gpu_image.image], rax
  mov [rbx + gpu_image.view], rax
  mov [rbx + gpu_image.memory], rax
  return
endproc
