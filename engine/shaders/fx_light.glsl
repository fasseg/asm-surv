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

struct Surface { vec3 pos, n, geoN, v, albedo, emissive; float roughness, metallic, ao, translucent, skin; };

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

// Skin. Light goes in and comes out again nearby, red the farthest: where light ends the skin stays lit a little
// longer and turns warm, and the fine relief shows in the colour less than in the shine. That has two lobes,
// the sharper one from the oil on it. Facing the light it is as bright as anything else of its colour
vec3 skinBrdf(Surface s, vec3 f0, float a2, float k, float nv, vec3 l) {
    const float nl = dot(s.n, l), smoothNl = dot(s.geoN, l);
    const vec3 facing = mix(vec3(nl), vec3(smoothNl), vec3(0.6, 0.35, 0.15));
    // A narrow, faint rim: on a head, which is round, a wide one covers half the face and turns it orange
    // next to the hands of the same skin
    const vec3 edge = clamp(1.0 - abs(facing - 0.04) * (1.0 / 0.26), 0.0, 1.0);
    const vec3 lit = max(facing, 0.0) + vec3(0.07, 0.024, 0.01) * (edge * edge * s.skin);
    const vec3 h = normalize(s.v + l);
    const float nh = max(dot(s.n, h), 0.0), vh = max(dot(s.v, h), 0.0), front = max(nl, 0.0);
    const float b2 = a2 * 0.1, d = nh * nh * (a2 - 1.0) + 1.0, e = nh * nh * (b2 - 1.0) + 1.0;
    // Dark skin would shine too much with as much oil: its colour gives little light back to compare with
    const float oil = 0.2 * s.skin;
    const float spec = ((1.0 - oil) * a2 / (d * d) + oil * b2 / (e * e)) / (4.0 * PI * (front * (1.0 - k) + k) * (nv * (1.0 - k) + k));
    const float f = 1.0 - vh, f2 = f * f;
    const vec3 fresnel = f0 + (1.0 - f0) * (f2 * f2 * f);
    return (1.0 - fresnel) * s.albedo * lit / PI + min(spec, 64.0) * fresnel * front;
}

uint clusterAt(vec2 uv, float viewZ) {
    const uint slice = uint(clamp(log2(viewZ / CLUSTER_NEAR) * float(CLUSTERS.z) / log2(CLUSTER_FAR / CLUSTER_NEAR), 0.0, float(CLUSTERS.z) - 1.0));
    const uvec2 tile = min(uvec2(uv * vec2(CLUSTERS.xy)), CLUSTERS.xy - 1);
    return (tile.x + CLUSTERS.x * (tile.y + CLUSTERS.y * slice)) * CLUSTER_STRIDE;
}

// Indoor light at a surface: rgb from lamps and sun patches, a the share of the sky's light that gets there.
// Read half a cell out along the normal. A point beyond something that lies between it and its cell's centre
// belongs to the next cell: the foot of a wall is above the floor even where the cell's centre is below.
// Where the cells do not reach the sky's light is everywhere, but in a hollow under the ground: none
vec4 beyondCells(Fx fx, vec3 pos) { return vec4(0.0, 0.0, 0.0, hollowAt(fx, pos) < 0.0 ? 0.0 : 1.0); }
vec4 indoorLight(Fx fx, vec3 pos, vec3 n) {
    if (fx.gfx.indoor == 0) return beyondCells(fx, pos);
    const vec3 size = vec3(GI_SIZE), p = pos / GI_CELL + n * (0.5 / max(max(abs(n.x), abs(n.y)), max(abs(n.z), 1e-4)));
    vec3 cell = floor(p);
    const vec3 edge = min(cell - vec3(fx.giOrigin), vec3(fx.giOrigin) + size - 1.0 - cell);
    const float inside = (min(edge.x, min(edge.y, edge.z)) - 1.0) / 3.0;
    if (inside <= 0.0) return beyondCells(fx, pos);
    #define GI_CELL_AT(c) texelFetch(giCellTex, ivec3((c) - size * floor((c) / size)), 0).r
    uint bits = GI_CELL_AT(cell);
    vec3 off = p - cell - 0.5;
    const uvec3 near = uvec3(bits) >> (uvec3(0, 10, 20) + 5u * uvec3(lessThan(off, vec3(0.0)))) & 15u;
    const vec3 beyond = vec3(greaterThan(abs(off) * 8.0, vec3(findLSB(near)) + 0.5)) * vec3(notEqual(near, uvec3(0)));
    if (beyond != vec3(0.0)) {
        cell += beyond * sign(off);
        bits = GI_CELL_AT(cell);
        off = p - cell - 0.5;
    }
    if ((bits & GI_SOLID) != 0) return vec4(0.0, 0.0, 0.0, 1.0);   // ground too steep for the cells
    // Blend with the cells around, but not through a closed side
    const vec3 open = vec3(equal(uvec3(bits) >> (uvec3(0, 10, 20) + 5u * uvec3(lessThan(off, vec3(0.0)))) & 31u, uvec3(0)));
    const vec4 v = textureLod(sampler3D(giTex, samplers[1]), (cell + 0.5 + off * open) / size, 0.0);
    return inside < 1.0 ? mix(beyondCells(fx, pos), v, inside) : v;
}
// The same in the air, for fog and smoke
vec4 indoorAir(Fx fx, vec3 pos) {
    if (fx.gfx.indoor == 0) return beyondCells(fx, pos);
    const vec3 p = pos / GI_CELL, edge = min(p - vec3(fx.giOrigin), vec3(fx.giOrigin + GI_SIZE) - p);
    const float inside = (min(edge.x, min(edge.y, edge.z)) - 1.5) / 3.0;
    if (inside <= 0.0) return beyondCells(fx, pos);
    const vec4 v = textureLod(sampler3D(giTex, samplers[1]), p / vec3(GI_SIZE), 0.0);
    return inside < 1.0 ? mix(beyondCells(fx, pos), v, inside) : v;
}

