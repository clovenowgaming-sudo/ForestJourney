#pragma once
// All GLSL. Base version is ES 3.00; only the bloom compute shader needs 3.10.

static const char *kCommon = R"(
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp samplerCube;
precision highp sampler2DArrayShadow;
layout(std140) uniform Frame {
    mat4 uViewProj, uInvViewProj, uView;
    mat4 uLightVP[3];
    vec4 uCam;      // xyz, time
    vec4 uSun;      // direction to light, hdr scale
    vec4 uSunCol;   // radiance, wetness
    vec4 uSplit;    // cascade ends, cascade count
    vec4 uFog;      // density, view distance, rain, night
    vec4 uZenith;
    vec4 uHorizon;
    vec4 uSH[9];
};
// No surface in this forest is purple: turn purple/magenta albedo into leaf green.
vec3 noPurple(vec3 c) {
    float k = smoothstep(1.02, 1.2, min(c.r, c.b) / max(c.g, .002));
    return mix(c, dot(c, vec3(.3, .6, .1)) * vec3(.55, .8, .3), k);
}
float hash12(vec2 p) { vec3 q = fract(vec3(p.xyx) * .1031); q += dot(q, q.yzx + 33.33); return fract((q.x + q.y) * q.z); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p); f = f * f * (3. - 2. * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), f.x), mix(hash12(i + vec2(0, 1)), hash12(i + 1.), f.x), f.y);
}
float fbm3(vec2 p) { return noise(p) * .55 + noise(p * 2.13) * .3 + noise(p * 4.37) * .15; }
vec3 skyGradient(vec3 d) {
    vec3 c = mix(uHorizon.rgb, uZenith.rgb, sqrt(max(d.y, 0.)));
    c = mix(c, uHorizon.rgb * .35, clamp(-d.y * 4., 0., 1.));
    float s = max(dot(d, uSun.xyz), 0.);
    return c + uSunCol.rgb * (pow(s, 8.) * .05 + pow(s, 128.) * .12) * (1. - uFog.z);
}
)";

static const char *kLighting = R"(
uniform sampler2DArrayShadow uShadow;
uniform samplerCube uSkyCube;
float shadowAt(vec3 wp, vec3 n) {
    int count = int(uSplit.w);
    if (count == 0) return 1.;
    float depth = -(uView * vec4(wp, 1.)).z;
    int c = 0;
    while (c < count - 1 && depth > uSplit[c]) c++;
    // Bias grows with the cascade texel size and with grazing light angles.
    float grazing = 1. - clamp(dot(n, uSun.xyz), 0., 1.);
    vec3 offset = (n + uSun.xyz * .6) * (.04 + uSplit[c] * .0035) * (1. + 1.5 * grazing);
    vec4 p = uLightVP[c] * vec4(wp + offset, 1.);
    vec3 q = p.xyz * .5 + .5;
    if (q.x <= 0. || q.y <= 0. || q.x >= 1. || q.y >= 1. || q.z >= 1.) return 1.;
    float texel = 1. / float(textureSize(uShadow, 0).x), s = 0.;
    for (int i = 0; i < 4; i++) {
        vec2 o = (vec2(i & 1, i >> 1) - .5) * 1.5 * texel;
        s += texture(uShadow, vec4(q.xy + o, float(c), q.z - .0006));
    }
    float fade = smoothstep(uSplit[count - 1] * .8, uSplit[count - 1], depth);
    return mix(s * .25, 1., fade);
}
vec3 shIrradiance(vec3 n) {
    vec3 c = uSH[0].rgb * .282095
        + uSH[1].rgb * .488603 * n.y + uSH[2].rgb * .488603 * n.z + uSH[3].rgb * .488603 * n.x
        + uSH[4].rgb * 1.092548 * n.x * n.y + uSH[5].rgb * 1.092548 * n.y * n.z
        + uSH[6].rgb * .315392 * (3. * n.z * n.z - 1.) + uSH[7].rgb * 1.092548 * n.x * n.z
        + uSH[8].rgb * .546274 * (n.x * n.x - n.y * n.y);
    return max(c, vec3(0));
}
// Cook-Torrance GGX with image based ambient (SH diffuse + sky cubemap specular).
vec3 shade(vec3 albedo, vec3 n, vec3 wp, float rough, float ao, float translucency) {
    vec3 v = normalize(uCam.xyz - wp), l = uSun.xyz, h = normalize(v + l);
    float wet = uSunCol.w * clamp(n.y * .7 + .5, 0., 1.);
    albedo *= 1. - .4 * wet;
    rough = clamp(mix(rough, .18, wet * .65), .08, 1.);
    float nl = max(dot(n, l), 0.), nv = max(dot(n, v), .001), nh = max(dot(n, h), 0.), vh = max(dot(v, h), 0.);
    float a = rough * rough, a2 = a * a;
    float d = nh * nh * (a2 - 1.) + 1.;
    float D = a2 / (3.14159 * d * d);
    float k = (rough + 1.) * (rough + 1.) / 8.;
    float G = nl / (nl * (1. - k) + k) * nv / (nv * (1. - k) + k);
    float F = .04 + .96 * pow(1. - vh, 5.);
    float sh = shadowAt(wp, n);
    vec3 direct = (albedo / 3.14159 * (1. - F) + D * G * F / max(4. * nl * nv, .001)) * uSunCol.rgb * nl * sh;
    float back = pow(max(dot(-v, l), 0.), 3.) * .6 + max(dot(-n, l), 0.) * .4;
    direct += albedo * uSunCol.rgb * back * translucency * (.35 + .65 * sh);
    vec3 amb = shIrradiance(n) * albedo * ao;
    vec4 r = vec4(-1., -.0425, -.572, .022) * rough + vec4(1., .0425, 1.04, -.04);
    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    vec2 env = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 spec = textureLod(uSkyCube, reflect(-v, n), rough * 6.).rgb / uSun.w;
    return direct + amb + spec * (.04 * env.x + env.y) * ao * (.25 + .75 * sh);
}
)";

