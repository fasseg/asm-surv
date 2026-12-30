; Pipelines of the fx renderer, built from two tables.
%include "abi.inc"
%include "engine.inc"
%include "gfx.inc"
%include "fx.inc"

section .rodata
%macro spv 2
  align 4
  %1: incbin %2
  %1_end:
%endmacro
spv v_depth, "fx_depth.vert.spv"
spv v_mesh, "fx_mesh.vert.spv"
spv v_terrain, "fx_terrain.vert.spv"
spv v_grass, "fx_grass.vert.spv"
spv v_tuft, "fx_tuft.vert.spv"
spv v_tuft_depth, "fx_tuft_depth.vert.spv"
spv v_sprite, "fx_sprite.vert.spv"
spv v_ui, "fx_ui.vert.spv"
spv v_full, "fullscreen.vert.spv"
spv v_cells, "fx_cells.vert.spv"
spv f_masked, "fx_masked.frag.spv"
spv f_mesh, "fx_mesh.frag.spv"
spv f_terrain, "fx_terrain.frag.spv"
spv f_terrain_cut, "fx_terrain_cut.frag.spv"
spv f_grass, "fx_grass.frag.spv"
spv f_tuft_mask, "fx_tuft_mask.frag.spv"
spv f_tuft, "fx_tuft.frag.spv"
spv f_sprite, "fx_sprite.frag.spv"
spv f_ui, "fx_ui.frag.spv"
spv f_final, "fx_final.frag.spv"
spv f_cells, "fx_cells.frag.spv"
spv c_terrain, "fx_terrain_cull.comp.spv"
spv c_grass, "fx_grass.comp.spv"
spv c_skin, "fx_skin.comp.spv"
spv c_sky, "fx_sky.comp.spv"
spv c_clouds, "fx_clouds.comp.spv"
spv c_ao, "fx_ao.comp.spv"
spv c_fog, "fx_fog.comp.spv"
spv c_compose, "fx_compose.comp.spv"
spv c_taa, "fx_taa.comp.spv"
spv c_bloom, "fx_bloom.comp.spv"
spv c_gi, "fx_gi.comp.spv"
s_main:          db "main", 0
align 4
dynamic_states:  dd VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
color_formats:   dd VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_A2B10G10R10_UNORM_PACK32
scene_format:    dd VK_FORMAT_R16G16B16A16_SFLOAT

%define P_DEPTH   0                    ; depth only, written
%define P_SHADOW  1                    ; the same with bias and clamp
%define P_COLOR   2                    ; three targets, equal depth
%define P_BLEND   3                    ; scene colour, depth tested
%define P_SCREEN  4                    ; swapchain
%define P_UI      5                    ; swapchain, blended
%define P_CELLS   6                    ; no target at all: the shader writes the indoor light's cells

section .data
align 8
%macro gfx_row 5                       ; out, vertex, fragment or 0, cull mode, kind
  dq %1, %2, %2_end - %2
  %ifidn %3, 0
    dq 0, 0
  %else
    dq %3, %3_end - %3
  %endif
  dd %4, %5
%endmacro
%define ROW_SIZE 48
graphics_table:
gfx_row g_fxp_depth, v_depth, 0, VK_CULL_MODE_BACK_BIT, P_DEPTH
gfx_row g_fxp_depth + 8, v_depth, f_masked, VK_CULL_MODE_NONE, P_DEPTH
gfx_row g_fxp_shadow, v_depth, 0, VK_CULL_MODE_BACK_BIT, P_SHADOW
gfx_row g_fxp_shadow + 8, v_depth, f_masked, VK_CULL_MODE_NONE, P_SHADOW
gfx_row g_fxp_color, v_mesh, f_mesh, VK_CULL_MODE_BACK_BIT, P_COLOR
gfx_row g_fxp_color + 8, v_mesh, f_mesh, VK_CULL_MODE_NONE, P_COLOR
gfx_row g_fxp_terrain_depth, v_terrain, 0, VK_CULL_MODE_BACK_BIT, P_DEPTH
gfx_row g_fxp_terrain_depth + 8, v_terrain, f_terrain_cut, VK_CULL_MODE_BACK_BIT, P_DEPTH   ; while there are hollows
gfx_row g_fxp_terrain_shadow, v_terrain, 0, VK_CULL_MODE_BACK_BIT, P_SHADOW
gfx_row g_fxp_terrain, v_terrain, f_terrain, VK_CULL_MODE_BACK_BIT, P_COLOR
gfx_row g_fxp_grass_depth, v_grass, 0, VK_CULL_MODE_NONE, P_DEPTH
gfx_row g_fxp_grass, v_grass, f_grass, VK_CULL_MODE_NONE, P_COLOR
gfx_row g_fxp_tuft_depth, v_tuft_depth, f_tuft_mask, VK_CULL_MODE_NONE, P_DEPTH
gfx_row g_fxp_tuft, v_tuft, f_tuft, VK_CULL_MODE_NONE, P_COLOR
gfx_row g_fxp_sprite, v_sprite, f_sprite, VK_CULL_MODE_NONE, P_BLEND
gfx_row g_fxp_final, v_full, f_final, VK_CULL_MODE_NONE, P_SCREEN
gfx_row g_fxp_ui, v_ui, f_ui, VK_CULL_MODE_NONE, P_UI
gfx_row g_fxp_cells, v_cells, f_cells, VK_CULL_MODE_NONE, P_CELLS
gfx_row g_fxp_cells + 8, v_cells, f_cells, VK_CULL_MODE_NONE, P_CELLS
GRAPHICS_ROWS equ ($ - graphics_table) / ROW_SIZE

