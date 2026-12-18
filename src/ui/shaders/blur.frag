#version 440
// The glow: a 9-tap Gaussian blur one way (p.xy: a step, in texture coordinates).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform Post {
    vec4 p;
    vec4 bg;
};
layout(binding = 1) uniform sampler2D src;
void main() {
    vec2 d = p.xy;
    vec4 c = texture(src, uv) * 0.2270270270;
    c += (texture(src, uv + d) + texture(src, uv - d)) * 0.1945945946;
    c += (texture(src, uv + 2.0 * d) + texture(src, uv - 2.0 * d)) * 0.1216216216;
    c += (texture(src, uv + 3.0 * d) + texture(src, uv - 3.0 * d)) * 0.0540540541;
    c += (texture(src, uv + 4.0 * d) + texture(src, uv - 4.0 * d)) * 0.0162162162;
    fragColor = c;
}
