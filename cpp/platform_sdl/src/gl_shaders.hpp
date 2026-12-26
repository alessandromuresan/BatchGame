#pragma once
// The GLSL 3.30 programs of GlRenderer. Internal to bg_platform_sdl.
//
// A lit frame: shadow maps (the sun's, and a cube per shadowed point light), the scene in linear
// HDR radiance (UE's default lit shading), then bloom (a downsample and upsample chain) and a
// composite pass (bloom, exposure, vignette, UE's filmic tone curve, sRGB) into the 8-bit target
// the overlay draws on. The CPU twin of the tone curve is bg::gfx::filmicToneCurve: keep them alike.

namespace bg::sdl::shaders {

constexpr int MaxJoints = 80;
constexpr int MaxPoints = 32;
constexpr int MaxShadowed = 4;
constexpr int EmitSteps = 32; // the emissive table has EmitSteps + 1 entries

constexpr const char* MeshVertex = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
uniform mat4 uViewProjection;
uniform mat4 uModel;
uniform float uTextureSize;
uniform vec2 uSnap; // half the size of the screen whose whole pixels corners snap to (0: none)
out vec3 vNormal;
out vec3 vWorld;
out vec4 vColor;
out vec2 vTexture;
noperspective out vec2 vTextureAffine;
vec4 snapped(vec4 clip) {
    if (uSnap.x > 0.0 && clip.w > 0.0) clip.xy = floor(clip.xy / clip.w * uSnap + 0.5) / uSnap * clip.w;
    return clip;
}
void main() {
    vNormal = transpose(inverse(mat3(uModel))) * aNormal; // correct under non-uniform scaling
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorld = world.xyz;
    vColor = vec4(1.0);
    // Floors from above; walls along their length, from the ground up.
    vec3 n = normalize(vNormal);
    vec2 across = normalize(vec2(n.z, -n.x) + vec2(1e-6, 0.0));
    vTexture = (abs(n.y) > 0.7 ? world.xz : vec2(dot(world.xz, across), -world.y)) / max(uTextureSize, 1.0);
    vTextureAffine = vTexture;
    gl_Position = snapped(uViewProjection * world);
}
)";

constexpr const char* SkinnedVertex = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in float aJoint;
uniform mat4 uViewProjection;
uniform mat4 uModel;
uniform mat4 uJoints[80];
uniform vec2 uSnap; // half the size of the screen whose whole pixels corners snap to (0: none)
out vec3 vNormal;
out vec3 vWorld;
out vec4 vColor;
out vec2 vTexture;
noperspective out vec2 vTextureAffine;
vec4 snapped(vec4 clip) {
    if (uSnap.x > 0.0 && clip.w > 0.0) clip.xy = floor(clip.xy / clip.w * uSnap + 0.5) / uSnap * clip.w;
    return clip;
}
void main() {
    mat4 skin = uModel * uJoints[int(aJoint + 0.5)];
    vec4 world = skin * vec4(aPosition, 1.0);
    vWorld = world.xyz;
    vNormal = mat3(skin) * aNormal; // joints are rigid, the model scale uniform
    vColor = aColor;
    vTexture = vTextureAffine = vec2(0.0);
    gl_Position = snapped(uViewProjection * world);
}
)";

constexpr const char* MeshFragment = R"(#version 330 core
in vec3 vNormal;
in vec3 vWorld;
in vec4 vColor;
in vec2 vTexture;
noperspective in vec2 vTextureAffine;
uniform sampler2D uSurface;
uniform int uTextured;
uniform int uAffine;
uniform vec4 uColor;
uniform float uEmissive;
uniform vec3 uLightDirection; // toward the light (plain look)
uniform int uLit;
uniform vec3 uEye;
uniform float uRoughness;
uniform float uSpecular;
uniform float uMetallic;
uniform vec3 uAmbient;
uniform vec3 uSunDirection;
uniform vec3 uSunColor;
uniform int uSunShadowOn;
uniform mat4 uSunMatrix;
uniform float uSunTexel; // world units
uniform sampler2DShadow uSunShadow;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform float uFogFalloff;
uniform int uPointCount;
uniform vec4 uPointPositionRadius[32];
uniform vec4 uPointColorSlot[32]; // colour * candela, shadow slot (-1: none)
uniform samplerCubeShadow uPointShadow0;
uniform samplerCubeShadow uPointShadow1;
uniform samplerCubeShadow uPointShadow2;
uniform samplerCubeShadow uPointShadow3;
uniform float uCubeTexel; // radians per shadow texel
uniform float uEmit[33];  // emitted radiance by display value, in steps of 1/32
out vec4 fragColor;

