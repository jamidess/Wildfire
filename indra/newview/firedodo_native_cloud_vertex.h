// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Port of class1/deferred/cloudsV.glsl, Linden Research, LGPL-2.1-or-later.
// Clip-position transformation is separate; this computes pre-raster varyings.
namespace firedodo_native
{
inline constexpr const char* cloudVertexHlsl=R"(
struct CloudVertexInput {
    float4 position; float4 uv; float4 camera; float4 light;
    float4 sunlight; float4 ambient; float4 blueHorizon; float4 blueDensity;
    float4 haze; // horizon, density, density_multiplier, max_y
    float4 glow; // glow.x/y/z, sun_moon_glow_factor
    float4 cloud; // cloud_color, cloud_shadow
    float4 scale; // cloud_scale
};
struct CloudVertexOutput { float4 uv01; float4 uv23; float4 sunDensity; float4 ambientAltitude; };
CloudVertexOutput cloudVertex(CloudVertexInput i) {
    CloudVertexOutput o;
    float2 uv=(float2(-i.uv.x,i.uv.y)-0.5)/i.scale.x+0.5;
    o.uv01=float4(uv,uv+i.light.xz*0.0125); o.uv23=o.uv01*16.0;
    float3 p=i.position.xyz-i.camera.xyz+float3(0,50,0);
    float altitude=clamp((p.y+512.0)/i.haze.w,0.0,1.0);
    if(p.y>0) p*=i.haze.w/p.y;
    if(p.y<0) { altitude=0; p*=-32000.0/p.y; }
    float lengthP=length(p); float3 direction=normalize(p);
    float3 atten=(i.blueDensity.xyz+i.haze.y*0.25)*(i.haze.z*i.haze.w);
    float3 combined=abs(i.blueDensity.xyz)+abs(i.haze.y);
    float3 blueWeight=i.blueDensity.xyz/combined, hazeWeight=i.haze.y/combined;
    float offAxis=1.0/max(1e-6,max(0.0,direction.y)+i.light.y);
    float3 sunlight=i.sunlight.xyz*exp(-atten*offAxis);
    float3 transmission=exp(-combined*(lengthP*i.haze.z));
    float glow=pow(max(1.0-dot(direction,i.light.xyz),0.001)*i.glow.x,i.glow.z)*i.glow.w;
    glow=i.glow.w<1.0 ? 0.0 : glow+0.25;
    float3 ambient=i.ambient.xyz+(1.0-i.ambient.xyz)*i.cloud.w*0.5;
    sunlight*=1.0-i.cloud.w;
    float3 below=i.blueHorizon.xyz*blueWeight*(sunlight+ambient)
        +i.haze.x*hazeWeight*(sunlight*glow+ambient);
    sunlight=i.sunlight.xyz*exp(-atten/max(1e-6,i.light.y*2.0));
    transmission=sqrt(transmission);
    o.sunDensity=float4(sunlight*glow*i.cloud.xyz*transmission,2.0*(i.cloud.w-0.25));
    o.ambientAltitude=float4(ambient*i.cloud.xyz*transmission+below*(1.0-transmission),altitude);
    return o;
}
)";
}
