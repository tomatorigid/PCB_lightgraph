#include "pcb3dpreviewwidget.h"

#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QEasingCurve>
#include <QVector4D>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace {

struct Vertex3D {
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz;
    float bx, by, bz;
    float u, v;
};

static const char *kBgVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vUv;
void main() {
    vUv = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.9999, 1.0);
}
)GLSL";

static const char *kBgFragmentShader = R"GLSL(
#version 330 core
in vec2 vUv;
uniform float uBgBrightness;
uniform float uRoomDimFactor;
out vec4 FragColor;
void main() {
    vec2 p = vUv - vec2(0.5, 0.48);
    float r = length(p * vec2(1.15, 1.0));
    vec3 centerCol = vec3(0.165, 0.175, 0.195);
    vec3 edgeCol   = vec3(0.075, 0.080, 0.092);
    vec3 col = mix(centerCol, edgeCol, smoothstep(0.0, 0.92, r));
    // Subtle studio horizon gradient
    col += vec3(0.025, 0.028, 0.035) * smoothstep(0.15, 0.85, vUv.y);
    col *= uBgBrightness * mix(1.0, uRoomDimFactor, 0.42);
    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";

static const char *kFaceVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aTangent;
layout(location = 3) in vec3 aBitangent;
layout(location = 4) in vec2 aUv;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vTangent;
out vec3 vBitangent;
out vec2 vUv;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    mat3 nMat = mat3(uModel);
    vNormal = normalize(nMat * aNormal);
    vTangent = normalize(nMat * aTangent);
    vBitangent = normalize(nMat * aBitangent);
    vUv = aUv;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)GLSL";

static const char *kFaceFragmentShader = R"GLSL(
#version 330 core

in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vTangent;
in vec3 vBitangent;
in vec2 vUv;

uniform sampler2D uAlbedoTex;
uniform sampler2D uMatTex;      // R=matClass, G=smoothedHeight(0..80um), B=hasCopper, A=emissiveMask
uniform sampler2D uEmissiveTex; // RGB=LED glow color

uniform vec3 uCameraPos;
uniform vec3 uLightDir;         // Key light direction (world)
uniform vec2 uTexSize;          // Texture pixel dimensions
uniform vec2 uBoardSize;        // Board physical width/height in world units (2.0 = ~100mm)
uniform int  uFinishType;       // 0=ENIG, 1=HASL, 2=OSP
uniform int  uColorSilk;        // 1=Color Silkscreen, 0=Normal Silkscreen
uniform float uKeyIntensity;    // Studio key light multiplier (0..2)
uniform float uFillIntensity;   // Studio fill light multiplier (0..2)
uniform float uRimIntensity;    // Studio rim light multiplier (0..2)
uniform float uAmbientIntensity;// Studio ambient diffuse multiplier (0..2)
uniform float uEnvIntensity;    // Studio HDRI IBL reflection multiplier (0..2)
uniform float uEnvRotRad;       // Studio HDRI environment rotation (radians)
uniform float uExposure;        // Global exposure multiplier (0.5..2.0)
uniform float uReliefStrength;  // 35um copper micro-relief strength (0..2)
uniform float uRoomDimFactor;   // Auto-dim factor when rear LEDs are active (0.1..1.0)
uniform float uBacklightGain;   // Front optical backlight transmission gain (0.5..3.0)
uniform vec3  uLightTint;       // Key light color temperature tint
uniform vec3  uAmbientTint;     // Ambient / environment color temperature tint
uniform vec4  uLayerReflect;    // Per-layer reflectance: x=metal, y=mask, z=silk, w=bare (0..2)
uniform vec4  uLayerGloss;      // Per-layer glossiness:  x=metal, y=mask, z=silk, w=bare (0..1)
uniform vec3 uMetalColor;       // Linear or sRGB metal tint
uniform vec3 uMaskColor;
uniform vec3 uBareColor;

out vec4 FragColor;

const float PI = 3.14159265359;

vec3 srgbToLinear(vec3 c) {
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

vec3 linearToSrgb(vec3 c) {
    return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));
}

// Fast smooth 2D value noise for subtle metal micro-grain / HASL liquid tin wave / FR4 weave
float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// GGX Microfacet Distribution
float distributionGGX(float NdotH, float roughness) {
    float a  = roughness * roughness;
    float a2 = a * a;
    float denom = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(float NdotV, float NdotL, float roughness) {
    return geometrySchlickGGX(NdotV, roughness) * geometrySchlickGGX(NdotL, roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Analytical studio light-box HDRI environment for vivid realistic ENIG / OSP / HASL metallic luster
vec3 sampleStudioEnv(vec3 R, float roughness, vec3 viewDir) {
    float cs = cos(uEnvRotRad);
    float sn = sin(uEnvRotRad);
    vec3 rawDir = normalize(R);
    vec3 dir = normalize(vec3(rawDir.x * cs - rawDir.z * sn, rawDir.y, rawDir.x * sn + rawDir.z * cs));
    float y = dir.y;
    float x = dir.x;

    // Luminous studio cyclorama: keeps gold/rose-gold/silver lustrous across all angles
    // while preserving crisp bright-vs-rich metallic contrast bands as the user orbits.
    vec3 skyCol     = vec3(0.86, 0.89, 0.95);
    vec3 horizonCol = vec3(0.32, 0.34, 0.38);
    vec3 floorCol   = vec3(0.46, 0.44, 0.41);

    vec3 env = mix(horizonCol, skyCol, smoothstep(-0.12, 0.65, y));
    env = mix(floorCol, env, smoothstep(-0.72, -0.10, y));

    // Roughness widens the studio softbox panels smoothly
    float blur = mix(0.05, 0.45, roughness * roughness);

    // 1. Primary overhead warm-white studio softbox (Front & Back symmetric)
    vec3 keyBoxFront = normalize(vec3(0.30, 0.68, 0.66));
    vec3 keyBoxBack  = normalize(vec3(-0.30, 0.68, -0.66));
    float keyPanel = max(smoothstep(0.70 - blur, 0.94, dot(dir, keyBoxFront)),
                         smoothstep(0.70 - blur, 0.94, dot(dir, keyBoxBack)));
    env += vec3(2.85, 2.75, 2.58) * keyPanel * mix(1.0, 0.48, roughness);

    // 2. Secondary opposite-side cool-white studio strip light (crisp metallic sweep)
    vec3 stripFront = normalize(vec3(-0.56, 0.46, 0.68));
    vec3 stripBack  = normalize(vec3(0.56, 0.46, -0.68));
    float stripPanel = max(smoothstep(0.68 - blur, 0.93, dot(dir, stripFront)),
                           smoothstep(0.68 - blur, 0.93, dot(dir, stripBack)));
    env += vec3(2.15, 2.28, 2.52) * stripPanel * mix(1.0, 0.50, roughness);

    // 3. Soft overhead diffuser dome aligned near camera reflection hemisphere so metal never goes dull
    vec3 camLift = normalize(viewDir + vec3(0.18, 0.42, 0.0));
    float camSoftbox = smoothstep(0.58 - blur, 0.92, dot(dir, camLift));
    env += vec3(1.15, 1.12, 1.08) * camSoftbox * mix(0.95, 0.42, roughness);

    // 4. Subtle diagonal studio reflection ribbon for lively sheen on tilted metal planes
    float ribbon = exp(-pow((y - 0.22 - 0.28 * x) / (0.16 + roughness * 0.36), 2.0));
    env += vec3(0.78, 0.80, 0.86) * ribbon * mix(0.90, 0.35, roughness);

    return env;
}

vec3 evalDirectLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0, float specScale) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);

    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float D = distributionGGX(NdotH, roughness);
    float G = geometrySmith(NdotV, NdotL, roughness);
    vec3  F = fresnelSchlick(HdotV, F0);

    vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + specular * specScale) * radiance * NdotL;
}

void main() {
    vec3 Nbase = normalize(vNormal);
    vec3 T     = normalize(vTangent);
    vec3 B     = normalize(vBitangent);
    vec3 V     = normalize(uCameraPos - vWorldPos);

    // --- 1. Watertight Micro-Parallax Occlusion Mapping for 35um copper + mask + silk relief ---
    // Operates strictly inside the single face quad with smooth border fade -> ZERO clipping & ZERO cracks.
    float vT = dot(V, T);
    float vB = dot(V, B);
    float vN = max(dot(V, Nbase), 0.22);

    // Border fade ensures UV never escapes [0,1] and stays watertight with the 4 PCB edge faces
    float edgeDist = min(min(vUv.x, 1.0 - vUv.x), min(vUv.y, 1.0 - vUv.y));
    float borderFade = smoothstep(0.0, 0.006, edgeDist);

    // Physical height scale: 80um max stackup relative to ~100mm board (~0.0016 world units),
    // gently boosted (~1.8x = 0.0029 world units) so 35um copper relief under silkscreen is clearly
    // visible on close-up zoom while remaining delicately subtle at normal viewing distance.
    float heightWorldMax = 0.0029 * uReliefStrength * borderFade;
    vec2 maxUvShift = -(vec2(vT, vB) / vN) * (heightWorldMax / max(uBoardSize, vec2(0.01)));
    // Clamp max UV shift to prevent extreme grazing artifacts
    float maxAllowedUv = 0.008;
    float shiftLen = length(maxUvShift);
    if (shiftLen > maxAllowedUv) {
        maxUvShift *= (maxAllowedUv / shiftLen);
    }

    vec2 uv = vUv;
    if (shiftLen > 1e-6) {
        const int STEPS = 8;
        float layerStep = 1.0 / float(STEPS);
        vec2 deltaUv = maxUvShift * layerStep;

        vec2 curUv = vUv;
        float curLayerDepth = 0.0;
        float curMapDepth = 1.0 - texture(uMatTex, clamp(curUv, 0.0005, 0.9995)).g;

        vec2 prevUv = curUv;
        float prevMapDepth = curMapDepth;
        float prevLayerDepth = 0.0;

        for (int i = 0; i < STEPS; ++i) {
            if (curLayerDepth >= curMapDepth) break;
            prevUv = curUv;
            prevMapDepth = curMapDepth;
            prevLayerDepth = curLayerDepth;
            curUv += deltaUv;
            curLayerDepth += layerStep;
            curMapDepth = 1.0 - texture(uMatTex, clamp(curUv, 0.0005, 0.9995)).g;
        }

        // Smooth linear intersection (prevents stepped slicing bands on close-up!)
        float afterDiff  = curMapDepth - curLayerDepth;
        float beforeDiff = prevMapDepth - prevLayerDepth;
        float denom = afterDiff - beforeDiff;
        float weight = (abs(denom) > 1e-5) ? clamp(afterDiff / denom, 0.0, 1.0) : 0.0;
        uv = clamp(mix(curUv, prevUv, weight), 0.0005, 0.9995);
    }

    // --- 2. Sample material, color, and continuous smoothed heightfield ---
    vec4 albedoSample   = texture(uAlbedoTex, uv);
    vec4 matSample      = texture(uMatTex, uv);
    vec3 emissiveSample = texture(uEmissiveTex, uv).rgb;

    float matClass   = matSample.r; // 0=bare FR4, ~0.25=mask, ~0.50=silk, ~0.75=metal
    float hCenter    = matSample.g; // 0..1 corresponding to 0..80 um
    float hasCopper  = matSample.b;
    float emissiveAmt = matSample.a;

    // --- 3. Compute physically continuous heightfield normal (central differences) ---
    vec2 texel = 1.0 / max(uTexSize, vec2(1.0));
    float hL = texture(uMatTex, clamp(uv - vec2(texel.x, 0.0), 0.0, 1.0)).g;
    float hR = texture(uMatTex, clamp(uv + vec2(texel.x, 0.0), 0.0, 1.0)).g;
    float hU = texture(uMatTex, clamp(uv - vec2(0.0, texel.y), 0.0, 1.0)).g;
    float hD = texture(uMatTex, clamp(uv + vec2(0.0, texel.y), 0.0, 1.0)).g;

    float dHdu = (hR - hL) * 0.5;
    float dHdv = (hD - hU) * 0.5;

    // Physical slope scaling: calibrated so 35um copper step under silkscreen/mask produces a
    // clean, refined conformal micro-ridge normal without harsh artificial spikes.
    float normalGain = 2.65 * uReliefStrength;
    vec3 N = normalize(Nbase - (dHdu * normalGain) * T - (dHdv * normalGain) * B);

    // Very subtle contact shading along raised micro-ledges (never a heavy dark seam)
    float hAvg = 0.25 * (hL + hR + hU + hD);
    float stepAo = clamp(1.0 - max(0.0, hAvg - hCenter) * 0.42 * min(uReliefStrength, 1.5), 0.88, 1.0);

    // --- 4. Material classification & physically-tuned PBR parameters ---
    vec3 albedoLinear = srgbToLinear(albedoSample.rgb);
)GLSL";

