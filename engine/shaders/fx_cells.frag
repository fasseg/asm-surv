#version 460
// A surface between the centres of two cells closes the side they share. Both learn where it lies.
#include "fx.glsl"
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(set = 1, binding = 14, r32ui) uniform uimage3D giCells;
layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint material;
layout(location = 2) in float along;
layout(location = 3) in float facing;
void main() {
    // At half a metre a pixel the smallest mips are read: what is mostly holes lets the light through
    const Material m = pc.g.materials.v[material];
    if (m.alphaCutoff > 0.0 && m.baseTex != NO_TEXTURE &&
        texture(sampler2D(textures[nonuniformEXT(m.baseTex)], smp), uv).a * m.baseColor.a < m.alphaCutoff) return;
    Fx fx = fxParams();
    const uint axis = pc.param;
    const ivec2 at = ivec2(gl_FragCoord.xy);
    const int deep = axis == 1 ? GI_SIZE.y : GI_SIZE.x;
    if (at.y >= (axis == 1 ? GI_SIZE.z : GI_SIZE.y)) return;
    const int k = int(floor(along - 0.5));
    const float t = along - 0.5 - float(k);   // from the centre of cell k to the next one's
    ivec3 cell = axis == 0 ? ivec3(k, at.yx) : axis == 1 ? ivec3(at.x, k, at.y) : ivec3(at, k);
    // A cell that sees the surface from behind lies within something solid, a rock: it is not shut in there but has
    // the light around it, or the ground at the rock's foot would be as black as a sealed room
    const bool sheet = (m.flags & 1u) != 0;
    if (k >= 0 && k < deep && (sheet || facing <= 0.0)) imageAtomicOr(giCells, giWrap(fx.giOrigin + cell), giSideBit(t) << (axis * 10));
    cell[axis]++;
    if (k >= -1 && k + 1 < deep && (sheet || facing >= 0.0)) imageAtomicOr(giCells, giWrap(fx.giOrigin + cell), giSideBit(1.0 - t) << (axis * 10 + 5));
}