// The sky's light from all sides as a room has it. What gets in through cracks and off the walls loses the
// colour of the weather outside: a dust storm does not turn a closed room orange
vec3 roomSky(Fx fx, float open) {
    const vec3 around = vec3(fx.state.v[ST_AMBIENT_MEAN], fx.state.v[ST_AMBIENT_MEAN + 1], fx.state.v[ST_AMBIENT_MEAN + 2]);
    return mix(vec3(dot(around, vec3(0.2126, 0.7152, 0.0722))), around, 0.15 + 0.85 * open);
}

// How much of the weather settles at a place: nothing under a roof. Dust and snow lay on the floor of a closed room
float underSky(Fx fx, vec3 pos, vec3 n) {
    if (fx.env.dust + fx.env.snowCover + fx.env.wetness <= 0.0) return 1.0;
    return smoothstep(0.35, 0.8, indoorAir(fx, pos + n * 0.3).a);
}

vec3 shade(Globals g, Fx fx, Surface s, vec2 uv, float viewZ, float noise) {
    const float nv = max(dot(s.n, s.v), 1e-3);
    const vec3 f0 = mix(vec3(0.04), s.albedo, s.metallic);
    const float a = max(s.roughness * s.roughness, 0.003), a2 = a * a, k = a * 0.5;
    const vec3 diffuse = s.albedo * (1.0 - s.metallic);

    const vec4 r = s.roughness * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    const float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    const vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    // Indoors the sky's light comes through openings, from no side in particular
    const vec4 indoor = indoorLight(fx, s.pos, s.geoN);
    const float sky = indoor.a * fx.env.ambient;
    const vec3 around = roomSky(fx, indoor.a);
    const vec3 up = mix(around, ambientCube(fx, s.n), indoor.a) * sky + indoor.rgb;
    if (fx.gfx.debugView == 8) return vec3(indoor.a) * 0.5 + indoor.rgb;
    const vec3 rd = reflect(-s.v, s.n);
    // Reflections see the sky, the clouds and the lit ground, blurred as the surface is rough
    const vec3 seen = envMap(rd, s.roughness);
    const vec3 mirror = (mix(around * (dot(seen, vec3(0.2126, 0.7152, 0.0722)) / max(dot(around, vec3(0.2126, 0.7152, 0.0722)), 1e-4)), seen, indoor.a) + fx.env.flash * vec3(0.6, 0.7, 1.0)) * sky + indoor.rgb;
    const float specAo = clamp(pow(nv + s.ao, exp2(-16.0 * s.roughness - 1.0)) - 1.0 + s.ao, 0.0, 1.0);
    // Baked occlusion is from the sky: light that is already inside loses less to it
    const float ao = max(s.ao, 0.3 - 0.3 * indoor.a);
    // Where little of the sky gets to, skin is lit from within: a little, a face under hair has no open sky
    // anywhere and must not turn redder than the hands.
    // And it has its form in shade from where the sky is: what faces down gets less of it
    const vec3 skinAo = (ao + s.skin * ao * (1.0 - ao) * vec3(0.2, 0.05, 0.0)) * (1.0 + s.skin * indoor.a * (0.22 * s.n.y - 0.06));
    vec3 color = s.emissive + diffuse * up * skinAo + mirror * (f0 * ab.x + ab.y) * specAo;

    const float nl = dot(s.n, g.sunDir);
    if (nl > (s.skin > 0.0 ? -0.25 : 0.0) || s.translucent > 0.0) {
        float shadow = sunShadow(g, s.pos, s.geoN, noise, 6);
        if (shadow > 0.0) shadow *= cloudShade(fx, s.pos, g.sunDir, g.time) * hollowSun(fx, s.pos + s.geoN * 0.03, g.sunDir);
        if (shadow > 0.0) {
            // The rim of a shadow on skin is red, too
            if (s.skin > 0.0) color += skinBrdf(s, f0, a2, k, nv, g.sunDir) * fx.env.sunColor * (shadow * mix(vec3(1.0), vec3(shadow), vec3(0.0, 0.14, 0.24) * s.skin));
            else if (nl > 0.0) color += brdf(s, f0, a2, k, nv, g.sunDir) * fx.env.sunColor * shadow;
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
        const vec3 to = d * inversesqrt(d2);
        color += (s.skin > 0.0 ? skinBrdf(s, f0, a2, k, nv, to) : brdf(s, f0, a2, k, nv, to)) * l.color * (fade * fade / (d2 + 0.05));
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