static const char *kTerrainVS = R"(
layout(location=0) in vec3 aPos;   // x, z inside chunk, skirt flag
uniform mat4 uVP;
uniform vec2 uOrigin;
uniform sampler2D uHeight;
out vec3 vPos; out vec3 vNormal;
float h(ivec2 p) { return texelFetch(uHeight, clamp(p, ivec2(0), ivec2(800)), 0).r; }
void main() {
    vec2 w = uOrigin + aPos.xy;
    ivec2 t = ivec2(w + 400.5);
    float y = h(t);
    vNormal = normalize(vec3(h(t - ivec2(1, 0)) - h(t + ivec2(1, 0)), 2., h(t - ivec2(0, 1)) - h(t + ivec2(0, 1))));
    vPos = vec3(w.x, y, w.y);
    gl_Position = uVP * vec4(w.x, y - aPos.z * 3., w.y, 1.);
}
)";

static const char *kTerrainFS = R"(
uniform sampler2D uForestA, uForestN, uPathA, uPathN, uRockA, uRockN, uGrassA, uGrassN, uSplatMap;
in vec3 vPos; in vec3 vNormal;
out vec4 frag;
void main() {
    vec4 s = texture(uSplatMap, (vPos.xz + 400.5) / 801.);
    vec3 n = normalize(vNormal);
    vec2 uf = vPos.xz * .32, up = vPos.xz * .4;
    // Triplanar weights for rock so cliffs don't smear.
    float wSide = smoothstep(.12, .45, 1. - n.y), wX = n.x * n.x / max(n.x * n.x + n.z * n.z, 1e-4);
    vec2 ur = vPos.xz * .22, urx = vPos.zy * .22, urz = vPos.xy * .22;
    float breakup = fbm3(vPos.xz * .13);
    vec3 a = texture(uForestA, uf).rgb;
    a = mix(a, texture(uForestA, uf * .27 + .37).rgb, smoothstep(.35, .7, breakup));
    vec4 m = texture(uForestN, uf);
    float lawn = smoothstep(.1, .8, s.a);
    a = mix(a, texture(uGrassA, vPos.xz * .45).rgb, lawn);
    m = mix(m, texture(uGrassN, vPos.xz * .45), lawn);
    float pathW = smoothstep(.2, .8, s.r + (breakup - .5) * .5);
    float rockW = smoothstep(.25, .75, s.g + (noise(vPos.xz * .9) - .5) * .4);
    a = mix(a, texture(uPathA, up).rgb, pathW);
    m = mix(m, texture(uPathN, up), pathW);
    vec3 ra = mix(texture(uRockA, ur).rgb, mix(texture(uRockA, urz).rgb, texture(uRockA, urx).rgb, wX), wSide);
    vec4 rm = mix(texture(uRockN, ur), mix(texture(uRockN, urz), texture(uRockN, urx), wX), wSide);
    a = mix(a, ra, rockW);
    m = mix(m, rm, rockW);
    a *= .8 + .4 * fbm3(vPos.xz * .045 + 7.);
    a *= 1. - s.b * .3;
    a = noPurple(a);
    vec2 xy = m.rg * 2. - 1.;
    n = normalize(n + vec3(xy.x, 0., -xy.y) * .8);
    float rough = mix(m.b, .25, s.b * .5);
    frag = vec4(shade(a, n, vPos, rough, m.a, 0.) * uSun.w, 1.);
}
)";

