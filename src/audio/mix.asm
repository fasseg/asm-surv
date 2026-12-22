; Mix kernels, eight frames at a time. See mix.h, and mix_ref.c for the same maths in C.
%include "abi.inc"

section .rodata
align 32
ramp:      dd 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0
k_half:    times 8 dd 0.5
k_1_5:     times 8 dd 1.5
k_2_5:     times 8 dd 2.5
k_2:       times 8 dd 2.0
k_frac:    times 8 dd 0x33800000        ; 2^-24
k_scale:   times 8 dd 0x38000000        ; 2^-15
k_8:       dd 8.0

section .text

; ymm0, ymm1 = eight 32.32 positions, ymm15 = their step per group. Clobbers rax, rdx.
; rdx = pos, rcx = step
%macro positions 0
    mov rax, rdx
  %assign i 0
  %rep 8
    mov [rsp + i * 8], rax
    add rax, rcx
    %assign i i + 1
  %endrep
    vmovdqu ymm0, [rsp]
    vmovdqu ymm1, [rsp + 32]
    shl rcx, 3
    vmovq xmm15, rcx
    vpbroadcastq ymm15, xmm15
%endmacro

; ymm2 = whole frames, ymm3 = fraction 0..1, then steps the positions
%macro split 0
    vshufps ymm2, ymm0, ymm1, 0xdd
    vpermq ymm2, ymm2, 0xd8
    vshufps ymm3, ymm0, ymm1, 0x88
    vpermq ymm3, ymm3, 0xd8
    vpsrld ymm3, ymm3, 8
    vcvtdq2ps ymm3, ymm3
    vmulps ymm3, ymm3, [k_frac]
    vpaddq ymm0, ymm0, ymm15
    vpaddq ymm1, ymm1, ymm15
%endmacro

%macro gather 2                         ; dst, address
    vpcmpeqd ymm14, ymm14, ymm14
    vpgatherdd %1, %2, ymm14
%endmacro
%macro low_half 2                       ; dst, pairs of i16
    vpslld %1, %2, 16
    vpsrad %1, %1, 16
    vcvtdq2ps %1, %1
%endmacro
%macro high_half 2
    vpsrad %1, %2, 16
    vcvtdq2ps %1, %1
%endmacro

; Catmull-Rom through ymm8..ymm11 at ymm3, result in ymm12. Clobbers ymm13, ymm14.
%macro cubic 0
    vsubps ymm12, ymm11, ymm8
    vmulps ymm12, ymm12, [k_half]
    vsubps ymm13, ymm9, ymm10
    vfmadd231ps ymm12, ymm13, [k_1_5]   ; c3
    vmovaps ymm13, ymm8
    vfnmadd231ps ymm13, ymm9, [k_2_5]
    vfmadd231ps ymm13, ymm10, [k_2]
    vfnmadd231ps ymm13, ymm11, [k_half] ; c2
    vfmadd213ps ymm12, ymm3, ymm13
    vsubps ymm14, ymm10, ymm8
    vmulps ymm14, ymm14, [k_half]       ; c1
    vfmadd213ps ymm12, ymm3, ymm14
    vfmadd213ps ymm12, ymm3, ymm9
    vmulps ymm12, ymm12, [k_scale]
%endmacro

; void mix_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames)
proc mix_resample_mono, 64
    test r8d, r8d
    jle .done
    positions
.next:
    split
    gather ymm4, [rsi + ymm2 * 2 - 2]
    gather ymm5, [rsi + ymm2 * 2 + 2]
    low_half ymm8, ymm4
    high_half ymm9, ymm4
    low_half ymm10, ymm5
    high_half ymm11, ymm5
    cubic
    vmovups [rdi], ymm12
    add rdi, 32
    sub r8d, 8
    jg .next
.done:
    vzeroupper
    return
endproc

; void mix_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames)
proc mix_resample_stereo, 64
    test r8d, r8d
    jle .done
    positions
