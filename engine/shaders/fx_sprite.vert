#version 460
// param 0: sprites, 1: rain, snow and dust around the camera, 2: lines
#include "fx.glsl"
#include "fx_light.glsl"
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 color;
layout(location = 2) out vec3 worldPos;
layout(location = 3) flat out uint kind;
layout(location = 4) flat out float glow;
layout(location = 5) flat out vec3 ambient;   // light from all around at its middle: one lookup for each sprite, none for each pixel
layout(location = 6) flat out float shape;    // 0..1, tells one chip from the next
const vec2 CORNERS[6] = vec2[](vec2(-1, -1), vec2(-1, 1), vec2(1, -1), vec2(1, -1), vec2(-1, 1), vec2(1, 1));
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const uint i = gl_VertexIndex / 6;
    const vec2 c = CORNERS[gl_VertexIndex % 6];
    const mat4 m = fx.view;
    const vec3 right = normalize(vec3(m[0].x, m[1].x, m[2].x)), down = normalize(vec3(m[0].y, m[1].y, m[2].y));
    uv = c;
    glow = 0.0;
    shape = 0.5;
    vec3 p, middle = g.camPos;
    if (pc.param == 0) {
        const Sprite s = fx.sprites.v[i];
        kind = s.kind;
        color = unpackUnorm4x8(s.color);
        glow = s.glow;
        middle = s.pos;
        if (s.stretch <= 0.0) shape = fract(s.rot * 7.31 + float(i & 7u) * 0.37);
        vec3 x = right * cos(s.rot) + down * sin(s.rot), y = down * cos(s.rot) - right * sin(s.rot);
        if (s.stretch > 0.0) {
            const float speed = length(s.vel);
            const vec3 along = speed > 1e-3 ? s.vel / speed : down;
            y = along * (1.0 + speed * s.stretch);
            x = normalize(cross(along, g.camPos - s.pos) + right * 1e-4);
        }
        p = s.pos + (x * c.x + y * c.y) * s.size;
    } else if (pc.param == 1) {
        // No state: every drop falls through a box that wraps around the camera
        const Env e = fx.env;
        const float a = hashf(i * 3u), b = hashf(i * 3u + 1u), d = hashf(i * 3u + 2u);
        const uint total = 12000u;
        const float share = float(i) / float(total);
        const bool snow = share < e.snow, dust = !snow && share < e.snow + e.dust, rain = !snow && !dust && share < e.snow + e.dust + e.rain;
        if (!snow && !dust && !rain) { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); return; }
        const vec3 box_ = rain ? vec3(24.0, 18.0, 24.0) : vec3(18.0, 12.0, 18.0);
        const float wind = e.windStrength * 6.0;
        vec3 vel = rain ? vec3(e.wind.x * wind * 0.6, -13.0 - 4.0 * a, e.wind.y * wind * 0.6)
                 : snow ? vec3(e.wind.x * wind, -1.1 - a, e.wind.y * wind) : vec3(e.wind.x * wind * 2.0, 0.3 * a, e.wind.y * wind * 2.0);
        vec3 q = vec3(a, b, d) * box_ + vel * g.time;
        if (!rain) q += vec3(sin(g.time * 1.3 + a * 40.0), 0.0, cos(g.time * 1.1 + b * 40.0)) * 0.35;
        q = mod(q - g.camPos, box_) - box_ * 0.5 + g.camPos;
        if (q.y < e.waterLevel) { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); return; }
        kind = rain ? 101u : 100u;
        color = rain ? vec4(0.7, 0.78, 0.85, 0.26) : snow ? vec4(0.95, 0.97, 1.0, 0.8) : vec4(0.62, 0.47, 0.3, 0.35);
        const float size = rain ? 0.006 : snow ? 0.007 + 0.006 * d : 0.006 + 0.012 * d;
        if (rain) p = q + normalize(cross(vel, g.camPos - q)) * c.x * size + normalize(vel) * c.y * 0.28;
        else {            // drawn out along the way it moves in one frame, or TAA would drop the fast ones
            const float speed = length(vel);
            const vec3 along = vel / speed;
            p = q + (normalize(cross(along, g.camPos - q) + right * 1e-4) * c.x) * size + along * c.y * max(size, speed * 0.009);
        }
        const ivec2 cell = ivec2(floor(q.xz / 0.75)) & 31;
        if (q.y < fx.roof.v[cell.y * 32 + cell.x]) { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); return; }
        if (q.y < terrainHeight(fx, q.xz)) { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); return; }
        color.a *= rain ? smoothstep(0.4, 1.5, distance(q, g.camPos)) : smoothstep(0.8, 2.5, distance(q, g.camPos));
    } else {
        const Line l = fx.lines.v[i];
        kind = 102u;
        color = unpackUnorm4x8(l.color);
        const vec3 at = c.y < 0.0 ? l.a : l.b;
        const float pixel = distance(at, g.camPos) / (g.proj.y * fx.renderSize.y);
        p = at + normalize(cross(l.b - l.a, g.camPos - at) + right * 1e-5) * c.x * max(l.width, pixel * 1.2);
        glow = 1.0;
    }
    worldPos = p;
    if (pc.param == 1) middle = p;
    // Under a roof the sky gives what the room has, and from all sides: lit as under the open sky, dust in a dark
    // room was a pale blue cloud
    const vec4 indoor = glow < 1.0 ? indoorAir(fx, middle) : vec4(0.0);
    const vec3 around = vec3(fx.state.v[ST_AMBIENT_MEAN], fx.state.v[ST_AMBIENT_MEAN + 1], fx.state.v[ST_AMBIENT_MEAN + 2]);
    ambient = mix(around, ambientCube(fx, vec3(0, 1, 0)), indoor.a) * (indoor.a * fx.env.ambient) + indoor.rgb;
    gl_Position = g.matrices[0] * vec4(p, 1.0);
}
