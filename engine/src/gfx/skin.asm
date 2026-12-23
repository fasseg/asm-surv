; ENG_FX: private copies of meshes for skinned characters. Hands out and takes back their ids, draw slots
; and vertices, and gathers the frame's pose jobs.
;
; What a destroyed copy held is free again at different times:
; - Vertices and draw slots at once. Only the GPU writes posed vertices, and whatever poses the next copy there
;   runs behind the frames in flight, as every pose of a living copy does. Draw commands are each frame's own.
; - The id after FRAMES_IN_FLIGHT more frames. Frames in flight read the mesh table by id when they run, and
;   the table is shared: the entry must stay as it was until they are done. There are DYN_IDS ids for
;   DYN_MESHES copies, so that even all of them can go and come back in one frame without waiting for the GPU.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "pak.inc"
%include "fx.inc"

%if LODS != 4
  %error draw slots are counted in fours here
%endif

extern g_mesh_table, g_mesh_table_gpu, g_dyn_vertex, g_dyn_mesh_end, g_dyn_bin_end, scene_gpu_changed
extern g_submitted, gfx_idle

section .bss
alignb 32
global g_skin_job_count, g_skin_jobs, g_skin_bones, g_skin_bone_count, g_dyn_state
g_skin_jobs:       resb MAX_SKIN_JOBS * skin_job_size
g_skin_bones:      resb MAX_BONES * 48
dyn_info:          resd DYN_IDS * 4          ; per copy: src vertex, dst vertex, count, first skin vertex. How its job starts
dyn_job:           resd DYN_IDS              ; 1 + its job among this frame's
resting:           resd DYN_IDS * 2          ; ring of destroyed copies: copy, frames submitted by then
ranges:            resd (DYN_MESHES + 1) * 2 ; free vertices by address: first, count. Neighbours are merged, so no more than this
id_free:           resq DYN_IDS / 64         ; a bit per free copy below the scene's mesh count
bin_free:          resq DYN_MESHES / 64      ; the same for draw slots below g_dyn_bin: opaque,
                   resq DYN_MASKED / 64      ; cut-out
bin_base:          resd 2                    ; first draw slot of the copies, per class
g_dyn_state:       resb DYN_IDS              ; COPY_*
g_skin_job_count:  resd 1
g_skin_bone_count: resd 1
skin_lost:         resd 1                    ; said once
first_copy:        resd 1                    ; id of copy 0. 0 until a scene is loaded: no mesh is below it
range_count:       resd 1
rest_head:         resd 1
rest_count:        resd 1
used:              resb eng_skin_usage_size  ; kept up: copies, cutouts, vertices, waits, unposed

section .rodata
align 4
sphere_slack:      dd 1.6                    ; poses reach beyond the bind pose

section .data
align 4
global g_skin_bones_before
g_skin_bones_before: dd -1                   ; first bone of the last eng_skin_pose

section .text

; skin_reset: all copies are free. Called once the scene's meshes and draw slots are laid out.
proc skin_reset
  mov eax, [rel g_dyn_mesh_end]
  sub eax, DYN_IDS
  mov [rel first_copy], eax
  mov eax, [rel g_dyn_vertex]
  mov [rel ranges], eax
  mov dword [rel ranges + 4], DYN_VERTICES
  mov dword [rel range_count], 1
  mov rax, [rel g_dyn_bin]
  mov [rel bin_base], rax
  return
endproc

; bit_take(u64 *bits, ecx = words) -> eax = the lowest bit set, taken out, or -1. Clobbers rdx.
bit_take:
  xor edx, edx
.word:
  mov rax, [rdi + rdx * 8]
  test rax, rax
  jnz .found
  inc edx
  cmp edx, ecx
  jb .word
  mov eax, -1
  ret
.found:
  bsf rax, rax
  btr qword [rdi + rdx * 8], rax
  shl edx, 6
  add eax, edx
  ret

; range_take(u32 count) -> eax = first vertex or -1. count > 0.
; Best fit, the lowest of equals: the sizes of a game's meshes come back, so a hole is mostly filled exactly
; by what left it, and small copies do not eat into the large runs.
range_take:
  lea r8, [rel ranges]
  mov ecx, [rel range_count]
  mov r10d, -1                         ; the best one
  mov edx, -1                          ; its count
  xor esi, esi
