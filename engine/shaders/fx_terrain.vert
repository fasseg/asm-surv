#version 460
#include "fx.glsl"
#include "fx_terrain.glsl"
layout(location = 0) out vec3 worldPos;
layout(location = 1) out vec4 clipNow;
layout(location = 2) out vec4 clipBefore;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const uint view = pc.phase < 2 ? 0 : pc.phase - 1;
    worldPos = terrainVertex(g, fx, fx.blocks.v[view * TERRAIN_BLOCKS + gl_InstanceIndex], gl_VertexIndex);
    clipNow = fx.view * vec4(worldPos, 1.0);
    clipBefore = fx.prevView * vec4(worldPos, 1.0);
    gl_Position = phaseMatrix(g) * vec4(worldPos, 1.0);
}
