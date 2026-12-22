; Saves a presented frame as binary PPM.
%include "abi.inc"
%include "gfx.inc"

%define SYS_open     2
%define O_CREATE     0x241             ; WRONLY | CREAT | TRUNC
%define OUT_CHUNK    (3 * 4096)

section .bss
alignb 8
global g_shot_path
g_shot_path:   resq 1
readback:      resb gpu_buffer_size
line:          resb OUT_CHUNK

section .data
imgbar bar_read, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
imgbar bar_present, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, 0, 0, 0, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
membar bar_host, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT
vkstruct region, VkBufferImageCopy
  vkf_at imageSubresource
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1
  vkf_at imageExtent
  dd 0, 0, 1
endvk

section .text

; void eng_screenshot(const char *path)
proc eng_screenshot
  mov [rel g_shot_path], rdi
  return
endproc

; screenshot_record(cmd, VkImage)
proc screenshot_record, 0, rbx, r12
  mov rbx, rdi
  mov r12, rsi
  mov [rel bar_read_b + VkImageMemoryBarrier2.image], rsi
  mov [rel bar_present_b + VkImageMemoryBarrier2.image], rsi
  mov eax, [rel g_sc_w]
  mov ecx, [rel g_sc_h]
  mov [rel region + VkBufferImageCopy.imageExtent], eax
  mov [rel region + VkBufferImageCopy.imageExtent + 4], ecx
  imul rax, rcx
  lea rsi, [rax * 4]
  lea rdi, [rel readback]
  call buffer_create
  barrier rbx, bar_read
  mov rdi, rbx
  mov rsi, r12
  mov edx, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
  mov rcx, [rel readback + gpu_buffer.buffer]
  mov r8d, 1
  lea r9, [rel region]
  vkcall vkCmdCopyImageToBuffer
  barrier rbx, bar_host
  barrier rbx, bar_present
  return
endproc

; put_number(char *out, u32 value) -> rax = end
proc put_number, 16
  mov eax, esi
  lea rsi, [rsp + 16]
  mov ecx, 10
.digit:
  xor edx, edx
  div ecx
  add dl, '0'
  dec rsi
  mov [rsi], dl
  test eax, eax
  jnz .digit
  lea rcx, [rsp + 16]
  sub rcx, rsi
  rep movsb
  mov rax, rdi
  return
endproc

; After the frame has finished on the GPU
proc screenshot_save, 0, rbx, r12, r13, r14
  mov rdi, [rel g_shot_path]
  mov qword [rel g_shot_path], 0
  mov esi, O_CREATE
  mov edx, 0o644
  syscall3 SYS_open
  mov r12d, eax
  test eax, eax
  js .failed
  lea rdi, [rel line]
  mov dword [rdi], `P6\n\0`
  add rdi, 3
  mov esi, [rel g_sc_w]
  call put_number
  mov byte [rax], ' '
  lea rdi, [rax + 1]
  mov esi, [rel g_sc_h]
  call put_number
  mov dword [rax], `\n255`
  mov byte [rax + 4], 10
  lea rdx, [rax + 5]
  lea rsi, [rel line]
  sub rdx, rsi
  mov edi, r12d
  syscall3 SYS_write

  mov r13, [rel readback + gpu_buffer.mapped]
  mov r14, [rel readback + gpu_buffer.size]
  add r14, r13
.chunk:
  lea rbx, [rel line]
  lea rcx, [rbx + OUT_CHUNK]
.pixel:
  cmp r13, r14
  jae .flush
  mov eax, [r13]                       ; B8G8R8A8
  add r13, 4
  bswap eax                            ; now A in the low byte, then R G B
  shr eax, 8
  mov [rbx], ax
  shr eax, 16
  mov [rbx + 2], al
  add rbx, 3
  cmp rbx, rcx
  jb .pixel
.flush:
  lea rsi, [rel line]
  mov rdx, rbx
  sub rdx, rsi
  jz .close
  mov edi, r12d
  syscall3 SYS_write
  test rax, rax
  js .failed_write
  cmp r13, r14
  jb .chunk
.close:
  mov edi, r12d
  syscall3 SYS_close
.free:
  lea rdi, [rel readback]
  call buffer_destroy
  return
.failed_write:
  mov edi, r12d
  syscall3 SYS_close
.failed:
  logln "engine: could not write the screenshot"
  jmp .free
endproc
