; Startup check for the x86-64-v3 baseline.
%include "abi.inc"

%define L1_ECX   ((1 << 12) | (1 << 27) | (1 << 28))   ; FMA, OSXSAVE, AVX
%define L7_EBX   ((1 << 3) | (1 << 5) | (1 << 8))      ; BMI1, AVX2, BMI2

section .bss
global g_cpu_waitpkg
g_cpu_waitpkg: resd 1

; int cpu_init(void). 1 = baseline present.
proc cpu_init, 0, rbx
  xor eax, eax
  cpuid
  cmp eax, 7
  jb .missing
  mov eax, 1
  xor ecx, ecx
  cpuid
  and ecx, L1_ECX
  cmp ecx, L1_ECX
  jne .missing
  xor ecx, ecx
  xgetbv
  and eax, 6                       ; OS saves xmm and ymm
  cmp eax, 6
  jne .missing
  mov eax, 7
  xor ecx, ecx
  cpuid
  and ebx, L7_EBX
  cmp ebx, L7_EBX
  jne .missing
  shr ecx, 5
  and ecx, 1
  mov [rel g_cpu_waitpkg], ecx
  mov eax, 1
  return
.missing:
  xor eax, eax
  return
endproc