static const char *kFaceFragmentShaderPart2 = R"GLSL(
    float metallic  = 0.0;
    float roughness = 0.45;
    float clearcoat = 0.0;
    float clearcoatRough = 0.16;
    float layerSpecScale = 1.0;
    float layerF0Scale   = 1.0;

    // Board-space coordinates for scale-consistent procedural micro-textures
    vec2 boardCoord = uv * uBoardSize * 50.0; // ~millimeters (0..100mm)

    if (matClass > 0.62) {
        // === EXPOSED METAL: ENIG / HASL / OSP ===
        // Respect user's custom finish color while giving authentic metallic reflectance
        vec3 metalBase = srgbToLinear(uMetalColor);
        albedoLinear = mix(albedoLinear, metalBase, 0.45);
        float rMetal = uLayerReflect.x;
        float gMetal = uLayerGloss.x;
        float glossShift = (gMetal - 0.82) * 0.58;

        if (uFinishType == 0) {
            // 沉金 (ENIG): smooth, luminous immersion gold with ultra-fine micro-crystalline shimmer
            metallic = 0.95;
            float grain = valueNoise(boardCoord * 18.0) - 0.5;
            roughness = clamp(0.175 + grain * 0.035 - glossShift, 0.04, 0.82);
            albedoLinear = mix(albedoLinear, vec3(0.98, 0.82, 0.36), 0.16);
        } else if (uFinishType == 1) {
            // 喷锡 (HASL): bright cool silver-tin metallic with characteristic soft liquid-solder ripple
            metallic = 0.93;
            float n1 = valueNoise(boardCoord * 3.6);
            float n2 = valueNoise(boardCoord * 3.6 + vec2(0.16, 0.0));
            float n3 = valueNoise(boardCoord * 3.6 + vec2(0.0, 0.16));
            float rippleStrength = 0.055;
            N = normalize(N + (n2 - n1) * rippleStrength * T + (n3 - n1) * rippleStrength * B);
            float fine = valueNoise(boardCoord * 14.0) - 0.5;
            roughness = clamp(0.20 + fine * 0.05 - glossShift, 0.05, 0.84);
            albedoLinear = mix(albedoLinear, vec3(0.88, 0.90, 0.94), 0.15);
        } else {
            // OSP (玫瑰金): luminous warm rose-gold satin metallic luster + thin organic coating sheen
            metallic = 0.90;
            float grain = valueNoise(boardCoord * 16.0) - 0.5;
            float brushed = valueNoise(vec2(boardCoord.x * 22.0, boardCoord.y * 6.0)) - 0.5;
            roughness = clamp(0.21 + grain * 0.035 + brushed * 0.025 - glossShift, 0.05, 0.85);
            clearcoat = clamp(0.24 * rMetal, 0.0, 1.0);
            clearcoatRough = clamp(0.19 - glossShift * 0.5, 0.05, 0.65);
            albedoLinear = mix(albedoLinear, vec3(0.96, 0.60, 0.46), 0.15);
        }
        // Keep low-reflectance metal visibly matte instead of black while preserving full PBR mirror above 100%
        metallic *= clamp(0.25 + 0.75 * min(rMetal, 1.0), 0.25, 1.0);
        layerSpecScale = rMetal;
    } else if (matClass > 0.38) {
        // === SILKSCREEN (Normal epoxy ink or UV Color Silkscreen) ===
        metallic = 0.0;
        float rSilk = uLayerReflect.z;
        float gSilk = uLayerGloss.z;
        float glossShift = (gSilk - 0.55) * 0.64;
        if (uColorSilk == 1) {
            // UV full-color silkscreen: satin UV print coat — faithful original colors while
            // catching crisp micro-bevel highlights along the 35um buried copper relief!
            float inkGrain = (valueNoise(boardCoord * 22.0) - 0.5) * 0.02;
            roughness = clamp(0.38 + inkGrain - glossShift, 0.07, 0.92);
            clearcoat = clamp(0.32 * rSilk, 0.0, 1.0);
            clearcoatRough = clamp(0.22 - glossShift * 0.55, 0.05, 0.72);
        } else {
            // Normal monochrome epoxy legend ink: slightly more matte than solder mask
            roughness = clamp(0.54 - glossShift, 0.08, 0.94);
            clearcoat = clamp(0.08 * rSilk + max(0.0, (rSilk - 1.0) * 0.30), 0.0, 1.0);
            clearcoatRough = clamp(0.36 - glossShift * 0.55, 0.06, 0.76);
        }
        layerSpecScale = rSilk;
        layerF0Scale   = rSilk;
    } else if (matClass > 0.14) {
        // === SOLDER MASK (Photo-imageable epoxy over FR4 or over 1oz copper) ===
        metallic = 0.0;
        float rMask = uLayerReflect.y;
        float gMask = uLayerGloss.y;
        float glossShift = (gMask - 0.72) * 0.68;
        float baseR = (hasCopper > 0.5) ? 0.25 : 0.29;
        roughness = clamp(baseR - glossShift, 0.05, 0.90);
        clearcoat = clamp(0.38 * rMask, 0.0, 1.0);
        clearcoatRough = clamp(0.17 - glossShift * 0.52, 0.04, 0.68);
        layerSpecScale = rMask;
        layerF0Scale   = rMask;
    } else {
        // === BARE FR4 FIBERGLASS SUBSTRATE ===
        metallic = 0.0;
        float rBare = uLayerReflect.w;
        float gBare = uLayerGloss.w;
        float glossShift = (gBare - 0.32) * 0.68;
        roughness = clamp(0.68 - glossShift, 0.09, 0.96);
        clearcoat = clamp(max(0.0, (rBare - 1.0) * 0.38), 0.0, 0.60);
        clearcoatRough = clamp(0.28 - glossShift * 0.40, 0.08, 0.68);
        layerSpecScale = rBare;
        layerF0Scale   = rBare;
        float weaveX = sin(boardCoord.x * 22.0) * 0.5 + 0.5;
        float weaveY = sin(boardCoord.y * 22.0) * 0.5 + 0.5;
        float weave = mix(weaveX, weaveY, 0.5);
        albedoLinear *= (0.93 + 0.12 * weave);
        N = normalize(N + (weaveX - 0.5) * 0.03 * T + (weaveY - 0.5) * 0.03 * B);
    }

    vec3 F0 = mix(vec3(0.04 * layerF0Scale), albedoLinear, metallic);

    // --- 5. Direct Multi-Light Cook-Torrance GGX Lighting ---
    vec3 keyDir  = normalize(uLightDir);
    vec3 fillDir = normalize(vec3(-keyDir.x * 0.85, 0.45, keyDir.z * 0.65));
    vec3 rimDir  = normalize(vec3(0.15, -0.55, keyDir.z * 0.90));
    if (dot(Nbase, keyDir) < 0.0) {
        keyDir.z  = -keyDir.z;
        fillDir.z = -fillDir.z;
        rimDir.z  = -rimDir.z;
    }

    vec3 Lo = vec3(0.0);
    Lo += evalDirectLight(N, V, keyDir,  vec3(1.50, 1.46, 1.40) * uLightTint * uKeyIntensity, albedoLinear, metallic, roughness, F0, layerSpecScale);
    Lo += evalDirectLight(N, V, fillDir, vec3(0.65, 0.70, 0.80) * uAmbientTint * uFillIntensity, albedoLinear, metallic, roughness, F0, layerSpecScale);
    Lo += evalDirectLight(N, V, rimDir,  vec3(0.36, 0.38, 0.42) * mix(vec3(1.0), uAmbientTint, 0.55) * uRimIntensity, albedoLinear, metallic, roughness, F0, layerSpecScale);

    // --- 6. Studio Environment IBL Reflection (Critical for realistic metallic gloss!) ---
    float NdotV = max(dot(N, V), 0.001);
    vec3 R = reflect(-V, N);
    vec3 envSpec = sampleStudioEnv(R, roughness, V);
    vec3 envDiff = sampleStudioEnv(N, 0.95, V);

    vec3 F_ibl = fresnelSchlickRoughness(NdotV, F0, roughness);
    vec3 kD_ibl = (vec3(1.0) - F_ibl) * (1.0 - metallic);

    float specAtten = mix(1.0, 0.50, roughness * roughness);
    vec3 iblDiffuse = kD_ibl * albedoLinear * (0.44 + 0.24 * envDiff) * uAmbientTint * uAmbientIntensity;
    vec3 iblSpecular = F_ibl * envSpec * specAtten * uAmbientTint * uEnvIntensity * layerSpecScale;

    if (metallic > 0.5) {
        iblSpecular *= 1.12;
    }

    // Clearcoat lobe (for glossy solder mask, UV color silkscreen, and OSP organic film)
    vec3 coatSpec = vec3(0.0);
    if (clearcoat > 0.01) {
        vec3 F_coat = fresnelSchlickRoughness(NdotV, vec3(0.04 * max(layerF0Scale, 0.4)), clearcoatRough);
        vec3 envCoat = sampleStudioEnv(R, clearcoatRough, V);
        coatSpec += clearcoat * F_coat * envCoat * 0.45 * uAmbientTint * uEnvIntensity;
        vec3 Hk = normalize(V + keyDir);
        float Dk = distributionGGX(max(dot(N, Hk), 0.0), clearcoatRough);
        coatSpec += clearcoat * F_coat * Dk * max(dot(N, keyDir), 0.0) * 0.32 * uLightTint * uKeyIntensity;
    }

    float dimDiff  = uRoomDimFactor;
    float dimMetal = mix(uRoomDimFactor, 0.84, metallic);
    vec3 surfaceLinear = (iblDiffuse * dimDiff
                        + Lo * mix(dimDiff, 0.90, metallic * 0.65)
                        + iblSpecular * dimMetal
                        + coatSpec * dimDiff) * stepAo * uExposure;

    // --- 7. Soft Filmic Tone Mapping for Reflected PBR Surface ---
    vec3 surfaceMapped = (surfaceLinear * (2.51 * surfaceLinear + 0.03))
                       / (surfaceLinear * (2.43 * surfaceLinear + 0.59) + 0.14);
    surfaceMapped = clamp(surfaceMapped, 0.0, 1.0);

    // --- 8. Linear Crisp Backlight Optical Transmission (ZERO foggy halo / linear range falloff) ---
    vec3 finalLinear = surfaceMapped;
    float copperPass = 1.0 - smoothstep(0.35, 0.65, hasCopper);
    if (emissiveAmt > 0.005 && copperPass > 0.01) {
        vec3 ledLinear = srgbToLinear(emissiveSample);
        float tAmt = clamp(emissiveAmt * copperPass, 0.0, 1.0);
        float ledPeak = max(ledLinear.r, max(ledLinear.g, ledLinear.b));
        vec3 ledChroma = (ledPeak > 1e-4) ? (ledLinear / ledPeak) : vec3(1.0);

        float matTrans = 0.0;
        if (matClass < 0.15) {
            matTrans = 1.15; // Bare FR4 window: clearest & brightest transmission
        } else if (matClass <= 0.38) {
            matTrans = 0.88; // Translucent solder mask (no copper underneath)
        } else if (matClass <= 0.62) {
            matTrans = 1.02; // Silkscreen diffuser over translucent FR4
        }

        // 线性透射亮度响应：与 2D 线性距离衰减保持一致，避免非线性指数压缩导致范围感失真
        float mappedLum = clamp(ledPeak * tAmt * matTrans * uBacklightGain * 1.25, 0.0, 1.0);
        vec3 transmitted = ledChroma * mappedLum;
        if (matClass >= 0.15 && matClass <= 0.38) {
            transmitted *= mix(vec3(1.0), clamp(albedoLinear * 2.2 + vec3(0.45), 0.45, 1.0), 0.28);
        }
        float blendSuppress = tAmt * mappedLum * 0.80;
        finalLinear = clamp(surfaceMapped * (1.0 - blendSuppress) + transmitted, 0.0, 1.0);
    }

    vec3 color = linearToSrgb(finalLinear);
    FragColor = vec4(color, 1.0);
}
)GLSL";

static const char *kEdgeVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aTangent;
layout(location = 3) in vec3 aBitangent;
layout(location = 4) in vec2 aUv;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    vUv = aUv;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)GLSL";

static const char *kEdgeFragmentShader = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUv;

uniform vec3 uCameraPos;
uniform vec3 uLightDir;
uniform vec3 uBareColor;
uniform vec3 uMaskColor;
uniform vec3 uMetalColor;
uniform float uKeyIntensity;
uniform float uAmbientIntensity;
uniform float uRoomDimFactor;
uniform vec3 uLightTint;
uniform int  uEdgeMetallic; // 0=FR4 fiberglass outer/NPTH wall, 1=PTH metallic plated hole barrel

out vec4 FragColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCameraPos - vWorldPos);
    vec3 L1 = normalize(uLightDir);
    vec3 L2 = normalize(vec3(-uLightDir.x, 0.5, -uLightDir.z));
    vec3 L3 = normalize(vec3(0.25, -0.45, -uLightDir.z));

    if (uEdgeMetallic == 1) {
        // 金属化贯通孔壁（PTH：沉金 / OSP / 喷锡亮金属内壁）
        float rings = sin(vUv.y * 42.0) * 0.035;
        vec3 baseMetal = clamp(uMetalColor * (0.94 + rings), 0.0, 1.0);
        vec3 R = reflect(-V, N);
        float envY = smoothstep(-0.3, 0.75, R.y);
        float strip = exp(-pow((R.y - 0.30) / 0.24, 2.0));
        vec3 envCol = mix(vec3(0.32, 0.34, 0.38), vec3(1.15, 1.12, 1.08), envY) + vec3(1.35, 1.30, 1.22) * strip;

        float NdotV = max(dot(N, V), 0.05);
        vec3 F = baseMetal + (vec3(1.0) - baseMetal) * pow(1.0 - NdotV, 5.0);

        vec3 H1 = normalize(V + L1);
        vec3 H2 = normalize(V + L2);
        float spec1 = pow(max(dot(N, H1), 0.0), 42.0) * 1.45;
        float spec2 = pow(max(dot(N, H2), 0.0), 26.0) * 0.85;
        float wrapDiff = max(dot(N, L1) * 0.5 + 0.5, 0.0) * 0.35 + max(dot(N, L2) * 0.5 + 0.5, 0.0) * 0.25 + max(dot(N, L3), 0.0) * 0.15;

        vec3 col = baseMetal * (wrapDiff * 0.45 * uAmbientIntensity)
                 + F * envCol * (0.85 * uAmbientIntensity)
                 + baseMetal * (spec1 * uKeyIntensity + spec2 * uAmbientIntensity) * uLightTint;
        col *= mix(uRoomDimFactor, 0.85, 0.72);
        col = col / (col + vec3(0.55));
        FragColor = vec4(clamp(col * 1.25, 0.0, 1.0), 1.0);
        return;
    }

    // Authentic 1.6mm FR4 laminated fiberglass cross-section
    float t = vUv.y; // 0 = front face edge, 1 = back face edge
    vec3 fr4Core = mix(vec3(0.46, 0.43, 0.30), uBareColor * 0.65, 0.35);

    // Subtle fiberglass ply striations running horizontally along the cut board edge
    float plies = sin(t * 36.0) * 0.04 + (hash21(floor(vec2(vUv.x * 160.0, t * 22.0))) - 0.5) * 0.06;
    vec3 baseCol = fr4Core * (0.94 + plies);

    // Thin outer solder mask cap right at top & bottom corners (0..0.06 and 0.94..1.0)
    float outerCap = smoothstep(0.08, 0.02, t) + smoothstep(0.92, 0.98, t);
    baseCol = mix(baseCol, uMaskColor * 0.72, clamp(outerCap, 0.0, 1.0) * 0.65);

    // Subtle gleaming 1oz copper laminate strata near top & bottom surfaces
    float cuBand = exp(-pow((t - 0.10) / 0.025, 2.0)) + exp(-pow((t - 0.90) / 0.025, 2.0));
    baseCol = mix(baseCol, uMetalColor * 0.85, clamp(cuBand, 0.0, 1.0) * 0.45);

    float diff1 = max(dot(N, L1), 0.0);
    float diff2 = max(dot(N, L2), 0.0);
    vec3 H = normalize(V + L1);
    float spec = pow(max(dot(N, H), 0.0), 28.0) * (0.18 + 0.35 * cuBand);

    vec3 col = baseCol * (0.42 * uAmbientIntensity + 0.62 * diff1 * uKeyIntensity * uLightTint + 0.28 * diff2 * uAmbientIntensity)
             + vec3(0.95, 0.92, 0.85) * uLightTint * spec * uKeyIntensity;
    col *= uRoomDimFactor;
    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";

struct LedVertex3D {
    float px, py, pz;
    float nx, ny, nz;
    float r, g, b;
    float partType; // 0.0 = luminous cylindrical LED tube, 1.0 = metallic solder terminal/end-cap
};

static const char *kLedVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aColor;
layout(location = 3) in float aPartType;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;
out float vPartType;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    vColor = aColor;
    vPartType = aPartType;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)GLSL";

static const char *kLedFragmentShader = R"GLSL(
#version 330 core
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;
in float vPartType;

uniform vec3 uCameraPos;
uniform vec3 uLightDir;
uniform vec3 uMetalColor;
uniform float uKeyIntensity;
uniform float uAmbientIntensity;
uniform float uBacklightGain;
uniform vec3 uLightTint;

out vec4 FragColor;

vec3 srgbToLinear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
vec3 linearToSrgb(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCameraPos - vWorldPos);
    vec3 L1 = normalize(uLightDir);
    vec3 L2 = normalize(vec3(-uLightDir.x, -uLightDir.y * 0.4, -uLightDir.z));
    float NdotV = clamp(dot(N, V), 0.0, 1.0);

    vec3 color;
    if (vPartType < 0.5) {
        // Slim 3D cylindrical LED filament body: crisp cylindrical shading & clean self-emission, ZERO foggy halo
        vec3 ledLin = srgbToLinear(vColor);
        float rodGain = pow(max(uBacklightGain, 0.35), 0.42);
        float cylCore = mix(0.46, 1.16, pow(NdotV, 0.55)) * rodGain;
        float diff = 0.80 + 0.20 * max(dot(N, L1), 0.0) * uKeyIntensity;
        vec3 H1 = normalize(V + L1);
        vec3 H2 = normalize(V + L2);
        float siliconeSpec = (pow(max(dot(N, H1), 0.0), 46.0) * 0.30 * uKeyIntensity
                            + pow(max(dot(N, H2), 0.0), 36.0) * 0.16 * uAmbientIntensity);
        // Subtle bright core peak right down the cylinder spine so 3D roundness reads clearly
        vec3 coreMix = mix(ledLin, mix(ledLin, vec3(1.0), 0.24), pow(NdotV, 2.2));
        color = coreMix * cylCore * diff + uLightTint * siliconeSpec;
    } else if (vPartType < 1.5) {
        // Polished metallic parts: brass hex standoffs, USB Type-C shield, ENIG touch pads & solder terminals
        vec3 metalLin = srgbToLinear(vColor);
        float d1 = max(dot(N, L1), 0.0);
        float d2 = max(dot(N, L2), 0.0);
        vec3 H1 = normalize(V + L1);
        vec3 H2 = normalize(V + L2);
        float s1 = pow(max(dot(N, H1), 0.0), 34.0);
        float s2 = pow(max(dot(N, H2), 0.0), 22.0);
        color = metalLin * (0.28 * uAmbientIntensity + 0.65 * d1 * uKeyIntensity * uLightTint + 0.35 * d2 * uAmbientIntensity)
              + metalLin * (0.85 * s1 * uKeyIntensity * uLightTint + 0.42 * s2 * uAmbientIntensity);
    } else {
        // Satin / matte dielectric: rear driver PCB solder mask, FR4 substrate edge, black IC epoxy, white SMD housing
        vec3 baseLin = srgbToLinear(vColor);
        float d1 = max(dot(N, L1), 0.0);
        float d2 = max(dot(N, L2), 0.0);
        vec3 H1 = normalize(V + L1);
        float spec = pow(max(dot(N, H1), 0.0), 26.0) * 0.16 * uKeyIntensity;
        color = baseLin * (0.34 * uAmbientIntensity + 0.68 * d1 * uKeyIntensity * uLightTint + 0.32 * d2 * uAmbientIntensity)
              + uLightTint * spec;
    }

    // Match main PCB filmic tone mapping
    color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
    color = linearToSrgb(clamp(color, 0.0, 1.0));
    FragColor = vec4(color, 1.0);
}
)GLSL";

static QVector3D colorTempToTint(int kelvin) {
    // 平滑色温曲线：2700K 暖钨丝 -> 5800K 标准日光白 -> 9000K 冷蓝天光
    const float k = qBound(2700.0f, float(kelvin), 9000.0f);
    if (k <= 5800.0f) {
        const float t = (k - 2700.0f) / 3100.0f;
        return QVector3D(1.0f, 0.76f + 0.23f * t, 0.48f + 0.49f * t);
    }
    const float t = (k - 5800.0f) / 3200.0f;
    return QVector3D(1.0f - 0.19f * t, 0.99f - 0.06f * t, 0.97f + 0.03f * t);
}

static float shortestAngleDelta(float fromDeg, float toDeg) {
    float diff = std::fmod(toDeg - fromDeg + 540.0f, 360.0f) - 180.0f;
    return diff;
}

