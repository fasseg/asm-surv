; stderr logging and fatal exits. Cold path, raw syscalls.
%include "abi.inc"

; size_t strlen(rdi). Clobbers rax only.
%macro inline_strlen 0
  xor eax, eax
%%next:
  cmp byte [rdi + rax], 0
  je %%done
  inc rax
  jmp %%next
%%done:
%endmacro

; log_raw(cstr)
proc log_raw
  inline_strlen
  mov rdx, rax
  mov rsi, rdi
  mov edi, 2
  syscall3 SYS_write
  return
endproc

; log_u64(u64)
proc log_u64, 32
  mov rax, rdi
  lea rdi, [rsp + 31]
  mov byte [rdi], 0
  mov ecx, 10
.digit:
  xor edx, edx
  div rcx
  add dl, '0'
  dec rdi
  mov [rdi], dl
  test rax, rax
  jnz .digit
  call log_raw
  return
endproc

; log_i32(i32)
proc log_i32, 0, rbx
  movsxd rbx, edi
  test rbx, rbx
  jns .positive
  log "-"
  neg rbx
.positive:
  mov rdi, rbx
  call log_u64
  return
endproc

; void eng_log(const char *line)
proc eng_log
  call log_raw
  log 10
  return
endproc

; noreturn eng_panic(const char *msg)
proc eng_panic, 0, rbx
  mov rbx, rdi
  log "engine: fatal: "
  mov rdi, rbx
  call eng_log
  mov edi, 1
  syscall3 SYS_exit_group
  ud2
endproc

; noreturn vk_panic(const char *what, int VkResult)
proc vk_panic, 0, rbx, r12
  mov rbx, rdi
  mov r12d, esi
  log "engine: fatal: "
  mov rdi, rbx
  call log_raw
  log " failed, VkResult "
  mov edi, r12d
  call log_i32
  log 10
  mov edi, 1
  syscall3 SYS_exit_group
  ud2
endproc
