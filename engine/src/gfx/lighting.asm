; Point lights and sun shadow cascades, CPU side.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

section .bss
alignb 32
global g_lights, g_light_count
g_lights:       resb MAX_LIGHTS * eng_light_size
g_light_count:  resd 1

section .rodata
align 16
xyz_mask:       dd -1, -1, -1, 0
last_row:       dd 0.0, 0.0, 0.0, 1.0
x_axis:         dd 1.0, 0.0, 0.0, 0.0
abs_mask:       dd 0x7fffffff, 0, 0, 0
half:           dd 0.5
one:            dd 1.0
two:            dd 2.0
steep:          dd 0.99

section .data
align 4
global g_splits, g_texel_scale
g_splits:       dd 0.0, 10.0, 35.0, 120.0   ; cascade ranges along the view direction
g_texel_scale:  dd 0.0009765625             ; 2 / shadow map size

section .text

; void eng_lights_set(const eng_light *lights, u32 count)
proc eng_lights_set
  cmp esi, MAX_LIGHTS
  ja .too_many
  mov [rel g_light_count], esi
  mov ecx, esi
  shl ecx, 5
  mov rsi, rdi
  lea rdi, [rel g_lights]
  rep movsb
  return
.too_many:
  panic "eng_lights_set: more than 256 lights"
endproc

; lighting_frame(globals *). Camera matrix, position, projection and sun are already set.
; Each cascade is an orthographic box around the bounding sphere of its view slice. The
; sphere's size never changes and its centre snaps to texels, so shadow edges don't shimmer.
; All cascades share the last one's depth range. A caster inside a smaller cascade's square
; then never matters to a larger one, and culling skips it there.
proc lighting_frame, 16
  ; Camera forward is row 3 of the matrix
  vmovss xmm8, [rdi + globals.matrices + 12]
  vinsertps xmm8, xmm8, [rdi + globals.matrices + 28], 0x10
  vinsertps xmm8, xmm8, [rdi + globals.matrices + 44], 0x28

  ; k2 = tan^2 of the half diagonal field of view
  vmovss xmm9, [rel one]
  vdivss xmm0, xmm9, [rdi + globals.proj]
  vdivss xmm1, xmm9, [rdi + globals.proj + 4]
  vmulss xmm9, xmm0, xmm0
  vfmadd231ss xmm9, xmm1, xmm1

  ; Light basis: s towards the sun, r right, u up
  vmovups xmm10, [rdi + globals.sun_dir]
  vandps xmm10, xmm10, [rel xyz_mask]
  vmovaps xmm11, [rel x_axis]
  vmovshdup xmm0, xmm10
  vandps xmm0, xmm0, [rel abs_mask]
  vucomiss xmm0, [rel steep]
  ja .have_right
  vxorps xmm1, xmm1, xmm1
  vpermilps xmm11, xmm10, 0b11001110   ; (z, w, x, w)
  vsubps xmm2, xmm1, xmm11
  vblendps xmm11, xmm11, xmm2, 0b0100  ; (z, 0, -x, 0)
  vdpps xmm0, xmm11, xmm11, 0x7f
  vsqrtps xmm0, xmm0
  vdivps xmm11, xmm11, xmm0
.have_right:
  vpermilps xmm0, xmm10, 0xc9          ; cross(s, r)
  vpermilps xmm1, xmm11, 0xd2
  vpermilps xmm2, xmm10, 0xd2
  vpermilps xmm3, xmm11, 0xc9
  vmulps xmm12, xmm0, xmm1
  vfnmadd231ps xmm12, xmm2, xmm3

  vmovups xmm13, [rdi + globals.cam_pos]
  vandps xmm13, xmm13, [rel xyz_mask]
  lea rsi, [rdi + globals.matrices + 64 * CASCADES]
  lea rdx, [rdi + globals.planes + 96 * CASCADES]
  lea r8, [rdi + globals.cascade_texel + 4 * (CASCADES - 1)]
  lea r9, [rel g_splits + 4 * (CASCADES - 1)]
  mov ecx, CASCADES                    ; largest first
.cascade:
  ; Smallest sphere around the slice [n, f]: centre at distance xmm4, radius xmm5
  vmovss xmm0, [r9]                    ; n
  vmovss xmm1, [r9 + 4]                ; f
  vsubss xmm2, xmm1, xmm0              ; f - n
  vaddss xmm3, xmm1, xmm0              ; f + n
  vmulss xmm4, xmm3, xmm9
  vucomiss xmm4, xmm2
  jb .inside
  vmovaps xmm4, xmm1                   ; wide view: the far cap decides
  vsqrtss xmm5, xmm9, xmm9
  vmulss xmm5, xmm5, xmm1
  jmp .sphere