// Separable 5-tap conformal Gaussian smoothing [1, 4, 6, 4, 1]/16 on heightfield
// Models the real physical meniscus of solder mask & UV ink flowing smoothly over 35um 1oz copper edges.
static void smoothHeightField(std::vector<float>& height, int w, int h, int passes) {
    if (w <= 2 || h <= 2 || passes <= 0) return;
    std::vector<float> tmp(height.size(), 0.0f);
    for (int pass = 0; pass < passes; ++pass) {
        // Horizontal pass
        for (int y = 0; y < h; ++y) {
            const float *src = height.data() + size_t(y) * size_t(w);
            float *dst = tmp.data() + size_t(y) * size_t(w);
            for (int x = 0; x < w; ++x) {
                const int xm2 = qMax(0, x - 2);
                const int xm1 = qMax(0, x - 1);
                const int xp1 = qMin(w - 1, x + 1);
                const int xp2 = qMin(w - 1, x + 2);
                dst[x] = (src[xm2] + 4.0f * src[xm1] + 6.0f * src[x] + 4.0f * src[xp1] + src[xp2]) * (1.0f / 16.0f);
            }
        }
        // Vertical pass
        for (int y = 0; y < h; ++y) {
            const float *rm2 = tmp.data() + size_t(qMax(0, y - 2)) * size_t(w);
            const float *rm1 = tmp.data() + size_t(qMax(0, y - 1)) * size_t(w);
            const float *r0  = tmp.data() + size_t(y) * size_t(w);
            const float *rp1 = tmp.data() + size_t(qMin(h - 1, y + 1)) * size_t(w);
            const float *rp2 = tmp.data() + size_t(qMin(h - 1, y + 2)) * size_t(w);
            float *dst = height.data() + size_t(y) * size_t(w);
            for (int x = 0; x < w; ++x) {
                dst[x] = (rm2[x] + 4.0f * rm1[x] + 6.0f * r0[x] + 4.0f * rp1[x] + rp2[x]) * (1.0f / 16.0f);
            }
        }
    }
}

static QImage resizeFor3D(const QImage& src, const QSize& targetSize, bool smooth) {
    if (src.isNull()) return QImage();
    if (src.size() == targetSize) return src.convertToFormat(QImage::Format_RGBA8888);
    return src.scaled(targetSize, Qt::IgnoreAspectRatio,
                      smooth ? Qt::SmoothTransformation : Qt::FastTransformation)
              .convertToFormat(QImage::Format_RGBA8888);
}

} // namespace

Pcb3DPreviewWidget::Pcb3DPreviewWidget(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(400, 400);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(false);
}

Pcb3DPreviewWidget::~Pcb3DPreviewWidget() {
    cleanupGL();
}

void Pcb3DPreviewWidget::setEmptyText(const QString& text) {
    m_emptyText = text;
    if (!m_hasBoard) update();
}

void Pcb3DPreviewWidget::cleanupGL() {
    if (!m_glInitialized) return;
    if (context()) {
        makeCurrent();
        auto deleteTex = [this](GLuint& tex) {
            if (tex) {
                glDeleteTextures(1, &tex);
                tex = 0;
            }
        };
        deleteTex(m_frontFace.albedoTex);
        deleteTex(m_frontFace.matTex);
        deleteTex(m_frontFace.emissiveTex);
        deleteTex(m_backFace.albedoTex);
        deleteTex(m_backFace.matTex);
        deleteTex(m_backFace.emissiveTex);
        m_vbo.destroy();
        m_vao.destroy();
        m_ledVbo.destroy();
        m_ledVao.destroy();
        m_bgVbo.destroy();
        m_bgVao.destroy();
        delete m_faceProgram; m_faceProgram = nullptr;
        delete m_edgeProgram; m_edgeProgram = nullptr;
        delete m_ledProgram;  m_ledProgram = nullptr;
        delete m_bgProgram;   m_bgProgram = nullptr;
        doneCurrent();
    }
    m_glInitialized = false;
    // 纹理已随上下文销毁，但 CPU 侧图像仍保留；标记为脏，重建上下文后必须重新上传，
    // 否则 uploadFaceTexturesIfNeeded 会因 dirty=false 跳过上传，3D 正反面永久不显示。
    m_frontFace.dirty = true;
    m_backFace.dirty = true;
}

void Pcb3DPreviewWidget::prepareFaceCpuTextures(const FaceInput& input, FaceGpuData& dst, bool isBackFace) {
    if (!input.valid || input.albedo.isNull()) {
        dst.albedoCpu = QImage();
        dst.matCpu = QImage();
        dst.emissiveCpu = QImage();
        dst.texSize = QSize();
        dst.dirty = false;
        return;
    }

    // Cap 3D texture dimension at 2048px on long edge so even 16MP inputs render at 60fps
    // while keeping crisp macro zoom detail for the 35um copper relief.
    const int kMaxTexDim = 2048;
    QSize targetSize = input.albedo.size();
    const int maxDim = qMax(targetSize.width(), targetSize.height());
    if (maxDim > kMaxTexDim) {
        const double scale = double(kMaxTexDim) / double(maxDim);
        targetSize = QSize(qMax(1, qRound(targetSize.width() * scale)),
                           qMax(1, qRound(targetSize.height() * scale)));
    }

    QImage albedo = resizeFor3D(input.albedo, targetSize, m_smoothSampling || input.colorSilk);
    QImage copper = input.copperMask.isNull() ? QImage() : resizeFor3D(input.copperMask, targetSize, false);
    QImage maskOpen = input.maskOpenMask.isNull() ? QImage() : resizeFor3D(input.maskOpenMask, targetSize, false);
    QImage silk = input.silkMask.isNull() ? QImage() : resizeFor3D(input.silkMask, targetSize, false);
    QImage emissive = input.emissiveGlow.isNull() ? QImage() : resizeFor3D(input.emissiveGlow, targetSize, true);

    if (input.mirrorU) {
        albedo = albedo.mirrored(true, false);
        if (!copper.isNull()) copper = copper.mirrored(true, false);
        if (!maskOpen.isNull()) maskOpen = maskOpen.mirrored(true, false);
        if (!silk.isNull()) silk = silk.mirrored(true, false);
        if (!emissive.isNull()) emissive = emissive.mirrored(true, false);
    }

    const int w = targetSize.width();
    const int h = targetSize.height();
    QImage matImg(w, h, QImage::Format_RGBA8888);
    QImage emImg(w, h, QImage::Format_RGBA8888);
    emImg.fill(Qt::black);

    std::vector<float> heightUm(size_t(w) * size_t(h), 0.0f);

    // Real physical PCB stackup heights above FR4 laminate surface (in microns, 0..80 um):
    // - Bare FR4 substrate: 0 um
    // - Solder mask over FR4: 22 um
    // - 1oz Copper foil: 35 um
    // - Exposed ENIG (35um Cu + 5um Ni/Au): 40 um
    // - Exposed OSP (35um Cu + 0.5um OSP): 35.5 um
    // - Exposed HASL (35um Cu + ~12um tin dome): 47 um
    // - Solder mask over 1oz Copper (35um Cu + 18um conformal mask): 53 um (+31um step!)
    // - Normal silkscreen ink: +14 um conformal on top of underlying layer
    // - UV color silkscreen ink: +18 um conformal on top of solder mask -> 71 um over Cu vs 40 um over FR4 (+31um!)
    const float exposedMetalUm = (m_finish == SurfaceFinish::HASL) ? 47.0f
                               : (m_finish == SurfaceFinish::OSP)  ? 35.5f
                               : 40.0f;

    const bool hasEmissive = !emissive.isNull();

    for (int y = 0; y < h; ++y) {
        const uchar *cRow = copper.isNull() ? nullptr : copper.constScanLine(y);
        const uchar *mRow = maskOpen.isNull() ? nullptr : maskOpen.constScanLine(y);
        const uchar *sRow = silk.isNull() ? nullptr : silk.constScanLine(y);
        const uchar *eRow = hasEmissive ? emissive.constScanLine(y) : nullptr;
        uchar *dstMat = matImg.scanLine(y);
        uchar *dstEm  = emImg.scanLine(y);
        float *hRow   = heightUm.data() + size_t(y) * size_t(w);

        for (int x = 0; x < w; ++x) {
            const int o = x * 4;
            const bool cOn = cRow ? (cRow[o] > 128) : false;
            const bool mOn = mRow ? (mRow[o] > 128) : false;
            const bool sOn = sRow ? (sRow[o] > 128) : false;

            quint8 matClass = 64; // Default: solder mask
            float zUm = 22.0f;

            if (input.isBacklitBack) {
                // Backlit mode Back face: Bottom_Mask open (mOn) = bare FR4 window (0 um); closed = solder mask (22 um)
                if (mOn) {
                    matClass = 0;   // Bare FR4
                    zUm = 0.0f;
                } else {
                    matClass = 64;  // Solder mask
                    zUm = 22.0f;
                }
            } else if (input.colorSilk) {
                // Color Silkscreen mode:
                // Exposed ENIG metal (copper && maskOpen) = metallic gold (40 um);
                // Bare FR-4 substrate (!copper && maskOpen) = bare fiberglass (0 um) — honored when user enables Bare Substrate Binding even in Color Silkscreen;
                // Everywhere else = UV color silkscreen (+18 um) conformal over solder mask (22 um on FR4 / 53 um on 1oz Cu)!
                if (cOn && mOn) {
                    matClass = 210; // Exposed ENIG metal
                    zUm = exposedMetalUm;
                } else if (!cOn && mOn) {
                    matClass = 0;   // Bare FR-4 substrate
                    zUm = 0.0f;
                } else {
                    matClass = 128; // Color silkscreen ink
                    zUm = (cOn ? 53.0f : 22.0f) + 18.0f; // 71 um over 1oz copper vs 40 um over FR4 (+31 um relief!)
                }
            } else {
                // Normal Silkscreen mode:
                if (cOn && mOn) {
                    matClass = 210; // Exposed metal (ENIG / HASL / OSP)
                    zUm = exposedMetalUm;
                } else if (!cOn && mOn && !sOn) {
                    matClass = 0;   // Bare FR4 substrate
                    zUm = 0.0f;
                } else if (sOn) {
                    matClass = 128; // Normal monochrome silkscreen ink (+14 um conformal)
                    if (cOn) {
                        zUm = 53.0f + 14.0f; // 67 um (copper beneath mask & silkscreen)
                    } else if (!mOn) {
                        zUm = 22.0f + 14.0f; // 36 um (silkscreen over solder mask)
                    } else {
                        zUm = 14.0f;         // 14 um (silkscreen over open mask on dark boards)
                    }
                } else {
                    matClass = 64;  // Solder mask (over 1oz copper or over FR4)
                    zUm = cOn ? 53.0f : 22.0f;
                }
            }

            hRow[x] = zUm;

            quint8 emStrength = 0;
            if (eRow) {
                const quint8 er = eRow[o + 0];
                const quint8 eg = eRow[o + 1];
                const quint8 eb = eRow[o + 2];
                const quint8 ea = eRow[o + 3];
                const int lum = qMax(int(er), qMax(int(eg), int(eb)));
                if (lum > 4 && ea > 4) {
                    emStrength = quint8(qBound(0, (lum * int(ea)) / 255, 255));
                    dstEm[o + 0] = er;
                    dstEm[o + 1] = eg;
                    dstEm[o + 2] = eb;
                    dstEm[o + 3] = 255;
                }
            }

            dstMat[o + 0] = matClass;
            dstMat[o + 1] = 0; // Filled after conformal smoothing below
            dstMat[o + 2] = cOn ? 255 : 0;
            dstMat[o + 3] = emStrength;
        }
    }

    // Seamless rim-bleed guard for 3D cut-through hole/slot & backlit back metal ring:
    // Because 3D geometry physically cuts out the hole/slot, filling its interior on the texture
    // with the exact rim material prevents bilinear dark-halo fringing at 10x macro zoom.
    // 以解析后的几何为准：自定义板框下孔可能因越界被禁用（依赖板框几何校验），
    // 此时 3D 不能再按原始配置开孔，否则 2D/导出说无孔而 3D 仍打孔。
    // 主线支持外置挂耳 / 长条圆角槽的带留边贴图，先按实际画作尺寸解析再缩放到贴图尺寸。
    BoardShape::PixelGeometry pg;
    if (m_boardShape.holeEnabled) {
        const QSize baseArt = input.artSize.isValid() && !input.artSize.isEmpty()
            ? input.artSize
            : (m_artSize.isValid() && !m_artSize.isEmpty() ? m_artSize : targetSize);
        pg = BoardShape::resolvePixelGeometry(m_boardShape, baseArt, isBackFace);
        if (pg.width > 0 && pg.height > 0 && (pg.width != w || pg.height != h)) {
            const double sx = double(w) / double(pg.width);
            const double sy = double(h) / double(pg.height);
            const double sAvg = 0.5 * (sx + sy);
            pg.holeCenter = QPointF(pg.holeCenter.x() * sx, pg.holeCenter.y() * sy);
            pg.holeRadius *= sAvg;
            pg.ringOuterRadius *= sAvg;
            pg.slotHalfSpan *= (pg.slotVertical ? sy : sx);
            pg.width = w;
            pg.height = h;
        }
    }
    if (pg.holeEnabled) {
        const double hcx = pg.holeCenter.x();
        const double hcy = pg.holeCenter.y();
        const double halfSpanX = pg.slotVertical ? 0.0 : pg.slotHalfSpan;
        const double halfSpanY = pg.slotVertical ? pg.slotHalfSpan : 0.0;
        const uchar mr = uchar(m_metalColor.red());
        const uchar mg = uchar(m_metalColor.green());
        const uchar mb = uchar(m_metalColor.blue());
        const int y0 = qMax(0, int(std::floor(hcy - pg.ringOuterRadius - halfSpanY - 2.0)));
        const int y1 = qMin(h - 1, int(std::ceil(hcy + pg.ringOuterRadius + halfSpanY + 2.0)));
        const int x0 = qMax(0, int(std::floor(hcx - pg.ringOuterRadius - halfSpanX - 2.0)));
        const int x1 = qMin(w - 1, int(std::ceil(hcx + pg.ringOuterRadius + halfSpanX + 2.0)));
        for (int y = y0; y <= y1; ++y) {
            uchar *aRow = albedo.scanLine(y);
            uchar *mRow = matImg.scanLine(y);
            float *hRow = heightUm.data() + size_t(y) * size_t(w);
            const double py = double(y) + 0.5;
            for (int x = x0; x <= x1; ++x) {
                const double px = double(x) + 0.5;
                const double d = BoardShape::holeCenterDist(pg, px, py);
                const int o = x * 4;
                if (d <= pg.ringOuterRadius && pg.metalRing) {
                    // Both metal ring & hole interior (cut away by 3D mesh) get clean metallic finish
                    if (d < pg.holeRadius || input.isBacklitBack) {
                        aRow[o + 0] = mr; aRow[o + 1] = mg; aRow[o + 2] = mb; aRow[o + 3] = 255;
                        mRow[o + 0] = 210;
                        mRow[o + 2] = 255;
                        hRow[x] = exposedMetalUm;
                    }
                } else if (d < pg.holeRadius) {
                    // NPTH: pull color/height from just outside the hole/slot rim so GL_LINEAR has zero dark fringe
                    double axisX = hcx, axisY = hcy;
                    if (pg.slotHalfSpan > 1e-4) {
                        if (pg.slotVertical) axisY = qBound(hcy - pg.slotHalfSpan, py, hcy + pg.slotHalfSpan);
                        else                 axisX = qBound(hcx - pg.slotHalfSpan, px, hcx + pg.slotHalfSpan);
                    }
                    const double rdx = px - axisX;
                    const double rdy = py - axisY;
                    const double ux = (d > 1e-4) ? (rdx / d) : (pg.slotVertical ? 1.0 : 0.0);
                    const double uy = (d > 1e-4) ? (rdy / d) : (pg.slotVertical ? 0.0 : 1.0);
                    const int sx = qBound(0, int(std::round(axisX + ux * (pg.holeRadius + 1.5))), w - 1);
                    const int sy = qBound(0, int(std::round(axisY + uy * (pg.holeRadius + 1.5))), h - 1);
                    const uchar *sa = albedo.constScanLine(sy) + sx * 4;
                    const uchar *sm = matImg.constScanLine(sy) + sx * 4;
                    aRow[o + 0] = sa[0]; aRow[o + 1] = sa[1]; aRow[o + 2] = sa[2]; aRow[o + 3] = 255;
                    mRow[o + 0] = sm[0];
                    mRow[o + 2] = sm[2];
                    hRow[x] = heightUm[size_t(sy) * size_t(w) + size_t(sx)];
                }
            }
        }
    }

    // Apply gentle 3-pass physical conformal smoothing (~1.8px meniscus radius) to heightfield
    // so copper/mask/silk steps have silky-smooth micro-bevel normals with zero diagonal stair-stepping.
    smoothHeightField(heightUm, w, h, 3);

    const float invMaxUm = 255.0f / 80.0f;
    for (int y = 0; y < h; ++y) {
        uchar *dstMat = matImg.scanLine(y);
        const float *hRow = heightUm.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            dstMat[x * 4 + 1] = quint8(qBound(0, int(std::round(hRow[x] * invMaxUm)), 255));
        }
    }

    dst.albedoCpu = albedo;
    dst.matCpu = matImg;
    dst.emissiveCpu = emImg;
    dst.texSize = targetSize;
    dst.colorSilk = input.colorSilk;
    dst.dirty = true;
}

