#version 460
#include "fx.glsl"
#include "fx_light.glsl"
layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in uint material;
layout(location = 5) flat in uint tint;
layout(location = 6) in vec4 clipNow;
layout(location = 7) in vec4 clipBefore;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;
layout(location = 2) out vec4 outNormal;
layout(early_fragment_tests) in;

vec4 tex(Fx fx, uint i) { return texture(sampler2D(textures[nonuniformEXT(i)], samplers[1 + fx.gfx.anisotropy]), uv, fx.gfx.mipBias); }

void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const Material m = g.materials.v[material];
    Surface s;
    s.pos = worldPos;
    s.albedo = m.baseColor.rgb;
    if (m.baseTex != NO_TEXTURE) s.albedo *= tex(fx, m.baseTex).rgb;
    s.albedo *= unpackUnorm4x8(tint).rgb;
    s.roughness = m.roughness;
    s.metallic = m.metallic;
    s.ao = 1.0;
    if (m.mrTex != NO_TEXTURE) {
        const vec4 mr = tex(fx, m.mrTex);
        s.roughness *= mr.g;
        s.metallic *= mr.b;
    }
    s.emissive = m.emissive;
    if (m.emissiveTex != NO_TEXTURE) s.emissive *= tex(fx, m.emissiveTex).rgb;

    // Leaf cards bend their normals around the crown, whichever side is seen
    const bool card = (m.flags & 24u) != 0;
    const float side = gl_FrontFacing || card ? 1.0 : -1.0;
    s.geoN = normalize(normal) * side;
    vec3 n = normalize(normal);
    if (m.normalTex != NO_TEXTURE) {
        vec3 q;
        q.xy = (tex(fx, m.normalTex).rg * 2.0 - 1.0) * m.normalScale;
        q.z = sqrt(max(1.0 - dot(q.xy, q.xy), 0.0));
        const vec3 t = normalize(tangent.xyz - n * dot(n, tangent.xyz));
        n = normalize(t * q.x + cross(n, t) * tangent.w * q.y + n * q.z);
    }
    s.n = n * side;
    s.v = normalize(g.camPos - worldPos);
    s.translucent = (m.flags & 2u) != 0 ? 1.0 : 0.0;
    if ((m.flags & 8u) != 0) {
        const float shade = floor(uv.x) / 7.0;
        s.ao = 0.3 + 0.7 * shade;
        s.albedo *= 0.55 + 0.45 * shade;
        s.translucent = shade;
    }
    const float exposed = float(tint >> 31);
    if (exposed > 0.0) {
        // Far pictures are upright quads: snow lies on them by the normal in the picture
        const vec3 face = s.geoN;
        if ((m.flags & 16u) != 0) s.geoN = normalize(s.n + vec3(0.0, 1.0, 0.0));
        weatherSurface(fx, s, exposed, 1.0 - s.metallic);
        s.geoN = face;
    }
    // Highlights: bits 24..30 add a glow in the tint colour
    s.emissive += unpackUnorm4x8(tint).rgb * (float(tint >> 24 & 127u) / 127.0) * 2.0;

    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao *= aoAt(fx, screen);
    outColor = vec4(shade(g, fx, s, screen, 1.0 / gl_FragCoord.w, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, s.roughness, 0.0);
}
