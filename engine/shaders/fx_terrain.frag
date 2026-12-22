#version 460
#include "fx.glsl"
#include "fx_light.glsl"
#include "fx_cover.glsl"
layout(location = 0) in vec3 worldPos;
layout(location = 1) in vec4 clipNow;
layout(location = 2) in vec4 clipBefore;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outVelocity;
layout(location = 2) out vec4 outNormal;
layout(early_fragment_tests) in;

vec3 smoothNormal(Fx fx, vec2 xz) {
    const float e = fx.terrainStep;
    return normalize(vec3(terrainHeight(fx, xz - vec2(e, 0)) - terrainHeight(fx, xz + vec2(e, 0)), 2.0 * e,
                          terrainHeight(fx, xz - vec2(0, e)) - terrainHeight(fx, xz + vec2(0, e))));
}

struct Layer { vec3 albedo; vec2 normal; vec2 mr; };

Layer layerAt(Fx fx, uint i, vec2 uv, vec2 dx, vec2 dy, float far) {
    const Ground gr = fx.ground[i];
    Layer l = Layer(vec3(0.3), vec2(0.0), vec2(0.9, 0.0));
    if (gr.base == NO_TEXTURE) return l;
    const float bias = exp2(fx.gfx.mipBias), k = 1.0 / gr.tile;
    #define TAP(t, s) textureGrad(sampler2D(textures[nonuniformEXT(t)], samplers[1 + fx.gfx.anisotropy]), uv * (s), dx * (s) * bias, dy * (s) * bias)
    l.albedo = TAP(gr.base, k).rgb;
    // A second, larger scale hides the repetition far away
    if (far > 0.0) l.albedo = mix(l.albedo, TAP(gr.base, k * 0.13).rgb, far * 0.6);
    if (gr.normal != NO_TEXTURE) l.normal = TAP(gr.normal, k).rg * 2.0 - 1.0;
    if (gr.mr != NO_TEXTURE) l.mr = TAP(gr.mr, k).gb;
    return l;
}