%macro compute_row 2
  dq %1, %2, %2_end - %2
%endmacro
compute_table:
compute_row g_fxp_terrain_cull, c_terrain
compute_row g_fxp_grass_cull, c_grass
compute_row g_fxp_skin, c_skin
compute_row g_fxp_sky, c_sky
compute_row g_fxp_clouds, c_clouds
compute_row g_fxp_ao, c_ao
compute_row g_fxp_fog, c_fog
compute_row g_fxp_compose, c_compose
compute_row g_fxp_taa, c_taa
compute_row g_fxp_bloom, c_bloom
compute_row g_fxp_gi, c_gi
COMPUTE_ROWS equ ($ - compute_table) / 24

vkstruct module_ci, VkShaderModuleCreateInfo, VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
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
vkstruct raster, VkPipelineRasterizationStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO
  vkf polygonMode, VK_POLYGON_MODE_FILL
  vkf depthBiasConstantFactor, -1.0
  vkf depthBiasSlopeFactor, -2.0
  vkf lineWidth, 1.0
endvk
vkstruct multisample, VkPipelineMultisampleStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO
  vkf rasterizationSamples, VK_SAMPLE_COUNT_1_BIT
endvk
vkstruct depth_state, VkPipelineDepthStencilStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO
endvk
blends:
%macro blend_state_row 1               ; premultiplied: rgb + (1 - a) * background
  vkstruct %1, VkPipelineColorBlendAttachmentState
    vkf srcColorBlendFactor, VK_BLEND_FACTOR_ONE
    vkf dstColorBlendFactor, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
    vkf colorBlendOp, VK_BLEND_OP_ADD
    vkf srcAlphaBlendFactor, VK_BLEND_FACTOR_ZERO
    vkf dstAlphaBlendFactor, VK_BLEND_FACTOR_ONE
    vkf alphaBlendOp, VK_BLEND_OP_ADD
    vkf colorWriteMask, 0xf
  endvk
%endmacro
blend_state_row blend_0
blend_state_row blend_1
blend_state_row blend_2
vkstruct blend_ci, VkPipelineColorBlendStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO
  vkf pAttachments, blends
endvk
vkstruct dynamic_ci, VkPipelineDynamicStateCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO
  vkf dynamicStateCount, 2
  vkf pDynamicStates, dynamic_states
endvk
vkstruct rendering_ci, VkPipelineRenderingCreateInfo, VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
endvk
vkstruct pipeline_ci, VkGraphicsPipelineCreateInfo, VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
  vkf pNext, rendering_ci
  vkf pStages, stages
  vkf pVertexInputState, vertex_input
  vkf pInputAssemblyState, input_assembly
  vkf pViewportState, viewport_state
  vkf pRasterizationState, raster
  vkf pMultisampleState, multisample
  vkf pDepthStencilState, depth_state
  vkf pColorBlendState, blend_ci
  vkf pDynamicState, dynamic_ci
endvk
vkstruct compute_ci, VkComputePipelineCreateInfo, VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO
  vkf_at stage
  dd VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0
  dq 0
  dd 0, VK_SHADER_STAGE_COMPUTE_BIT
compute_module:  dq 0, s_main, 0
endvk

section .bss
alignb 8
%macro slot 1-2 1
  global %1
  %1: resq %2
%endmacro
pipelines:
slot g_fxp_depth, 2
slot g_fxp_shadow, 2
slot g_fxp_color, 2
slot g_fxp_terrain_depth, 2
slot g_fxp_terrain_shadow
slot g_fxp_terrain
slot g_fxp_grass_depth
slot g_fxp_grass
slot g_fxp_tuft_depth
slot g_fxp_tuft
slot g_fxp_sprite
slot g_fxp_final
slot g_fxp_ui
slot g_fxp_cells, 2
slot g_fxp_terrain_cull
slot g_fxp_grass_cull
slot g_fxp_skin
slot g_fxp_sky
slot g_fxp_clouds
slot g_fxp_ao
slot g_fxp_fog
slot g_fxp_compose
slot g_fxp_taa
slot g_fxp_bloom
slot g_fxp_gi
PIPELINES equ ($ - pipelines) / 8

section .text

; make_module(const void *code, u64 size) -> VkShaderModule, 0 for no code
proc make_module, 16
  test rdi, rdi
  jz .none
  mov [rel module_ci + VkShaderModuleCreateInfo.pCode], rdi
  mov [rel module_ci + VkShaderModuleCreateInfo.codeSize], rsi
  mov rdi, [rel g_dev]
  lea rsi, [rel module_ci]
  xor edx, edx
  mov rcx, rsp
  vkcall vkCreateShaderModule
  vkcheck "vkCreateShaderModule"
  mov rax, [rsp]
  return
