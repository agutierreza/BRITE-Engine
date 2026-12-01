#version 330

// BRITE's PBR surface shader: Cook-Torrance with up to MAX_LIGHTS analytic
// lights, plus either image-based lighting from the pass's environment map or
// a flat ambient term when the pass has none.
//
// COMPILED INTO THE ENGINE. CMakeLists.txt reads this file and pbr.vs at
// configure time into a generated header of string literals, and the backend
// loads them with LoadShaderFromMemory -- so a client stages nothing to draw a
// lit model. This file is the source of truth; editing it triggers a
// reconfigure. (Keep it free of a byte-order mark. GLSL wants "#version"
// first, and the whole file becomes the embedded string, so a mark would be
// the first thing the compiler sees. Some drivers accept that; a stricter
// one need not.)

#define MAX_LIGHTS              4
#define LIGHT_DIRECTIONAL       0
#define LIGHT_POINT             1
#define PI 3.14159265358979323846

// THE VARIANTS. The backend compiles this shader once per feature set a pass
// asks for, with these defined after the #version line, and picks the program
// at draw time -- so a pixel never pays for a shadow loop it does not use. Each
// is 0 unless defined. (The environment map stays a uniform branch: as a
// variant it moved the 8-bit picture of a pass without one by a step on a few
// multisampled pixels, and an untouched pass must draw exactly as before.)
//   BRITE_HDR              1: an HDR pass (RenderPass.hpp, PostSettings)
//   BRITE_SHADOW_CASCADES  1..4: the pass's sun casts shadows, in this many cascades
//   BRITE_SHADOW_FILTER    0 hard, 1 PCF 3x3, 2 Poisson 16 (ShadowFilter)
//   BRITE_REFLECTIONS      1: a draw of the pass reflects (PBRMaterial::Reflection)
#ifndef BRITE_HDR
#define BRITE_HDR 0
#endif
#ifndef BRITE_SHADOW_CASCADES
#define BRITE_SHADOW_CASCADES 0
#endif
#ifndef BRITE_SHADOW_FILTER
#define BRITE_SHADOW_FILTER 1
#endif
#ifndef BRITE_REFLECTIONS
#define BRITE_REFLECTIONS 0
#endif

#include "tone_curve.glsl"

struct Light {
    int enabled;
    int type;
    vec3 position;   // point lights: where the light is
    vec3 direction;  // directional lights: the direction the light TRAVELS, unit length
    vec4 color;
    float intensity;
};

in vec3 fragPosition;
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;
in mat3 TBN;

out vec4 finalColor;

uniform int numOfLights;
uniform sampler2D albedoMap;
// Metalness, roughness and occlusion, each its own map and each read from the
// channel glTF packs it in: metal in blue, roughness in green, occlusion in red.
// A greyscale map -- raylib's split of a file's metal-roughness texture, or a
// caller's own -- has the value in every channel, so it reads the same.
uniform sampler2D metallicMap;
uniform sampler2D roughnessMap;
uniform sampler2D occlusionMap;
uniform sampler2D normalMap;
uniform sampler2D emissiveMap;

// IBL Maps - using sampler2D for equirectangular panoramas
uniform sampler2D irradianceMap;
uniform sampler2D prefilterMap;
uniform int useIBL;

uniform vec2 tiling;
uniform vec2 offset;

uniform int useTexAlbedo;
uniform int useTexNormal;
uniform int useTexMetallic;
uniform int useTexRoughness;
uniform int useTexOcclusion;
uniform int useTexEmissive;

// raylib's per-draw diffuse colour: the material colour times the draw tint.
// This is how ModelDrawCommand's Material.AlbedoTint reaches the shader.
uniform vec4  colDiffuse;
uniform float metallicValue;
uniform float roughnessValue;
// PBRMaterial::Specular (KHR_materials_specular's specularFactor): a non-metal's reflectance runs from 0.04 x this head
// on to this at a grazing angle. 1 is the usual dielectric; 0 is matte.
uniform float specularFactor;
// glTF's occlusionTexture.strength: 0 leaves the ambient untouched, 1 is the map
// in full.
uniform float occlusionStrength;

uniform Light lights[MAX_LIGHTS];
uniform vec3 viewPos;

