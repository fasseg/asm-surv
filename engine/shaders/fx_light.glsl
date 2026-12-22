// Surface lighting shared by meshes, terrain, grass and sprites. Fragment and compute.
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(set = 1, binding = 3) uniform texture2DArray shadowMap;
layout(set = 1, binding = 4) uniform samplerShadow shadowSmp;

#include "fx_clouds.glsl"

float shadowTap(vec2 st, uint c, float z) { return textureGrad(sampler2DArrayShadow(shadowMap, shadowSmp), vec4(st, c, z), vec2(0.0), vec2(0.0)); }

// taps on a spiral, turned per pixel, resolved by TAA
float sunShadow(Globals g, vec3 p0, vec3 n, float noise, int taps) {
    if ((g.debug & DEBUG_NO_SHADOWS) != 0) return 1.0;
    const float size = float(textureSize(shadowMap, 0).x);
    for (uint c = 0; c < CASCADES; c++) {
        const float texel = g.cascadeTexel[c];
        const vec3 p = p0 + n * texel * 1.6;
        const vec3 ndc = (g.matrices[1 + c] * vec4(p, 1.0)).xyz;
        const float edge = max(abs(ndc.x), abs(ndc.y));
        if (edge > 1.0 - 6.0 / size || ndc.z < 0.0) continue;
        const vec2 st = ndc.xy * 0.5 + 0.5;
        const float radius = max(1.3, 0.035 / texel) / size;
        float lit = 0.0;
        for (int i = 0; i < taps; i++) {
            const float a = (float(i) + noise) * 2.399963, r = sqrt((float(i) + 0.5) / float(taps)) * radius;
            lit += shadowTap(st + vec2(cos(a), sin(a)) * r, c, ndc.z);
        }
        lit /= float(taps);
        return c == CASCADES - 1 ? mix(lit, 1.0, smoothstep(0.85, 0.98, edge)) : lit;
    }
    return 1.0;
}

struct Surface { vec3 pos, n, geoN, v, albedo, emissive; float roughness, metallic, ao, translucent; };

vec3 brdf(Surface s, vec3 f0, float a2, float k, float nv, vec3 l) {
    const float nl = dot(s.n, l);
    if (nl <= 0.0) return vec3(0.0);
    const vec3 h = normalize(s.v + l);
    const float nh = max(dot(s.n, h), 0.0), vh = max(dot(s.v, h), 0.0);
    const float d = nh * nh * (a2 - 1.0) + 1.0;
    const float spec = a2 / (4.0 * PI * d * d * (nl * (1.0 - k) + k) * (nv * (1.0 - k) + k));
    const float f = 1.0 - vh, f2 = f * f;
    const vec3 fresnel = f0 + (1.0 - f0) * (f2 * f2 * f);
    return ((1.0 - fresnel) * s.albedo * (1.0 - s.metallic) / PI + min(spec, 64.0) * fresnel) * nl;
}

uint clusterAt(vec2 uv, float viewZ) {
    const uint slice = uint(clamp(log2(viewZ / CLUSTER_NEAR) * float(CLUSTERS.z) / log2(CLUSTER_FAR / CLUSTER_NEAR), 0.0, float(CLUSTERS.z) - 1.0));
    const uvec2 tile = min(uvec2(uv * vec2(CLUSTERS.xy)), CLUSTERS.xy - 1);
    return (tile.x + CLUSTERS.x * (tile.y + CLUSTERS.y * slice)) * CLUSTER_STRIDE;
}

