#version 460
#include "fx.glsl"
#include "fx_light.glsl"
layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 color;
layout(location = 3) in vec4 clipNow;
layout(location = 4) in vec4 clipBefore;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;
layout(location = 2) out vec4 outNormal;
layout(early_fragment_tests) in;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    Surface s;
    s.pos = worldPos;
    s.n = s.geoN = normalize(normal);
    s.v = normalize(g.camPos - worldPos);
    s.albedo = color;
    s.emissive = vec3(0.0);
    s.roughness = 0.85;
    s.metallic = 0.0;
    s.translucent = 1.0;
    s.skin = 0.0;
    weatherSurface(fx, s, 1.0, 0.6);
    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao = mix(aoAt(fx, screen), 1.0, 0.4);
    outColor = vec4(shade(g, fx, s, screen, 1.0 / gl_FragCoord.w, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, 1.0, 0.0);
}
