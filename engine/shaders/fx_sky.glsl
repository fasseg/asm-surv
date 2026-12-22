// The sky in a direction with its clouds. detail adds stars, moon and the sun's disc.
vec3 skyWith(Globals g, Fx fx, vec3 d, bool detail) {
    const Env e = fx.env;
    vec3 c = skyMap(d);
    if (d.y <= 0.0) return c;
    if (detail) {
        const float night = smoothstep(0.02, -0.2, e.skySun.y) * e.stars;
        if (night > 0.0) {
            const vec3 q = d * 220.0, cell = floor(q);
            const uint h = hash(uint(int(cell.x)) * 73856093u ^ uint(int(cell.y)) * 19349663u ^ uint(int(cell.z)) * 83492791u);
            if (h % 420u < 3u) c += night * exp(-dot(fract(q) - 0.5, fract(q) - 0.5) * 26.0) * (0.02 + 0.25 * hashf(h + 9u) * hashf(h + 5u)) * vec3(0.9, 0.95, 1.1);
            const float moon = dot(d, g.sunDir);
            c += night * smoothstep(0.99985, 0.99992, moon) * vec3(1.1, 1.05, 0.95) * (0.5 + 0.5 * fbm(d.xz * 90.0, 3));
        }
        c += smoothstep(0.99990, 0.99996, dot(d, e.skySun)) * e.sunColor * 90.0 * (1.0 - e.cloudCover) * step(0.0, e.skySun.y);
    }
    if (fx.gfx.clouds == 0 || e.cloudCover <= 0.01) return c;
    if (fx.gfx.clouds > 1) {
        const uint slot = fx.frame / CLOUD_CYCLE % 3;
        const float t = (float(fx.frame % CLOUD_CYCLE) + 1.0) / float(CLOUD_CYCLE);
        vec4 sum = vec4(0.0);
        for (uint i = 1; i < 3; i++) {   // i = 1: the older one
            const uint k = (slot + i) % 3, st = ST_CLOUDS + k * 3;
            // Where this cloud stood when it was drawn
            const vec2 moved = CLOUD_DRIFT * (g.time - fx.state.v[st]) - (g.camPos.xz - vec2(fx.state.v[st + 1], fx.state.v[st + 2]));
            const vec3 q = normalize(vec3(d.x, d.y, d.z) * (CLOUD_BASE + 400.0) / max(d.y, 0.02) - vec3(moved.x, 0.0, moved.y));
            // Four taps between texels cover 3x3 of them, over which the march's dither averages out
            for (uint tap = 0; tap < 4; tap++) {
                const vec2 off = (vec2(tap & 1u, tap >> 1) - 0.5) / float(CLOUD_SIZE);
                const vec2 uv = clamp(cloudUv(q) + off, 0.5 / float(CLOUD_SIZE), 1.0 - 0.5 / float(CLOUD_SIZE));
                sum += textureLod(sampler2D(fxTex[FX_CLOUDS], samplers[0]), vec2(uv.x, (uv.y + float(k)) / 3.0), 0.0) * (i == 1 ? 1.0 - t : t) * 0.25;
            }
        }
        return c * sum.a + sum.rgb + e.flash * vec3(0.8, 0.9, 1.2) * 1.6 * (1.0 - sum.a);
    }
    // Two layers of flat cloud, lit by how thick they are towards the sun
    const vec3 lit = e.sunColor * 0.42 + ambientCube(fx, vec3(0, 1, 0)) * 0.8;
    const vec3 dark = ambientCube(fx, vec3(0, 1, 0)) * mix(0.75, 0.28, e.cloudDark);
    for (int layer = 1; layer >= 0; layer--) {
        const float height = layer == 0 ? 1400.0 : 4200.0;
        const vec2 p = (d.xz / (d.y + 0.06) * height + g.camPos.xz) * (layer == 0 ? 0.00042 : 0.00016) + e.wind * g.time * (layer == 0 ? 0.0022 : 0.0008);
        const vec2 warp = vec2(vnoise(p * 1.3 + 7.0), vnoise(p * 1.3 + 41.0)) * 0.7;
        const int octaves = fx.gfx.clouds == 1 || !detail ? 4 : 6;
        const float cover = mix(0.72, 0.22, e.cloudCover) + (layer == 1 ? 0.08 : 0.0);
        const float n = fbm(p + warp, octaves);
        const float a = smoothstep(cover, cover + 0.22, n);
        if (a <= 0.0) continue;
        const float toward = fbm(p + warp + normalize(g.sunDir.xz + 1e-4) * 0.09, octaves - 1);
        const float thick = clamp((n - cover) * 2.6, 0.0, 1.0);
        const float light = clamp(1.0 - (toward - cover) * 2.4, 0.0, 1.0) * (1.0 - thick * 0.55);
        const float silver = pow(max(dot(d, g.sunDir), 0.0), 12.0) * (1.0 - thick) * 1.4;
        c = mix(c, mix(dark, lit, light) + e.sunColor * silver * 0.5 + e.flash * vec3(0.8, 0.9, 1.2) * 2.0, a * smoothstep(0.0, 0.14, d.y) * (layer == 0 ? 0.96 : 0.6));
    }
    return c;
}
