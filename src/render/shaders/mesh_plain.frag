// mesh.frag for the draws that use none of OpenMM2's effects (GlDevice::
// meshProgram decides): the same result from a few instructions. Built twice:
// without MM2_CUTOUT it has no discard, which lets tile-based GPUs (Apple's)
// skip the surfaces hidden behind others; mesh.frag's discards forbid that
// for every draw, whether or not one is taken.

FRAME_BLOCK {
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 cameraPos;
    vec4 fogColor;
    vec4 fogParams;
    vec4 ambient;
    vec4 lightDir[3];
    vec4 lightColor[3];
    vec4 shadowParams;
    mat4 shadowCascade[4];
    vec4 shadowCascadeInfo[4];
    vec4 ground;
    vec4 haze;
    vec4 lightInfo;
    vec4 lightPos[48];
    vec4 lightSpot[48];
    vec4 lightTint[48];
} frame;

DRAW_BLOCK {
    mat4 world;
    vec4 color;
    float alphaRef;
    uint flags;
    float specular;
    float specularPower;
    vec4 emissive;
    vec4 extra;
} draw;

const uint kTexture0 = 1u;
const uint kTexture1 = 2u;
const uint kAlphaTest = 4u;
const uint kTex1Add = 128u;
const uint kTex1Mod2x = 256u;
const uint kTex1Blend = 512u;

TEXTURE0 uTexture0;
TEXTURE1 uTexture1;

IN(0) vec4 vColor;
IN(1) vec2 vUv0;
IN(2) vec2 vUv1;
IN(3) float vFog;

layout(location = 0) out vec4 oColor;

#ifdef MM2_CUTOUT
bool ditherKeep() { // as mesh.frag's
    float d = draw.extra.x;
    if (d == 0.0)
        return true;
    vec2 p = gl_FragCoord.xy + 5.588238 * frame.shadowCascadeInfo[1].z;
    float n = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
    return d > 0.0 ? n < d : n >= -d;
}
#endif

void main() {
    vec4 c = vColor;
    if ((draw.flags & kTexture0) != 0u)
        c *= texture(uTexture0, vUv0);
    if ((draw.flags & kTexture1) != 0u) {
        vec4 t1 = texture(uTexture1, vUv1);
        if ((draw.flags & kTex1Add) != 0u)
            c.rgb = min(c.rgb + t1.rgb, vec3(1.0));
        else if ((draw.flags & kTex1Mod2x) != 0u)
            c.rgb = min(c.rgb * t1.rgb * 2.0, vec3(1.0));
        else if ((draw.flags & kTex1Blend) != 0u)
            c.rgb = mix(c.rgb, t1.rgb, t1.a);
        else
            c *= t1;
    }
#ifdef MM2_CUTOUT
    if (((draw.flags & kAlphaTest) != 0u && c.a < draw.alphaRef) || !ditherKeep())
        discard;
#endif
    c.rgb = mix(frame.fogColor.rgb, min(c.rgb, vec3(1.0)), vFog);
    oColor = c;
}