void Pcb3DPreviewWidget::setBoardData(
    const FaceInput& front,
    const FaceInput& back,
    SurfaceFinish finish,
    const QColor& maskColor,
    const QColor& metalColor,
    const QColor& bareSubstrateColor,
    bool smoothSampling,
    const BoardShapeConfig& boardShape)
{
    m_finish = finish;
    m_maskColor = maskColor;
    m_metalColor = metalColor;
    m_bareColor = bareSubstrateColor;
    m_smoothSampling = smoothSampling;

    if (m_boardShape != boardShape) {
        m_boardShape = boardShape;
        m_geometryDirty = true;
    }

    if (!front.valid || front.albedo.isNull()) {
        clearBoard();
        return;
    }

    const QSize newArtSize = (front.artSize.isValid() && !front.artSize.isEmpty()) ? front.artSize : front.albedo.size();
    if (m_artSize != newArtSize) {
        m_artSize = newArtSize;
        m_geometryDirty = true;
    }

    const float newAspect = float(front.albedo.width()) / float(qMax(1, front.albedo.height()));
    if (std::abs(newAspect - m_aspect) > 1e-4f || !m_hasBoard) {
        m_aspect = qBound(0.15f, newAspect, 6.5f);
        if (m_aspect >= 1.0f) {
            m_halfW = 1.0f;
            m_halfH = 1.0f / m_aspect;
        } else {
            m_halfW = m_aspect;
            m_halfH = 1.0f;
        }
        // Standard 1.6mm FR4 thickness relative to ~100mm long board edge (2.0 world units)
        m_halfT = 0.016f;
        m_geometryDirty = true;
        m_ledGeometryDirty = true;
    }

    prepareFaceCpuTextures(front, m_frontFace, false);
    if (back.valid && !back.albedo.isNull()) {
        prepareFaceCpuTextures(back, m_backFace, true);
    } else {
        // Fallback: solid solder mask back face
        FaceInput fallbackBack;
        fallbackBack.valid = true;
        fallbackBack.isBacklitBack = true;
        fallbackBack.albedo = QImage(qMax(1, front.albedo.width() / 4), qMax(1, front.albedo.height() / 4), QImage::Format_RGB32);
        fallbackBack.albedo.fill(maskColor);
        fallbackBack.artSize = newArtSize;
        prepareFaceCpuTextures(fallbackBack, m_backFace, true);
    }

    m_hasBoard = true;
    update();
}

void Pcb3DPreviewWidget::setBackLedStrips(const QVector<LedStrip3D>& strips) {
    m_ledStrips3D = strips;
    m_ledGeometryDirty = true;
    update();
}

void Pcb3DPreviewWidget::setLightingSettings(const LightingSettings& settings) {
    m_lighting = settings;
    m_lighting.keyIntensityPct     = qBound(0, m_lighting.keyIntensityPct, 200);
    m_lighting.fillIntensityPct    = qBound(0, m_lighting.fillIntensityPct, 200);
    m_lighting.rimIntensityPct     = qBound(0, m_lighting.rimIntensityPct, 200);
    m_lighting.lightAzimuthDeg     = qBound(-180, m_lighting.lightAzimuthDeg, 180);
    m_lighting.lightElevationDeg   = qBound(5, m_lighting.lightElevationDeg, 85);
    m_lighting.colorTempK          = qBound(2700, m_lighting.colorTempK, 9000);
    m_lighting.ambientIntensityPct = qBound(0, m_lighting.ambientIntensityPct, 200);
    m_lighting.envIntensityPct     = qBound(0, m_lighting.envIntensityPct, 200);
    m_lighting.envRotationDeg      = qBound(-180, m_lighting.envRotationDeg, 180);
    m_lighting.ambientTempK        = qBound(3000, m_lighting.ambientTempK, 9000);
    m_lighting.metalReflectPct     = qBound(0, m_lighting.metalReflectPct, 200);
    m_lighting.metalGlossPct       = qBound(0, m_lighting.metalGlossPct, 100);
    m_lighting.maskReflectPct      = qBound(0, m_lighting.maskReflectPct, 200);
    m_lighting.maskGlossPct        = qBound(0, m_lighting.maskGlossPct, 100);
    m_lighting.silkReflectPct      = qBound(0, m_lighting.silkReflectPct, 200);
    m_lighting.silkGlossPct        = qBound(0, m_lighting.silkGlossPct, 100);
    m_lighting.bareReflectPct      = qBound(0, m_lighting.bareReflectPct, 200);
    m_lighting.bareGlossPct        = qBound(0, m_lighting.bareGlossPct, 100);
    m_lighting.ledBacklightGainPct = qBound(50, m_lighting.ledBacklightGainPct, 300);
    m_lighting.autoDimLevelPct     = qBound(10, m_lighting.autoDimLevelPct, 90);
    m_lighting.exposurePct         = qBound(50, m_lighting.exposurePct, 200);
    m_lighting.reliefStrengthPct   = qBound(0, m_lighting.reliefStrengthPct, 200);
    m_lighting.bgBrightnessPct     = qBound(0, m_lighting.bgBrightnessPct, 200);
    m_lightAzimuth = float(m_lighting.lightAzimuthDeg);
    m_lightElevation = float(m_lighting.lightElevationDeg);
    update();
}

Pcb3DPreviewWidget::LightingSettings Pcb3DPreviewWidget::lightingSettings() const {
    LightingSettings s = m_lighting;
    s.lightAzimuthDeg = qBound(-180, qRound(m_lightAzimuth), 180);
    s.lightElevationDeg = qBound(5, qRound(m_lightElevation), 85);
    return s;
}

void Pcb3DPreviewWidget::clearBoard() {
    m_hasBoard = false;
    m_ledStrips3D.clear();
    m_ledVertexCount = 0;
    m_ledGeometryDirty = false;
    m_frontFace.albedoCpu = QImage();
    m_frontFace.matCpu = QImage();
    m_frontFace.emissiveCpu = QImage();
    m_frontFace.dirty = false;
    m_backFace.albedoCpu = QImage();
    m_backFace.matCpu = QImage();
    m_backFace.emissiveCpu = QImage();
    m_backFace.dirty = false;
    update();
}

void Pcb3DPreviewWidget::startCameraAnimation(float targetYaw, float targetPitch, float targetDist, const QVector2D& targetPan) {
    if (m_cameraAnim) {
        m_cameraAnim->stop();
        m_cameraAnim->deleteLater();
        m_cameraAnim = nullptr;
    }
    const float startYaw = m_yaw;
    const float deltaYaw = shortestAngleDelta(startYaw, targetYaw);
    const float startPitch = m_pitch;
    const float startDist = m_distance;
    const QVector2D startPan = m_pan;

    m_cameraAnim = new QVariantAnimation(this);
    m_cameraAnim->setDuration(320);
    m_cameraAnim->setStartValue(0.0f);
    m_cameraAnim->setEndValue(1.0f);
    m_cameraAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_cameraAnim, &QVariantAnimation::valueChanged, this,
            [this, startYaw, deltaYaw, startPitch, targetPitch, startDist, targetDist, startPan, targetPan](const QVariant& val) {
        const float t = val.toFloat();
        m_yaw = startYaw + deltaYaw * t;
        m_pitch = startPitch + (targetPitch - startPitch) * t;
        m_distance = startDist + (targetDist - startDist) * t;
        m_pan = startPan + (targetPan - startPan) * t;
        update();
    });
    connect(m_cameraAnim, &QVariantAnimation::finished, this, [this]() {
        if (m_cameraAnim) {
            m_cameraAnim->deleteLater();
            m_cameraAnim = nullptr;
        }
    });
    m_cameraAnim->start();
}

void Pcb3DPreviewWidget::animateToFront() {
    startCameraAnimation(16.0f, -12.0f, 3.05f, QVector2D(0.0f, 0.0f));
}

void Pcb3DPreviewWidget::animateToBack() {
    startCameraAnimation(196.0f, -12.0f, 3.05f, QVector2D(0.0f, 0.0f));
}

void Pcb3DPreviewWidget::resetCamera(bool animate) {
    if (animate) {
        startCameraAnimation(20.0f, -15.0f, 3.15f, QVector2D(0.0f, 0.0f));
    } else {
        if (m_cameraAnim) {
            m_cameraAnim->stop();
            m_cameraAnim->deleteLater();
            m_cameraAnim = nullptr;
        }
        m_yaw = 20.0f;
        m_pitch = -15.0f;
        m_distance = 3.15f;
        m_pan = QVector2D(0.0f, 0.0f);
        m_lightAzimuth = float(m_lighting.lightAzimuthDeg);
        m_lightElevation = float(m_lighting.lightElevationDeg);
        update();
    }
}

void Pcb3DPreviewWidget::setCameraAngles(float yawDeg, float pitchDeg, float distance, const QVector2D& pan) {
    if (m_cameraAnim) {
        m_cameraAnim->stop();
        m_cameraAnim->deleteLater();
        m_cameraAnim = nullptr;
    }
    m_yaw = yawDeg;
    m_pitch = qBound(-85.0f, pitchDeg, 85.0f);
    m_distance = qBound(0.28f, distance, 10.0f);
    m_pan = pan;
    update();
}

void Pcb3DPreviewWidget::initializeGL() {
    initializeOpenGLFunctions();
    m_glInitialized = true;
    m_glFailed = false;
    m_glErrorText.clear();

    auto buildProg = [this](const char *vs, const char *fs, const char *name) -> QOpenGLShaderProgram* {
        auto *prog = new QOpenGLShaderProgram(this);
        if (!prog->addShaderFromSourceCode(QOpenGLShader::Vertex, vs)) {
            m_glErrorText = QStringLiteral("%1 VS: %2").arg(QString::fromLatin1(name), prog->log());
            delete prog;
            return nullptr;
        }
        if (!prog->addShaderFromSourceCode(QOpenGLShader::Fragment, fs)) {
            m_glErrorText = QStringLiteral("%1 FS: %2").arg(QString::fromLatin1(name), prog->log());
            delete prog;
            return nullptr;
        }
        if (!prog->link()) {
            m_glErrorText = QStringLiteral("%1 Link: %2").arg(QString::fromLatin1(name), prog->log());
            delete prog;
            return nullptr;
        }
        return prog;
    };

    const QByteArray faceFragSrc = QByteArray(kFaceFragmentShader) + QByteArray(kFaceFragmentShaderPart2);
    m_bgProgram   = buildProg(kBgVertexShader,   kBgFragmentShader,   "BG");
    m_faceProgram = buildProg(kFaceVertexShader, faceFragSrc.constData(), "Face");
    m_edgeProgram = buildProg(kEdgeVertexShader, kEdgeFragmentShader, "Edge");
    m_ledProgram  = buildProg(kLedVertexShader,  kLedFragmentShader,  "LED");
    if (!m_bgProgram || !m_faceProgram || !m_edgeProgram || !m_ledProgram) {
        m_glFailed = true;
        return;
    }

    // Background fullscreen quad
    const float bgVerts[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f,  1.0f
    };
    m_bgVao.create();
    m_bgVao.bind();
    m_bgVbo.create();
    m_bgVbo.bind();
    m_bgVbo.allocate(bgVerts, sizeof(bgVerts));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    m_bgVbo.release();
    m_bgVao.release();

    // Board mesh VAO/VBO (36 vertices: Front 6, Back 6, 4 Edges * 6 = 24)
    m_vao.create();
    m_vbo.create();
    m_ledVao.create();
    m_ledVbo.create();
    m_geometryDirty = true;
    m_ledGeometryDirty = true;
    buildBoardGeometry();
    buildLedStripsGeometry();

    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &Pcb3DPreviewWidget::cleanupGL, Qt::DirectConnection);
}

