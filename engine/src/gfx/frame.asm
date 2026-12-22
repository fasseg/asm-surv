; Frame pacing, command recording and presentation.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

%define ACQUIRE_TIMEOUT_NS  100000000   ; a hidden window may never release an image

extern binary_sem_ci, g_tri_layout, g_tri_pipeline
extern vk_init, vk_shutdown, swapchain_init, swapchain_create, swapchain_shutdown
extern pipelines_init, pipelines_shutdown

section .bss
alignb 8
frames:        resb FRAMES_IN_FLIGHT * frame_ctx_size
timeline:      resq 1
wait_value:    resq 1
submitted:     resq 1                   ; frames submitted, also the last timeline value
image_index:   resd 1
push_data:     resd 2

section .rodata
align 8
wait_forever:  dq -1

section .data
vkstruct timeline_type, VkSemaphoreTypeCreateInfo, VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO
  vkf semaphoreType, VK_SEMAPHORE_TYPE_TIMELINE
endvk
vkstruct timeline_ci, VkSemaphoreCreateInfo, VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO
  vkf pNext, timeline_type
endvk
vkstruct pool_ci, VkCommandPoolCreateInfo, VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO
  vkf flags, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT
endvk
vkstruct cmd_ai, VkCommandBufferAllocateInfo, VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO
  vkf commandBufferCount, 1
endvk
vkstruct wait_info, VkSemaphoreWaitInfo, VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO
  vkf semaphoreCount, 1
  vkf pSemaphores, timeline
  vkf pValues, wait_value
endvk
vkstruct begin_info, VkCommandBufferBeginInfo, VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
  vkf flags, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
endvk

vkstruct to_color, VkImageMemoryBarrier2, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
  vkf srcStageMask, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT
  vkf dstStageMask, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT
  vkf dstAccessMask, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
  vkf oldLayout, VK_IMAGE_LAYOUT_UNDEFINED
  vkf newLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1
endvk
vkstruct to_present, VkImageMemoryBarrier2, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2
  vkf srcStageMask, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT
  vkf srcAccessMask, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
  vkf oldLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  vkf newLayout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1
endvk
vkstruct dep_to_color, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
  vkf imageMemoryBarrierCount, 1
  vkf pImageMemoryBarriers, to_color
endvk
vkstruct dep_to_present, VkDependencyInfo, VK_STRUCTURE_TYPE_DEPENDENCY_INFO
  vkf imageMemoryBarrierCount, 1
  vkf pImageMemoryBarriers, to_present
endvk

vkstruct color_att, VkRenderingAttachmentInfo, VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
  vkf imageLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  vkf loadOp, VK_ATTACHMENT_LOAD_OP_CLEAR
  vkf storeOp, VK_ATTACHMENT_STORE_OP_STORE
  vkf_at clearValue
  dd 0.01, 0.012, 0.02, 1.0
endvk
vkstruct rendering_info, VkRenderingInfo, VK_STRUCTURE_TYPE_RENDERING_INFO
  vkf layerCount, 1
  vkf colorAttachmentCount, 1
  vkf pColorAttachments, color_att
endvk

vkstruct viewport, VkViewport
  vkf maxDepth, 1.0
endvk
vkstruct scissor, VkRect2D
endvk

vkstruct cmd_submit, VkCommandBufferSubmitInfo, VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO
endvk
vkstruct wait_acquire, VkSemaphoreSubmitInfo, VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO
  vkf stageMask, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT
endvk
signals:
vkstruct signal_present, VkSemaphoreSubmitInfo, VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO
  vkf stageMask, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT
endvk
vkstruct signal_timeline, VkSemaphoreSubmitInfo, VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO
  vkf stageMask, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT
endvk
vkstruct submit_info, VkSubmitInfo2, VK_STRUCTURE_TYPE_SUBMIT_INFO_2
  vkf waitSemaphoreInfoCount, 1
  vkf pWaitSemaphoreInfos, wait_acquire
  vkf commandBufferInfoCount, 1
  vkf pCommandBufferInfos, cmd_submit
  vkf signalSemaphoreInfoCount, 2
  vkf pSignalSemaphoreInfos, signals
endvk
vkstruct present_info, VkPresentInfoKHR, VK_STRUCTURE_TYPE_PRESENT_INFO_KHR
  vkf waitSemaphoreCount, 1
  vkf pWaitSemaphores, signal_present + VkSemaphoreSubmitInfo.semaphore
  vkf swapchainCount, 1
  vkf pSwapchains, g_swapchain
  vkf pImageIndices, image_index
endvk

section .text