uniform vec3 ambientColor;
uniform float ambient;

// 1: the material is unlit, and main() writes its albedo as authored.
uniform int unlit;

// 1: alpha is a cut-out at alphaCutoff (glTF's MASK); 0: it blends as the tint
// and vertex colour say, and the texture's alpha is ignored (glTF's OPAQUE).
uniform int alphaMask;
// 1: glTF's BLEND, which counts the albedo texture's alpha too; 0: the texture's alpha is ignored.
uniform int alphaBlend;
uniform float alphaCutoff;

// The light a surface gives off, linear RGB, strength included; black is none.
uniform vec3 emissiveLight;

// glTF's normalTexture.scale: how far the map's x and y tilt the surface. 0 is
// flat, 1 the map as authored.
uniform float normalScale;

// 1: the back face is drawn too, and lit with its normal turned to face the
// viewer (glTF's doubleSided).
uniform int doubleSided;

// Distance fog, the pass's: fogColor is sRGB, as a Color is authored, and the
// distances are world units from viewPos.
uniform int fogEnabled;
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;

// The HDR variant writes the fragment as linear light for the backend's tone
// map, with no curve and no gamma here, and every colour authored as what the
// screen shows -- the unlit albedo, the fog's colour -- is run back through the
// curve at this exposure so it still shows as authored. Without it, the pass's
// 8-bit picture, as this shader always drew it.
uniform float exposure;

#if BRITE_REFLECTIONS
// REFLECTIONS (RenderPass.hpp, ReflectionSettings; PBRMaterial::Reflection).
uniform int reflection;           // 0 none, 1 the sky, 2 the planar reflection
uniform float reflectionF0;       // Schlick's F0
uniform float reflectionDistortion;
uniform vec3 skyColor;            // authored, as what the screen shows
uniform sampler2D planarMap;      // the world seen from the mirrored camera
uniform mat4 planarMatrix;        // world -> the mirrored camera's clip space
#endif

#if BRITE_SHADOW_CASCADES > 0
// SUN SHADOWS (RenderPass.hpp, ShadowSettings). One depth atlas, a tile per
// cascade (shadowRect: the tile's offset in xy, its size in zw); a fragment
// takes the first cascade whose far edge, along the view, lies beyond it.
uniform int shadowLight;                  // which of lights[] casts
uniform sampler2DShadow shadowMap;
uniform mat4 shadowMatrix[BRITE_SHADOW_CASCADES];
uniform vec4 shadowRect[BRITE_SHADOW_CASCADES];
uniform float cascadeFar[BRITE_SHADOW_CASCADES];
uniform float cascadeTexel[BRITE_SHADOW_CASCADES]; // world units a texel of each cascade
uniform vec2 shadowTexelUV;               // one texel of the atlas, in uv
uniform float shadowDepthBias;            // in the map's 0..1 depth
uniform float shadowNormalBias;           // in texels of the fragment's cascade
uniform vec3 viewForward;                 // the camera's unit forward
#endif

vec2 SampleSphericalMap(vec3 v)
{
    vec2 uv = vec2(atan(v.z, v.x), asin(v.y));
    uv *= vec2(0.1591, 0.3183);
    uv += 0.5;
    return uv;
}

// Schlick's Fresnel from refl head on to f90 at a grazing angle.
vec3 SchlickFresnel(float hDotV, vec3 refl, float f90)
{
    return refl + (vec3(f90) - refl)*pow(clamp(1.0 - hDotV, 0.0, 1.0), 5.0);
}

