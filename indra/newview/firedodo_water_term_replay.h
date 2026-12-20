// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_terms.h"
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_refraction_probe.h"
#include "firedodo_water_depth_probe.h"
#include "firedodo_water_projection_probe.h"
#include "firedodo_water_reconstruction_probe.h"
#include "firedodo_water_raw_raster_probe.h"
#include "firedodo_water_gl_ownership_probe.h"
#include "firedodo_water_reflection_probe.h"
#include "firedodo_water_shadow_probe.h"
#include "firedodo_water_vertex_probe.h"
#include "firedodo_water_interpolation_probe.h"
#include <string>

namespace firedodo_native
{
// Optional provider instrumentation belongs only to a second private clone.
inline bool waterReconstructionProvider(const std::string& source,std::string& result)
{
    result.clear();
    const std::string signature="vec3 getPositionWithNDC(vec3 ndc)";
    const std::string multiply="vec4 pos = inv_proj * vec4(ndc, 1.0);";
    const std::string divide="return pos.xyz / pos.w;";
    const auto start=source.find(signature),mul=source.find(multiply,start),ret=source.find(divide,mul);
    if(source.size()>2*1024*1024 || start==std::string::npos || mul==std::string::npos || ret==std::string::npos ||
       source.find(signature,start+1)!=std::string::npos || source.find(multiply,mul+1)!=std::string::npos ||
       source.find('}',start)<ret || source.find("firedodoWaterObservedNdc")!=std::string::npos) return false;
    result=source;
    result.insert(mul+multiply.size(),"\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n");
    result.insert(start,"vec3 firedodoWaterObservedNdc; vec2 firedodoWaterObservedZW;\n");
    result+="\nvec3 firedodoWaterLastNdc() { return firedodoWaterObservedNdc; }\nvec2 firedodoWaterLastZW() { return firedodoWaterObservedZW; }\n";
    return true;
}
// The original helper and all of its other call sites remain byte-for-byte
// unchanged. Only the two water refraction calls use this private dispatcher.
// Color/packet modes forward to the original helper with NO observation writes;
// modes27..29 execute the same body with observation side effects. Exact color,
// packet and own-Z gates must still prove the live clone is an admissible oracle.
inline bool waterBodyProjectionProvider(const std::string& source,std::string& result)
{
    result.clear();
    const std::string signature="vec3 getPositionWithNDC(vec3 ndc)";
    const std::string multiply="vec4 pos = inv_proj * vec4(ndc, 1.0);";
    const std::string divide="return pos.xyz / pos.w;";
    const auto start=source.find(signature),mul=source.find(multiply,start),ret=source.find(divide,mul);
    const auto brace=source.find('{',start),end=source.find('}',brace);
    if(source.size()>2*1024*1024 || start==std::string::npos || mul==std::string::npos || ret==std::string::npos ||
       brace==std::string::npos || end==std::string::npos || brace>=mul || end<ret+divide.size() ||
       source.find(signature,start+1)!=std::string::npos || source.find(multiply,mul+1)!=std::string::npos ||
       source.find("firedodoWater")!=std::string::npos)return false;
    std::string dispatcher=source.substr(start,end-start+1);
    dispatcher.insert(mul-start+multiply.size(),"\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n");
    dispatcher.insert(brace-start+1,
        "\n    if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29) return getPositionWithNDC(ndc);\n");
    dispatcher.replace(0,signature.size(),"vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)");
    result=source+"\nuniform int firedodoWaterTermMode;\nvec3 firedodoWaterObservedNdc; vec2 firedodoWaterObservedZW;\n"+
        dispatcher+"\nvec3 firedodoWaterLastNdc() { return firedodoWaterObservedNdc; }\nvec2 firedodoWaterLastZW() { return firedodoWaterObservedZW; }\n";
    return true;
}
// V15 observes the same copied body in EVERY mode, without a mode uniform or
// predicate in the provider. Original provider bytes and unrelated calls stay
// untouched. Color/packet/own-Z admission is still mandatory before any export.
inline bool waterUnconditionalBodyProjectionProvider(const std::string& source,std::string& result)
{
    result.clear();
    std::string validated;
    if(!waterBodyProjectionProvider(source,validated))return false;
    const std::string signature="vec3 getPositionWithNDC(vec3 ndc)";
    const std::string multiply="vec4 pos = inv_proj * vec4(ndc, 1.0);";
    const auto start=source.find(signature),mul=source.find(multiply,start),end=source.find('}',start);
    std::string observer=source.substr(start,end-start+1);
    observer.insert(mul-start+multiply.size(),"\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n");
    observer.replace(0,signature.size(),"vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)");
    result=source+"\nvec3 firedodoWaterObservedNdc; vec2 firedodoWaterObservedZW;\n"+
        observer+"\nvec3 firedodoWaterLastNdc() { return firedodoWaterObservedNdc; }\nvec2 firedodoWaterLastZW() { return firedodoWaterObservedZW; }\n";
    return true;
}
// Original program/shaders are never modified. Mode zero retains color equations.
inline bool waterTermReplayFragment(const std::string& source,std::string& result,bool reconstruction=false,bool shadow=false,bool rawRaster=false,bool reflection=false,bool interpolation=false,bool ownership=false,bool bodyProjection=false)
{
    result.clear();
    const std::string declaration="out vec4 frag_color;";
    const std::string assignment=
        "frag_color = min(vec4(1),max(vec4(color.rgb, spec * water_mask), vec4(0)));";
    const std::string punctual=
        "vec3 punctual = clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10)) * sunlit_linear * shadow * atten;";
    const std::string normal="normalize(wavef+up*max(dist, 32.0)/32.0*(1.0-vdu))";
    const std::string call="pbrPunctual(diffuseColor, specularColor, perceptualRoughness, metallic, "+
        normal+", v, normalize(light_dir), nl, diffPunc, specPunc);";
    const auto brdf=source.find(call);
    const auto light=source.find(punctual);
    const auto out=source.find(declaration),color=source.find(assignment);
    const std::array<std::string,3> coordinateAnchors={
        "vec2 distort = (refCoord.xy/refCoord.z) * 0.5 + 0.5;",
        "vec3 waver = wavef*3;",
        "vec2 distort2 = distort + waver.xy * refScale / max(dmod, 1.0) * 2;"};
    if(reconstruction) for(const auto& anchor:coordinateAnchors) {
        const auto position=source.find(anchor);
        if(position==std::string::npos || position<=out || position>=brdf ||
           source.find(anchor,position+1)!=std::string::npos) return false;
    }
    const std::array<std::string,5> refractionAnchors={
        "distort2 = clamp(distort2, vec2(0), vec2(0.999));",
        "vec3 refPos = getPositionWithNDC(vec3(distort*2.0-vec2(1.0), depth*2.0-1.0));",
        "refPos = getPositionWithNDC(vec3(distort2 * 2.0 - vec2(1.0), depth * 2.0 - 1.0));",
        "distort2 = distort;",
        "vec2 disp_dir = distort2 - distort;"};
    std::array<std::size_t,5> refractionPositions{};
    for(unsigned i=0;i<5;++i) {
        const auto position=source.find(refractionAnchors[i]);
        if(position==std::string::npos || position<=out || position>=brdf ||
           source.find(refractionAnchors[i],position+1)!=std::string::npos ||
           (i && position<=refractionPositions[i-1])) return false;
        refractionPositions[i]=position;
    }
    if((ownership && (interpolation || reflection || shadow || reconstruction || rawRaster)) || (interpolation && (reflection || shadow || reconstruction || rawRaster)) || (reflection && (shadow || reconstruction || rawRaster)) || (shadow && reconstruction) || (rawRaster && (shadow || reconstruction)) || source.size()>2*1024*1024 || out==std::string::npos || color==std::string::npos || out>=color ||
       source.find(declaration,out+1)!=std::string::npos ||
       source.find(assignment,color+1)!=std::string::npos ||
       source.find("#define TRANSPARENT_WATER 1")==std::string::npos ||
       source.find("firedodoWaterTermMode")!=std::string::npos || light==std::string::npos ||
       light<=out || light>=color || source.find(punctual,light+1)!=std::string::npos ||
       brdf==std::string::npos || brdf<=out || brdf>=light ||
       source.find(call,brdf+1)!=std::string::npos) return false;
    result=source;
    if(interpolation) result.insert(color+assignment.size(),
        "\n    if(firedodoWaterTermMode==64) frag_color=vec4(refCoord.xyz,1);"
        "\n    else if(firedodoWaterTermMode==65) frag_color=gl_FragCoord;"
        "\n    else if(firedodoWaterTermMode==80) frag_color=firedodoWaveLinear0;"
        "\n    else if(firedodoWaterTermMode==81) frag_color=firedodoWaveLinear1;\n");
    if(reflection) result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode >= 66 && firedodoWaterTermMode <= 79) {"
        " if(firedodoWaterTermMode==70) frag_color=vec4(radiance*fresnel_factor,df2.y);"
        " else frag_color=firedodoWaterReflectionPlane(firedodoWaterTermMode-66); }\n");
    if(ownership) result.insert(color+assignment.size(),
        "\n    if(firedodoWaterTermMode==82) frag_color=vec4(float(gl_PrimitiveID+firedodoWaterOwnerRange.x+1),"
        " float(firedodoWaterOwnerRange.y+1),float(gl_PrimitiveID+1),float(firedodoWaterOwnerRange.z));\n");
    if(rawRaster || ownership) result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode == 64) frag_color = vec4(refCoord.xyz, 1);"
        "\n    else if (firedodoWaterTermMode == 65) frag_color = gl_FragCoord;\n");
    if(shadow) result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode >= 37 && firedodoWaterTermMode <= 41) frag_color = firedodoWaterShadowPlane(firedodoWaterTermMode-37);"
        "\n    if (firedodoWaterTermMode >= 42 && firedodoWaterTermMode <= 57) frag_color = firedodoWaterShadowTap(firedodoWaterTermMode-42);"
        "\n    if (firedodoWaterTermMode >= 58 && firedodoWaterTermMode <= 62) frag_color = firedodoWaterShadowInput(firedodoWaterTermMode-58);\n");
    if(bodyProjection && (reconstruction || shadow || rawRaster || reflection || interpolation || ownership))return false;
    if(bodyProjection) result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode == 27) frag_color = firedodoWaterReferenceNdcZ;"
        "\n    else if (firedodoWaterTermMode == 28) frag_color = firedodoWaterWarpNdcZ;"
        "\n    else if (firedodoWaterTermMode == 29) frag_color = vec4(firedodoWaterReferenceZW, firedodoWaterWarpZW);\n");
    if(reconstruction) result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode == 27) frag_color = firedodoWaterReferenceNdcZ;"
        "\n    else if (firedodoWaterTermMode == 28) frag_color = firedodoWaterWarpNdcZ;"
        "\n    else if (firedodoWaterTermMode == 29) frag_color = vec4(firedodoWaterReferenceZW, firedodoWaterWarpZW);"
        "\n    else if (firedodoWaterTermMode == 30) frag_color = vec4(refCoord.xyz, pos.z);"
        "\n    else if (firedodoWaterTermMode == 31) frag_color = vec4(pos.xyz, 1);"
        "\n    else if (firedodoWaterTermMode == 32) frag_color = vec4(refCoord.xyz, dist2);"
        "\n    else if (firedodoWaterTermMode == 33) frag_color = vec4(firedodoWaterQuotient, distort);"
        "\n    else if (firedodoWaterTermMode == 34) frag_color = vec4(firedodoWaterRawWave, dmod);"
        "\n    else if (firedodoWaterTermMode == 35) frag_color = vec4(firedodoWaterNumerator, firedodoWaterOffset);"
        "\n    else if (firedodoWaterTermMode == 36) frag_color = vec4(firedodoWaterUnclampedWarp, 1, 0);"
        "\n    else if (firedodoWaterTermMode == 63) frag_color = gl_FragCoord;\n");
    result.insert(color+assignment.size(),
        "\n    if (firedodoWaterTermMode == 1) frag_color = vec4(fb.rgb, fade);"
        "\n    else if (firedodoWaterTermMode == 2) frag_color = vec4(punctual, fresnel_factor);"
        "\n    else if (firedodoWaterTermMode == 3) frag_color = vec4(radiance * fresnel_factor, df2.y);"
        "\n    else if (firedodoWaterTermMode == 4) frag_color = vec4(firedodoWaterUnshadowed, shadow);"
        "\n    else if (firedodoWaterTermMode == 5) frag_color = vec4("+normal+", clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10)).r);"
        "\n    else if (firedodoWaterTermMode == 6) frag_color = vec4(sunlit_linear * atten, perceptualRoughness);"
        "\n    else if (firedodoWaterTermMode == 7) frag_color = vec4(refCoord.w, view.w, littleWave.xy);"
        "\n    else if (firedodoWaterTermMode == 8) frag_color = vec4(littleWave.zw, pos.xy);"
        "\n    else if (firedodoWaterTermMode == 9) frag_color = vec4(wave1, pos.z);"
        "\n    else if (firedodoWaterTermMode == 10) frag_color = vec4(wave2, vdu);"
        "\n    else if (firedodoWaterTermMode == 11) frag_color = vec4(wave3, dist);"
        "\n    else if (firedodoWaterTermMode == 12) frag_color = vec4(dFdx(vec2(refCoord.w, view.w)), dFdy(vec2(refCoord.w, view.w)));"
        "\n    else if (firedodoWaterTermMode == 13) frag_color = vec4(dFdx(littleWave.xy), dFdy(littleWave.xy));"
        "\n    else if (firedodoWaterTermMode == 14) frag_color = vec4(dFdx(littleWave.zw), dFdy(littleWave.zw));"
        "\n    else if (firedodoWaterTermMode == 15) frag_color = vec4(textureQueryLod(bumpMap, vec2(refCoord.w, view.w)), textureQueryLod(bumpMap, littleWave.xy));"
        "\n    else if (firedodoWaterTermMode == 16) frag_color = vec4(textureQueryLod(bumpMap, littleWave.zw), 1, 0);"
        "\n    else if (firedodoWaterTermMode >= 17 && firedodoWaterTermMode <= 19) frag_color = vec4(textureLod(bumpMap, firedodoWaterExplicitUVLod.xy, firedodoWaterExplicitUVLod.z).rgb * 2 - 1, 1);"
        "\n    else if (firedodoWaterTermMode == 20) frag_color = vec4(distort, firedodoWaterClampedWarp);"
        "\n    else if (firedodoWaterTermMode == 21) frag_color = vec4(firedodoWaterFadeWarp, distort2);"
        "\n    else if (firedodoWaterTermMode == 22) frag_color = vec4(firedodoWaterReferenceDepthZ, firedodoWaterWarpDepthZ);"
        "\n    else if (firedodoWaterTermMode == 23) frag_color = firedodoWaterFadeGuard;"
        "\n    else if (firedodoWaterTermMode == 24) frag_color = vec4(distort2 + disp_dir * 0.08, distort2 - disp_dir * 0.08);"
        "\n    else if (firedodoWaterTermMode == 25) frag_color = vec4(textureLod(depthMap, firedodoWaterDepthUVTexel.xy, 0).r, texelFetch(depthMap, ivec2(firedodoWaterDepthUVTexel.zw), 0).r, 0, 1);"
        "\n    else if (firedodoWaterTermMode == 26) {"
        " vec3 ndc = firedodoWaterDepthUVTexel.xyz * 2.0 - vec3(1.0);"
        " vec4 homogeneous = inv_proj * vec4(ndc, 1.0);"
        " frag_color = vec4(ndc.z, homogeneous.zw, getPositionWithNDC(ndc).z); }\n");
    result.insert(light+punctual.size(),
        "\n    vec3 firedodoWaterUnshadowed = clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10)) * sunlit_linear * atten;\n");
    std::array<std::string,5> refractionExports={
        "\n    vec2 firedodoWaterClampedWarp = distort2;",
        "\n    vec2 firedodoWaterReferenceDepthZ = vec2(depth, refPos.z);",
        "\n    vec2 firedodoWaterFadeWarp = distort2;\n    vec2 firedodoWaterWarpDepthZ = vec2(depth, refPos.z);\n    vec4 firedodoWaterFadeGuard = vec4(pos.z, fade, water_mask, 1);",
        "\n        firedodoWaterFadeGuard.w = 2;",
        "\n    // Private observations above precede the unchanged production guard and fade scaling.\n"};
    if(reconstruction || bodyProjection) {
        refractionExports[1]+="\n    vec4 firedodoWaterReferenceNdcZ = vec4(firedodoWaterLastNdc(), refPos.z); vec2 firedodoWaterReferenceZW = firedodoWaterLastZW();";
        refractionExports[2]+="\n    vec4 firedodoWaterWarpNdcZ = vec4(firedodoWaterLastNdc(), refPos.z); vec2 firedodoWaterWarpZW = firedodoWaterLastZW();";
    }
    for(unsigned i=5;i>0;--i)
        result.insert(refractionPositions[i-1]+refractionAnchors[i-1].size(),refractionExports[i-1]);
    result.insert(out+declaration.size(),"\nuniform int firedodoWaterTermMode;\nuniform vec3 firedodoWaterExplicitUVLod;\nuniform vec4 firedodoWaterDepthUVTexel;\nuniform mat4 inv_proj;\n");
    if(ownership) result.insert(out+declaration.size(),"\nuniform ivec3 firedodoWaterOwnerRange;\n");
    if(interpolation) result.insert(out+declaration.size(),"\nnoperspective in vec4 firedodoWaveLinear0;\nnoperspective in vec4 firedodoWaveLinear1;\n");
    if(reconstruction || bodyProjection) result.insert(out+declaration.size(),"\nvec3 firedodoWaterLastNdc(); vec2 firedodoWaterLastZW();\n");
    if(bodyProjection){
        result.insert(out+declaration.size(),"\nvec3 firedodoWaterBodyPositionWithNDC(vec3 ndc);\n");
        for(unsigned i: {1u,2u}){
            const auto position=result.find(refractionAnchors[i]);
            const auto callPosition=result.find("getPositionWithNDC",position);
            if(position==std::string::npos || callPosition==std::string::npos)return false;
            result.replace(callPosition,std::string("getPositionWithNDC").size(),"firedodoWaterBodyPositionWithNDC");
        }
    }
    if(shadow) result.insert(out+declaration.size(),"\nvec4 firedodoWaterShadowPlane(int plane); vec4 firedodoWaterShadowTap(int tap); vec4 firedodoWaterShadowInput(int plane);\n");
    if(reflection) result.insert(out+declaration.size(),"\nvec4 firedodoWaterReflectionPlane(int plane);\n");
    if(reconstruction) {
        const std::array<std::string,3> replacements={
            "vec2 firedodoWaterQuotient = refCoord.xy/refCoord.z;\n    vec2 distort = firedodoWaterQuotient * 0.5 + 0.5;",
            "vec3 firedodoWaterRawWave = wavef;\n    vec3 waver = wavef*3;",
            "vec2 firedodoWaterNumerator = waver.xy * refScale;\n    vec2 firedodoWaterOffset = firedodoWaterNumerator / max(dmod, 1.0) * 2;\n    vec2 distort2 = distort + firedodoWaterOffset;\n    vec2 firedodoWaterUnclampedWarp = distort2;"};
        for(unsigned i=0;i<coordinateAnchors.size();++i)
            result.replace(result.find(coordinateAnchors[i]),coordinateAnchors[i].size(),replacements[i]);
    }
    return true;
}

