// clang-format off
#pragma once

#include "core.slang"
#include "ambientOcclusion.slang"
#include "environmentShadow.slang"
#include "brdf.slang"
#include "decals.slang"
#include "environment.slang"
#include "lightClusters.slang"
#include "shadow.slang"

// The front side's normal. Vertices without one have 0 (a glTF primitive without NORMAL, an OBJ file without vn): the
// triangle is then flat, as glTF asks, and its normal is its plane's, taken from the position on screen, so it follows a
// morph target or a skin. On screen y goes down, so cross(ddy, ddx) of a point that is seen faces the camera.
// In an orthographic view such a mesh has a position of smaller numbers in the normal's place, and says so in tangent.w.
static const float FLAT_POSITION = 2.0;

float3 getSurfaceNormal(float3 normal, float4 tangent, float3 position, bool backFace)
{
    if (abs(tangent.w) > 0.5 * (1.0 + FLAT_POSITION))
        position    = normal;
    else if (dot(normal, normal) > 1e-12)
        return normal;
    float3 plane    = cross(ddy(position), ddx(position));
    float length2   = dot(plane, plane);
    plane           = length2 > 0.0 ? plane * rsqrt(length2) : float3(0.0, 0.0, 1.0);
    return backFace ? -plane : plane;
}

// Perturb the normal with a tangent-space normal map. Meshes with glTF TANGENTs (tangent.w = ±1) use the
// authored frame. Otherwise a UV-aligned frame is reconstructed from fragment derivatives, which supports
// mirrored UVs and the normal texture's selected UV set.
float3 getNormalFromMap(BindlessTexture texture, float2 uv, float3 position, float3 normal, float4 tangent, float scale, bool normalXY)
{
    float3 N = normalize(normal);
    float3 tangentNormal = sampleMaterial(texture, uv).xyz * 2.0 - 1.0;
    // A two-channel map (BC5, EAC RG11) stores x and y of a unit normal; z is the rest of its length.
    if (normalXY)
        tangentNormal.z = sqrt(saturate(1.0 - dot(tangentNormal.xy, tangentNormal.xy)));
    tangentNormal.xy *= scale;

    if (abs(tangent.w) > 0.5)
    {
        // Re-orthogonalize: interpolation leaves T slightly off the surface. The glTF spec defines
        // the bitangent as cross(N, T) * w.
        float3 T = tangent.xyz - N * dot(N, tangent.xyz);
        float authoredLength2 = dot(T, T);
        if (authoredLength2 > 1e-16)
        {
            T *= rsqrt(authoredLength2);
            float3 B = cross(N, T) * (tangent.w < 0.0 ? -1.0 : 1.0);
            return normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);
        }
    }

    float3 dpdx = ddx(position);
    float3 dpdy = ddy(position);
    float2 duvdx = ddx(uv);
    float2 duvdy = ddy(uv);
    float determinant = duvdx.x * duvdy.y - duvdx.y * duvdy.x;
    float3 T = (dpdx * duvdy.y - dpdy * duvdx.y);
    // Dividing by the UV determinant preserves handedness for mirrored UV islands.
    T *= determinant < 0.0 ? -1.0 : 1.0;
    T -= N * dot(N, T);
    float tLength2 = dot(T, T);
    if (abs(determinant) < 1e-10 || tLength2 < 1e-16)
        return N;
    T *= rsqrt(tLength2);
    // dP/dv: the direction in which v increases.
    float3 dpdv = (dpdy * duvdx.x - dpdx * duvdy.x) * (determinant < 0.0 ? -1.0 : 1.0);
    // glTF puts the UV origin at the image's top-left and normal maps store +Y = up in the image, so the
    // bitangent points toward decreasing v (-dP/dv), matching cross(N, T) * w for authored tangents.
    // Choosing B's sign against dP/dv, not from the UV determinant alone, keeps a flipped viewport
    // from flipping normal-map Y.
    float3 B = cross(N, T);
    B *= dot(B, dpdv) > 0.0 ? -1.0 : 1.0;
    // Explicit vector combination avoids confusing row/column matrix conventions.
    return normalize(T * tangentNormal.x + B * tangentNormal.y + N * tangentNormal.z);
}