.range:
  cmp esi, ecx
  jae .chosen
  mov r9d, [r8 + rsi * 8 + 4]
  cmp r9d, edi
  jb .next
  cmp r9d, edx
  jae .next
  mov edx, r9d
  mov r10d, esi
  cmp r9d, edi
  je .chosen                           ; fits exactly
.next:
  inc esi
  jmp .range
.chosen:
  mov eax, -1
  cmp r10d, eax
  je .done
  lea r9, [r8 + r10 * 8]
  mov eax, [r9]
  cmp edx, edi
  je .whole
  add [r9], edi                        ; the rest stays free
  sub [r9 + 4], edi
.done:
  ret
.whole:
  sub ecx, r10d
  dec ecx                              ; ranges behind it move down
  mov rdi, r9
  lea rsi, [r9 + 8]
  rep movsq
  dec dword [rel range_count]
  ret

; range_give(u32 first, u32 count): free again, merged with free neighbours. count > 0.
range_give:
  lea r8, [rel ranges]
  mov ecx, [rel range_count]
  xor edx, edx                         ; the first range behind it
.find:
  cmp edx, ecx
  jae .found
  cmp [r8 + rdx * 8], edi
  ja .found
  inc edx
  jmp .find
.found:
  lea r9, [r8 + rdx * 8]
  lea r10d, [rdi + rsi]                ; where it ends
  test edx, edx
  jz .not_before
  mov eax, [r9 - 8]
  add eax, [r9 - 4]
  cmp eax, edi
  jne .not_before
  add [r9 - 4], esi                    ; the one before grows
  cmp edx, ecx
  jae .done
  cmp r10d, [r9]
  jne .done
  mov eax, [r9 + 4]                    ; and takes in the one behind
  add [r9 - 4], eax
  sub ecx, edx
  dec ecx
  mov rdi, r9
  lea rsi, [r9 + 8]
  rep movsq
  dec dword [rel range_count]
.done:
  ret
.not_before:
  cmp edx, ecx
  jae .insert
  cmp r10d, [r9]
  jne .insert
  mov [r9], edi                        ; the one behind grows downwards
  add [r9 + 4], esi
  ret
.insert:
  lea r10, [r8 + rcx * 8]
.shift:
  cmp r10, r9
  jbe .place
  mov rax, [r10 - 8]
  mov [r10], rax
  sub r10, 8
  jmp .shift
.place:
  mov [r9], edi
  mov [r9 + 4], esi
  inc dword [rel range_count]
  ret

; bin_take(ebx = class) -> eax = first of LODS draw slots or -1
bin_take:
  lea rdi, [rel bin_free]
  mov ecx, DYN_MESHES / 64
  test ebx, ebx
  jz .search
  add rdi, DYN_MESHES / 8
  mov ecx, DYN_MASKED / 64
.search:
  call bit_take
  cmp eax, -1
  je .fresh
  lea rdx, [rel bin_base]
  shl eax, 2
  add eax, [rdx + rbx * 4]
  ret
.fresh:
  lea rdx, [rel g_dyn_bin]
  lea rcx, [rel g_dyn_bin_end]
  mov ecx, [rcx + rbx * 4]
  cmp [rdx + rbx * 4], ecx
  jae .none
  mov eax, [rdx + rbx * 4]
  add dword [rdx + rbx * 4], LODS      ; draws reach this far now
.none:
  ret

; bin_give(eax = first draw slot)
bin_give:
  xor ecx, ecx
  cmp eax, [rel g_opaque_bins]
  setae cl
  lea rdx, [rel bin_base]
  sub eax, [rdx + rcx * 4]
  shr eax, 2
  lea rdx, [rel bin_free]
  jecxz .set
  add rdx, DYN_MESHES / 8
.set:
  bts qword [rdx], rax
  ret

