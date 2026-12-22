; CPU side of the scene: pak loading, instance arrays, camera and sun.
%include "abi.inc"
%include "engine.inc"
%include "pak.inc"

%define SYS_open       2
%define SYS_fstat      5
%define STAT_SIZE      144
%define STAT_ST_SIZE   48
%define PROT_READ      1
%define MAP_PRIVATE    2
%define MADV_WILLNEED  3
%define MADV_DONTNEED  4
%define MAX_CAPACITY   (1 << 24)        ; instances: keeps every 32-bit product of it in range

%define STALE_MOVED    1                ; as in gfx.inc
%define STALE_ALL      3
%define FX_MESHES      1024             ; DYN_MESHES in gfx.inc

extern scene_gpu_load, scene_gpu_changed, scene_gpu_touch, g_flags, log_u64

section .bss
alignb 32
global g_scene, g_scene_loaded, g_camera, g_scene_arena, g_debug
g_scene:         resb eng_scene_size
alignb 8
g_scene_arena:   resb eng_arena_size
g_camera:        resb eng_camera_size
g_scene_loaded:  resd 1
g_debug:         resd 1
alignb 8
extra:           resq 2                 ; address, size

section .data
align 4
global g_sun
g_sun:           dd 0.4082483, 0.8164966, 0.4082483

section .text

; int check_section(u64 off, u64 count, u64 stride, u64 file_size). 1 = in bounds and aligned.
check_section:
  xor eax, eax
  imul rsi, rdx                        ; both fit in 32 bits, no overflow
  test edi, 63
  jnz .bad
  cmp rdi, rcx
  ja .bad
  sub rcx, rdi
  cmp rsi, rcx
  ja .bad
  mov eax, 1
.bad:
  ret

%macro section_ok 3                    ; count field, offset field, stride
  mov rdi, [rbx + pak_header.%2]
  mov esi, [rbx + pak_header.%1]
  mov edx, %3
  mov rcx, r12
  call check_section
  test eax, eax
  jz .bad
%endmacro

; int pak_valid(const pak_header *, u64 file_size)
; Guards against truncated or foreign files. Deep checks live in `cooker --check`.
proc pak_valid, 0, rbx, r12
  mov rbx, rdi
  mov r12, rsi
  cmp r12, pak_header_size
  jb .bad
  cmp dword [rbx + pak_header.magic], PAK_MAGIC
  jne .bad
  mov eax, [rbx + pak_header.version]
  dec eax
  cmp eax, PAK_VERSION
  jae .bad
  test eax, eax
  jz .no_extra
  mov rdi, [rbx + pak_header.extra_off]
  mov rax, [rbx + pak_header.extra_size]
  test edi, 63
  jnz .bad
  cmp rdi, r12
  ja .bad
  mov rcx, r12
  sub rcx, rdi
  cmp rax, rcx
  ja .bad
.no_extra:
  cmp [rbx + pak_header.file_size], r12
  jne .bad
  cmp dword [rbx + pak_header.mesh_count], 0
  je .bad
  section_ok vertex_count, vertices_off, PAK_VERTEX_SIZE
  section_ok index_count, indices_off, 4
  section_ok mesh_count, meshes_off, pak_mesh_size
  section_ok material_count, materials_off, PAK_MATERIAL_SIZE
  section_ok texture_count, textures_off, pak_texture_size
  mov rdi, [rbx + pak_header.instances_off]
  mov esi, [rbx + pak_header.instance_count]
  add rsi, 7
  and rsi, -8
  mov edx, 9 * 4
  mov rcx, r12
  call check_section
  return
.bad:
  xor eax, eax
  return
endproc

; pak_advise(const void *start, u64 size, int advice): madvise on the pages that hold the range
global pak_advise
pak_advise:
  mov eax, edi
  and eax, 4095
  sub rdi, rax
  add rsi, rax
  syscall3 SYS_madvise
  ret

%macro want_section 3                  ; count field, offset field, stride: read it ahead
  mov rdi, [rbx + pak_header.%2]
  add rdi, rbx
  mov esi, [rbx + pak_header.%1]
  imul rsi, rsi, %3
  mov edx, MADV_WILLNEED
  call pak_advise
%endmacro

; int eng_scene_load(const char *path, u64 extra)
proc eng_scene_load, STAT_SIZE + 16, rbx, r12, r13, r14
  cmp dword [rel g_scene_loaded], 0
  jne .fail
  mov r14, rsi
  cmp r14, MAX_CAPACITY
  ja .fail
  xor esi, esi
  syscall3 SYS_open
  test eax, eax
  js .fail
  mov r13d, eax
  mov edi, eax
  mov rsi, rsp
  syscall3 SYS_fstat
  mov r12, [rsp + STAT_ST_SIZE]
  xor edi, edi
  mov rsi, r12
  mov edx, PROT_READ
  mov r10d, MAP_PRIVATE
  mov r8d, r13d
  xor r9d, r9d
  syscall3 SYS_mmap                    ; fails cleanly on empty files. Pages come in as they are read
  mov rbx, rax
  mov edi, r13d
  syscall3 SYS_close
  cmp rbx, -4096
  ja .fail
  call eng_time_ns
  mov [rsp + STAT_SIZE], rax
  mov rdi, rbx
  mov rsi, r12
  call pak_valid
  test eax, eax
  jz .unmap_fail
  ; The disk starts on everything but the textures, which are read ahead in portions
  want_section vertex_count, vertices_off, PAK_VERTEX_SIZE
  want_section index_count, indices_off, 4
  want_section mesh_count, meshes_off, pak_mesh_size
  want_section material_count, materials_off, PAK_MATERIAL_SIZE
  want_section texture_count, textures_off, pak_texture_size

  ; Nine instance streams of `capacity` elements, then the mesh table and its counts
  mov ecx, [rbx + pak_header.instance_count]
  mov [rel g_scene + eng_scene.count], rcx
  add r14, rcx
  add r14, 15
  and r14, -16
  cmp r14, MAX_CAPACITY
  ja .unmap_fail
  mov [rel g_scene + eng_scene.capacity], r14
  lea rdi, [rel g_scene_arena]
  imul rsi, r14, 10 * 4
  mov eax, [rbx + pak_header.mesh_count]
  add rax, FX_MESHES
  imul rax, rax, pak_mesh_size + 4
  lea rsi, [rsi + rax + 1024]
  call eng_arena_init
  test eax, eax
  js .unmap_fail
  xor r13d, r13d