const float Pi = 3.14159265;

vec3 decodeSrgb(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

float emitted(float v) {
    float x = clamp(v, 0.0, 1.0) * 32.0;
    int i = min(int(x), 31);
    return mix(uEmit[i], uEmit[i + 1], x - float(i));
}

// UE's default lit specular: GGX distribution, Smith joint visibility (approximate), Schlick.
vec3 specularGgx(vec3 specColor, float a2, float NoV, float NoL, float NoH, float VoH) {
    float d = (NoH * a2 - NoH) * NoH + 1.0;
    float D = a2 / (Pi * d * d);
    float a = sqrt(a2);
    float vis = 0.5 / (NoL * (NoV * (1.0 - a) + a) + NoV * (NoL * (1.0 - a) + a));
    float fc = pow(1.0 - VoH, 5.0);
    vec3 F = clamp(50.0 * specColor.g, 0.0, 1.0) * fc + (1.0 - fc) * specColor;
    return D * vis * F;
}

// UE's EnvBRDFApprox (Karis): the ambient's specular share.
vec3 envBrdf(vec3 specColor, float roughness, float NoV) {
    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    return specColor * ab.x + ab.y;
}

float sunShadow(vec3 n, float NoL) {
    if (uSunShadowOn == 0) return 1.0;
    vec3 p = vWorld + n * uSunTexel * (1.0 + 2.0 * (1.0 - NoL));
    vec4 c = uSunMatrix * vec4(p, 1.0);
    vec3 s = c.xyz / c.w * 0.5 + 0.5;
    if (any(lessThan(s, vec3(0.0))) || any(greaterThan(s, vec3(1.0)))) return 1.0;
    vec2 texel = 1.0 / vec2(textureSize(uSunShadow, 0));
    float ref = s.z - 0.0005;
    float sum = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) sum += texture(uSunShadow, vec3(s.xy + vec2(x, y) * texel * 1.25, ref));
    return sum / 9.0;
}

const vec2 Disc[8] = vec2[](vec2(-0.613, 0.617), vec2(0.170, -0.040), vec2(-0.299, 0.792), vec2(0.645, 0.493),
                            vec2(-0.651, -0.717), vec2(0.421, -0.904), vec2(0.084, 0.981), vec2(-0.925, 0.042));

