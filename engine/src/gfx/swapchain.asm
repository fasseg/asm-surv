%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

extern targets_create, targets_destroy, fx_render_size

%define MAX_FORMATS  64
%define MAX_MODES    16

section .bss
alignb 8
global g_swapchain, g_sc_images, g_sc_w, g_sc_h, g_sc_format, g_sc_dirty
g_swapchain:   resq 1
g_sc_images:   resb MAX_SC_IMAGES * sc_image_size
handles:       resq MAX_SC_IMAGES
image_count:   resd 1
g_sc_w:        resd 1
g_sc_h:        resd 1
g_sc_format:   resd 1
g_sc_dirty:    resd 1
count:         resd 1
fast_mode:     resd 1                 ; the best mode without vsync
caps:          resb VkSurfaceCapabilitiesKHR_sizeof
formats:       resb MAX_FORMATS * VkSurfaceFormatKHR_sizeof
modes:         resd MAX_MODES

section .data
vkstruct swapchain_ci, VkSwapchainCreateInfoKHR, VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR
  vkf imageArrayLayers, 1
  vkf imageUsage, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
  vkf imageSharingMode, VK_SHARING_MODE_EXCLUSIVE
  vkf compositeAlpha, VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
  vkf presentMode, VK_PRESENT_MODE_FIFO_KHR
  vkf clipped, 1
endvk

vkstruct view_ci, VkImageViewCreateInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO
  vkf viewType, VK_IMAGE_VIEW_TYPE_2D
  vkf_at subresourceRange
  dd VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1
endvk

global binary_sem_ci
vkstruct binary_sem_ci, VkSemaphoreCreateInfo, VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO
endvk

section .text

; Picks format and present mode once, then builds the first swapchain
proc swapchain_init
  mov dword [rel count], MAX_FORMATS
  mov rdi, [rel g_phys]
  mov rsi, [rel g_surface]
  lea rdx, [rel count]
  lea rcx, [rel formats]
  vkcall vkGetPhysicalDeviceSurfaceFormatsKHR
  vkcheck "vkGetPhysicalDeviceSurfaceFormatsKHR"
  lea rsi, [rel formats]
  mov ecx, [rel count]
  mov rax, [rsi]                     ; fallback: first entry {format, colorSpace}
.format:
  mov rdx, [rsi]
  cmp rdx, VK_FORMAT_B8G8R8A8_SRGB   ; colorSpace 0 = sRGB nonlinear
  je .bgra
  add rsi, VkSurfaceFormatKHR_sizeof
  dec ecx
  jnz .format
  jmp .store_format
.bgra:
  mov rax, rdx
.store_format:
  mov [rel g_sc_format], eax
  mov [rel view_ci + VkImageViewCreateInfo.format], eax
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.imageFormat], rax

  ; Unthrottled: mailbox, then immediate, then the FIFO default
  mov dword [rel count], MAX_MODES
  mov rdi, [rel g_phys]
  mov rsi, [rel g_surface]
  lea rdx, [rel count]
  lea rcx, [rel modes]
  vkcall vkGetPhysicalDeviceSurfacePresentModesKHR
  vkcheck "vkGetPhysicalDeviceSurfacePresentModesKHR"
  lea rsi, [rel modes]
  mov ecx, [rel count]
  lea rdx, [rel fast_mode]
  mov dword [rdx], VK_PRESENT_MODE_FIFO_KHR
.mode:
  test ecx, ecx
  jz .create
  mov eax, [rsi]
  add rsi, 4
  dec ecx
  cmp eax, VK_PRESENT_MODE_MAILBOX_KHR
  je .mailbox
  cmp eax, VK_PRESENT_MODE_IMMEDIATE_KHR
  jne .mode
  mov [rdx], eax
  jmp .mode
.mailbox:
  mov [rdx], eax
.create:
  xor edi, edi
  test dword [rel g_flags], ENG_VSYNC
  setnz dil
  call swapchain_vsync
  call swapchain_create
  return
endproc

; swapchain_vsync(int on), for the next swapchain_create
proc swapchain_vsync
  mov eax, [rel fast_mode]
  mov ecx, VK_PRESENT_MODE_FIFO_KHR
  test edi, edi
  cmovnz eax, ecx
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.presentMode], eax
  return
endproc

