// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_skin_look_hlsl_internal.h
 * @brief How avatar skin answers light: scattering, a faint shine, and pores. One HLSL text for the
 *        lit shaders, the prepass and the ray-traced lamps.
 *
 * firedodo_d3d12_shaders_dxr_bcn.cpp holds a word-for-word copy of firedodoGetSkinLightHlsl()
 * between two marker lines, because its tests rebuild that shader from its own literals.
 * test_wildfire_skin_look.py fails when the two texts differ.
 */

#pragma once

namespace firedodo_d3d12_cutover
{
    // Light on skin. The functions read no constants, so every shader can use them.
    // skinClass is firedodo_d3d12_skin_class::SkinClass: 0 = not known, 1 = skin, 2 = not skin, 3 = eye.
    inline const char* firedodoGetSkinLightHlsl() noexcept
    {
        return R"(
// 1 for flesh tones from pale to deep brown, 0 for white, grey and blue paint on the body.
float firedodoSkinWarmth(float3 linAlb)
{
    return saturate(4.0f * (linAlb.r - linAlb.b) / max(max(linAlb.r, linAlb.g), 1e-3f));
}

// How much light scatters inside the surface.
float firedodoSkinScatterWeight(uint skinClass, float3 linAlb, float roughness, float nonMetal)
{
    if (skinClass >= 2u)
    {
        return 0.0f;
    }
    if (skinClass == 1u)
    {
        return lerp(0.6f, 1.0f, firedodoSkinWarmth(linAlb)) * nonMetal;
    }
    // Not known: judge by colour (fair, tan and deep brown pass, cool blue cloth does not) and by gloss.
    const float notCoolBlueCloth = saturate(1.0f - saturate((linAlb.b - max(linAlb.r, linAlb.g) - 0.03f) / 0.08f));
    const float skinWarmBias = saturate((linAlb.r - linAlb.b + 0.04f) / 0.12f) * notCoolBlueCloth;
    return lerp(0.35f, 1.0f, skinWarmBias) * saturate((0.88f - roughness) / 0.22f) * nonMetal;
}

// Light that has travelled through skin: subtle per-channel softening across the shadow edge
// (red scatters slightly further than green and blue without turning shadows red or flat) and
// a warm translucent glow at thin rims lit from behind. Multiply by skin colour, light, shadow and weight.
float3 firedodoSkinScatterTerm(float3 N, float3 V, float3 L)
{
    const float NdotL = dot(N, L);
    const float lambert = max(0.0f, NdotL);
    const float wrapR = max(0.0f, max(0.0f, (NdotL + 0.22f) / 1.22f) - lambert);
    const float wrapG = max(0.0f, max(0.0f, (NdotL + 0.13f) / 1.13f) - lambert);
    const float wrapB = max(0.0f, max(0.0f, (NdotL + 0.07f) / 1.07f) - lambert);
    const float3 terminatorScatter = float3(wrapR, wrapG, wrapB) * 0.34f;
    const float rim = pow(1.0f - saturate(dot(N, V)), 2.2f);
    const float3 hTrans = normalize(L + N * 0.35f);
    const float backscatter = pow(saturate(dot(V, -hTrans)), 4.0f) * rim * 0.65f;
    const float backFacing = saturate((0.20f - NdotL) / 0.55f);
    return terminatorScatter + float3(1.0f, 0.52f, 0.32f) * (backscatter * backFacing * 0.42f);
}

// Light that has travelled through a leaf: green, and strongest when you look towards the light.
float3 firedodoLeafScatterTerm(float3 N, float3 V, float3 L)
{
    const float NdotL = dot(N, L);
    const float through = saturate(dot(V, -normalize(L + N * 0.25f)));
    const float wrap = max(0.0f, (0.30f - NdotL) / 1.30f);
    const float backFacing = saturate((0.30f - NdotL) / 0.60f);
    return float3(0.45f, 0.90f, 0.25f) * ((pow(through, 3.5f) * 0.595f + wrap * through * 0.20f) * backFacing * 0.65f);
}

// Bare skin has a thin film of oil even when its creator gave it no gloss map. The shine fades out
// where there is an authored gloss, and where rain has made the skin wet.
float firedodoSkinGlossWeight(float3 linAlb, float legacyGloss)
{
    return lerp(0.25f, 1.0f, firedodoSkinWarmth(linAlb)) * saturate(1.0f - legacyGloss / 0.15f);
}

// The highlight of that film: one tight lobe and one wide. extraVar is surface detail too small for
// the pixels; it widens both. The scale is that of old-style light, where white in full light is 1 and
// not 1 / pi. Multiply by light, shadow and weight.
float firedodoSkinGlossTerm(float3 N, float3 V, float3 L, float extraVar)
{
    const float NdotL = dot(N, L);
    if (NdotL <= 1e-4f)
    {
        return 0.0f;
    }
    const float NdotV = max(dot(N, V), 0.02f);
    const float3 H = normalize(L + V);
    const float NdotH = saturate(dot(N, H));
    const float grazing = 1.0f - saturate(dot(V, H));
    const float a2Tight = 0.0196f + extraVar;
    const float a2Wide = 0.1156f + extraVar;
    const float dTight = NdotH * NdotH * (a2Tight - 1.0f) + 1.0f;
    const float dWide = NdotH * NdotH * (a2Wide - 1.0f) + 1.0f;
    const float D = 0.45f * a2Tight / (dTight * dTight) + 0.55f * a2Wide / (dWide * dWide);
    const float a = sqrt(0.45f * a2Tight + 0.55f * a2Wide);
    const float Vis = 0.5f / max(NdotL * (NdotV * (1.0f - a) + a) + NdotV * (NdotL * (1.0f - a) + a), 1e-3f);
    const float g2 = grazing * grazing;
    const float F = 0.028f + 0.55f * (g2 * g2 * grazing);
    return min(F * D * Vis * NdotL, 4.0f);
}

// Curvature-modulated per-channel terminator wrap scatter (Eric Penner 2011): high-curvature features
// (nose bridge, nostrils, lips, ear rims, fingers) scatter red light wider than flat surfaces (forehead).
// curvature is in [0..1] (~0.42 is neutral, matching firedodoSkinScatterTerm's baseline wrap width).
float3 firedodoSkinTerminatorScatter(float3 N, float3 L, float curvature)
{
    const float NdotL = dot(N, L);
    const float lambert = max(0.0f, NdotL);
    const float curvScale = lerp(0.72f, 1.38f, saturate(curvature));
    const float wR = 0.22f * curvScale;
    const float wG = 0.13f * curvScale;
    const float wB = 0.07f * curvScale;
    const float wrapR = max(0.0f, max(0.0f, (NdotL + wR) / (1.0f + wR)) - lambert);
    const float wrapG = max(0.0f, max(0.0f, (NdotL + wG) / (1.0f + wG)) - lambert);
    const float wrapB = max(0.0f, max(0.0f, (NdotL + wB) / (1.0f + wB)) - lambert);
    return float3(wrapR, wrapG, wrapB) * 0.34f;
}

// Physical Beer-Lambert transmission through thin skin/cartilage (ears, nostrils, fingers) when backlit.
// thicknessM is physical distance in metres through the mesh; > 3.8 cm (skull/torso) fades cleanly to 0.
// Strictly forward-scattered so front-viewed shadows never bleach or lift.
float3 firedodoSkinTransmissionTerm(float3 N, float3 V, float3 L, float thicknessM)
{
    if (thicknessM <= 0.0f || thicknessM >= 0.042f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float backWrap = saturate((-dot(N, L) + 0.08f) / 0.65f);
    if (backWrap <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float s = clamp(thicknessM, 0.0035f, 0.042f);
    const float fadeOut = smoothstep(0.040f, 0.016f, s);
    // Extinction sigma_t (1/m): red penetrates ~12 mm through haemoglobin, green/blue absorb rapidly.
    const float tR = exp2(-1.44269504f * s * 85.0f);
    const float tG = exp2(-1.44269504f * s * 240.0f);
    const float tB = exp2(-1.44269504f * s * 420.0f);
    const float3 hRaw = L + N * 0.35f;
    const float hLenSq = dot(hRaw, hRaw);
    const float3 hTrans = (hLenSq > 1e-6f) ? (hRaw * rsqrt(hLenSq)) : L;
    const float rimGraz = pow(1.0f - saturate(dot(N, V)), 3.0f);
    const float fwd = pow(saturate(dot(V, -hTrans)), 3.0f) + rimGraz * 0.04f;
    const float gain = fwd * backWrap * fadeOut * 1.05f;
    return min(float3(tR, tG, tB) * gain, float3(1.4f, 0.85f, 0.55f));
}

// Peach fuzz / microscopic vellus hair shimmer (Charlie Sheen BRDF, Estevez & Kulla 2017, plus grazing
// backlit contour scatter). Zero washout head-on; warm-tinted so deep brown skin never turns ashy grey.
float3 firedodoSkinSheenTint(float3 linAlb)
{
    const float r = max(linAlb.r, 0.004f);
    const float g = max(linAlb.g, 0.004f);
    const float b = max(linAlb.b, 0.004f);
    const float albLuma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    const float darkGuard = lerp(0.40f, 1.0f, smoothstep(0.015f, 0.22f, albLuma));
    const float sr = saturate(sqrt(r) * 1.08f);
    const float sg = saturate(sqrt(g) * 1.08f);
    const float sb = saturate(sqrt(b) * 1.08f);
    return float3(
        lerp(0.92f, sr, 0.65f),
        lerp(0.80f, sg, 0.65f),
        lerp(0.70f, sb, 0.65f)) * darkGuard;
}

float3 firedodoSkinSheenTerm(float3 N, float3 V, float3 L, float3 linAlb)
{
    const float NdotV = max(dot(N, V), 0.02f);
    const float grazing = pow(1.0f - NdotV, 2.2f);
    if (grazing <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float NdotL = dot(N, L);
    const float wrapNdl = saturate((NdotL + 0.15f) / 1.15f);
    float charlie = 0.0f;
    const float3 hSum = L + V;
    const float hLenSq = dot(hSum, hSum);
    if (hLenSq > 1e-5f && wrapNdl > 1e-4f)
    {
        const float3 H = hSum * rsqrt(hLenSq);
        const float NdotH = saturate(dot(N, H));
        const float sin2H = max(1.0f - NdotH * NdotH, 1e-4f);
        const float invR = 1.65f; // alpha ~= 0.606 soft vellus fuzz
        const float D = (2.0f + invR) * pow(sin2H, 0.5f * invR) * (1.0f / 6.2831853f);
        const float nlVis = max(NdotL, 0.08f);
        const float Vis = 0.25f / max(nlVis + NdotV - nlVis * NdotV, 0.05f);
        charlie = D * Vis * wrapNdl;
    }
    const float backDot = saturate(dot(V, -L));
    const float backFuzz = pow(backDot, 3.0f) * smoothstep(-0.20f, 0.35f, NdotL) * 0.65f;
    const float energy = min((charlie * 0.85f + backFuzz * 1.05f) * grazing, 0.85f);
    return firedodoSkinSheenTint(linAlb) * energy;
}

// Grazing peach-fuzz contour rim for ambient IBL (shadow-damped at call site so deep shadows stay clean).
float3 firedodoSkinEnvSheen(float NdotV, float3 linAlb)
{
    const float grazing = pow(1.0f - saturate(NdotV), 3.6f);
    return firedodoSkinSheenTint(linAlb) * (grazing * 0.055f);
}

// Secondary dual-lobe oil complement for skin that already has an authored gloss map (Blinn heads) or
// PBR roughness (PBR bodies). Fades out below 0.08 (bare-skin gloss owns that) and above 0.75 (wet/latex).
float firedodoSkinAuthoredDualLobeWeight(float3 linAlb, float authoredGloss)
{
    const float band = smoothstep(0.08f, 0.20f, authoredGloss) * (1.0f - smoothstep(0.58f, 0.76f, authoredGloss));
    return lerp(0.25f, 1.0f, firedodoSkinWarmth(linAlb)) * band * 0.42f;
}

// Dual-normal for skin: diffuse + subsurface light scatters 1-3 mm beneath the epidermis (soft normal),
// while specular reflects off crisp surface pores (full mapped normal).
float3 firedodoSkinDiffuseNormal(float3 geomN, float3 mappedN, float softness)
{
    const float t = saturate(softness);
    const float3 mixed = mappedN * (1.0f - t) + geomN * t;
    const float lenSq = dot(mixed, mixed);
    return (lenSq > 1e-8f) ? (mixed * rsqrt(lenSq)) : geomN;
}

// Wet cornea / tear-film specular highlight on smooth geometric normal (IOR 1.376 -> F0 = 0.025).
// Tight clearcoat GGX lobe (alpha = 0.038, a^2 = 0.00145) with extraVar Specular AA so catchlights
// stay jewel-sharp in portraits and never sparkle from afar. Same light scale as firedodoSkinGlossTerm.
float firedodoEyeGlossTerm(float3 N, float3 V, float3 L, float extraVar)
{
    const float NdotL = dot(N, L);
    if (NdotL <= 1e-4f)
    {
        return 0.0f;
    }
    const float NdotV = max(dot(N, V), 0.02f);
    const float3 H = normalize(L + V);
    const float NdotH = saturate(dot(N, H));
    const float grazing = 1.0f - saturate(dot(V, H));
    const float a2 = 0.00145f + extraVar;
    const float d = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    const float D = a2 / max(d * d, 1e-6f);
    const float a = sqrt(a2);
    const float Vis = 0.5f / max(NdotL * (NdotV * (1.0f - a) + a) + NdotV * (NdotL * (1.0f - a) + a), 1e-3f);
    const float g2 = grazing * grazing;
    const float F = 0.025f + 0.975f * (g2 * g2 * grazing);
    return min(F * D * Vis * NdotL, 8.0f);
}
)";
    }

    // The parts that need texture coordinates and the light around: pores, and the sheen at the rim.
    inline const char* firedodoGetSkinReliefHlsl() noexcept
    {
        return R"(
// The share of the surrounding light that the film throws back to the eye: 2 % head-on, 11 % at the rim.
// (Karis' fit of the split-sum table, for F0 0.028 and roughness 0.55.)
float firedodoSkinEnvGloss(float NdotV)
{
    const float a004 = min(0.2025f, exp2(-9.28f * NdotV)) * 0.45f + 0.0274f;
    return 0.028f * (0.7254f - 1.04f * a004) + 1.04f * a004 - 0.0279f;
}

// The share of surrounding light reflected by a wet cornea (F0 0.025 head-on, capped gently at grazing edges).
float firedodoEyeEnvGloss(float NdotV)
{
    const float g = 1.0f - saturate(NdotV);
    const float g2 = g * g;
    return 0.025f + 0.32f * (g2 * g2 * g);
}

// The darkest of four patches of the texture around a point, on its left and right, above and below. Each is
// 1/16 of the texture wide, and lies so far away that the patch on the skin side of a garment holds only skin.
float3 firedodoSkinAround(Texture2D<float4> tex, SamplerState samp, float2 uv)
{
    uint width, height, mips;
    tex.GetDimensions(0u, width, height, mips);
    const float lod = max(float(mips) - 5.0f, 0.0f);
    const float away = 0.09375f;
    const float3 a = tex.SampleLevel(samp, uv + float2(away, 0.0f), lod).rgb;
    const float3 b = tex.SampleLevel(samp, uv - float2(away, 0.0f), lod).rgb;
    const float3 c = tex.SampleLevel(samp, uv + float2(0.0f, away), lod).rgb;
    const float3 d = tex.SampleLevel(samp, uv - float2(0.0f, away), lod).rgb;
    return min(min(a, b), min(c, d));
}

// 1 on bare skin, 0 on dark lines painted on it, such as brows and creases: darker than the skin on every side
// (firedodoSkinAround). Deep brown skin counts as bare, and so does skin beside a light garment.
float firedodoSkinBareness(float3 lin, float3 aroundLin)
{
    const float around = max(aroundLin.r, max(aroundLin.g, aroundLin.b));
    return smoothstep(0.25f, 0.85f, max(lin.r, max(lin.g, lin.b)) / max(around, 1e-3f));
}

float2 firedodoSkinPoreDir(int2 corner)
{
    uint h = (uint(corner.x) * 0x8DA6B343u) ^ (uint(corner.y) * 0xD8163841u);
    h = (h ^ (h >> 13u)) * 0x5BD1E995u;
    h ^= h >> 15u;
    float s, c;
    sincos(float(h & 0xFFFFu) * (6.2831853f / 65536.0f), s, c);
    return float2(c, s);
}

// Slope of |gradient noise| with cells of unit size: small rounded plates with furrows between them.
float2 firedodoSkinPoreSlope(float2 p)
{
    const float2 cell = floor(p);
    const float2 f = p - cell;
    const int2 i = int2(cell);
    const float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float2 du = 30.0f * f * f * (f * (f - 2.0f) + 1.0f);
    const float2 ga = firedodoSkinPoreDir(i);
    const float2 gb = firedodoSkinPoreDir(i + int2(1, 0));
    const float2 gc = firedodoSkinPoreDir(i + int2(0, 1));
    const float2 gd = firedodoSkinPoreDir(i + int2(1, 1));
    const float va = dot(ga, f);
    const float vb = dot(gb, f - float2(1.0f, 0.0f));
    const float vc = dot(gc, f - float2(0.0f, 1.0f));
    const float vd = dot(gd, f - float2(1.0f, 1.0f));
    const float k = va - vb - vc + vd;
    const float height = va + u.x * (vb - va) + u.y * (vc - va) + u.x * u.y * k;
    const float2 slope = ga + u.x * (gb - ga) + u.y * (gc - ga) + u.x * u.y * (ga - gb - gc + gd) +
        du * (u.yx * k + float2(vb, vc) - va);
    return (height < 0.0f) ? -slope : slope;
}

// N tilted by pores. The relief is fixed to the skin's own texture coordinates, so it does not swim,
// and its cells are 0.4 to 1.6 mm wide whatever the texture's scale, so it does not grow with the mesh.
// It fades out before a cell gets smaller than two pixels. outHiddenVar is the detail that is not
// shown, for firedodoSkinGlossTerm; half of it is finer than pores and stays hidden in a close-up.
// The derivatives are those of one pixel step.
float3 firedodoSkinPoreNormal(
    float3 N,
    float3 dPdx,
    float3 dPdy,
    float2 uv,
    float2 dUvDx,
    float2 dUvDy,
    float amount,
    out float outHiddenVar)
{
    const float reliefVar = 0.0128f;
    outHiddenVar = reliefVar;
    const float3 face = cross(dPdx, dPdy);
    const float faceArea = length(face);
    const float uvArea = abs(dUvDx.x * dUvDy.y - dUvDx.y * dUvDy.x);
    if (!(faceArea > 1e-16f) || !(uvArea > 1e-20f))
    {
        return N;
    }
    const float metresPerUv = sqrt(faceArea / uvArea);
    const float level = log2(clamp(metresPerUv / 0.0008f, 1.0f, 16384.0f));
    const float coarseLevel = floor(level);
    const float cells = exp2(coarseLevel);
    const float toFine = level - coarseLevel;
    const float cellPx = 1.0f / max(cells * sqrt(max(dot(dUvDx, dUvDx), dot(dUvDy, dUvDy))), 1e-9f);
    if (cellPx <= 2.0f)
    {
        return N;
    }
    const float toCoarse = 1.0f - toFine;
    const float keepVar = rsqrt(toFine * toFine + toCoarse * toCoarse);
    const float wCoarse = toCoarse * keepVar * smoothstep(2.0f, 5.0f, cellPx);
    const float wFine = toFine * keepVar * smoothstep(2.0f, 5.0f, cellPx * 0.5f);
    const float2 p = uv * cells;
    // Each level has its own shift, so the pattern stays the same where the fine level becomes the coarse one.
    const float shift = 17.3f * coarseLevel;
    const float2 slope = wCoarse * firedodoSkinPoreSlope(p + shift) + wFine * firedodoSkinPoreSlope(p * 2.0f + (shift + 17.3f));
    outHiddenVar = reliefVar * saturate(1.0f - 0.5f * (wCoarse * wCoarse + wFine * wFine));
    // 0.0906 turns the noise's mean square slope (0.78) into half of reliefVar.
    const float scale = 0.0906f * amount * metresPerUv;
    const float dhdx = dot(slope, dUvDx) * scale;
    const float dhdy = dot(slope, dUvDy) * scale;
    const float facing = dot(N, face);
    const float det = ((facing < 0.0f) ? -1.0f : 1.0f) * max(abs(facing), 0.3f * faceArea);
    return normalize(N - (cross(dPdy, N) * dhdx + cross(N, dPdx) * dhdy) / det);
}
)";
    }
}
