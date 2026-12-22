; Fork-join job system: one parallel_for at a time, the caller takes part.
;
; Workers join a job through `gate` (open bit + number inside). The caller closes the
; gate once all chunks are claimed and waits only for workers that are inside, so a
; worker that is slow to wake never delays the frame.
%include "abi.inc"
%include "engine.inc"

%define SYS_open               2
%define SYS_read               0
%define SYS_sched_yield        24
%define SYS_futex              202
%define SYS_sched_setaffinity  203
%define SYS_sched_getaffinity  204
%define FUTEX_WAIT_PRIVATE     128
%define FUTEX_WAKE_PRIVATE     129
%define GATE_OPEN              0x80000000
%define MAX_WORKERS            63
%define IDLE_SPIN_TSC          300000      ; roughly 100 us, then sleep in the kernel
%define JOIN_SPIN_TSC          300000
%define WAKE_FANOUT            2           ; each woken worker wakes this many more

extern g_cpu_waitpkg

section .bss
alignb 64
job_fn:        resq 1
job_ctx:       resq 1
job_count:     resq 1
job_grain:     resq 1
alignb 64
generation:    resd 1                      ; bumped per job, workers wait on it
alignb 64
sleepers:      resd 1
alignb 64
next_index:    resq 1
alignb 64
gate:          resd 1
alignb 64
busy:          resd 1
quit:          resd 1
worker_count:  resd 1
p_workers:     resd 1
p_mask:        resq 1
e_mask:        resq 1
threads:       resq MAX_WORKERS

section .tbss nobits alloc noexec write tls align=4
global jobs_worker_index
jobs_worker_index:  resd 1

section .rodata
path_p:        db "/sys/devices/cpu_core/cpus", 0
path_e:        db "/sys/devices/cpu_atom/cpus", 0

section .text

; spin_until_changed(u32 *addr, u32 old, u32 tsc_budget). 1 = changed, 0 = timed out.
proc spin_until_changed
  mov r9d, edx
  rdtsc
  shl rdx, 32
  or rax, rdx
  lea r8, [rax + r9]                       ; deadline
.again:
  cmp dword [rel g_cpu_waitpkg], 0
  je .no_waitpkg
  umonitor rdi
  cmp [rdi], esi
  jne .changed
  mov eax, r8d
  mov rdx, r8
  shr rdx, 32
  mov ecx, 1                               ; C0.1, the fast-wake state
  umwait ecx
  jmp .check
.no_waitpkg:
  pause
.check:
  cmp [rdi], esi
  jne .changed
  rdtsc
  shl rdx, 32
  or rax, rdx
  cmp rax, r8
  jb .again
  xor eax, eax
  return
.changed:
  mov eax, 1
  return
endproc

; Claim and run chunks until none are left. edi = worker index.
proc run_chunks, 8, rbx, r12, r13
  mov ebx, edi
  mov r12, [rel job_grain]
  mov r13, [rel job_count]
.next:
  mov rsi, r12
  lock xadd [rel next_index], rsi
  cmp rsi, r13
  jae .done
  lea rdx, [rsi + r12]
  cmp rdx, r13
  cmova rdx, r13
  mov rdi, [rel job_ctx]
  mov ecx, ebx
  call [rel job_fn]
  jmp .next
.done:
  return
endproc

; wake_sleepers(n)
proc wake_sleepers
  cmp dword [rel sleepers], 0
  je .done
  mov edx, edi
  lea rdi, [rel generation]
  mov esi, FUTEX_WAKE_PRIVATE
  syscall3 SYS_futex
.done:
  return
endproc

; pthread entry. rdi = worker index, 1-based.
proc worker_main, 8, rbx, r12
  mov ebx, edi
  mov rax, [rel jobs_worker_index wrt ..gottpoff]
  mov [fs:rax], ebx
  lea rdx, [rel p_mask]
  lea rax, [rel e_mask]
  cmp ebx, [rel p_workers]
  cmova rdx, rax
  xor edi, edi                             ; this thread
  mov esi, 8
  syscall3 SYS_sched_setaffinity           ; failure just means no placement
.loop:
  mov r12d, [rel generation]
  cmp dword [rel quit], 0
  jne .exit
  mov eax, [rel gate]
.join:
  test eax, eax
  jns .idle                                ; closed
  lea ecx, [rax + 1]
  lock cmpxchg [rel gate], ecx
  jne .join
  mov edi, ebx
  call run_chunks
  lock dec dword [rel gate]
.idle:
  lea rdi, [rel generation]
  mov esi, r12d
  mov edx, IDLE_SPIN_TSC
  call spin_until_changed
  test eax, eax
  jnz .loop
  lock inc dword [rel sleepers]
  lea rdi, [rel generation]
  mov esi, FUTEX_WAIT_PRIVATE
  mov edx, r12d
  xor r10d, r10d
  syscall3 SYS_futex
  lock dec dword [rel sleepers]
  cmp dword [rel gate], 0
  jns .loop
  mov edi, WAKE_FANOUT
  call wake_sleepers
  jmp .loop
.exit:
  xor eax, eax
  return
endproc

; u64 read_cpu_list(path). Mask from "0-5,8", 0 if missing. CPUs above 63 are ignored.
proc read_cpu_list, 256, rbx
  xor esi, esi
  syscall3 SYS_open
  test eax, eax
  js .missing
  mov ebx, eax
  mov edi, eax
  mov rsi, rsp
  mov edx, 255
  syscall3 SYS_read
  xchg rbx, rax
  mov edi, eax
  syscall3 SYS_close
  test rbx, rbx
  jle .missing
  mov byte [rsp + rbx], 0
  mov rdi, rsp
  xor r8d, r8d
