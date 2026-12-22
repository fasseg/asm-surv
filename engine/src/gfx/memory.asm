; Buffers and images. Every resource gets its own allocation: there are only a few
; buffers, and texture counts stay far below the driver's allocation limit.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

%define HOST_FLAGS (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)

extern log_raw, log_u64

section .bss
alignb 8
mem_props:   resb VkPhysicalDeviceMemoryProperties_sizeof
alignb 8
reqs:        resb VkMemoryRequirements_sizeof
mem_used:    resq MEM_KINDS             ; bytes of device memory by kind, and of all
mem_total:   resq 1
mem_count:   resq 1                     ; allocations alive
mem_limit:   resq 1                     ; eng_gpu_memory_limit

section .rodata
kind_names:  db "textures", 0, "meshes", 0, 0, 0, "targets", 0, 0, "shadows", 0, 0, "buffers", 0, 0   ; 9 bytes each

section .data
global g_image_layers, g_image_depth, g_mem_kind
g_mem_kind:     dd -1                   ; MEM_* of the next buffer or image, else buffers are buffers and images targets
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
vkstruct budget, VkPhysicalDeviceMemoryBudgetPropertiesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT
endvk
vkstruct mem_props2, VkPhysicalDeviceMemoryProperties2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2
  vkf pNext, budget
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

; mem_budget() -> rax = bytes of device memory the driver grants this program, rdx = bytes it counts as used.
; Both 0 without VK_EXT_memory_budget. A guideline that moves with the rest of the system, and no cheap call.
; A limit of our own stands in for the driver's.
proc mem_budget
  mov rax, [rel mem_limit]
  mov rdx, [rel mem_total]
  test rax, rax
  jnz .done
  xor edx, edx
  cmp dword [rel g_has_budget], 0
  je .done
  mov rdi, [rel g_phys]
  lea rsi, [rel mem_props2]
  vkcall vkGetPhysicalDeviceMemoryProperties2
  xor eax, eax
  xor edx, edx
  xor ecx, ecx
  lea rsi, [rel mem_props2 + VkPhysicalDeviceMemoryProperties2.memoryProperties]
  lea rdi, [rel budget]
.heap:
  cmp ecx, [rsi + VkPhysicalDeviceMemoryProperties.memoryHeapCount]
  jae .done
  mov r8d, ecx
  shl r8d, 4                           ; VkMemoryHeap_sizeof
  test dword [rsi + VkPhysicalDeviceMemoryProperties.memoryHeaps + r8 + VkMemoryHeap.flags], VK_MEMORY_HEAP_DEVICE_LOCAL_BIT
  jz .next
  add rax, [rdi + VkPhysicalDeviceMemoryBudgetPropertiesEXT.heapBudget + rcx * 8]
  add rdx, [rdi + VkPhysicalDeviceMemoryBudgetPropertiesEXT.heapUsage + rcx * 8]
.next:
  inc ecx
  jmp .heap
.done:
  return
endproc

; void eng_gpu_memory_get(eng_gpu_memory *out)
proc eng_gpu_memory_get, 0, rbx
  mov rbx, rdi
  lea rsi, [rel mem_used]
  mov ecx, MEM_KINDS
  rep movsq
  call mem_budget
  mov [rbx + eng_gpu_memory.budget], rax
  mov [rbx + eng_gpu_memory.usage], rdx
  return
endproc

; void eng_gpu_memory_limit(u64 bytes). 0 = only the device's own.
proc eng_gpu_memory_limit
  mov [rel mem_limit], rdi
  return
endproc

; noreturn mem_full(u64 bytes, u32 kind): what is held, what was asked for, and what to do about it
proc mem_full, 0, rbx, r12, r13
  mov r12, rdi
  mov r13d, esi
  log "engine: GPU memory in MiB: "
  xor ebx, ebx