static const char *kPlantVS = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec2 aInfo;     // wind weight, material
layout(location=4) in vec4 iPos;      // xyz, scale
layout(location=5) in vec4 iRot;      // cos, sin, tint, unused
uniform mat4 uVP;
uniform float uFade;                  // grass fade distance, 0 = off
out vec3 vPos; out vec3 vNormal; out vec2 vUV; out float vTint; flat out int vMat;
vec3 rot(vec3 p) { return vec3(iRot.x * p.x + iRot.y * p.z, p.y, -iRot.y * p.x + iRot.x * p.z); }
void main() {
    vec3 p = rot(aPos) * iPos.w;
    if (uFade > 0.) p *= 1. - smoothstep(uFade * .65, uFade, distance(iPos.xz, uCam.xz));
    p += iPos.xyz;
    float t = uCam.w, gust = .6 + .4 * sin(t * .37 + p.x * .05) + uFog.z * .7;
    float w = aInfo.x * (aInfo.y > 2.5 ? .13 : .2) * gust;
    p.x += w * (sin(t * 1.6 + p.x * .31 + p.z * .17) + .35 * sin(t * 4.1 + p.y * 2.));
    p.z += w * .6 * sin(t * 1.25 + p.z * .27);
    vPos = p; vNormal = rot(aNormal); vUV = aUV; vTint = iRot.z; vMat = int(aInfo.y + .5);
    gl_Position = uVP * vec4(p, 1.);
}
)";

static const char *kAlphaBoost = R"(
float leafAlpha(sampler2D t, vec2 uv, float a) {
    vec2 px = uv * vec2(textureSize(t, 0));
    float lod = max(0., .5 * log2(max(dot(dFdx(px), dFdx(px)), dot(dFdy(px), dFdy(px)))));
    return a * (1. + lod * .22);
}
)";

// Shared by the forward pass, shadow pass and impostor baking.
static const char *kPlantSurface = R"(
uniform sampler2D uLeafA, uBarkA, uRockA, uBarkN, uRockN, uLeafN, uGrassA;
in vec3 vPos; in vec3 vNormal; in vec2 vUV; in float vTint; flat in int vMat;
vec3 perturb(vec3 n, vec3 p, vec2 uv, vec2 xy) {
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 d1 = dFdx(uv), d2 = dFdy(uv);
    vec3 a = cross(dp2, n), b = cross(n, dp1);
    vec3 t = a * d1.x + b * d2.x, bt = a * d1.y + b * d2.y;
    float k = inversesqrt(max(max(dot(t, t), dot(bt, bt)), 1e-10));
    return normalize(t * k * xy.x - bt * k * xy.y + n);
}
void surface(out vec3 albedo, out vec3 n, out float rough, out float ao, out float trans) {
    n = normalize(vNormal); trans = 0.; ao = 1.; rough = .9;
    if (vMat == 1) {
        vec4 c = texture(uLeafA, vUV);
        if (leafAlpha(uLeafA, vUV, c.a) < .42) discard;
        vec4 m = texture(uLeafN, vUV);
        albedo = c.rgb * mix(.85, 1.15, vTint);
        rough = max(m.b, .45); ao = .55 + .45 * m.a; trans = .55;
    } else if (vMat == 3) {
        // Each blade takes its colour from a narrow strip of the real grass photo.
        albedo = texture(uGrassA, vPos.xz * .45 + vec2(vUV.x * .02, vUV.y * .12)).rgb * mix(.6, 1.5, vUV.y) * mix(.85, 1.15, vTint);
        ao = .35 + .65 * vUV.y; rough = .8; trans = .4;
    } else {
        bool isRock = vMat == 2;
        vec4 m = isRock ? texture(uRockN, vUV) : texture(uBarkN, vUV);
        albedo = isRock ? texture(uRockA, vUV).rgb : texture(uBarkA, vUV).rgb;
        n = perturb(n, vPos, vUV, m.rg * 2. - 1.);
        rough = m.b; ao = m.a;
        if (isRock) albedo = mix(albedo, texture(uGrassA, vPos.xz * .8).rgb, smoothstep(.65, .95, n.y) * smoothstep(.4, .7, fbm3(vPos.xz * 1.7)));
        albedo *= .8 + .4 * vTint;
    }
    albedo = noPurple(albedo);
}
)";