// Structure containing all the necessary information for PBR shading calculations
struct PBRInfo
{
    float3      vPosition;           // world position
    float3      vNormal;             // world normal, 0 or a position when the mesh has none (getSurfaceNormal)
    float4      vTangent;            // world tangent, w = bitangent sign (0 when the mesh has no tangents, FLAT_POSITION with a position in vNormal)
    float3      cameraPosition;      // world camera position
    bool        backFace;            // the fragment is on the back of a double-sided surface
    float2      baseColorUV;         // UV coordinates for the base color texture
    float2      metallicRoughnessUV; // UV coordinates for the metallic-roughness texture
    float2      normalUV;            // UV coordinates for the normal map
    float2      occlusionUV;         // UV coordinates for the occlusion map
    float2      emissiveUV;          // UV coordinates for the emissive texture
    float4      vertexColor;         // COLOR_0, linear; white without one
    float2      pixel;               // SV_Position.xy, which picks the light cluster
    bool        decals;              // RASM_DECALS: the surface takes decals, by its entity's receivesDecals
    Material    material;            // material properties
    bool        normalXY;            // the normal map has x and y only (MATERIAL_NORMAL_XY)
    EnvironmentLight environment;    // the scene's environment; specular is INVALID_TEXTURE_INDEX without one
};

// The light one light reflects toward v: Cook-Torrance specular and Lambert diffuse. 0 where the light does not reach
// (outside its range or its cone) or comes from behind the surface. shadow is how much of the light reaches the point,
// 1 without a shadow.
float3 shadeLight(Light light, float shadow, float3 position, float3 n, float3 v, float NoV, float3 f0, float3 diffuseColor, float alpha)
{
    float3 l;
    float attenuation = shadow;

    if (light.type == LightType.DIRECTIONAL) {
        // Directional Light: direction points from the light towards the surface,
        // L points from the surface towards the light.
        l = normalize(-light.direction);
    }
    else {
        // Point and spot lights
        float3 lightDir         = light.position - position;
        float distanceSquared = max(dot(lightDir, lightDir), 1e-6);
        float distanceToLight = sqrt(distanceSquared);
        l = lightDir / distanceToLight;

        // Physical inverse-square law attenuation with clamping range
        attenuation *= 1.0 / distanceSquared;
        // A smooth window that reaches 0 at the range, so a light lights nothing beyond it and the light clusters can
        // leave it out there. A zero range means unbounded inverse-square falloff: a global light.
        if (light.range > 0.0)
            attenuation *= pow(max(1.0 - pow(distanceToLight / light.range, 4.0), 0.0), 2.0);
        // glTF KHR_lights_punctual: full light inside the inner cone, none outside the outer one, a smooth fade
        // between them.
        if (light.type == LightType.SPOT)
        {
            float cone = saturate(dot(normalize(light.direction), -l) * light.spotScale + light.spotOffset);
            attenuation *= cone * cone;
        }
    }

    float3 halfVector = v + l;
    float3 h = halfVector * rsqrt(max(dot(halfVector, halfVector), 1e-8));
    float  NoL = clamp(dot(n, l), 0.0, 1.0);
    float  NoH = clamp(dot(n, h), 0.0, 1.0);
    float  LoH = clamp(dot(l, h), 0.0, 1.0);

    if (NoL <= 0.0)
        return float3(0.0);

    // Evaluate Cook-Torrance Specular BRDF terms
    float  D = D_GGX(NoH, alpha);
    float3 F = F_Schlick(LoH, f0);
    float  V = V_SmithGGXCorrelated(NoV, NoL, alpha);

    float3 Fr = (D * V) * F;
    float3 Fd = (1.0 - F) * diffuseColor * Fd_Lambert();

    // Total surface reflection for this light source
    float3 radiance = light.color * light.intensity * attenuation * NoL;
    return (Fd + Fr) * radiance;
}

