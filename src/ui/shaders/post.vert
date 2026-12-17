#version 440
// The glow's passes (ui/GpuCanvas): one triangle over the whole picture, and where each pixel
// samples its source. p.w: the backend's textures run the other way up from its clip space.
layout(location = 0) in vec2 pos;
layout(location = 0) out vec2 uv;
layout(std140, binding = 0) uniform Post {
    vec4 p;
    vec4 bg;
};
void main() {
    uv = vec2((pos.x + 1.0) * 0.5, p.w > 0.5 ? (1.0 - pos.y) * 0.5 : (pos.y + 1.0) * 0.5);
    gl_Position = vec4(pos, 0.0, 1.0);
}
