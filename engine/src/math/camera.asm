; sin/cos, 4x4 matrices and the camera. Matrices are column-major, vectors are columns.
; World: right-handed, y up. Clip: Vulkan, reverse-Z with an infinite far plane.
%include "abi.inc"
%include "engine.inc"

%macro ps8 2
  %1: times 8 dd %2
%endmacro

section .rodata
align 32
ps8 k_2_pi,   0.636619772367581
ps8 k_pi2_hi, 0x3fc90fdb               ; pi/2 rounded to f32
ps8 k_pi2_lo, 0xb33bbd2e               ; remainder
ps8 k_s1,    -1.6666654611e-1
ps8 k_s2,     8.3321608736e-3
ps8 k_s3,    -1.9515295891e-4
ps8 k_c1,     4.166664568298827e-2
ps8 k_c2,    -1.388731625493765e-3
ps8 k_c3,     2.443315711809948e-5
ps8 k_half,   0.5
ps8 k_one,    1.0
ps8 k_i1,     1
load_mask:    times 8 dd -1
              times 8 dd 0
sign_all:     times 4 dd 0x80000000
f_half:       dd 0.5

; sincos_ps: ymm0 = angles -> ymm0 = sin, ymm1 = cos. Clobbers ymm2..7.
; Accurate to about 1e-7 for |x| < 8192.
global sincos_ps:function
section .text
align 16
sincos_ps:
  vmulps ymm2, ymm0, [rel k_2_pi]
  vcvtps2dq ymm3, ymm2                 ; quadrant
  vcvtdq2ps ymm2, ymm3
  vfnmadd231ps ymm0, ymm2, [rel k_pi2_hi]
  vfnmadd231ps ymm0, ymm2, [rel k_pi2_lo]
  vmulps ymm4, ymm0, ymm0              ; r^2
  vmovaps ymm5, [rel k_s3]
  vfmadd213ps ymm5, ymm4, [rel k_s2]
  vfmadd213ps ymm5, ymm4, [rel k_s1]
  vmulps ymm5, ymm5, ymm4
  vfmadd213ps ymm5, ymm0, ymm0         ; sin r
  vmovaps ymm6, [rel k_c3]
  vfmadd213ps ymm6, ymm4, [rel k_c2]
  vfmadd213ps ymm6, ymm4, [rel k_c1]
  vmulps ymm6, ymm6, ymm4
  vsubps ymm6, ymm6, [rel k_half]
  vfmadd213ps ymm6, ymm4, [rel k_one]  ; cos r
  vpslld ymm2, ymm3, 31                ; odd quadrant swaps sin and cos
  vblendvps ymm0, ymm5, ymm6, ymm2
  vblendvps ymm1, ymm6, ymm5, ymm2
  vpsrld ymm4, ymm3, 1
  vpslld ymm4, ymm4, 31                ; bit 1 of q
  vpaddd ymm3, ymm3, [rel k_i1]
  vpsrld ymm3, ymm3, 1
  vpslld ymm3, ymm3, 31                ; bit 1 of q + 1
  vxorps ymm0, ymm0, ymm4
  vxorps ymm1, ymm1, ymm3
  ret

; void eng_sincos(const float *angles, float *sin, float *cos, u64 n)
proc eng_sincos
  sub rcx, 8
  jb .tail
.loop:
  vmovups ymm0, [rdi]
  call sincos_ps
  vmovups [rsi], ymm0
  vmovups [rdx], ymm1
  add rdi, 32
  add rsi, 32
  add rdx, 32
  sub rcx, 8
  jae .loop
.tail:
  add rcx, 8
  jz .done
  shl ecx, 2
  lea rax, [rel load_mask + 32]
  sub rax, rcx
  vmovups ymm8, [rax]
  vmaskmovps ymm0, ymm8, [rdi]
  call sincos_ps
  vmaskmovps [rsi], ymm8, ymm0
  vmaskmovps [rdx], ymm8, ymm1
.done:
  vzeroupper
  return
endproc

; void eng_mat4_mul(float out[16], const float a[16], const float b[16]). out may alias.
proc eng_mat4_mul
  vbroadcastf128 ymm0, [rsi]
  vbroadcastf128 ymm1, [rsi + 16]
  vbroadcastf128 ymm2, [rsi + 32]
  vbroadcastf128 ymm3, [rsi + 48]
  vmovups ymm4, [rdx]                  ; two columns of b at a time
  vmovups ymm5, [rdx + 32]
%macro mul_columns 2                   ; b columns, result
  vpermilps ymm6, %1, 0x00
  vmulps %2, ymm6, ymm0
  vpermilps ymm6, %1, 0x55
  vfmadd231ps %2, ymm6, ymm1
  vpermilps ymm6, %1, 0xaa
  vfmadd231ps %2, ymm6, ymm2
  vpermilps ymm6, %1, 0xff
  vfmadd231ps %2, ymm6, ymm3
%endmacro
  mul_columns ymm4, ymm7
  mul_columns ymm5, ymm8
  vmovups [rdi], ymm7
  vmovups [rdi + 32], ymm8
  vzeroupper
  return
endproc

