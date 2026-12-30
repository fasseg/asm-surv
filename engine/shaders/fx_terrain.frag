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

// Walls of rock. All that varies is read from mipmapped textures, so nothing flickers however far away.
const uint ROCK = 4u, STRATA = 8u, SCREE = 9u;
struct Rock { vec3 albedo, n; float roughness, ao; };

vec4 rockTap(Fx fx, uint t, vec2 uv, vec2 dx, vec2 dy) { return textureGrad(sampler2D(textures[nonuniformEXT(t)], samplers[1 + fx.gfx.anisotropy]), uv, dx, dy); }
float noiseTap(Fx fx, vec2 uv, vec2 dx, vec2 dy) { return fx.noiseTex == NO_TEXTURE ? 0.5 : textureGrad(sampler2D(textures[nonuniformEXT(fx.noiseTex)], samplers[1]), uv, dx, dy).r; }

// The scan on one of the two upright planes, at two scales that each only add their contrast. It is shifted from
// patch to patch, so no block is seen twice in a row.
void rockPlane(Fx fx, Ground gr, bool alongX, vec3 p, vec3 dx, vec3 dy, float w, vec3 mean, float soft, inout vec3 tone, inout vec3 slope, inout vec2 mr) {
    const vec2 uv = vec2(alongX ? p.z : p.x, -p.y) / gr.tile, ux = vec2(alongX ? dx.z : dx.x, -dx.y) / gr.tile, uy = vec2(alongX ? dy.z : dy.x, -dy.y) / gr.tile;
    const mat2 turn = mat2(0.985, 0.174, -0.174, 0.985) * 0.19;
    const float bias = exp2(fx.gfx.mipBias);
    const float patch_ = noiseTap(fx, uv * vec2(0.031, 0.045), ux * 0.045, uy * 0.045) * 11.0, k = floor(patch_), t = smoothstep(0.35, 0.65, patch_ - k);
    const vec2 a = uv + vec2(hashf(uint(k) + 3u), hashf(uint(k) + 71u)), b = uv + vec2(hashf(uint(k) + 4u), hashf(uint(k) + 72u));
    vec3 near_ = vec3(0.0), hit = vec3(0.0);
    if (t < 0.99) {
        near_ += (1.0 - t) * rockTap(fx, gr.base, a, ux * bias, uy * bias).rgb;
        hit += (1.0 - t) * rockTap(fx, gr.normal, a, ux * bias, uy * bias).rgb;
        if (gr.mr != NO_TEXTURE) mr += w * (1.0 - t) * rockTap(fx, gr.mr, a, ux, uy).rg;
    }
    if (t > 0.01) {
        near_ += t * rockTap(fx, gr.base, b, ux * bias, uy * bias).rgb;
        hit += t * rockTap(fx, gr.normal, b, ux * bias, uy * bias).rgb;
        if (gr.mr != NO_TEXTURE) mr += w * t * rockTap(fx, gr.mr, b, ux, uy).rg;
    }
    const vec3 mid = rockTap(fx, gr.base, turn * uv + 0.37, turn * ux, turn * uy).rgb;
    const vec2 bump = hit.rg * 2.0 - 1.0 + (rockTap(fx, gr.normal, turn * uv + 0.37, turn * ux, turn * uy).rg * 2.0 - 1.0) * 1.2;
    tone += w * pow(max(near_ / mean, 1e-3), vec3(mix(0.9, 0.45, soft))) * pow(max(mid / mean, 1e-3), vec3(0.55));
    slope += w * (alongX ? vec3(0.0, bump.y, bump.x) : vec3(bump, 0.0));
}

