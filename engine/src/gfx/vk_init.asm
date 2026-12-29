; Instance, surface, device and queue.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"

%define MAX_DEVICES   8
%define MAX_FAMILIES  16
%define MAX_EXTENSIONS 512

extern vk_load_instance, vk_load_device, eng_streq

section .bss
alignb 8
global g_props, g_instance, g_phys, g_dev, g_queue, g_surface, g_queue_family, g_flags, g_vk_errors, g_has_budget
g_instance:      resq 1
g_phys:          resq 1
g_dev:           resq 1
g_queue:         resq 1
g_surface:       resq 1
messenger:       resq 1
g_queue_family:  resd 1
g_flags:         resd 1
g_vk_errors:     resd 1
count:           resd 1
supported:       resd 1
g_has_budget:    resd 1                 ; VK_EXT_memory_budget is there and on
alignb 8
devices:         resq MAX_DEVICES
families:        resb MAX_FAMILIES * VkQueueFamilyProperties_sizeof
g_props:         resb VkPhysicalDeviceProperties_sizeof
extensions:      resb MAX_EXTENSIONS * VkExtensionProperties_sizeof

section .rodata
s_engine:         db "engine-asm", 0
s_validation:     db "VK_LAYER_KHRONOS_validation", 0
s_ext_surface:    db "VK_KHR_surface", 0
s_ext_wayland:    db "VK_KHR_wayland_surface", 0
s_ext_xcb:        db "VK_KHR_xcb_surface", 0
s_ext_headless:   db "VK_EXT_headless_surface", 0
s_ext_debug:      db "VK_EXT_debug_utils", 0
s_ext_swapchain:  db "VK_KHR_swapchain", 0
s_ext_budget:     db "VK_EXT_memory_budget", 0
align 4
priority:         dd 1.0

section .data
align 8
layers:           dq s_validation
instance_exts:    dq s_ext_surface, s_ext_wayland, s_ext_debug   ; debug only when validating
device_exts:      dq s_ext_swapchain, s_ext_budget              ; the budget only where the device has it

vkstruct app_info, VkApplicationInfo, VK_STRUCTURE_TYPE_APPLICATION_INFO
  vkf pEngineName, s_engine
  vkf apiVersion, VK_API_VERSION_1_3
endvk

vkstruct instance_ci, VkInstanceCreateInfo, VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO
  vkf pApplicationInfo, app_info
  vkf ppEnabledLayerNames, layers
  vkf enabledExtensionCount, 2
  vkf ppEnabledExtensionNames, instance_exts
endvk

vkstruct messenger_ci, VkDebugUtilsMessengerCreateInfoEXT, VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT
  vkf messageSeverity, VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
  vkf messageType, VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT
  vkf pfnUserCallback, on_vk_message
endvk

vkstruct headless_ci, VkHeadlessSurfaceCreateInfoEXT, VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT
endvk
vkstruct surface_ci, VkWaylandSurfaceCreateInfoKHR, VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR
endvk

vkstruct xcb_ci, VkXcbSurfaceCreateInfoKHR, VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR
endvk

vkstruct features11, VkPhysicalDeviceVulkan11Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES
  vkf shaderDrawParameters, 1
endvk

vkstruct features10, VkPhysicalDeviceFeatures
  vkf independentBlend, 1
  vkf multiDrawIndirect, 1
  vkf drawIndirectFirstInstance, 1
  vkf depthClamp, 1
  vkf samplerAnisotropy, 1
  vkf textureCompressionBC, 1
  vkf fragmentStoresAndAtomics, 1      ; the indoor light's cells are drawn into
  vkf shaderStorageImageWriteWithoutFormat, 1
  vkf shaderSampledImageArrayDynamicIndexing, 1
  vkf shaderStorageImageArrayDynamicIndexing, 1
endvk

vkstruct features13, VkPhysicalDeviceVulkan13Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES
  vkf pNext, features11
  vkf shaderDemoteToHelperInvocation, 1
  vkf synchronization2, 1
  vkf dynamicRendering, 1
endvk

vkstruct features12, VkPhysicalDeviceVulkan12Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES
  vkf pNext, features13
  vkf drawIndirectCount, 1
  vkf shaderSampledImageArrayNonUniformIndexing, 1
  vkf descriptorBindingPartiallyBound, 1
  vkf runtimeDescriptorArray, 1
  vkf samplerFilterMinmax, 1
  vkf scalarBlockLayout, 1
  vkf timelineSemaphore, 1
  vkf bufferDeviceAddress, 1
