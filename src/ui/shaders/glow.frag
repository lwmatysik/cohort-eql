#version 440
// The glow added over the picture: what the blur has brighter than the ground (bg, premultiplied),
// p.x strong.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform Post {
    vec4 p;
    vec4 bg;
};
layout(binding = 1) uniform sampler2D scene;
layout(binding = 2) uniform sampler2D glow;
void main() {
    vec4 s = texture(scene, uv);
    vec4 g = max(texture(glow, uv) - bg, vec4(0.0)) * p.x;
    vec4 o = s + g;
    o.a = min(o.a, 1.0);
    o.rgb = min(o.rgb, vec3(o.a));
    fragColor = o;
}