// The environment's Fresnel, which a rough surface reaches less of at a grazing angle: toward f90 x (1 - roughness).
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness, float f90)
{
    return F0 + (max(vec3(f90*(1.0 - roughness)), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float GgxDistribution(float nDotH,float roughness)
{
    float a = roughness*roughness*roughness*roughness;
    float d = nDotH*nDotH*(a - 1.0) + 1.0;
    d = PI*d*d;
    return (a/max(d,0.0000001));
}

float GeomSmith(float nDotV,float nDotL,float roughness)
{
    float r = roughness + 1.0;
    float k = r*r/8.0;
    float ik = 1.0 - k;
    float ggx1 = nDotV/(nDotV*ik + k);
    float ggx2 = nDotL/(nDotL*ik + k);
    return ggx1*ggx2;
}

vec2 EnvBRDFApprox(float Roughness, float NoV)
{
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = Roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    return AB;
}

#if BRITE_SHADOW_CASCADES > 0
#if BRITE_SHADOW_FILTER == 2
const vec2 POISSON[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725), vec2(-0.094184101, -0.92938870),
    vec2(0.34495938, 0.29387760), vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379), vec2(0.44323325, -0.97511554),
    vec2(0.53742981, -0.47373420), vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590), vec2(0.19984126, 0.78641367),
    vec2(0.14383161, -0.14100790));
#endif

// How much of the casting light reaches this point, 0..1. The point is pushed
// along its surface's normal by NormalBias texels of its cascade -- more where
// the surface turns away from the light, where acne starts -- so a surface does
// not shadow itself; the lookup is held a few texels inside the cascade's tile
// so a filter never reads the next tile; and the shadow fades out over the last
// tenth of the distance, so its far edge never shows as a line.
float SunShadow(vec3 worldPos, vec3 geometricNormal, vec3 L)
{
    float along = dot(worldPos - viewPos, viewForward);
    float reach = cascadeFar[BRITE_SHADOW_CASCADES - 1];
    if (along > reach) return 1.0;
    int c = 0;
    for (int i = 0; i < BRITE_SHADOW_CASCADES - 1; i++)
        if (along > cascadeFar[i]) c = i + 1;

    float facing = clamp(dot(geometricNormal, L), 0.0, 1.0);
    vec3 p = worldPos + geometricNormal*shadowNormalBias*cascadeTexel[c]*(1.0 - 0.5*facing);
    vec4 clip = shadowMatrix[c]*vec4(p, 1.0);
    vec3 q = clip.xyz/clip.w*0.5 + 0.5;
    if (q.z >= 1.0) return 1.0;
    vec2 lo = shadowRect[c].xy + 3.0*shadowTexelUV;
    vec2 hi = shadowRect[c].xy + shadowRect[c].zw - 3.0*shadowTexelUV;
    vec2 uv = clamp(shadowRect[c].xy + q.xy*shadowRect[c].zw, lo, hi);
    float z = q.z - shadowDepthBias;

    float lit = 0.0;
#if BRITE_SHADOW_FILTER == 0
    lit = texture(shadowMap, vec3(uv, z));
#elif BRITE_SHADOW_FILTER == 1
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += texture(shadowMap, vec3(uv + vec2(x, y)*shadowTexelUV, z));
    lit /= 9.0;
#else
    // Sixteen taps on a disc of 2.5 texels, turned per pixel by interleaved
    // gradient noise so the pattern does not band.
    float angle = 6.2831853*fract(52.9829189*fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    mat2 turn = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
    for (int i = 0; i < 16; i++)
        lit += texture(shadowMap, vec3(uv + turn*POISSON[i]*2.5*shadowTexelUV, z));
    lit /= 16.0;
#endif
    float fade = clamp((reach - along)/(0.1*reach), 0.0, 1.0);
    return mix(1.0, lit, fade);
}
#endif

#if BRITE_REFLECTIONS
// The normal the surface is lit by -- after its normal map, turned toward the viewer on a back face -- kept by
// ComputePBR for the reflection, so a normal map's ripples move the Fresnel and break up a planar reflection.
vec3 shadingNormal = vec3(0.0, 0.0, 1.0);

// Schlick's Fresnel: how much of the reflection a surface shows at this angle, F0 head on to 1 at a grazing angle.
float ReflectionFresnel(vec3 N, vec3 V)
{
    return reflectionF0 + (1.0 - reflectionF0)*pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 5.0);
}