; void eng_camera_matrix(const eng_camera *c, float aspect, float out[16])
; World to clip. Yaw 0 looks down -z, positive pitch looks up.
; Rows are written out directly instead of multiplying projection by view:
;   right * f / aspect,  up * -f,  (0 0 0 near),  -back
proc eng_camera_matrix, 32
  vmovss [rsp + 16], xmm0              ; aspect
  vmovss xmm1, [rdi + eng_camera.fov_y]
  vmulss xmm1, xmm1, [rel f_half]
  vmovsd xmm0, [rdi + eng_camera.yaw]  ; yaw, pitch
  vmovlhps xmm0, xmm0, xmm1            ; yaw, pitch, fov / 2, 0
  call sincos_ps
  vmovshdup xmm2, xmm0                 ; sin pitch
  vmovshdup xmm3, xmm1                 ; cos pitch
  vmovhlps xmm4, xmm1, xmm1
  vmovhlps xmm5, xmm0, xmm0
  vdivss xmm4, xmm4, xmm5              ; f = 1 / tan(fov / 2)
  vxorps xmm15, xmm15, xmm15

  ; row 0: right = (cy, 0, -sy) * f / aspect
  vdivss xmm5, xmm4, [rsp + 16]
  vmulss xmm6, xmm1, xmm5
  vmulss xmm7, xmm0, xmm5
  vxorps xmm7, xmm7, [rel sign_all]
  vmovlhps xmm6, xmm6, xmm7            ; may carry junk in lanes 1 and 3
  vblendps xmm6, xmm15, xmm6, 0b0101

  ; row 1: up = (sy sp, cp, cy sp) * -f
  vxorps xmm4, xmm4, [rel sign_all]
  vmulss xmm8, xmm2, xmm4              ; -f sp
  vmulss xmm9, xmm0, xmm8
  vmulss xmm10, xmm3, xmm4
  vmulss xmm11, xmm1, xmm8
  vinsertps xmm9, xmm9, xmm10, 0x10
  vinsertps xmm9, xmm9, xmm11, 0x28    ; lane 2, zero lane 3

  ; row 3: -back = (-sy cp, sp, -cy cp)
  vxorps xmm10, xmm3, [rel sign_all]
  vmulss xmm11, xmm0, xmm10
  vmulss xmm12, xmm1, xmm10
  vinsertps xmm11, xmm11, xmm2, 0x10
  vinsertps xmm11, xmm11, xmm12, 0x28

  ; w of each row = -dot(row, position)
  vmovsd xmm0, [rdi + eng_camera.pos]
  vinsertps xmm0, xmm0, [rdi + eng_camera.pos + 8], 0x20
  vxorps xmm0, xmm0, [rel sign_all]
  vdpps xmm1, xmm6, xmm0, 0x78         ; result into lane 3
  vblendps xmm6, xmm6, xmm1, 0b1000
  vdpps xmm1, xmm9, xmm0, 0x78
  vblendps xmm9, xmm9, xmm1, 0b1000
  vdpps xmm1, xmm11, xmm0, 0x78
  vblendps xmm11, xmm11, xmm1, 0b1000
  vmovss xmm10, [rdi + eng_camera.near]
  vpslldq xmm10, xmm10, 12             ; row 2 = (0, 0, 0, near)

  ; rows to columns
  vunpcklps xmm0, xmm6, xmm9
  vunpckhps xmm1, xmm6, xmm9
  vunpcklps xmm2, xmm10, xmm11
  vunpckhps xmm3, xmm10, xmm11
  vmovlhps xmm4, xmm0, xmm2
  vmovhlps xmm5, xmm2, xmm0
  vmovlhps xmm6, xmm1, xmm3
  vmovhlps xmm7, xmm3, xmm1
  vmovups [rsi], xmm4
  vmovups [rsi + 16], xmm5
  vmovups [rsi + 32], xmm6
  vmovups [rsi + 48], xmm7
  vzeroupper
  return
endproc

; void eng_frustum_planes(const float world_to_clip[16], float planes[24])
; (nx, ny, nz, d) pointing inwards: left, right, bottom, top, near, and an always-true far.
proc eng_frustum_planes
  vmovups xmm0, [rdi]
  vmovups xmm1, [rdi + 16]
  vmovups xmm2, [rdi + 32]
  vmovups xmm3, [rdi + 48]
  vunpcklps xmm4, xmm0, xmm1
  vunpckhps xmm5, xmm0, xmm1
  vunpcklps xmm6, xmm2, xmm3
  vunpckhps xmm7, xmm2, xmm3
  vmovlhps xmm0, xmm4, xmm6            ; row 0
  vmovhlps xmm1, xmm6, xmm4            ; row 1
  vmovlhps xmm2, xmm5, xmm7            ; row 2
  vmovhlps xmm3, xmm7, xmm5            ; row 3
%macro put_plane 1                     ; normalize xmm4 by its xyz length
  vdpps xmm5, xmm4, xmm4, 0x7f
  vsqrtps xmm5, xmm5
  vdivps xmm4, xmm4, xmm5
  vmovups [rsi + %1 * 16], xmm4
%endmacro
  vaddps xmm4, xmm3, xmm0
  put_plane 0
  vsubps xmm4, xmm3, xmm0
  put_plane 1
  vsubps xmm4, xmm3, xmm1              ; clip y points down
  put_plane 2
  vaddps xmm4, xmm3, xmm1
  put_plane 3
  vsubps xmm4, xmm3, xmm2
  put_plane 4
  vmovups [rsi + 80], xmm2             ; (0, 0, 0, near)
  return
endproc