vec3 shade(Globals g, Fx fx, Surface s, vec2 uv, float viewZ, float noise) {
    const float nv = max(dot(s.n, s.v), 1e-3);
    const vec3 f0 = mix(vec3(0.04), s.albedo, s.metallic);
    const float a = max(s.roughness * s.roughness, 0.003), a2 = a * a, k = a * 0.5;
    const vec3 diffuse = s.albedo * (1.0 - s.metallic);

    const vec4 r = s.roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    const float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    const vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    const vec3 up = ambientCube(fx, s.n);
    const vec3 rd = reflect(-s.v, s.n);
    // Rough reflections see the average sky, and none of it from below the horizon
    const vec3 rough = ambientCube(fx, rd);
    const vec3 mirror = mix(skyMap(vec3(rd.x, abs(rd.y), rd.z)), rough, clamp(s.roughness * 1.6, 0.0, 1.0));
    const float specAo = clamp(pow(nv + s.ao, exp2(-16.0 * s.roughness - 1.0)) - 1.0 + s.ao, 0.0, 1.0);
    vec3 color = s.emissive + (diffuse * up * s.ao + mirror * (f0 * ab.x + ab.y) * specAo) * fx.env.ambient;

    const float nl = dot(s.n, g.sunDir);
    if (nl > 0.0 || s.translucent > 0.0) {
        float shadow = sunShadow(g, s.pos, s.geoN, noise, 6);
        if (shadow > 0.0) shadow *= cloudShade(fx, s.pos, g.sunDir, g.time);
        if (shadow > 0.0) {
            if (nl > 0.0) color += brdf(s, f0, a2, k, nv, g.sunDir) * fx.env.sunColor * shadow;
            if (s.translucent > 0.0) {
                const float through = pow(max(dot(-s.v, g.sunDir), 0.0), 4.0) * 0.6 + 0.25;
                color += diffuse * fx.env.sunColor * shadow * through * s.translucent * max(0.3 - nl, 0.0) / PI;
            }
        }
    }
    const uint cluster = clusterAt(uv, viewZ);
    const uint count = g.clusters.v[cluster];
    for (uint i = 1; i <= count; i++) {
        const Light l = g.lights.v[g.clusters.v[cluster + i]];
        const vec3 d = l.pos - s.pos;
        const float d2 = dot(d, d), x = d2 / (l.radius * l.radius);
        if (x >= 1.0) continue;
        const float fade = 1.0 - x * x;
        color += brdf(s, f0, a2, k, nv, d * inversesqrt(d2)) * l.color * (fade * fade / (d2 + 0.05));
    }
    return color;
}

// Rain darkens and smooths, snow settles on what faces up. exposed: 0 under a roof
void weatherSurface(Fx fx, inout Surface s, float exposed, float porous) {
    const float wet = fx.env.wetness * exposed * clamp(s.n.y * 1.5 + 0.4, 0.0, 1.0);
    s.albedo *= mix(1.0, 0.55, wet * porous);
    s.roughness = mix(s.roughness, min(s.roughness, 0.18), wet * 0.75);
    const float dust = fx.env.dust * exposed * clamp(s.n.y * 1.3 - 0.2, 0.0, 1.0) * 0.55;
    s.albedo = mix(s.albedo, vec3(0.42, 0.31, 0.2), dust);
    const float noise = vnoise(s.pos.xz * 1.7) * 0.6 + vnoise(s.pos.xz * 7.0) * 0.4;
    const float snow = smoothstep(0.15, 0.45, fx.env.snowCover * exposed * clamp(s.geoN.y * 2.0 - 0.7, 0.0, 1.0) * (0.6 + noise) - 0.1);
    s.albedo = mix(s.albedo, vec3(0.86, 0.89, 0.94), snow);
    s.roughness = mix(s.roughness, 0.72, snow);
    s.metallic *= 1.0 - max(snow, dust);
}

vec2 velocityOf(vec4 now, vec4 before) { return (now.xy / now.w - before.xy / before.w) * 0.5; }

vec4 packNormal(vec3 n, float roughness, float kind) { return vec4(octEncode(n) * 0.5 + 0.5, roughness, kind); }

float aoAt(Fx fx, vec2 uv) { return fx.gfx.ao == 0 ? 1.0 : textureLod(sampler2D(fxTex[FX_AO], samplers[0]), uv, 0.0).r; }
