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
    const float height = r.y, width = 0.012 + 0.012 * variety + 0.02 * (1.0 - r.w);
    const float gust = vnoise(b.pos.xz * 0.12 - fx.env.wind * time * 0.8) * fx.env.windStrength;
    const float bend = height * (0.25 + 0.35 * variety) * t * t;
    vec3 p = b.pos + vec3(-dir.y, 0.0, dir.x) * side * width * (1.0 - t * 0.55);
    p.xz += dir * bend + fx.env.wind * (gust * 0.35 + sin(time * 3.0 + angle * 5.0) * 0.03 * fx.env.windStrength) * t * t * height;
    p.y += height * t * (1.0 - 0.25 * bend);
    BladeVertex v;
    v.pos = p;
    v.normal = normalize(vec3(dir.x * 0.4, 1.0, dir.y * 0.4));
    const vec3 dry = mix(vec3(0.34, 0.27, 0.12), vec3(0.45, 0.37, 0.18), variety);
    const vec3 moss = mix(vec3(0.13, 0.15, 0.05), vec3(0.24, 0.2, 0.09), variety);
    const vec3 reed = mix(vec3(0.16, 0.2, 0.07), vec3(0.3, 0.31, 0.1), variety);
    v.color = (kind == 0u ? dry : kind == 1u ? moss : reed) * mix(0.35, 1.0, t);
    v.up = t;
    return v;
}