; gfx_init(u32 flags)
proc gfx_init, 0, rbx, r12
  call vk_init
  call swapchain_init
  call pipelines_init

  mov rdi, [rel g_dev]
  lea rsi, [rel timeline_ci]
  xor edx, edx
  lea rcx, [rel timeline]
  vkcall vkCreateSemaphore
  vkcheck "vkCreateSemaphore"
  mov rax, [rel timeline]
  mov [rel signal_timeline + VkSemaphoreSubmitInfo.semaphore], rax

  mov eax, [rel g_queue_family]
  mov [rel pool_ci + VkCommandPoolCreateInfo.queueFamilyIndex], eax
  lea rbx, [rel frames]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  mov rdi, [rel g_dev]
  lea rsi, [rel pool_ci]
  xor edx, edx
  lea rcx, [rbx + frame_ctx.pool]
  vkcall vkCreateCommandPool
  vkcheck "vkCreateCommandPool"
  mov rax, [rbx + frame_ctx.pool]
  mov [rel cmd_ai + VkCommandBufferAllocateInfo.commandPool], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel cmd_ai]
  lea rdx, [rbx + frame_ctx.cmd]
  vkcall vkAllocateCommandBuffers
  vkcheck "vkAllocateCommandBuffers"
  mov rdi, [rel g_dev]
  lea rsi, [rel binary_sem_ci]
  xor edx, edx
  lea rcx, [rbx + frame_ctx.acquire]
  vkcall vkCreateSemaphore
  vkcheck "vkCreateSemaphore"
  add rbx, frame_ctx_size
  dec r12d
  jnz .frame
  return
endproc

; int gfx_frame(const eng_frame *). 1 if a frame was submitted.
proc gfx_frame, 0, rbx, r12, r13
  mov r13, rdi
  ; Resize, or the last present asked for a new swapchain
  mov eax, [rel g_win_w]
  xor eax, [rel g_sc_w]
  mov ecx, [rel g_win_h]
  xor ecx, [rel g_sc_h]
  or eax, ecx
  or eax, [rel g_sc_dirty]
  jz .size_ok
  call swapchain_create
.size_ok:

  ; Wait until this slot's previous use has finished on the GPU
  mov rax, [rel submitted]
  mov ecx, eax
  and ecx, FRAMES_IN_FLIGHT - 1
  imul ecx, ecx, frame_ctx_size
  lea rbx, [rel frames]
  add rbx, rcx
  sub rax, FRAMES_IN_FLIGHT - 1
  jbe .slot_free
  mov [rel wait_value], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel wait_info]
  mov rdx, [rel wait_forever]
  vkcall vkWaitSemaphores
  vkcheck "vkWaitSemaphores"
.slot_free:

  mov rdi, [rel g_dev]
  mov rsi, [rel g_swapchain]
  mov edx, ACQUIRE_TIMEOUT_NS
  mov rcx, [rbx + frame_ctx.acquire]
  xor r8d, r8d
  lea r9, [rel image_index]
  vkcall vkAcquireNextImageKHR
  cmp eax, VK_TIMEOUT
  je .skip
  cmp eax, VK_ERROR_OUT_OF_DATE_KHR
  je .out_of_date
  cmp eax, VK_SUBOPTIMAL_KHR
  jne .acquired
  mov dword [rel g_sc_dirty], 1        ; still usable for this frame
.acquired:
  vkcheck "vkAcquireNextImageKHR"
  mov eax, [rel image_index]
  imul eax, eax, sc_image_size
  lea r12, [rel g_sc_images]
  add r12, rax

  mov rdi, [rel g_dev]
  mov rsi, [rbx + frame_ctx.pool]
  xor edx, edx
  vkcall vkResetCommandPool
  vkcheck "vkResetCommandPool"
  mov rdi, [rbx + frame_ctx.cmd]
  mov rsi, r12
  mov rdx, r13
  call record

  mov rax, [rbx + frame_ctx.cmd]
  mov [rel cmd_submit + VkCommandBufferSubmitInfo.commandBuffer], rax
  mov rax, [rbx + frame_ctx.acquire]
  mov [rel wait_acquire + VkSemaphoreSubmitInfo.semaphore], rax
  mov rax, [r12 + sc_image.present]
  mov [rel signal_present + VkSemaphoreSubmitInfo.semaphore], rax
  mov rax, [rel submitted]
  inc rax
  mov [rel submitted], rax
  mov [rel signal_timeline + VkSemaphoreSubmitInfo.value], rax
  mov rdi, [rel g_queue]
  mov esi, 1
  lea rdx, [rel submit_info]
  xor ecx, ecx
  vkcall vkQueueSubmit2
  vkcheck "vkQueueSubmit2"

  mov rdi, [rel g_queue]
  lea rsi, [rel present_info]
  vkcall vkQueuePresentKHR
  cmp eax, VK_ERROR_OUT_OF_DATE_KHR
  je .stale
  cmp eax, VK_SUBOPTIMAL_KHR
  je .stale
  vkcheck "vkQueuePresentKHR"
  mov eax, 1
  return
