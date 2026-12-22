#version 460
#include "common.glsl"
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(set = 1, binding = 0) uniform texture2D depthImage;
layout(set = 1, binding = 3) uniform texture2DArray shadowMap;
layout(set = 1, binding = 4) uniform samplerShadow shadowSmp;

layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in uint material;
layout(location = 0) out vec4 outColor;

// Alpha masking already happened in the depth pass
layout(early_fragment_tests) in;

vec4 tex(uint i) { return texture(sampler2D(textures[nonuniformEXT(i)], smp), uv); }

float sunShadow(vec3 n) {
    if ((pc.g.debug & DEBUG_NO_SHADOWS) != 0) return 1.0;
    for (uint c = 0; c < CASCADES; c++) {
        const float texel = pc.g.cascadeTexel[c];
        const vec3 p = worldPos + n * texel * 1.5;
        const vec3 ndc = (pc.g.matrices[1 + c] * vec4(p, 1.0)).xyz;
        if (max(abs(ndc.x), abs(ndc.y)) > 1.0 - 4.0 / SHADOW_SIZE || ndc.z < 0.0) continue;
        const vec2 st = ndc.xy * 0.5 + 0.5;
        const float o = 0.75 / SHADOW_SIZE;
        float lit = 0.0;
        lit += texture(sampler2DArrayShadow(shadowMap, shadowSmp), vec4(st + vec2(-o, -o), c, ndc.z));
        lit += texture(sampler2DArrayShadow(shadowMap, shadowSmp), vec4(st + vec2(o, -o), c, ndc.z));
        lit += texture(sampler2DArrayShadow(shadowMap, shadowSmp), vec4(st + vec2(-o, o), c, ndc.z));
        lit += texture(sampler2DArrayShadow(shadowMap, shadowSmp), vec4(st + vec2(o, o), c, ndc.z));
        return lit * 0.25;
    }
    return 1.0;
}

struct Surface { vec3 n, v, diffuse, f0; float a2, k, nv; };

// GGX with a Schlick-Smith visibility term. Includes n.l.
vec3 brdf(Surface s, vec3 l) {
    const float nl = dot(s.n, l);
    if (nl <= 0.0) return vec3(0.0);
    const vec3 h = normalize(s.v + l);
    const float nh = max(dot(s.n, h), 0.0), vh = max(dot(s.v, h), 0.0);
    const float d = nh * nh * (s.a2 - 1.0) + 1.0;
    const float spec = s.a2 / (4.0 * 3.14159265 * d * d * (nl * (1.0 - s.k) + s.k) * (s.nv * (1.0 - s.k) + s.k));
    const float f = 1.0 - vh, f2 = f * f;
    const vec3 fresnel = s.f0 + (1.0 - s.f0) * (f2 * f2 * f);
    return ((1.0 - fresnel) * s.diffuse * 0.31830989 + spec * fresnel) * nl;
}

void main() {
    Globals g = pc.g;
    const Material m = g.materials.v[material];
    vec3 base = m.baseColor.rgb;
    if (m.baseTex != NO_TEXTURE) base *= tex(m.baseTex).rgb;
    float roughness = m.roughness, metallic = m.metallic;
    if (m.mrTex != NO_TEXTURE) {
        const vec2 mr = tex(m.mrTex).gb;
        roughness *= mr.x;
        metallic *= mr.y;
    }
    vec3 emissive = m.emissive;
    if (m.emissiveTex != NO_TEXTURE) emissive *= tex(m.emissiveTex).rgb;

    const float side = gl_FrontFacing ? 1.0 : -1.0;
    const vec3 geometric = normalize(normal) * side;
    vec3 n = normalize(normal);
    if (m.normalTex != NO_TEXTURE) {
        vec3 s;
        s.xy = (tex(m.normalTex).rg * 2.0 - 1.0) * m.normalScale;
        s.z = sqrt(max(1.0 - dot(s.xy, s.xy), 0.0));
        const vec3 t = normalize(tangent.xyz - n * dot(n, tangent.xyz));
        n = normalize(t * s.x + cross(n, t) * tangent.w * s.y + n * s.z);
    }
    n *= side;

    Surface s;
    s.n = n;
    s.v = normalize(g.camPos - worldPos);
    s.nv = max(dot(n, s.v), 1e-3);
    s.diffuse = base * (1.0 - metallic);
    s.f0 = mix(vec3(0.04), base, metallic);
    const float a = max(roughness * roughness, 0.002);
    s.a2 = a * a;
    s.k = a * 0.5;

    // Sky as ambient: diffuse from the normal, specular from the reflection (Karis 2014 fit)
    const vec3 up = mix(skyColor(vec3(0, -1, 0)), skyColor(vec3(0, 0.4, 0)), n.y * 0.5 + 0.5);
    const vec4 r = roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    const float a004 = min(r.x * r.x, exp2(-9.28 * s.nv)) * r.x + r.y;
    const vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 color = emissive + 0.6 * (s.diffuse * up + mix(skyColor(reflect(-s.v, n)), up, roughness) * (s.f0 * ab.x + ab.y));

    if (dot(n, g.sunDir) > 0.0) color += brdf(s, g.sunDir) * SUN_COLOR * sunShadow(geometric);

    const float viewZ = 1.0 / gl_FragCoord.w;
    const uint slice = uint(clamp(log2(viewZ / CLUSTER_NEAR) * float(CLUSTERS.z) / log2(CLUSTER_FAR / CLUSTER_NEAR), 0.0, float(CLUSTERS.z) - 1.0));
    const uvec2 tile = min(uvec2(gl_FragCoord.xy / vec2(textureSize(depthImage, 0)) * vec2(CLUSTERS.xy)), CLUSTERS.xy - 1);
    const uint cluster = (tile.x + CLUSTERS.x * (tile.y + CLUSTERS.y * slice)) * CLUSTER_STRIDE;
    const uint count = g.clusters.v[cluster];
    for (uint i = 1; i <= count; i++) {
        const Light l = g.lights.v[g.clusters.v[cluster + i]];
        const vec3 d = l.pos - worldPos;
        const float d2 = dot(d, d);
        const float x = d2 / (l.radius * l.radius);
        if (x >= 1.0) continue;
        const float fade = 1.0 - x * x;
        color += brdf(s, d * inversesqrt(d2)) * l.color * (fade * fade / (d2 + 0.01));
    }
    outColor = vec4(color, 1.0);
}