enum class WaterBodyInstrumentationVariant {
    None,UnusedProvider,ForwardCalls,ConstantExports,
    ConditionalForwardExports,ConditionalCopyExports,ObservedNoExports,ConditionalForwardNoExports,UniformForwardNoExports,
    HoistedConditionalNoExports,UnconditionalCopyNoExports,UnconditionalObservedNoExports
};
// These controls deliberately provide NO reconstructed-Z oracle. They isolate
// source changes at mode0, retaining the entire original provider byte-for-byte.
inline bool waterBodyInstrumentationProvider(const std::string& source,std::string& result,
    WaterBodyInstrumentationVariant variant)
{
    result.clear();std::string validated;
    if(!waterBodyProjectionProvider(source,validated))return false;
    if(variant==WaterBodyInstrumentationVariant::UnusedProvider){result=validated;return true;}
    if(variant==WaterBodyInstrumentationVariant::ObservedNoExports){result=validated;return true;}
    if(variant==WaterBodyInstrumentationVariant::UnconditionalCopyNoExports ||
       variant==WaterBodyInstrumentationVariant::UnconditionalObservedNoExports){
        // Same unconditional copied arithmetic as the current observer, but no
        // getters or numerical exports. Unused writes may be optimized away;
        // source isolation is not proof of linked arithmetic equivalence.
        const std::string signature="vec3 getPositionWithNDC(vec3 ndc)";
        const std::string multiply="vec4 pos = inv_proj * vec4(ndc, 1.0);";
        const auto start=source.find(signature),mul=source.find(multiply,start),end=source.find('}',start);
        std::string helper=source.substr(start,end-start+1);
        const bool observed=variant==WaterBodyInstrumentationVariant::UnconditionalObservedNoExports;
        if(observed)helper.insert(mul-start+multiply.size(),
            "\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n");
        helper.replace(0,signature.size(),"vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)");
        result=source+"\n"+(observed?"vec3 firedodoWaterObservedNdc; vec2 firedodoWaterObservedZW;\n":"")+helper+"\n";
        return true;
    }
    if(variant==WaterBodyInstrumentationVariant::HoistedConditionalNoExports){
        // Same predicate and original helper, but a single evaluation BEFORE
        // control flow. Color-only source-placement witness, never a Z oracle.
        result=source+"\nuniform int firedodoWaterTermMode;\n"
            "vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc) {\n"
            "    vec3 position = getPositionWithNDC(ndc);\n"
            "    if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29) return position;\n"
            "    return position;\n}\n";
        return true;
    }
    if(variant==WaterBodyInstrumentationVariant::ConditionalForwardExports ||
       variant==WaterBodyInstrumentationVariant::ConditionalForwardNoExports ||
       variant==WaterBodyInstrumentationVariant::ConditionalCopyExports){
        // Keep the same mode predicate as the rejected observer. No control here
        // records NDC/ZW. Export controls use constant getters; the no-export
        // control uses exactly the reduced forwarded-calls main instead.
        const std::string signature="vec3 getPositionWithNDC(vec3 ndc)";
        const auto start=source.find(signature),brace=source.find('{',start),end=source.find('}',brace);
        std::string dispatcher;
        if(variant==WaterBodyInstrumentationVariant::ConditionalCopyExports){
            dispatcher=source.substr(start,end-start+1);
            dispatcher.insert(brace-start+1,
                "\n    if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29) return getPositionWithNDC(ndc);\n");
            dispatcher.replace(0,signature.size(),"vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)");
        }else dispatcher="vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc) {\n"
            "    if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29) return getPositionWithNDC(ndc);\n"
            "    return getPositionWithNDC(ndc);\n}";
        result=source+"\nuniform int firedodoWaterTermMode;\n"+dispatcher+"\n";
        if(variant!=WaterBodyInstrumentationVariant::ConditionalForwardNoExports)
            result+="vec3 firedodoWaterLastNdc() { return vec3(0); }\nvec2 firedodoWaterLastZW() { return vec2(0); }\n";
        return true;
    }
    if(variant!=WaterBodyInstrumentationVariant::ForwardCalls && variant!=WaterBodyInstrumentationVariant::ConstantExports &&
       variant!=WaterBodyInstrumentationVariant::UniformForwardNoExports)return false;
    result=source+"\nvec3 firedodoWaterBodyPositionWithNDC(vec3 ndc) { return getPositionWithNDC(ndc); }\n";
    if(variant==WaterBodyInstrumentationVariant::UniformForwardNoExports)
        result.insert(source.size(),"\nuniform int firedodoWaterTermMode;\n");
    if(variant==WaterBodyInstrumentationVariant::ConstantExports)
        result+="vec3 firedodoWaterLastNdc() { return vec3(0); }\nvec2 firedodoWaterLastZW() { return vec2(0); }\n";
    return true;
}
inline bool waterBodyInstrumentationFragment(const std::string& source,std::string& result,
    WaterBodyInstrumentationVariant variant)
{
    result.clear();
    if(variant==WaterBodyInstrumentationVariant::ConstantExports ||
       variant==WaterBodyInstrumentationVariant::ConditionalForwardExports ||
       variant==WaterBodyInstrumentationVariant::ConditionalCopyExports)
        return waterTermReplayFragment(source,result,false,false,false,false,false,false,true);
    if(variant!=WaterBodyInstrumentationVariant::UnusedProvider && variant!=WaterBodyInstrumentationVariant::ForwardCalls &&
       variant!=WaterBodyInstrumentationVariant::ObservedNoExports &&
       variant!=WaterBodyInstrumentationVariant::ConditionalForwardNoExports &&
       variant!=WaterBodyInstrumentationVariant::UniformForwardNoExports &&
       variant!=WaterBodyInstrumentationVariant::HoistedConditionalNoExports &&
       variant!=WaterBodyInstrumentationVariant::UnconditionalCopyNoExports &&
       variant!=WaterBodyInstrumentationVariant::UnconditionalObservedNoExports)return false;
    if(!waterTermReplayFragment(source,result))return false;
    if(variant==WaterBodyInstrumentationVariant::UnusedProvider)return true;
    for(const char* anchor:{"vec3 refPos = getPositionWithNDC(","refPos = getPositionWithNDC(vec3(distort2"}){
        const auto position=result.find(anchor);
        if(position==std::string::npos){result.clear();return false;}
        const auto call=result.find("getPositionWithNDC",position);
        result.replace(call,std::string("getPositionWithNDC").size(),"firedodoWaterBodyPositionWithNDC");
    }
    const std::string declaration="out vec4 frag_color;";
    result.insert(result.find(declaration)+declaration.size(),"\nvec3 firedodoWaterBodyPositionWithNDC(vec3 ndc);\n");
    return true;
}

