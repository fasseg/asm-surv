; Shaders and pipelines.
%include "abi.inc"
%include "gfx.inc"

; shader label, "file" : embedded SPIR-V
%macro shader 2
  align 4
  %1: incbin %2
  %1_end:
%endmacro

section .bss
alignb 8
global g_layout, g_pipe_depth, g_pipe_color, g_pipe_shadow, g_pipe_tonemap
global g_pipe_cull, g_pipe_pack, g_pipe_pyramid, g_pipe_clusters
g_layout:         resq 1
g_pipe_depth:     resq 2               ; opaque, then masked or double-sided
g_pipe_color:     resq 2
g_pipe_shadow:    resq 2
g_pipe_tonemap:   resq 1
g_pipe_cull:      resq 1
g_pipe_pack:      resq 1
g_pipe_pyramid:   resq 1
g_pipe_clusters:  resq 1
modules:                               ; same order as module_table
m_depth_vert:     resq 1
m_mesh_vert:      resq 1
m_masked_frag:    resq 1
m_mesh_frag:      resq 1
m_cull:           resq 1
m_pack:           resq 1
m_pyramid:        resq 1
m_clusters:       resq 1
m_fullscreen:     resq 1
m_tonemap:        resq 1
MODULE_COUNT equ ($ - modules) / 8

section .rodata
shader spv_depth_vert, "depth.vert.spv"
shader spv_mesh_vert, "mesh.vert.spv"
shader spv_masked_frag, "masked.frag.spv"
shader spv_mesh_frag, "mesh.frag.spv"
shader spv_cull, "cull.comp.spv"
shader spv_pack, "pack.comp.spv"
shader spv_pyramid, "pyramid.comp.spv"
shader spv_clusters, "clusters.comp.spv"
shader spv_fullscreen, "fullscreen.vert.spv"
shader spv_tonemap, "tonemap.frag.spv"
s_main:          db "main", 0
align 4
dynamic_states:  dd VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
hdr_format:      dd HDR_FORMAT
push_range:      dd PUSH_STAGES, 0, PUSH_SIZE

section .data
align 8
module_table:
%macro module 1
  dq %1, %1_end - %1
%endmacro
module spv_depth_vert
module spv_mesh_vert
module spv_masked_frag
module spv_mesh_frag
module spv_cull
module spv_pack
module spv_pyramid
module spv_clusters
module spv_fullscreen
module spv_tonemap
set_layouts:     dq 0, 0
vkstruct module_ci, VkShaderModuleCreateInfo, VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
endvk

vkstruct layout_ci, VkPipelineLayoutCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
  vkf setLayoutCount, 2
  vkf pSetLayouts, set_layouts
  vkf pushConstantRangeCount, 1
  vkf pPushConstantRanges, push_range
endvk

stages:
vkstruct stage_vert, VkPipelineShaderStageCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO
  vkf stage, VK_SHADER_STAGE_VERTEX_BIT
  vkf pName, s_main
endvk
vkstruct stage_frag, VkPipelineShaderStageCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO
  vkf stage, VK_SHADER_STAGE_FRAGMENT_BIT
  vkf pName, s_main
endvk

vkstruct vertex_input, VkPipelineVertexInputStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO
endvk
vkstruct input_assembly, VkPipelineInputAssemblyStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO
  vkf topology, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
endvk
vkstruct viewport_state, VkPipelineViewportStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO
  vkf viewportCount, 1
  vkf scissorCount, 1
endvk
vkstruct raster_state, VkPipelineRasterizationStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO
  vkf polygonMode, VK_POLYGON_MODE_FILL
  vkf depthBiasConstantFactor, -1.0                   ; away from the light in reverse-Z
  vkf depthBiasSlopeFactor, -2.0
  vkf lineWidth, 1.0
endvk
vkstruct multisample, VkPipelineMultisampleStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO
  vkf rasterizationSamples, VK_SAMPLE_COUNT_1_BIT
endvk
vkstruct depth_state, VkPipelineDepthStencilStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO
  vkf depthTestEnable, 1
  vkf depthWriteEnable, 1
  vkf depthCompareOp, VK_COMPARE_OP_GREATER_OR_EQUAL   ; reverse-Z