float4 shadePBR(PBRInfo pbrInfo)
{
    float metallicFactor    = pbrInfo.material.metallicRoughness.metallicFactor;
    float roughnessFactor   = pbrInfo.material.metallicRoughness.roughnessFactor;
    float3 emissiveFactor   = pbrInfo.material.emissive.emissiveFactor;

    // 1. Sample textures (when the material has one) and combine with the factors.
    // glTF defaults keep the render correct when a texture is absent: baseColor = factor only,
    // roughness/metallic = factors, occlusion = 1, emissive = 0, geometric normal.

    float4 baseColorTex = sampleBaseColor(pbrInfo.material.metallicRoughness, pbrInfo.baseColorUV, pbrInfo.vertexColor);
    float3 baseColor = baseColorTex.rgb;

    // glTF packs roughness in the G channel (green) and metallic in the B channel (blue)
    float roughness = clamp(roughnessFactor, 0.045, 1.0); // Clamped to prevent artifacts
    float metallic  = clamp(metallicFactor, 0.0, 1.0);
    uint mrIdx = pbrInfo.material.metallicRoughness.metallicRoughnessTextureIndex;
    if (hasTexture(mrIdx))
    {
        float4 mrTex  = sampleMaterial(getMaterialTexture(mrIdx, SLOT_METALLIC), pbrInfo.metallicRoughnessUV);
        roughness = clamp(mrTex.g * roughnessFactor, 0.045, 1.0);
        metallic  = clamp(mrTex.b * metallicFactor, 0.0, 1.0);
    }

    // glTF: emissive = factor * texture, and the factor alone still glows when no texture exists
    float3 emissive = emissiveFactor;
    uint emissiveIdx = pbrInfo.material.emissive.emissiveTextureIndex;
    if (hasTexture(emissiveIdx))
        emissive *= sampleMaterial(getMaterialTexture(emissiveIdx, SLOT_EMISSIVE), pbrInfo.emissiveUV).rgb;

    float ao = 1.0;
    uint occlusionIdx = pbrInfo.material.occlusion.occlusionTextureIndex;
    if (hasTexture(occlusionIdx))
    {
        float occlusion = sampleMaterial(getMaterialTexture(occlusionIdx, SLOT_OCCLUSION), pbrInfo.occlusionUV).r;
        ao = lerp(1.0, occlusion, pbrInfo.material.occlusion.strength);
    }

    // 2. Setup vectors
    // Here and not in fragMain: read early, the normal and the position take registers all the way (05_city +2.8 % of its
    // GPU frame on an M4 Pro, against 0.9 % here).
    float3 surfaceNormal = getSurfaceNormal(pbrInfo.vNormal, pbrInfo.vTangent, pbrInfo.vPosition, pbrInfo.backFace);
    float3 n = surfaceNormal;
    uint normalIdx = pbrInfo.material.normal.normalTextureIndex;
    if (hasTexture(normalIdx))
        n = getNormalFromMap(getMaterialTexture(normalIdx, SLOT_NORMAL), pbrInfo.normalUV, pbrInfo.vPosition, surfaceNormal, pbrInfo.vTangent, pbrInfo.material.normal.scale, pbrInfo.normalXY);
    n = normalize(n);
    // glTF: a double-sided back face is lit with the reversed normal (the front's T, B and N all negated).
    if (pbrInfo.backFace)
        n = -n;

#if defined(RASM_DECALS)
    // 2b. The decals paint over the material (lib/decals.slang). Only a scene with decals compiles this
    // (RASM_DECALS), so the others keep their registers.
    if (pbrInfo.decals)
    {
        float3 faceNormal = normalize(surfaceNormal);
        DecalFootprint footprint = { pbrInfo.vPosition, ddx(pbrInfo.vPosition), ddy(pbrInfo.vPosition), pbrInfo.backFace ? -faceNormal : faceNormal,
                                     exp2((*pc.scene).textureLodBias) };
        DecalSurface surface = { baseColor, roughness, metallic, ao, n };
        applyDecals(pc.scene, pbrInfo.pixel, footprint, surface);
        baseColor   = surface.baseColor;
        roughness   = surface.roughness;
        metallic    = surface.metallic;
        ao          = surface.ao;
        n           = surface.normal;
    }
#endif

    float3 v    = normalize(pbrInfo.cameraPosition - pbrInfo.vPosition);
    float  NoV  = max(dot(n, v), 1e-5);

    // 3. Setup reflectance at normal incidence (f0)
    // Dielectrics have a constant f0 of ~0.04 (4% reflectance), metals use baseColor
    float3 dielectricF0 = float3(0.04);
    float3 f0           = lerp(dielectricF0, baseColor, metallic);
    float3 diffuseColor = (1.0 - metallic) * baseColor;

    // Roughness remapping (perceptually linear roughness squared)
    float alpha = roughness * roughness;

    float3 totalDirectLighting = float3(0.0);
    float3 position = pbrInfo.vPosition;
    GpuPtr<SceneData> scene = pc.scene;

    // 4. The lights, in three loops. A loop's light index is the same for the whole draw where it can be, so the
    // shadow maps' texture indices stay uniform.
    // a. The view's shadowed lights. The shadow is read only where the light reaches the surface (P12).
    float3 shadowNormal = pbrInfo.backFace ? -surfaceNormal : surfaceNormal;
    for (uint s = 0; s < (*scene).shadowedLightCount; ++s)
    {
        ShadowedLight shadowed = loadArrayField(scene, shadowedLights, SCENE_SHADOWED_LIGHTS_OFFSET, s, ShadowedLight);
        Light light = getLight(scene, shadowed.light);
        float3 lit = shadeLight(light, 1.0, position, n, v, NoV, f0, diffuseColor, alpha);
        if (all(lit == float3(0.0)))
            continue;
#if defined(RASM_SOFT_SHADOWS)
        float lightSize = loadArrayField(scene, shadowLightSizes, SCENE_SHADOW_LIGHT_SIZES_OFFSET, s, float);
#else
        float lightSize = 0.0;
#endif
        totalDirectLighting += lit * sampleShadow(scene, light, shadowed, lightSize, pbrInfo.pixel, position, shadowNormal);
    }
    // b. The global lights (directional, or without a range) reach every pixel.
    for (uint i = 0; i < (*scene).globalLightCount; ++i)
    {
        uint row = (*scene).sceneLightsPtr[i];
        if (!isShadowedLight(scene, row))
            totalDirectLighting += shadeLight(getLight(scene, row), 1.0, position, n, v, NoV, f0, diffuseColor, alpha);
    }
    // c. The local lights: those of the pixel's cluster, or every one when the view has no clusters.
    GpuPtr<uint32_t> clusters = (*scene).clustersPtr;
    if (notNull(clusters))
    {
        float viewDepth = -mul((*scene).view, float4(position, 1.0)).z;
        int cluster = getCluster(scene, pbrInfo.pixel, viewDepth);
        uint count = cluster < 0 ? 0 : min(clusters[CLUSTER_COUNTS + cluster], MAX_CLUSTER_LIGHTS);
        uint list = CLUSTER_LISTS + uint(max(cluster, 0)) * MAX_CLUSTER_LIGHTS;
        for (uint i = 0; i < count; ++i)
        {
            Light light = getLight(scene, clusters[list + i]);
            float3 toLight = light.position - position;
            // A cluster is bigger than the surface in the pixel, so many of its lights do not reach it.
            if (dot(toLight, toLight) < light.range * light.range && dot(n, toLight) > 0.0)
                totalDirectLighting += shadeLight(light, 1.0, position, n, v, NoV, f0, diffuseColor, alpha);
        }
    }
    else
    {
        for (uint i = 0; i < (*scene).localLightCount; ++i)
        {
            uint row = (*scene).sceneLightsPtr[(*scene).globalLightCount + i];
            if (!isShadowedLight(scene, row))
                totalDirectLighting += shadeLight(getLight(scene, row), 1.0, position, n, v, NoV, f0, diffuseColor, alpha);
        }
    }

    // 5. The light from around the scene: the environment's (image-based lighting), or without one a small constant.
    // What the view's ambient occlusion finds close to the surface hides a share of it, and what its environment shadows
    // find farther away. Only a view with one of them compiles this (RASM_OCCLUSION): the registers alone cost the others
    // 1 % of a frame. A see-through surface is not in the depth the first is found from. Soft shadows compile both, for
    // views with and without them.
    float3 ambient;
#if defined(RASM_OCCLUSION)
#if defined(RASM_ALPHA_BLEND)
    bool occluded           = notNull((*scene).environmentGridPtr);
#elif defined(RASM_SOFT_SHADOWS)
    bool occluded           = hasTexture((*scene).occlusionTexture) || notNull((*scene).environmentGridPtr);
#else
    bool occluded           = true;
#endif
    if (occluded)
    {
        float2 shares           = getEnvironmentShadow(scene, position, shadowNormal, n, reflect(-v, n), roughness);
#if defined(RASM_ALPHA_BLEND)
        ScreenOcclusion screen  = { 1.0, float3(0.0) };
#else
        ScreenOcclusion screen  = getScreenOcclusion(scene, pbrInfo.pixel, -mul((*scene).view, float4(position, 1.0)).z, mul((*scene).view, float4(shadowNormal, 0.0)).xyz);
#endif
        float diffuseShare      = min(min(ao, screen.visibility), shares.x);
        ambient                 = float3(0.03) * diffuseColor * diffuseShare;
        if (hasTexture(pbrInfo.environment.specular))
        {
            // The material's occlusion has no direction: its surroundings are a pit.
            float3 reflected    = mul((*scene).view, float4(reflect(-v, n), 0.0)).xyz;
            float specularShare = min(getSpecularOcclusion(ao, float3(0.0), reflected, NoV, roughness), getSpecularOcclusion(screen.visibility, screen.lean, reflected, NoV, roughness));
            specularShare       = min(specularShare, shares.y);
            ambient = getOccludedEnvironmentLight(pbrInfo.environment, n, v, NoV, roughness, f0, diffuseColor, diffuseShare, specularShare);
        }
    }
    else
#endif
    {
        ambient = float3(0.03) * diffuseColor * ao;
        if (hasTexture(pbrInfo.environment.specular))
            ambient = getEnvironmentLight(pbrInfo.environment, n, v, NoV, roughness, f0, diffuseColor) * ao;
    }

    // 6. Final color composition. Radiance goes out unbounded, into the HDR target; the tone-map pass brings it to
    // display range.
    float3 finalColor = ambient + totalDirectLighting + emissive;

    return float4(finalColor, baseColorTex.a);
}


// clang-format on