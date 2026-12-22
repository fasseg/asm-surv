; Demo. Options: --validate, --vsync, --frames N
; Keys: Esc quits, F toggles fullscreen, M toggles mouse capture
%include "abi.inc"
%include "engine.inc"

section .rodata
title:       db "engine-asm demo", 0

section .data
align 8
desc:
istruc eng_desc
  at .title,  dq title
  at .width,  dd 1280
  at .height, dd 720
  at .update, dq update
iend

section .bss
fullscreen:  resd 1
captured:    resd 1

section .text
global _start:function
_start:
  xor ebp, ebp
  mov rdi, [rsp]
  lea rsi, [rsp + 8]
  and rsp, -16
  call parse_args
  lea rdi, [rel desc]
  call eng_run
  mov edi, eax
  ccall exit                           ; run libc and driver atexit handlers

; parse_args(argc, argv). argv is NULL terminated.
proc parse_args, 0, rbx
  lea rbx, [rsi + 8]
.next:
  mov rdi, [rbx]
  test rdi, rdi
  jz .done
  add rbx, 8
  lstr rsi, "--validate"
  call eng_streq
  test eax, eax
  jz .vsync
  or dword [rel desc + eng_desc.flags], ENG_VALIDATION
  jmp .next
.vsync:
  mov rdi, [rbx - 8]
  lstr rsi, "--vsync"
  call eng_streq
  test eax, eax
  jz .frames
  or dword [rel desc + eng_desc.flags], ENG_VSYNC
  jmp .next
.frames:
  mov rdi, [rbx - 8]
  lstr rsi, "--frames"
  call eng_streq
  test eax, eax
  jz .bad
  mov rdi, [rbx]
  test rdi, rdi
  jz .bad
  add rbx, 8
  call eng_parse_u64
  mov [rel desc + eng_desc.max_frames], rax
  jmp .next
.bad:
  panic "usage: demo [--validate] [--vsync] [--frames N]"
.done:
  return
endproc

; void update(void *user, const eng_frame *frame)
proc update, 0, rbx
  call eng_input_get
  mov rbx, [rax + eng_input.keys_pressed]
  bt rbx, KEY_ESC
  jnc .fullscreen
  call eng_quit
.fullscreen:
  bt rbx, KEY_F
  jnc .capture
  mov edi, [rel fullscreen]
  xor edi, 1
  mov [rel fullscreen], edi
  call eng_fullscreen
.capture:
  bt rbx, KEY_M
  jnc .done
  mov edi, [rel captured]
  xor edi, 1
  mov [rel captured], edi
  call eng_mouse_capture
.done:
  return
endproc
