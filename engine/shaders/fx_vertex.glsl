// World position of an instance's vertex, with wind on masked (leafy) materials.
// Depth, shadow and colour passes must agree bit for bit.
vec3 meshPosition(Globals g, Fx fx, Transform t, vec3 local, uint flags, float time, uint id) {
    vec3 p = toWorld(t, vec4(local, 1.0));
    if ((flags & 2u) != 0) {
        const float h = clamp(local.y, 0.0, 12.0);
        const float phase = time * 1.7 + t.row[0].w * 0.21 + t.row[2].w * 0.17;
        const float sway = sin(phase) * 0.6 + sin(phase * 2.3 + local.x) * 0.25 + sin(phase * 5.1 + local.z * 2.0) * 0.15 + 0.4;
        p.xz += fx.env.wind * (sway * fx.env.windStrength * h * h * 0.0025);
    }
    return p;
}
