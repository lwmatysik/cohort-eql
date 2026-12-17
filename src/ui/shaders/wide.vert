#version 440
// Smooth lines (ui/GpuCanvas, Settings > GPU Drawing > Smooth Lines): each line a strip a little
// wider than the line, laid out here in screen space from its two ends (one instance per line, six
// corners), so the fragment shader can fade its edges by their distance from the line - any
// width, round ends, the same on every card.
layout(location = 0) in vec2 corner;  // x: side (-1, 1); y: which end (0 = a, 1 = b)
layout(location = 1) in vec3 endA;
layout(location = 2) in vec3 endB;
layout(location = 3) in vec4 colour;  // rgb, and a = extra depth bands to darken by
layout(location = 4) in vec2 style;   // x = opacity, y = width in device pixels (<= 0: the default)
layout(location = 0) out vec4 vColour;
layout(location = 1) out float vDepth;
layout(location = 2) out float vAlpha;
// Screen-space position across the strip (x along from end a, y across from the middle), times
// w, and w: divided again per pixel, so it's interpolated linearly on screen, not in perspective.
layout(location = 3) out vec3 vLocal;
layout(location = 4) out vec2 vSeg;  // the line's length on screen, and half its width

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 camFwd;
    vec4 bg;
    vec4 params;
    vec4 viewport;
};

void main() {
    vec4 a = viewProj * vec4(endA, 1.0);
    vec4 b = viewProj * vec4(endB, 1.0);
    // An end behind the eye: cut back to just in front of it (projecting it would fold it over).
    const float eps = 1e-4;
    if (a.w < eps && b.w < eps) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // off screen: nothing drawn
        vColour = colour; vDepth = 0.0; vAlpha = 0.0; vLocal = vec3(0.0, 0.0, 1.0); vSeg = vec2(0.0);
        return;
    }
    if (a.w < eps) a = mix(a, b, (eps - a.w) / (b.w - a.w));
    if (b.w < eps) b = mix(b, a, (eps - b.w) / (a.w - b.w));
    vec2 hv = 0.5 * viewport.xy;
    vec2 sa = a.xy / a.w * hv, sb = b.xy / b.w * hv;  // pixels
    vec2 d = sb - sa;
    float len = length(d);
    vec2 dir = len > 1e-4 ? d / len : vec2(1.0, 0.0);
    vec2 nrm = vec2(-dir.y, dir.x);
    float width = style.y > 0.0 ? style.y : viewport.z;
    float hw = 0.5 * max(width, 1.0);
    float ext = hw + 1.0;  // a pixel's margin for the fade
    bool atB = corner.y > 0.5;
    vec4 p = atB ? b : a;
    vec2 off = nrm * corner.x * ext + dir * (atB ? ext : -ext);
    gl_Position = p + vec4(off / hv * p.w, 0.0, 0.0);
    vColour = colour;
    vAlpha = style.x * min(width, 1.0);  // thinner than a pixel: fainter instead
    // Scraps shorter than params.w pixels fade out over the last pixel (as the CPU drops them).
    if (params.w > 0.0) vAlpha *= clamp(len - (params.w - 1.0), 0.0, 1.0);
    vDepth = dot((atB ? endB : endA) - camPos.xyz, camFwd.xyz);
    vLocal = vec3(vec2(atB ? len + ext : -ext, corner.x * ext) * p.w, p.w);
    vSeg = vec2(len, hw);
}