void Pcb3DPreviewWidget::buildBoardGeometry() {
    if (!m_glInitialized || m_glFailed) return;
    const float W = m_halfW;
    const float H = m_halfH;
    const float T = m_halfT;
    const float shortHalf = qMin(W, H);
    const float R = qBound(0.0f, (qBound(0, m_boardShape.cornerRadiusPct, 50) / 100.0f) * (2.0f * shortHalf), shortHalf - 1e-4f);

    // Exact analytic ray intersection from interior point (ox, oy) along unit direction (dx, dy)
    // to the rounded-rectangle boundary [-W..W] x [-H..H] with corner radius R.
    auto rayHitOuter = [&](float ox, float oy, float dx, float dy, QVector2D& outPos, QVector2D& outNorm) {
        float tMax = 1e9f;
        if (std::abs(dx) > 1e-7f) {
            const float tx = ((dx > 0.0f ? W : -W) - ox) / dx;
            if (tx > 0.0f && tx < tMax) tMax = tx;
        }
        if (std::abs(dy) > 1e-7f) {
            const float ty = ((dy > 0.0f ? H : -H) - oy) / dy;
            if (ty > 0.0f && ty < tMax) tMax = ty;
        }
        float tHit = tMax;
        float px = ox + tHit * dx;
        float py = oy + tHit * dy;

        auto worldSdf = [&](float x, float y) -> double {
            return BoardShape::roundedRectSdf(double(x + W), double(H - y), double(2.0f * W), double(2.0f * H), double(R));
        };

        if (R > 1e-4f && worldSdf(px, py) > 1e-5) {
            // Analytic corner arc hit + bisection fallback for guaranteed machine precision
            const float cx = (px >= 0.0f) ? (W - R) : -(W - R);
            const float cy = (py >= 0.0f) ? (H - R) : -(H - R);
            const float ex = ox - cx;
            const float ey = oy - cy;
            const float b = ex * dx + ey * dy;
            const float c = ex * ex + ey * ey - R * R;
            const float disc = b * b - c;
            bool analyticOk = false;
            if (disc >= 0.0f) {
                const float tc = -b + std::sqrt(disc);
                if (tc > 0.0f && tc <= tMax + 1e-4f) {
                    const float txp = ox + tc * dx;
                    const float typ = oy + tc * dy;
                    if (std::abs(worldSdf(txp, typ)) < 1e-4) {
                        tHit = tc;
                        px = txp;
                        py = typ;
                        analyticOk = true;
                    }
                }
            }
            if (!analyticOk) {
                float lo = 0.0f, hi = tMax;
                for (int it = 0; it < 20; ++it) {
                    const float mid = 0.5f * (lo + hi);
                    if (worldSdf(ox + mid * dx, oy + mid * dy) > 0.0) hi = mid;
                    else lo = mid;
                }
                tHit = 0.5f * (lo + hi);
                px = ox + tHit * dx;
                py = oy + tHit * dy;
            }
        }

        outPos = QVector2D(px, py);
        if (R > 1e-4f && std::abs(px) > (W - R - 1e-3f) && std::abs(py) > (H - R - 1e-3f)) {
            const float cx = (px >= 0.0f) ? (W - R) : -(W - R);
            const float cy = (py >= 0.0f) ? (H - R) : -(H - R);
            QVector2D n(px - cx, py - cy);
            outNorm = n.lengthSquared() > 1e-8f ? n.normalized() : QVector2D(dx, dy).normalized();
        } else {
            const float dR = std::abs(W - px);
            const float dL = std::abs(-W - px);
            const float dT = std::abs(H - py);
            const float dB = std::abs(-H - py);
            const float m = qMin(qMin(dR, dL), qMin(dT, dB));
            if (m == dR) outNorm = QVector2D(1.0f, 0.0f);
            else if (m == dL) outNorm = QVector2D(-1.0f, 0.0f);
            else if (m == dT) outNorm = QVector2D(0.0f, 1.0f);
            else outNorm = QVector2D(0.0f, -1.0f);
        }
    };

    // Build canonical rounded-rectangle perimeter points (CCW)
    QVector<QVector2D> canonicalOuter;
    const int cornerSegs = (R > 1e-4f) ? 16 : 1;
    if (R > 1e-4f) {
        const float cx[4] = { W - R, -(W - R), -(W - R),  W - R };
        const float cy[4] = { H - R,  H - R,   -(H - R), -(H - R) };
        const float a0[4] = { 0.0f,  90.0f,    180.0f,   270.0f };
        for (int c = 0; c < 4; ++c) {
            for (int s = 0; s <= cornerSegs; ++s) {
                const float deg = a0[c] + 90.0f * (float(s) / float(cornerSegs));
                const float rad = qDegreesToRadians(deg);
                const QVector2D pt(cx[c] + R * std::cos(rad), cy[c] + R * std::sin(rad));
                if (canonicalOuter.isEmpty() || (pt - canonicalOuter.last()).lengthSquared() > 1e-8f) {
                    canonicalOuter.append(pt);
                }
            }
        }
        if (canonicalOuter.size() > 1 && (canonicalOuter.first() - canonicalOuter.last()).lengthSquared() < 1e-8f) {
            canonicalOuter.removeLast();
        }
    } else {
        canonicalOuter << QVector2D(W, H) << QVector2D(-W, H) << QVector2D(-W, -H) << QVector2D(W, -H);
    }

    const bool useCustomPoly = m_boardShape.hasCustomOutline();
    // 与 2D/导出/贴图一致：以 resolvePixelGeometry 的结论为准。
    // 自定义板框下孔 / 长条槽可能被判越界而禁用，此时 3D 不得再打孔、也不得参与轮廓桥接，
    // 否则 2D 预览与导出说“无孔”，3D 却打孔并可能产生自交多边形。
    // 使用与后续轮廓构造相同的参考画作尺寸解析一次，供孔位 / 耳切判定共用。
    const QSize refArtSize = (m_artSize.isValid() && !m_artSize.isEmpty())
        ? m_artSize
        : (m_frontFace.texSize.isValid() && !m_frontFace.texSize.isEmpty()
            ? m_frontFace.texSize
            : QSize(1000, qMax(100, int(std::round(1000.0f / qMax(0.15f, m_aspect))))));
    const BoardShape::PixelGeometry resolvedHoleGeom = BoardShape::resolvePixelGeometry(m_boardShape, refArtSize, false);
    const bool hasHole = m_boardShape.holeEnabled && resolvedHoleGeom.holeEnabled;
    const bool useEarClipPoly = useCustomPoly
        || (hasHole && resolvedHoleGeom.holeExternalTab)
        || (hasHole && resolvedHoleGeom.holeShape == BoardShapeConfig::Slot);
    float hx = 0.0f, hy = 0.0f, hr = 0.0f;
    if (hasHole && !useEarClipPoly) {
        hr = qBound(0.008f, (qBound(2, m_boardShape.holeDiameterPct, 25) / 200.0f) * (2.0f * shortHalf), shortHalf * 0.45f);
        const float uHole = qBound(0, m_boardShape.holePosXPct, 100) / 100.0f;
        const float vHole = qBound(0, m_boardShape.holePosYPct, 100) / 100.0f;
        const float pad = qMin(hr + 0.004f, shortHalf * 0.48f);
        hx = qBound(-W + pad, -W + uHole * (2.0f * W), W - pad);
        hy = qBound(-H + pad,  H - vHole * (2.0f * H), H - pad);

        // Pull inward toward origin only if custom hole position would break out of a large rounded corner
        const double minWall = double(hr) + 0.004 * double(2.0f * shortHalf);
        auto safeMargin = [&](float x, float y) -> double {
            return -BoardShape::roundedRectSdf(double(x + W), double(H - y), double(2.0f * W), double(2.0f * H), double(R));
        };
        if (safeMargin(hx, hy) < minWall) {
            float lo = 0.0f, hi = 1.0f;
            for (int it = 0; it < 18; ++it) {
                const float mid = 0.5f * (lo + hi);
                if (safeMargin(hx * mid, hy * mid) >= minWall) lo = mid;
                else hi = mid;
            }
            hx *= lo;
            hy *= lo;
        }
    }

    // 简单多边形耳切三角剖分（支持任意凹凸 DXF 外轮廓、外置挂耳以及镂空圆孔/长条圆角开槽）
    auto signedArea2 = [](const QVector<QVector2D>& poly) -> double {
        double a = 0.0;
        const int n = poly.size();
        for (int i = 0; i < n; ++i) {
            const QVector2D& p = poly[i];
            const QVector2D& q = poly[(i + 1) % n];
            a += double(p.x()) * double(q.y()) - double(q.x()) * double(p.y());
        }
        return a;
    };
    auto earClipTriangulate = [](const QVector<QVector2D>& poly) -> QVector<int> {
        QVector<int> tris;
        const int n = poly.size();
        if (n < 3) return tris;
        QVector<int> idx;
        idx.reserve(n);
        for (int i = 0; i < n; ++i) idx.append(i);
        auto cross2 = [](const QVector2D& a, const QVector2D& b, const QVector2D& c) -> double {
            return double(b.x() - a.x()) * double(c.y() - a.y()) - double(b.y() - a.y()) * double(c.x() - a.x());
        };
        auto ptInTri = [&](const QVector2D& p, const QVector2D& a, const QVector2D& b, const QVector2D& c) -> bool {
            const double c1 = cross2(a, b, p);
            const double c2 = cross2(b, c, p);
            const double c3 = cross2(c, a, p);
            return (c1 >= -1e-7 && c2 >= -1e-7 && c3 >= -1e-7);
        };
        int guard = n * 4 + 32;
        while (idx.size() > 3 && guard-- > 0) {
            bool clipped = false;
            const int m = idx.size();
            for (int i = 0; i < m; ++i) {
                const int i0 = idx[(i + m - 1) % m];
                const int i1 = idx[i];
                const int i2 = idx[(i + 1) % m];
                const QVector2D& a = poly[i0];
                const QVector2D& b = poly[i1];
                const QVector2D& c = poly[i2];
                if (cross2(a, b, c) <= 1e-8) continue;
                bool anyInside = false;
                for (int k = 0; k < m; ++k) {
                    const int ik = idx[k];
                    if (ik == i0 || ik == i1 || ik == i2) continue;
                    const QVector2D& p = poly[ik];
                    if ((p - a).lengthSquared() < 1e-10f || (p - b).lengthSquared() < 1e-10f || (p - c).lengthSquared() < 1e-10f) continue;
                    if (ptInTri(p, a, b, c)) { anyInside = true; break; }
                }
                if (!anyInside) {
                    tris.append(i0); tris.append(i1); tris.append(i2);
                    idx.removeAt(i);
                    clipped = true;
                    break;
                }
            }
            if (!clipped) {
                // 退化兜底：切一个最不坏的三角形防止死循环
                tris.append(idx[0]); tris.append(idx[1]); tris.append(idx[2]);
                idx.removeAt(1);
            }
        }
        if (idx.size() == 3) {
            tris.append(idx[0]); tris.append(idx[1]); tris.append(idx[2]);
        }
        return tris;
    };

    QVector<QVector2D> outerPts;
    QVector<QVector2D> outerNorms;
    QVector<QVector2D> innerPts;
    QVector<QVector2D> innerNorms;
    QVector<QVector2D> customFacePoly;
    QVector<int> customFaceTris;

    if (useEarClipPoly) {
        const BoardShape::PixelGeometry& pg = resolvedHoleGeom;
        const QPolygonF unifiedPoly = BoardShape::buildUnifiedOutlinePolygon(m_boardShape, refArtSize, false);
        const double invW = (pg.width > 0) ? (1.0 / double(pg.width)) : 0.001;
        const double invH = (pg.height > 0) ? (1.0 / double(pg.height)) : 0.001;

        outerPts.reserve(unifiedPoly.size());
        for (const QPointF& pp : unifiedPoly) {
            const float wx = -W + float(pp.x() * invW) * (2.0f * W);
            const float wy =  H - float(pp.y() * invH) * (2.0f * H);
            const QVector2D pt(wx, wy);
            if (outerPts.isEmpty() || (pt - outerPts.last()).lengthSquared() > 1e-8f) {
                outerPts.append(pt);
            }
        }
        if (outerPts.size() > 1 && (outerPts.first() - outerPts.last()).lengthSquared() < 1e-8f) {
            outerPts.removeLast();
        }
        if (signedArea2(outerPts) < 0.0) {
            std::reverse(outerPts.begin(), outerPts.end());
        }
        outerNorms.reserve(outerPts.size());
        for (int i = 0; i < outerPts.size(); ++i) {
            const QVector2D e = outerPts[(i + 1) % outerPts.size()] - outerPts[i];
            QVector2D n(e.y(), -e.x());
            outerNorms.append(n.lengthSquared() > 1e-10f ? n.normalized() : QVector2D(1.0f, 0.0f));
        }

        customFacePoly = outerPts;
        if (hasHole) {
            const QPolygonF holePxPoly = BoardShape::buildHolePolygon(pg, 48);
            QVector<QVector2D> holeCcw;
            holeCcw.reserve(holePxPoly.size());
            for (const QPointF& hp : holePxPoly) {
                const float wx = -W + float(hp.x() * invW) * (2.0f * W);
                const float wy =  H - float(hp.y() * invH) * (2.0f * H);
                const QVector2D pt(wx, wy);
                if (holeCcw.isEmpty() || (pt - holeCcw.last()).lengthSquared() > 1e-8f) {
                    holeCcw.append(pt);
                }
            }
            if (holeCcw.size() > 1 && (holeCcw.first() - holeCcw.last()).lengthSquared() < 1e-8f) {
                holeCcw.removeLast();
            }
            if (signedArea2(holeCcw) < 0.0) {
                std::reverse(holeCcw.begin(), holeCcw.end());
            }
            if (holeCcw.size() >= 3) {
                innerPts = holeCcw;
                innerNorms.reserve(innerPts.size());
                for (int k = 0; k < innerPts.size(); ++k) {
                    const QVector2D e = innerPts[(k + 1) % innerPts.size()] - innerPts[k];
                    // innerPts 为 CCW，指向孔内部中心的法线为 (-e.y, e.x)
                    QVector2D n(-e.y(), e.x());
                    innerNorms.append(n.lengthSquared() > 1e-10f ? n.normalized() : QVector2D(1.0f, 0.0f));
                }

                // 搭桥用顺时针序列
                QVector<QVector2D> holeCw = holeCcw;
                std::reverse(holeCw.begin(), holeCw.end());

                int bestOut = 0;
                int bestHole = 0;
                float bestD2 = std::numeric_limits<float>::max();
                for (int i = 0; i < outerPts.size(); ++i) {
                    for (int k = 0; k < holeCw.size(); ++k) {
                        const float d2 = (outerPts[i] - holeCw[k]).lengthSquared();
                        if (d2 < bestD2) {
                            bestD2 = d2;
                            bestOut = i;
                            bestHole = k;
                        }
                    }
                }
                QVector<QVector2D> merged;
                merged.reserve(outerPts.size() + holeCw.size() + 2);
                for (int i = 0; i <= bestOut; ++i) merged.append(outerPts[i]);
                for (int step = 0; step < holeCw.size(); ++step) {
                    merged.append(holeCw[(bestHole + step) % holeCw.size()]);
                }
                merged.append(holeCw[bestHole]);
                merged.append(outerPts[bestOut]);
                for (int i = bestOut + 1; i < outerPts.size(); ++i) merged.append(outerPts[i]);
                customFacePoly = merged;
            }
        }
        customFaceTris = earClipTriangulate(customFacePoly);
    } else if (hasHole) {
        // Star-shaped convex decomposition centered at (hx, hy):
        // Merge exact rounded-rect corner angles + 56 uniform hole-circle angles -> 100% watertight, zero cracks!
        std::vector<float> angles;
        angles.reserve(size_t(canonicalOuter.size()) + 64);
        for (const QVector2D& p : canonicalOuter) {
            float a = std::atan2(p.y() - hy, p.x() - hx);
            if (a < 0.0f) a += float(2.0 * M_PI);
            angles.push_back(a);
        }
        const int holeSegs = 56;
        for (int k = 0; k < holeSegs; ++k) {
            angles.push_back(float(2.0 * M_PI * k / holeSegs));
        }
        std::sort(angles.begin(), angles.end());
        std::vector<float> uniq;
        uniq.reserve(angles.size());
        for (float a : angles) {
            if (uniq.empty() || (a - uniq.back()) > 0.003f) uniq.push_back(a);
        }
        if (uniq.size() > 1 && (float(2.0 * M_PI) - uniq.back() + uniq.front()) < 0.003f) {
            uniq.pop_back();
        }

        outerPts.reserve(int(uniq.size()));
        outerNorms.reserve(int(uniq.size()));
        innerPts.reserve(int(uniq.size()));
        innerNorms.reserve(int(uniq.size()));

        for (float a : uniq) {
            const float dx = std::cos(a);
            const float dy = std::sin(a);
            QVector2D po, no;
            rayHitOuter(hx, hy, dx, dy, po, no);
            outerPts.append(po);
            outerNorms.append(no);
            innerPts.append(QVector2D(hx + hr * dx, hy + hr * dy));
            innerNorms.append(QVector2D(-dx, -dy)); // Inward radial normal for hole cylinder barrel
        }
    } else {
        outerPts = canonicalOuter;
        outerNorms.reserve(outerPts.size());
        for (const QVector2D& p : outerPts) {
            QVector2D dummyPos, no;
            const QVector2D dir = p.normalized();
            rayHitOuter(0.0f, 0.0f, dir.x(), dir.y(), dummyPos, no);
            outerNorms.append(no);
        }
    }

    std::vector<Vertex3D> verts;
    verts.reserve(size_t(outerPts.size()) * 24 + size_t(customFaceTris.size()) * 2 + 64);

    auto makeFrontVert = [&](const QVector2D& p) -> Vertex3D {
        const float u = (p.x() + W) / (2.0f * W);
        const float v = (H - p.y()) / (2.0f * H);
        return {p.x(), p.y(), T, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, u, v};
    };
    auto makeBackVert = [&](const QVector2D& p) -> Vertex3D {
        const float u = (W - p.x()) / (2.0f * W);
        const float v = (H - p.y()) / (2.0f * H);
        return {p.x(), p.y(), -T, 0.0f, 0.0f, -1.0f, -1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, u, v};
    };

    const int K = outerPts.size();

    // 1. Front face (+Z, CCW)
    m_cachedOuterPts2D = outerPts;
    m_cachedFaceTris2D.clear();
    m_frontStart = int(verts.size());
    if (useEarClipPoly) {
        m_cachedFaceTris2D.reserve(customFaceTris.size());
        for (int i = 0; i + 2 < customFaceTris.size(); i += 3) {
            const QVector2D& a = customFacePoly[customFaceTris[i]];
            const QVector2D& b = customFacePoly[customFaceTris[i + 1]];
            const QVector2D& c = customFacePoly[customFaceTris[i + 2]];
            m_cachedFaceTris2D.append(a); m_cachedFaceTris2D.append(b); m_cachedFaceTris2D.append(c);
            verts.push_back(makeFrontVert(a));
            verts.push_back(makeFrontVert(b));
            verts.push_back(makeFrontVert(c));
        }
    } else if (hasHole) {
        m_cachedFaceTris2D.reserve(K * 6);
        for (int i = 0; i < K; ++i) {
            const int j = (i + 1) % K;
            const QVector2D& i0 = innerPts[i];
            const QVector2D& o0 = outerPts[i];
            const QVector2D& o1 = outerPts[j];
            const QVector2D& i1 = innerPts[j];
            m_cachedFaceTris2D.append(i0); m_cachedFaceTris2D.append(o0); m_cachedFaceTris2D.append(o1);
            m_cachedFaceTris2D.append(i0); m_cachedFaceTris2D.append(o1); m_cachedFaceTris2D.append(i1);
            const Vertex3D in0  = makeFrontVert(i0);
            const Vertex3D out0 = makeFrontVert(o0);
            const Vertex3D out1 = makeFrontVert(o1);
            const Vertex3D in1  = makeFrontVert(i1);
            verts.push_back(in0);  verts.push_back(out0); verts.push_back(out1);
            verts.push_back(in0);  verts.push_back(out1); verts.push_back(in1);
        }
    } else {
        m_cachedFaceTris2D.reserve(K * 3);
        const QVector2D c0(0.0f, 0.0f);
        const Vertex3D center = makeFrontVert(c0);
        for (int i = 0; i < K; ++i) {
            const int j = (i + 1) % K;
            m_cachedFaceTris2D.append(c0); m_cachedFaceTris2D.append(outerPts[i]); m_cachedFaceTris2D.append(outerPts[j]);
            verts.push_back(center);
            verts.push_back(makeFrontVert(outerPts[i]));
            verts.push_back(makeFrontVert(outerPts[j]));
        }
    }
    m_frontCount = int(verts.size()) - m_frontStart;

    // 2. Back face (-Z, CCW when viewed from -Z)
    m_backStart = int(verts.size());
    if (useEarClipPoly) {
        for (int i = 0; i + 2 < customFaceTris.size(); i += 3) {
            verts.push_back(makeBackVert(customFacePoly[customFaceTris[i]]));
            verts.push_back(makeBackVert(customFacePoly[customFaceTris[i + 2]]));
            verts.push_back(makeBackVert(customFacePoly[customFaceTris[i + 1]]));
        }
    } else if (hasHole) {
        for (int i = 0; i < K; ++i) {
            const int j = (i + 1) % K;
            const Vertex3D in0  = makeBackVert(innerPts[i]);
            const Vertex3D out0 = makeBackVert(outerPts[i]);
            const Vertex3D out1 = makeBackVert(outerPts[j]);
            const Vertex3D in1  = makeBackVert(innerPts[j]);
            verts.push_back(in0);  verts.push_back(out1); verts.push_back(out0);
            verts.push_back(in0);  verts.push_back(in1);  verts.push_back(out1);
        }
    } else {
        const Vertex3D center = makeBackVert(QVector2D(0.0f, 0.0f));
        for (int i = 0; i < K; ++i) {
            const int j = (i + 1) % K;
            verts.push_back(center);
            verts.push_back(makeBackVert(outerPts[j]));
            verts.push_back(makeBackVert(outerPts[i]));
        }
    }
    m_backCount = int(verts.size()) - m_backStart;

    // 3. Outer watertight FR4 perimeter wall (follows exact rounded corners!)
    m_outerEdgeStart = int(verts.size());
    float perimAcc = 0.0f;
    for (int i = 0; i < K; ++i) {
        const int j = (i + 1) % K;
        const QVector2D p0 = outerPts[i];
        const QVector2D p1 = outerPts[j];
        const float segLen = (p1 - p0).length();
        const float u0 = perimAcc * 0.25f;
        const float u1 = (perimAcc + segLen) * 0.25f;
        perimAcc += segLen;

        // Straight sides use sharp flat facet normal; rounded corners use smooth radial normal
        QVector2D n0 = outerNorms[i];
        QVector2D n1 = outerNorms[j];
        if (useEarClipPoly || R <= 1e-4f || QVector2D::dotProduct(n0, n1) < 0.7f) {
            QVector2D d = p1 - p0;
            QVector2D flatN(d.y(), -d.x());
            if (flatN.lengthSquared() > 1e-8f) {
                flatN.normalize();
                n0 = n1 = flatN;
            }
        }
        auto mkEdge = [](const QVector2D& p, float z, const QVector2D& n, float u, float v) -> Vertex3D {
            return {p.x(), p.y(), z, n.x(), n.y(), 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, u, v};
        };
        const Vertex3D f0 = mkEdge(p0,  T, n0, u0, 0.0f);
        const Vertex3D b0 = mkEdge(p0, -T, n0, u0, 1.0f);
        const Vertex3D b1 = mkEdge(p1, -T, n1, u1, 1.0f);
        const Vertex3D f1 = mkEdge(p1,  T, n1, u1, 0.0f);
        verts.push_back(f0); verts.push_back(b0); verts.push_back(b1);
        verts.push_back(f0); verts.push_back(b1); verts.push_back(f1);
    }
    m_outerEdgeCount = int(verts.size()) - m_outerEdgeStart;

    // 4. Inner cylindrical through-hole barrel wall (PTH metallic or NPTH FR4)
    m_holeWallStart = int(verts.size());
    if (hasHole) {
        const int KH = innerPts.size();
        float holeAcc = 0.0f;
        for (int i = 0; i < KH; ++i) {
            const int j = (i + 1) % KH;
            const QVector2D p0 = innerPts[i];
            const QVector2D p1 = innerPts[j];
            const float segLen = (p1 - p0).length();
            const float u0 = holeAcc;
            const float u1 = holeAcc + segLen;
            holeAcc += segLen;

            auto mkHole = [](const QVector2D& p, float z, const QVector2D& n, float u, float v) -> Vertex3D {
                return {p.x(), p.y(), z, n.x(), n.y(), 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, u, v};
            };
            const Vertex3D f0 = mkHole(p0,  T, innerNorms[i], u0, 0.0f);
            const Vertex3D f1 = mkHole(p1,  T, innerNorms[j], u1, 0.0f);
            const Vertex3D b1 = mkHole(p1, -T, innerNorms[j], u1, 1.0f);
            const Vertex3D b0 = mkHole(p0, -T, innerNorms[i], u0, 1.0f);
            verts.push_back(f0); verts.push_back(f1); verts.push_back(b1);
            verts.push_back(f0); verts.push_back(b1); verts.push_back(b0);
        }
    }
    m_holeWallCount = int(verts.size()) - m_holeWallStart;

    m_vao.bind();
    m_vbo.bind();
    m_vbo.allocate(verts.data(), int(verts.size() * sizeof(Vertex3D)));
    const int stride = int(sizeof(Vertex3D));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex3D, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex3D, nx)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex3D, tx)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex3D, bx)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(Vertex3D, u)));
    m_vbo.release();
    m_vao.release();
    m_ledGeometryDirty = true;
    m_geometryDirty = false;
}

