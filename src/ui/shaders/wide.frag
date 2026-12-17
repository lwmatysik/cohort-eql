#version 440
// Smooth lines: coverage from the pixel's distance to the line (a capsule: round ends), faded over
// a pixel at its edge; then the depth bands, as lines.frag.
layout(location = 0) in vec4 vColour;
layout(location = 1) in float vDepth;
layout(location = 2) in float vAlpha;
layout(location = 3) in vec3 vLocal;
layout(location = 4) in vec2 vSeg;
layout(location = 0) out vec4 fragColor;  // premultiplied

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 camFwd;
    vec4 bg;
    vec4 params;
    vec4 viewport;
};

void main() {
    vec2 local = vLocal.xy / vLocal.z;
    float along = clamp(local.x, 0.0, vSeg.x);
    float dist = length(vec2(local.x - along, local.y));
    // A tight fade, half a pixel each side of the edge: a 1-pixel line on or near a pixel row stays
    // one solid row, and only one right between two rows is split over both. (A full pixel of fade
    // smeared every thin line across two dim rows: soft lines the eye keeps trying to focus.)
    float cover = clamp((vSeg.y + 0.25 - dist) * 2.0, 0.0, 1.0);
    if (cover <= 0.0) discard;  // the margin (and nothing written to depth there)
    // Blending happens on the screen's gamma-encoded values, where half coverage shows as about a
    // fifth of the light: a slanting line would pulse brighter and dimmer along its length, and
    // crawl as the camera moves. Lift the partial pixels so a line keeps its brightness.
    cover = pow(cover, 1.0 / 2.2);
    float fog = params.x, bands = params.y;
    if (vDepth > fog && params.z < 0.5) discard;
    float b = clamp(floor(vDepth / fog * bands), 0.0, bands - 1.0);
    b = min(bands - 1.0, b + vColour.a);
    float k = 1.0 - 0.62 * b / max(1.0, bands - 1.0);
    float a = vAlpha * cover;
    fragColor = vec4(mix(bg.rgb, vColour.rgb, k) * a, a);
}
