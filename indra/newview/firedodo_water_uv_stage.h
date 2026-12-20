// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstddef>
#include <cmath>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native {
// Private observer only. Unlike the position companion, this recompiles the
// extended PS interface around the retained body. None never changes the PSO.
enum class WaterUvStage { None,PassThrough,Correction };
// Separate private exports; none of these selectors changes normal rendering.
enum class WaterUvObservation { Interpolation,Waves,Sampling,Refraction,GuardRefraction,FrameGuardRefraction,FoldedGuardRefraction };
// Explicit private enablement. No literal Z, GL data, marker mask or RGB oracle.
struct WaterUvFoldedControl { bool active=false; bool floorDepth=false; };
inline bool waterUvFloorDepthSamplerAdmitted(const WaterSceneSampler& sampler) {
    return sampler.valid() && sampler.filter==WaterSceneFilter::Point &&
        sampler.u==WaterSceneAddress::Clamp && sampler.v==WaterSceneAddress::Clamp;
}
// Bottom-row-first target. This literal affects only the guard decision, never
// the sampled depth, pre-guard warp, normals, fade, indexed geometry or owners.
struct WaterUvGuardControl {
    unsigned x=0,y=0;
    float warpedSceneZ=0;
    bool active=false;
    bool valid(unsigned width,unsigned height) const {
        return width && height && x<width && y<height && std::isfinite(warpedSceneZ);
    }
};
inline bool validWaterUvObservation(WaterUvObservation observation) {
    return observation==WaterUvObservation::Interpolation || observation==WaterUvObservation::Waves ||
        observation==WaterUvObservation::Sampling || observation==WaterUvObservation::Refraction ||
        observation==WaterUvObservation::GuardRefraction || observation==WaterUvObservation::FrameGuardRefraction ||
        observation==WaterUvObservation::FoldedGuardRefraction;
}
inline bool validWaterUvStage(WaterUvStage stage) {
    return stage==WaterUvStage::None || stage==WaterUvStage::PassThrough ||
        stage==WaterUvStage::Correction;
}
namespace water_uv_detail {
inline const std::string uvFields=R"(
    nointerpolation float4 uvOrigin:TEXCOORD11;
    nointerpolation float4 uvBase0:TEXCOORD12;
    nointerpolation float4 uvBase1:TEXCOORD13;
    nointerpolation float4 uvDx0:TEXCOORD14;
    nointerpolation float4 uvDx1:TEXCOORD15;
    nointerpolation float4 uvDy0:TEXCOORD16;
    nointerpolation float4 uvDy1:TEXCOORD17;
)";
inline std::string uvOutput(std::string input,bool geometry) {
    const auto close=input.rfind('}'); if(close==std::string::npos) return {};
    input.insert(close,uvFields+(geometry?"uint primitive:SV_PrimitiveID;\n":""));
    if(geometry) input.replace(input.find("VSOut"),5,"UvOut");
    return input;
}
inline std::string uvGeometry(const std::string& declaration) {
    return declaration+uvOutput(declaration,true)+R"(
cbuffer PrivateWaterUvViewport:register(b3) { float2 uvExtent; };
float2 grid(float4 p) {
    precise float2 scale=uvExtent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    return round(window*256)/256;
}
bool strictInside(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
UvOut forward(VSOut v,uint primitive) {
    UvOut o=(UvOut)0;
    o.position=v.position; o.normal=v.normal; o.bigWave=v.bigWave; o.littleWave=v.littleWave;
    o.viewPosition=v.viewPosition; o.worldView=v.worldView; o.tangent=v.tangent;
    o.reference=v.reference; o.varyingLight=v.varyingLight;
    o.waveLinear0=v.waveLinear0; o.waveLinear1=v.waveLinear1; o.primitive=primitive;
    o.uvOrigin.xy=grid(v.position); return o;
}
[maxvertexcount(3)] void uvPass(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<UvOut> stream) {
    for(uint i=0;i<3;++i) stream.Append(forward(v[i],primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void uvCorrect(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<UvOut> stream) {
    bool admitted=true;
    for(uint i=0;i<3;++i) admitted=admitted && strictInside(v[i].position)
        && all(isfinite(v[i].bigWave)) && all(isfinite(v[i].littleWave));
    precise float2 s0=grid(v[0].position),s1=grid(v[1].position),s2=grid(v[2].position);
    precise float2 q1=s1-s0,q2=s2-s0;
    precise float area=q1.x*q2.y-q1.y*q2.x;
    admitted=admitted && all(isfinite(s0)) && all(isfinite(s1)) && all(isfinite(s2)) && isfinite(area) && area!=0;
    float4 b0=0,b1=0,dx0=0,dx1=0,dy0=0,dy1=0;
    if(admitted) {
        precise float4 f00=float4(v[0].bigWave,v[0].littleWave.xy)/v[0].position.w;
        precise float4 f10=float4(v[1].bigWave,v[1].littleWave.xy)/v[1].position.w;
        precise float4 f20=float4(v[2].bigWave,v[2].littleWave.xy)/v[2].position.w;
        precise float4 f01=float4(v[0].littleWave.zw,1,0)/v[0].position.w;
        precise float4 f11=float4(v[1].littleWave.zw,1,0)/v[1].position.w;
        precise float4 f21=float4(v[2].littleWave.zw,1,0)/v[2].position.w;
        b0=f00; b1=f01;
        dx0=((f10-f00)*q2.y-(f20-f00)*q1.y)/area;
        dy0=((f20-f00)*q1.x-(f10-f00)*q2.x)/area;
        dx1=((f11-f01)*q2.y-(f21-f01)*q1.y)/area;
        dy1=((f21-f01)*q1.x-(f11-f01)*q2.x)/area;
        admitted=all(isfinite(b0)) && all(isfinite(b1)) && all(isfinite(dx0)) &&
            all(isfinite(dx1)) && all(isfinite(dy0)) && all(isfinite(dy1));
    }
    for(uint vertexIndex=0;vertexIndex<3;++vertexIndex) {
        UvOut o=forward(v[vertexIndex],primitive);
        if(admitted) {
            o.uvOrigin=float4(s0,1,0); o.uvBase0=b0; o.uvBase1=b1;
            o.uvDx0=dx0; o.uvDx1=dx1; o.uvDy0=dy0; o.uvDy1=dy1;
        }
        stream.Append(o);
    }
    stream.RestartStrip();
}
)";
}
inline std::string uvPixel(std::string source,const std::string& declaration,
    WaterUvObservation observation=WaterUvObservation::Interpolation) {
    if(!validWaterUvObservation(observation)) return {};
    const auto start=source.find(declaration); if(start==std::string::npos) return {};
    source.replace(start,declaration.size(),uvOutput(declaration,false));
    const auto entry=source.find("PSOut ps(VSOut input"); if(entry==std::string::npos) return {};
    source.replace(entry,8,"PSOut retainedPs"); // Body retained except explicit private intervention below.
    if(observation==WaterUvObservation::FoldedGuardRefraction) {
        source.insert(entry,R"(
cbuffer PrivateWaterUvFrameExtent:register(b3) { float2 uvExtent; };
cbuffer PrivateWaterUvGuard:register(b4) { uint2 uvGuardPixel; float uvGuardZ; uint uvGuardActive; };
ByteAddressBuffer uvFoldedZ:register(t32);
)");
        const std::string decision="float decisionWarpZ=refPosition.z;";
        auto at=source.find(decision); if(at==std::string::npos) return {};
        source.insert(at+decision.size(),R"(
                originalWarpZ=decisionWarpZ;
                calculatedWarpZ=decisionWarpZ;
                if(uvGuardActive!=0) {
                    uint pixel=uint(input.position.x)+uint(input.position.y)*uint(uvExtent.x);
                    calculatedWarpZ=asfloat(uvFoldedZ.Load(pixel*16));
                    decisionWarpZ=calculatedWarpZ;
                }
)");
        const std::string exportSite="output.termHighlight=refractionDispersion;";
        at=source.find(exportSite); if(at==std::string::npos) return {};
        // Z values need function scope because this export follows the guard.
        const std::string body=") { PSOut output;";
        at=source.find(body,entry); if(at==std::string::npos) return {};
        source.insert(at+body.size(),"\n    float originalWarpZ=0,calculatedWarpZ=0;\n");
        at=source.find(exportSite); if(at==std::string::npos) return {};
        source.replace(at,exportSite.size(),"output.termHighlight=float4(float(primitiveBase+primitiveId+1),float(primitiveDraw+1),originalWarpZ,calculatedWarpZ);");
    }
    if(observation==WaterUvObservation::FrameGuardRefraction) {
        source.insert(entry,R"(
cbuffer PrivateWaterUvFrameExtent:register(b3) { float2 uvExtent; };
cbuffer PrivateWaterUvGuard:register(b4) { uint2 uvGuardPixel; float uvGuardZ; uint uvGuardActive; };
ByteAddressBuffer uvGuardFrame:register(t31);
)");
        const std::string entryBody=") { PSOut output;";
        auto at=source.find(entryBody,entry); if(at==std::string::npos) return {};
        source.insert(at+entryBody.size(),R"(
    uint framePixel=uint(input.position.x)+uint(uvExtent.y-1-uint(input.position.y))*uint(uvExtent.x);
    uint frameByte=(uvGuardFrame.Load((framePixel/8)*4)>>((framePixel%8)*4))&15;
    float frameOriginalGuard=float(frameByte&3),frameCandidateGuard=float((frameByte>>2)&3);
    float frameObservedGuard=0;
)");
        const std::string decision="float decisionWarpZ=refPosition.z;";
        at=source.find(decision); if(at==std::string::npos) return {};
        source.insert(at+decision.size(),R"(
                frameObservedGuard=decisionWaterZ<decisionWarpZ-.05?2:1;
                float frameUsedGuard=frameObservedGuard;
                if(uvGuardActive!=0 && frameOriginalGuard>0 && frameCandidateGuard>0 &&
                    frameOriginalGuard!=frameCandidateGuard && frameObservedGuard==frameCandidateGuard)
                    frameUsedGuard=frameOriginalGuard;
)");
        const std::string marker="decisionWaterZ<decisionWarpZ-.05?2:1);";
        at=source.find(marker); if(at==std::string::npos) return {};
        source.replace(at,marker.size(),"frameUsedGuard);");
        const std::string guard="distorted=productionWaterDepthGuard(screenUv,distorted,decisionWaterZ,decisionWarpZ);";
        at=source.find(guard); if(at==std::string::npos) return {};
        source.replace(at,guard.size(),"distorted=frameUsedGuard==2?screenUv:distorted;");
        const std::string exportSite="output.termHighlight=refractionDispersion;";
        at=source.find(exportSite); if(at==std::string::npos) return {};
        // Deliberate fifth-packet ABI: whole actual ownership + original and
        // observed pre-intervention markers. First four refraction planes stay.
        source.replace(at,exportSite.size(),"output.termHighlight=float4(float(primitiveBase+primitiveId+1),float(primitiveDraw+1),frameOriginalGuard,frameObservedGuard);");
    }
    if(observation==WaterUvObservation::GuardRefraction) {
        source.insert(entry,"cbuffer PrivateWaterUvGuard:register(b4) { uint2 uvGuardPixel; float uvGuardZ; uint uvGuardActive; };\n");
        const std::string marker="float decisionWarpZ=refPosition.z;";
        const auto at=source.find(marker); if(at==std::string::npos) return {};
        source.insert(at+marker.size(),
            "\n                if(uvGuardActive!=0 && all(uint2(input.position.xy)==uvGuardPixel)) decisionWarpZ=uvGuardZ;\n");
    }
    if(observation!=WaterUvObservation::Interpolation) {
        // Suppress only the last private interpolation export, allowing the
        // existing wave/sampling/refraction exports to occupy these five MRTs.
        // Keep VS fields/root ABI and every main-output expression unchanged.
        const std::string marker="#ifdef WATER_REFERENCE_STAGES\n#ifdef WATER_WAVE_INTERPOLATION\n#ifndef WATER_OBSERVER_EXPORT_MASK";
        const auto at=source.find(marker); if(at==std::string::npos) return {};
        source.replace(at,marker.size(),
            "#if defined(WATER_REFERENCE_STAGES) && !defined(WATER_UV_OBSERVATION)\n#ifdef WATER_WAVE_INTERPOLATION\n#ifndef WATER_OBSERVER_EXPORT_MASK");
    }
    source+=R"(
cbuffer PrivateWaterUvViewport:register(b3) { float2 uvExtent; };
bool replaceWave(inout VSOut v) {
    if(v.uvOrigin.z!=1) return false;
    precise float2 pixelLocation=float2(v.position.x,uvExtent.y-v.position.y);
    precise float2 delta=pixelLocation-v.uvOrigin.xy;
    precise float4 n0=v.uvBase0+v.uvDx0*delta.x+v.uvDy0*delta.y;
    precise float4 n1=v.uvBase1+v.uvDx1*delta.x+v.uvDy1*delta.y;
    if(!all(isfinite(n0)) || !all(isfinite(n1)) || n1.z<=0) return false;
    // Keep the plane evaluation precise, but do not propagate a precise final
    // quotient through mutable input waves into the retained sampling body.
    float4 u0=n0/n1.z;
    float2 u1=n1.xy/n1.z;
    if(!all(isfinite(u0)) || !all(isfinite(u1))) return false;
    v.bigWave=u0.xy; v.littleWave=float4(u0.zw,u1); return true;
}
PSOut uvPs(VSOut input,uint primitive:SV_PrimitiveID) {
    replaceWave(input); return retainedPs(input,primitive);
}
)";
    if(observation==WaterUvObservation::FrameGuardRefraction || observation==WaterUvObservation::FoldedGuardRefraction) {
        const std::string duplicate="cbuffer PrivateWaterUvViewport:register(b3) { float2 uvExtent; };";
        const auto at=source.find(duplicate); if(at==std::string::npos) return {};
        source.erase(at,duplicate.size());
    }
    return source;
}

} // namespace water_uv_detail

class WaterUvStages {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,14> mPipelines;
public:
    static constexpr unsigned viewportRoot=5;
    static constexpr unsigned guardRoot=6;
    static constexpr unsigned guardFrameRoot=7;
    static constexpr unsigned foldedRoot=8;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(WaterUvStage stage,
        WaterUvObservation observation=WaterUvObservation::Interpolation) const {
        if(!validWaterUvObservation(observation)) return nullptr;
        const auto index=unsigned(observation)*2;
        return stage==WaterUvStage::PassThrough?mPipelines[index].Get():
            stage==WaterUvStage::Correction?mPipelines[index+1].Get():nullptr;
    }
    HRESULT create(ID3D12Device* device,ID3DBlob* serializedRoot,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original,const std::string& actualShader,
        std::string* diagnostics=nullptr,WaterUvObservation observation=WaterUvObservation::Interpolation) {
        if(diagnostics) diagnostics->clear();
        if(!device || !serializedRoot || !original.VS.pShaderBytecode ||
            !original.PS.pShaderBytecode || original.NumRenderTargets!=8 ||
            original.SampleDesc.Count!=1 || !validWaterUvObservation(observation)) return E_INVALIDARG;
        const auto first=unsigned(observation)*2;
        if(mRoot && mPipelines[first] && mPipelines[first+1]) return S_OK;
        const auto begin=actualShader.find("struct VSOut {"),end=actualShader.find("VSOut vs(",begin);
        if(begin==std::string::npos || end==std::string::npos || begin>=end) return E_INVALIDARG;
        const auto declaration=actualShader.substr(begin,end-begin);
        const auto gs=water_uv_detail::uvGeometry(declaration);
        const auto ps=water_uv_detail::uvPixel(actualShader,declaration,observation);
        if(gs.empty() || ps.empty()) return E_INVALIDARG;
        Com<ID3D12RootSignatureDeserializer> deserializer;
        HRESULT hr=D3D12CreateRootSignatureDeserializer(serializedRoot->GetBufferPointer(),
            serializedRoot->GetBufferSize(),IID_PPV_ARGS(&deserializer));
        if(FAILED(hr)) return hr;
        const auto* oldRoot=deserializer->GetRootSignatureDesc();
        if(oldRoot->NumParameters!=viewportRoot ||
            (oldRoot->Flags & (D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS |
                D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS))) return E_INVALIDARG;
        std::vector<D3D12_ROOT_PARAMETER> roots(oldRoot->pParameters,oldRoot->pParameters+oldRoot->NumParameters);
        D3D12_ROOT_PARAMETER viewport={}; viewport.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        viewport.Constants={3,0,2}; viewport.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots.push_back(viewport); auto desc=*oldRoot;
        D3D12_ROOT_PARAMETER guard={}; guard.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        guard.Constants={4,0,4}; guard.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots.push_back(guard);
        D3D12_ROOT_PARAMETER frame={}; frame.ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        frame.Descriptor={31,0}; frame.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots.push_back(frame);
        D3D12_ROOT_PARAMETER folded={}; folded.ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        folded.Descriptor={32,0}; folded.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots.push_back(folded);
        desc.NumParameters=static_cast<UINT>(roots.size()); desc.pParameters=roots.data();
        Com<ID3DBlob> serialized,error,pixel; Com<ID3D12RootSignature> root=mRoot;
        const auto report=[&](HRESULT result) {
            if(FAILED(result) && diagnostics && error) diagnostics->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return result;
        };
        if(!root) {
            hr=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) return report(hr);
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
            if(FAILED(hr)) return hr;
        }
        const char* exportMacro=observation==WaterUvObservation::Waves?"WATER_WAVES":
            observation==WaterUvObservation::Sampling?"WATER_SAMPLING":
            (observation==WaterUvObservation::Refraction || observation==WaterUvObservation::GuardRefraction ||
                observation==WaterUvObservation::FrameGuardRefraction || observation==WaterUvObservation::FoldedGuardRefraction)?
                "WATER_REFRACTION":"WATER_UV_INTERPOLATION";
        const D3D_SHADER_MACRO defines[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},
            {observation==WaterUvObservation::Interpolation?"WATER_UV_PRIVATE":"WATER_UV_OBSERVATION","1"},
            {exportMacro,"1"},
            {nullptr,nullptr}};
        error.Reset();
        hr=D3DCompile(ps.data(),ps.size(),"private-water-uv-stage",defines,nullptr,
            "uvPs","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return report(hr);
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        std::array<Com<ID3D12PipelineState>,2> pipelines;
        const char* entries[]={"uvPass","uvCorrect"};
        for(unsigned stage=0;stage<2;++stage) {
            Com<ID3DBlob> geometry; error.Reset();
            hr=D3DCompile(gs.data(),gs.size(),"private-water-uv-stage",defines,nullptr,
                entries[stage],"gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometry,&error);
            if(FAILED(hr)) return report(hr);
            // Retain exact VS, indexed geometry and raster/format/depth/blend
            // state. PS body retained in source, NOT identical PS bytecode.
            auto state=original; state.pRootSignature=root.Get(); state.InputLayout={layout,3};
            state.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipelines[stage]));
            if(FAILED(hr)) return hr;
        }
        mRoot=std::move(root);
        for(unsigned stage=0;stage<2;++stage) mPipelines[first+stage]=std::move(pipelines[stage]);
        return S_OK;
    }
};
} // namespace firedodo_native