static const char *kPlantFS = R"(
out vec4 frag;
void main() {
    vec3 a, n; float r, ao, tr;
    surface(a, n, r, ao, tr);
    frag = vec4(shade(a, n, vPos, r, ao, tr) * uSun.w, 1.);
}
)";

static const char *kShadowFS = R"(
precision highp float;
uniform sampler2D uLeafA;
in vec2 vUV; flat in int vMat;
void main() { if (vMat == 1 && texture(uLeafA, vUV).a < .42) discard; }
)";

static const char *kBakeFS = R"(
layout(location=0) out vec4 oAlbedo;
layout(location=1) out vec4 oNormal;
void main() {
    vec3 a, n; float r, ao, tr;
    surface(a, n, r, ao, tr);
    oAlbedo = vec4(a, 1.);
    oNormal = vec4(n * .5 + .5, 1.);
}
)";

static const char *kImpostorVS = R"(
layout(location=4) in vec4 iPos;
layout(location=5) in vec4 iRot;
uniform mat4 uVP;
uniform vec3 uBounds;   // radius, bottom, top
uniform float uRow;
out vec3 vPos; out vec2 vUV; flat out vec2 vRot; out float vTint;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vec2 d = normalize(uCam.xz - iPos.xz + 1e-4);
    vec2 o = vec2(iRot.x * d.x - iRot.y * d.y, iRot.y * d.x + iRot.x * d.y);
    float k = mod(floor(atan(o.x, o.y) / 6.28318 * 8. + .5), 8.);
    vec3 right = vec3(d.y, 0., -d.x);
    vec3 p = iPos.xyz + right * (c.x * 2. - 1.) * uBounds.x * iPos.w + vec3(0, mix(uBounds.y, uBounds.z, c.y) * iPos.w, 0);
    vPos = p; vUV = vec2((k + c.x) / 8., (uRow + c.y) / 3.); vRot = iRot.xy; vTint = iRot.z;
    gl_Position = uVP * vec4(p, 1.);
}
)";

static const char *kImpostorFS = R"(
uniform sampler2D uAtlasA, uAtlasN;
in vec3 vPos; in vec2 vUV; flat in vec2 vRot; in float vTint;
out vec4 frag;
void main() {
    vec4 c = texture(uAtlasA, vUV);
    if (leafAlpha(uAtlasA, vUV, c.a) < .4) discard;
    vec3 n = texture(uAtlasN, vUV).xyz / max(c.a, .01) * 2. - 1.;
    n = normalize(vec3(vRot.x * n.x + vRot.y * n.z, n.y, -vRot.y * n.x + vRot.x * n.z));
    vec3 albedo = c.rgb / max(c.a, .01) * (.85 + .3 * vTint);
    frag = vec4(shade(albedo, n, vPos, .85, .8, .45) * uSun.w, 1.);
}
)";

static const char *kBlobVS = R"(
layout(location=0) in vec4 iPos;     // xyz, radius
layout(location=1) in vec4 iNormal;
uniform mat4 uVP;
out vec2 vUV;
void main() {
    vUV = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2. - 1.;
    vec3 n = iNormal.xyz, t = normalize(cross(n, vec3(0, 0, 1))), b = cross(t, n);
    gl_Position = uVP * vec4(iPos.xyz + n * .12 + (t * vUV.x + b * vUV.y) * iPos.w, 1.);
}
)";
static const char *kBlobFS = R"(
precision highp float;
in vec2 vUV; out vec4 frag;
void main() { frag = vec4(0, 0, 0, .55 * (1. - smoothstep(.3, 1., length(vUV)))); }
)";