.none:
  xor eax, eax
  return
endproc

proc fx_pipelines_init, 0, rbx, r12, r13, r14
  mov rax, [rel g_layout]
  mov [rel pipeline_ci + VkGraphicsPipelineCreateInfo.layout], rax
  mov [rel compute_ci + VkComputePipelineCreateInfo.layout], rax
  lea rbx, [rel graphics_table]
  mov r12d, GRAPHICS_ROWS
.graphics:
  mov rdi, [rbx + 8]
  mov rsi, [rbx + 16]
  call make_module
  mov r13, rax
  mov [rel stage_vert + VkPipelineShaderStageCreateInfo.module], rax
  mov rdi, [rbx + 24]
  mov rsi, [rbx + 32]
  call make_module
  mov r14, rax
  mov [rel stage_frag + VkPipelineShaderStageCreateInfo.module], rax
  cmp rax, 1
  mov eax, 2
  sbb eax, 0
  mov [rel pipeline_ci + VkGraphicsPipelineCreateInfo.stageCount], eax
  mov eax, [rbx + 40]
  mov [rel raster + VkPipelineRasterizationStateCreateInfo.cullMode], eax

  mov ecx, [rbx + 44]
  ; Depth: written by the depth passes, only tested by colour and sprites, absent on screen
  xor eax, eax
  cmp ecx, P_SHADOW
  setbe al
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthWriteEnable], eax
  xor eax, eax
  cmp ecx, P_BLEND
  setbe al
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthTestEnable], eax
  neg eax
  and eax, DEPTH_FORMAT
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.depthAttachmentFormat], eax
  mov eax, VK_COMPARE_OP_GREATER_OR_EQUAL
  mov edx, VK_COMPARE_OP_EQUAL
  cmp ecx, P_COLOR
  cmove eax, edx
  mov [rel depth_state + VkPipelineDepthStencilStateCreateInfo.depthCompareOp], eax
  xor eax, eax
  cmp ecx, P_SHADOW
  sete al
  mov [rel raster + VkPipelineRasterizationStateCreateInfo.depthClampEnable], eax
  mov [rel raster + VkPipelineRasterizationStateCreateInfo.depthBiasEnable], eax
  ; Colour targets
  xor eax, eax
  lea rdx, [rel color_formats]
  cmp ecx, P_SHADOW
  jbe .targets
  mov eax, 3
  cmp ecx, P_COLOR
  je .targets
  mov eax, 1
  lea rdx, [rel scene_format]
  cmp ecx, P_BLEND
  je .targets
  lea rdx, [rel g_sc_format]
  cmp ecx, P_CELLS
  jne .targets
  xor eax, eax
.targets:
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.colorAttachmentCount], eax
  mov [rel rendering_ci + VkPipelineRenderingCreateInfo.pColorAttachmentFormats], rdx
  mov [rel blend_ci + VkPipelineColorBlendStateCreateInfo.attachmentCount], eax
  xor eax, eax
  cmp ecx, P_BLEND
  sete al
  xor edx, edx
  cmp ecx, P_UI
  sete dl
  or eax, edx
  mov [rel blend_0 + VkPipelineColorBlendAttachmentState.blendEnable], eax

  mov rdi, [rel g_dev]
  xor esi, esi
  mov edx, 1
  lea rcx, [rel pipeline_ci]
  xor r8d, r8d
  mov r9, [rbx]
  vkcall vkCreateGraphicsPipelines
  vkcheck "vkCreateGraphicsPipelines (fx)"
  mov rdi, [rel g_dev]
  mov rsi, r13
  xor edx, edx
  vkcall vkDestroyShaderModule
  mov rdi, [rel g_dev]
  mov rsi, r14
  xor edx, edx
  vkcall vkDestroyShaderModule
  add rbx, ROW_SIZE
  dec r12d
  jnz .graphics

  lea rbx, [rel compute_table]
  mov r12d, COMPUTE_ROWS
.compute:
  mov rdi, [rbx + 8]
  mov rsi, [rbx + 16]
  call make_module
  mov r13, rax
  mov [rel compute_module], rax
  mov rdi, [rel g_dev]
  xor esi, esi
  mov edx, 1
  lea rcx, [rel compute_ci]
  xor r8d, r8d
  mov r9, [rbx]
  vkcall vkCreateComputePipelines
  vkcheck "vkCreateComputePipelines (fx)"
  mov rdi, [rel g_dev]
  mov rsi, r13
  xor edx, edx
  vkcall vkDestroyShaderModule
  add rbx, 24
  dec r12d
  jnz .compute
  return
endproc

proc fx_pipelines_shutdown, 0, rbx, r12
  lea rbx, [rel pipelines]
  mov r12d, PIPELINES
.next:
  mov rdi, [rel g_dev]
  mov rsi, [rbx]
  xor edx, edx
  vkcall vkDestroyPipeline
  add rbx, 8
  dec r12d
  jnz .next
  return
endproc
