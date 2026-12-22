; Batch transform and culling kernels, AVX2 + FMA, 8 objects per iteration.
%include "abi.inc"
%include "engine.inc"

; Transpose 4 columns of 8 values into rows: object k in the low lane, k + 4 in the high.
; Rows 0..3 end up in d, b, t, c.
%macro to_rows 5                       ; register numbers a, b, c, d, t
  vunpcklps ymm%5, ymm%1, ymm%2
  vunpckhps ymm%1, ymm%1, ymm%2
  vunpcklps ymm%2, ymm%3, ymm%4
  vunpckhps ymm%3, ymm%3, ymm%4
  vunpcklpd ymm%4, ymm%5, ymm%2
  vunpckhpd ymm%2, ymm%5, ymm%2
  vunpcklpd ymm%5, ymm%1, ymm%3
  vunpckhpd ymm%3, ymm%1, ymm%3
%endmacro

; Emits the kernel. %1 = name, %2 = store instruction. Full-width stores, front to back.
%define TAIL_IN    64                  ; after the local eng_transforms
%define TAIL_OUT   (TAIL_IN + 8 * 32)
%macro transforms_kernel 2
proc %1, TAIL_OUT + 384, rbx, r12, r13, r14, r15
  lea rax, [rdx + rdx * 2]
  shl rax, 4
  add rsi, rax                         ; out + begin * 48
  mov r8,  [rdi + eng_transforms.px]
  mov r9,  [rdi + eng_transforms.py]
  mov r10, [rdi + eng_transforms.pz]
  mov r11, [rdi + eng_transforms.qx]
  mov r12, [rdi + eng_transforms.qy]
  mov r13, [rdi + eng_transforms.qz]
  mov r14, [rdi + eng_transforms.qw]
  mov r15, [rdi + eng_transforms.scale]
  lea rax, [rdx + 8]
  cmp rax, rcx
  ja .tail
align 32
.loop:
  vmovups ymm0, [r11 + rdx * 4]        ; x
  vmovups ymm1, [r12 + rdx * 4]        ; y
  vmovups ymm2, [r13 + rdx * 4]        ; z
  vmovups ymm3, [r14 + rdx * 4]        ; w
  vmovups ymm4, [r15 + rdx * 4]        ; s
  vaddps ymm7, ymm4, ymm4
  vmulps ymm5, ymm0, ymm7              ; X = 2sx
  vmulps ymm6, ymm1, ymm7              ; Y = 2sy
  vmulps ymm7, ymm2, ymm7              ; Z = 2sz
  vmulps ymm8, ymm3, ymm5              ; wX
  vmulps ymm9, ymm3, ymm6              ; wY
  vmulps ymm10, ymm3, ymm7             ; wZ
  vmovaps ymm3, ymm4
  vfnmadd231ps ymm3, ymm2, ymm7        ; s - zZ, shared by m00 and m11

  vmovaps ymm11, ymm3
  vfnmadd231ps ymm11, ymm1, ymm6       ; m00 = s - zZ - yY
  vfnmadd231ps ymm3, ymm0, ymm5        ; m11 = s - zZ - xX
  vfnmadd231ps ymm4, ymm0, ymm5
  vfnmadd231ps ymm4, ymm1, ymm6        ; m22 = s - xX - yY
  vmovaps ymm12, ymm10
  vfmsub231ps ymm12, ymm0, ymm6        ; m01 = xY - wZ
  vfmadd231ps ymm10, ymm0, ymm6        ; m10 = xY + wZ
  vmovaps ymm13, ymm9
  vfmadd231ps ymm13, ymm0, ymm7        ; m02 = xZ + wY
  vfmsub231ps ymm9, ymm0, ymm7         ; m20 = xZ - wY
  vmovaps ymm14, ymm8
  vfmsub231ps ymm14, ymm1, ymm7        ; m12 = yZ - wX
  vfmadd231ps ymm8, ymm1, ymm7         ; m21 = yZ + wX

  vmovups ymm0, [r8 + rdx * 4]
  vmovups ymm2, [r9 + rdx * 4]
  vmovups ymm6, [r10 + rdx * 4]
  to_rows 11, 12, 13, 0, 1             ; matrix row 0: ymm 0 12 1 13
  to_rows 10, 3, 14, 2, 5              ; matrix row 1: ymm 2 3 5 14
  to_rows 9, 8, 4, 6, 7                ; matrix row 2: ymm 6 8 7 4

  ; low lanes: objects 0..3
  vinsertf128 ymm15, ymm0, xmm2, 1
  %2 [rsi + 0], ymm15
  vinsertf128 ymm15, ymm6, xmm12, 1
  %2 [rsi + 32], ymm15
  vinsertf128 ymm15, ymm3, xmm8, 1
  %2 [rsi + 64], ymm15
  vinsertf128 ymm15, ymm1, xmm5, 1
  %2 [rsi + 96], ymm15
  vinsertf128 ymm15, ymm7, xmm13, 1
  %2 [rsi + 128], ymm15
  vinsertf128 ymm15, ymm14, xmm4, 1
  %2 [rsi + 160], ymm15
  ; high lanes: objects 4..7
  vperm2f128 ymm15, ymm0, ymm2, 0x31
  %2 [rsi + 192], ymm15
  vperm2f128 ymm15, ymm6, ymm12, 0x31
  %2 [rsi + 224], ymm15
  vperm2f128 ymm15, ymm3, ymm8, 0x31
  %2 [rsi + 256], ymm15
  vperm2f128 ymm15, ymm1, ymm5, 0x31
  %2 [rsi + 288], ymm15
  vperm2f128 ymm15, ymm7, ymm13, 0x31
  %2 [rsi + 320], ymm15
  vperm2f128 ymm15, ymm14, ymm4, 0x31
  %2 [rsi + 352], ymm15

  add rsi, 384
  mov rdx, rax
  add rax, 8
  cmp rax, rcx
  jbe .loop
