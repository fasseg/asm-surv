// What grows on the ground. Shared by the scattering of grass and the terrain, which shows the same cover from afar.

// 0 dry steppe .. 1 green. w: splat weights
float lushness(Fx fx, vec3 p, float forest, float sand) {
    const float low = 1.0 - smoothstep(0.5, 9.0, p.y - fx.env.waterLevel);
    return clamp(fbm(p.xz * 0.013 + 9.0, 3) * 1.7 - 0.62 + low * 0.55 + forest * 0.35 - sand * 0.7, 0.0, 1.0);
}
// Share of the ground under grass, weights 0..1
float grassCover(vec2 xz, float grass, float forest, float mud, float sand, out float clump) {
    clump = fbm(xz * 0.31, 3);
    return min((grass * 1.5 + forest * 0.95 + mud * 0.6 + sand * 0.07), 1.0) * smoothstep(0.16, 0.42, clump);
}
