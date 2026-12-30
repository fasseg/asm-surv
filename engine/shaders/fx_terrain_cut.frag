#version 460
// Depth of the ground near hollows: none where its surface runs through one. The colour pass draws at equal
// depth only and so leaves the same opening. Shadows are cast as by whole ground: what a hollow opens lies
// under an arch of its own. Far away the ground closes, thinning out, before whatever fills the hollow stops being drawn.
#include "fx.glsl"
layout(location = 0) in vec3 worldPos;
const float HOLLOW_NEAR = 200.0, HOLLOW_FAR = 240.0;
void main() {
    Fx fx = fxParams();
    if (hollowAt(fx, worldPos) >= 0.0) return;
    const float far = (distance(worldPos, pc.g.camPos) - HOLLOW_NEAR) / (HOLLOW_FAR - HOLLOW_NEAR);
    if (far < ign(gl_FragCoord.xy, fx.frame)) discard;
}
