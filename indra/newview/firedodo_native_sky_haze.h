// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Port of class1/deferred/skyV.glsl's atmosphere arithmetic, Linden Research,
// LGPL-2.1-or-later. Clip transformation and fragment texture sampling remain
// separate so this bounded function can be compared independently.
namespace firedodo_native
{
inline constexpr const char* skyHazeVertexHlsl=R"(
struct SkyHazeVertexInput {
    float4 position; float4 camera; float4 light;
    float4 sunlight; float4 moonlight; float4 ambient;
    float4 blueHorizon; float4 blueDensity;
    float4 haze; // horizon, density, density_multiplier, max_y
    float4 glow; // glow.xyz, sun_moon_glow_factor
    float4 control; // sun_up_factor, cloud_shadow
};
struct SkyHazeVertexOutput { float4 hazeAndLightDot; };
SkyHazeVertexOutput skyHazeVertex(SkyHazeVertexInput i) {
    SkyHazeVertexOutput o;
    float3 p=i.position.xyz-i.camera.xyz+float3(0,50,0);
    if(p.y>0.0) p*=i.haze.w/p.y;
    if(p.y<0.0) p*=-32000.0/p.y;
    float lengthP=length(p); float3 direction=normalize(p);
    float lightDot=dot(direction,i.light.xyz);
    float3 sunlight=i.control.x==1.0 ? i.sunlight.xyz : i.moonlight.xyz*0.7;
    float3 attenuation=(i.blueDensity.xyz+i.haze.y*0.25)*(i.haze.z*i.haze.w);
    float3 combined=max(abs(i.blueDensity.xyz)+abs(i.haze.y),1e-6);
    float3 blueWeight=i.blueDensity.xyz/combined;
    float3 hazeWeight=i.haze.y/combined;
    float offAxis=1.0/max(1e-6,max(0.0,direction.y)+i.light.y);
    sunlight*=exp(-attenuation*offAxis);
    float3 transmission=exp(-combined*(lengthP*i.haze.z));
    float hazeGlow=pow(max(1.0-lightDot,0.001)*i.glow.x,i.glow.z);
    hazeGlow=i.glow.w<1.0 ? 0.0 : i.glow.w*(hazeGlow+0.25);
    float3 color=i.blueHorizon.xyz*blueWeight*(sunlight+i.ambient.xyz)
        +i.haze.x*hazeWeight*(sunlight*hazeGlow+i.ambient.xyz);
    color*=1.0-transmission;
    float3 ambient=i.ambient.xyz+max(0.0,1.0-i.ambient.xyz)*i.control.y*0.5;
    sunlight*=max(0.0,1.0-i.control.y);
    float3 below=i.blueHorizon.xyz*blueWeight*(sunlight+ambient)
        +i.haze.x*hazeWeight*(sunlight*hazeGlow+ambient);
    transmission=sqrt(transmission);
    color+=(below-color)*(1.0-sqrt(transmission));
    o.hazeAndLightDot=float4(color,lightDot); return o;
}
)";

// Port of the non-HDRI branch in class1/deferred/skyF.glsl. Sampling is
// deliberately supplied by the caller so coordinate generation/arithmetic can
// be tested independently from texture ownership and raster derivatives.
inline constexpr const char* skyHazeFragmentHlsl=R"(
float2 skyRainbowUV(float lightDot,float dropletRadius) {
    float d=clamp(-0.575-lightDot,0.0,1.0);
    float interior=max(0.0,d-0.25)*4.2857;
    d=clamp(d,0.0,0.25)+interior;
    return float2((dropletRadius-5.0)/1024.0+0.5,d);
}
float2 skyHaloUV(float lightDot) {
    float d=clamp(lightDot,0.1,1.0);
    return float2(0,sqrt(clamp(1.0-d*d,0.0,1.0)));
}
float3 skyHazeFragment(float3 haze,float3 rainbowSample,float3 haloSample,
    float moisture,float ice) {
    float3 color=haze+pow(rainbowSample,1.8)*moisture+haloSample*ice;
    return clamp(color*2.0,0.0,5.0);
}
)";
}