float cubeShadow(samplerCubeShadow map, vec3 light, float radius, vec3 n, float NoL) {
    float d = length(vWorld - light);
    float texel = d * uCubeTexel; // world size of a shadow texel here
    vec3 p = vWorld + n * texel * (1.0 + 2.0 * (1.0 - NoL));
    vec3 dir = p - light;
    float ref = (length(dir) - texel) / radius;
    vec3 f = normalize(dir);
    vec3 ax = normalize(cross(f, abs(f.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 ay = cross(f, ax);
    float spread = 2.0 * uCubeTexel;
    float sum = 0.0;
    for (int i = 0; i < 8; i++) sum += texture(map, vec4(f + (ax * Disc[i].x + ay * Disc[i].y) * spread, ref));
    return sum / 8.0;
}

float pointShadow(int slot, vec3 light, float radius, vec3 n, float NoL) {
    if (slot == 0) return cubeShadow(uPointShadow0, light, radius, n, NoL);
    if (slot == 1) return cubeShadow(uPointShadow1, light, radius, n, NoL);
    if (slot == 2) return cubeShadow(uPointShadow2, light, radius, n, NoL);
    if (slot == 3) return cubeShadow(uPointShadow3, light, radius, n, NoL);
    return 1.0;
}

void main() {
    vec4 base = uColor * vColor;
    // Half is 1, on display values: as the PlayStation tints its textures.
    vec3 texel = texture(uSurface, uAffine != 0 ? vTextureAffine : vTexture).rgb;
    if (uTextured != 0) base.rgb = min(base.rgb * texel * 2.0, vec3(1.0));
    vec3 n = normalize(vNormal);
    if (uLit == 0) {
        float diffuse = max(dot(n, uLightDirection), 0.0);
        float sky = 0.5 + 0.5 * n.y;                    // a little more light from above than below
        float lit = 0.28 + 0.14 * sky + 0.62 * diffuse;
        fragColor = vec4(base.rgb * mix(lit, 1.0, uEmissive), base.a);
        return;
    }
    vec3 albedo = decodeSrgb(base.rgb);
    vec3 diffuseColor = albedo * (1.0 - uMetallic);
    vec3 specColor = mix(vec3(0.08 * uSpecular), albedo, uMetallic);
    float roughness = clamp(uRoughness, 0.04, 1.0);
    float a2 = roughness * roughness * roughness * roughness;
    vec3 v = normalize(uEye - vWorld);
    float NoV = clamp(abs(dot(n, v)) + 1e-5, 0.0, 1.0);

    // Ambient: a uniform surround of that illuminance.
    vec3 radiance = uAmbient / Pi * (diffuseColor + envBrdf(specColor, roughness, NoV));
    if (dot(uSunColor, uSunColor) > 0.0) {
        float NoL = dot(n, uSunDirection);
        if (NoL > 0.0) {
            vec3 h = normalize(v + uSunDirection);
            vec3 brdf = diffuseColor / Pi + specularGgx(specColor, a2, NoV, NoL, clamp(dot(n, h), 0.0, 1.0), clamp(dot(v, h), 0.0, 1.0));
            radiance += uSunColor * NoL * sunShadow(n, NoL) * brdf;
        }
    }
    for (int i = 0; i < uPointCount; i++) {
        vec3 light = uPointPositionRadius[i].xyz;
        float r = uPointPositionRadius[i].w;
        vec3 toLight = light - vWorld;
        float d = length(toLight);
        if (d >= r) continue;
        vec3 l = toLight / max(d, 0.001);
        float NoL = dot(n, l);
        if (NoL <= 0.0) continue;
        float window = clamp(1.0 - pow(d / r, 4.0), 0.0, 1.0);
        float metres = d / 100.0;
        // Inverse square, softened up close (the original's lights read as broad and soft).
        vec3 illuminance = uPointColorSlot[i].rgb * (window * window / (metres * metres + 2.0)) * NoL;
        int slot = int(uPointColorSlot[i].w);
        if (slot >= 0) illuminance *= pointShadow(slot, light, r, n, NoL);
        vec3 h = normalize(v + l);
        radiance += illuminance * (diffuseColor / Pi + specularGgx(specColor, a2, NoV, NoL, clamp(dot(n, h), 0.0, 1.0), clamp(dot(v, h), 0.0, 1.0)));
    }
    vec3 emission = vec3(emitted(base.r), emitted(base.g), emitted(base.b));
    vec3 color = mix(radiance, emission, uEmissive);

    // Exponential height fog along the view ray.
    vec3 ray = vWorld - uEye;
    float len = length(ray);
    float falloff = uFogFalloff / 1000.0;
    float k = falloff * ray.y;
    float hf = abs(k) > 0.0001 ? (1.0 - exp(-k)) / k : 1.0;
    float fog = 1.0 - exp(-(uFogDensity / 1000.0) * exp(-falloff * uEye.y) * len * hf);
    color = mix(color, uFogColor, clamp(fog, 0.0, 1.0));
    fragColor = vec4(color, base.a);
}
)";

// Shadow maps: depth only. The cube maps keep the distance to the light over its radius.
constexpr const char* ShadowFragment = R"(#version 330 core
void main() {}
)";

constexpr const char* CubeShadowFragment = R"(#version 330 core
in vec3 vWorld;
uniform vec3 uLightPosition;
uniform float uLightRadius;
void main() { gl_FragDepth = length(vWorld - uLightPosition) / uLightRadius; }
)";

