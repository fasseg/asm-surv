; GPU timestamps, frame statistics and the overlay text.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

%define INTERVALS      (MARKS - 1)
%define BUCKETS        1024            ; CPU frame times in steps of 10 us, the last takes the rest
%define BUCKET_NS      10000
%define SPACE          37              ; glyph index
%define REFRESH_MASK   15              ; overlay text changes every 16 frames

extern log_u64, g_light_count

section .bss
alignb 8
global g_cpu_ns, g_text, g_overlay
pool:          resq 1
g_cpu_ns:      resq 1                  ; accumulated by the main loop and gfx_frame
last_cpu_ns:   resq 1
cpu_average:   resq 1
samples:       resq 1
ticks:         resq MARKS
totals:        resq INTERVALS          ; ns
averages:      resq INTERVALS          ; ns, exponential
histogram:     resd BUCKETS
used:          resd FRAMES_IN_FLIGHT
first_query:   resd 1
g_overlay:     resd 1
g_text:        resd TEXT_COLS * TEXT_ROWS

section .rodata
%macro label 1
  db %1
  times 8 - %strlen(%1) db 0
%endmacro
labels:
  label "EARLY"
  label "PYRAMID"
  label "LATE"
  label "SHADOW"
  label "LIGHTS"
  label "SHADE"
  label "POST"
s_cpu:         db "CPU", 0
s_gpu:         db "GPU", 0
s_objects:     db "OBJECTS", 0

section .data
vkstruct pool_ci, VkQueryPoolCreateInfo, VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO
  vkf queryType, VK_QUERY_TYPE_TIMESTAMP
  vkf queryCount, MARKS * FRAMES_IN_FLIGHT
endvk

section .text

proc timers_init
  mov rdi, [rel g_dev]
  lea rsi, [rel pool_ci]
  xor edx, edx
  lea rcx, [rel pool]
  vkcall vkCreateQueryPool
  vkcheck "vkCreateQueryPool"
  lea rdi, [rel g_text]
  mov eax, SPACE
  mov ecx, TEXT_COLS * TEXT_ROWS
  rep stosd
  return
endproc

proc timers_shutdown
  mov rdi, [rel g_dev]
  mov rsi, [rel pool]
  xor edx, edx
  vkcall vkDestroyQueryPool
  return
endproc

; void eng_overlay(int on)
proc eng_overlay
  mov [rel g_overlay], edi
  return
endproc

; timers_begin(frame_ctx *). The slot's previous frame is complete, so its results are ready.
proc timers_begin, 16, rbx, r12
  mov rbx, [rdi + frame_ctx.cmd]
  lea rax, [rel g_frames]
  sub rdi, rax
  mov rax, rdi
  xor edx, edx
  mov ecx, frame_ctx_size
  div rcx
  mov r12d, eax                        ; slot
  shl eax, 3                           ; * MARKS
  mov [rel first_query], eax
  lea rcx, [rel used]
  cmp dword [rcx + r12 * 4], 0
  mov dword [rcx + r12 * 4], 1
  je .reset
  mov rdi, [rel g_dev]
  mov rsi, [rel pool]
  mov edx, eax
  mov ecx, MARKS
  mov r8d, MARKS * 8
  lea r9, [rel ticks]
  mov qword [rsp], 8
  mov qword [rsp + 8], VK_QUERY_RESULT_64_BIT
  vkcall vkGetQueryPoolResults
  test eax, eax
  jnz .reset
  call accumulate
.reset:
  mov rdi, rbx
  mov rsi, [rel pool]
  mov edx, [rel first_query]
  mov ecx, MARKS
  vkcall vkCmdResetQueryPool
  return
endproc

; timer_mark(cmd, MARK_*)
proc timer_mark
  mov ecx, [rel first_query]
  add ecx, esi
  mov rdx, [rel pool]
  mov esi, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT
  vkcall vkCmdWriteTimestamp2
  return
endproc

; average += (value - average) / 16. rax = value, memory operand = average. Clobbers rcx.
%macro smooth 1
  mov rcx, %1
  sub rax, rcx
  sar rax, 4
  add rax, rcx
  mov %1, rax
%endmacro

proc accumulate, 0, rbx, r12
  vxorps xmm2, xmm2, xmm2
  vcvtss2sd xmm1, xmm2, [rel g_props + VkPhysicalDeviceProperties.limits + VkPhysicalDeviceLimits.timestampPeriod]
  lea rsi, [rel ticks]
  lea rdi, [rel totals]
  lea r8, [rel averages]
  xor edx, edx
