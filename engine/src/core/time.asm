%include "abi.inc"

%define CLOCK_MONOTONIC 1

; u64 eng_time_ns(void). libc's version goes through the vDSO, no syscall.
proc eng_time_ns, 16
  mov edi, CLOCK_MONOTONIC
  mov rsi, rsp
  ccall clock_gettime
  imul rax, [rsp], 1000000000
  add rax, [rsp + 8]
  return
endproc
