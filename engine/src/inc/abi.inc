; Procedure, string and call macros. Every .asm file includes this first.
%ifndef ABI_INC
%define ABI_INC
bits 64
default rel

section .note.GNU-stack noalloc noexec nowrite progbits
section .text

; proc name [, local_bytes [, callee-saved regs...]]
; Sets up an rbp frame. rsp is 16-byte aligned in the body and locals start at [rsp].
%macro proc 1-*
  %xdefine __name %1
  %assign __n 0
  %assign __loc 0
  section .text
  align 16
  global %1:function (%1.end_ - %1)
%1:
  push rbp
  mov rbp, rsp
  %if %0 > 1
    %assign __loc %2
    %rotate 2
    %rep %0 - 2
      %assign __n __n + 1
      %xdefine __r%[__n] %1
      push %1
      %rotate 1
    %endrep
  %endif
  %assign __loc ((__loc + __n * 8 + 15) & ~15) - __n * 8
  %if __loc > 0
    sub rsp, __loc
  %endif
%endmacro

; Full epilogue. May be used several times per proc.
%macro return 0
  %if __n > 0
    %if __loc > 0
      lea rsp, [rbp - __n * 8]
    %endif
    %assign __i __n
    %rep __n
      pop __r%[__i]
      %assign __i __i - 1
    %endrep
    pop rbp
  %else
    leave
  %endif
  ret
%endmacro

%macro endproc 0
%[__name].end_:
%endmacro

; lstr reg, "text" : address of an anonymous NUL-terminated string
%macro lstr 2+
  [section .rodata]
  %%s: db %2, 0
  __SECT__
  lea %1, [rel %%s]
%endmacro

; Call into a shared library. al = 0 so variadic callees are safe.
%macro ccall 1
  extern %1
  xor eax, eax
  call %1 wrt ..plt
%endmacro

; Address of a data symbol living in a shared library
%macro cdata 2
  extern %2
  mov %1, [rel %2 wrt ..gotpcrel]
%endmacro

%macro syscall3 1
  mov eax, %1
  syscall
%endmacro

%define SYS_write       1
%define SYS_close       3
%define SYS_mmap        9
%define SYS_munmap      11
%define SYS_madvise     28
%define SYS_exit_group  231

; log "text" : text only, no newline
%macro log 1+
  extern log_raw
  lstr rdi, %1
  call log_raw
%endmacro

%macro logln 1+
  extern log_raw
  lstr rdi, %1, 10
  call log_raw
%endmacro

%macro panic 1+
  extern eng_panic
  lstr rdi, %1
  call eng_panic
%endmacro

%endif