.range:
  call parse_number                        ; eax, advances rdi
  mov ecx, eax
  cmp byte [rdi], '-'
  jne .set
  inc rdi
  mov r9d, ecx
  call parse_number
  mov ecx, r9d
.set:                                      ; bits ecx..eax
  cmp ecx, 63
  ja .next
  cmp ecx, eax
  ja .next
  bts r8, rcx
  inc ecx
  jmp .set
.next:
  cmp byte [rdi], ','
  jne .done
  inc rdi
  jmp .range
.done:
  mov rax, r8
  return
.missing:
  xor eax, eax
  return
endproc

; Internal: rdi = cursor. Returns eax, clobbers edx only.
parse_number:
  xor eax, eax
.next:
  movzx edx, byte [rdi]
  sub edx, '0'
  cmp edx, 9
  ja .done
  imul eax, eax, 10
  add eax, edx
  inc rdi
  jmp .next
.done:
  ret

; u32 eng_jobs_init(u32 max_workers). 0 = one per performance and efficiency core,
; minus the caller. Returns the worker count. Low-power cores are left out.
proc eng_jobs_init, 136, rbx
  mov eax, [rel worker_count]
  test eax, eax
  jnz .running
  mov ebx, edi
  extern cpu_init
  call cpu_init                            ; for the umwait flag
  mov qword [rsp], 0
  xor edi, edi
  mov esi, 128
  mov rdx, rsp
  syscall3 SYS_sched_getaffinity
  lea rdi, [rel path_p]
  call read_cpu_list
  and rax, [rsp]
  mov [rel p_mask], rax
  lea rdi, [rel path_e]
  call read_cpu_list
  and rax, [rsp]
  mov [rel e_mask], rax
  mov rcx, [rel p_mask]
  test rcx, rcx
  jnz .masks_ok
  mov rcx, [rsp]                           ; not hybrid: everything we may run on
  mov [rel p_mask], rcx
  mov qword [rel e_mask], 0
.masks_ok:
  popcnt rcx, rcx
  sub ecx, 1
  adc ecx, 0
  mov [rel p_workers], ecx
  popcnt rax, [rel e_mask]
  add eax, ecx
  mov ecx, MAX_WORKERS
  cmp eax, ecx
  cmova eax, ecx
  test ebx, ebx
  jz .count_ok
  cmp eax, ebx
  cmova eax, ebx
.count_ok:
  mov ebx, eax                             ; target
  mov dword [rel quit], 0
.spawn:
  mov eax, [rel worker_count]
  cmp eax, ebx
  jae .running
  lea rdi, [rel threads]
  lea rdi, [rdi + rax * 8]
  xor esi, esi
  lea rdx, [rel worker_main]
  lea ecx, [rax + 1]
  ccall pthread_create
  test eax, eax
  jnz .running                             ; make do with what we got
  inc dword [rel worker_count]
  jmp .spawn
.running:
  mov eax, [rel worker_count]
  return
endproc

proc eng_jobs_shutdown, 0, rbx, r12
  mov dword [rel quit], 1
  lock inc dword [rel generation]
  mov edi, 0x7fffffff
  call wake_sleepers
  mov r12d, [rel worker_count]
  lea rbx, [rel threads]
.join:
  test r12d, r12d
  jz .done
  mov rdi, [rbx]
  xor esi, esi
  ccall pthread_join
  add rbx, 8
  dec r12d
  jmp .join
.done:
  mov dword [rel worker_count], 0
  return
endproc

; void eng_parallel_for(fn, void *ctx, u64 count, u64 grain)
; fn(void *ctx, u64 begin, u64 end, u32 worker), worker 0 = the caller.
; Call from the main thread. Nested calls run inline on the calling worker.
proc eng_parallel_for, 0, rbx
  test rdx, rdx
  jz .done
  cmp rdx, rcx
  jbe .inline
  cmp dword [rel worker_count], 0
  je .inline
  mov eax, 1
  xchg [rel busy], eax
  test eax, eax
  jnz .inline
  mov eax, 1
  test rcx, rcx
  cmovz rcx, rax
  mov [rel job_fn], rdi
  mov [rel job_ctx], rsi
  mov [rel job_count], rdx
  mov [rel job_grain], rcx
  mov qword [rel next_index], 0
  mov dword [rel gate], GATE_OPEN
  lock inc dword [rel generation]          ; full fence before looking at sleepers
  mov edi, WAKE_FANOUT
  call wake_sleepers
  xor edi, edi
  call run_chunks
  lock and dword [rel gate], ~GATE_OPEN & 0xffffffff
.wait:
  mov esi, [rel gate]
  test esi, esi
  jz .finished
  lea rdi, [rel gate]
  mov edx, JOIN_SPIN_TSC
  call spin_until_changed
  test eax, eax
  jnz .wait
  syscall3 SYS_sched_yield                 ; a worker is probably preempted
  jmp .wait
.finished:
  mov dword [rel busy], 0
.done:
  return
.inline:
  mov rax, rdi
  mov rdi, rsi
  xor esi, esi
  mov r8, [rel jobs_worker_index wrt ..gottpoff]
  mov ecx, [fs:r8]
  call rax
  return
endproc
