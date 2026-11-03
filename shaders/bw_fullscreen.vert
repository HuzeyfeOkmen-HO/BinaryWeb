#version 450
layout(location=0) out vec2 uv;
void main() {
    vec2 p[3] = vec2[](vec2(-1.0,-1.0), vec2(3.0,-1.0), vec2(-1.0,3.0));
    vec2 q = p[gl_VertexIndex];
    gl_Position = vec4(q, 0.0, 1.0);
    uv = q * 0.5 + 0.5;
}
