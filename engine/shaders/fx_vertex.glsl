// World position of an instance's vertex, with wind on plants and masked (leafy) materials.
// Depth, shadow and colour passes must agree bit for bit.
const uint MASKED = 2u, PLANT = 4u, CARD = 8u, IMPOSTOR = 16u;

// The side of the picture the quad belongs to, turned towards the viewer or the sun. Other sides collapse.
vec3 impostorAxis(Globals g, Transform t, vec3 side, out bool shown) {
    const vec3 to = pc.phase < 2 ? g.camPos - vec3(t.row[0].w, t.row[1].w, t.row[2].w) : g.sunDir;
    const vec2 local = vec2(dot(vec3(t.row[0].x, t.row[1].x, t.row[2].x), to), dot(vec3(t.row[0].z, t.row[1].z, t.row[2].z), to));
    const vec2 d = normalize(local + vec2(1e-5, 0.0));
    shown = dot(d, side.xz) >= 0.92387;
    return vec3(d.x, 0.0, d.y);
}

vec3 meshPosition(Globals g, Fx fx, Transform t, Vertex v, uint flags, float time) {
    vec3 local = v.pos;
    if ((flags & IMPOSTOR) != 0) {
        const vec3 side = octDecode(v.normal);
        bool shown;
        const vec3 d = impostorAxis(g, t, side, shown);
        const float across = dot(local, vec3(side.z, 0.0, -side.x));
        local = shown ? vec3(d.z * across, local.y, -d.x * across) : vec3(0.0);
    }
    vec3 p = toWorld(t, vec4(local, 1.0));
    if ((flags & (MASKED | PLANT)) == 0) return p;
    const float h = clamp(local.y, 0.0, 12.0);
    const float phase = time * 1.7 + t.row[0].w * 0.21 + t.row[2].w * 0.17;
    const float strength = fx.env.windStrength;
    if ((flags & PLANT) == 0) {
        const float sway = sin(phase) * 0.6 + sin(phase * 2.3 + local.x) * 0.25 + sin(phase * 5.1 + local.z * 2.0) * 0.15 + 0.4;
        p.xz += fx.env.wind * (sway * strength * h * h * 0.0025);
        return p;
    }
    // The whole plant leans, limbs bob the more the farther out they are, leaves tremble
    const float reach = h * h / (h + 4.0);
    p.xz += fx.env.wind * ((sin(phase * 0.55) * 0.6 + sin(phase * 1.27) * 0.25 + 0.5) * strength * reach * 0.014);
    if ((flags & CARD) != 0) {
        const float limb = floor(v.uv.y) * 0.785398 + 2.0 * local.y;
        const float out_ = min(length(local.xz), 3.0);
        p.y += sin(phase * 1.9 + limb) * strength * out_ * 0.014;
        p.xz += fx.env.wind * (sin(phase * 2.6 + limb * 1.7) * strength * (0.2 + out_) * 0.008);
        const vec2 leaf = fract(v.uv) * 23.0;
        p += vec3(sin(time * 9.0 + leaf.x + limb), sin(time * 11.0 + leaf.y), sin(time * 7.0 + leaf.x * 1.7)) * (min(strength, 4.0) * 0.0028);
    }
    return p;
}
