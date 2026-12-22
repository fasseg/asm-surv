// Geometry clipmap: TERRAIN_LEVELS squares of 8x8 blocks around the camera, each twice as wide,
// with the middle 4x4 left out. Vertices slide onto the coarser grid towards a level's edge.
vec2 blockOrigin(Globals g, Fx fx, uint level, uvec2 cell) {
    const float block = fx.terrainStep * BLOCK_QUADS * float(1u << level);
    const vec2 center = round(g.camPos.xz / (block * 2.0)) * block * 2.0;
    return center + (vec2(cell) - 4.0) * block;
}
vec3 terrainVertex(Globals g, Fx fx, uint packed, uint index) {
    const uint level = packed >> 8;
    const float spacing = fx.terrainStep * float(1u << level);
    const vec2 grid = vec2(index % 33u, index / 33u);
    const vec2 origin = blockOrigin(g, fx, level, uvec2(packed & 7u, packed >> 3 & 7u));
    vec2 xz = origin + grid * spacing;
    const float width = spacing * BLOCK_QUADS;
    const vec2 center = round(g.camPos.xz / (width * 2.0)) * width * 2.0;
    const vec2 d = abs(xz - center) / width;       // 0..4
    const float morph = level + 1 < TERRAIN_LEVELS ? clamp((max(d.x, d.y) - 3.0) / 0.9, 0.0, 1.0) : 0.0;
    xz -= mod(grid, 2.0) * spacing * morph;
    const float half_ = float(fx.terrainN - 1) * fx.terrainStep * 0.5;
    const vec2 inside = clamp(xz, vec2(-half_), vec2(half_));
    float y = terrainHeight(fx, inside);
    y -= length(xz - inside) * 0.05;               // the sea floor goes on past the edge
    return vec3(xz.x, y, xz.y);
}
