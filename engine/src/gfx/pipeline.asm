; Shaders and pipelines.
%include "abi.inc"
%include "gfx.inc"

section .bss
alignb 8
global g_layout, g_mesh_pipeline
g_layout:         resq 1
g_mesh_pipeline:  resq 1

section .rodata
align 4
spv_vert:        incbin "mesh.vert.spv"
spv_vert_end:
align 4
spv_frag:        incbin "mesh.frag.spv"
spv_frag_end:
s_main:          db "main", 0
align 4
dynamic_states:  dd VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
push_range:      dd PUSH_STAGES, 0, PUSH_SIZE

section .data
vkstruct module_ci, VkShaderModuleCreateInfo, VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
endvk

vkstruct layout_ci, VkPipelineLayoutCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
  vkf setLayoutCount, 1
  vkf pSetLayouts, g_set_layout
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
  vkf cullMode, VK_CULL_MODE_NONE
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

; make_module(code, bytes, VkShaderModule *out)
proc make_module
  mov [rel module_ci + VkShaderModuleCreateInfo.pCode], rdi
  mov [rel module_ci + VkShaderModuleCreateInfo.codeSize], rsi
  mov rcx, rdx
  mov rdi, [rel g_dev]
  lea rsi, [rel module_ci]
  xor edx, edx
  vkcall vkCreateShaderModule
  vkcheck "vkCreateShaderModule"
  return
endproc

proc pipelines_init
  lea rdi, [rel spv_vert]
  mov esi, spv_vert_end - spv_vert
  lea rdx, [rel stage_vert + VkPipelineShaderStageCreateInfo.module]
  call make_module
  lea rdi, [rel spv_frag]
  mov esi, spv_frag_end - spv_frag
  lea rdx, [rel stage_frag + VkPipelineShaderStageCreateInfo.module]
  call make_module

  mov rdi, [rel g_dev]
  lea rsi, [rel layout_ci]
  xor edx, edx
  lea rcx, [rel g_layout]
  vkcall vkCreatePipelineLayout
  vkcheck "vkCreatePipelineLayout"
  mov rax, [rel g_layout]
  mov [rel pipeline_ci + VkGraphicsPipelineCreateInfo.layout], rax

  mov rdi, [rel g_dev]
  xor esi, esi
  mov edx, 1
  lea rcx, [rel pipeline_ci]
  xor r8d, r8d
  lea r9, [rel g_mesh_pipeline]
  vkcall vkCreateGraphicsPipelines
  vkcheck "vkCreateGraphicsPipelines"

  mov rdi, [rel g_dev]
  mov rsi, [rel stage_vert + VkPipelineShaderStageCreateInfo.module]
  xor edx, edx
  vkcall vkDestroyShaderModule
  mov rdi, [rel g_dev]
  mov rsi, [rel stage_frag + VkPipelineShaderStageCreateInfo.module]
  xor edx, edx
  vkcall vkDestroyShaderModule
  return
endproc

proc pipelines_shutdown
  mov rdi, [rel g_dev]
  mov rsi, [rel g_mesh_pipeline]
  xor edx, edx
  vkcall vkDestroyPipeline
  mov rdi, [rel g_dev]
  mov rsi, [rel g_layout]
  xor edx, edx
  vkcall vkDestroyPipelineLayout
  return
endproc