.tail:
  sub rcx, rdx
  jle .done
  ; 1..7 left: copy inputs to the stack, build 8 there, copy the real ones back
  mov ebx, ecx
  mov r12, rsi
  mov r13, rdi
  xor r9d, r9d
  lea r10, [rsp + TAIL_IN]
.stream:
  mov rsi, [r13 + r9 * 8]
  lea rsi, [rsi + rdx * 4]
  mov [rsp + r9 * 8], r10
  mov rdi, r10
  mov ecx, ebx
  rep movsd
  add r10, 32
  inc r9d
  cmp r9d, 8
  jb .stream
  mov rdi, rsp
  lea rsi, [rsp + TAIL_OUT]
  xor edx, edx
  mov ecx, 8
  call eng_transforms_build
  mov rdi, r12
  lea rsi, [rsp + TAIL_OUT]
  lea ecx, [rbx + rbx * 2]
  shl ecx, 2
  rep movsd
.done:
  %ifidn %2, vmovntps
    sfence
  %endif
  vzeroupper
  return
endproc
%endmacro

; void eng_transforms_build(const eng_transforms *t, float *out, u64 begin, u64 end)
; Writes object i as a row-major 3x4 matrix at out + i * 12. Quaternions must be unit length.
transforms_kernel eng_transforms_build, vmovups

; Same, bypassing the cache. For mapped GPU memory and outputs larger than L2; out + begin * 12 must be 32-byte aligned.
transforms_kernel eng_transforms_stream, vmovntps

section .rodata
align 32
iota:        dd 0, 1, 2, 3, 4, 5, 6, 7
tail_mask:   times 8 dd -1
             times 8 dd 0

; u64 eng_cull_spheres(const eng_spheres *s, const float planes[24], u64 begin, u64 end, u32 *out)
; Appends indices of spheres touching the frustum and returns how many.
; out must have room for (end - begin) rounded up to a multiple of 8.
proc eng_cull_spheres, 24 * 32 + 32, rbx, r12, r13, r14, r15
  mov r15, rsp
  add r15, 31
  and r15, -32                         ; broadcast planes, 32-byte aligned
  xor eax, eax
.splat:
  vbroadcastss ymm0, [rsi + rax]
  vmovaps [r15 + rax * 8], ymm0
  add eax, 4
  cmp eax, 96
  jb .splat
  mov r9,  [rdi + eng_spheres.x]
  mov r10, [rdi + eng_spheres.y]
  mov r11, [rdi + eng_spheres.z]
  mov r12, [rdi + eng_spheres.r]
  mov r13, 0x0101010101010101
  mov r14, 0x0706050403020100
  mov rdi, r8                          ; write cursor
  vmovd xmm7, edx
  vpbroadcastd ymm7, xmm7
  vpaddd ymm7, ymm7, [rel iota]        ; indices of this group
  mov eax, 8
  vmovd xmm8, eax
  vpbroadcastd ymm8, xmm8

%macro plane_test 1
  vmovaps ymm4, [r15 + %1 * 128]
  vmovaps ymm5, [r15 + %1 * 128 + 96]
  vfmadd213ps ymm4, ymm0, ymm3         ; nx * x + r
  vfmadd231ps ymm5, ymm1, [r15 + %1 * 128 + 32]
  vfmadd231ps ymm4, ymm2, [r15 + %1 * 128 + 64]
  vaddps ymm4, ymm4, ymm5
%endmacro
%macro test_group 0                    ; ymm0..3 = x y z r -> eax = visible bits
  plane_test 0
  vmovaps ymm6, ymm4
  %assign %%p 1
  %rep 5
    plane_test %%p
    vorps ymm6, ymm6, ymm4             ; sign set = outside some plane
    %assign %%p %%p + 1
  %endrep
  vmovmskps eax, ymm6
  xor eax, 0xff
%endmacro
%macro emit_group 0                    ; left-pack visible indices
  popcnt ebx, eax
  pdep rax, rax, r13
  imul rax, rax, 0xff
  pext rax, r14, rax
  vmovq xmm4, rax
  vpmovzxbd ymm4, xmm4
  vpermd ymm4, ymm4, ymm7
  vmovdqu [rdi], ymm4
  lea rdi, [rdi + rbx * 4]
%endmacro

  lea rsi, [rdx + 8]
  cmp rsi, rcx
  ja .tail
align 32
.loop:
  vmovups ymm0, [r9 + rdx * 4]
  vmovups ymm1, [r10 + rdx * 4]
  vmovups ymm2, [r11 + rdx * 4]
  vmovups ymm3, [r12 + rdx * 4]
  test_group
  emit_group
  vpaddd ymm7, ymm7, ymm8
  mov rdx, rsi
  add rsi, 8
  cmp rsi, rcx
  jbe .loop
.tail:
  sub rcx, rdx
  jle .done
  lea rax, [rel tail_mask + 32]
  shl ecx, 2
  sub rax, rcx
  vmovdqu ymm9, [rax]
  vmaskmovps ymm0, ymm9, [r9 + rdx * 4]
  vmaskmovps ymm1, ymm9, [r10 + rdx * 4]
  vmaskmovps ymm2, ymm9, [r11 + rdx * 4]
  vmaskmovps ymm3, ymm9, [r12 + rdx * 4]
  test_group
  vmovmskps ecx, ymm9
  and eax, ecx
  emit_group
.done:
  mov rax, rdi
  sub rax, r8
  shr rax, 2
  vzeroupper
  return
endproc
