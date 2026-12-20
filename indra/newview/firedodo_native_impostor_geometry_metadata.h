// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar_pipeline.h"
#include "firedodo_native_grass_pipeline.h"
#include "firedodo_native_impostor_sampling.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
// Native raster provenance, never a shading-normal estimate or a GL image.
// z owns one exact triangle ID in this atlas; 0 means no continuation proof.
inline constexpr DXGI_FORMAT impostorGeometryMetadataFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
inline constexpr std::uint32_t impostorGeometryMetadataMaxTriangle=1u<<24;

inline bool impostorGeometryMetadataTriangleBase(const GrassDraw& draw,std::uint32_t& base)
{
    base=0;
    if(draw.firstIndex%3 || !draw.indexCount || draw.indexCount%3) return false;
    const auto first=std::uint64_t(draw.firstIndex)/3+1;
    const auto last=first+std::uint64_t(draw.indexCount)/3-1;
    if(last>impostorGeometryMetadataMaxTriangle) return false;
    base=static_cast<std::uint32_t>(first); return true;
}

// Renaming the canonical pixel entry leaves its material expressions and
// vertex path intact. Only this private source entry adds raster derivatives
// and the per-draw triangle base held in the otherwise unused alphaData.w.
inline const std::string& nativeImpostorGeometrySimpleShader()
{
    static const std::string source=std::string("#define ps firedodoCanonicalSimplePS\n")+
        legacyGrassShader(false)+R"(
#undef ps
struct GeometryPSOut {
    float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float4 geometry:SV_Target3;
};
GeometryPSOut ps(VSOut input,uint primitive:SV_PrimitiveID) {
    PSOut canonical=firedodoCanonicalSimplePS(input);
    GeometryPSOut output;
    output.diffuse=canonical.diffuse; output.specular=canonical.specular; output.normal=canonical.normal;
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));
    uint base=(uint)alphaData.w; uint triangleId=base+primitive;
    bool valid=all(isfinite(gradient)) && isfinite(input.position.z) &&
        input.position.z>=0 && input.position.z<=1 && base>=1 &&
        triangleId>=base && triangleId<=16777216;
    output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);
    return output;
}
)";
    return source;
}

// Every surviving depth-winning body/rigid/transparent fragment invalidates
// attachment provenance, even if a canonical color mask/blend preserves some
// material channels. clip() remains in the original canonical pixel function.
inline const char* nativeImpostorGeometryAvatarPixelWrapper()
{
    return R"(
#undef ps
struct GeometryAvatarPSOut {
    float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float4 geometry:SV_Target3;
};
GeometryAvatarPSOut ps(VOut input) {
    POut canonical=firedodoCanonicalAvatarPS(input);
    GeometryAvatarPSOut output;
    output.diffuse=canonical.diffuse; output.specular=canonical.specular; output.normal=canonical.normal;
    output.geometry=0; return output;
}
)";
}
inline const std::string& nativeImpostorGeometryAvatarShader()
{
    static const std::string source=std::string("#define ps firedodoCanonicalAvatarPS\n")+
        nativeAvatarShader()+nativeImpostorGeometryAvatarPixelWrapper();
    return source;
}
inline std::string nativeImpostorGeometryAvatarShader(ImpostorSourceSamplingPolicy policy)
{
    if(policy==ImpostorSourceSamplingPolicy::CanonicalReference) return nativeImpostorGeometryAvatarShader();
    return std::string("#define ps firedodoCanonicalAvatarPS\n")+
        impostorSourceSamplingShader(std::string(nativeAvatarShader()),policy)+nativeImpostorGeometryAvatarPixelWrapper();
}

class ImpostorGeometryMetadataTarget
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mResource;
    Com<ID3D12DescriptorHeap> mRtv;
public:
    HRESULT create(ID3D12Device* device,Extent extent)
    {
        if(mResource || mRtv) return E_UNEXPECTED;
        if(!device || !extent.width || !extent.height || extent.width>512 || extent.height>512) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC description={}; description.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        description.Width=extent.width; description.Height=extent.height;
        description.DepthOrArraySize=description.MipLevels=1; description.SampleDesc.Count=1;
        description.Format=impostorGeometryMetadataFormat; description.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=impostorGeometryMetadataFormat;
        Com<ID3D12Resource> resource; Com<ID3D12DescriptorHeap> rtv;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&resource)); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC descriptors={}; descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; descriptors.NumDescriptors=1;
        hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(resource.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        mResource=std::move(resource); mRtv=std::move(rtv); return S_OK;
    }
    ID3D12Resource* resource() const { return mResource.Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv() const { return mRtv?mRtv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}; }
};

