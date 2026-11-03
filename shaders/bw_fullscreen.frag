#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 outColor;
void main() {
    vec3 top = vec3(0.025, 0.045, 0.085);
    vec3 bottom = vec3(0.010, 0.018, 0.035);
    float glow = exp(-18.0 * dot(uv - vec2(0.76, 0.22), uv - vec2(0.76, 0.22)));
    vec3 c = mix(top, bottom, clamp(uv.y, 0.0, 1.0));
    c += vec3(0.02, 0.20, 0.34) * glow;
    outColor = vec4(c, 1.0);
}
