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