; id_take -> eax = copy or -1
id_take:
  lea rdi, [rel id_free]
  mov ecx, DYN_IDS / 64
  call bit_take
  cmp eax, -1
  jne .done
  mov ecx, [rel g_scene + eng_scene.mesh_count]
  cmp ecx, [rel g_dyn_mesh_end]
  jae .done
  inc dword [rel g_scene + eng_scene.mesh_count]
  mov eax, ecx
  sub eax, [rel first_copy]
.done:
  ret

; skin_release(u32 frames): destroyed copies that have rested for so many submitted frames become free ids.
; gfx_frame waits for the frame FRAMES_IN_FLIGHT before the one it records, so by the time that many have been
; submitted since, every frame that could still read the copy's mesh entry has left the GPU.
skin_release:
  mov ecx, [rel rest_count]
  test ecx, ecx
  jz .done
  mov edx, [rel rest_head]
  mov r8d, [rel g_submitted]
  lea r9, [rel resting]
  lea r10, [rel g_dyn_state]
  lea r11, [rel id_free]
.copy:
  mov eax, r8d
  sub eax, [r9 + rdx * 8 + 4]
  cmp eax, edi
  jb .store
  mov eax, [r9 + rdx * 8]
  mov byte [r10 + rax], COPY_FREE
  bts qword [r11], rax
  inc edx
  and edx, DYN_IDS - 1
  dec ecx
  jnz .copy
.store:
  mov [rel rest_head], edx
  mov [rel rest_count], ecx
.done:
  ret

; u32 eng_skin_create(u32 mesh, u32 skin_first, u32 vertex_count)
; Copies the mesh entry, pointing it at vertices and draw slots of its own. The lowest free of each are taken,
; so the same calls after everything was destroyed lead to the same layout.
proc eng_skin_create, 8, rbx, r12, r13, r14, r15
  cmp edi, [rel first_copy]            ; a mesh of the pak
  jae .full
  test edx, edx
  jz .full
  cmp dword [rel used + eng_skin_usage.copies], DYN_MESHES
  jae .full
  mov r12d, edi
  mov r13d, esi
  mov r14d, edx
  mov edi, FRAMES_IN_FLIGHT
  call skin_release
  mov edi, r14d
  call range_take
  cmp eax, -1
  je .full
  mov r15d, eax                        ; first vertex
  mov rax, [rel g_mesh_table]
  imul ecx, r12d, pak_mesh_size
  mov eax, [rax + rcx + pak_mesh.first_bin]
  xor ebx, ebx
  cmp eax, [rel g_opaque_bins]
  setae bl                             ; class: 0 opaque, 1 cut-out
  call bin_take
  cmp eax, -1
  je .no_bin
  mov [rsp], eax
  call id_take
  cmp eax, -1
  jne .has_id
  cmp dword [rel rest_count], 0
  je .no_id
  inc dword [rel used + eng_skin_usage.waits]
  call gfx_idle                        ; ids are short but some only rest: they are free once the GPU is done
  xor edi, edi
  call skin_release
  call id_take
  cmp eax, -1
  je .no_id
.has_id:
  lea rcx, [rel g_dyn_state]
  mov byte [rcx + rax], COPY_NEW
  lea rcx, [rel dyn_job]
  mov dword [rcx + rax * 4], 0
  inc dword [rel used + eng_skin_usage.copies]
  inc dword [rel used + eng_skin_usage.unposed]
  add [rel used + eng_skin_usage.cutouts], ebx
  add [rel used + eng_skin_usage.vertices], r14d
  mov ebx, eax
  add ebx, [rel first_copy]            ; the new id
  mov r9, [rel g_mesh_table]
  imul r10d, r12d, pak_mesh_size
  imul r11d, ebx, pak_mesh_size
  add r10, r9                          ; source entry
  add r11, r9                          ; new entry
  shl eax, 4
  lea rcx, [rel dyn_info]
  mov edx, [r10 + pak_mesh.vertex_offset]
  mov [rcx + rax], edx
  mov [rcx + rax + 4], r15d
  mov [rcx + rax + 8], r14d
  mov [rcx + rax + 12], r13d
  mov rsi, r10
  mov rdi, r11
  mov ecx, pak_mesh_size / 4
  rep movsd
  mov eax, [rsp]
  mov [r11 + pak_mesh.first_bin], eax
  mov [r11 + pak_mesh.vertex_offset], r15d
  vmovss xmm0, [r11 + pak_mesh.sphere + 12]
  vmulss xmm0, xmm0, [rel sphere_slack]
  vmovss [r11 + pak_mesh.sphere + 12], xmm0
  mov rdi, [rel g_mesh_table_gpu]
  imul eax, ebx, pak_mesh_size
  add rdi, rax
  mov rsi, r11
  mov ecx, pak_mesh_size / 4
  rep movsd
  sfence
  mov edi, STALE_COMMANDS
  call scene_gpu_changed
  mov eax, ebx
  return