; (Re)creates everything that depends on the window size
proc swapchain_create, 0, rbx, r12, r13
  mov rdi, [rel g_phys]
  mov rsi, [rel g_surface]
  lea rdx, [rel caps]
  vkcall vkGetPhysicalDeviceSurfaceCapabilitiesKHR
  vkcheck "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"

  ; Wayland leaves the size to us, on X11 it is the window's, which may be ahead of the news of it
  mov eax, [rel caps + VkSurfaceCapabilitiesKHR.currentExtent]
  mov ecx, [rel caps + VkSurfaceCapabilitiesKHR.currentExtent + 4]
  cmp eax, -1
  jne .sized
  mov eax, [rel g_win_w]
  mov ecx, [rel g_win_h]
.sized:
  mov [rel g_sc_w], eax
  mov [rel g_sc_h], ecx
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.imageExtent], eax
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.imageExtent + 4], ecx

  call fx_render_size
  mov eax, [rel caps + VkSurfaceCapabilitiesKHR.minImageCount]
  inc eax
  mov ecx, 3
  cmp eax, ecx
  cmovb eax, ecx
  mov ecx, [rel caps + VkSurfaceCapabilitiesKHR.maxImageCount]
  test ecx, ecx
  jz .count_ok
  cmp eax, ecx
  cmova eax, ecx
.count_ok:
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.minImageCount], eax
  mov eax, [rel caps + VkSurfaceCapabilitiesKHR.currentTransform]
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.preTransform], eax
  mov rax, [rel g_surface]
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.surface], rax

  mov r12, [rel g_swapchain]
  mov [rel swapchain_ci + VkSwapchainCreateInfoKHR.oldSwapchain], r12
  test r12, r12
  jz .create
  mov rdi, [rel g_dev]
  vkcall vkDeviceWaitIdle
  vkcheck "vkDeviceWaitIdle"
  call destroy_images
.create:
  mov rdi, [rel g_dev]
  lea rsi, [rel swapchain_ci]
  xor edx, edx
  lea rcx, [rel g_swapchain]
  vkcall vkCreateSwapchainKHR
  vkcheck "vkCreateSwapchainKHR"
  test r12, r12
  jz .images
  mov rdi, [rel g_dev]
  mov rsi, r12
  xor edx, edx
  vkcall vkDestroySwapchainKHR
.images:
  mov dword [rel image_count], MAX_SC_IMAGES
  mov rdi, [rel g_dev]
  mov rsi, [rel g_swapchain]
  lea rdx, [rel image_count]
  lea rcx, [rel handles]
  vkcall vkGetSwapchainImagesKHR
  cmp eax, VK_INCOMPLETE
  jne .complete
  panic "swapchain has more images than MAX_SC_IMAGES"
.complete:
  vkcheck "vkGetSwapchainImagesKHR"

  xor ebx, ebx
  lea r13, [rel g_sc_images]
.image:
  lea rax, [rel handles]
  mov rax, [rax + rbx * 8]
  mov [r13 + sc_image.image], rax
  mov [rel view_ci + VkImageViewCreateInfo.image], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel view_ci]
  xor edx, edx
  lea rcx, [r13 + sc_image.view]
  vkcall vkCreateImageView
  vkcheck "vkCreateImageView"
  mov rdi, [rel g_dev]
  lea rsi, [rel binary_sem_ci]
  xor edx, edx
  lea rcx, [r13 + sc_image.present]
  vkcall vkCreateSemaphore
  vkcheck "vkCreateSemaphore"
  add r13, sc_image_size
  inc ebx
  cmp ebx, [rel image_count]
  jb .image
  call targets_create
  mov dword [rel g_sc_dirty], 0
  return
endproc

proc destroy_images, 0, rbx, r12
  lea rbx, [rel g_sc_images]
  mov r12d, [rel image_count]
.next:
  mov rdi, [rel g_dev]
  mov rsi, [rbx + sc_image.view]
  xor edx, edx
  vkcall vkDestroyImageView
  mov rdi, [rel g_dev]
  mov rsi, [rbx + sc_image.present]
  xor edx, edx
  vkcall vkDestroySemaphore
  add rbx, sc_image_size
  dec r12d
  jnz .next
  call targets_destroy
  return
endproc

; The device must be idle
proc swapchain_shutdown
  call destroy_images
  mov rdi, [rel g_dev]
  mov rsi, [rel g_swapchain]
  xor edx, edx
  vkcall vkDestroySwapchainKHR
  return
endproc
