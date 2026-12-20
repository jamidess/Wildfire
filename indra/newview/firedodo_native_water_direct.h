// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
// Water specialization of atmosphericsFuncs.glsl and deferredUtil.glsl.
// Production water is metallic=1: diffuse is zero, F0 is linear(specular).
// Additive haze is intentionally omitted: waterF.glsl does not consume it.
inline const char* nativeWaterDirectShader()
{
    return R"(
float3 productionWaterLinear(float3 color) {
    float3 lo=color/12.92,hi=pow((color+.055)/1.055,2.4);
    return float3(color.r<=.04045 ? lo.r : hi.r,
        color.g<=.04045 ? lo.g : hi.g,color.b<=.04045 ? lo.b : hi.b); }
void productionWaterAtmosphere(float3 position,float3 rawWave,float3 varyingLight,
    float3 sunlight,float3 ambient,float3 blueDensity,float hazeDensity,
    float densityMultiplier,float distanceMultiplier,float maxY,float lightNormY,
    float cloudShadow,float classicMode,float sunScale,float ambientScale,
    out float3 sunlit,out float3 amblit,out float3 atten) {
    float3 relative=position;
    if(abs(relative.y)>maxY) relative*=maxY/relative.y;
    float3 lightAtten=(blueDensity+hazeDensity*.25)*(densityMultiplier*maxY);
    sunlit=sunlight*exp(-lightAtten/max(1e-6,lightNormY));
    atten=exp(-max(blueDensity+hazeDensity,1e-6)*length(relative)*densityMultiplier*distanceMultiplier);
    float3 tmpAmbient=ambient+(1-ambient)*cloudShadow*.5;
    float ambientDot=min(abs(dot(rawWave,varyingLight)),1)*.5;
    amblit=pow(tmpAmbient,.9)*.57*(1-ambientDot*ambientDot);
    if(classicMode<1) {
        amblit=productionWaterLinear(amblit);
        amblit=dot(amblit,float3(.2126,.7152,.0722));
        sunlit=productionWaterLinear(sunlit); }
    sunlit*=sunScale; amblit*=ambientScale; }
float3 productionWaterDirectNormal(float3 waveNormal,float3 up,float3 eyeView,float distance) {
    float vdu=saturate(-dot(eyeView,up)*2);
    return normalize(waveNormal+up*max(distance,32)/32*(1-vdu)); }
float3 productionWaterPunctual(float3 specularColor,float roughness,
    float3 normal,float3 view,float3 light) {
    roughness=max(roughness,8.0/255.0);
    float alpha=roughness*roughness,alphaSquared=alpha*alpha;
    float reflectance90=saturate(max(specularColor.r,max(specularColor.g,specularColor.b))*25);
    float3 halfVector=normalize(light+view);
    float nl=clamp(dot(normal,light),.001,1),nv=clamp(abs(dot(normal,view)),.001,1);
    float nh=saturate(dot(normal,halfVector)),vh=saturate(dot(view,halfVector));
    float3 fresnel=specularColor+(reflectance90-specularColor)*pow(saturate(1-vh),5);
    float gl=2*nl/(nl+sqrt(alphaSquared+(1-alphaSquared)*nl*nl));
    float gv=2*nv/(nv+sqrt(alphaSquared+(1-alphaSquared)*nv*nv));
    float f=(nh*alphaSquared-nh)*nh+1;
    float distribution=alphaSquared/(3.141592653589793*f*f);
    float3 specular=fresnel*(gl*gv)*distribution/(4*nl*nv);
    return clamp(nl*specular,0,10); }
)";
}
}
