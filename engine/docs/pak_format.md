# .pak format, versions 1 and 2

Little-endian. The engine `mmap`s the file and uses it in place, so every section offset is
64-byte aligned from the start of the file. World space is right-handed, y up (same as glTF).
`src/inc/pak.inc` holds the NASM structs and must match.

## Header, 128 bytes
| off | type | field |
|---|---|---|
| 0 | u32 | magic `0x4B415045` ("EPAK") |
| 4 | u32 | version: 1 without, 2 with an extra section |
| 8 | u32 | vertex_count |
| 12 | u32 | index_count |
| 16 | u32 | mesh_count |
| 20 | u32 | material_count |
| 24 | u32 | texture_count, at most 4096 |
| 28 | u32 | instance_count, may be 0 |
| 32 | u64 | vertices_off |
| 40 | u64 | indices_off |
| 48 | u64 | meshes_off |
| 56 | u64 | materials_off |
| 64 | u64 | textures_off |
| 72 | u64 | instances_off |
| 80 | u64 | file_size |
| 88 | f32x3 | scene bounds min |
| 100 | f32x3 | scene bounds max |
| 112 | u64 | extra_off, 0 = none (always in version 1) |
| 120 | u64 | extra_size, 0 = none (always in version 1) |

Without instances the scene bounds are zero.

Offsets and sizes are 64-bit throughout, files may be larger than 4 GiB. The engine draws at most 2^31 - 1 vertices
(less 5 * 2^20 with `ENG_FX`, the room of skinned copies) and 2^22 meshes.

## Vertex, 32 bytes
| off | type | field |
|---|---|---|
| 0 | f32x3 | position |
| 12 | snorm16x2 | normal, octahedral |
| 16 | f32x2 | uv |
| 24 | snorm16x2 | tangent, octahedral |
| 28 | f32 | tangent handedness, its sign is the sign in bitangent = cross(n, t) * sign. Magnitude 1, or up to 2 with vertex paint in the mantissa: occlusion in bits 15-22, dirt in 7-14, edge wear in 0-6 |

Octahedral encode: `p = n.xy / (|n.x| + |n.y| + |n.z|)`; if `n.z < 0`:
`p = (1 - |p.yx|) * (p.x >= 0 ? 1 : -1, p.y >= 0 ? 1 : -1)`. snorm16 = round(clamp(p, -1, 1) * 32767).

## Indices
u32 triangle list, counter-clockwise front faces. Relative to the mesh's `vertex_offset`.

## Mesh, 96 bytes
| off | type | field |
|---|---|---|
| 0 | f32x4 | bounding sphere in mesh space: centre, radius. Contains every vertex. |
| 16 | u32 | vertex_offset |
| 20 | u32 | material |
| 24 | u32 | lod_count, 1..4 |
| 28 | u32 | zero |
| 32 | 4 x { u32 first_index, u32 index_count, f32 error, u32 zero } | LOD 0 is full detail with error 0. Error is the absolute geometric error in mesh units, increasing. Unused entries repeat the last valid LOD. A LOD without indices draws nothing, so meshes can take turns with distance. |

## Material, 64 bytes
| off | type | field |
|---|---|---|
| 0 | f32x4 | base colour factor, linear |
| 16 | f32x3 | emissive factor, linear |
| 28 | f32 | metallic factor |
| 32 | f32 | roughness factor |
| 36 | f32 | normal scale |
| 40 | f32 | alpha cutoff, 0 = opaque |
| 44 | u32 | flags: bit 0 double sided, bit 1 alpha masked. Plants, ENG_FX only: bit 2 sways in the wind as a whole; bit 3 leaf cards, the whole part of u is the shade inside the crown in eighths, that of v the wind phase; bit 4 upright quads for eight directions, only the one towards the viewer is drawn. Weathering: bit 5 the red channel of the metallic-roughness texture is ambient occlusion, bit 6 vertex paint: worn edges take the colour in bits 8-19 (bare metal with bit 7), dirt the one in bits 20-31. Colours are r, g, b from the lowest bit, 4 bits each, square root of linear. Without bit 6, bit 8 is skin: light spreads under it, so the edge of a shadow is soft and warm, and it has a second, sharper highlight. Only `ENG_FX` draws bits 2 and up |
| 48 | u32 | base colour texture, 0xffffffff = none |
| 52 | u32 | metallic-roughness texture (g = roughness, b = metallic) |
| 56 | u32 | normal texture (rg only, z is reconstructed) |
| 60 | u32 | emissive texture |

## Texture, 32 bytes
| off | type | field |
|---|---|---|
| 0 | u32 | width |
| 4 | u32 | height |
| 8 | u32 | mip_count, full chain down to 1x1 |
| 12 | u32 | VkFormat: 146 BC7_SRGB, 145 BC7_UNORM, 141 BC5_UNORM |
| 16 | u64 | data_off, from file start |
| 24 | u64 | data_size |

Mips follow each other without padding, mip 0 first. Mip n is `max(1, w >> n)` by `max(1, h >> n)`
texels, stored as `ceil(w/4) * ceil(h/4)` blocks of 16 bytes.

## Instances
Nine arrays of `N = align_up(instance_count, 8)` 4-byte elements, back to back:
px, py, pz, qx, qy, qz, qw, scale (f32), mesh (u32). Padding elements are zero.
Quaternions are unit length. Scale is uniform and positive.

## Extra section
`extra_size` bytes of opaque application data at `extra_off`, 64-byte aligned, not overlapping any
other section. The engine only checks that it lies inside the file. Writers use version 2 exactly
when it is present, so files without one stay version 1.
