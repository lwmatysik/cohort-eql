#version 440
// The colour faded toward the screen colour in steps with distance, as the CPU drawing does
// (ui/MapViews depthShade): band 0 at full strength, the last at 38%. Past the fog: nothing, or
// (params.z) the last band.
layout(location = 0) in vec4 vColour;
layout(location = 1) in float vDepth;
layout(location = 2) in float vAlpha;
layout(location = 0) out vec4 fragColor;  // premultiplied

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 camFwd;
    vec4 bg;
    vec4 params;
    vec4 viewport;  // device pixels: width, height; z = default line width (smooth lines)
};

void main() {
    float fog = params.x, bands = params.y;
    if (vDepth > fog && params.z < 0.5) discard;
    float b = clamp(floor(vDepth / fog * bands), 0.0, bands - 1.0);
    b = min(bands - 1.0, b + vColour.a);
    float k = 1.0 - 0.62 * b / max(1.0, bands - 1.0);
    fragColor = vec4(mix(bg.rgb, vColour.rgb, k) * vAlpha, vAlpha);
}
