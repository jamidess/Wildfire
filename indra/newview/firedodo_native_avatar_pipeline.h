// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_impostor_raster.h"
#include "firedodo_native_impostor_sampling.h"
#include "firedodo_native_terrain_pipeline.h"
#include <mutex>
#include <string>

namespace firedodo_native
{
// Linden Research deferred/avatarV/F, avatarSkinV and rigid diffuseNoColorV/
// diffuseAlphaMaskNoColorF transcription, LGPL 2.1. Palette rows are already
// eye-space. The body has scalar adjacent-joint skinning, not objectSkin110.
inline const char* nativeAvatarShader()
{
    return R"(
cbuffer AvatarConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float3x4 normalTransform;
    float4 textureRow0; float4 textureRow1; float4 drawData;
    float4 wind; float4 sine; float4 gravity; uint4 textureSwizzle;
    float4 palette[45];
};
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
    float weight:BLENDWEIGHT0; float4 clothing:TEXCOORD1; };
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
float glMod(float value,float divisor) { return value-divisor*floor(value/divisor); }
VOut vs(VIn input) {
    VOut output;
    if(drawData.x>.5) {
        int i=(int)floor(input.weight); float x=frac(input.weight);
        float4 row0,row1,row2;
        [branch] if(i==14) {
            // Valid authored weight14 has fraction0. Never fetch row45.
            row0=palette[14]; row1=palette[29]; row2=palette[44];
        } else {
            row0=lerp(palette[i],palette[i+1],x);
            row1=lerp(palette[i+15],palette[i+16],x);
            row2=lerp(palette[i+30],palette[i+31],x);
        }
        float4 p=float4(input.position,1);
        float3 norm=normalize(float3(dot(row0.xyz,input.normal),dot(row1.xyz,input.normal),
            dot(row2.xyz,input.normal)));
        if(drawData.y>.5) {
            // Keep the actual source polynomial/mod reduction and its unusual
            // z-phase shift. Substituting sin(), fmod() or a setting flag is
            // not the linked avatar cloth source.
            float4 windEffect=dot(norm,wind.xyz);
            float z=dot(row2,p);
            windEffect.xyz=z*float3(.015,.015,.015)+windEffect.xyz;
            windEffect.w=(windEffect.w*2+1)*wind.w;
            windEffect.xyz=windEffect.xyz*sine.xyz+sine.www;
            float4 temp1=0,temp0=0,temp2=0,offsetPos=0;
            temp1.xyz=windEffect.xyz*.159154943;
            temp0.y=glMod(temp1.x,1); windEffect.x=temp0.y*6.28318530;
            temp1.z=temp1.z-1.5707963; temp0.y=glMod(temp1.z,1);
            windEffect.z=temp0.y*6.28318530;
            windEffect.xyz=windEffect.xyz+float3(-3.141592,-3.141592,-3.141592);
            temp1=windEffect*windEffect;
            float4 sinWave=-temp1*.00018542+.0083143;
            sinWave=sinWave*-temp1+.166666;
            sinWave=sinWave*-temp1+1;
            sinWave=sinWave*windEffect;
            sinWave.xyz=sinWave.xyz*wind.w+windEffect.www;
            temp1=dot(norm,gravity.xyz);
            temp1=min(temp1,float4(.2,0,0,0)); temp1=temp1*float4(1.5,0,0,0);
            sinWave.x=sinWave.x+temp1.x;
            sinWave.xyz=sinWave.xyz*input.clothing.w;
            sinWave.xyz=max(sinWave.xyz,float3(-1,-1,-1));
            offsetPos=input.clothing*sinWave.x;
            temp2=wind*sinWave.z+float4(norm,0);
            offsetPos=float4(1,1,1,0)*offsetPos+p;
            norm+=temp2.xyz*2;
            norm=normalize(norm); p=offsetPos;
        }
        float4 eye=float4(dot(row0,p),dot(row1,p),dot(row2,p),1);
        output.position=mul(modelViewProjection,eye); output.normal=norm;
        output.uv=input.uv;
    } else {
        output.position=mul(modelViewProjection,float4(input.position,1));
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
        float4 uv=float4(input.uv,0,1);
        output.uv=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    }
    return output;
}
float swizzleValue(float4 value,uint selector) {
    if(selector==4) return 0; if(selector==5) return 1; return value[selector];
}
struct POut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#ifdef FIREDODO_AVATAR_EMISSIVE
    float4 emissive:SV_Target3;
