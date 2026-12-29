; Function pointer slots and loaders. Device calls bypass the loader trampoline.
%include "abi.inc"
%include "vkutil.inc"
%include "engine.inc"

%macro SLOT 1
  global p_%1
  p_%1: resq 1
%endmacro
%macro ENTRY 1
  dq %%n, p_%1
  [section .rodata]
%%n: db %str(%1), 0
  __SECT__
%endmacro

section .bss
alignb 8
VK_INSTANCE_FNS SLOT
VK_WAYLAND_FNS SLOT
VK_XCB_FNS SLOT
VK_HEADLESS_FNS SLOT
VK_DEBUG_FNS SLOT
VK_DEVICE_FNS SLOT

section .data
align 8
instance_table:
VK_INSTANCE_FNS ENTRY
  dq 0
wayland_table:
VK_WAYLAND_FNS ENTRY
  dq 0
xcb_table:
VK_XCB_FNS ENTRY
  dq 0
headless_table:
VK_HEADLESS_FNS ENTRY
  dq 0
debug_table:
VK_DEBUG_FNS ENTRY
  dq 0
device_table:
VK_DEVICE_FNS ENTRY
  dq 0

; load_table(table, handle, get_proc_addr)
proc load_table, 0, rbx, r12, r13, r14
  mov rbx, rdi
  mov r12, rsi
  mov r13, rdx
.next:
  mov rsi, [rbx]
  test rsi, rsi
  jz .done
  mov rdi, r12
  call r13
  test rax, rax
  jz .missing
  mov rcx, [rbx + 8]
  mov [rcx], rax
  add rbx, 16
  jmp .next
.missing:
  log "engine: driver does not provide "
  mov rdi, [rbx]
  extern eng_log
  call eng_log
  panic "missing Vulkan entry point"
.done:
  return
endproc

; vk_load_instance(VkInstance, u32 engine flags)
proc vk_load_instance, 0, rbx, r12
  mov rbx, rdi
  mov r12d, esi
  lea rdi, [rel instance_table]
  mov rsi, rbx
  cdata rdx, vkGetInstanceProcAddr
  call load_table
  lea rdi, [rel wayland_table]
  lea rax, [rel xcb_table]
  extern g_x_conn
  cmp qword [rel g_x_conn], 0
  cmovne rdi, rax
  lea rax, [rel headless_table]
  test r12d, ENG_HEADLESS
  cmovnz rdi, rax
  mov rsi, rbx
  cdata rdx, vkGetInstanceProcAddr
  call load_table
  test r12d, ENG_VALIDATION
  jz .done
  lea rdi, [rel debug_table]
  mov rsi, rbx
  cdata rdx, vkGetInstanceProcAddr
  call load_table
.done:
  return
endproc

; vk_load_device(VkDevice)
proc vk_load_device
  mov rsi, rdi
  lea rdi, [rel device_table]
  mov rdx, [rel p_vkGetDeviceProcAddr]
  call load_table
  return
endproc