static const char *kFullVS = R"(
out vec2 vUV;
void main() {
    vUV = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(vUV * 2. - 1., 1., 1.);
}
)";

static const char *kSkyFS = R"(
in vec2 vUV; out vec4 frag;
uniform vec3 uFaceF, uFaceR, uFaceU;
uniform float uCube;
void main() {
    vec2 p = vUV * 2. - 1.;
    vec3 d;
    if (uCube > .5) d = normalize(uFaceF + uFaceR * p.x + uFaceU * p.y);
    else { vec4 w = uInvViewProj * vec4(p, 1., 1.); d = normalize(w.xyz / w.w - uCam.xyz); }
    vec3 c = skyGradient(d);
    if (d.y > 0.) {
        vec2 q = d.xz / (d.y + .12) * 1.4 + uCam.w * .006;
        float cloud = smoothstep(.52 - uFog.z * .35, .82, fbm3(q) * .7 + fbm3(q * 3.1) * .3) * smoothstep(0., .18, d.y);
        vec3 lit = uHorizon.rgb * .7 + uSunCol.rgb * .16 + uZenith.rgb * .3;
        if (uFog.w > .01 && uCube < .5) {
            vec3 g = floor(d * 260.);
            c += vec3(step(.9975, hash12(g.xy + g.z * 17.31))) * uFog.w * (1. - uFog.z) * .8;
        }
        c = mix(c, lit * (1. - uFog.z * .45), cloud * .85);
    }
    if (uCube < .5) c += uSunCol.rgb * 6. * smoothstep(.99985, .99992, dot(d, uSun.xyz)) * (1. - uFog.z);
    frag = vec4(c * uSun.w, 1.);
}
)";

static const char *kWaterVS = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aUV;   // across -1..1, along (m), waterfall flag
uniform mat4 uVP;
out vec3 vPos; out vec3 vUV;
void main() { vPos = aPos; vUV = aUV; gl_Position = uVP * vec4(aPos, 1.); }
)";