// Full-screen passes: one triangle, no vertex buffer.
constexpr const char* ScreenVertex = R"(#version 330 core
out vec2 vUv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Bloom down: the 13-tap filter of Jimenez (Call of Duty: Advanced Warfare), with Karis's
// luminance weights on the first step so lone bright pixels do not flicker.
constexpr const char* BloomDownFragment = R"(#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;
uniform int uFirst;
out vec4 fragColor;
vec3 at(float x, float y) { return min(texture(uSource, vUv + vec2(x, y) * uTexel).rgb, vec3(60000.0)); }
float karis(vec3 c) { return 1.0 / (1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722))); }
void main() {
    vec3 a = at(-2.0, 2.0), b = at(0.0, 2.0), c = at(2.0, 2.0);
    vec3 d = at(-2.0, 0.0), e = at(0.0, 0.0), f = at(2.0, 0.0);
    vec3 g = at(-2.0, -2.0), h = at(0.0, -2.0), i = at(2.0, -2.0);
    vec3 j = at(-1.0, 1.0), k = at(1.0, 1.0), l = at(-1.0, -1.0), m = at(1.0, -1.0);
    vec3 result;
    if (uFirst == 1) {
        vec3 g0 = (j + k + l + m) * 0.25, g1 = (a + b + d + e) * 0.25, g2 = (b + c + e + f) * 0.25;
        vec3 g3 = (d + e + g + h) * 0.25, g4 = (e + f + h + i) * 0.25;
        float w0 = 0.5 * karis(g0), w1 = 0.125 * karis(g1), w2 = 0.125 * karis(g2), w3 = 0.125 * karis(g3), w4 = 0.125 * karis(g4);
        result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    } else {
        result = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    }
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
)";

// Bloom up: a 3x3 tent of the smaller level, added to this level's own (weighted) image by the
// blend (ONE, SRC_ALPHA): out = tent * uScale + level * uKeep.
constexpr const char* BloomUpFragment = R"(#version 330 core
in vec2 vUv;
uniform sampler2D uSource;
uniform vec2 uTexel;
uniform float uScale;
uniform float uKeep;
out vec4 fragColor;
vec3 at(float x, float y) { return texture(uSource, vUv + vec2(x, y) * uTexel).rgb; }
void main() {
    vec3 sum = at(0.0, 0.0) * 4.0 + (at(-1.0, 0.0) + at(1.0, 0.0) + at(0.0, -1.0) + at(0.0, 1.0)) * 2.0 +
               at(-1.0, -1.0) + at(1.0, -1.0) + at(-1.0, 1.0) + at(1.0, 1.0);
    fragColor = vec4(sum / 16.0 * uScale, uKeep);
}
)";

constexpr const char* CompositeFragment = R"(#version 330 core
in vec2 vUv;
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform vec2 uBloomTexel;
uniform float uBloomIntensity;
uniform float uExposure;
uniform float uVignette;
uniform vec2 uViewport;
uniform int uLit;
out vec4 fragColor;

// UE's filmic tone curve (default settings) in ACES AP1; see bg::gfx::filmicToneCurve.
const mat3 SrgbToAp1 = mat3(0.61319, 0.07021, 0.02062, 0.33951, 0.91634, 0.10957, 0.04737, 0.01345, 0.86961);
const mat3 Ap1ToSrgb = mat3(1.70505, -0.13026, -0.02400, -0.62179, 1.14080, -0.12897, -0.08326, -0.01055, 1.15297);
const vec3 Ap1Luma = vec3(0.2722287, 0.6740818, 0.0536895);

