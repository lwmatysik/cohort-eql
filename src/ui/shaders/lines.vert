#version 440
// Cohort's GPU lines and fills (ui/GpuCanvas). Qt's shader tools build this one source for Vulkan,
// Metal, Direct3D and OpenGL.
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 colour;  // rgb, and a = extra depth bands to darken by
layout(location = 2) in float alpha;  // opacity
layout(location = 0) out vec4 vColour;
layout(location = 1) out float vDepth;
layout(location = 2) out float vAlpha;

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 camFwd;
    vec4 bg;
    vec4 params;  // x = fog distance, y = depth bands
    vec4 viewport;  // device pixels: width, height; z = default line width (smooth lines)
};

void main() {
    vColour = colour;
    vAlpha = alpha;
    vDepth = dot(position - camPos.xyz, camFwd.xyz);
    gl_Position = viewProj * vec4(position, 1.0);
}