struct WaterProductionTermObservation
{
    WaterColorTerms terms;
    std::array<float,4> directFactors{}; // unshadowed RGB, shadow scalar
    std::array<float,4> highlight{}; // actual direct normal XYZ, clamped bare punctual red
    std::array<float,4> atmosphere{}; // sunlit*atten RGB, authored roughness
    WaterWavePacket waves{};
    WaterSamplingPacket sampling{};
    WaterExplicitInputs explicitInputs{};
    WaterExplicitSamples explicitSamples{};
    WaterRefractionPacket refraction{};
    WaterDepthInputs depthInputs{};
    WaterDepthSamples depthSamples{};
    unsigned depthFormat=0,depthWidth=0,depthHeight=0;
    bool depthControl=false;
    WaterProjectionInputs projectionInputs{};
    WaterProjectionSamples projectionSamples{};
    std::array<float,16> projectionMatrix{}; // actual GL uniform, converted to row-major
    bool projectionControl=false;
    WaterReconstructionObservation reconstruction;
    WaterRawRasterObservation rawRaster;
    WaterGLFragmentOwnershipObservation glOwnership;
    WaterGLInterpolationObservation interpolation;
    WaterReflectionObservation reflection;
    WaterShadowObservation shadow;
    WaterVertexTriangleObservation vertexTriangle;
    std::array<float,4> color{};
    bool complete=false;
    bool valid() const
    {
        if(!complete || !terms.valid()) return false;
        for(float value:color) if(!std::isfinite(value)) return false;
        return true;
    }
};

