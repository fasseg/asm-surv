#version 460
layout(push_constant) uniform Push { float time; float aspect; } pc;
layout(location = 0) out vec3 color;

const vec2 kPos[3] = vec2[](vec2(0.0, -0.7), vec2(0.606, 0.35), vec2(-0.606, 0.35));
const vec3 kColor[3] = vec3[](vec3(1, 0.1, 0.05), vec3(0.05, 1, 0.1), vec3(0.1, 0.05, 1));

void main() {
    const float s = sin(pc.time), c = cos(pc.time);
    const vec2 p = mat2(c, s, -s, c) * kPos[gl_VertexIndex];
    gl_Position = vec4(p * vec2(min(1.0 / pc.aspect, 1.0), min(pc.aspect, 1.0)), 0.0, 1.0);
    color = kColor[gl_VertexIndex];
}