endvk

vkstruct queue_ci, VkDeviceQueueCreateInfo, VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO
  vkf queueCount, 1
  vkf pQueuePriorities, priority
endvk

vkstruct device_ci, VkDeviceCreateInfo, VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO
  vkf pNext, features12
  vkf queueCreateInfoCount, 1
  vkf pQueueCreateInfos, queue_ci
  vkf enabledExtensionCount, 1
  vkf ppEnabledExtensionNames, device_exts
  vkf pEnabledFeatures, features10
endvk

section .text

; VkBool32 (severity, types, const VkDebugUtilsMessengerCallbackDataEXT *, user)
; May run on driver threads.
proc on_vk_message, 0, rbx
  mov rbx, rdx
  test edi, VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
  jz .print
  lock inc dword [rel g_vk_errors]
.print:
  log "vulkan: "
  mov rdi, [rbx + VkDebugUtilsMessengerCallbackDataEXT.pMessage]
  call eng_log
  xor eax, eax
  return
endproc

; vk_init(u32 flags). Needs a live window unless headless.
proc vk_init, 0, rbx, r12
  mov [rel g_flags], edi
  test edi, ENG_VALIDATION
  jz .create_instance
  mov dword [rel instance_ci + VkInstanceCreateInfo.enabledLayerCount], 1
  mov dword [rel instance_ci + VkInstanceCreateInfo.enabledExtensionCount], 3
  lea rax, [rel messenger_ci]
  mov [rel instance_ci + VkInstanceCreateInfo.pNext], rax
.create_instance:
  cmp qword [rel g_x_conn], 0
  je .not_x11
  lea rax, [rel s_ext_xcb]
  mov [rel instance_exts + 8], rax
.not_x11:
  test dword [rel g_flags], ENG_HEADLESS
  jz .create
  lea rax, [rel s_ext_headless]
  mov [rel instance_exts + 8], rax
.create:
  lea rdi, [rel instance_ci]
  xor esi, esi
  lea rdx, [rel g_instance]
  ccall vkCreateInstance
  cmp eax, VK_ERROR_LAYER_NOT_PRESENT
  jne .instance_ok
  panic "validation layer not installed (Arch package: vulkan-validation-layers)"
.instance_ok:
  vkcheck "vkCreateInstance"

  mov rdi, [rel g_instance]
  mov esi, [rel g_flags]
  call vk_load_instance
  test dword [rel g_flags], ENG_VALIDATION
  jz .surface
  mov rdi, [rel g_instance]
  lea rsi, [rel messenger_ci]
  xor edx, edx
  lea rcx, [rel messenger]
  vkcall vkCreateDebugUtilsMessengerEXT
  vkcheck "vkCreateDebugUtilsMessengerEXT"

%macro create_surface 2                ; function, create info
  mov rdi, [rel g_instance]
  lea rsi, [rel %2]
  xor edx, edx
  lea rcx, [rel g_surface]
  vkcall %1
  vkcheck %str(%1)
%endmacro
.surface:
  test dword [rel g_flags], ENG_HEADLESS
  jz .wayland
  create_surface vkCreateHeadlessSurfaceEXT, headless_ci
  jmp .device
.wayland:
  mov rax, [rel g_x_conn]
  test rax, rax
  jz .no_x11
  mov [rel xcb_ci + VkXcbSurfaceCreateInfoKHR.connection], rax
  mov eax, [rel g_x_window]
  mov [rel xcb_ci + VkXcbSurfaceCreateInfoKHR.window], eax
  create_surface vkCreateXcbSurfaceKHR, xcb_ci
  jmp .device
.no_x11:
  mov rax, [rel g_wl_display]
  mov [rel surface_ci + VkWaylandSurfaceCreateInfoKHR.display], rax
  mov rax, [rel g_wl_surface]
  mov [rel surface_ci + VkWaylandSurfaceCreateInfoKHR.surface], rax
  create_surface vkCreateWaylandSurfaceKHR, surface_ci
.device:

  call pick_device

  ; The memory budget is optional. A longer list than fits is cut off, VK_INCOMPLETE is no error.
  mov dword [rel count], MAX_EXTENSIONS
  mov rdi, [rel g_phys]
  xor esi, esi
  lea rdx, [rel count]
  lea rcx, [rel extensions]
  vkcall vkEnumerateDeviceExtensionProperties
  test eax, eax
  js .extensions_done
  lea rbx, [rel extensions]
  mov r12d, [rel count]