.interval:
  mov rax, [rsi + rdx * 8 + 8]
  sub rax, [rsi + rdx * 8]
  vcvtsi2sd xmm0, xmm2, rax
  vmulsd xmm0, xmm0, xmm1
  vcvtsd2si rax, xmm0
  add [rdi + rdx * 8], rax
  smooth [r8 + rdx * 8]
  inc edx
  cmp edx, INTERVALS
  jb .interval
  mov rax, [rel g_cpu_ns]
  mov rdx, rax
  sub rax, [rel last_cpu_ns]
  mov [rel last_cpu_ns], rdx
  mov r8, rax
  xor edx, edx
  mov ecx, BUCKET_NS
  div rcx
  mov ecx, BUCKETS - 1
  cmp rax, rcx
  cmova rax, rcx
  lea rcx, [rel histogram]
  inc dword [rcx + rax * 4]
  mov rax, r8
  smooth [rel cpu_average]
  mov rax, [rel samples]
  inc qword [rel samples]
  cmp dword [rel g_overlay], 0
  je .done
  test eax, REFRESH_MASK
  jnz .done

  xor edi, edi
  lea rsi, [rel s_cpu]
  mov rdx, [rel cpu_average]
  call text_line_ms
  xor edx, edx
  xor ecx, ecx
  lea r8, [rel averages]
.sum:
  add rdx, [r8 + rcx * 8]
  inc ecx
  cmp ecx, INTERVALS
  jb .sum
  mov edi, 1
  lea rsi, [rel s_gpu]
  call text_line_ms
  xor ebx, ebx
.line:
  lea edi, [rbx + 2]
  lea rsi, [rel labels]
  lea rsi, [rsi + rbx * 8]
  lea rdx, [rel averages]
  mov rdx, [rdx + rbx * 8]
  call text_line_ms
  inc ebx
  cmp ebx, INTERVALS
  jb .line
  mov edi, INTERVALS + 2
  lea rsi, [rel s_objects]
  call text_label
  mov rax, [rel g_scene + eng_scene.count]
  call text_number
.done:
  return
endproc

; text_label(row, cstr) -> rdi = end of the row, where numbers right-align
text_label:
  imul edi, edi, TEXT_COLS * 4
  lea rax, [rel g_text]
  add rdi, rax
  mov r8, rdi
  mov eax, SPACE
  mov ecx, TEXT_COLS
  rep stosd
.next:
  movzx eax, byte [rsi]
  test eax, eax
  jz .done
  sub eax, 'A' - 10
  mov [r8], eax
  add r8, 4
  inc rsi
  jmp .next
.done:
  ret

; rax = value, rdi = end. Writes digits backwards.
text_number:
  mov ecx, 10
.digit:
  xor edx, edx
  div rcx
  sub rdi, 4
  mov [rdi], edx
  test rax, rax
  jnz .digit
  ret

; text_line_ms(row, cstr, u64 ns): "LABEL      1.23"
proc text_line_ms, 8, rbx
  mov rbx, rdx
  call text_label
  mov rax, rbx
  xor edx, edx
  mov ecx, 10000
  div rcx                              ; hundredths of a millisecond
  mov ecx, 10
  %rep 2
    xor edx, edx
    div rcx
    sub rdi, 4
    mov [rdi], edx
  %endrep
  sub rdi, 4
  mov dword [rdi], SPACE - 1           ; dot
  call text_number
  return
endproc

; Averages over the whole run, in microseconds
proc timers_report, 0, rbx, r12
  mov r12, [rel samples]
  test r12, r12
  jz .done
  log "engine: average us: cpu "
  mov rax, [rel g_cpu_ns]
  call .average
  log ", gpu "
  xor eax, eax
  xor ecx, ecx
  lea rdx, [rel totals]
.sum:
  add rax, [rdx + rcx * 8]
  inc ecx
  cmp ecx, INTERVALS
  jb .sum
  call .average
  log " ="
  xor ebx, ebx
.interval:
  log " "
  lea rdi, [rel labels]
  lea rdi, [rdi + rbx * 8]
  extern log_raw
  call log_raw
  log " "
  lea rax, [rel totals]
  mov rax, [rax + rbx * 8]
  call .average
  inc ebx
  cmp ebx, INTERVALS
  jb .interval
  log 10
  log "engine: cpu us: median "
  mov rdi, r12
  shr rdi, 1
  call .percentile
  log ", 99th percentile "
  imul rax, r12, 99
  xor edx, edx
  mov ecx, 100
  div rcx
  mov rdi, rax
  call .percentile
  log 10
.done:
  return
.percentile:                           ; rdi = rank, prints the bucket's lower bound in us
  sub rsp, 8
  lea rdx, [rel histogram]
  xor eax, eax
  xor ecx, ecx
.bucket:
  mov esi, [rdx + rcx * 4]
  add rax, rsi
  cmp rax, rdi
  ja .found
  inc ecx
  cmp ecx, BUCKETS - 1
  jb .bucket
.found:
  imul edi, ecx, BUCKET_NS / 1000
  call log_u64
  add rsp, 8
  ret
.average:                              ; rax = total ns
  sub rsp, 8
  xor edx, edx
  div r12
  xor edx, edx
  mov ecx, 1000
  div rcx
  mov rdi, rax
  call log_u64
  add rsp, 8
  ret
endproc