endvk
vkstruct blend_attachment, VkPipelineColorBlendAttachmentState
  vkf colorWriteMask, 0xf
endvk
vkstruct blend_state, VkPipelineColorBlendStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO
  vkf attachmentCount, 1
  vkf pAttachments, blend_attachment
endvk
vkstruct dynamic_state, VkPipelineDynamicStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO
  vkf dynamicStateCount, 2
  vkf pDynamicStates, dynamic_states
endvk
vkstruct rendering_ci, VkPipelineRenderingCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
  vkf colorAttachmentCount, 1
  vkf pColorAttachmentFormats, g_sc_format
  vkf depthAttachmentFormat, DEPTH_FORMAT
endvk

vkstruct compute_ci, VkComputePipelineCreateInfo, VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO
  vkf_at stage
  dd VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0
  dq 0
  dd 0, VK_SHADER_STAGE_COMPUTE_BIT
compute_module:  dq 0, s_main, 0
endvk

vkstruct pipeline_ci, VkGraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
  vkf pNext, rendering_ci
  vkf stageCount, 2
  vkf pStages, stages
  vkf pVertexInputState, vertex_input
  vkf pInputAssemblyState, input_assembly
  vkf pViewportState, viewport_state
  vkf pRasterizationState, raster_state
  vkf pMultisampleState, multisample
  vkf pDepthStencilState, depth_state
  vkf pColorBlendState, blend_state
  vkf pDynamicState, dynamic_state
endvk

section .text

%define PASS_DEPTH    0                ; depth only
%define PASS_COLOR    1                ; HDR, shades exactly what the depth passes left
%define PASS_SHADOW   2                ; depth only, biased, casters behind the camera clamp
%define PASS_SCREEN   3                ; no depth, straight to the swapchain

; graphics_pipeline(vert module, frag module or 0, cull mode, PASS_*, VkPipeline *out)
proc graphics_pipeline
  mov [rel stage_vert + VkPipelineShaderStageCreateInfo.module], rdi
  mov [rel stage_frag + VkPipelineShaderStageCreateInfo.module], rsi
  cmp rsi, 1
  mov eax, 2
  sbb eax, 0                           ; one stage without a fragment shader
  mov [rel pipeline_ci + VkGraphicsPipelineCreateInfo.stageCount], eax
  mov [rel raster_state + VkPipelineRasterizationStateCreateInfo.cullMode], edx

  mov eax, ecx
  and eax, 1                           ; colour outputs: PASS_COLOR and PASS_SCREEN
  mov [rel blend_state + VkPipelineColorBlendStateCreateInfo.attachmentCount], eax
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.colorAttachmentCount], eax
  xor eax, 1
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthWriteEnable], eax

  xor eax, eax
  cmp ecx, PASS_SHADOW
  sete al
  mov [rel raster_state + VkPipelineRasterizationStateCreateInfo.depthClampEnable], eax
  mov [rel raster_state + VkPipelineRasterizationStateCreateInfo.depthBiasEnable], eax

  mov eax, VK_COMPARE_OP_GREATER_OR_EQUAL
  mov edx, VK_COMPARE_OP_EQUAL
  cmp ecx, PASS_COLOR
  cmove eax, edx
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthCompareOp], eax

  xor eax, eax
  xor edx, edx
  mov r9d, DEPTH_FORMAT
  lea rsi, [rel hdr_format]
  lea rdi, [rel g_sc_format]
  cmp ecx, PASS_SCREEN
  setne al
  cmovne edx, r9d
  cmove rsi, rdi
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthTestEnable], eax
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.depthAttachmentFormat], edx
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.pColorAttachmentFormats], rsi

  mov r9, r8
  mov rdi, [rel g_dev]
  xor esi, esi
  mov edx, 1
  lea rcx, [rel pipeline_ci]
  xor r8d, r8d
  vkcall vkCreateGraphicsPipelines
  vkcheck "vkCreateGraphicsPipelines"
  return
endproc

; compute_pipeline(module, VkPipeline *out)
proc compute_pipeline
  mov [rel compute_module], rdi
  mov r9, rsi
  mov rdi, [rel g_dev]
  xor esi, esi
  mov edx, 1
  lea rcx, [rel compute_ci]
  xor r8d, r8d
  vkcall vkCreateComputePipelines
  vkcheck "vkCreateComputePipelines"
  return