// part: how much of the place is desert, woods and snow
Rock rockAt(Fx fx, vec3 p, vec3 n0, vec3 dx, vec3 dy, vec3 part, float broad, float viewZ) {
    // Beds: tilted and folded, and thrown up or down from one block to the next
    const vec2 q = p.xz + vec2(0.13, -0.09) * p.y;
    const vec2 cell = q / 150.0 + (vec2(vnoise(p.xz * 0.013), vnoise(p.zx * 0.013 + 7.0)) - 0.5) * 0.7;
    const ivec2 block = ivec2(floor(cell));
    const float throw_ = hashf(uint(block.x) * 1597334677u ^ uint(block.y) * 3812015801u);
    const vec2 toEdge = 0.5 - abs(fract(cell) - 0.5);
    const float fold = (vnoise(p.xz * 0.0045 + 3.0) - 0.5) * 70.0 + dot(p.xz, vec2(throw_ - 0.5, 0.35 - throw_)) * 0.12;
    const float bed = p.y + fold + throw_ * 40.0;
    const vec2 bx = vec2(dot(dx.xz, vec2(0.0011, 0.0009)), dx.y / 97.0), by = vec2(dot(dy.xz, vec2(0.0011, 0.0009)), dy.y / 97.0);
    const vec2 at = vec2(dot(p.xz, vec2(0.0011, 0.0009)) + throw_, bed / 97.0);
    const float foot = max(length(dx), length(dy)), e = max(0.5, foot);
    const float hard = noiseTap(fx, at, bx, by), above = noiseTap(fx, at + vec2(0.0, e / 97.0), bx, by);
    const float fault = smoothstep(0.004, 0.0, min(toEdge.x, toEdge.y) + (hard - 0.5) * 0.012);
    const vec2 fineAt = at * vec2(3.0, 5.3);
    const float fine = noiseTap(fx, fineAt, bx * 5.3, by * 5.3);
    // Some faces are massive, others all layers
    const float layered = mix(0.25, 1.0, smoothstep(0.35, 0.7, throw_ * 0.6 + broad * 0.6)) * mix(0.55, 1.0, part.x);
    const float beds = smoothstep(0.36, 0.62, hard);
    // Buttresses and gullies run down the face
    const vec2 fx_ = dx.xz / 83.0, fy = dy.xz / 83.0, fluteAt = q / 83.0 + (hard - 0.5) * 0.03 * layered;
    const float flute = noiseTap(fx, fluteAt, fx_, fy);
    const vec2 fluteSlope = vec2(noiseTap(fx, fluteAt + vec2(e / 83.0, 0.0), fx_, fy), noiseTap(fx, fluteAt + vec2(0.0, e / 83.0), fx_, fy)) - flute;

    Ground gr = fx.ground[ROCK];
    if (part.x > 0.5 && fx.ground[STRATA].base != NO_TEXTURE) gr = fx.ground[STRATA];
    Rock r;
    const vec3 mean = textureLod(sampler2D(textures[nonuniformEXT(gr.base)], samplers[1]), vec2(0.5), 12.0).rgb;
    const float soft = smoothstep(20.0, 160.0, viewZ);
    vec3 tone = vec3(0.0), slope = vec3(0.0);
    vec2 mr = vec2(0.0);
    vec2 w = pow(abs(n0.xz) + 0.01, vec2(5.0));
    w /= w.x + w.y;
    w = smoothstep(vec2(0.12), vec2(0.88), w);
    if (w.x > 0.01) rockPlane(fx, gr, true, p, dx, dy, w.x, mean, soft, tone, slope, mr);
    if (w.y > 0.01) rockPlane(fx, gr, false, p, dx, dy, w.y, mean, soft, tone, slope, mr);

    vec3 color = mean * tone * mix(vec3(1.0), vec3(0.72, 0.8, 0.68), part.y);
    color *= mix(1.0, mix(mix(0.8, 0.7, part.x), 1.12, beds) * mix(0.92, 1.07, smoothstep(0.35, 0.65, fine)), layered);
    color *= mix(vec3(0.84, 0.88, 0.94), vec3(1.14, 1.05, 0.95), smoothstep(0.25, 0.65, broad));
    // Water leaves dark streaks below the rim
    const float streak = noiseTap(fx, vec2(dot(p.xz, vec2(0.031, 0.027)), p.y * 0.0017), vec2(dot(dx.xz, vec2(0.031, 0.027)), dx.y * 0.0017), vec2(dot(dy.xz, vec2(0.031, 0.027)), dy.y * 0.0017));
    color *= mix(1.0, 0.76, smoothstep(0.54, 0.76, streak));
    r.albedo = color * (1.0 - 0.3 * fault);
    // Height of the relief in metres, its slope as a tilt of the normal
    const vec3 relief = vec3(fluteSlope.x * 11.0, (above - hard) * 9.0 * layered, fluteSlope.y * 11.0) / e;
    const vec3 tilt = clamp(relief, -1.4, 1.4);
    r.n = normalize(n0 - (tilt - n0 * dot(tilt, n0)) + (slope - n0 * dot(slope, n0)));
    r.roughness = clamp(mr.y, 0.45, 1.0);
    r.ao = mix(1.0, mr.x, 0.8) * mix(0.68, 1.0, smoothstep(0.25, 0.55, flute)) * mix(1.0, 0.72, smoothstep(0.0, 0.12, above - hard) * layered) * (1.0 - 0.4 * fault);
    return r;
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
    const vec2 uv = sideways ? vec2(alongX ? worldPos.z : worldPos.x, -worldPos.y) : worldPos.xz;
    const vec3 px = dFdx(worldPos), py = dFdy(worldPos);
    const vec2 dx = sideways ? vec2(alongX ? px.z : px.x, -px.y) : px.xz, dy = sideways ? vec2(alongX ? py.z : py.x, -py.y) : py.xz;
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
    vec3 vary = vec3((0.62 + 0.76 * broad) * (0.82 + 0.36 * patchy)) * mix(vec3(1.06, 1.0, 0.92), vec3(0.95, 1.01, 1.05), smoothstep(0.3, 0.65, patchy));
    albedo *= mix(vary, vec3(1.08, 1.1, 1.14), clamp(weights[5] / 15.0, 0.0, 1.0) * 0.8);   // snow stays white
    // Rock shows through where it is steep, whatever the layers say. What climate it stands in is painted into them.
    const float steep = smoothstep(0.80, 0.68, n0.y + (patchy - 0.45) * 0.16) * (1.0 - smoothstep(0.35, 0.7, weights[5] / 15.0));
    const vec3 part = clamp(vec3(weights[0] + weights[1], weights[2] + weights[3], weights[5]) / 2.0, 0.0, 1.0);
    Rock rock = Rock(vec3(0.0), n0, 0.9, 1.0);
    // Broken rock gathers below the walls
    float talus = 0.0;
    const float upward = length(n0.xz);
    if (upward > 0.02 && fx.ground[SCREE].base != NO_TEXTURE) {
        const vec2 uphill = -n0.xz / upward;
        const float rise = max(terrainHeight(fx, worldPos.xz + uphill * 7.0) - worldPos.y - 3.5, (terrainHeight(fx, worldPos.xz + uphill * 13.0) - worldPos.y) * 0.6 - 4.0);
        talus = smoothstep(0.0, 3.5, rise + (patchy - 0.45) * 8.0) * (1.0 - steep);
    }
    if (talus > 0.02) {
        const Layer l = layerAt(fx, SCREE, uv, dx, dy, far);
        const vec3 mean = textureLod(sampler2D(textures[nonuniformEXT(fx.ground[part.x > 0.5 ? STRATA : ROCK].base)], samplers[1]), vec2(0.5), 12.0).rgb;
        // Only patches of it stick out of the snow
        const float bare = mix(1.0, smoothstep(0.6, 0.72, vnoise(worldPos.xz * 0.6) * 0.4 + patchy * 0.6 + 0.1 * talus) * 0.9, smoothstep(0.1, 0.5, weights[5] / 15.0));
        const float w = smoothstep(0.0, 0.5, talus - 0.5 + dot(l.albedo, vec3(1.0))) * bare;
        albedo = mix(albedo, l.albedo * mix(vec3(1.0), mean / 0.2, 0.7) * (0.7 + 0.6 * broad), w);
        bump = mix(bump, l.normal, w);
        mr = mix(mr, l.mr, w);
    }
    if (steep > 0.02) {
        rock = rockAt(fx, worldPos, n0, px, py, part, broad, viewZ);
        // Snow and sand lie on the ledges
        const float lies = smoothstep(0.52, 0.72, rock.n.y + (patchy - 0.45) * 0.5) * max(part.z, 0.0);
        rock.albedo = mix(rock.albedo, vec3(0.74, 0.78, 0.84), lies);
        rock.roughness = mix(rock.roughness, 0.75, lies);
        rock.n = normalize(mix(rock.n, n0 + vec3(0.0, 0.6, 0.0), lies * 0.7));
        albedo = mix(albedo, rock.albedo, steep);
        mr = mix(mr, vec2(rock.roughness, 0.0), steep);
    }
    // What grows here: between the tufts it only stains the ground, beyond them it stands for them
    float clump;
    const vec4 soil = clamp(vec4(weights[2], weights[3], weights[6], weights[0]) / 15.0, 0.0, 1.0);
    const float cover = grassCover(worldPos.xz, soil.x, soil.y, soil.z, soil.w, clump) * (1.0 - steep) * (1.0 - 0.7 * talus) * smoothstep(0.05, 0.5, worldPos.y - fx.env.waterLevel);
    const float lush = lushness(fx, worldPos, soil.y, soil.w);
    const float beyond = smoothstep(0.35, 1.0, viewZ / max(fx.gfx.grassDistance, 1.0));
    const float blades = vnoise(worldPos.xz * vec2(9.0, 7.0)) * 0.5 + vnoise(worldPos.xz * 2.7) * 0.5;
    const vec3 canopy = mix(vec3(0.15, 0.127, 0.075), vec3(0.062, 0.07, 0.032), lush) * mix(0.8 + 0.4 * patchy, 0.5 + blades, smoothstep(250.0, 60.0, viewZ));
    albedo = mix(albedo, canopy, cover * mix(0.35, 0.85, beyond));
    bump *= 1.0 - 0.6 * cover * beyond;

    Surface s;
    s.pos = worldPos;
    s.geoN = n0;
    const vec3 t = normalize(sideways ? (alongX ? vec3(0, 0, 1) : vec3(1, 0, 0)) : vec3(1, 0, 0));
    const vec3 tt = normalize(t - n0 * dot(t, n0)), up = sideways ? vec3(0, 1, 0) : vec3(0, 0, -1), bt = normalize(up - n0 * dot(up, n0));   // green points up the picture
    s.n = normalize(n0 + (tt * bump.x + bt * bump.y) * mix(1.0, 0.4, far));
    s.n = normalize(mix(s.n, rock.n, steep));
    s.v = normalize(g.camPos - worldPos);
    s.albedo = albedo;
    s.roughness = clamp(mr.x, 0.3, 1.0);
    s.metallic = 0.0;
    s.emissive = vec3(0.0);
    s.translucent = 0.0;
    s.skin = 0.0;
    s.ao = 1.0;
    // Wet band along the shore, puddles in the rain. Under water nothing shines: the low sun lay on the bed of a
    // pond as on wet ground, a second sun below the one on the water
    const float shore = 1.0 - smoothstep(0.1, 0.9, worldPos.y - fx.env.waterLevel);
    const float sunk = smoothstep(0.0, -0.15, worldPos.y - fx.env.waterLevel);
    s.albedo *= 1.0 - 0.45 * shore;
    s.roughness = mix(mix(s.roughness, 0.6, shore * 0.8), 1.0, sunk);
    const float roofless = underSky(fx, worldPos, n0);   // the ground of a room
    const float puddle = smoothstep(0.62, 0.7, fbm(worldPos.xz * 0.22, 3) + fx.env.wetness * 0.12 - 0.06) * fx.env.wetness * smoothstep(0.96, 0.995, n0.y) * (1.0 - sunk) * roofless;
    weatherSurface(fx, s, roofless, 1.0);
    s.n = normalize(mix(s.n, vec3(0, 1, 0), puddle * 0.95));
    s.roughness = mix(s.roughness, 0.05, puddle);
    s.albedo *= 1.0 - 0.4 * puddle;

    const vec2 screen = gl_FragCoord.xy / fx.renderSize;
    s.ao = aoAt(fx, screen) * mix(1.0, rock.ao, steep);
    outColor = vec4(shade(g, fx, s, screen, viewZ, ign(gl_FragCoord.xy, fx.frame)), 1.0);
    // Ground in a hollow is drawn from far away alone, where the opening is closed: then it is the dark of the mouth
    if (hollowAt(fx, worldPos) < 0.0) outColor.rgb *= 0.03;
    outVelocity = velocityOf(clipNow, clipBefore);
    outNormal = packNormal(s.n, s.roughness, 0.0);
}