.inside:
  vaddss xmm4, xmm9, [rel one]
  vmulss xmm4, xmm4, xmm3
  vmulss xmm4, xmm4, [rel half]        ; (f + n)(1 + k2) / 2
  vmulss xmm5, xmm0, xmm0
  vfmadd231ss xmm5, xmm1, xmm1
  vmulss xmm5, xmm5, xmm9
  vmulss xmm5, xmm5, [rel two]         ; 2 (n^2 + f^2) k2
  vfmadd231ss xmm5, xmm2, xmm2
  vmulss xmm3, xmm3, xmm9
  vfmadd231ss xmm5, xmm3, xmm3
  vsqrtss xmm5, xmm5, xmm5
  vmulss xmm5, xmm5, [rel half]
.sphere:
  vmulss xmm6, xmm5, [rel g_texel_scale]
  vmovss [r8], xmm6                    ; world size of a shadow texel
  vbroadcastss xmm4, xmm4
  vfmadd213ps xmm4, xmm8, xmm13        ; world centre
  vdpps xmm0, xmm11, xmm4, 0x71
  vdpps xmm1, xmm12, xmm4, 0x71
  vdpps xmm2, xmm10, xmm4, 0x71
  vdivss xmm0, xmm0, xmm6
  vroundss xmm0, xmm0, xmm0, 0
  vmulss xmm0, xmm0, xmm6              ; cx, snapped
  vdivss xmm1, xmm1, xmm6
  vroundss xmm1, xmm1, xmm1, 0
  vmulss xmm1, xmm1, xmm6              ; cy, snapped

  ; Culling planes. Inside: |dot(r, p) - cx| <= radius, same for u, and dot(s, p) >= cs - radius.
  ; Nothing is cut off towards the sun.
  vxorps xmm7, xmm7, xmm7
  vsubss xmm14, xmm5, xmm0
  vinsertps xmm3, xmm11, xmm14, 0x30
  vmovups [rdx], xmm3
  vsubps xmm3, xmm7, xmm11
  vaddss xmm14, xmm5, xmm0
  vinsertps xmm3, xmm3, xmm14, 0x30
  vmovups [rdx + 16], xmm3
  vsubss xmm14, xmm5, xmm1
  vinsertps xmm3, xmm12, xmm14, 0x30
  vmovups [rdx + 32], xmm3
  vsubps xmm3, xmm7, xmm12
  vaddss xmm14, xmm5, xmm1
  vinsertps xmm3, xmm3, xmm14, 0x30
  vmovups [rdx + 48], xmm3
  cmp ecx, CASCADES
  jne .have_range
  vsubss xmm14, xmm5, xmm2
  vinsertps xmm15, xmm10, xmm14, 0x30  ; (s, radius - cs) of the largest
  vaddss xmm14, xmm5, xmm5
  vbroadcastss xmm14, xmm14
  vmovaps [rsp], xmm14
.have_range:
  vmovups [rdx + 64], xmm15
  vmovups [rdx + 80], xmm7

  ; Rows: (r, -cx) / radius, (u, -cy) / radius, (s, radius - cs) / 2 radius, (0 0 0 1)
  vbroadcastss xmm5, xmm5
  vsubss xmm0, xmm7, xmm0
  vinsertps xmm0, xmm11, xmm0, 0x30
  vdivps xmm0, xmm0, xmm5
  vsubss xmm1, xmm7, xmm1
  vinsertps xmm1, xmm12, xmm1, 0x30
  vdivps xmm1, xmm1, xmm5
  vdivps xmm2, xmm15, [rsp]
  vmovaps xmm3, [rel last_row]
  vunpcklps xmm4, xmm0, xmm1
  vunpckhps xmm5, xmm0, xmm1
  vunpcklps xmm6, xmm2, xmm3
  vunpckhps xmm7, xmm2, xmm3
  vmovlhps xmm0, xmm4, xmm6
  vmovhlps xmm1, xmm6, xmm4
  vmovlhps xmm2, xmm5, xmm7
  vmovhlps xmm3, xmm7, xmm5
  vmovups [rsi], xmm0
  vmovups [rsi + 16], xmm1
  vmovups [rsi + 32], xmm2
  vmovups [rsi + 48], xmm3
  sub rsi, 64
  sub rdx, 96
  sub r8, 4
  sub r9, 4
  dec ecx
  jnz .cascade
  return
endproc
