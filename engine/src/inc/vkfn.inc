; Vulkan entry points as X-macro lists. Pointers live in p_<name>.
%ifndef VKFN_INC
%define VKFN_INC

%macro VK_INSTANCE_FNS 1
  %1 vkDestroyInstance
  %1 vkEnumeratePhysicalDevices
  %1 vkGetPhysicalDeviceProperties
  %1 vkGetPhysicalDeviceQueueFamilyProperties
  %1 vkGetPhysicalDeviceSurfaceSupportKHR
  %1 vkGetPhysicalDeviceSurfaceCapabilitiesKHR
  %1 vkGetPhysicalDeviceSurfaceFormatsKHR
  %1 vkGetPhysicalDeviceSurfacePresentModesKHR
  %1 vkDestroySurfaceKHR
  %1 vkGetPhysicalDeviceMemoryProperties
  %1 vkGetPhysicalDeviceMemoryProperties2
  %1 vkEnumerateDeviceExtensionProperties
  %1 vkCreateDevice
  %1 vkGetDeviceProcAddr
%endmacro

; One of these, depending on the kind of surface
%macro VK_WAYLAND_FNS 1
  %1 vkCreateWaylandSurfaceKHR
%endmacro
%macro VK_XCB_FNS 1
  %1 vkCreateXcbSurfaceKHR
%endmacro
%macro VK_HEADLESS_FNS 1
  %1 vkCreateHeadlessSurfaceEXT
%endmacro
%macro VK_DEBUG_FNS 1
  %1 vkCreateDebugUtilsMessengerEXT
  %1 vkDestroyDebugUtilsMessengerEXT
%endmacro

%macro VK_DEVICE_FNS 1
  %1 vkDestroyDevice
  %1 vkGetDeviceQueue
  %1 vkDeviceWaitIdle
  %1 vkCreateSwapchainKHR
  %1 vkDestroySwapchainKHR
  %1 vkGetSwapchainImagesKHR
  %1 vkAcquireNextImageKHR
  %1 vkQueuePresentKHR
  %1 vkQueueSubmit2
  %1 vkCreateImageView
  %1 vkDestroyImageView
  %1 vkCreateSemaphore
  %1 vkDestroySemaphore
  %1 vkWaitSemaphores
  %1 vkCreateFence
  %1 vkDestroyFence
  %1 vkWaitForFences
  %1 vkResetFences
  %1 vkCreateCommandPool
  %1 vkDestroyCommandPool
  %1 vkResetCommandPool
  %1 vkAllocateCommandBuffers
  %1 vkBeginCommandBuffer
  %1 vkEndCommandBuffer
  %1 vkCreateShaderModule
  %1 vkDestroyShaderModule
  %1 vkCreatePipelineLayout
  %1 vkDestroyPipelineLayout
  %1 vkCreateGraphicsPipelines
  %1 vkDestroyPipeline
  %1 vkCmdPipelineBarrier2
  %1 vkCmdBeginRendering
  %1 vkCmdEndRendering
  %1 vkCmdBindPipeline
  %1 vkCmdSetViewport
  %1 vkCmdSetScissor
  %1 vkCmdPushConstants
  %1 vkCmdBindDescriptorSets
  %1 vkCmdBindIndexBuffer
  %1 vkCmdDrawIndexedIndirect
  %1 vkCmdDrawIndexedIndirectCount
  %1 vkCmdDispatch
  %1 vkCmdDraw
  %1 vkCmdDrawIndirect
  %1 vkCreateQueryPool
  %1 vkDestroyQueryPool
  %1 vkCmdResetQueryPool
  %1 vkCmdWriteTimestamp2
  %1 vkGetQueryPoolResults
  %1 vkCmdCopyBuffer
  %1 vkCmdCopyImageToBuffer
  %1 vkCreateComputePipelines
  %1 vkCmdCopyBufferToImage
  %1 vkCreateBuffer
  %1 vkDestroyBuffer
  %1 vkGetBufferMemoryRequirements
  %1 vkBindBufferMemory
  %1 vkGetBufferDeviceAddress
  %1 vkCreateImage
  %1 vkDestroyImage
  %1 vkGetImageMemoryRequirements
  %1 vkBindImageMemory
  %1 vkAllocateMemory
  %1 vkFreeMemory
  %1 vkMapMemory
  %1 vkCreateSampler
  %1 vkDestroySampler
  %1 vkCreateDescriptorSetLayout
  %1 vkDestroyDescriptorSetLayout
  %1 vkCreateDescriptorPool
  %1 vkDestroyDescriptorPool
  %1 vkAllocateDescriptorSets
  %1 vkUpdateDescriptorSets
%endmacro

%macro VKFN_EXTERN 1
  extern p_%1
%endmacro
VK_INSTANCE_FNS VKFN_EXTERN
VK_WAYLAND_FNS VKFN_EXTERN
VK_XCB_FNS VKFN_EXTERN
VK_HEADLESS_FNS VKFN_EXTERN
VK_DEBUG_FNS VKFN_EXTERN
VK_DEVICE_FNS VKFN_EXTERN
%endif
