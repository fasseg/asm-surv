; See docs/pak_format.md
%ifndef PAK_INC
%define PAK_INC
%define PAK_MAGIC    0x4B415045
%define PAK_VERSION  2                 ; 1 is the same without an extra section
%define NO_TEXTURE   0xffffffff

struc pak_header
  .magic           resd 1
  .version         resd 1
  .vertex_count    resd 1
  .index_count     resd 1
  .mesh_count      resd 1
  .material_count  resd 1
  .texture_count   resd 1
  .instance_count  resd 1
  .vertices_off    resq 1
  .indices_off     resq 1
  .meshes_off      resq 1
  .materials_off   resq 1
  .textures_off    resq 1
  .instances_off   resq 1
  .file_size       resq 1
  .bounds_min      resd 3
  .bounds_max      resd 3
  .extra_off       resq 1
  .extra_size      resq 1
endstruc

struc pak_lod
  .first_index     resd 1
  .index_count     resd 1
  .error           resd 1
  .zero            resd 1
endstruc

struc pak_mesh
  .sphere          resd 4
  .vertex_offset   resd 1
  .material        resd 1
  .lod_count       resd 1
  .first_bin       resd 1               ; zero in the file, set at load time
  .lods            resb 4 * pak_lod_size
endstruc

struc pak_texture
  .width           resd 1
  .height          resd 1
  .mip_count       resd 1
  .format          resd 1
  .data_off        resq 1
  .data_size       resq 1
endstruc

%define PAK_VERTEX_SIZE    32
%define PAK_MATERIAL_SIZE  64
%define PAK_MATERIAL_FLAGS 44
%define PAK_MATERIAL_TEXTURES 48       ; four texture indices
%define MAX_TEXTURE_SIZE   16384
%endif