void Pcb3DPreviewWidget::setBacklightAssembly(const BacklightAssemblyConfig& cfg,
                                              const QVector<QPointF>& standoffPositionsNorm) {
    bool changed = (m_assembly != cfg) || (m_standoffPositionsNorm.size() != standoffPositionsNorm.size());
    if (!changed) {
        for (int i = 0; i < standoffPositionsNorm.size(); ++i) {
            if (std::hypot(m_standoffPositionsNorm[i].x() - standoffPositionsNorm[i].x(),
                           m_standoffPositionsNorm[i].y() - standoffPositionsNorm[i].y()) > 1e-4) {
                changed = true;
                break;
            }
        }
    }
    if (!changed) return;
    m_assembly = cfg;
    m_standoffPositionsNorm = standoffPositionsNorm;
    m_ledGeometryDirty = true;
    update();
}

void Pcb3DPreviewWidget::buildLedStripsGeometry() {
    if (!m_glInitialized || m_glFailed) return;
    m_ledGeometryDirty = false;
    m_ledVertexCount = 0;
    const bool showStack = m_assembly.enabled && m_assembly.showDriverBoardIn3D;
    if (m_ledStrips3D.isEmpty() && !showStack) return;

    const float W = m_halfW;
    const float H = m_halfH;
    const float T = m_halfT;
    const float shortHalf = qMin(W, H);

    // 计算真实物理毫米 -> 3D 世界坐标比例（支持外置挂耳扩边映射）
    const QSize refArt = m_artSize.isValid() && !m_artSize.isEmpty()
        ? m_artSize
        : (m_frontFace.texSize.isValid() && !m_frontFace.texSize.isEmpty() ? m_frontFace.texSize : QSize(1000, 1000));
    const BoardShape::PixelGeometry pg = BoardShape::resolvePixelGeometry(m_boardShape, refArt, false);
    const QSizeF physMm = BacklightAssembly::resolveBoardPhysicalMm(m_boardShape, refArt);
    const float artFracX = (pg.width > 0) ? float(pg.artWidth) / float(pg.width) : 1.0f;
    const float artFracY = (pg.height > 0) ? float(pg.artHeight) / float(pg.height) : 1.0f;
    const float padLeftFrac = (pg.width > 0) ? float(pg.padLeft) / float(pg.width) : 0.0f;
    const float padTopFrac  = (pg.height > 0) ? float(pg.padTop) / float(pg.height) : 0.0f;
    const float worldPerMm = qBound(0.005f, (2.0f * W * artFracX) / float(qMax(5.0, physMm.width())), 0.08f);

    auto artNormToXY = [&](double u, double v) -> QVector2D {
        const float fu = padLeftFrac + float(qBound(0.0, u, 1.0)) * artFracX;
        const float fv = padTopFrac + float(qBound(0.0, v, 1.0)) * artFracY;
        return QVector2D(-W + fu * (2.0f * W), H - fv * (2.0f * H));
    };

    const float gapWorld = showStack ? qBound(0.032f, float(m_assembly.standoffHeightMm) * worldPerMm, 0.42f) : 0.0f;
    const float driverT = 2.0f * T;
    const float zArtBack = -T;
    const float zDriverInner = zArtBack - gapWorld;
    const float zDriverOuter = zDriverInner - driverT;

    const float tubeR = qBound(0.0115f, 0.0155f * shortHalf, 0.0185f);
    const float capR  = tubeR * 1.15f;
    const float zLedMount = showStack ? zDriverInner : zArtBack;
    const float ledNormalSign = showStack ? +1.0f : -1.0f; // 装在后板内侧时朝 +Z 面向透光板
    const float zCenter = zLedMount + ledNormalSign * (tubeR * 0.96f);

    std::vector<LedVertex3D> verts;
    verts.reserve(size_t(m_ledStrips3D.size()) * 900 + (showStack ? 8000 : 0));

    constexpr int kRadial = 18;
    constexpr int kDomeRings = 4;
    constexpr float kPi = 3.14159265358979323846f;

    auto pushVert = [&](const QVector3D& p, const QVector3D& n, const QVector3D& col, float part) {
        verts.push_back({p.x(), p.y(), p.z(), n.x(), n.y(), n.z(), col.x(), col.y(), col.z(), part});
    };

    auto appendQuad = [&](const QVector3D& q0, const QVector3D& q1, const QVector3D& q2, const QVector3D& q3,
                          const QVector3D& col, float part) {
        const QVector3D n = QVector3D::crossProduct(q1 - q0, q2 - q0).normalized();
        pushVert(q0, n, col, part); pushVert(q1, n, col, part); pushVert(q2, n, col, part);
        pushVert(q0, n, col, part); pushVert(q2, n, col, part); pushVert(q3, n, col, part);
    };

    auto appendBox = [&](float x0, float y0, float z0, float x1, float y1, float z1,
                         const QVector3D& col, float part) {
        if (x0 > x1) std::swap(x0, x1);
        if (y0 > y1) std::swap(y0, y1);
        if (z0 > z1) std::swap(z0, z1);
        const QVector3D p000(x0, y0, z0), p100(x1, y0, z0), p110(x1, y1, z0), p010(x0, y1, z0);
        const QVector3D p001(x0, y0, z1), p101(x1, y0, z1), p111(x1, y1, z1), p011(x0, y1, z1);
        appendQuad(p001, p101, p111, p011, col, part); // +Z
        appendQuad(p000, p010, p110, p100, col, part); // -Z
        appendQuad(p000, p100, p101, p001, col, part); // -Y
        appendQuad(p010, p011, p111, p110, col, part); // +Y
        appendQuad(p000, p001, p011, p010, col, part); // -X
        appendQuad(p100, p110, p111, p101, col, part); // +X
    };

    auto appendPrismZ = [&](float cx, float cy, float zBot, float zTop, float radius, int sides,
                            const QVector3D& col, float part, bool capEnds = true) {
        if (zBot > zTop) std::swap(zBot, zTop);
        const QVector3D nTop(0.0f, 0.0f, 1.0f);
        const QVector3D nBot(0.0f, 0.0f, -1.0f);
        const QVector3D cTop(cx, cy, zTop);
        const QVector3D cBot(cx, cy, zBot);
        for (int i = 0; i < sides; ++i) {
            const float a0 = (2.0f * kPi * float(i)) / float(sides);
            const float a1 = (2.0f * kPi * float(i + 1)) / float(sides);
            const QVector3D b0(cx + std::cos(a0) * radius, cy + std::sin(a0) * radius, zBot);
            const QVector3D b1(cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, zBot);
            const QVector3D t0(b0.x(), b0.y(), zTop);
            const QVector3D t1(b1.x(), b1.y(), zTop);
            appendQuad(b0, b1, t1, t0, col, part);
            if (capEnds) {
                pushVert(cTop, nTop, col, part); pushVert(t0, nTop, col, part); pushVert(t1, nTop, col, part);
                pushVert(cBot, nBot, col, part); pushVert(b1, nBot, col, part); pushVert(b0, nBot, col, part);
            }
        }
    };

    // 沿轴 A，径向基 (U, V) 其中 U x V = A；外法向逆时针绕序 (a00, a01, a11), (a00, a11, a10)
    auto appendCylinder = [&](const QVector3D& origin, const QVector3D& A, const QVector3D& U, const QVector3D& V,
                              float t0, float t1, float radius, const QVector3D& col, float part) {
        if (t1 <= t0 + 1e-6f) return;
        for (int i = 0; i < kRadial; ++i) {
            const float th0 = (2.0f * kPi * float(i)) / float(kRadial);
            const float th1 = (2.0f * kPi * float(i + 1)) / float(kRadial);
            const QVector3D n0 = U * std::cos(th0) + V * std::sin(th0);
            const QVector3D n1 = U * std::cos(th1) + V * std::sin(th1);
            const QVector3D p00 = origin + A * t0 + n0 * radius;
            const QVector3D p01 = origin + A * t0 + n1 * radius;
            const QVector3D p10 = origin + A * t1 + n0 * radius;
            const QVector3D p11 = origin + A * t1 + n1 * radius;
            pushVert(p00, n0, col, part);
            pushVert(p01, n1, col, part);
            pushVert(p11, n1, col, part);
            pushVert(p00, n0, col, part);
            pushVert(p11, n1, col, part);
            pushVert(p10, n0, col, part);
        }
    };

    // 半球端盖（dirSign = +1 在 +A 端，-1 在 -A 端）
    auto appendHemisphere = [&](const QVector3D& center, const QVector3D& A, const QVector3D& U, const QVector3D& V,
                                float dirSign, float radius, const QVector3D& col, float part) {
        for (int r = 0; r < kDomeRings; ++r) {
            const float phi0 = (0.5f * kPi * float(r)) / float(kDomeRings);
            const float phi1 = (0.5f * kPi * float(r + 1)) / float(kDomeRings);
            const float c0 = std::cos(phi0), s0 = std::sin(phi0);
            const float c1 = std::cos(phi1), s1 = std::sin(phi1);
            for (int i = 0; i < kRadial; ++i) {
                const float th0 = (2.0f * kPi * float(i)) / float(kRadial);
                const float th1 = (2.0f * kPi * float(i + 1)) / float(kRadial);
                const QVector3D radial0 = U * std::cos(th0) + V * std::sin(th0);
                const QVector3D radial1 = U * std::cos(th1) + V * std::sin(th1);
                const QVector3D n00 = (radial0 * c0 + A * (dirSign * s0)).normalized();
                const QVector3D n01 = (radial1 * c0 + A * (dirSign * s0)).normalized();
                const QVector3D n10 = (radial0 * c1 + A * (dirSign * s1)).normalized();
                const QVector3D n11 = (radial1 * c1 + A * (dirSign * s1)).normalized();
                const QVector3D p00 = center + n00 * radius;
                const QVector3D p01 = center + n01 * radius;
                const QVector3D p10 = center + n10 * radius;
                const QVector3D p11 = center + n11 * radius;
                if (dirSign > 0.0f) {
                    pushVert(p00, n00, col, part); pushVert(p01, n01, col, part); pushVert(p11, n11, col, part);
                    pushVert(p00, n00, col, part); pushVert(p11, n11, col, part); pushVert(p10, n10, col, part);
                } else {
                    pushVert(p00, n00, col, part); pushVert(p11, n11, col, part); pushVert(p01, n01, col, part);
                    pushVert(p00, n00, col, part); pushVert(p10, n10, col, part); pushVert(p11, n11, col, part);
                }
            }
        }
    };

    // 微型贴板焊脚，将灯条两端与安装 PCB 面无缝贴合
    auto appendFootPad = [&](const QVector3D& center, const QVector3D& A, const QVector3D& V,
                             float halfLenA, float halfWidV, float zTop, float zBot, const QVector3D& col) {
        if (zBot > zTop) std::swap(zBot, zTop);
        const QVector3D p000 = center - A * halfLenA - V * halfWidV;
        const QVector3D p100 = center + A * halfLenA - V * halfWidV;
        const QVector3D p110 = center + A * halfLenA + V * halfWidV;
        const QVector3D p010 = center - A * halfLenA + V * halfWidV;
        auto atZ = [](const QVector3D& p, float z) { return QVector3D(p.x(), p.y(), z); };
        const QVector3D b0 = atZ(p000, zTop), b1 = atZ(p100, zTop), b2 = atZ(p110, zTop), b3 = atZ(p010, zTop);
        const QVector3D t0 = atZ(p000, zBot), t1 = atZ(p100, zBot), t2 = atZ(p110, zBot), t3 = atZ(p010, zBot);
        appendQuad(t0, t3, t2, t1, col, 1.0f);
        appendQuad(b0, b1, b2, b3, col, 1.0f);
        appendQuad(b0, b1, t1, t0, col, 1.0f);
        appendQuad(b1, b2, t2, t1, col, 1.0f);
        appendQuad(b2, b3, t3, t2, col, 1.0f);
        appendQuad(b3, b0, t0, t3, col, 1.0f);
    };

    const QVector3D silverCol(0.80f, 0.82f, 0.86f);
    const QVector3D brassCol(0.88f, 0.71f, 0.28f);
    const QVector3D goldPadCol(0.92f, 0.78f, 0.34f);
    const QVector3D icBlackCol(0.10f, 0.10f, 0.12f);
    const QVector3D smdCeramicCol(0.92f, 0.92f, 0.94f);
    const QVector3D fr4EdgeCol(0.55f, 0.56f, 0.38f);

    // =========================================================================
    // A. 双板叠装结构：背面驱动电路板 + 黄铜六角铜柱 + 背面关键器件占位
    // =========================================================================
    if (showStack) {
        QVector3D driverMaskCol(0.92f, 0.93f, 0.94f); // 默认白色高反光阻焊
        switch (m_assembly.driverMaskColor) {
        case 0: driverMaskCol = QVector3D(0.08f, 0.24f, 0.54f); break; // 蓝
        case 1: driverMaskCol = QVector3D(0.11f, 0.12f, 0.14f); break; // 黑
        case 2: driverMaskCol = QVector3D(0.54f, 0.11f, 0.12f); break; // 红
        case 3: driverMaskCol = QVector3D(0.08f, 0.40f, 0.20f); break; // 绿
        case 5: driverMaskCol = QVector3D(0.76f, 0.62f, 0.14f); break; // 黄
        case 6: driverMaskCol = QVector3D(0.32f, 0.14f, 0.46f); break; // 紫
        case 4:
        default: driverMaskCol = QVector3D(0.93f, 0.94f, 0.95f); break; // 白（推荐匀光反光）
        }
        // 内侧面（朝向透光板）额外偏白高反光以增强背光匀光视觉
        const QVector3D driverInnerCol = driverMaskCol * 0.75f + QVector3D(0.25f, 0.25f, 0.25f);

        // 1. 背面驱动板正/反面（复用主艺术板精确三角剖分，兼容圆角/圆形/DXF/SVG/透明PNG！）
        const QVector3D nPlusZ(0.0f, 0.0f, 1.0f);
        const QVector3D nMinusZ(0.0f, 0.0f, -1.0f);
        for (int i = 0; i + 2 < m_cachedFaceTris2D.size(); i += 3) {
            const QVector2D& a = m_cachedFaceTris2D[i];
            const QVector2D& b = m_cachedFaceTris2D[i + 1];
            const QVector2D& c = m_cachedFaceTris2D[i + 2];
            pushVert(QVector3D(a.x(), a.y(), zDriverInner), nPlusZ, driverInnerCol, 2.0f);
            pushVert(QVector3D(b.x(), b.y(), zDriverInner), nPlusZ, driverInnerCol, 2.0f);
            pushVert(QVector3D(c.x(), c.y(), zDriverInner), nPlusZ, driverInnerCol, 2.0f);

            pushVert(QVector3D(a.x(), a.y(), zDriverOuter), nMinusZ, driverMaskCol, 2.0f);
            pushVert(QVector3D(c.x(), c.y(), zDriverOuter), nMinusZ, driverMaskCol, 2.0f);
            pushVert(QVector3D(b.x(), b.y(), zDriverOuter), nMinusZ, driverMaskCol, 2.0f);
        }
        // 驱动板外圈 FR4 板边
        const int ko = m_cachedOuterPts2D.size();
        for (int i = 0; i < ko; ++i) {
            const QVector2D& p0 = m_cachedOuterPts2D[i];
            const QVector2D& p1 = m_cachedOuterPts2D[(i + 1) % ko];
            appendQuad(QVector3D(p0.x(), p0.y(), zDriverInner),
                       QVector3D(p0.x(), p0.y(), zDriverOuter),
                       QVector3D(p1.x(), p1.y(), zDriverOuter),
                       QVector3D(p1.x(), p1.y(), zDriverInner),
                       fr4EdgeCol, 2.0f);
        }

        // 2. 四角/双点黄铜六角铜柱 + 背面紧固螺钉 + 前板背面铜垫环
        const float standoffR = qMax(0.022f, float(0.5 * BacklightAssembly::standoffOuterDiameterMm(m_assembly.standoffSpec)) * worldPerMm);
        const float screwHeadR = standoffR * 0.78f;
        const float screwHeadH = qMax(0.012f, 1.2f * worldPerMm);
        for (const QPointF& sn : m_standoffPositionsNorm) {
            const QVector2D xy = artNormToXY(sn.x(), sn.y());
            // 六角黄铜柱体
            appendPrismZ(xy.x(), xy.y(), zDriverInner, zArtBack, standoffR, 6, brassCol, 1.0f, true);
            // 后板背面沉头银色螺钉
            appendPrismZ(xy.x(), xy.y(), zDriverOuter - screwHeadH, zDriverOuter, screwHeadR, 14, silverCol, 1.0f, true);
            // 前板正面微小螺母/铜柱沉金孔环（微微贴面 0.002）
            appendPrismZ(xy.x(), xy.y(), T, T + 0.004f, screwHeadR * 0.92f, 14, brassCol, 1.0f, true);
        }

        // 辅助函数：把「板边 + 沿边百分比 + 内缩距离」映射到 3D 驱动板背面位置与方向
        auto edgePlacement = [&](int edge, int pct, float insetMm, float& outCx, float& outCy, bool& outHorizontal) {
            const float t = float(qBound(15, pct, 85)) / 100.0f;
            const float inset = insetMm * worldPerMm;
            const QVector2D tl = artNormToXY(0.0, 0.0);
            const QVector2D br = artNormToXY(1.0, 1.0);
            const float xMin = tl.x(), xMax = br.x();
            const float yMax = tl.y(), yMin = br.y();
            switch (edge) {
            case BacklightAssemblyConfig::EdgeTop:
                outCx = xMin + (xMax - xMin) * t; outCy = yMax - inset; outHorizontal = true; break;
            case BacklightAssemblyConfig::EdgeLeft:
                outCx = xMin + inset; outCy = yMax - (yMax - yMin) * t; outHorizontal = false; break;
            case BacklightAssemblyConfig::EdgeRight:
                outCx = xMax - inset; outCy = yMax - (yMax - yMin) * t; outHorizontal = false; break;
            case BacklightAssemblyConfig::EdgeBottom:
            default:
                outCx = xMin + (xMax - xMin) * t; outCy = yMin + inset; outHorizontal = true; break;
            }
        };

        // 3. USB Type-C 6P 接口实体（位于驱动板外背面）
        {
            float ux = 0.0f, uy = 0.0f;
            bool horiz = true;
            edgePlacement(m_assembly.usbEdge, m_assembly.usbPosPct, 3.8f, ux, uy, horiz);
            const float halfLong = 4.5f * worldPerMm;
            const float halfDeep = 3.65f * worldPerMm;
            const float bodyH = 3.1f * worldPerMm;
            const float hx = horiz ? halfLong : halfDeep;
            const float hy = horiz ? halfDeep : halfLong;
            appendBox(ux - hx, uy - hy, zDriverOuter - bodyH, ux + hx, uy + hy, zDriverOuter, silverCol, 1.0f);
            // Type-C 深色口舌细节
            appendBox(ux - hx * 0.72f, uy - hy * 0.72f, zDriverOuter - bodyH * 0.78f,
                      ux + hx * 0.72f, uy + hy * 0.72f, zDriverOuter - bodyH * 0.25f, icBlackCol, 2.0f);

            // 若选锂电池充放电：在 Type-C 旁放置充电 IC（TP4056/TP4057）与电池座（PH2.0/MX1.25/焊盘）
            if (m_assembly.powerMode == BacklightAssemblyConfig::BatteryLiPo) {
                const float dirX = (ux > 0.0f) ? -1.0f : 1.0f;
                const float dirY = (uy > 0.0f) ? -1.0f : 1.0f;
                const float icX = ux + (horiz ? (dirX * 10.5f * worldPerMm) : (dirX * 7.5f * worldPerMm));
                const float icY = uy + (horiz ? (dirY * 7.5f * worldPerMm) : (dirY * 10.5f * worldPerMm));
                const bool smallIc = (m_assembly.chargerIc == BacklightAssemblyConfig::ChargerTP4057);
                const float icW = (smallIc ? 1.5f : 2.5f) * worldPerMm;
                const float icH = (smallIc ? 0.9f : 2.0f) * worldPerMm;
                const float icZ = (smallIc ? 1.1f : 1.5f) * worldPerMm;
                appendBox(icX - icW, icY - icH, zDriverOuter - icZ, icX + icW, icY + icH, zDriverOuter, icBlackCol, 2.0f);
                appendBox(icX - icW * 1.18f, icY - icH * 0.8f, zDriverOuter - 0.35f * worldPerMm,
                          icX + icW * 1.18f, icY + icH * 0.8f, zDriverOuter, silverCol, 1.0f);

                const float batX = ux - (horiz ? (dirX * 11.5f * worldPerMm) : (-dirX * 8.5f * worldPerMm));
                const float batY = uy + (horiz ? (dirY * 7.0f * worldPerMm) : (-dirY * 11.5f * worldPerMm));
                if (m_assembly.batteryConnector == BacklightAssemblyConfig::ConnSolderPads) {
                    appendBox(batX - 2.6f * worldPerMm, batY - 1.2f * worldPerMm, zDriverOuter - 0.15f * worldPerMm,
                              batX - 0.4f * worldPerMm, batY + 1.2f * worldPerMm, zDriverOuter, goldPadCol, 1.0f);
                    appendBox(batX + 0.4f * worldPerMm, batY - 1.2f * worldPerMm, zDriverOuter - 0.15f * worldPerMm,
                              batX + 2.6f * worldPerMm, batY + 1.2f * worldPerMm, zDriverOuter, goldPadCol, 1.0f);
                } else {
                    const bool isMx = (m_assembly.batteryConnector == BacklightAssemblyConfig::ConnMX125);
                    const float bw = (isMx ? 2.4f : 3.6f) * worldPerMm;
                    const float bh = (isMx ? 2.1f : 3.0f) * worldPerMm;
                    const float bz = (isMx ? 2.8f : 4.2f) * worldPerMm;
                    appendBox(batX - bw, batY - bh, zDriverOuter - bz, batX + bw, batY + bh, zDriverOuter, smdCeramicCol, 2.0f);
                }
            }
        }

        // 4. 触发 / 调光交互器件占位（拨动开关 / 轻触按键 / 沉金电容触摸焊盘 + 调光 IC & MOS）
        if (m_assembly.controlMode != BacklightAssemblyConfig::AlwaysOn) {
            float cx = 0.0f, cy = 0.0f;
            bool horiz = false;
            const bool isTouch = (m_assembly.controlMode == BacklightAssemblyConfig::CapacitiveTouchSwitch
                                  || m_assembly.controlMode == BacklightAssemblyConfig::CapacitiveTouchDimmer);
            edgePlacement(m_assembly.controlEdge, m_assembly.controlPosPct, isTouch ? 8.5f : 3.0f, cx, cy, horiz);

            if (isTouch) {
                // 10×10mm 沉金电容触摸感应焊盘（贴在驱动板背面）
                const float tp = 5.0f * worldPerMm;
                appendBox(cx - tp, cy - tp, zDriverOuter - 0.18f * worldPerMm, cx + tp, cy + tp, zDriverOuter, goldPadCol, 1.0f);
            } else if (m_assembly.controlMode == BacklightAssemblyConfig::SlideSwitch) {
                const float hx = (horiz ? 3.4f : 1.5f) * worldPerMm;
                const float hy = (horiz ? 1.5f : 3.4f) * worldPerMm;
                appendBox(cx - hx, cy - hy, zDriverOuter - 1.6f * worldPerMm, cx + hx, cy + hy, zDriverOuter, silverCol, 1.0f);
                appendBox(cx - hx * 0.4f, cy - hy * 0.55f, zDriverOuter - 2.6f * worldPerMm,
                          cx + hx * 0.4f, cy + hy * 0.55f, zDriverOuter - 1.4f * worldPerMm, icBlackCol, 2.0f);
            } else {
                // 物理轻触按键
                const float hx = 2.4f * worldPerMm;
                const float hy = 2.0f * worldPerMm;
                appendBox(cx - hx, cy - hy, zDriverOuter - 1.5f * worldPerMm, cx + hx, cy + hy, zDriverOuter, silverCol, 1.0f);
                appendPrismZ(cx, cy, zDriverOuter - 2.4f * worldPerMm, zDriverOuter - 1.4f * worldPerMm, 1.1f * worldPerMm, 12, brassCol, 1.0f, true);
            }

            // 需要调光/触摸 IC 的模式：在附近放置调光 IC（SGL8022W / TTP223 / EC190708）+ AO3400A MOS
            if (m_assembly.controlMode >= BacklightAssemblyConfig::TactileDimmer) {
                const float inX = (cx > 0.0f) ? -1.0f : 1.0f;
                const float inY = (cy > 0.0f) ? -1.0f : 1.0f;
                const float dx = cx + (horiz ? 0.0f : inX * 8.5f * worldPerMm);
                const float dy = cy + (horiz ? inY * 8.5f * worldPerMm : 0.0f);
                const bool isSop8 = (m_assembly.dimmerIc == BacklightAssemblyConfig::IcSGL8022W);
                const float iw = (isSop8 ? 2.5f : 1.5f) * worldPerMm;
                const float ih = (isSop8 ? 2.0f : 0.9f) * worldPerMm;
                appendBox(dx - iw, dy - ih, zDriverOuter - 1.4f * worldPerMm, dx + iw, dy + ih, zDriverOuter, icBlackCol, 2.0f);
                // AO3400A SOT-23 MOSFET
                const float mx = dx + inX * 4.5f * worldPerMm;
                const float my = dy;
                appendBox(mx - 1.4f * worldPerMm, my - 0.7f * worldPerMm, zDriverOuter - 1.0f * worldPerMm,
                          mx + 1.4f * worldPerMm, my + 0.7f * worldPerMm, zDriverOuter, icBlackCol, 2.0f);
            }
        }
    }

    // =========================================================================
    // B. LED 光源实体（多点贴片 SMD LED 或 固定规格灯丝/细灯棒）+ 背面限流电阻
    // =========================================================================
    const float resHalfL = (m_assembly.passivePackage == BacklightAssemblyConfig::Pkg1206 ? 1.6f
                          : (m_assembly.passivePackage == BacklightAssemblyConfig::Pkg0603 ? 0.8f : 1.0f)) * worldPerMm;
    const float resHalfW = resHalfL * 0.56f;
    const float resH     = 0.55f * worldPerMm;

    for (const LedStrip3D& s : m_ledStrips3D) {
        const QVector3D ledCol(float(s.color.redF()), float(s.color.greenF()), float(s.color.blueF()));
        const QVector2D xy0 = artNormToXY(s.startNorm.x(), s.startNorm.y());
        const QVector2D xy1 = artNormToXY(s.endNorm.x(), s.endNorm.y());

        if (s.isPoint) {
            // 贴片点光源（0603 / 0805 / 2835）：贴于后板内面朝向透光板（未开叠装时贴于艺术板背面）
            const auto pi = BacklightAssembly::smdPackageInfo(s.smdPackage);
            const float halfL = qMax(0.016f, float(0.5 * pi.lengthMm) * worldPerMm);
            const float halfW = qMax(0.011f, float(0.5 * pi.widthMm) * worldPerMm);
            const float bodyH = qMax(0.010f, float(pi.heightMm) * worldPerMm);
            const float z0 = zLedMount;
            const float z1 = zLedMount + ledNormalSign * bodyH;
            const float zDieEnd = z1 + ledNormalSign * (bodyH * 0.45f);

            // 白色陶瓷本体 + 左右银色焊盘
            appendBox(xy0.x() - halfL * 0.76f, xy0.y() - halfW, z0,
                      xy0.x() + halfL * 0.76f, xy0.y() + halfW, z1, smdCeramicCol, 2.0f);
            appendBox(xy0.x() - halfL, xy0.y() - halfW * 0.96f, z0,
                      xy0.x() - halfL * 0.70f, xy0.y() + halfW * 0.96f, z1, silverCol, 1.0f);
            appendBox(xy0.x() + halfL * 0.70f, xy0.y() - halfW * 0.96f, z0,
                      xy0.x() + halfL, xy0.y() + halfW * 0.96f, z1, silverCol, 1.0f);
            // 中央发光荧光胶/芯片
            appendBox(xy0.x() - halfL * 0.50f, xy0.y() - halfW * 0.68f, z1,
                      xy0.x() + halfL * 0.50f, xy0.y() + halfW * 0.68f, zDieEnd, ledCol, 0.0f);

            // 双板模式下：在驱动板背面对应位置生成独立限流贴片电阻
            if (showStack) {
                appendBox(xy0.x() - resHalfL, xy0.y() - resHalfW, zDriverOuter - resH,
                          xy0.x() + resHalfL, xy0.y() + resHalfW, zDriverOuter, icBlackCol, 2.0f);
                appendBox(xy0.x() - resHalfL * 1.08f, xy0.y() - resHalfW, zDriverOuter - resH,
                          xy0.x() - resHalfL * 0.68f, xy0.y() + resHalfW, zDriverOuter, silverCol, 1.0f);
                appendBox(xy0.x() + resHalfL * 0.68f, xy0.y() - resHalfW, zDriverOuter - resH,
                          xy0.x() + resHalfL * 1.08f, xy0.y() + resHalfW, zDriverOuter, silverCol, 1.0f);
            }
            continue;
        }

        // 线形灯丝 / 细圆柱灯棒
        QVector3D p0(xy0.x(), xy0.y(), zCenter);
        QVector3D p1(xy1.x(), xy1.y(), zCenter);
        QVector3D delta = p1 - p0;
        float len = delta.length();
        QVector3D A = (len > 1e-4f) ? (delta / len) : QVector3D(1.0f, 0.0f, 0.0f);
        if (len < tubeR * 2.2f) {
            const QVector3D mid = 0.5f * (p0 + p1);
            len = tubeR * 2.2f;
            p0 = mid - A * (0.5f * len);
            p1 = mid + A * (0.5f * len);
        }

        const QVector3D U(0.0f, 0.0f, -1.0f);
        const QVector3D V = QVector3D::crossProduct(A, U).normalized();

        // 若为市售固定规格灯丝（26/38/53mm），按真实「发光段 / 全长」比例渲染两端金属电极引脚！
        float capLen = qMin(tubeR * 1.15f, len * 0.16f);
        if (s.filamentLengthMm > 0) {
            const auto fi = BacklightAssembly::filamentSpecForLength(s.filamentLengthMm);
            const float pinRatio = qBound(0.06f, 0.5f * float(fi.totalLengthMm - fi.luminousLengthMm) / float(fi.totalLengthMm), 0.25f);
            capLen = len * pinRatio;
        }
        const float bodyStart = capLen;
        const float bodyEnd   = len - capLen;

        appendCylinder(p0, A, U, V, bodyStart, bodyEnd, tubeR, ledCol, 0.0f);
        appendCylinder(p0, A, U, V, 0.0f, capLen, capR * 0.72f, silverCol, 1.0f);
        appendCylinder(p0, A, U, V, bodyEnd, len, capR * 0.72f, silverCol, 1.0f);
        appendHemisphere(p0, A, U, V, -1.0f, capR * 0.72f, silverCol, 1.0f);
        appendHemisphere(p1, A, U, V, +1.0f, capR * 0.72f, silverCol, 1.0f);

        appendFootPad(p0 + A * (capLen * 0.45f), A, V, capLen * 0.55f, capR * 0.80f, zLedMount, zCenter, silverCol);
        appendFootPad(p1 - A * (capLen * 0.45f), A, V, capLen * 0.55f, capR * 0.80f, zLedMount, zCenter, silverCol);

        // 双板模式下：在驱动板背面放一根对应限流电阻
        if (showStack) {
            const QVector2D mid = 0.5f * (xy0 + xy1);
            appendBox(mid.x() - resHalfL, mid.y() - resHalfW, zDriverOuter - resH,
                      mid.x() + resHalfL, mid.y() + resHalfW, zDriverOuter, icBlackCol, 2.0f);
            appendBox(mid.x() - resHalfL * 1.08f, mid.y() - resHalfW, zDriverOuter - resH,
                      mid.x() - resHalfL * 0.68f, mid.y() + resHalfW, zDriverOuter, silverCol, 1.0f);
            appendBox(mid.x() + resHalfL * 0.68f, mid.y() - resHalfW, zDriverOuter - resH,
                      mid.x() + resHalfL * 1.08f, mid.y() + resHalfW, zDriverOuter, silverCol, 1.0f);
        }
    }

    m_ledVertexCount = int(verts.size());
    m_ledVao.bind();
    m_ledVbo.bind();
    m_ledVbo.allocate(verts.data(), int(verts.size() * sizeof(LedVertex3D)));
    const int stride = int(sizeof(LedVertex3D));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(LedVertex3D, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(LedVertex3D, nx)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(LedVertex3D, r)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(LedVertex3D, partType)));
    m_ledVbo.release();
    m_ledVao.release();
}