.next:
    split
    gather ymm4, [rsi + ymm2 * 4 - 4]
    gather ymm5, [rsi + ymm2 * 4]
    gather ymm6, [rsi + ymm2 * 4 + 4]
    gather ymm7, [rsi + ymm2 * 4 + 8]
    low_half ymm8, ymm4
    low_half ymm9, ymm5
    low_half ymm10, ymm6
    low_half ymm11, ymm7
    cubic
    vmovaps ymm2, ymm12                 ; left
    high_half ymm8, ymm4
    high_half ymm9, ymm5
    high_half ymm10, ymm6
    high_half ymm11, ymm7
    cubic
    vunpcklps ymm4, ymm2, ymm12
    vunpckhps ymm5, ymm2, ymm12
    vperm2f128 ymm6, ymm4, ymm5, 0x20
    vperm2f128 ymm7, ymm4, ymm5, 0x31
    vmovups [rdi], ymm6
    vmovups [rdi + 32], ymm7
    add rdi, 64
    sub r8d, 8
    jg .next
.done:
    vzeroupper
    return
endproc

; void mix_lowpass(float *buf, int frames, int channels, float coeff, float state[2])
proc mix_lowpass
    test esi, esi
    jle .done
    vmovsldup xmm0, xmm0                ; coeff for both channels
    cmp edx, 2
    je .stereo
    vmovss xmm1, [rcx]
.mono_next:
    vmovss xmm2, [rdi]
    vsubss xmm2, xmm2, xmm1
    vfmadd231ss xmm1, xmm0, xmm2
    vmovss [rdi], xmm1
    add rdi, 4
    dec esi
    jnz .mono_next
    vmovss [rcx], xmm1
    return
.stereo:
    vmovq xmm1, [rcx]
.stereo_next:
    vmovq xmm2, [rdi]
    vsubps xmm2, xmm2, xmm1
    vfmadd231ps xmm1, xmm0, xmm2
    vmovlps [rdi], xmm1
    add rdi, 8
    dec esi
    jnz .stereo_next
    vmovlps [rcx], xmm1
.done:
    return
endproc

; ymm0, ymm1 = left and right gains of eight frames, ymm2, ymm3 = change per group. rcx = gain[4]
%macro gains 0
    vbroadcastss ymm2, [rcx + 8]
    vbroadcastss ymm3, [rcx + 12]
    vbroadcastss ymm0, [rcx]
    vbroadcastss ymm1, [rcx + 4]
    vfmadd231ps ymm0, ymm2, [ramp]
    vfmadd231ps ymm1, ymm3, [ramp]
    vbroadcastss ymm4, [k_8]
    vmulps ymm2, ymm2, ymm4
    vmulps ymm3, ymm3, ymm4
%endmacro

; void mix_add_mono(float *out, const float *in, int frames, const float gain[4])
proc mix_add_mono
    test edx, edx
    jle .done
    gains
.next:
    vmovups ymm4, [rsi]
    vmulps ymm5, ymm4, ymm1
    vmulps ymm4, ymm4, ymm0
    vunpcklps ymm6, ymm4, ymm5
    vunpckhps ymm7, ymm4, ymm5
    vperm2f128 ymm4, ymm6, ymm7, 0x20
    vperm2f128 ymm5, ymm6, ymm7, 0x31
    vaddps ymm4, ymm4, [rdi]
    vaddps ymm5, ymm5, [rdi + 32]
    vmovups [rdi], ymm4
    vmovups [rdi + 32], ymm5
    vaddps ymm0, ymm0, ymm2
    vaddps ymm1, ymm1, ymm3
    add rsi, 32
    add rdi, 64
    sub edx, 8
    jg .next
.done:
    vzeroupper
    return
endproc

; void mix_add_stereo(float *out, const float *in, int frames, const float gain[4])
proc mix_add_stereo
    test edx, edx
    jle .done
    gains
.next:
    vunpcklps ymm6, ymm0, ymm1
    vunpckhps ymm7, ymm0, ymm1
    vperm2f128 ymm4, ymm6, ymm7, 0x20
    vperm2f128 ymm5, ymm6, ymm7, 0x31
    vmovups ymm6, [rdi]
    vmovups ymm7, [rdi + 32]
    vfmadd231ps ymm6, ymm4, [rsi]
    vfmadd231ps ymm7, ymm5, [rsi + 32]
    vmovups [rdi], ymm6
    vmovups [rdi + 32], ymm7
    vaddps ymm0, ymm0, ymm2
    vaddps ymm1, ymm1, ymm3
    add rsi, 64
    add rdi, 64
    sub edx, 8
    jg .next
.done:
    vzeroupper
    return
endproc