// What the surface reflects, and whether it is LIGHT or a colour authored as the screen shows it (0..1): the planar
// map where the point projects into it -- light in an HDR pass, a shown colour in any other, as the pass drew it --
// else the environment map along the reflected ray, which is light, as the lit shader's ambient reads it; else the
// sky colour, authored.
vec3 ReflectedColour(vec3 N, vec3 V, out bool isLight)
{
    if (reflection == 2)
    {
        vec4 clip = planarMatrix*vec4(fragPosition, 1.0);
        vec2 uv = clip.xy/clip.w*0.5 + 0.5 + N.xz*reflectionDistortion;
        isLight = BRITE_HDR == 1;
        return texture(planarMap, clamp(uv, 0.0, 1.0)).rgb;
    }
    if (useIBL == 1)
    {
        isLight = true;
        return max(textureLod(prefilterMap, SampleSphericalMap(reflect(-V, N)), 0.0).rgb, vec3(0.0));
    }
    isLight = false;
    return skyColor;
}
#endif

vec3 ComputePBR()
{
    // Albedo is the draw tint times the vertex colour, times the albedo texture
    // when there is one. Colours are authored in sRGB -- a Color of (255, 0, 0)
    // is meant to LOOK pure red -- so they are linearised here and the result is
    // gamma-encoded again in main(). Without this a mid-grey vertex colour
    // renders far too dark.
    vec3 albedo = pow(colDiffuse.rgb*fragColor.rgb, vec3(2.2));
    if (useTexAlbedo == 1) albedo *= pow(texture(albedoMap, fragTexCoord*tiling + offset).rgb, vec3(2.2));

    // Factor times map, as glTF defines them: the factor alone where there is
    // no map. Occlusion darkens only the ambient light below -- the light no
    // single source casts -- and never the lights'.
    float metallic = metallicValue;
    float roughness = roughnessValue;
    float ao = 1.0;
    if (useTexMetallic == 1) metallic *= texture(metallicMap, fragTexCoord*tiling + offset).b;
    if (useTexRoughness == 1) roughness *= texture(roughnessMap, fragTexCoord*tiling + offset).g;
    if (useTexOcclusion == 1) ao = 1.0 + occlusionStrength*(texture(occlusionMap, fragTexCoord*tiling + offset).r - 1.0);
    metallic = clamp(metallic, 0.0, 1.0);
    roughness = clamp(roughness, 0.04, 1.0);
    ao = clamp(ao, 0.0, 1.0);

    // The normal map, in the tangent frame: x along the texture's u, y toward
    // the top of the texture, z out of the surface, each stored as 0..1. Its x
    // and y are scaled by normalScale, as glTF defines.
    vec3 N = normalize(fragNormal);
    if (useTexNormal == 1)
    {
        vec3 tilt = texture(normalMap, fragTexCoord*tiling + offset).rgb*2.0 - 1.0;
        tilt.xy *= normalScale;
        N = normalize(normalize(tilt)*TBN);
    }
    // A back face seen from behind is lit as the surface facing the viewer is,
    // which is the face whose normal points the other way -- after the normal
    // map, which is authored for the front.
    if (doubleSided == 1 && !gl_FrontFacing) N = -N;
#if BRITE_REFLECTIONS
    shadingNormal = N;
#endif

    // SPECULAR ANTI-ALIASING, under an HDR pass only (the 8-bit path is kept
    // exactly as it drew). A highlight narrower than the pixels that carry it
    // shows as single-pixel sparkles that come and go as the surface moves, and
    // light above white makes them bloom. Kaplanyan et al. (2016) and
    // Tokuyoshi and Kaplanyan (2019): the spread of the normal across a pixel, the variance of its screen-space
    // derivatives, is added to the GGX distribution's alpha squared -- here
    // roughness^4, as GgxDistribution reads it -- held to 0.18 so a sharp edge
    // between two flat faces does not turn the whole face matte. A flat or
    // gently curved surface, whose normal barely moves between pixels, keeps
    // its roughness.
#if BRITE_HDR
    {
        vec3 du = dFdx(N);
        vec3 dv = dFdy(N);
        float variance = 0.25*(dot(du, du) + dot(dv, dv));
        float kernel = min(2.0*variance, 0.18);
        roughness = pow(clamp(pow(roughness, 4.0) + kernel, 0.0, 1.0), 0.25);
    }
#endif

    vec3 V = normalize(viewPos - fragPosition);
    vec3 R = reflect(-V, N);

    // The light the surface gives off, added to what falls on it. emissiveLight
    // is linear and already carries the strength; the map, like the albedo, is
    // authored in sRGB and is linearised.
    vec3 emissive = emissiveLight;
    if (useTexEmissive == 1) emissive *= pow(texture(emissiveMap, fragTexCoord*tiling + offset).rgb, vec3(2.2));

    // The reflectance: a non-metal's 0.04 head on and all of it at a grazing angle, each times the material's
    // Specular; a metal's is its albedo head on and all of it at a grazing angle, whatever Specular says. At Specular 1
    // both are exactly what they always were.
    float specularShare = clamp(specularFactor, 0.0, 1.0);
    vec3 F0 = vec3(0.04*specularShare);
    F0 = mix(F0, albedo, metallic);
    float F90 = specularShare + (1.0 - specularShare)*metallic;
    vec3 Lo = vec3(0.0);

    for (int i = 0; i < numOfLights; i++)
    {
        if (lights[i].enabled == 0) continue;

        vec3 L;
        vec3 radiance;
        if (lights[i].type == LIGHT_DIRECTIONAL)
        {
            // A sun: parallel rays and no falloff. L points TOWARD the light,
            // which is against the direction it travels.
            L = normalize(-lights[i].direction);
            radiance = lights[i].color.rgb*lights[i].intensity;
        }
        else
        {
            vec3 toLight = lights[i].position - fragPosition;
            float dist = length(toLight);
            L = toLight/max(dist, 0.0001);
            float attenuation = 1.0/(dist*dist*0.23);
            radiance = lights[i].color.rgb*lights[i].intensity*attenuation;
        }
#if BRITE_SHADOW_CASCADES > 0
        // The shadow darkens the casting light's term alone: the other lights
        // and the ambient still reach the shaded side.
        if (i == shadowLight)
            radiance *= SunShadow(fragPosition, normalize(fragNormal), L);
#endif
        vec3 H = normalize(V + L);

        float nDotV = max(dot(N,V), 0.0000001);
        float nDotL = max(dot(N,L), 0.0000001);
        float hDotV = max(dot(H,V), 0.0);
        float nDotH = max(dot(N,H), 0.0);

        float D = GgxDistribution(nDotH, roughness);
        float G = GeomSmith(nDotV, nDotL, roughness);
        vec3 F = SchlickFresnel(hDotV, F0, F90);

        vec3 numerator    = D * G * F;
        float denominator = 4.0 * nDotV * nDotL;
        vec3 specular     = numerator / max(denominator, 0.001);

        vec3 kS = F;
        vec3 kD = vec3(1.0) - kS;
        kD *= 1.0 - metallic;

        Lo += (kD * albedo / PI + specular) * radiance * nDotL;
    }

    vec3 ambientFinal = vec3(0.0);
    if (useIBL == 1) {
        vec3 F = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, roughness, F90);
        vec3 kS = F;
        vec3 kD = 1.0 - kS;
        kD *= 1.0 - metallic;

        // Sample equirectangular panorama
        vec2 envUV = SampleSphericalMap(N);
        vec2 refUV = SampleSphericalMap(R);

        // Approximate irradiance by sampling a high mip level
        const float MAX_REFLECTION_LOD = 8.0;
        vec3 irradiance = textureLod(irradianceMap, envUV, MAX_REFLECTION_LOD * 0.8).rgb;
        vec3 diffuse      = irradiance * albedo;

        // Sample prefilter map at mip level based on roughness
        vec3 prefilteredColor = textureLod(prefilterMap, refUV, roughness * MAX_REFLECTION_LOD).rgb;

        // Use analytical BRDF instead of texture LUT: the split sum's scale on F0 and its bias on F90.
        vec2 brdf = EnvBRDFApprox(roughness, max(dot(N, V), 0.0));
        vec3 reflected = prefilteredColor * (F * brdf.x + F90 * brdf.y);

        ambientFinal = (kD * diffuse + reflected) * ao;
    } else {
        // The flat ambient: the pass's ambient colour and strength, on the
        // albedo. The old form ADDED ambientColor to the albedo, which lit a
        // black surface as if it were grey.
        ambientFinal = ambientColor*ambient*albedo*ao;
    }

    return (ambientFinal + Lo + emissive);
}