.no_id:
  mov eax, [rsp]
  call bin_give
.no_bin:
  mov edi, r15d
  mov esi, r14d
  call range_give
.full:
  mov eax, ENG_NO_MESH
  return
endproc

; void eng_skin_destroy(u32 mesh)
; No instance may still show it: scene_gpu's write_commands ends the program over one that does.
proc eng_skin_destroy, 0, rbx, r12
  cmp edi, ENG_NO_MESH
  je .done
  mov ebx, edi
  sub ebx, [rel first_copy]
  cmp ebx, DYN_IDS
  jae .bad
  lea rax, [rel g_dyn_state]
  movzx ecx, byte [rax + rbx]
  dec ecx
  cmp ecx, COPY_POSED - COPY_NEW
  ja .bad
  cmp ecx, 1                           ; never posed
  sbb dword [rel used + eng_skin_usage.unposed], 0
  mov byte [rax + rbx], COPY_RESTING
  mov eax, ebx
  shl eax, 4
  lea r12, [rel dyn_info]
  add r12, rax
  ; Its pose of this frame would write into vertices that are somebody else's by then
  lea rax, [rel dyn_job]
  mov edx, [rax + rbx * 4]
  dec edx
  cmp edx, [rel g_skin_job_count]
  jae .no_job
  shl edx, 5
  lea rax, [rel g_skin_jobs]
  mov ecx, [r12 + 4]
  cmp [rax + rdx + skin_job.dst], ecx
  jne .no_job
  mov dword [rax + rdx + skin_job.count], 0
.no_job:
  mov edi, [r12 + 4]
  mov esi, [r12 + 8]
  sub [rel used + eng_skin_usage.vertices], esi
  call range_give
  mov rax, [rel g_mesh_table]
  mov ecx, ebx
  add ecx, [rel first_copy]
  imul ecx, ecx, pak_mesh_size
  mov eax, [rax + rcx + pak_mesh.first_bin]
  xor ecx, ecx
  cmp eax, [rel g_opaque_bins]
  setae cl
  sub [rel used + eng_skin_usage.cutouts], ecx
  call bin_give
  dec dword [rel used + eng_skin_usage.copies]
  mov eax, [rel rest_head]
  add eax, [rel rest_count]
  and eax, DYN_IDS - 1
  lea rcx, [rel resting]
  mov [rcx + rax * 8], ebx
  mov edx, [rel g_submitted]
  mov [rcx + rax * 8 + 4], edx
  inc dword [rel rest_count]
  mov edi, STALE_COMMANDS              ; has write_commands look for instances of it
  call scene_gpu_changed
.done:
  return
.bad:
  panic "eng_skin_destroy: not a skinned mesh"
endproc

; void eng_skin_pose(const u32 *meshes, u32 mesh_count, const float *bones, u32 bone_count)
; bones 0: those of the call before, as for clothes on a body.
proc eng_skin_pose, 0, rbx, r12, r13
  mov r8, rdi
  mov r11d, esi
  mov r9d, [rel g_skin_job_count]
  lea r10d, [r9 + rsi]
  cmp r10d, MAX_SKIN_JOBS
  ja .lost
  mov ebx, [rel g_skin_bones_before]   ; first bone
  test rdx, rdx
  jz .jobs
  mov ebx, [rel g_skin_bone_count]
  lea eax, [rbx + rcx]
  cmp eax, MAX_BONES
  ja .lost
  mov [rel g_skin_bone_count], eax
  mov [rel g_skin_bones_before], ebx
  mov rsi, rdx
  imul eax, ebx, 48
  lea rdi, [rel g_skin_bones]
  add rdi, rax
  imul ecx, ecx, 12
  rep movsd
