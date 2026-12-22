// A blade is a bent strip of 3 quads, the last one a tip: 15 vertices
struct BladeVertex { vec3 pos, normal, color; float up; };
BladeVertex bladeVertex(Globals g, Fx fx, Blade b, uint index, float time) {
    const vec4 r = unpackUnorm4x8(b.packed);
    const uint kindBits = uint(r.z * 255.0 + 0.5);
    const uint kind = kindBits >> 6;
    const float variety = float(kindBits & 63u) / 63.0;
    const uint strip[15] = uint[](0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5, 4, 5, 6);
    const uint k = strip[index];
    const float t = float(k >> 1) / 3.0;
    const float side = k == 6 ? 0.0 : (k & 1u) == 0 ? -1.0 : 1.0;
    const float angle = r.x * 2.0 * PI;
    const vec2 dir = vec2(cos(angle), sin(angle));
    const float height = r.y, width = 0.004 + 0.004 * variety + 0.008 * (1.0 - r.w);
    const float gust = vnoise(b.pos.xz * 0.12 - fx.env.wind * time * 0.8) * fx.env.windStrength;
    const float bend = height * (0.25 + 0.35 * variety) * t * t;
    vec3 p = b.pos + vec3(-dir.y, 0.0, dir.x) * side * width * (1.0 - t * 0.55);
    p.xz += dir * bend + fx.env.wind * (gust * 0.35 + sin(time * 3.0 + angle * 5.0) * 0.03 * fx.env.windStrength) * t * t * height;
    p.y += height * t * (1.0 - 0.25 * bend);
    BladeVertex v;
    v.pos = p;
    v.normal = normalize(vec3(dir.x * 0.4, 1.0, dir.y * 0.4));
    const vec3 dry = mix(vec3(0.15, 0.125, 0.07), vec3(0.25, 0.21, 0.12), variety);
    const vec3 green = mix(vec3(0.07, 0.085, 0.032), vec3(0.13, 0.14, 0.06), variety);
    const vec3 moss = mix(vec3(0.09, 0.1, 0.035), vec3(0.17, 0.15, 0.06), variety);
    v.color = (kind == 0u ? dry : kind == 2u ? moss : green) * mix(0.35, 1.0, t);
    v.up = t;
    return v;
}

// Two crossed pictures on the slope, 12 vertices. The rows of the texture are the kinds, its eight columns variants.
struct TuftVertex { vec3 pos, normal, tangent; vec2 uv; float up, shade; };
TuftVertex tuftVertex(Globals g, Fx fx, Blade b, uint index, float time) {
    const vec4 r = unpackUnorm4x8(b.packed);
    const uint bits = uint(r.z * 255.0 + 0.5), kind = bits >> 6;
    const float size = r.y * float[](0.72, 0.62, 0.7, 1.15)[kind];
    const uint corner = uint[](0, 1, 2, 2, 1, 3)[index % 6];
    const float x = float(corner & 1u) * 2.0 - 1.0, up = float(corner >> 1);
    const float angle = r.x * PI + float(index / 6) * (PI * 0.5 + 0.3);
    const vec3 dir = vec3(cos(angle), 0.0, sin(angle));
    const float gust = vnoise(b.pos.xz * 0.12 - fx.env.wind * time * 0.8) * fx.env.windStrength;
    vec3 p = b.pos + dir * x * size * 0.6 * (1.0 + 0.7 * (1.0 - r.w));
    p.y = mix(b.pos.y, terrainHeight(fx, p.xz), 0.9) - 0.05;
    // Splayed, so there is something to see from above
    p.xz += vec2(-dir.z, dir.x) * (up * size * (index < 6u ? 0.28 : -0.28));
    p.xz += fx.env.wind * (gust * 0.22 + sin(time * 2.6 + r.x * 40.0) * 0.03 * fx.env.windStrength) * up * size;
    p.y += up * size;
    TuftVertex v;
    v.pos = p;
    v.tangent = dir;
    v.normal = vec3(-dir.z, 0.0, dir.x);
    v.uv = vec2((float(bits & 7u) + 0.5 + x * ((bits & 8u) == 0u ? 0.495 : -0.495)) / 8.0, (float(kind) + 0.995 - up * 0.985) / 4.0);
    v.up = up;
    v.shade = 0.75 + 0.5 * float(bits >> 4 & 3u) / 3.0;
    return v;
}