struct WaterHighlightError
{
    std::array<float,3> normal{};
    float bareRed=0,productionReconstruction=0;
    float nativeAtmosphereRed=0,atmosphereRedDelta=0;
    bool nativeAtmosphereRedKnown=false;
};

inline bool validWaterHighlight(const std::array<float,4>& value)
{
    float lengthSquared=0;
    for(unsigned c=0;c<4;++c) {
        if(!std::isfinite(value[c])) return false;
        if(c<3) lengthSquared+=value[c]*value[c];
    }
    return std::abs(lengthSquared-1)<.002f && value[3]>=0 && value[3]<=10;
}

// Native atmosphere red is inferred only for a nonzero bare red contribution;
// it is not an independently sampled atmosphere factor. Normal differences and
// bare BRDF differences alone cannot establish a GGX arithmetic bug.
inline bool compareWaterHighlight(const WaterProductionTermObservation& production,
    const std::array<float,4>& nativeHighlight,const std::array<float,4>& nativeFactors,
    WaterHighlightError& result)
{
    result={};
    if(!production.valid() || !validWaterHighlight(production.highlight) ||
       !validWaterHighlight(nativeHighlight)) return false;
    for(float value:production.atmosphere) if(!std::isfinite(value) || value<0) return false;
    for(float value:nativeFactors) if(!std::isfinite(value) || value<0) return false;
    WaterHighlightError candidate;
    const float composed=production.highlight[3]*production.atmosphere[0];
    candidate.productionReconstruction=std::abs(composed-production.directFactors[0]);
    if(!std::isfinite(composed) || !std::isfinite(production.directFactors[0]) ||
       production.directFactors[0]<0 || candidate.productionReconstruction>
           1e-5f*std::max(1.f,production.directFactors[0])) return false;
    for(unsigned c=0;c<3;++c) candidate.normal[c]=nativeHighlight[c]-production.highlight[c];
    candidate.bareRed=nativeHighlight[3]-production.highlight[3];
    if(nativeHighlight[3]>1e-12f) {
        candidate.nativeAtmosphereRed=nativeFactors[0]/nativeHighlight[3];
        candidate.atmosphereRedDelta=candidate.nativeAtmosphereRed-production.atmosphere[0];
        if(!std::isfinite(candidate.nativeAtmosphereRed) || !std::isfinite(candidate.atmosphereRedDelta)) return false;
        candidate.nativeAtmosphereRedKnown=true;
    } else if(nativeFactors[0]!=0) return false;
    result=candidate; return true;
}

