; Mix kernels. See mix.h, and mix_ref.c for the same maths in C.
%include "abi.inc"

section .rodata
align 32
ramp:      dd 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0
k_frac:    dd 0x33800000                ; 2^-24
k_8:       dd 8.0

section .text

; ymm1, ymm2 = the 16 weights for position rdx, rax = its whole frames. Clobbers r10, r11, ymm0, ymm3, ymm4.
; r9 = table
%macro weights 0
    mov rax, rdx
    shr rax, 32
    mov r10d, edx
    mov r11d, edx
    shr r10d, 24
    shl r10d, 6
    and r11d, 0xffffff
    vxorps xmm0, xmm0, xmm0
    vcvtsi2ss xmm0, xmm0, r11d
    vmulss xmm0, xmm0, [k_frac]
    vbroadcastss ymm0, xmm0
    vmovups ymm1, [r9 + r10]
    vmovups ymm2, [r9 + r10 + 32]
    vmovups ymm3, [r9 + r10 + 64]
    vmovups ymm4, [r9 + r10 + 96]
    vsubps ymm3, ymm3, ymm1
    vsubps ymm4, ymm4, ymm2
    vfmadd231ps ymm1, ymm3, ymm0
    vfmadd231ps ymm2, ymm4, ymm0
%endmacro

; Sum of the eight floats in ymm%1 into xmm%1, clobbers xmm%2
%macro total 2
    vextractf128 xmm%2, ymm%1, 1
    vaddps xmm%1, xmm%1, xmm%2
    vmovhlps xmm%2, xmm%2, xmm%1
    vaddps xmm%1, xmm%1, xmm%2
    vmovshdup xmm%2, xmm%1
    vaddss xmm%1, xmm%1, xmm%2
%endmacro

; void mix_resample_mono(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table)
proc mix_resample_mono
    test r8d, r8d
    jle .done
.next:
    weights
    vpmovsxwd ymm5, [rsi + rax * 2 - 14]
    vpmovsxwd ymm6, [rsi + rax * 2 + 2]
    vcvtdq2ps ymm5, ymm5
    vcvtdq2ps ymm6, ymm6
    vmulps ymm5, ymm5, ymm1
    vfmadd231ps ymm5, ymm6, ymm2
    total 5, 6
    vmovss [rdi], xmm5
    add rdi, 4
    add rdx, rcx
    dec r8d
    jnz .next
.done:
    vzeroupper
    return
endproc

; void mix_resample_stereo(float *dst, const i16 *src, u64 pos, u64 step, int frames, const float *table)
proc mix_resample_stereo
    test r8d, r8d
    jle .done
.next:
    weights
    vmovdqu ymm5, [rsi + rax * 4 - 28]
    vmovdqu ymm6, [rsi + rax * 4 + 4]
    vpslld ymm7, ymm5, 16
    vpslld ymm8, ymm6, 16
    vpsrad ymm7, ymm7, 16               ; left
    vpsrad ymm8, ymm8, 16
    vpsrad ymm5, ymm5, 16               ; right
    vpsrad ymm6, ymm6, 16
    vcvtdq2ps ymm7, ymm7
    vcvtdq2ps ymm8, ymm8
    vcvtdq2ps ymm5, ymm5
    vcvtdq2ps ymm6, ymm6
    vmulps ymm7, ymm7, ymm1
    vmulps ymm5, ymm5, ymm1
    vfmadd231ps ymm7, ymm8, ymm2
    vfmadd231ps ymm5, ymm6, ymm2
    total 7, 8
    total 5, 6
    vmovss [rdi], xmm7
    vmovss [rdi + 4], xmm5
    add rdi, 8
    add rdx, rcx
    dec r8d
    jnz .next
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