void Pcb3DPreviewWidget::updateTextureFiltering(GLuint tex, bool smooth) {
    if (!tex) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, smooth ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
}

void Pcb3DPreviewWidget::uploadFaceTexturesIfNeeded(FaceGpuData& face) {
    if (!face.dirty || face.albedoCpu.isNull() || face.matCpu.isNull()) return;
    auto uploadOne = [this](GLuint& tex, const QImage& img, bool smooth) {
        if (!tex) glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width(), img.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
        glGenerateMipmap(GL_TEXTURE_2D);
        updateTextureFiltering(tex, smooth);
    };

    uploadOne(face.albedoTex, face.albedoCpu, m_smoothSampling || face.colorSilk);
    // Height/material map always uses linear filtering for silky-smooth heightfield gradients!
    uploadOne(face.matTex, face.matCpu, true);
    uploadOne(face.emissiveTex, face.emissiveCpu, true);
    glBindTexture(GL_TEXTURE_2D, 0);
    face.dirty = false;
}

void Pcb3DPreviewWidget::resizeGL(int w, int h) {
    Q_UNUSED(w);
    Q_UNUSED(h);
}

void Pcb3DPreviewWidget::paintGL() {
    if (m_glFailed || !m_glInitialized) {
        QPainter p(this);
        p.fillRect(rect(), QColor(28, 28, 30));
        p.setPen(QColor(210, 210, 215));
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                   m_glErrorText.isEmpty() ? QStringLiteral("OpenGL 3D unavailable") : m_glErrorText);
        return;
    }

    const qreal dpr = devicePixelRatioF();
    glViewport(0, 0, qMax(1, int(std::round(width() * dpr))), qMax(1, int(std::round(height() * dpr))));
