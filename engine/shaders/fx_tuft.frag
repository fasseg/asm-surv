#version 460
#include "fx.glsl"
#include "fx_light.glsl"
layout(location = 0) in vec3 uvUp;
layout(location = 1) in vec3 worldPos;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec3 tangent;
layout(location = 4) flat in vec2 look;
layout(location = 5) flat in uint ground;
layout(location = 6) in vec4 clipNow;
layout(location = 7) in vec4 clipBefore;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;
layout(location = 2) out vec4 outNormal;
layout(early_fragment_tests) in;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    #define TAP(t) texture(sampler2D(textures[nonuniformEXT(t)], samplers[1]), uvUp.xy, fx.gfx.mipBias)
    vec3 q = vec3(TAP(fx.grassNormalTex).rg * 2.0 - 1.0, 0.0);
    const vec3 n = normal * (gl_FrontFacing ? 1.0 : -1.0);
    Surface s;
    s.pos = worldPos;
    // Mostly up, so a meadow is lit like the ground it stands on
    s.geoN = vec3(0.0, 1.0, 0.0);
    s.n = normalize(vec3(0.0, 1.0, 0.0) + n * 0.3 + tangent * q.x * 0.6);
    s.v = normalize(g.camPos - worldPos);
    s.albedo = TAP(fx.grassTex).rgb * look.y;
    const Ground gr = fx.ground[ground];
    if (gr.base != NO_TEXTURE) {
        const vec3 soil = textureLod(sampler2D(textures[nonuniformEXT(gr.base)], samplers[1]), worldPos.xz / gr.tile, 7.0).rgb;
        s.albedo = mix(soil * 0.8, s.albedo, smoothstep(-0.25, 0.45, uvUp.z) * (0.7 + 0.3 * look.x));
    }
    s.emissive = vec3(0.0);
    s.roughness = 0.85;
    s.metallic = 0.0;
    s.translucent = 0.8 * uvUp.z;
    s.skin = 0.0;
    weatherSurface(fx, s, 0.22 + 0.4 * uvUp.z + 0.8 * smoothstep(0.35, 0.05, uvUp.z), 0.6);   // buried feet, stalks show
    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao = mix(aoAt(fx, screen), 1.0, 0.3) * mix(0.45, 1.0, smoothstep(0.0, 0.6, uvUp.z));
    outColor = vec4(shade(g, fx, s, screen, 1.0 / gl_FragCoord.w, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, 1.0, 0.0);
}