.kind:
  lea rdi, [rel kind_names]
  lea rax, [rbx + rbx * 8]
  add rdi, rax
  call log_raw
  log " "
  lea rax, [rel mem_used]
  mov rdi, [rax + rbx * 8]
  shr rdi, 20
  call log_u64
  log ", "
  inc ebx
  cmp ebx, MEM_KINDS
  jb .kind
  log "no room for "
  lea rdi, [r12 + (1 << 20) - 1]
  shr rdi, 20
  call log_u64
  log " more of "
  lea rdi, [rel kind_names]
  lea rax, [r13 + r13 * 8]
  add rdi, rax
  call log_raw
  call mem_budget
  test rax, rax
  jz .end
  mov rbx, rax
  log ". Granted to this program: "
  mov rdi, rbx
  shr rdi, 20
  call log_u64
.end:
  log 10
  panic "out of GPU memory. Lower the texture detail or the resolution."
endproc

; allocate(u32 required_flags, const void *pNext, VkDeviceMemory *out, u32 kind) -> rax = bytes, rdx = kind
; Sized by reqs. Counted under g_mem_kind if that is set, which holds for this one allocation.
proc allocate, 0, rbx, r12
  mov [rel alloc_info + VkMemoryAllocateInfo.pNext], rsi
  mov r8, rdx
  mov ebx, ecx
  mov eax, [rel g_mem_kind]
  cmp eax, MEM_KINDS
  cmovb ebx, eax
  mov dword [rel g_mem_kind], -1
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
  mov r12, [rel reqs + VkMemoryRequirements.size]
  mov [rel alloc_info + VkMemoryAllocateInfo.allocationSize], r12
  mov rcx, [rel mem_limit]
  test rcx, rcx
  jz .count
  mov rax, [rel mem_total]
  add rax, r12
  cmp rax, rcx
  ja .full
.count:
  ; More allocations than the device says it can hold are undefined behaviour
  mov eax, [rel g_props + VkPhysicalDeviceProperties.limits + VkPhysicalDeviceLimits.maxMemoryAllocationCount]
  cmp [rel mem_count], rax
  jae .too_many
  mov rdi, [rel g_dev]
  lea rsi, [rel alloc_info]
  xor edx, edx
  mov rcx, r8
  vkcall vkAllocateMemory
  cmp eax, VK_ERROR_OUT_OF_DEVICE_MEMORY
  je .full
  cmp eax, VK_ERROR_OUT_OF_HOST_MEMORY
  je .full
  vkcheck "vkAllocateMemory"
  lea rax, [rel mem_used]
  add [rax + rbx * 8], r12
  add [rel mem_total], r12
  inc qword [rel mem_count]
  mov rax, r12
  mov edx, ebx
  return
.full:
  mov rdi, r12
  mov esi, ebx
  call mem_full
.too_many:
  panic "more GPU allocations than this device can hold"
endproc

; release(u64 bytes, u64 kind): an allocation of that size is gone. Fine with 0 bytes.
release:
  test rdi, rdi
  jz .done
  lea rax, [rel mem_used]
  sub [rax + rsi * 8], rdi
  sub [rel mem_total], rdi
  dec qword [rel mem_count]
.done:
  ret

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
  mov ecx, MEM_BUFFERS
  call allocate
  mov [rbx + gpu_buffer.bytes], rax
  mov [rbx + gpu_buffer.kind], rdx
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
  mov rdi, [rbx + gpu_buffer.bytes]
  mov rsi, [rbx + gpu_buffer.kind]
  call release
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
  mov ecx, MEM_TARGETS
  call allocate
  mov [rbx + gpu_image.bytes], rax
  mov [rbx + gpu_image.kind], rdx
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
  mov rdi, [rbx + gpu_image.bytes]
  mov rsi, [rbx + gpu_image.kind]
  call release
  xor eax, eax
  mov [rbx + gpu_image.bytes], rax
  mov [rbx + gpu_image.image], rax
  mov [rbx + gpu_image.view], rax
  mov [rbx + gpu_image.memory], rax
  return
endproc
