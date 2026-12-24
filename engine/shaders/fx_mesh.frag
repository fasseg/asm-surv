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
layout(location = 8) in vec3 paint;     // occlusion, dirt, edge wear
layout(location = 9) in vec3 localPos;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;
layout(location = 2) out vec4 outNormal;
layout(early_fragment_tests) in;

vec4 tex(Fx fx, uint i) { return texture(sampler2D(textures[nonuniformEXT(i)], samplers[1 + fx.gfx.anisotropy]), uv, fx.gfx.mipBias); }

vec3 rgb444(uint bits) {
    const vec3 c = vec3(bits & 15u, bits >> 4 & 15u, bits >> 8 & 15u) / 15.0;
    return c * c;
}

// Dirt and worn edges from the vertex paint, broken up by the noise texture. Without ambient occlusion
// (the cheapest setting) the paint is taken as it is.
void paintSurface(Fx fx, uint flags, inout Surface s) {
    float worn = smoothstep(0.42, 0.62, paint.z), dirt = paint.y * 0.7, fineR = 0.5, fineB = 0.5;
    if (fx.gfx.ao != 0) {
        const vec3 n = abs(cross(dFdx(localPos), dFdy(localPos)));
        const bool flat_ = n.y > max(n.x, n.z);
        const vec2 p = flat_ ? localPos.xz : n.x > n.z ? localPos.zy : localPos.xy;
        #define NOISE_TEX(q) texture(sampler2D(textures[fx.noiseTex], samplers[1]), q, fx.gfx.mipBias)
        const vec3 broad = NOISE_TEX(p * 0.21).rgb, fine = NOISE_TEX(p * 1.9).rgb;
        const float streak = flat_ ? broad.r : NOISE_TEX(p * vec2(1.1, 0.06)).r;    // water runs down walls
        const float chip = fine.r * 0.65 + broad.b * 0.35;
        worn = smoothstep(chip - 0.09, chip + 0.09, paint.z * 1.15) * min(paint.z * 6.0, 1.0);
        const float patch_ = broad.r * 0.25 + streak * 0.5 + fine.r * 0.25;
        dirt = smoothstep(patch_ - 0.38, patch_ + 0.38, paint.y) * min(paint.y * 5.0, 1.0) * 0.85;
        fineR = fine.r; fineB = fine.b;
    }
    s.albedo = mix(s.albedo, rgb444(flags >> 8) * (0.7 + 0.6 * fineB), worn);
    s.metallic = mix(s.metallic, float(flags >> 7 & 1u), worn);
    s.roughness = mix(s.roughness, (flags & 128u) != 0 ? 0.42 : 0.9, worn);
    s.albedo = mix(s.albedo, rgb444(flags >> 20) * (0.55 + 0.9 * fineR), dirt);
    s.metallic *= 1.0 - dirt;
    s.roughness = mix(s.roughness, 0.95, dirt);
    s.ao *= 1.0 - paint.x;
}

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
        if ((m.flags & 32u) != 0) s.ao = mr.r;
    }
    s.emissive = m.emissive;
    if (m.emissiveTex != NO_TEXTURE) s.emissive *= tex(fx, m.emissiveTex).rgb;
    s.emissive *= smoothstep(0.35, 0.5, unpackUnorm4x8(tint).g);      // a dark tint also puts the light out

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
    if ((m.flags & 64u) != 0 && fx.noiseTex != NO_TEXTURE) paintSurface(fx, m.flags, s);
    s.translucent = (m.flags & 2u) != 0 ? 1.0 : 0.0;
    // Bit 8 is one of the paint's colours if there is paint. Dark skin lets less light through
    s.skin = (m.flags & 0x140u) == 0x100u ? clamp(s.albedo.g * 3.0, 0.25, 1.0) : 0.0;
    if ((m.flags & 8u) != 0) {
        const float shade = floor(uv.x) / 7.0;
        s.ao = 0.3 + 0.7 * shade;
        s.albedo *= 0.55 + 0.45 * shade;
        s.translucent = shade;
    }
    float exposed = float(tint >> 31);
    if (exposed > 0.0) exposed *= underSky(fx, s.pos, s.geoN);
    if (exposed > 0.0) {
        // Far pictures are upright quads: snow lies on them by the normal in the picture
        const vec3 face = s.geoN;
        if ((m.flags & 16u) != 0) s.geoN = normalize(s.n + vec3(0.0, 1.0, 0.0));
        weatherSurface(fx, s, exposed, 1.0 - s.metallic);
        s.geoN = face;
    }
    // Highlights: bits 24..30 add a glow in the tint colour. 1 to 16 is no glow but going out: embers and
    // lamps, 1 gone cold.
    // The glow is as bright on the screen in a dark room as in the sun: it follows the exposure, from the
    // usual one by day
    const uint glow = tint >> 24 & 127u;
    if (glow != 0u && glow <= 16u) {
        const float left = float(glow - 1u) / 15.0;
        if (dot(s.emissive, vec3(1.0)) > 1e-4) s.albedo = mix(vec3(0.022, 0.02, 0.019), s.albedo, left);
        s.emissive *= left * left * vec3(1.0, left, left);                // redder on the way
    } else if (glow != 0u) s.emissive += unpackUnorm4x8(tint).rgb * (float(glow) / 127.0) * 2.0 * (1.0 / clamp(fx.state.v[ST_EXPOSURE], 0.04, 22.0));

    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao *= aoAt(fx, screen);
    outColor = vec4(shade(g, fx, s, screen, 1.0 / gl_FragCoord.w, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, s.roughness, 0.0);
}