#endif
};
POut ps(VOut input) {
    POut output; float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    float4 color=float4(swizzleValue(tap,textureSwizzle.x),swizzleValue(tap,textureSwizzle.y),
        swizzleValue(tap,textureSwizzle.z),swizzleValue(tap,textureSwizzle.w));
    clip(color.a-drawData.z);
    output.diffuse=float4(color.rgb,0); output.specular=0;
    float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.normal=float4(n.xy/f+.5,0,.34);
#ifdef FIREDODO_AVATAR_EMISSIVE
    output.emissive=0;
#endif
    return output;
}
)";
}

class AvatarGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    struct Pipeline { AvatarDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    bool mSourceDepth24=false,mSourceRasterGeometry=false,mMirroredSource=false;
    ImpostorSourceSamplingPolicy mSamplingPolicy=ImpostorSourceSamplingPolicy::CanonicalReference;
    std::string mPixelShaderSource;
    Com<ID3DBlob> mPixelShaderBytecode;
    static bool allImpostorSourceStates(const AvatarSnapshot& source) {
        return !source.states().empty() && std::all_of(source.states().begin(),source.states().end(),
            [](const AvatarDrawState& state) { return state.scope==AvatarDrawScope::ImpostorGeneration; });
    }
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2;
    static constexpr unsigned constantWords=236,constantStride=1024,maxStates=64;
    static_assert(constantWords*sizeof(float)<=constantStride && constantStride%256==0,
        "Avatar constants include all45 raw palette entries in aligned owned CBVs");
    static D3D12_BLEND blendFactor(std::uint32_t value,bool alpha) {
        switch(value) {
        case 0:return D3D12_BLEND_ZERO;
        case 1:return D3D12_BLEND_ONE;
        case 0x0300:return alpha?D3D12_BLEND_SRC_ALPHA:D3D12_BLEND_SRC_COLOR;
        case 0x0301:return alpha?D3D12_BLEND_INV_SRC_ALPHA:D3D12_BLEND_INV_SRC_COLOR;
        case 0x0302:return D3D12_BLEND_SRC_ALPHA;
        case 0x0303:return D3D12_BLEND_INV_SRC_ALPHA;
        case 0x0304:return D3D12_BLEND_DEST_ALPHA;
        case 0x0305:return D3D12_BLEND_INV_DEST_ALPHA;
        case 0x0306:return alpha?D3D12_BLEND_DEST_ALPHA:D3D12_BLEND_DEST_COLOR;
        case 0x0307:return alpha?D3D12_BLEND_INV_DEST_ALPHA:D3D12_BLEND_INV_DEST_COLOR;
        // GL4.6 table17.2 permits this operand in source/destination RGB
        // and alpha. Its alpha factor is exactly1, not the RGB saturation.
        case 0x0308:return alpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA_SAT;
        case 0x8001:case 0x8003:return D3D12_BLEND_BLEND_FACTOR;
        case 0x8002:case 0x8004:return D3D12_BLEND_INV_BLEND_FACTOR;
        default:return D3D12_BLEND_ZERO; // valid() rejects unsupported GL factors.
        }
    }
    static D3D12_BLEND_OP blendEquation(std::uint32_t value) {
        switch(value) {
        case 0x8007:return D3D12_BLEND_OP_MIN;
        case 0x8008:return D3D12_BLEND_OP_MAX;
        case 0x800A:return D3D12_BLEND_OP_SUBTRACT;
        case 0x800B:return D3D12_BLEND_OP_REV_SUBTRACT;
        default:return D3D12_BLEND_OP_ADD;
        }
    }
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    bool sourceRasterGeometry() const { return mSourceRasterGeometry; }
    bool mirroredSource() const { return mMirroredSource; }
    ImpostorSourceSamplingPolicy samplingPolicy() const { return mSamplingPolicy; }
    const std::string& pixelShaderSource() const { return mPixelShaderSource; }
    ID3DBlob* pixelShaderBytecode() const { return mPixelShaderBytecode.Get(); }
    ID3D12PipelineState* pipeline(const AvatarDrawState& state) const {
        for(const auto& pipeline:mPipelines) if(sameAvatarPipelineState(state,pipeline.state))
            return pipeline.value.Get();
        return nullptr;
    }
    bool contains(const AvatarSnapshot& source,
        ImpostorSourceSamplingPolicy effective=ImpostorSourceSamplingPolicy::CanonicalReference,bool mirroredSource=false) const {
        if(mSamplingPolicy!=effective || mMirroredSource!=mirroredSource) return false;
        if(mSourceRasterGeometry!=(mSourceDepth24 && allImpostorSourceStates(source))) return false;
        for(const auto& state:source.states()) if(!pipeline(state)) return false;
        return !mPipelines.empty();
    }
    static bool validStates(const AvatarSnapshot& source) {
        if(!source.ready()) return false;
        std::array<const AvatarDrawState*,maxStates> distinct{};
        unsigned count=0;
        for(const auto& state:source.states()) {
            if(!state.valid()) return false;
            if(std::any_of(distinct.begin(),distinct.begin()+count,[&](const auto* prior) {
                return sameAvatarPipelineState(state,*prior);
            })) continue;
            if(count>=maxStates) return false;
            distinct[count++]=&state;
        }
        return true;
    }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        const AvatarSnapshot& source,std::string* diagnostic=nullptr,
        DXGI_FORMAT depthFormat=DXGI_FORMAT_D32_FLOAT,
        ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto,
        float sourceRasterViewport=0.f,bool mirroredSource=false)
    {
        if(diagnostic) diagnostic->clear();
        if(mRoot) return E_UNEXPECTED;
        if(!device || !config.valid() || !validStates(source) || !validImpostorSourceSamplingPolicy(samplingPolicy) ||
           (depthFormat!=DXGI_FORMAT_D32_FLOAT && depthFormat!=DXGI_FORMAT_D24_UNORM_S8_UINT)) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,geometry,error,serialized;
        const bool sourceRaster=depthFormat==DXGI_FORMAT_D24_UNORM_S8_UINT && allImpostorSourceStates(source);
        std::uint32_t sourceWidth=0,sourceHeight=0;
        const bool mirrorViewportSnap=sourceRasterViewport>0.f &&
            decodeImpostorAvatarRasterViewport(sourceRasterViewport,sourceWidth,sourceHeight);
        if(mirroredSource && (!sourceRaster || (sourceRasterViewport!=0.f && !mirrorViewportSnap) || config.emissive))
            return E_INVALIDARG;
        const auto effective=selectImpostorSourceSamplingPolicy(samplingPolicy,sourceRaster,sourceRasterViewport,mirroredSource);
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        struct VertexEntry { std::string source; Com<ID3DBlob> shader; };
        struct PixelEntry { std::string source; Com<ID3DBlob> shader;
            ImpostorSourceSamplingPolicy policy=ImpostorSourceSamplingPolicy::CanonicalReference; bool emissive=false; };
        struct GeometryEntry { std::string source; Com<ID3DBlob> shader; };
        struct Cache { std::mutex mutex; std::array<VertexEntry,2> vertices;
            std::array<PixelEntry,4> pixels; GeometryEntry geometry; };
        static Cache cache;
        std::string shader;
        if(config.emissive) shader="#define FIREDODO_AVATAR_EMISSIVE 1\n";
        shader+=nativeAvatarShader();
        const auto pixelSource=impostorSourceSamplingShader(shader,effective);
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostic && error)
                diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        {
            std::lock_guard<std::mutex> lock(cache.mutex);
            auto& vertexEntry=cache.vertices[config.emissive?1:0];
            if(vertexEntry.shader && vertexEntry.source==shader) vertex=vertexEntry.shader;
            else {
                HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-system-avatar",nullptr,nullptr,
                    "vs","vs_5_0",flags1,flags2,&vertex,&error); if(FAILED(hr)) return report(hr);
                vertexEntry.source=shader; vertexEntry.shader=vertex;
            }
            const unsigned pixelIndex=(config.emissive?2u:0u)+
                (effective==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1?1u:0u);
            auto& pixelEntry=cache.pixels[pixelIndex];
            if(pixelEntry.shader && pixelEntry.source==pixelSource && pixelEntry.policy==effective &&
               pixelEntry.emissive==config.emissive) pixel=pixelEntry.shader;
            else {
                error.Reset(); const auto hr=D3DCompile(pixelSource.data(),pixelSource.size(),"native-system-avatar",nullptr,nullptr,
                    "ps","ps_5_0",flags1,flags2,&pixel,&error); if(FAILED(hr)) return report(hr);
                pixelEntry.source=pixelSource; pixelEntry.shader=pixel;
                pixelEntry.policy=effective; pixelEntry.emissive=config.emissive;
            }
            if(sourceRaster) {
                // The VS must remain a separately compiled canonical program.
                // A post-VS source GS owns late GL-depth conversion and the
                // guarded viewport snap. Sampling policy changes only the PS;
                // canonical VS compilation and this geometry program stay fixed.
                const auto geometrySource=mirroredSource?nativeImpostorMirroredAvatarRasterGeometryShader(false,mirrorViewportSnap):
                    nativeImpostorAvatarRasterGeometryShader();
                auto& cachedGeometry=cache.geometry;
                if(cachedGeometry.shader && cachedGeometry.source==geometrySource) geometry=cachedGeometry.shader;
                else {
                    error.Reset(); const auto hr=D3DCompile(geometrySource.data(),geometrySource.size(),
                        "native-impostor-avatar-raster",nullptr,nullptr,"gs","gs_5_0",flags1,flags2,&geometry,&error);
                    if(FAILED(hr)) return report(hr);
                    cachedGeometry.source=geometrySource; cachedGeometry.shader=geometry;
                }
            }
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[0].Descriptor={0,0};
        roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) {
            roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[at+1].DescriptorTable={1,&ranges[at]}; roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC root={3,roots,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        HRESULT hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,weight)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,clothing)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& state:source.states()) {
            if(pipeline(state)) continue;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
            desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            if(geometry) desc.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()}; desc.InputLayout={input,5};
            desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
            desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
            desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            desc.RasterizerState.FrontCounterClockwise=(state.frontFace==0x0901)!=mirroredSource?TRUE:FALSE;
            desc.BlendState.IndependentBlendEnable=TRUE;
            for(unsigned at=0;at<config.targets();++at) {
                const auto& indexed=state.blends[at];
                auto& blend=desc.BlendState.RenderTarget[at]; blend.BlendEnable=indexed.enabled;
                blend.SrcBlend=blendFactor(indexed.sourceRgb,false);
                blend.DestBlend=blendFactor(indexed.destinationRgb,false);
                blend.SrcBlendAlpha=blendFactor(indexed.sourceAlpha,true);
                blend.DestBlendAlpha=blendFactor(indexed.destinationAlpha,true);
                blend.BlendOp=blendEquation(indexed.equationRgb);
                blend.BlendOpAlpha=blendEquation(indexed.equationAlpha);
                // GL and D3D MIN/MAX ignore these operands. Express the
                // effective state in the PSO without discarding captured GL
                // factors or producing D3D's ignored-factor warning.
                if(blend.BlendOp==D3D12_BLEND_OP_MIN || blend.BlendOp==D3D12_BLEND_OP_MAX)
                    blend.SrcBlend=blend.DestBlend=D3D12_BLEND_ONE;
                if(blend.BlendOpAlpha==D3D12_BLEND_OP_MIN || blend.BlendOpAlpha==D3D12_BLEND_OP_MAX)
                    blend.SrcBlendAlpha=blend.DestBlendAlpha=D3D12_BLEND_ONE;
                blend.RenderTargetWriteMask=state.colorWriteMasks[at]; desc.RTVFormats[at]=config.format(at);
            }
            desc.DepthStencilState.DepthEnable=state.depthTest;
            desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?
                D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
            desc.NumRenderTargets=config.targets(); desc.DSVFormat=depthFormat;
            Pipeline candidate; candidate.state=state;
            hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&candidate.value)); if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(candidate));
        }
        mSourceDepth24=depthFormat==DXGI_FORMAT_D24_UNORM_S8_UINT; mSourceRasterGeometry=sourceRaster;
        mMirroredSource=mirroredSource;
        mSamplingPolicy=effective; mPixelShaderSource=pixelSource; mPixelShaderBytecode=pixel;
        return S_OK;
    }
};
}
