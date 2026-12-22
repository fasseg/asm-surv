; Static Vulkan structs plus function-pointer calls.
%ifndef VKUTIL_INC
%define VKUTIL_INC
%include "vk.inc"
%include "vkfn.inc"

; vkstruct label, VkType [, sType]
;   vkf name, value      must follow declaration order; width comes from the header
; endvk
%macro vkstruct 2-3
  align 8
%1:
  %xdefine __vs %1
  %xdefine __vt %2
  %if %0 == 3
    dd %3
  %endif
%endmacro

%macro vkf 2
  vkf_at %1
  %if %[__vt].%1.sz == 8
    dq %2
  %elif %[__vt].%1.sz == 4
    dd %2
  %else
    %error field %1 needs vkf_at
  %endif
%endmacro

; Pad up to a field, for nested structs and arrays
%macro vkf_at 1
  times (__vs + %[__vt].%1 - $) db 0
%endmacro

%macro endvk 0
  times (__vs + %[__vt]_sizeof - $) db 0
%endmacro

; membar label, src stage, src access, dst stage, dst access
%macro membar 5
  vkstruct %1_b, VkMemoryBarrier2, VK_STRUCTURE_TYPE_MEMORY_BARRIER_2
    vkf srcStageMask, %2
    vkf srcAccessMask, %3
    vkf dstStageMask, %4
    vkf dstAccessMask, %5
  endvk
  vkstruct %1, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
    vkf memoryBarrierCount, 1
    vkf pMemoryBarriers, %1_b
  endvk
%endmacro

; imgbar label, aspect, src stage, src access, dst stage, dst access, old layout, new layout
; Set the image through [label_b + VkImageMemoryBarrier2.image].
%macro imgbar 8
  vkstruct %1_b, VkImageMemoryBarrier2, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
    vkf srcStageMask, %3
    vkf srcAccessMask, %4
    vkf dstStageMask, %5
    vkf dstAccessMask, %6
    vkf oldLayout, %7
    vkf newLayout, %8
    vkf_at subresourceRange
    dd %2, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS
  endvk
  vkstruct %1, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
    vkf imageMemoryBarrierCount, 1
    vkf pImageMemoryBarriers, %1_b
  endvk
%endmacro

; barrier command buffer register, label
%macro barrier 2
  mov rdi, %1
  lea rsi, [rel %2]
  vkcall vkCmdPipelineBarrier2
%endmacro

%macro vkcall 1
  call [rel p_%1]
%endmacro

; Panic when eax holds a VkResult error
%macro vkcheck 1
  extern vk_panic
  test eax, eax
  jns %%ok
  mov esi, eax
  lstr rdi, %1
  call vk_panic
%%ok:
%endmacro
%endif