.extension:
  test r12d, r12d
  jz .extensions_done
  mov rdi, rbx
  lea rsi, [rel s_ext_budget]
  call eng_streq
  add rbx, VkExtensionProperties_sizeof
  dec r12d
  test eax, eax
  jz .extension
  mov dword [rel g_has_budget], 1
  mov dword [rel device_ci + VkDeviceCreateInfo.enabledExtensionCount], 2
.extensions_done:

  mov eax, [rel g_queue_family]
  mov [rel queue_ci + VkDeviceQueueCreateInfo.queueFamilyIndex], eax
  mov rdi, [rel g_phys]
  lea rsi, [rel device_ci]
  xor edx, edx
  lea rcx, [rel g_dev]
  vkcall vkCreateDevice
  vkcheck "vkCreateDevice"
  mov rdi, [rel g_dev]
  call vk_load_device
  mov rdi, [rel g_dev]
  mov esi, [rel g_queue_family]
  xor edx, edx
  lea rcx, [rel g_queue]
  vkcall vkGetDeviceQueue
  return
endproc

; First discrete GPU that can present, else the first of any type
proc pick_device, 0, rbx, r12, r13, r14, r15
  mov dword [rel count], MAX_DEVICES
  mov rdi, [rel g_instance]
  lea rsi, [rel count]
  lea rdx, [rel devices]
  vkcall vkEnumeratePhysicalDevices
  vkcheck "vkEnumeratePhysicalDevices"
  mov r15d, [rel count]
  xor ebx, ebx
.device:
  cmp ebx, r15d
  jae .end
  lea rax, [rel devices]
  mov r12, [rax + rbx * 8]
  inc ebx
  mov rdi, r12
  lea rsi, [rel g_props]
  vkcall vkGetPhysicalDeviceProperties
  cmp dword [rel g_props + VkPhysicalDeviceProperties.apiVersion], VK_API_VERSION_1_3
  jb .device
  mov r14d, [rel g_props + VkPhysicalDeviceProperties.deviceType]
  cmp qword [rel g_phys], 0
  je .families
  cmp r14d, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
  jne .device
.families:
  mov dword [rel count], MAX_FAMILIES
  mov rdi, r12
  lea rsi, [rel count]
  lea rdx, [rel families]
  vkcall vkGetPhysicalDeviceQueueFamilyProperties
  xor r13d, r13d
.family:
  cmp r13d, [rel count]
  jae .device
  imul eax, r13d, VkQueueFamilyProperties_sizeof
  lea rcx, [rel families]
  mov eax, [rcx + rax + VkQueueFamilyProperties.queueFlags]
  and eax, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT
  cmp eax, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT
  jne .next_family
  mov rdi, r12
  mov esi, r13d
  mov rdx, [rel g_surface]
  lea rcx, [rel supported]
  vkcall vkGetPhysicalDeviceSurfaceSupportKHR
  test eax, eax
  js .next_family
  cmp dword [rel supported], 0
  jne .take
.next_family:
  inc r13d
  jmp .family
.take:
  mov [rel g_phys], r12
  mov [rel g_queue_family], r13d
  cmp r14d, VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
  jne .device
.end:
  mov rdi, [rel g_phys]
  test rdi, rdi
  jnz .found
  panic "no Vulkan 1.3 GPU can present to this window"
.found:
  lea rsi, [rel g_props]
  vkcall vkGetPhysicalDeviceProperties
  log "engine: GPU: "
  lea rdi, [rel g_props + VkPhysicalDeviceProperties.deviceName]
  call eng_log
  return
endproc

proc vk_shutdown
  mov rdi, [rel g_dev]
  xor esi, esi
  vkcall vkDestroyDevice
  mov rdi, [rel g_instance]
  mov rsi, [rel g_surface]
  xor edx, edx
  vkcall vkDestroySurfaceKHR
  mov rsi, [rel messenger]
  test rsi, rsi
  jz .instance
  mov rdi, [rel g_instance]
  xor edx, edx
  vkcall vkDestroyDebugUtilsMessengerEXT
.instance:
  mov rdi, [rel g_instance]
  xor esi, esi
  vkcall vkDestroyInstance
  return
endproc