// Source-only four-target body PSOs. Canonical MRT0..2 preserve every captured
// mask/blend/raster/depth field; only depth-writing winners replace metadata.
// Its separately compiled canonical VS shares the guarded source raster GS
// with the three-target source path. All ordinary main D32 PSOs stay unchanged.
class ImpostorGeometryAvatarPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Pipeline { AvatarDrawState state; Com<ID3D12PipelineState> value; };
    Com<ID3D12RootSignature> mRoot;
    std::vector<Pipeline> mPipelines;
    Com<ID3DBlob> mPixelShader;
    std::string mPixelShaderSource;
    ImpostorSourceSamplingPolicy mSamplingPolicy=ImpostorSourceSamplingPolicy::CanonicalReference;
    bool mSourceRasterGeometry=false;
public:
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ImpostorSourceSamplingPolicy samplingPolicy() const { return mSamplingPolicy; }
    const std::string& pixelShaderSource() const { return mPixelShaderSource; }
    ID3DBlob* pixelShaderBytecode() const { return mPixelShader.Get(); }
    bool sourceRasterGeometry() const { return mSourceRasterGeometry; }
    ID3D12PipelineState* pipeline(const AvatarDrawState& state) const {
        for(const auto& item:mPipelines) if(sameAvatarPipelineState(item.state,state)) return item.value.Get();
        return nullptr;
    }
    HRESULT create(ID3D12Device* device,const AvatarSnapshot& source,std::string* diagnostic=nullptr,
        ImpostorSourceSamplingPolicy requested=ImpostorSourceSamplingPolicy::Auto,float sourceRasterViewport=0.f,
        DXGI_FORMAT colorFormat=DXGI_FORMAT_UNKNOWN,bool mirroredSource=false)
    {
        if(diagnostic) diagnostic->clear();
        if(mRoot) return E_UNEXPECTED;
        if(!device || !AvatarGraphicsPipeline::validStates(source) || !validImpostorSourceSamplingPolicy(requested)) return E_INVALIDARG;
        TerrainPipelineConfig canonical; canonical.layout=CloudTargetLayout::ViewerHDR; canonical.emissive=false;
        canonical.colorFormat=colorFormat; if(!canonical.valid()) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,geometry,error,serialized;
        const bool sourceRaster=std::all_of(source.states().begin(),source.states().end(),
            [](const AvatarDrawState& state) { return state.scope==AvatarDrawScope::ImpostorGeneration; });
        std::uint32_t sourceWidth=0,sourceHeight=0;
        const bool mirrorViewportSnap=sourceRasterViewport>0.f &&
            decodeImpostorAvatarRasterViewport(sourceRasterViewport,sourceWidth,sourceHeight);
        if(mirroredSource && (!sourceRaster || (sourceRasterViewport!=0.f && !mirrorViewportSnap))) return E_INVALIDARG;
        const auto effective=selectImpostorSourceSamplingPolicy(requested,sourceRaster,sourceRasterViewport,mirroredSource);
        const auto shader=nativeImpostorGeometryAvatarShader(effective);
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostic && error)
                diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        // Compile exactly the canonical vertex source independently of the
        // metadata pixel wrapper and the separately compiled geometry stage.
        const auto* canonicalVertex=nativeAvatarShader();
        HRESULT hr=D3DCompile(canonicalVertex,std::strlen(canonicalVertex),"native-system-avatar",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        {
            struct PixelCache {
                struct Entry { ImpostorSourceSamplingPolicy policy=ImpostorSourceSamplingPolicy::CanonicalReference;
                    std::string source; Com<ID3DBlob> shader; };
                std::mutex mutex; std::array<Entry,2> entries;
            };
            static PixelCache cache;
            std::lock_guard<std::mutex> lock(cache.mutex);
            const auto slot=effective==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1?1u:0u;
            auto& entry=cache.entries[slot];
            if(entry.shader && entry.policy==effective && entry.source==shader) pixel=entry.shader;
            else {
                error.Reset(); hr=D3DCompile(shader.data(),shader.size(),"native-impostor-geometry-avatar",nullptr,nullptr,
                    "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
                entry.policy=effective; entry.source=shader; entry.shader=pixel;
            }
        }
        if(sourceRaster) {
            struct GeometryCache { std::mutex mutex; std::string source; Com<ID3DBlob> shader; };
            static GeometryCache cache;
            const auto geometrySource=mirroredSource?nativeImpostorMirroredAvatarRasterGeometryShader(false,mirrorViewportSnap):
                nativeImpostorAvatarRasterGeometryShader();
            std::lock_guard<std::mutex> lock(cache.mutex);
            if(cache.shader && cache.source==geometrySource) geometry=cache.shader;
            else {
                error.Reset(); hr=D3DCompile(geometrySource.data(),geometrySource.size(),"native-impostor-avatar-raster",
                    nullptr,nullptr,"gs","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometry,&error);
                if(FAILED(hr)) return report(hr);
                cache.source=geometrySource; cache.shader=geometry;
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
        const D3D12_ROOT_SIGNATURE_DESC root={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,weight)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,clothing)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& captured:source.states()) {
            if(pipeline(captured)) continue;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=mRoot.Get();
            state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            if(geometry) state.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            state.InputLayout={input,5}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
            state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:
                captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            state.RasterizerState.FrontCounterClockwise=(captured.frontFace==0x0901)!=mirroredSource?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;
            for(unsigned plane=0;plane<3;++plane) {
                const auto& original=captured.blends[plane]; auto& blend=state.BlendState.RenderTarget[plane];
                blend.BlendEnable=original.enabled;
                blend.SrcBlend=AvatarGraphicsPipeline::blendFactor(original.sourceRgb,false);
                blend.DestBlend=AvatarGraphicsPipeline::blendFactor(original.destinationRgb,false);
                blend.SrcBlendAlpha=AvatarGraphicsPipeline::blendFactor(original.sourceAlpha,true);
                blend.DestBlendAlpha=AvatarGraphicsPipeline::blendFactor(original.destinationAlpha,true);
                blend.BlendOp=AvatarGraphicsPipeline::blendEquation(original.equationRgb);
                blend.BlendOpAlpha=AvatarGraphicsPipeline::blendEquation(original.equationAlpha);
                if(blend.BlendOp==D3D12_BLEND_OP_MIN || blend.BlendOp==D3D12_BLEND_OP_MAX)
                    blend.SrcBlend=blend.DestBlend=D3D12_BLEND_ONE;
                if(blend.BlendOpAlpha==D3D12_BLEND_OP_MIN || blend.BlendOpAlpha==D3D12_BLEND_OP_MAX)
                    blend.SrcBlendAlpha=blend.DestBlendAlpha=D3D12_BLEND_ONE;
                blend.RenderTargetWriteMask=captured.colorWriteMasks[plane]; state.RTVFormats[plane]=canonical.format(plane);
            }
            auto& metadata=state.BlendState.RenderTarget[3]; metadata.BlendEnable=FALSE;
            metadata.SrcBlend=metadata.SrcBlendAlpha=D3D12_BLEND_ONE;
            metadata.DestBlend=metadata.DestBlendAlpha=D3D12_BLEND_ZERO;
            metadata.BlendOp=metadata.BlendOpAlpha=D3D12_BLEND_OP_ADD;
            metadata.RenderTargetWriteMask=captured.depthTest && captured.depthWrite?D3D12_COLOR_WRITE_ENABLE_ALL:0;
            state.RTVFormats[3]=impostorGeometryMetadataFormat; state.NumRenderTargets=4;
            state.DepthStencilState.DepthEnable=captured.depthTest;
            state.DepthStencilState.DepthWriteMask=captured.depthTest && captured.depthWrite?
                D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            state.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(captured.depthFunction-0x0200+1);
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            Pipeline candidate; candidate.state=captured;
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&candidate.value)); if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(candidate));
        }
        mPixelShader=pixel; mPixelShaderSource=shader; mSamplingPolicy=effective; mSourceRasterGeometry=sourceRaster;
        return S_OK;
    }
};
}