struct WaterDirectFactorError
{
    float productionReconstruction=0,nativeReconstruction=0,shadow=0;
    std::array<float,3> unshadowed{},lightContribution{},shadowContribution{};
};

// Algebraic split uses GL shadow as baseline: (Un-Ug)*Sg + Un*(Sn-Sg).
// It requires both factor packets to reconstruct observed direct RGB, and never
// divides by shadow (zero shadow is valid). This does not identify a shadow cause.
inline bool compareWaterDirectFactors(const WaterProductionTermObservation& production,
    const WaterColorTerms& native,const std::array<float,4>& nativeFactors,
    WaterDirectFactorError& result)
{
    result={};
    if(!production.valid() || !native.valid()) return false;
    for(const auto& factors:{production.directFactors,nativeFactors}) {
        for(float value:factors) if(!std::isfinite(value) || value<0) return false;
        if(factors[3]>1) return false;
    }
    WaterDirectFactorError candidate;
    candidate.shadow=nativeFactors[3]-production.directFactors[3];
    for(unsigned c=0;c<3;++c) {
        const float gl=production.directFactors[c]*production.directFactors[3];
        const float d3d=nativeFactors[c]*nativeFactors[3];
        const float ge=std::abs(gl-production.terms.direct[c]);
        const float ne=std::abs(d3d-native.direct[c]);
        if(!std::isfinite(gl) || !std::isfinite(d3d) ||
           ge>1e-5f*std::max(1.f,std::abs(production.terms.direct[c])) ||
           ne>1e-5f*std::max(1.f,std::abs(native.direct[c]))) return false;
        candidate.productionReconstruction=std::max(candidate.productionReconstruction,ge);
        candidate.nativeReconstruction=std::max(candidate.nativeReconstruction,ne);
        candidate.unshadowed[c]=nativeFactors[c]-production.directFactors[c];
        candidate.lightContribution[c]=candidate.unshadowed[c]*production.directFactors[3];
        candidate.shadowContribution[c]=nativeFactors[c]*candidate.shadow;
        if(!std::isfinite(candidate.unshadowed[c]) || !std::isfinite(candidate.lightContribution[c]) ||
           !std::isfinite(candidate.shadowContribution[c])) return false;
    }
    result=candidate; return true;
}

