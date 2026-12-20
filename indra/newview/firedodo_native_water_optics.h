// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
// Ported from waterV.glsl / waterF.glsl. Kept shared with the GPU oracle tests.
inline const char* nativeWaterOpticsShader()
{
    return R"(
float2 productionWaterWavePosition(float3 position,float3 eye) {
    float2 delta=position.xy-eye.xy; float distance=length(delta);
    // Preserve the production horizon bound; define the otherwise 0/0 case.
    float2 p=eye.xy+delta*(distance>0 ? min(distance,2560)/distance : 0);
    p.x+=(cos(p.x*.08)+sin(p.y*.02))*6; return p; }
float3 productionWaterReference(float4 nativeClip) {
    // The captured MVP maps GL depth to D3D [0,w]. Recover GL z before +0.2.
    return float3(nativeClip.xy,2*nativeClip.z-nativeClip.w+.2); }
float3 productionWaterReferenceFromGL(float4 glClip) {
    return glClip.xyz+float3(0,0,.2); }
float3 productionWaterNormal(float3 wave,float3 up,float3 tangent) {
    return normalize(wave.x*tangent+wave.y*cross(up,tangent)+wave.z*up); }
float2 productionWaterFresnel(float3 worldView,float3 wave1,float3 wave2,
    float3 wave3,float3 waveRaw,float scale,float offset) {
    float3 factors=max(0,float3(dot(worldView,wave1),dot(worldView,(wave2+wave3)*.5),
        dot(worldView,wave3))*scale+offset);
    factors*=factors;
    return max(0,float2(factors.x+factors.y+factors.z,dot(worldView,waveRaw)*scale+offset)); }
float productionWaterSchlick(float3 iblNormal,float3 eyeView) {
    float cosine=saturate(abs(dot(iblNormal,-eyeView)));
    return .0203+(1-.0203)*pow(1-cosine,5); }
#ifdef WATER_WARP_ROUNDED_RECONSTRUCTION
// PRIVATE diagnostic: force each float32 arithmetic boundary through a double
// operation and cast, WITHOUT precise propagation into shared UV/wave inputs.
// Finite normal operands only; GPU oracle and exact raster gates are required.
// No double division, new resource, sampler policy or default compile change.
float productionWaterGuardRoundAdd(float a,float b) { return (float)((double)a+(double)b); }
float productionWaterGuardRoundMul(float a,float b) { return (float)((double)a*(double)b); }
float productionWaterRoundedRow(float4 row,float2 uv,float depth) {
    float constant=productionWaterGuardRoundAdd(row.w,-row.x);
    constant=productionWaterGuardRoundAdd(constant,-row.y);
    constant=productionWaterGuardRoundAdd(constant,-row.z);
    float view=productionWaterGuardRoundAdd(constant,productionWaterGuardRoundMul(row.z*2,depth));
    view=productionWaterGuardRoundAdd(view,productionWaterGuardRoundMul(row.y*2,uv.y));
    return productionWaterGuardRoundAdd(view,productionWaterGuardRoundMul(row.x*2,uv.x)); }
float productionWaterRoundedWarpZ(float2 uv,float depth,row_major float4x4 inverseProjection) {
    float z=productionWaterRoundedRow(inverseProjection[2],uv,depth);
    float w=productionWaterRoundedRow(inverseProjection[3],uv,depth);
    return z/w; }
#ifdef WATER_WARP_PRODUCT_FIRST
// Private fixed schedule: round m*u BEFORE the affine 2*p-m transform,
// then accumulate Z/Y/X terms into W. No per-pixel or viewport selection.
// Binary scaling by two is exact for the admitted finite-normal range; keep
// it as float arithmetic (no legacy shader double-immediate multiply).
// Double intermediates enforce float32 boundaries only, not double precision
// reconstruction. Leave native division and the original .05 guard intact.
float productionWaterProductFirstRow(float4 row,float2 uv,float depth) {
    float sum=row.w;
    float p=productionWaterGuardRoundMul(row.z,depth);
    float term=productionWaterGuardRoundAdd(p*2,-row.z);
    sum=productionWaterGuardRoundAdd(term,sum);
    p=productionWaterGuardRoundMul(row.y,uv.y);
    term=productionWaterGuardRoundAdd(p*2,-row.y);
    sum=productionWaterGuardRoundAdd(term,sum);
    p=productionWaterGuardRoundMul(row.x,uv.x);
    term=productionWaterGuardRoundAdd(p*2,-row.x);
    return productionWaterGuardRoundAdd(term,sum); }
float productionWaterProductFirstWarpZ(float2 uv,float depth,row_major float4x4 inverseProjection) {
    float z=productionWaterProductFirstRow(inverseProjection[2],uv,depth);
    float w=productionWaterProductFirstRow(inverseProjection[3],uv,depth);
    return z/w; }
#endif
#ifdef WATER_WARP_RASTER_REFERENCE
// Private analytical coordinate hypothesis, NOT an original GL interpolation
// oracle. For perspective-correct clip.xyz varyings with a uniform +.2 on z,
// reference.xy/reference.z = ndc.xy/(ndcGL.z + .2*reciprocalW).
// SV_Position uses top-left pixel centers and D3D [0,1] depth. Its raw PS W
// is the reciprocal of interpolated 1/w, NOT gl_FragCoord.w. The measured
// native raw-W convention is covered by nonunit/unequal-W raster tests.
// No GL literal, depth Load, subpixel quantization or threshold adjustment.
float2 productionWaterRasterReference(float4 pixel,float2 extent,float2 fallback) {
    if(any(extent<=0) || !all(isfinite(extent)) || pixel.w<=0 || !all(isfinite(pixel))) return fallback;
    // No precise dependency on the shared PS graph. Force only the addition
    // of the two dynamic float operands; pow-of-two affine transforms retain
    // ordinary native arithmetic. Exact raster gates remain mandatory.
    float2 window=pixel.xy/extent;
    float2 ndc=window*2-1; ndc.y=-ndc.y;
    float z=pixel.z*2-1;
    float bias=.2/pixel.w;
    float denominator=productionWaterGuardRoundAdd(z,bias);
    if(denominator==0 || !isfinite(denominator)) return fallback;
    float2 result=ndc/denominator*.5+.5;
    return all(isfinite(result))?result:fallback; }
#endif
#endif
#ifdef WATER_WARP_FOLDED_RECONSTRUCTION
// Diagnostic candidate used ONLY at the distorted-depth guard. Reference
// reconstruction and shoreline fade still call the original helper below.
float2 productionWaterFoldedWarpZW(float2 uv,float depth,row_major float4x4 inverseProjection) {
    precise float2 columnX=float2(inverseProjection[2][0],inverseProjection[3][0]);
    precise float2 columnY=float2(inverseProjection[2][1],inverseProjection[3][1]);
    precise float2 columnZ=float2(inverseProjection[2][2],inverseProjection[3][2]);
    precise float2 constant=float2(inverseProjection[2][3],inverseProjection[3][3]);
    constant=constant-columnX; constant=constant-columnY; constant=constant-columnZ;
    precise float2 coefficientX=columnX*2,coefficientY=columnY*2,coefficientZ=columnZ*2;
    precise float2 view=constant;
    view=view+coefficientZ*depth; view=view+coefficientY*uv.y; view=view+coefficientX*uv.x;
    return view; }
float productionWaterFoldedWarpZ(float2 uv,float depth,row_major float4x4 inverseProjection) {
    float2 view=productionWaterFoldedWarpZW(uv,depth,inverseProjection);
    return view.x/view.y; }
#endif
float3 productionWaterReconstruct(float2 uv,float depth,row_major float4x4 inverseProjection
#ifdef WATER_RECONSTRUCTION
    ,out float3 observedNdc,out float2 observedZW
#endif
    ) {
#ifdef WATER_FOLDED_RECONSTRUCTION
    // Diagnostic-only candidate: algebraically identical affine transform,
    // with explicit float32 rounding boundaries matching the observed GL model.
    // Keep precise local; default production helper/compile policy is untouched.
    precise float4 columnX=float4(inverseProjection[0][0],inverseProjection[1][0],inverseProjection[2][0],inverseProjection[3][0]);
    precise float4 columnY=float4(inverseProjection[0][1],inverseProjection[1][1],inverseProjection[2][1],inverseProjection[3][1]);
    precise float4 columnZ=float4(inverseProjection[0][2],inverseProjection[1][2],inverseProjection[2][2],inverseProjection[3][2]);
    precise float4 constant=float4(inverseProjection[0][3],inverseProjection[1][3],inverseProjection[2][3],inverseProjection[3][3]);
    constant=constant-columnX; constant=constant-columnY; constant=constant-columnZ;
    precise float4 coefficientX=columnX*2,coefficientY=columnY*2,coefficientZ=columnZ*2;
    precise float4 view=constant;
    view=view+coefficientZ*depth; view=view+coefficientY*uv.y; view=view+coefficientX*uv.x;
#elif defined(WATER_RECONSTRUCTION)
    float4 ndc=float4(uv*2-1,depth*2-1,1);
    float4 view=mul(inverseProjection,ndc);
    observedNdc=ndc.xyz; observedZW=view.zw;
#else
    float4 view=mul(inverseProjection,float4(uv*2-1,depth*2-1,1));
#endif
    return view.xyz/view.w; }
float productionWaterFade(float waterZ,float sceneZ,float mask,bool shoreline) {
    return (shoreline ? saturate((waterZ-sceneZ)/10) : 1)*mask; }
float2 productionWaterDistort(float2 reference,float3 waveRaw,float refScale,
    float distance,float fade
#ifdef WATER_REFRACTION
    ,out float2 observedClampedWarp
#endif
#ifdef WATER_COORDINATES
    ,out float2 observedNumerator,out float2 observedOffset,out float2 observedUnclampedWarp
#endif
    ) {
#ifdef WATER_COORDINATES
    observedNumerator=waveRaw.xy*3*refScale;
    observedOffset=observedNumerator/max(sqrt(distance),1)*2;
    observedUnclampedWarp=reference+observedOffset;
    float2 distorted=clamp(observedUnclampedWarp,0,.999);
#else
    float2 distorted=clamp(reference+waveRaw.xy*3*refScale/max(sqrt(distance),1)*2,0,.999);
#endif
#ifdef WATER_REFRACTION
    observedClampedWarp=distorted;
#endif
    return lerp(reference,distorted,min(1,fade*10)); }
float2 productionWaterDepthGuard(float2 reference,float2 distorted,float waterZ,float sceneZ) {
    return waterZ<sceneZ-.05 ? reference : distorted; }
)";
}
}
