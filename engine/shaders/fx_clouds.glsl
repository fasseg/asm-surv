// Clouds are marched into a map of the upper sky (octahedral square, three slots below each other) that is
// renewed over CLOUD_CYCLE frames: one slot is being drawn, the two finished ones are faded over each other.
const uint CLOUD_SIZE = 1024, CLOUD_CYCLE = 32;
const float CLOUD_BASE = 1300.0, CLOUD_DEEP = 1500.0;
const vec2 CLOUD_DRIFT = vec2(7.0, 4.5);          // m/s, steady: following every gust would make the sky race

vec2 cloudUv(vec3 d) {   // upper hemisphere to 0..1
    const vec2 p = d.xz / (abs(d.x) + abs(d.y) + abs(d.z));
    return vec2(p.x + p.y, p.x - p.y) * 0.5 + 0.5;
}
vec3 cloudDir(vec2 uv) {
    const vec2 e = uv * 2.0 - 1.0, p = vec2(e.x + e.y, e.x - e.y) * 0.5;
    return normalize(vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y));
}
// How much cloud stands over a place, 0..1. p in metres, already drifted
float cloudCoverage(vec2 p, float cover, int octaves) {
    const vec2 q = p * 0.00034;
    const float n = fbm(q + vec2(vnoise(q * 0.7 + 7.0), vnoise(q * 0.7 + 41.0)) * 1.2, octaves) * (octaves < 4 ? 1.06 : 1.0);
    const float edge = mix(0.66, 0.16, cover);
    return clamp((n - edge) / 0.3, 0.0, 1.0);
}
// Share of the sun that gets through the clouds standing over a place
float cloudShadeAt(vec2 p, float cover) {
    return 1.0 - 0.8 * smoothstep(0.05, 0.6, cloudCoverage(p, cover, 3)) * (1.0 - 0.8 * smoothstep(0.75, 1.0, cover));
}
// The place whose clouds shade a point on the ground
vec2 cloudOver(vec3 pos, vec3 sun, float time) { return pos.xz + sun.xz / max(sun.y, 0.12) * (CLOUD_BASE + 300.0 - pos.y) - CLOUD_DRIFT * time; }
// cloudShadeAt lies in a map around the camera's place, fx_clouds.comp renews it when that has moved a texel on:
// it changes over hundreds of metres, too slowly to work it out for every pixel.
const float SHADE_SPAN = 9216.0, SHADE_TEXEL = SHADE_SPAN / 512.0;
vec2 cloudShadeCorner(Globals g) { return floor(cloudOver(g.camPos, g.sunDir, g.time) / SHADE_TEXEL) * SHADE_TEXEL - SHADE_SPAN * 0.5; }
float cloudShade(Fx fx, vec3 pos, vec3 sun, float time) {
    if (fx.gfx.clouds < 2 || fx.env.cloudCover <= 0.02) return 1.0;
    const vec2 over = cloudOver(pos, sun, time);
    const vec2 uv = (over - vec2(fx.state.v[ST_CLOUD_SHADE], fx.state.v[ST_CLOUD_SHADE + 1])) / SHADE_SPAN;
    if (any(greaterThan(abs(uv - 0.5), vec2(0.5 - 0.5 / 512.0)))) return cloudShadeAt(over, fx.env.cloudCover);   // far away
    return textureLod(sampler2D(fxTex[FX_CLOUD_SHADE], samplers[0]), uv, 0.0).r;
}