.array:
  lea rdi, [rel g_scene_arena]
  lea rsi, [r14 * 4]
  mov edx, 64
  call eng_arena_alloc
  lea rcx, [rel g_scene]
  mov [rcx + r13 * 8], rax             ; eight transform streams, then mesh ids
  mov rdi, rax
  mov eax, [rbx + pak_header.instance_count]
  mov ecx, eax
  add rax, 7
  and rax, -8
  imul rax, r13
  lea rsi, [rbx + rax * 4]
  add rsi, [rbx + pak_header.instances_off]
  rep movsd
  inc r13d
  cmp r13d, 9
  jb .array
  lea rdi, [rel g_scene_arena]
  lea rsi, [r14 * 4]
  mov edx, 64
  call eng_arena_alloc
  mov [rel g_scene + eng_scene.tint], rax
  mov rdi, rax
  mov rcx, r14
  mov eax, 0x80ffffff
  rep stosd

  mov eax, [rbx + pak_header.mesh_count]
  mov [rel g_scene + eng_scene.mesh_count], eax
  lea rsi, [rbx + pak_header.bounds_min]
  lea rdi, [rel g_scene + eng_scene.bounds_min]
  mov ecx, 6
  rep movsd
  mov rdi, rbx
  mov rsi, r12
  call scene_gpu_load
  mov dword [rel g_scene_loaded], 1
  log "engine: scene of "
  mov rdi, r12
  shr rdi, 20
  call log_u64
  log " MiB loaded in "
  call eng_time_ns
  sub rax, [rsp + STAT_SIZE]
  xor edx, edx
  mov ecx, 1000000
  div rcx
  mov rdi, rax
  call log_u64
  log " ms", 10
  cmp dword [rbx + pak_header.version], 2
  jb .unmap
  mov rax, [rbx + pak_header.extra_size]
  test rax, rax
  jz .unmap
  mov [rel extra + 8], rax
  mov rax, [rbx + pak_header.extra_off]
  add rax, rbx
  mov [rel extra], rax                 ; the mapping stays, but none of its pages count as ours
  mov rdi, rbx
  mov rsi, r12
  mov edx, MADV_DONTNEED
  call pak_advise
  xor eax, eax
  return
.unmap:
  mov rdi, rbx
  mov rsi, r12
  syscall3 SYS_munmap
  xor eax, eax
  return
.unmap_fail:
  mov rdi, rbx
  mov rsi, r12
  syscall3 SYS_munmap
.fail:
  mov eax, -1
  return
endproc

proc eng_scene_get
  lea rax, [rel g_scene]
  return
endproc

; Transforms, mesh ids or count changed
proc eng_scene_changed
  mov rax, [rel g_scene + eng_scene.count]
  cmp rax, [rel g_scene + eng_scene.capacity]
  ja .too_many
  mov edi, STALE_ALL
  call scene_gpu_changed
  return
.too_many:
  panic "eng_scene.count is larger than its capacity"
endproc

; void eng_scene_touch(u64 first, u64 count, int moved_only)
proc eng_scene_touch
  lea rax, [rdi + rsi]
  cmp rax, [rel g_scene + eng_scene.capacity]
  ja .too_many
  test rsi, rsi
  jz .done
  call scene_gpu_touch
.done:
  return
.too_many:
  panic "eng_scene_touch: outside the scene's capacity"
endproc

; const void *eng_pak_extra(u64 *size)
proc eng_pak_extra
  mov rax, [rel extra + 8]
  mov [rdi], rax
  mov rax, [rel extra]
  return
endproc

; Only transforms changed. Cheaper.
proc eng_scene_moved
  mov edi, STALE_MOVED
  call scene_gpu_changed
  return
endproc

; void eng_debug_set(u32 ENG_DEBUG_* bits)
proc eng_debug_set
  mov [rel g_debug], edi
  return
endproc

; void eng_camera_set(const eng_camera *c)
proc eng_camera_set
  vmovups xmm0, [rdi]
  vmovups xmm1, [rdi + eng_camera_size - 16]
  vmovups [rel g_camera], xmm0
  vmovups [rel g_camera + eng_camera_size - 16], xmm1
  return
endproc

; void eng_sun_set(const float to_sun[3])
proc eng_sun_set
  mov rax, [rdi]
  mov ecx, [rdi + 8]
  mov [rel g_sun], rax
  mov [rel g_sun + 8], ecx
  return
endproc