vec3 filmic(vec3 linear) {
    const float Slope = 0.88, Toe = 0.55, Shoulder = 0.26, BlackClip = 0.0, WhiteClip = 0.04;
    const float ToeScale = 1.0 + BlackClip - Toe, ShoulderScale = 1.0 + WhiteClip - Shoulder;
    float bt = (0.18 + BlackClip) / ToeScale - 1.0;
    float toeMatch = log(0.18) / log(10.0) - 0.5 * log((1.0 + bt) / (1.0 - bt)) * (ToeScale / Slope);
    float straightMatch = (1.0 - Toe) / Slope - toeMatch;
    float shoulderMatch = Shoulder / Slope - straightMatch;

    vec3 c = SrgbToAp1 * linear;
    c = mix(vec3(dot(c, Ap1Luma)), c, 0.96);
    vec3 l = log(max(c, vec3(1e-10))) / log(10.0);
    vec3 straight = Slope * (l + straightMatch);
    vec3 toe = -BlackClip + 2.0 * ToeScale / (1.0 + exp(-2.0 * Slope / ToeScale * (l - toeMatch)));
    vec3 shoulder = 1.0 + WhiteClip - 2.0 * ShoulderScale / (1.0 + exp(2.0 * Slope / ShoulderScale * (l - shoulderMatch)));
    toe = mix(straight, toe, vec3(lessThan(l, vec3(toeMatch))));
    shoulder = mix(straight, shoulder, vec3(greaterThan(l, vec3(shoulderMatch))));
    vec3 t = clamp((l - toeMatch) / (shoulderMatch - toeMatch), 0.0, 1.0);
    if (shoulderMatch < toeMatch) t = 1.0 - t;
    t = (3.0 - 2.0 * t) * t * t;
    vec3 tone = mix(toe, shoulder, t);
    tone = max(mix(vec3(dot(tone, Ap1Luma)), tone, 0.93), vec3(0.0));
    return max(Ap1ToSrgb * tone, vec3(0.0));
}

vec3 encodeSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

vec3 bloomAt(float x, float y) { return texture(uBloom, vUv + vec2(x, y) * uBloomTexel).rgb; }

void main() {
    vec3 c = texelFetch(uScene, ivec2(gl_FragCoord.xy), 0).rgb;
    if (uLit == 0) {
        fragColor = vec4(c, 1.0);
        return;
    }
    vec3 bloom = bloomAt(0.0, 0.0) * 4.0 + (bloomAt(-1.0, 0.0) + bloomAt(1.0, 0.0) + bloomAt(0.0, -1.0) + bloomAt(0.0, 1.0)) * 2.0 +
                 bloomAt(-1.0, -1.0) + bloomAt(1.0, -1.0) + bloomAt(-1.0, 1.0) + bloomAt(1.0, 1.0);
    c += bloom / 16.0 * uBloomIntensity;
    // UE's vignette: the natural cos^4 falloff, in the scene's linear light.
    float aspect = uViewport.x / uViewport.y;
    vec2 p = (vUv * 2.0 - 1.0) * vec2(1.0, 1.0 / aspect) * (sqrt(2.0) / sqrt(1.0 + 1.0 / (aspect * aspect))) * uVignette;
    float cos2 = 1.0 / (dot(p, p) + 1.0);
    c *= uExposure * cos2 * cos2;
    fragColor = vec4(encodeSrgb(filmic(c)), 1.0);
}
)";

constexpr const char* OverlayVertex = R"(#version 330 core
layout(location = 0) in vec2 aPixel;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec2 aUv;
uniform vec2 uViewport;
out vec4 vColor;
out vec2 vUv;
void main() {
    vColor = aColor;
    vUv = aUv;
    gl_Position = vec4(aPixel.x / uViewport.x * 2.0 - 1.0, 1.0 - aPixel.y / uViewport.y * 2.0, 0.0, 1.0);
}
)";

constexpr const char* OverlayFragment = R"(#version 330 core
in vec4 vColor;
in vec2 vUv;
uniform sampler2D uTexture;
out vec4 fragColor;
void main() { fragColor = vColor * texture(uTexture, vUv); }
)";

} // namespace bg::sdl::shaders
