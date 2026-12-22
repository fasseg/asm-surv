#version 460
#include "common.glsl"
layout(push_constant, scalar) uniform Push { Globals g; } pc;
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];

layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in uint material;
layout(location = 0) out vec4 outColor;

vec4 tex(uint i) { return texture(sampler2D(textures[nonuniformEXT(i)], smp), uv); }

void main() {
    const Material m = pc.g.materials.v[material];
    vec4 base = m.baseColor;
    if (m.baseTex != NO_TEXTURE) base *= tex(m.baseTex);
    if (base.a < m.alphaCutoff) discard;

    vec3 n = normalize(normal);
    if (m.normalTex != NO_TEXTURE) {
        vec3 s;
        s.xy = (tex(m.normalTex).rg * 2.0 - 1.0) * m.normalScale;
        s.z = sqrt(max(1.0 - dot(s.xy, s.xy), 0.0));
        const vec3 t = normalize(tangent.xyz - n * dot(n, tangent.xyz));
        n = normalize(t * s.x + cross(n, t) * tangent.w * s.y + n * s.z);
    }
    if (!gl_FrontFacing) n = -n;

    vec3 emissive = m.emissive;
    if (m.emissiveTex != NO_TEXTURE) emissive *= tex(m.emissiveTex).rgb;
    const vec3 ambient = mix(vec3(0.10, 0.09, 0.08), vec3(0.25, 0.30, 0.40), n.y * 0.5 + 0.5);
    const float sun = max(dot(n, pc.g.sunDir), 0.0);
    outColor = vec4(base.rgb * (ambient + sun * vec3(1.0, 0.93, 0.82)) + emissive, 1.0);
}