struct WaterTermPairError
{
    float replayColor=0,productionComposition=0;
    std::array<float,3> refraction{},direct{},reflection{}; // native minus GL
    float fresnel=0,fade=0,radianceFactor=0;
};

inline bool compareWaterTermPair(const WaterProductionTermObservation& production,
    const WaterColorTerms& native,const std::array<float,3>& measuredProduction,
    float storageTolerance,WaterTermPairError& result)
{
    result={};
    if(!production.valid() || !native.valid() || !std::isfinite(storageTolerance) ||
       storageTolerance<0) return false;
    WaterTermPairError candidate;
    const auto composed=production.terms.clamped();
    for(unsigned channel=0;channel<3;++channel) {
        if(!std::isfinite(measuredProduction[channel])) return false;
        candidate.replayColor=std::max(candidate.replayColor,
            std::abs(production.color[channel]-measuredProduction[channel]));
        candidate.productionComposition=std::max(candidate.productionComposition,
            std::abs(composed[channel]-production.color[channel]));
        candidate.refraction[channel]=native.refraction[channel]-production.terms.refraction[channel];
        candidate.direct[channel]=native.direct[channel]-production.terms.direct[channel];
        candidate.reflection[channel]=native.reflection[channel]-production.terms.reflection[channel];
        if(!std::isfinite(candidate.refraction[channel]) || !std::isfinite(candidate.direct[channel]) ||
           !std::isfinite(candidate.reflection[channel])) return false;
    }
    if(candidate.replayColor>storageTolerance || candidate.productionComposition>storageTolerance)
        return false;
    candidate.fresnel=native.direct[3]-production.terms.direct[3];
    candidate.fade=native.refraction[3]-production.terms.refraction[3];
    candidate.radianceFactor=native.reflection[3]-production.terms.reflection[3];
    result=candidate;
    return true;
}
}
