// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_legacy_alpha_shader.h"
#include "firedodo_native_pbr_alpha_shader.h"
#include <stdexcept>

namespace firedodo_native
{
inline std::string impostorMaterialAlphaShader(bool pbr,bool modern=false,bool spatial=false)
{
    if(spatial && !modern)throw std::logic_error("impostor-spatial-probe-provider");
    std::string shader=pbr?nativePbrAlphaShader():spatial?nativeLegacyAlphaSpatialShader():nativeLegacyAlphaShader();
    const auto replace=[&](const std::string& from,const std::string& to){const auto at=shader.find(from);
        if(at==std::string::npos)throw std::logic_error("impostor-material-alpha-canonical-source");shader.replace(at,from.size(),to);};
    const std::string tail=pbr?"float4 localDeferredAttenuation[8];":"float4 localAttenuation[8]; float4 localDiffuse[8];";
    replace(tail,tail+" float4 sourceMetadata;");
    replace(pbr?"float shadow=directionalVisibility(input.eye,n,shadowUv);":"float shadow=directionalVisibility(input.eye,n,input.uv0);","float shadow=1;");
    if(modern && pbr && !spatial) {
        // This source profile is REFMAP_LEVEL=0. Keep the existing class3
        // default-probe arithmetic, without a dynamic unowned spatial branch.
        replace("if(drawData.w>1.5) {\n        pbrSpatialProbes(input.eye,n,normalize(reflect(input.eye,n)),amblit,\n            rough*environment0.w,sunlight.w<.5,irradiance,radiance);\n    } else if(drawData.w>.5)",
            "if(drawData.w>.5)");
    }
    if(!modern) {
        const auto begin=shader.find(pbr?"float3 irradiance=amblit,radiance=0;":"float3 irradiance=amblit,glossenv=0,legacyenv=0;");
        const auto end=shader.find(pbr?"float3 dc=albedo":"float direct=saturate",begin);
        if(begin==std::string::npos || end==std::string::npos)throw std::logic_error("impostor-material-alpha-probe-source");
        // Exact class2 reflectionProbeF fallback. The cube is the original CPU
        // sky input, in raw sRGB codes; no spherical parallax applies here.
        const std::string sample=R"(
    float3 reflected=normalize(reflect(input.eye,n));
    float3 direction=float3(dot(environment0.xyz,reflected),dot(environment1.xyz,reflected),dot(environment2.xyz,reflected));
    float3 sky=radianceMap.SampleLevel(probeSampler,direction,0).rgb;
    float3 irradiance=lerp(amblit,(sourceMetadata.y*.25).xxx,sourceMetadata.y);
)";
        shader.replace(begin,end-begin,sample+(pbr?"float3 radiance=srgbToLinear(sky);\n":"float3 glossenv=sky,legacyenv=sky;\n"));
        if(!pbr) {
            replace("float fres=clamp(1-dot(v,n),.3,1); fres=fres*fres*gloss;\n        color+=glossenv*.25*specular.rgb*fres*(1-color);","");
            replace("float fres=1-dot(v,n); fres=min(fres*fres+env,1);\n        color=lerp(color,legacyenv*.5*(env*fres),env);",
                "color=srgbToLinear(lerp(linearToSrgb(color),legacyenv*2,env));");
        }
    }
    shader="#define ps impostorCanonicalMaterialAlphaPS\n"+shader+"\n#undef ps\n";
    shader+=pbr?R"(
struct ImpostorLitAlphaOutput {float4 color:SV_Target0;float4 geometry:SV_Target4;};
ImpostorLitAlphaOutput ps(VOut input,bool front:SV_IsFrontFace,uint primitive:SV_PrimitiveID) {
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));
    ImpostorLitAlphaOutput output;output.color=impostorCanonicalMaterialAlphaPS(input,front);
)":R"(
struct ImpostorLitAlphaOutput {float4 color:SV_Target0;float4 geometry:SV_Target4;};
ImpostorLitAlphaOutput ps(VOut input,uint primitive:SV_PrimitiveID) {
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));
    ImpostorLitAlphaOutput output;output.color=impostorCanonicalMaterialAlphaPS(input);
)";
    shader+=R"(
    uint base=(uint)sourceMetadata.x,owner=base+primitive;
    bool valid=all(isfinite(gradient))&&isfinite(input.position.z)&&input.position.z>=0&&input.position.z<=1&&base>=1&&owner>=base&&owner<=16777216;
    output.geometry=valid?float4(gradient,(float)owner,1):float4(0,0,0,0);return output;
}
)";
    return shader;
}
inline const std::string& nativeImpostorLegacyAlphaShader(bool modern=false,bool spatial=false){
    static const std::array<std::string,3> values{{impostorMaterialAlphaShader(false),impostorMaterialAlphaShader(false,true),impostorMaterialAlphaShader(false,true,true)}};
    return values[spatial?2:modern?1:0];
}
inline const std::string& nativeImpostorPbrAlphaShader(bool modern=false,bool spatial=false){
    static const std::array<std::string,3> values{{impostorMaterialAlphaShader(true),impostorMaterialAlphaShader(true,true),impostorMaterialAlphaShader(true,true,true)}};
    return values[spatial?2:modern?1:0];
}
}