#ifdef GL_MULTISAMPLE
    glEnable(GL_MULTISAMPLE);
#endif
    glClearColor(0.10f, 0.11f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float keyIntensity     = float(qBound(0, m_lighting.keyIntensityPct, 200)) / 100.0f;
    const float fillIntensity    = float(qBound(0, m_lighting.fillIntensityPct, 200)) / 100.0f;
    const float rimIntensity     = float(qBound(0, m_lighting.rimIntensityPct, 200)) / 100.0f;
    const float ambientIntensity = float(qBound(0, m_lighting.ambientIntensityPct, 200)) / 100.0f;
    const float envIntensity     = float(qBound(0, m_lighting.envIntensityPct, 200)) / 100.0f;
    const float envRotRad        = qDegreesToRadians(float(m_lighting.envRotationDeg));
    const float exposure         = float(qBound(50, m_lighting.exposurePct, 200)) / 100.0f;
    const float reliefStrength   = float(qBound(0, m_lighting.reliefStrengthPct, 200)) / 100.0f;
    const float bgBrightness     = float(qBound(0, m_lighting.bgBrightnessPct, 200)) / 100.0f;
    const float backlightGain    = float(qBound(50, m_lighting.ledBacklightGainPct, 300)) / 100.0f;
    const float dimTarget        = float(qBound(10, m_lighting.autoDimLevelPct, 90)) / 100.0f;
    const bool hasActiveLeds     = m_hasBoard && !m_ledStrips3D.isEmpty();
    const float roomDimFactor    = (hasActiveLeds && m_lighting.autoDimOnLed) ? dimTarget : 1.0f;
    const QVector3D lightTint    = colorTempToTint(m_lighting.colorTempK);
    const QVector3D ambientTint  = colorTempToTint(m_lighting.ambientTempK);
    const QVector4D layerReflect(
        float(qBound(0, m_lighting.metalReflectPct, 200)) / 100.0f,
        float(qBound(0, m_lighting.maskReflectPct, 200)) / 100.0f,
        float(qBound(0, m_lighting.silkReflectPct, 200)) / 100.0f,
        float(qBound(0, m_lighting.bareReflectPct, 200)) / 100.0f);
    const QVector4D layerGloss(
        float(qBound(0, m_lighting.metalGlossPct, 100)) / 100.0f,
        float(qBound(0, m_lighting.maskGlossPct, 100)) / 100.0f,
        float(qBound(0, m_lighting.silkGlossPct, 100)) / 100.0f,
        float(qBound(0, m_lighting.bareGlossPct, 100)) / 100.0f);

    // 1. Draw smooth studio radial background
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    m_bgProgram->bind();
    m_bgProgram->setUniformValue("uBgBrightness", bgBrightness);
    m_bgProgram->setUniformValue("uRoomDimFactor", roomDimFactor);
    m_bgVao.bind();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    m_bgVao.release();
    m_bgProgram->release();

    if (!m_hasBoard) {
        glUseProgram(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        QPainter p(this);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setPen(QColor(175, 180, 190));
        p.drawText(rect(), Qt::AlignCenter,
                   m_emptyText.isEmpty() ? QStringLiteral("请导入图片...") : m_emptyText);
        return;
    }

    if (m_geometryDirty) buildBoardGeometry();
    if (m_ledGeometryDirty) buildLedStripsGeometry();
    uploadFaceTexturesIfNeeded(m_frontFace);
    uploadFaceTexturesIfNeeded(m_backFace);

    // 2. Camera & projection matrices (orbiting camera around board center + pan offset)
    const float aspectViewport = float(qMax(1, width())) / float(qMax(1, height()));
    QMatrix4x4 proj;
    proj.perspective(38.0f, aspectViewport, 0.02f, 40.0f);

    const float yawRad = qDegreesToRadians(m_yaw);
    const float pitchRad = qDegreesToRadians(m_pitch);
    const QVector3D camDir(
        std::cos(pitchRad) * std::sin(yawRad),
        -std::sin(pitchRad),
        std::cos(pitchRad) * std::cos(yawRad));

    const QVector3D worldUp(0.0f, 1.0f, 0.0f);
    QVector3D right = QVector3D::crossProduct(worldUp, camDir);
    if (right.lengthSquared() < 1e-6f) right = QVector3D(1.0f, 0.0f, 0.0f);
    else right.normalize();
    const QVector3D camUp = QVector3D::crossProduct(camDir, right).normalized();

    const QVector3D target = right * m_pan.x() + camUp * m_pan.y();
    const QVector3D cameraPos = target + camDir * m_distance;

    QMatrix4x4 view;
    view.lookAt(cameraPos, target, camUp);
    QMatrix4x4 model;
    const QMatrix4x4 mvp = proj * view * model;

    // Directional key light derived from azimuth/elevation
    const float az = qDegreesToRadians(m_lightAzimuth);
    const float el = qDegreesToRadians(m_lightElevation);
    const QVector3D lightDir = QVector3D(
        std::cos(el) * std::sin(az),
        std::sin(el),
        std::cos(el) * std::cos(az)).normalized();

    const QVector3D metalColVec(m_metalColor.redF(), m_metalColor.greenF(), m_metalColor.blueF());
    const QVector3D maskColVec(m_maskColor.redF(), m_maskColor.greenF(), m_maskColor.blueF());
    const QVector3D bareColVec(m_bareColor.redF(), m_bareColor.greenF(), m_bareColor.blueF());

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    m_vao.bind();

    // 3. Draw Front & Back PCB faces with PBR metallic shading + 35um copper heightfield relief
    auto drawFace = [&](const FaceGpuData& face, GLint firstVertex, GLsizei vertexCount) {
        if (!face.albedoTex || !face.matTex || !face.emissiveTex || vertexCount <= 0) return;
        m_faceProgram->bind();
        m_faceProgram->setUniformValue("uMvp", mvp);
        m_faceProgram->setUniformValue("uModel", model);
        m_faceProgram->setUniformValue("uCameraPos", cameraPos);
        m_faceProgram->setUniformValue("uLightDir", lightDir);
        m_faceProgram->setUniformValue("uTexSize", QVector2D(float(qMax(1, face.texSize.width())), float(qMax(1, face.texSize.height()))));
        m_faceProgram->setUniformValue("uBoardSize", QVector2D(m_halfW * 2.0f, m_halfH * 2.0f));
        m_faceProgram->setUniformValue("uFinishType", int(m_finish));
        m_faceProgram->setUniformValue("uColorSilk", face.colorSilk ? 1 : 0);
        m_faceProgram->setUniformValue("uKeyIntensity", keyIntensity);
        m_faceProgram->setUniformValue("uFillIntensity", fillIntensity);
        m_faceProgram->setUniformValue("uRimIntensity", rimIntensity);
        m_faceProgram->setUniformValue("uAmbientIntensity", ambientIntensity);
        m_faceProgram->setUniformValue("uEnvIntensity", envIntensity);
        m_faceProgram->setUniformValue("uEnvRotRad", envRotRad);
        m_faceProgram->setUniformValue("uExposure", exposure);
        m_faceProgram->setUniformValue("uReliefStrength", reliefStrength);
        m_faceProgram->setUniformValue("uRoomDimFactor", roomDimFactor);
        m_faceProgram->setUniformValue("uBacklightGain", backlightGain);
        m_faceProgram->setUniformValue("uLightTint", lightTint);
        m_faceProgram->setUniformValue("uAmbientTint", ambientTint);
        m_faceProgram->setUniformValue("uLayerReflect", layerReflect);
        m_faceProgram->setUniformValue("uLayerGloss", layerGloss);
        m_faceProgram->setUniformValue("uMetalColor", metalColVec);
        m_faceProgram->setUniformValue("uMaskColor", maskColVec);
        m_faceProgram->setUniformValue("uBareColor", bareColVec);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, face.albedoTex);
        m_faceProgram->setUniformValue("uAlbedoTex", 0);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, face.matTex);
        m_faceProgram->setUniformValue("uMatTex", 1);

        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, face.emissiveTex);
        m_faceProgram->setUniformValue("uEmissiveTex", 2);

        glDrawArrays(GL_TRIANGLES, firstVertex, vertexCount);
        m_faceProgram->release();
    };

    drawFace(m_frontFace, m_frontStart, m_frontCount);
    drawFace(m_backFace,  m_backStart,  m_backCount);

    // 4. Draw watertight FR4 fiberglass outer perimeter wall & inner keychain hole barrel wall
    m_edgeProgram->bind();
    m_edgeProgram->setUniformValue("uMvp", mvp);
    m_edgeProgram->setUniformValue("uModel", model);
    m_edgeProgram->setUniformValue("uCameraPos", cameraPos);
    m_edgeProgram->setUniformValue("uLightDir", lightDir);
    m_edgeProgram->setUniformValue("uBareColor", bareColVec);
    m_edgeProgram->setUniformValue("uMaskColor", maskColVec);
    m_edgeProgram->setUniformValue("uMetalColor", metalColVec);
    m_edgeProgram->setUniformValue("uKeyIntensity", keyIntensity);
    m_edgeProgram->setUniformValue("uAmbientIntensity", ambientIntensity);
    m_edgeProgram->setUniformValue("uRoomDimFactor", roomDimFactor);
    m_edgeProgram->setUniformValue("uLightTint", lightTint);
    if (m_outerEdgeCount > 0) {
        m_edgeProgram->setUniformValue("uEdgeMetallic", 0);
        glDrawArrays(GL_TRIANGLES, m_outerEdgeStart, m_outerEdgeCount);
    }
    if (m_holeWallCount > 0) {
        m_edgeProgram->setUniformValue("uEdgeMetallic", m_boardShape.holeMetalRing ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, m_holeWallStart, m_holeWallCount);
    }
    m_edgeProgram->release();
    m_vao.release();

    // 5. Draw 3D slim cylindrical LED filament strips mounted on the back (-Z) PCB face
    if (m_ledVertexCount > 0 && m_ledProgram) {
        m_ledVao.bind();
        m_ledProgram->bind();
        m_ledProgram->setUniformValue("uMvp", mvp);
        m_ledProgram->setUniformValue("uModel", model);
        m_ledProgram->setUniformValue("uCameraPos", cameraPos);
        m_ledProgram->setUniformValue("uLightDir", lightDir);
        m_ledProgram->setUniformValue("uMetalColor", metalColVec);
        m_ledProgram->setUniformValue("uKeyIntensity", keyIntensity);
        m_ledProgram->setUniformValue("uAmbientIntensity", ambientIntensity);
        m_ledProgram->setUniformValue("uBacklightGain", backlightGain);
        m_ledProgram->setUniformValue("uLightTint", lightTint);
        glDrawArrays(GL_TRIANGLES, 0, m_ledVertexCount);
        m_ledProgram->release();
        m_ledVao.release();
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
}

void Pcb3DPreviewWidget::mousePressEvent(QMouseEvent *event) {
    if (!m_hasBoard) {
        QOpenGLWidget::mousePressEvent(event);
        return;
    }
    if (m_cameraAnim) {
        m_cameraAnim->stop();
        m_cameraAnim->deleteLater();
        m_cameraAnim = nullptr;
    }
    m_lastMousePos = event->pos();
    if (event->button() == Qt::LeftButton) {
        if (event->modifiers() & Qt::ShiftModifier) {
            m_draggingLight = true;
        } else {
            m_draggingOrbit = true;
        }
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton || event->button() == Qt::MiddleButton) {
        m_draggingPan = true;
        setCursor(Qt::SizeAllCursor);
        event->accept();
        return;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void Pcb3DPreviewWidget::mouseMoveEvent(QMouseEvent *event) {
    const QPoint delta = event->pos() - m_lastMousePos;
    m_lastMousePos = event->pos();

    if (m_draggingOrbit) {
        m_yaw -= float(delta.x()) * 0.42f;
        m_pitch = qBound(-85.0f, m_pitch - float(delta.y()) * 0.42f, 85.0f);
        if (delta.manhattanLength() > 0) emit userCameraAdjusted();
        update();
        event->accept();
        return;
    }
    if (m_draggingLight) {
        m_lightAzimuth += float(delta.x()) * 0.55f;
        while (m_lightAzimuth > 180.0f) m_lightAzimuth -= 360.0f;
        while (m_lightAzimuth < -180.0f) m_lightAzimuth += 360.0f;
        m_lightElevation = qBound(5.0f, m_lightElevation - float(delta.y()) * 0.45f, 85.0f);
        m_lighting.lightAzimuthDeg = qRound(m_lightAzimuth);
        m_lighting.lightElevationDeg = qRound(m_lightElevation);
        if (delta.manhattanLength() > 0) {
            emit userCameraAdjusted();
            emit lightingSettingsChanged();
        }
        update();
        event->accept();
        return;
    }
    if (m_draggingPan) {
        const float panScale = m_distance * 0.0014f;
        m_pan.setX(qBound(-1.6f, m_pan.x() - float(delta.x()) * panScale, 1.6f));
        m_pan.setY(qBound(-1.6f, m_pan.y() + float(delta.y()) * panScale, 1.6f));
        if (delta.manhattanLength() > 0) emit userCameraAdjusted();
        update();
        event->accept();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void Pcb3DPreviewWidget::mouseReleaseEvent(QMouseEvent *event) {
    if (m_draggingOrbit || m_draggingPan || m_draggingLight) {
        m_draggingOrbit = false;
        m_draggingPan = false;
        m_draggingLight = false;
        unsetCursor();
        event->accept();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void Pcb3DPreviewWidget::wheelEvent(QWheelEvent *event) {
    if (!m_hasBoard) {
        QOpenGLWidget::wheelEvent(event);
        return;
    }
    const int delta = event->angleDelta().y();
    if (delta == 0) return;
    if (m_cameraAnim) {
        m_cameraAnim->stop();
        m_cameraAnim->deleteLater();
        m_cameraAnim = nullptr;
    }
    const float factor = std::pow(0.88f, float(delta) / 120.0f);
    // Allow macro zoom down to 0.28 so the subtle 35um copper relief under silkscreen is clearly inspectable!
    m_distance = qBound(0.28f, m_distance * factor, 9.0f);
    emit userCameraAdjusted();
    update();
    event->accept();
}

void Pcb3DPreviewWidget::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && m_hasBoard) {
        resetCamera(true);
        event->accept();
        return;
    }
    QOpenGLWidget::mouseDoubleClickEvent(event);
}
