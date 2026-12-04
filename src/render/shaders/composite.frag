// Composites the 3D scene onto the window. With OpenMM2's image filters on
// (render::PostProcess, the Tweaks page; not in MM2) it also anti-aliases,
// sharpens, grades and vignettes; with them off it is a plain copy.

TEXTURE0 uScene;
TEXTURE1 uTexture1; // the bloom chain's level 0 (bloom.frag); unread without bloom
TEXTURE2 uRaw;      // the scene before any post pass, for the unfiltered rectangles

DRAW_BLOCK {
    vec4 grade;  // contrast, saturation, warmth, vignette
    vec4 detail; // sharpen, fxaa (0/1), active (0/1), bloom intensity
    vec4 extra;  // exposure, unfiltered rectangles (count), unused
    vec4 rects[2]; // unfiltered rectangles in uv: x0, y0, x1, y1
} post;

IN(0) vec2 vUv;

layout(location = 0) out vec4 oColor;

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

// Bilinear sampling by hand, so the filters see the same neighbours whatever
// sampler the backend binds (point at 100% render scale).
vec3 texel(ivec2 p) {
    ivec2 size = textureSize(uScene, 0);
    return texelFetch(uScene, clamp(p, ivec2(0), size - 1), 0).rgb;
}
vec3 scene(vec2 uv) {
    vec2 t = uv * vec2(textureSize(uScene, 0)) - 0.5;
    ivec2 i = ivec2(floor(t));
    vec2 f = fract(t);
    vec3 a = mix(texel(i), texel(i + ivec2(1, 0)), f.x);
    vec3 b = mix(texel(i + ivec2(0, 1)), texel(i + ivec2(1, 1)), f.x);
    return mix(a, b, f.y);
}

// Edge-directed anti-aliasing (the fxaa option): the idea of Timothy
// Lottes' FXAA (NVIDIA, 2009), in a form of OpenMM2's own. Where the 3x3
// neighbourhood's luma spans enough to be an edge, the Sobel gradient of
// the luma gives the edge's normal, and the pixel becomes the mean of the
// scene along the edge (across it nothing moves): half a texel each way,
// and one and a half more when that mean stays within the neighbourhood's
// luma range (a longer reach that leaves it crossed another edge).
// `n`, `s`, `e`, `w`: the scene one texel up, down, right and left.
vec3 edgeAa(vec2 uv, vec2 px, vec3 m, vec3 n, vec3 s, vec3 e, vec3 w) {
    float lN = luma(n), lS = luma(s), lE = luma(e), lW = luma(w);
    float lNW = luma(scene(uv + px * vec2(-1.0, -1.0)));
    float lNE = luma(scene(uv + px * vec2(1.0, -1.0)));
    float lSW = luma(scene(uv + px * vec2(-1.0, 1.0)));
    float lSE = luma(scene(uv + px * vec2(1.0, 1.0)));
    float lo = min(luma(m), min(min(min(lN, lS), min(lE, lW)), min(min(lNW, lNE), min(lSW, lSE))));
    float hi = max(luma(m), max(max(max(lN, lS), max(lE, lW)), max(max(lNW, lNE), max(lSW, lSE))));
    if (hi - lo < max(1.0 / 24.0, 0.125 * hi))
        return m; // no edge: left sharp
    // Sobel, x towards +u, y towards +v.
    float gx = (lNE + 2.0 * lE + lSE) - (lNW + 2.0 * lW + lSW);
    float gy = (lSW + 2.0 * lS + lSE) - (lNW + 2.0 * lN + lNE);
    float g = length(vec2(gx, gy));
    if (g < 1e-5)
        return m;
    vec2 along = vec2(-gy, gx) / g * px; // one texel along the edge
    vec3 near = 0.5 * (scene(uv + along * 0.5) + scene(uv - along * 0.5));
    vec3 wide = 0.5 * near + 0.25 * (scene(uv + along * 2.0) + scene(uv - along * 2.0));
    float lWide = luma(wide);
    return (lWide < lo || lWide > hi) ? near : wide;
}

void main() {
    if (post.detail.z < 0.5) { // filters off: the plain copy
        oColor = vec4(texture(uScene, vUv).rgb, 1.0);
        return;
    }
    // HUD drawn into the scene (the map): the scene as it was drawn.
    for (int i = 0; i < int(post.extra.y + 0.5); ++i) {
        vec4 r = post.rects[i];
        if (vUv.x >= r.x && vUv.x < r.z && vUv.y >= r.y && vUv.y < r.w) {
            oColor = vec4(texture(uRaw, vUv).rgb, 1.0);
            return;
        }
    }
    vec2 px = 1.0 / vec2(textureSize(uScene, 0));
    vec3 c = scene(vUv);
    vec3 n = scene(vUv + vec2(0.0, -px.y));
    vec3 s = scene(vUv + vec2(0.0, px.y));
    vec3 e = scene(vUv + vec2(px.x, 0.0));
    vec3 w = scene(vUv + vec2(-px.x, 0.0));

    if (post.detail.y > 0.5)
        c = edgeAa(vUv, px, c, n, s, e, w);

    // Contrast-adaptive sharpening (after AMD FidelityFX CAS's idea): the
    // negative cross-shaped lobe is weaker where the neighbourhood is already
    // near black or white, so edges do not ring.
    float amount = post.detail.x;
    if (amount > 0.0) {
        vec3 mn = min(c, min(min(n, s), min(e, w)));
        vec3 mx = max(c, max(max(n, s), max(e, w)));
        vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
        vec3 lobe = -amp * mix(1.0 / 8.0, 1.0 / 5.0, amount);
        c = clamp((c + lobe * (n + s + e + w)) / (1.0 + 4.0 * lobe), 0.0, 1.0);
    }

    // Bloom: the chain's glow, added (screen blend, so it never clips hard).
    if (post.detail.w > 0.0) {
        vec3 glow = texture(uTexture1, vUv).rgb * (post.detail.w * 3.0);
        c = 1.0 - (1.0 - c) * (1.0 - clamp(glow, 0.0, 1.0));
    }

    // Brightness, then colour grading: contrast about mid grey, saturation about the luma, a
    // warm (orange) or cool (blue) shift.
    // Contrast as an S-curve through mid grey: slope `contrast` there, black
    // and white kept, so it deepens the midtones without crushing the
    // shadows or clipping the highlights (monotonic for contrast <= 1.5).
    c = clamp(c * post.extra.x, 0.0, 1.0);
    c += 2.0 * (post.grade.x - 1.0) * c * (1.0 - c) * (2.0 * c - 1.0);
    c = mix(vec3(luma(c)), c, post.grade.y);
    c += post.grade.z * vec3(0.06, 0.015, -0.06);
    c = clamp(c, 0.0, 1.0);

    // Vignette: darker towards the corners.
    float r = length(vUv - 0.5) * 1.41421356;
    c *= 1.0 - post.grade.w * smoothstep(0.45, 1.0, r);

    // Dither to the 8-bit window: about one step of triangular noise, so
    // smooth gradients (the sky, fog, glows, vignette) show no bands.
    vec2 fc = gl_FragCoord.xy;
    float n0 = fract(52.9829189 * fract(dot(fc, vec2(0.06711056, 0.00583715))));
    float n1 = fract(52.9829189 * fract(dot(fc + vec2(17.0, 59.0), vec2(0.06711056, 0.00583715))));
    c += (n0 + n1 - 1.0) * (1.0 / 255.0);

    oColor = vec4(c, 1.0);
}
