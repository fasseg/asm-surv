#version 460
// Exposure, bloom, sharpening, grading and tone curve into the swapchain (sRGB on write).
#include "fx.glsl"
layout(location = 0) out vec4 outColor;
// AgX, minimal version by Benjamin Wrensch
vec3 agx(vec3 v) {
    v = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772, 0.0784336, 0.0792237451477643, 0.0791661274605434, 0.879142973793104) * v;
    v = clamp((log2(max(v, vec3(1e-10))) + 12.47393) / (4.026069 + 12.47393), 0.0, 1.0);
    const vec3 x2 = v * v, x4 = x2 * x2;
    v = 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + 0.4298 * x2 + 0.1191 * v - 0.00232;
    const float luma = dot(v, vec3(0.2126, 0.7152, 0.0722));
    v = pow(max(v, vec3(0.0)), vec3(1.36));
    v = mix(vec3(dot(v, vec3(0.2126, 0.7152, 0.0722))), v, 1.28);
    v = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368, 1.15190312990417, -0.0980434501171241, -0.0990297440797205, -0.0989611768448433, 1.15107367264116) * v;
    return pow(max(v, vec3(0.0)), vec3(2.2));
}
void main() {
    Fx fx = fxParams();
    const Env e = fx.env;
    const vec2 uv = gl_FragCoord.xy / fx.outputSize, t = 1.0 / fx.outputSize;
    const uint src = FX_HISTORY + fx.historyIndex;
    #define AT(o) textureLod(sampler2D(fxTex[src], samplers[0]), uv + (o), 0.0).rgb
    if (fx.gfx.debugView != 0 && fx.gfx.debugView < 7) {
        vec3 d = vec3(0.0);
        if (fx.gfx.debugView == 1) d = vec3(textureLod(sampler2D(fxTex[FX_AO], samplers[0]), uv, 0.0).r);
        if (fx.gfx.debugView == 2) d = octDecode2(textureLod(sampler2D(fxTex[FX_NORMAL], samplers[0]), uv, 0.0).xy * 2.0 - 1.0) * 0.5 + 0.5;
        if (fx.gfx.debugView == 3) d = vec3(abs(textureLod(sampler2D(fxTex[FX_VELOCITY], samplers[0]), uv, 0.0).rg) * 40.0, 0.0);
        if (fx.gfx.debugView == 4) d = vec3(textureLod(sampler2D(fxTex[FX_NORMAL], samplers[0]), uv, 0.0).z);
        if (fx.gfx.debugView == 5) d = textureLod(sampler2D(fxTex[FX_SKY], samplers[0]), uv, 0.0).rgb;
        if (fx.gfx.debugView == 6) d = vec3(fract(log2(1.0 / max(textureLod(sampler2D(depthImage, samplers[0]), uv, 0.0).r, 1e-6))));
        outColor = vec4(d, 1.0);
        return;
    }
    vec3 c = AT(vec2(0.0));
    if (fx.gfx.motionBlur > 0.0) {
        vec2 v = textureLod(sampler2D(fxTex[FX_VELOCITY], samplers[0]), uv, 0.0).rg * fx.gfx.motionBlur * clamp(0.016667 / max(fx.dt, 0.004), 0.3, 2.0);
        const float len = length(v);
        if (len > 0.0015) {
            v *= min(1.0, 0.035 / len);
            const float n = ign(gl_FragCoord.xy, fx.frame);
            for (int i = 1; i < 8; i++) c += AT(v * ((float(i) + n) / 8.0 - 0.5));
            c /= 8.0;
        }
    }
    if (fx.gfx.sharpen > 0.0) {   // contrast adaptive, on squashed values
        #define SQ(x) ((x) / (1.0 + (x)))
        const vec3 m = SQ(c), a = SQ(AT(vec2(0, -t.y))), b = SQ(AT(vec2(-t.x, 0))), d = SQ(AT(vec2(t.x, 0))), f = SQ(AT(vec2(0, t.y)));
        const vec3 lo = min(m, min(min(a, b), min(d, f))), hi = max(m, max(max(a, b), max(d, f)));
        const vec3 w = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, vec3(1e-4)), 0.0, 1.0)) * -mix(0.08, 0.2, fx.gfx.sharpen);
        const vec3 s = clamp((m + (a + b + d + f) * w) / (1.0 + 4.0 * w), 0.0, 0.999);
        c = s / (1.0 - s);
    }
    if (fx.gfx.bloom > 0) c = mix(c, textureLod(sampler2D(fxTex[FX_BLOOM], samplers[0]), uv, 0.0).rgb, 0.05 + 0.05 * e.dust);
    if (fx.gfx.debugView == 7) c = textureLod(sampler2D(fxTex[FX_ENV], samplers[0]), uv, 0.0).rgb;   // exposed like the scene
    c *= fx.state.v[ST_EXPOSURE] * exp2(e.exposure) * fx.gfx.brightness;
    const vec2 q = uv - 0.5;
    c *= 1.0 - e.vignette * smoothstep(0.25, 0.95, dot(q, q) * 2.6);
    c = mix(c, c * e.tint, e.tintStrength * smoothstep(0.1, 0.8, fx.state.v[ST_OPEN]));   // the weather's colour stays outside
    c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, e.saturation);
    c = agx(max(c, vec3(0.0)));
    c += (hashf(uint(gl_FragCoord.x) * 1973u + uint(gl_FragCoord.y) * 9277u + fx.frame * 26699u) - 0.5) * (e.grain * 0.05 * sqrt(max(c, vec3(0.0))) + 0.0025);   // grain sits in the light, not in the blacks
    outColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