void main()
{
    // The cut-out comes first, lit or unlit: a masked fragment is not drawn at
    // all, and one that stays is solid. The texture's alpha counts only here.
    float alpha = colDiffuse.a*fragColor.a;
    if (alphaMask == 1)
    {
        if (useTexAlbedo == 1) alpha *= texture(albedoMap, fragTexCoord*tiling + offset).a;
        if (alpha < alphaCutoff) discard;
        alpha = 1.0;
    }
    else if (alphaBlend == 1 && useTexAlbedo == 1)
    {
        alpha *= texture(albedoMap, fragTexCoord*tiling + offset).a;
    }

    // Unlit: the albedo in the sRGB it was authored in, straight to the target.
    // No linearising, because nothing is lit; no tone mapping, because nothing
    // went above 1; no gamma, because nothing was linearised.
    if (unlit == 1)
    {
        vec3 albedo = colDiffuse.rgb*fragColor.rgb;
        if (useTexAlbedo == 1) albedo *= texture(albedoMap, fragTexCoord*tiling + offset).rgb;
#if BRITE_HDR
        {
            // HDR: the authored colour as the light that shows it, plus the
            // surface's emission, which is light already and is how an unlit
            // surface goes past white.
            vec3 emissive = emissiveLight;
            if (useTexEmissive == 1) emissive *= pow(texture(emissiveMap, fragTexCoord*tiling + offset).rgb, vec3(2.2));
            finalColor = vec4(AuthoredToLinear(albedo, exposure) + emissive, alpha);
            return;
        }
#endif
        finalColor = vec4(albedo, alpha);
        return;
    }

    vec3 color = ComputePBR();
#if BRITE_REFLECTIONS
    vec3 reflectedColour = vec3(0.0);
    float reflectedShare = 0.0;
    bool reflectedIsLight = false;
    if (reflection != 0)
    {
        vec3 N = shadingNormal;
        vec3 V = normalize(viewPos - fragPosition);
        reflectedColour = ReflectedColour(N, V, reflectedIsLight);
        reflectedShare = ReflectionFresnel(N, V);
    }
#endif
#if BRITE_HDR
    {
#if BRITE_REFLECTIONS
        // Under HDR the reflection is mixed as light: light as it is, an authored colour as the light that shows it.
        if (reflection != 0)
            color = mix(color, reflectedIsLight ? reflectedColour : AuthoredToLinear(reflectedColour, exposure),
                        reflectedShare);
#endif
        // HDR: linear light out. The fog fades in linear light toward the light
        // that shows as fogColor, so beyond fogEnd a surface still shows exactly
        // fogColor after the tone map.
        if (fogEnabled == 1)
        {
            float fromCamera = length(viewPos - fragPosition);
            float fade = clamp((fromCamera - fogStart)/max(fogEnd - fogStart, 0.0001), 0.0, 1.0);
            color = mix(color, AuthoredToLinear(fogColor, exposure), fade);
        }
        finalColor = vec4(color, alpha);
        return;
    }
#endif
    color = color / (color + vec3(1.0)); // Reinhard tonemapping
    color = pow(color, vec3(1.0/2.2));   // Gamma correction
#if BRITE_REFLECTIONS
    // On the finished colour, as the fog: what is reflected as the screen shows it -- light through this shader's own
    // curve, as the lit colour went through it just above.
    if (reflection != 0)
    {
        vec3 shown = reflectedIsLight ? pow(reflectedColour/(reflectedColour + vec3(1.0)), vec3(1.0/2.2))
                                      : reflectedColour;
        color = mix(color, shown, reflectedShare);
    }
#endif

    // Fog on the finished colour, so fogColor is exactly what a surface beyond
    // fogEnd shows. The floor on the span makes an end at or before the start a
    // hard edge at the start, rather than a division by zero or a fade that
    // runs backwards.
    if (fogEnabled == 1)
    {
        float fromCamera = length(viewPos - fragPosition);
        float fade = clamp((fromCamera - fogStart)/max(fogEnd - fogStart, 0.0001), 0.0, 1.0);
        color = mix(color, fogColor, fade);
    }
    finalColor = vec4(color, alpha);
}