static const char *kWaterFS = R"(
uniform sampler2D uScene, uDepth;
uniform float uSSR;
in vec3 vPos; in vec3 vUV;
out vec4 frag;
vec3 worldFrom(vec2 uv, float d) {
    vec4 w = uInvViewProj * vec4(vec3(uv, d) * 2. - 1., 1.);
    return w.xyz / w.w;
}
void main() {
    vec2 res = vec2(textureSize(uScene, 0)), suv = gl_FragCoord.xy / res;
    float t = uCam.w;
    if (vUV.z > .5) {   // waterfall sheet
        float streak = noise(vec2(vUV.x * 14., vUV.y * 1.1 - t * 6.)) * .6 + noise(vec2(vUV.x * 33., vUV.y * 2.5 - t * 9.)) * .4;
        float edge = 1. - smoothstep(.75, 1., abs(vUV.x));
        vec3 bg = texture(uScene, suv + vec2((streak - .5) * .03, 0)).rgb / uSun.w;
        vec3 foam = (shIrradiance(vec3(0, 1, 0)) + uSunCol.rgb * .22) * (.6 + .6 * streak);
        frag = vec4(mix(bg, foam, edge * smoothstep(.15, .75, streak + .2)) * uSun.w, 1.);
        return;
    }
    vec2 p = vec2(vPos.x, vPos.z);
    vec2 a = p * 1.3 + vec2(.15, -1.1) * t, b = p * 3.1 + vec2(-.3, -1.9) * t;
    float e = .12;
    float h0 = noise(a) + noise(b) * .4;
    vec2 grad = vec2(noise(a + vec2(e, 0)) + noise(b + vec2(e, 0)) * .4 - h0,
                     noise(a + vec2(0, e)) + noise(b + vec2(0, e)) * .4 - h0) / e;
    if (uFog.z > .05) {
        vec2 c = fract(p * 1.7) - .5;
        float ph = fract(t * 1.3 + hash12(floor(p * 1.7)));
        float ring = sin((length(c) - ph * .5) * 40.) * (1. - ph) * step(abs(length(c) - ph * .5), .08);
        grad += normalize(c + 1e-4) * ring * uFog.z * 1.5;
    }
    vec3 n = normalize(vec3(-grad.x * .09, 1., -grad.y * .09));
    vec3 v = normalize(uCam.xyz - vPos);
    float bedDepth = texture(uDepth, suv).r;
    float thick = max(distance(worldFrom(suv, bedDepth), uCam.xyz) - distance(vPos, uCam.xyz), 0.);
    vec2 ruv = suv + n.xz * .03 * clamp(thick, 0., 1.);
    if (texture(uDepth, ruv).r < gl_FragCoord.z) ruv = suv;
    vec3 refr = texture(uScene, ruv).rgb / uSun.w;
    vec3 deep = vec3(.015, .055, .05) * (shIrradiance(vec3(0, 1, 0)) * 2. + uSunCol.rgb * .1);
    refr = mix(deep, refr * vec3(.75, .93, .88), exp(-thick * .65));
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);
    vec3 refl = textureLod(uSkyCube, r, 0.).rgb / uSun.w;
    // Darken the sky reflection where the banks would hide it.
    refl *= mix(.45, 1., smoothstep(.0, .45, r.y));
    if (uSSR > .5) {
        float dist = .35;
        for (int i = 0; i < 24; i++) {
            vec3 q = vPos + r * dist;
            vec4 clip = uViewProj * vec4(q, 1.);
            if (clip.w <= 0.) break;
            vec3 s = clip.xyz / clip.w * .5 + .5;
            if (s.x < 0. || s.x > 1. || s.y < 0. || s.y > 1.) break;
            float d = texture(uDepth, s.xy).r;
            if (d < s.z && d < .99999) {
                float gap = distance(q, uCam.xyz) - distance(worldFrom(s.xy, d), uCam.xyz);
                if (gap < 1. + dist * .2) {
                    vec2 edge = smoothstep(vec2(0.), vec2(.1), s.xy) * smoothstep(vec2(0.), vec2(.1), 1. - s.xy);
                    refl = mix(refl, texture(uScene, s.xy).rgb / uSun.w, edge.x * edge.y);
                    break;
                }
            }
            dist *= 1.22;
        }
    }
    float F = .02 + .98 * pow(1. - max(dot(n, v), 0.), 5.);
    vec3 col = mix(refr, refl, F);
    float spec = pow(max(dot(n, normalize(v + uSun.xyz)), 0.), 300.);
    col += uSunCol.rgb * spec * 2. * shadowAt(vPos, n);
    float foam = smoothstep(.22, 0., thick) * .7;
    foam += exp(-abs(vPos.z + 98.) * .22) * step(vPos.y, 9.);
    foam *= smoothstep(.35, .75, fbm3(p * 2.6 + vec2(0, -t * 1.6)));
    col = mix(col, shIrradiance(vec3(0, 1, 0)) + uSunCol.rgb * .2, clamp(foam, 0., .9));
    frag = vec4(col * uSun.w, 1.);
}
)";

static const char *kParticleVS = R"(
uniform mat4 uVP;
uniform float uMist;
uniform vec3 uOrigin;
out vec2 vUV; out float vAlpha;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2. - 1.;
    float i = float(gl_InstanceID), t = uCam.w;
    vec3 r = vec3(hash12(vec2(i, 1.)), hash12(vec2(i, 2.)), hash12(vec2(i, 3.)));
    vec3 right = vec3(uView[0][0], uView[1][0], uView[2][0]), up = vec3(uView[0][1], uView[1][1], uView[2][1]);
    vec3 p;
    if (uMist > .5) {
        float life = fract(r.y + t * (.12 + r.x * .12));
        p = uOrigin + vec3((r.x - .5) * 11. + sin(t * .4 + i) * life, life * 4.5, (r.z - .5) * 3. + life * 4.);
        float size = .5 + life * 2.2;
        p += (right * c.x + up * c.y) * size;
        vAlpha = .10 * sin(life * 3.14159);
    } else {
        vec3 box = vec3(30, 16, 30);
        vec3 q = r * box - vec3(t * .8, t * 15., t * .3);
        p = mod(q - uCam.xyz, box) - box * .5 + uCam.xyz;
        p += right * c.x * .006 + vec3(.02, .38, .008) * c.y;
        vAlpha = .32;
    }
    vUV = c;
    gl_Position = uVP * vec4(p, 1.);
}
)";
static const char *kParticleFS = R"(
in vec2 vUV; in float vAlpha; out vec4 frag;
uniform float uMist;
void main() {
    vec3 c = shIrradiance(vec3(0, 1, 0)) * 1.2 + uSunCol.rgb * .08;
    float a = vAlpha * (uMist > .5 ? max(0., 1. - dot(vUV, vUV)) : 1. - abs(vUV.y));
    frag = vec4(c * uSun.w, a);
}
)";

