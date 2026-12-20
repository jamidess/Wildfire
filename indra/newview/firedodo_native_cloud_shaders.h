// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Arithmetic port of class1/deferred/cloudsF.glsl (Linden Research,
// LGPL-2.1-or-later, see source shader for full license). Resource sampling,
// vertex varyings and G-buffer routing remain separate integration stages.
namespace firedodo_native
{
// GBUFFER_FLAG_SKIP_ATMOS is zero in the production shader preamble.
// Normal permutation binds three targets; emissive permutation binds four.
inline constexpr const char* cloudTargetsHlsl=R"(
struct CloudTargets {
    float4 albedo:SV_Target0; float4 material:SV_Target1;
    float4 normal:SV_Target2; float4 emissive:SV_Target3;
};
CloudTargets cloudTargets(float4 color, bool hasEmissive) {
    CloudTargets o=(CloudTargets)0;
    if(hasEmissive) o.emissive=color; else o.albedo=color;
    return o;
}
)";
inline constexpr const char* cloudArithmeticHlsl=R"(
float4 cloudDisturbance(float4 noise, float variance, float scale)
{
    return noise * variance * (1.0 - scale * 0.25);
}
// visible.x/y and shadow are red noise AFTER texture blending and UV offsets.
// disturbance contains the four red noise samples AFTER cloudDisturbance.
float4 cloudFragmentColor(float2 visible, float shadow, float4 disturbance,
    float density, float density1, float density2, float altitude,
    float3 sun, float3 ambient)
{
    float dv=min(1.0,(disturbance.x*2.0+disturbance.y*2.0+disturbance.z+disturbance.w)*4.0);
    density*=1.0-dv*dv;
    float a=(visible.x-0.5)+(visible.y-0.5)*density2;
    a=min(max(a+density,0.0)*10.0*density1,1.0);
    a=1.0-a*a; a=1.0-a*a;
    a=clamp(a*altitude,0.0,1.0);
    float shadowAlpha=min(max(shadow-0.5+density,0.0)*2.5*density1,1.0);
    shadowAlpha=1.0-shadowAlpha; shadowAlpha=1.0-shadowAlpha*shadowAlpha;
    return float4(clamp(sun*(1.0-shadowAlpha)+ambient,0.0,1.0)*2.0,a);
}
bool cloudFragmentDiscard(float scale) { return scale<0.001; }
)";
// Explicit-LOD diagnostic entry. The eventual pixel shader must use derivatives
// for each perturbed lookup; this helper does not claim implicit-LOD parity.
inline constexpr const char* cloudSampledHlsl=R"(
Texture2D<float4> cloudCurrent:register(t0);
Texture2D<float4> cloudNext:register(t1);
SamplerState cloudCurrentSampler:register(s0);
SamplerState cloudNextSampler:register(s1);
float cloudNoiseLod(float2 uv,float blend,float lod)
{
#ifdef CLOUD_IMPLICIT_LOD
    return lerp(cloudCurrent.Sample(cloudCurrentSampler,uv).r,
        cloudNext.Sample(cloudNextSampler,uv).r,blend);
#else
    return lerp(cloudCurrent.SampleLevel(cloudCurrentSampler,uv,lod).r,
        cloudNext.SampleLevel(cloudNextSampler,uv,lod).r,blend);
#endif
}
float4 cloudSampledFragment(float2 uv1,float2 uv2,float2 uv3,float2 uv4,
    float3 positionDensity1,float3 positionDensity2,float scale,float variance,float blend,
    float density,float altitude,float3 sun,float3 ambient,float lod)
{
    float4 disturbance=cloudDisturbance(float4(
        cloudNoiseLod(uv1/8.0,blend,lod),cloudNoiseLod((uv3+uv1)/16.0,blend,lod),
        cloudNoiseLod((uv1+uv3)/4.0,blend,lod),cloudNoiseLod((uv4+uv2)/8.0,blend,lod)),variance,scale);
    uv1+=positionDensity1.xy+disturbance.xy*0.2;
    uv2+=positionDensity1.xy;
    uv3+=positionDensity2.xy;
    uv4+=positionDensity2.xy;
    return cloudFragmentColor(float2(cloudNoiseLod(uv1,blend,lod),cloudNoiseLod(uv3,blend,lod)),
        cloudNoiseLod(uv2,blend,lod),disturbance,density,positionDensity1.z,positionDensity2.z,altitude,sun,ambient);
}
)";
}