endproc

proc pipelines_init, 0, rbx, r12
  xor ebx, ebx
.module:
  mov eax, ebx
  shl eax, 4
  lea rcx, [rel module_table]
  add rcx, rax
  mov rax, [rcx]
  mov [rel module_ci + VkShaderModuleCreateInfo.pCode], rax
  mov rax, [rcx + 8]
  mov [rel module_ci + VkShaderModuleCreateInfo.codeSize], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel module_ci]
  xor edx, edx
  lea rcx, [rel modules]
  lea rcx, [rcx + rbx * 8]
  vkcall vkCreateShaderModule
  vkcheck "vkCreateShaderModule"
  inc ebx
  cmp ebx, MODULE_COUNT
  jb .module

  mov rax, [rel g_set_layout]
  mov [rel set_layouts], rax
  mov rax, [rel g_target_layout]
  mov [rel set_layouts + 8], rax
  mov rdi, [rel g_dev]
  lea rsi, [rel layout_ci]
  xor edx, edx
  lea rcx, [rel g_layout]
  vkcall vkCreatePipelineLayout
  vkcheck "vkCreatePipelineLayout"
  mov rax, [rel g_layout]
  mov [rel pipeline_ci + VkGraphicsPipelineCreateInfo.layout], rax
  mov [rel compute_ci + VkComputePipelineCreateInfo.layout], rax

%macro gfx_pipe 5
  mov rdi, [rel %1]
  %ifidn %2, 0
    xor esi, esi
  %else
    mov rsi, [rel %2]
  %endif
  mov edx, %3
  mov ecx, %4
  lea r8, [rel %5]
  call graphics_pipeline
%endmacro
  gfx_pipe m_depth_vert, 0, VK_CULL_MODE_BACK_BIT, PASS_DEPTH, g_pipe_depth
  gfx_pipe m_mesh_vert, m_masked_frag, VK_CULL_MODE_NONE, PASS_DEPTH, g_pipe_depth + 8
  gfx_pipe m_mesh_vert, m_mesh_frag, VK_CULL_MODE_BACK_BIT, PASS_COLOR, g_pipe_color
  gfx_pipe m_mesh_vert, m_mesh_frag, VK_CULL_MODE_NONE, PASS_COLOR, g_pipe_color + 8
  gfx_pipe m_depth_vert, 0, VK_CULL_MODE_BACK_BIT, PASS_SHADOW, g_pipe_shadow
  gfx_pipe m_mesh_vert, m_masked_frag, VK_CULL_MODE_NONE, PASS_SHADOW, g_pipe_shadow + 8
  gfx_pipe m_fullscreen, m_tonemap, VK_CULL_MODE_NONE, PASS_SCREEN, g_pipe_tonemap
  mov rdi, [rel m_cull]
  lea rsi, [rel g_pipe_cull]
  call compute_pipeline
  mov rdi, [rel m_pack]
  lea rsi, [rel g_pipe_pack]
  call compute_pipeline
  mov rdi, [rel m_pyramid]
  lea rsi, [rel g_pipe_pyramid]
  call compute_pipeline
  mov rdi, [rel m_clusters]
  lea rsi, [rel g_pipe_clusters]
  call compute_pipeline

  xor ebx, ebx
.release:
  lea rax, [rel modules]
  mov rsi, [rax + rbx * 8]
  mov rdi, [rel g_dev]
  xor edx, edx
  vkcall vkDestroyShaderModule
  inc ebx
  cmp ebx, MODULE_COUNT
  jb .release
  return
endproc

proc pipelines_shutdown, 0, rbx, r12
  lea rbx, [rel g_pipe_depth]          ; all pipelines are contiguous
  lea r12, [rel modules]
.pipeline:
  mov rdi, [rel g_dev]
  mov rsi, [rbx]
  xor edx, edx
  vkcall vkDestroyPipeline
  add rbx, 8
  cmp rbx, r12
  jb .pipeline
  mov rdi, [rel g_dev]
  mov rsi, [rel g_layout]
  xor edx, edx
  vkcall vkDestroyPipelineLayout
  return
endproc
