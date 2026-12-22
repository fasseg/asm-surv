; Linear allocators on reserved, lazily committed address space.
%include "abi.inc"
%include "engine.inc"

%define PROT_RW          3
%define MAP_FLAGS        0x4022    ; PRIVATE | ANONYMOUS | NORESERVE
%define MADV_HUGEPAGE    14

; int eng_arena_init(eng_arena *a, u64 cap)
proc eng_arena_init, 0, rbx, r12
  mov rbx, rdi
  mov r12, rsi
  xor edi, edi
  mov edx, PROT_RW
  mov r10d, MAP_FLAGS
  mov r8, -1
  xor r9d, r9d
  syscall3 SYS_mmap
  cmp rax, -4096
  ja .fail
  mov [rbx + eng_arena.base], rax
  mov [rbx + eng_arena.cap], r12
  mov qword [rbx + eng_arena.used], 0
  mov rdi, rax
  mov rsi, r12
  mov edx, MADV_HUGEPAGE
  syscall3 SYS_madvise             ; only a hint, result ignored
  xor eax, eax
.fail:
  return
endproc

; void *eng_arena_alloc(eng_arena *a, u64 size, u64 align). 0 when full.
proc eng_arena_alloc
  mov rax, [rdi + eng_arena.used]
  lea rcx, [rdx - 1]
  add rax, rcx
  jc .full
  neg rdx
  and rax, rdx
  mov rcx, rax
  add rcx, rsi
  jc .full
  cmp rcx, [rdi + eng_arena.cap]
  ja .full
  mov [rdi + eng_arena.used], rcx
  add rax, [rdi + eng_arena.base]
  return
.full:
  xor eax, eax
  return
endproc

; void eng_arena_reset(eng_arena *a)
proc eng_arena_reset
  mov qword [rdi + eng_arena.used], 0
  return
endproc

; void eng_arena_free(eng_arena *a)
proc eng_arena_free, 0, rbx
  mov rbx, rdi
  mov rdi, [rbx + eng_arena.base]
  mov rsi, [rbx + eng_arena.cap]
  syscall3 SYS_munmap
  xor eax, eax
  mov [rbx + eng_arena.base], rax
  mov [rbx + eng_arena.cap], rax
  mov [rbx + eng_arena.used], rax
  return
endproc