void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    // Coarse far triangles can show a crest whose fine normal belongs to the slope behind it: use the triangle's own there
    const vec3 fine = smoothNormal(fx, worldPos.xz), flat_ = normalize(cross(dFdx(worldPos), dFdy(worldPos)));
    const vec3 n0 = normalize(mix(flat_.y < 0.0 ? -flat_ : flat_, fine, smoothstep(-0.02, 0.12, dot(fine, normalize(g.camPos - worldPos)))));
    const float viewZ = 1.0 / gl_FragCoord.w;

    // Bilinear layer weights, the borders roughened by noise
    float weights[8] = float[](0, 0, 0, 0, 0, 0, 0, 0);
    const float n = float(fx.terrainN - 1);
    const vec2 wobble = vec2(vnoise(worldPos.xz * 0.9), vnoise(worldPos.zx * 0.9 + 31.0)) - 0.5;
    const vec2 p = clamp(worldPos.xz / fx.terrainStep + n * 0.5 + wobble * 1.2, vec2(0.0), vec2(n - 0.001));
    const uvec2 c = uvec2(p);
    const vec2 f = fract(p);
    const float corner[4] = float[]((1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y);
    for (uint i = 0; i < 4; i++) {
        const uint w = fx.splat.v[(c.y + (i >> 1)) * fx.terrainN + c.x + (i & 1u)];
        for (uint l = 0; l < 8; l++) weights[l] += corner[i] * float(w >> (l * 4) & 15u);
    }
    // Keep the three heaviest
    uint best[3] = uint[](0, 0, 0);
    float bw[3] = float[](0.0, 0.0, 0.0);
    for (uint l = 0; l < 8; l++) {
        if (weights[l] > bw[0]) { bw[2] = bw[1]; best[2] = best[1]; bw[1] = bw[0]; best[1] = best[0]; bw[0] = weights[l]; best[0] = l; }
        else if (weights[l] > bw[1]) { bw[2] = bw[1]; best[2] = best[1]; bw[1] = weights[l]; best[1] = l; }
        else if (weights[l] > bw[2]) { bw[2] = weights[l]; best[2] = l; }
    }
    // Steep ground is projected from the side
    const vec3 an = abs(n0);
    const bool sideways = an.y < 0.72;
    const bool alongX = an.x > an.z;
    const vec2 uv = sideways ? (alongX ? worldPos.zy : worldPos.xy) : worldPos.xz;
    const vec3 px = dFdx(worldPos), py = dFdy(worldPos);
    const vec2 dx = sideways ? (alongX ? px.zy : px.xy) : px.xz, dy = sideways ? (alongX ? py.zy : py.xy) : py.xz;
    const float far = smoothstep(15.0, 90.0, viewZ);
    vec3 albedo = vec3(0.0);
    vec2 bump = vec2(0.0), mr = vec2(0.0);
    float total = 0.0;
    for (uint i = 0; i < 3; i++) {
        if (bw[i] < 0.4) continue;
        const Layer l = layerAt(fx, best[i], uv, dx, dy, far);
        // Bright texels stand proud, so blends follow the texture
        const float w = pow(bw[i], 1.6) * (0.25 + dot(l.albedo, vec3(0.33)) * 2.0);
        albedo += l.albedo * w;
        bump += l.normal * w;
        mr += l.mr * w;
        total += w;
    }
    albedo /= max(total, 1e-4);
    bump /= max(total, 1e-4);
    mr /= max(total, 1e-4);
    // Broad patches of lighter and darker, warmer and cooler ground, and small ones that fade out close by
    const float broad = fbm(uv * 0.013, 4), patchy = fbm(uv.yx * 0.11 + 5.0, 3);
    albedo *= (0.62 + 0.76 * broad) * (0.82 + 0.36 * patchy);
    albedo *= mix(vec3(1.06, 1.0, 0.92), vec3(0.95, 1.01, 1.05), smoothstep(0.3, 0.65, patchy));
    // Rock shows through where it is steep, whatever the layers say
    const float steep = smoothstep(0.80, 0.66, n0.y + (patchy - 0.45) * 0.16) * (1.0 - clamp(weights[4] / 15.0 + weights[5] / 15.0, 0.0, 1.0));
    // Cliffs are layered: beds of different thickness and shade, slightly folded
    const float wall = smoothstep(0.8, 0.6, n0.y);
    if (wall > 0.0) {
        const float bed = worldPos.y + fbm(worldPos.xz * 0.02, 2) * 9.0;
        const float bands = vnoise(vec2(bed * 0.28, 3.0)) * 0.55 + vnoise(vec2(bed * 1.1, 9.0 + patchy)) * 0.45;
        albedo *= mix(vec3(1.0), mix(vec3(0.6, 0.56, 0.54), vec3(1.28, 1.2, 1.1), smoothstep(0.2, 0.8, bands)), wall);
    }
    if (steep > 0.02) {
        const Layer rock = layerAt(fx, 4u, uv, dx, dy, far);
        albedo = mix(albedo, rock.albedo * (0.7 + 0.6 * broad), steep);
        bump = mix(bump, rock.normal, steep);
        mr = mix(mr, rock.mr, steep);
    }
    // What grows here: between the tufts it only stains the ground, beyond them it stands for them
    float clump;
    const vec4 part = clamp(vec4(weights[2], weights[3], weights[6], weights[0]) / 15.0, 0.0, 1.0);
    const float cover = grassCover(worldPos.xz, part.x, part.y, part.z, part.w, clump) * (1.0 - steep) * smoothstep(0.05, 0.5, worldPos.y - fx.env.waterLevel);
    const float lush = lushness(fx, worldPos, part.y, part.w);
    const float beyond = smoothstep(0.35, 1.0, viewZ / max(fx.gfx.grassDistance, 1.0));
    const float blades = vnoise(worldPos.xz * vec2(9.0, 7.0)) * 0.5 + vnoise(worldPos.xz * 2.7) * 0.5;
    const vec3 canopy = mix(vec3(0.15, 0.127, 0.075), vec3(0.062, 0.07, 0.032), lush) * mix(0.8 + 0.4 * patchy, 0.5 + blades, smoothstep(250.0, 60.0, viewZ));
    albedo = mix(albedo, canopy, cover * mix(0.35, 0.85, beyond));
    bump *= 1.0 - 0.6 * cover * beyond;

    Surface s;
    s.pos = worldPos;
    s.geoN = n0;
    const vec3 t = normalize(sideways ? (alongX ? vec3(0, 0, 1) : vec3(1, 0, 0)) : vec3(1, 0, 0));
    const vec3 tt = normalize(t - n0 * dot(t, n0)), bt = cross(n0, tt) * (sideways ? 1.0 : -1.0);
    s.n = normalize(n0 + (tt * bump.x + bt * bump.y) * mix(1.0, 0.4, far));
    s.v = normalize(g.camPos - worldPos);
    s.albedo = albedo;
    s.roughness = clamp(mr.x, 0.3, 1.0);
    s.metallic = 0.0;
    s.emissive = vec3(0.0);
    s.translucent = 0.0;
    s.ao = 1.0;
    // Wet band along the shore, puddles in the rain
    const float shore = 1.0 - smoothstep(0.1, 0.9, worldPos.y - fx.env.waterLevel);
    s.albedo *= 1.0 - 0.45 * shore;
    s.roughness = mix(s.roughness, 0.3, shore * 0.8);
    const float puddle = smoothstep(0.62, 0.7, fbm(worldPos.xz * 0.22, 3) + fx.env.wetness * 0.12 - 0.06) * fx.env.wetness * smoothstep(0.96, 0.995, n0.y);
    weatherSurface(fx, s, 1.0, 1.0);
    s.n = normalize(mix(s.n, vec3(0, 1, 0), puddle * 0.95));
    s.roughness = mix(s.roughness, 0.05, puddle);
    s.albedo *= 1.0 - 0.4 * puddle;

    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao = aoAt(fx, screen);
    outColor = vec4(shade(g, fx, s, screen, viewZ, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, s.roughness, 0.0);
}