.stale:
  mov dword [rel g_sc_dirty], 1
  mov eax, 1
  return
.out_of_date:
  mov dword [rel g_sc_dirty], 1
.skip:
  xor eax, eax
  return
endproc

; record(VkCommandBuffer, sc_image *, const eng_frame *)
proc record, 0, rbx, r12, r13
  mov rbx, rdi
  mov r12, rsi
  mov r13, rdx
  mov rax, [r12 + sc_image.image]
  mov [rel to_color + VkImageMemoryBarrier2.image], rax
  mov [rel to_present + VkImageMemoryBarrier2.image], rax
  mov rax, [r12 + sc_image.view]
  mov [rel color_att + VkRenderingAttachmentInfo.imageView], rax

  mov eax, [rel g_sc_w]
  mov ecx, [rel g_sc_h]
  mov [rel scissor + VkRect2D.extent], eax
  mov [rel scissor + VkRect2D.extent + 4], ecx
  mov [rel rendering_info + VkRenderingInfo.renderArea + VkRect2D.extent], eax
  mov [rel rendering_info + VkRenderingInfo.renderArea + VkRect2D.extent + 4], ecx
  vxorps xmm0, xmm0, xmm0
  vcvtsi2ss xmm1, xmm0, rax
  vcvtsi2ss xmm2, xmm0, rcx
  vmovss [rel viewport + VkViewport.width], xmm1
  vmovss [rel viewport + VkViewport.height], xmm2
  vdivss xmm1, xmm1, xmm2
  vmovss [rel push_data + 4], xmm1
  vcvtsd2ss xmm0, xmm0, [r13 + eng_frame.time]
  vmovss [rel push_data], xmm0

  mov rdi, rbx
  lea rsi, [rel begin_info]
  vkcall vkBeginCommandBuffer
  vkcheck "vkBeginCommandBuffer"
  mov rdi, rbx
  lea rsi, [rel dep_to_color]
  vkcall vkCmdPipelineBarrier2
  mov rdi, rbx
  lea rsi, [rel rendering_info]
  vkcall vkCmdBeginRendering
  mov rdi, rbx
  xor esi, esi                         ; VK_PIPELINE_BIND_POINT_GRAPHICS
  mov rdx, [rel g_tri_pipeline]
  vkcall vkCmdBindPipeline
  mov rdi, rbx
  xor esi, esi
  mov edx, 1
  lea rcx, [rel viewport]
  vkcall vkCmdSetViewport
  mov rdi, rbx
  xor esi, esi
  mov edx, 1
  lea rcx, [rel scissor]
  vkcall vkCmdSetScissor
  mov rdi, rbx
  mov rsi, [rel g_tri_layout]
  mov edx, VK_SHADER_STAGE_VERTEX_BIT
  xor ecx, ecx
  mov r8d, 8
  lea r9, [rel push_data]
  vkcall vkCmdPushConstants
  mov rdi, rbx
  mov esi, 3
  mov edx, 1
  xor ecx, ecx
  xor r8d, r8d
  vkcall vkCmdDraw
  mov rdi, rbx
  vkcall vkCmdEndRendering
  mov rdi, rbx
  lea rsi, [rel dep_to_present]
  vkcall vkCmdPipelineBarrier2
  mov rdi, rbx
  vkcall vkEndCommandBuffer
  vkcheck "vkEndCommandBuffer"
  return
endproc

; gfx_idle: block until the GPU is done, so games can free resources
proc gfx_idle
  mov rdi, [rel g_dev]
  vkcall vkDeviceWaitIdle
  vkcheck "vkDeviceWaitIdle"
  return
endproc

; int gfx_shutdown(void). Number of validation errors.
proc gfx_shutdown, 0, rbx, r12
  call gfx_idle
  lea rbx, [rel frames]
  mov r12d, FRAMES_IN_FLIGHT
.frame:
  mov rdi, [rel g_dev]
  mov rsi, [rbx + frame_ctx.pool]
  xor edx, edx
  vkcall vkDestroyCommandPool
  mov rdi, [rel g_dev]
  mov rsi, [rbx + frame_ctx.acquire]
  xor edx, edx
  vkcall vkDestroySemaphore
  add rbx, frame_ctx_size
  dec r12d
  jnz .frame
  mov rdi, [rel g_dev]
  mov rsi, [rel timeline]
  xor edx, edx
  vkcall vkDestroySemaphore
  call pipelines_shutdown
  call swapchain_shutdown
  call vk_shutdown
  mov eax, [rel g_vk_errors]
  return
endproc