static const char *kSsaoFS = R"(
precision highp float;
precision highp sampler2D;
uniform sampler2D uDepth;
uniform vec4 uProj;   // tanX, tanY, near, far
in vec2 vUV; out vec4 frag;
vec3 viewPos(vec2 uv) {
    // Snap to a full-res texel centre so depth and position always agree (avoids banding).
    vec2 size = vec2(textureSize(uDepth, 0));
    uv = (floor(uv * size) + .5) / size;
    float d = texture(uDepth, uv).r;
    float z = 2. * uProj.z * uProj.w / (uProj.w + uProj.z - (d * 2. - 1.) * (uProj.w - uProj.z));
    return vec3((uv * 2. - 1.) * uProj.xy * z, -z);
}
void main() {
    vec3 p = viewPos(vUV);
    if (-p.z > 90.) { frag = vec4(1); return; }
    vec3 n = normalize(cross(dFdx(p), dFdy(p)));
    float rot = fract(52.98 * fract(dot(gl_FragCoord.xy, vec2(.06711, .00584)))) * 6.28318;
    float radius = .9, occ = 0.;
    float screenR = min(radius / (-p.z * uProj.y * 2.), .12);
    for (int i = 0; i < 12; i++) {
        float f = (float(i) + .5) / 12., a = rot + float(i) * 2.39996;
        vec2 o = vec2(cos(a), sin(a)) * screenR * sqrt(f) * vec2(uProj.y / uProj.x, 1.);
        vec3 v = viewPos(vUV + o) - p;
        float l = length(v);
        occ += max(dot(n, v / max(l, .001)) - .15, 0.) * (1. - smoothstep(radius, radius * 2., l));
    }
    frag = vec4(vec3(clamp(1. - occ / 12. * 2.2, 0., 1.)), 1.);
}
)";

static const char *kRaysFS = R"(
precision highp float;
precision highp sampler2D;
uniform sampler2D uDepth;
uniform vec2 uSunUV;
uniform float uAspect;
in vec2 vUV; out vec4 frag;
void main() {
    vec2 delta = (uSunUV - vUV) / 36., uv = vUV;
    uv += delta * fract(52.98 * fract(dot(gl_FragCoord.xy, vec2(.06711, .00584))));
    float sum = 0., decay = 1.;
    for (int i = 0; i < 36; i++) {
        float sky = step(.999999, texture(uDepth, uv).r);
        vec2 d = (uv - uSunUV) * vec2(uAspect, 1.);
        sum += sky * exp(-dot(d, d) * 9.) * decay;
        decay *= .965;
        uv += delta;
    }
    frag = vec4(vec3(sum / 16.), 1.);
}
)";

static const char *kDownFS = R"(
precision highp float;
uniform sampler2D uSrc;
uniform float uThreshold, uScale;
in vec2 vUV; out vec4 frag;
void main() {
    vec2 t = 1. / vec2(textureSize(uSrc, 0));
    vec3 c = (texture(uSrc, vUV + t).rgb + texture(uSrc, vUV - t).rgb
            + texture(uSrc, vUV + vec2(t.x, -t.y)).rgb + texture(uSrc, vUV + vec2(-t.x, t.y)).rgb) * .25;
    if (uThreshold > 0.) {
        float l = max(c.r, max(c.g, c.b)) / uScale;
        c *= max(l - uThreshold, 0.) / max(l, .001);
    }
    frag = vec4(c, 1.);
}
)";

