; Engine main loop.
%include "abi.inc"
%include "engine.inc"

%define EXIT_VALIDATION 3

extern cpu_init, window_init, window_poll, window_shutdown, g_win_quit, g_win_w, g_win_h
extern timers_report, g_cpu_ns
extern gfx_init, gfx_frame, gfx_idle, gfx_shutdown, log_u64

section .rodata
align 8
ns_to_s:  dq 1.0e-9

section .bss
alignb 8
frame:    resb eng_frame_size

; int eng_run(const eng_desc *desc)
proc eng_run, 8, rbx, r12, r13, r14
  mov rbx, rdi
  call cpu_init
  test eax, eax
  jnz .cpu_ok
  panic "CPU lacks AVX2, FMA or BMI2"
.cpu_ok:
  mov rdi, [rbx + eng_desc.title]
  mov esi, [rbx + eng_desc.width]
  mov edx, [rbx + eng_desc.height]
  mov ecx, [rbx + eng_desc.flags]
  call window_init
  mov edi, [rbx + eng_desc.flags]
  call gfx_init
  xor edi, edi
  call eng_jobs_init
  mov rax, [rbx + eng_desc.init]
  test rax, rax
  jz .start
  mov rdi, [rbx + eng_desc.user]
  call rax
.start:
  call eng_time_ns
  mov r12, rax                         ; start
  mov r13, rax                         ; previous frame
  xor r14d, r14d                       ; submitted frames

.loop:
  call window_poll
  cmp dword [rel g_win_quit], 0
  jne .stop
  call eng_time_ns
  mov rcx, rax
  sub rcx, r13
  mov r13, rax
  sub rax, r12
  vxorpd xmm2, xmm2, xmm2
  vcvtsi2sd xmm0, xmm2, rax
  vcvtsi2sd xmm1, xmm2, rcx
  vmulsd xmm0, xmm0, [rel ns_to_s]
  vmulsd xmm1, xmm1, [rel ns_to_s]
  vcvtsd2ss xmm1, xmm1, xmm1
  vmovsd [rel frame + eng_frame.time], xmm0
  vmovss [rel frame + eng_frame.dt], xmm1
  mov [rel frame + eng_frame.index], r14
  mov eax, [rel g_win_w]
  mov [rel frame + eng_frame.width], eax
  mov eax, [rel g_win_h]
  mov [rel frame + eng_frame.height], eax

  mov rax, [rbx + eng_desc.update]
  test rax, rax
  jz .render
  mov rdi, [rbx + eng_desc.user]
  lea rsi, [rel frame]
  call rax
  call eng_time_ns
  sub rax, r13
  add [rel g_cpu_ns], rax
.render:
  lea rdi, [rel frame]
  call gfx_frame
  add r14, rax
  mov rax, [rbx + eng_desc.max_frames]
  test rax, rax
  jz .loop
  cmp r14, rax
  jb .loop

.stop:
  call gfx_idle
  mov rax, [rbx + eng_desc.shutdown]
  test rax, rax
  jz .report
  mov rdi, [rbx + eng_desc.user]
  call rax
.report:
  call eng_jobs_shutdown
  log "engine: "
  mov rdi, r14
  call log_u64
  log " frames, last "
  mov edi, [rel g_win_w]
  call log_u64
  log "x"
  mov edi, [rel g_win_h]
  call log_u64
  log ", average us "
  mov rax, r13
  sub rax, r12
  xor edx, edx
  mov ecx, 1000
  div rcx
  xor edx, edx
  mov ecx, 1
  test r14, r14
  cmovz r14, rcx
  div r14
  mov rdi, rax
  call log_u64
  log 10
  call timers_report
  call gfx_shutdown
  mov ebx, eax
  call window_shutdown
  xor eax, eax
  test ebx, ebx
  jz .exit
  log "engine: validation errors: "
  mov edi, ebx
  call log_u64
  log 10
  mov eax, EXIT_VALIDATION
.exit:
  return
endproc