.jobs:
  cmp ebx, -1
  je .done
  mov [rel g_skin_job_count], r10d
  mov eax, r9d
  shl eax, 5
  lea rdi, [rel g_skin_jobs]
  add rdi, rax
  lea r12, [rel dyn_info]
  lea rsi, [rel dyn_job]
  xor r13d, r13d                       ; copies posed for the first time
.mesh:
  test r11d, r11d
  jz .posed
  mov eax, [r8]
  sub eax, [rel first_copy]
  cmp eax, DYN_IDS
  jae .bad
  lea rcx, [rel g_dyn_state]
  movzx edx, byte [rcx + rax]
  cmp edx, COPY_POSED
  je .known
  cmp edx, COPY_NEW
  jne .bad
  mov byte [rcx + rax], COPY_POSED
  inc r13d
.known:
  mov ecx, eax
  shl ecx, 4
  vmovups xmm0, [r12 + rcx]
  ; Posed twice in a frame: the jobs would write at the same time, the earlier one is dropped
  mov edx, [rsi + rax * 4]
  dec edx
  cmp edx, r9d
  jae .only
  shl edx, 5
  lea r10, [rel g_skin_jobs]
  mov ecx, [r12 + rcx + 4]
  cmp [r10 + rdx + skin_job.dst], ecx
  jne .only
  mov dword [r10 + rdx + skin_job.count], 0
.only:
  inc r9d
  mov [rsi + rax * 4], r9d
  vmovups [rdi], xmm0
  mov [rdi + skin_job.first_bone], ebx
  add rdi, skin_job_size
  add r8, 4
  dec r11d
  jmp .mesh
.posed:
  sub [rel used + eng_skin_usage.unposed], r13d
  test r13d, r13d
  jz .done
  mov edi, STALE_COMMANDS              ; they are drawn from now on
  call scene_gpu_changed
.done:
  return
.lost:                                 ; what follows must not take somebody else's bones
  mov dword [rel g_skin_bones_before], -1
  cmp dword [rel skin_lost], 0
  jne .done
  mov dword [rel skin_lost], 1
  log "eng_skin_pose: too many meshes or bones in one frame, some keep their pose"
  return
.bad:
  panic "eng_skin_pose: not a skinned mesh"
endproc

; int eng_skin_posed(u32 mesh)
proc eng_skin_posed
  xor eax, eax
  sub edi, [rel first_copy]
  cmp edi, DYN_IDS
  jae .done
  lea rcx, [rel g_dyn_state]
  cmp byte [rcx + rdi], COPY_POSED
  sete al
.done:
  return
endproc

; void eng_skin_usage_get(eng_skin_usage *out)
proc eng_skin_usage_get, 0, rbx
  mov rbx, rdi
  mov edi, FRAMES_IN_FLIGHT
  call skin_release
  lea rsi, [rel used]
  mov rdi, rbx
  mov ecx, eng_skin_usage_size / 4
  rep movsd
  mov dword [rbx + eng_skin_usage.copy_limit], DYN_MESHES
  mov dword [rbx + eng_skin_usage.cutout_limit], DYN_MASKED
  mov dword [rbx + eng_skin_usage.vertex_limit], DYN_VERTICES
  mov eax, [rel rest_count]
  mov [rbx + eng_skin_usage.resting], eax
  mov eax, [rel g_skin_bone_count]
  mov [rbx + eng_skin_usage.bones], eax
  mov ecx, [rel range_count]
  mov [rbx + eng_skin_usage.free_ranges], ecx
  lea rsi, [rel ranges]
  xor eax, eax
.range:
  test ecx, ecx
  jz .done
  mov edx, [rsi + 4]
  cmp edx, eax
  cmova eax, edx
  add rsi, 8
  dec ecx
  jmp .range
.done:
  mov [rbx + eng_skin_usage.largest_free], eax
  return
endproc