static const char *kDownCS = R"(#version 310 es
precision highp float;
layout(local_size_x=8, local_size_y=8) in;
uniform highp sampler2D uSrc;
layout(rgba16f, binding=0) writeonly uniform highp image2D uDst;
uniform float uThreshold, uScale;
void main() {
    ivec2 size = imageSize(uDst), p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= size.x || p.y >= size.y) return;
    vec2 uv = (vec2(p) + .5) / vec2(size), t = 1. / vec2(textureSize(uSrc, 0));
    vec3 c = (textureLod(uSrc, uv + t, 0.).rgb + textureLod(uSrc, uv - t, 0.).rgb
            + textureLod(uSrc, uv + vec2(t.x, -t.y), 0.).rgb + textureLod(uSrc, uv + vec2(-t.x, t.y), 0.).rgb) * .25;
    if (uThreshold > 0.) {
        float l = max(c.r, max(c.g, c.b)) / uScale;
        c *= max(l - uThreshold, 0.) / max(l, .001);
    }
    imageStore(uDst, p, vec4(c, 1.));
}
)";

static const char *kCompositeFS = R"(
uniform sampler2D uScene, uDepth, uAO, uRays, uBloom;
uniform vec4 uFx;   // ssao, rays strength, bloom, volumetric
in vec2 vUV; out vec4 frag;
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + .03)) / (x * (2.43 * x + .59) + .14), 0., 1.); }
void main() {
    vec3 c = texture(uScene, vUV).rgb / uSun.w;
    float d = texture(uDepth, vUV).r;
    vec4 w = uInvViewProj * vec4(vec3(vUV, d) * 2. - 1., 1.);
    vec3 wp = w.xyz / w.w, ray = wp - uCam.xyz;
    float dist = length(ray);
    ray /= dist;
    bool sky = d > .999999;
    if (uFx.x > .5 && !sky) {
        vec2 t = 1. / vec2(textureSize(uAO, 0));
        float ao = 0., total = 0.;
        for (int x = -1; x <= 2; x++)
            for (int y = -1; y <= 2; y++) {
                vec2 q = vUV + (vec2(x, y) - .5) * t;
                float wgt = 1. / (1. + abs(texture(uDepth, q).r - d) * 3000.);
                ao += texture(uAO, q).r * wgt;
                total += wgt;
            }
        c *= mix(1., ao / total, 1. - smoothstep(50., 90., dist));
    }
    float s = max(dot(ray, uSun.xyz), 0.);
    vec3 fogColor = uHorizon.rgb * (.85 + .15 * uFog.z) + uSunCol.rgb * pow(s, 8.) * .035 * (1. - uFog.z);
    float low = exp(-max(.5 * (uCam.y + wp.y) - 9., 0.) * .06);
    float amount = 1. - exp(-uFog.x * min(dist, 220.) * (.35 + low));
    amount = max(amount, smoothstep(uFog.y * .6, uFog.y, dist));
    if (!sky) c = mix(c, fogColor, clamp(amount, 0., 1.));
    else c = mix(c, fogColor, clamp((1. - ray.y * 3.) * min(uFog.x * 45., 1.), 0., 1.));
    if (uFx.w > .5 && uSplit.w > 0.) {   // shadow-mapped light shafts
        float len = min(dist, uSplit[int(uSplit.w) - 1]), stepLen = len / 16.;
        float jitter = fract(52.98 * fract(dot(gl_FragCoord.xy, vec2(.06711, .00584))));
        float lit = 0.;
        for (int i = 0; i < 16; i++) {
            vec3 p = uCam.xyz + ray * stepLen * (float(i) + jitter);
            float z = -(uView * vec4(p, 1.)).z;
            int k = 0;
            while (k < int(uSplit.w) - 1 && z > uSplit[k]) k++;
            vec4 q = uLightVP[k] * vec4(p, 1.);
            lit += texture(uShadow, vec4(q.xy * .5 + .5, float(k), q.z * .5 + .5));
        }
        float phase = .2 + pow(s, 6.);
        c += uSunCol.rgb * (lit / 16.) * phase * len * (uFog.x * .09 + .00006) * (1. - uFog.z * .8);
    }
    if (uFx.z > .5) c += texture(uBloom, vUV).rgb / uSun.w * .12;
    c += uSunCol.rgb * texture(uRays, vUV).r * uFx.y;
    c = aces(c * mix(.9, 1.7, uFog.w));
    c = pow(c, vec3(1. / 2.2));
    c *= 1. - .18 * dot(vUV - .5, vUV - .5) * 2.;
    c += (hash12(gl_FragCoord.xy) - .5) / 255.;
    frag = vec4(c, 1.);
}
)";
