// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <utility>
#include "firedodo_native_fullbright.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_sky_upload.h"
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Native transcription of Linden Research deferred/fullbrightV/F, LGPL 2.1.
// This is the ordinary main-view base and raw-alpha mask path. Atmosphere is
// applied by the later scene pass; IS_ALPHA, HUD and mirror variants are excluded.
inline const char* nativeFullbrightShader()
{
    return R"(
cbuffer FullbrightConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    float4 textureRow0; float4 textureRow1; float4 drawData; uint4 textureSwizzle;
};
Texture2D<float4> diffuseMap:register(t0); StructuredBuffer<float4> skinRows:register(t1);
SamplerState diffuseSampler:register(s0);
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint lane=0;lane<4;++lane) {
        if(weights[lane]==0) continue;
        uint base=joints[lane]*3;
        row0+=skinRows[base]*weights[lane]; row1+=skinRows[base+1]*weights[lane];
        row2+=skinRows[base+2]*weights[lane];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
struct VIn { float3 position:POSITION; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float2 uv:TEXCOORD0; float4 color:COLOR0; };
VOut vs(VIn input) {
    VOut output; float4 p=float4(input.position,1);
    if(drawData.x>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        float4 eye=mul(eyeTransform,p); output.position=mul(modelViewProjection,eye);
    } else output.position=mul(modelViewProjection,p);
    float4 uv=float4(input.uv,0,1);
    output.uv=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    output.color=input.color; return output;
}
float swizzleValue(float4 value,uint selector) {
    if(selector==4) return 0; if(selector==5) return 1; return value[selector];
}
float3 srgbToLinear(float3 value) {
    float3 low=value/12.92,high=pow(max(0,(value+.055)/1.055),2.4);
    return float3(value.x<=.04045?low.x:high.x,value.y<=.04045?low.y:high.y,
        value.z<=.04045?low.z:high.z);
}
float4 ps(VOut input):SV_Target {
    float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    float4 color=float4(swizzleValue(tap,textureSwizzle.x),swizzleValue(tap,textureSwizzle.y),
        swizzleValue(tap,textureSwizzle.z),swizzleValue(tap,textureSwizzle.w));
    // Source HAS_ALPHA_MASK compares raw sampled alpha, strictly less-than,
    // before vertex tint. clip(x) discards x<0 and preserves equality.
    if(drawData.y>.5) clip(color.a-drawData.z);
    float finalAlpha=color.a*input.color.a;
    color.rgb=srgbToLinear(color.rgb*input.color.rgb); color.a=finalAlpha;
    return max(color,0);
}
)";
}

// The authoritative caller owns submission and retirement. This owner retains
// every upload, PSO, descriptor, command list and shared target until that fence.
class FullbrightSceneRecorder final:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mSrv,mSamplers,mRtv,mDsv;
    Com<ID3D12Resource> mVertices,mIndices,mConstants,mSkin,mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<FullbrightDraw> mDraws;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::uint8_t> mRecordedDraws;
    struct Pipeline { FullbrightDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity;
    Extent mExtent;
    UINT mSrvStep=0,mSamplerStep=0;
    std::size_t mRigged=0,mMask=0,mRiggedMask=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false,mUploaded=false;
    static constexpr unsigned constantWords=48,constantStride=256;
    static_assert(constantWords*sizeof(float)<=constantStride && constantStride%256==0,
        "Fullbright constants require aligned CBVs");
    static_assert(FullbrightSnapshot::maxSamplers<=D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
        "Fullbright preserves the bounded shared sampler budget");
    static D3D12_BLEND blendFactor(std::uint32_t value,bool alpha) {
        switch(value) {
        case 0:return D3D12_BLEND_ZERO; case 1:return D3D12_BLEND_ONE;
        case 0x0300:return alpha?D3D12_BLEND_SRC_ALPHA:D3D12_BLEND_SRC_COLOR;
        case 0x0301:return alpha?D3D12_BLEND_INV_SRC_ALPHA:D3D12_BLEND_INV_SRC_COLOR;
        case 0x0302:return D3D12_BLEND_SRC_ALPHA; case 0x0303:return D3D12_BLEND_INV_SRC_ALPHA;
        case 0x0304:return D3D12_BLEND_DEST_ALPHA; case 0x0305:return D3D12_BLEND_INV_DEST_ALPHA;
        case 0x0306:return alpha?D3D12_BLEND_DEST_ALPHA:D3D12_BLEND_DEST_COLOR;
        case 0x0307:return alpha?D3D12_BLEND_INV_DEST_ALPHA:D3D12_BLEND_INV_DEST_COLOR;
        case 0x0308:return alpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA_SAT;
        default:return D3D12_BLEND_ZERO;
        }
    }
    static D3D12_BLEND_OP blendEquation(std::uint32_t value) {
        switch(value) {
        case 0x8007:return D3D12_BLEND_OP_MIN; case 0x8008:return D3D12_BLEND_OP_MAX;
        case 0x800A:return D3D12_BLEND_OP_SUBTRACT; case 0x800B:return D3D12_BLEND_OP_REV_SUBTRACT;
        default:return D3D12_BLEND_OP_ADD;
        }
    }
    static bool samePipeline(const FullbrightDrawState& a,const FullbrightDrawState& b) {
        // Mask cutoff/mode and texture swizzles are immutable per-draw constants.
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
            a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace &&
            a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource &&
            a.blendDestination==b.blendDestination && a.alphaBlendSource==b.alphaBlendSource &&
            a.alphaBlendDestination==b.alphaBlendDestination && a.blendEquationRgb==b.blendEquationRgb &&
            a.blendEquationAlpha==b.blendEquationAlpha && a.colorWriteMask==b.colorWriteMask;
    }
    bool sameDevice(ID3D12DeviceChild* child) const {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return child && SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
    bool inputAliases(ID3D12Resource* resource) const {
        if(!resource) return false;
        if(resource==mVertices.Get() || resource==mIndices.Get() ||
            resource==mConstants.Get() || resource==mSkin.Get()) return true;
        for(const auto& texture:mTextures)
            if(resource==texture.texture.Get() || resource==texture.staging.Get()) return true;
        return false;
    }
    static HRESULT uploadBuffer(ID3D12Device* device,UINT64 bytes,const void* source,
        Com<ID3D12Resource>& result) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes; desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        hr=result->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,source,static_cast<std::size_t>(bytes)); result->Unmap(0,nullptr); return S_OK;
    }
    static HRESULT shaderBytecode(Com<ID3DBlob>& vertex,Com<ID3DBlob>& pixel,Com<ID3DBlob>& error) {
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        struct Cache { std::mutex mutex; std::string source; Com<ID3DBlob> vertex,pixel; };
        static Cache cache;
        const std::string source=nativeFullbrightShader();
        std::lock_guard<std::mutex> lock(cache.mutex);
        if(cache.vertex && cache.pixel && cache.source==source) {
            vertex=cache.vertex; pixel=cache.pixel; error.Reset(); return S_OK;
        }
        Com<ID3DBlob> compiledVertex,compiledPixel;
        HRESULT hr=D3DCompile(source.data(),source.size(),"native-fullbright",nullptr,nullptr,
            "vs","vs_5_0",flags1,flags2,&compiledVertex,&error); if(FAILED(hr)) return hr;
        error.Reset(); hr=D3DCompile(source.data(),source.size(),"native-fullbright",nullptr,nullptr,
            "ps","ps_5_0",flags1,flags2,&compiledPixel,&error); if(FAILED(hr)) return hr;
        cache.source=source; cache.vertex=compiledVertex; cache.pixel=compiledPixel;
        vertex=std::move(compiledVertex); pixel=std::move(compiledPixel); return S_OK;
    }
public:
    FullbrightSceneRecorder()=default;
    FullbrightSceneRecorder(const FullbrightSceneRecorder&)=delete;
    FullbrightSceneRecorder& operator=(const FullbrightSceneRecorder&)=delete;
    bool ready() const override { return mCreated; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override {
        Com<IUnknown> identity;
        return mCreated && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    Id frame() const override { return mCreated?mIdentity.frame:0; }
    Extent extent() const override { return mCreated?mExtent:Extent{}; }
    std::size_t drawCount() const override { return mCreated?mDraws.size():0; }
    std::size_t fullbrightCount() const override { return drawCount(); }
    std::size_t riggedCount() const { return mCreated?mRigged:0; }
    std::size_t maskCount() const { return mCreated?mMask:0; }
    std::size_t riggedMaskCount() const { return mCreated?mRiggedMask:0; }
    ID3D12Resource* materialResourceAt(std::size_t index) const {
        return mCreated && index<mTextures.size()?mTextures[index].texture.Get():nullptr;
    }
    HRESULT create(ID3D12Device* device,const FullbrightSnapshot& snapshot,
        const GrassFrameView& view,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !snapshot.ready() || !view.valid(snapshot.draws().size())) return E_INVALIDARG;
        for(const auto& state:snapshot.states()) if(!state.valid()) return E_INVALIDARG;
        try {
            std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
            std::vector<UINT64> skinOffsets(snapshot.draws().size(),0);
            std::vector<FullbrightDrawState> pipelineStates;
            for(const auto& state:snapshot.states()) {
                if(std::any_of(pipelineStates.begin(),pipelineStates.end(),[&](const auto& prior) {
                    return samePipeline(state,prior);
                })) continue;
                if(pipelineStates.size()>=64) {
                    if(diagnostics) *diagnostics="fullbright-pipeline-state-limit";
                    return E_INVALIDARG;
                }
                pipelineStates.push_back(state);
            }
            std::size_t rigged=0,masked=0,riggedMasked=0;
            for(std::size_t at=0;at<snapshot.draws().size();++at) {
                const auto& draw=snapshot.draws()[at]; const auto& palette=view.matrices[at].skin.joints;
                if(draw.skinned!=!palette.empty()) {
                    if(diagnostics) *diagnostics="fullbright-skin-palette-draw-mismatch";
                    return E_INVALIDARG;
                }
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                    if(draw.skinned && !validSkinWeights(snapshot.vertices()[vertex].weights,palette.size())) {
                        if(diagnostics) *diagnostics="fullbright-skin-weight-palette-reference";
                        return E_INVALIDARG;
                    }
                if(draw.skinned) {
                    skinOffsets[at]=joints.size()*sizeof(joints[0]);
                    joints.insert(joints.end(),palette.begin(),palette.end()); ++rigged;
                }
                masked+=snapshot.states()[at].alphaMask;
                riggedMasked+=snapshot.states()[at].alphaMask && draw.skinned;
            }
            mAttempted=true;
            Com<ID3DBlob> vertex,pixel,error,serialized;
            const auto report=[&](HRESULT hr) {
                if(FAILED(hr) && diagnostics && error)
                    diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
                return hr;
            };
            HRESULT hr=shaderBytecode(vertex,pixel,error); if(FAILED(hr)) return report(hr);
            D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
            D3D12_ROOT_PARAMETER roots[4]={};
            roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
            for(unsigned at=0;at<2;++at) {
                roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                roots[at+1].DescriptorTable={1,&ranges[at]};
                roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            }
            roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
            roots[3].Descriptor={1,0}; roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
            D3D12_ROOT_SIGNATURE_DESC root={4,roots,0,nullptr,
                D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) return report(hr);
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
            const D3D12_INPUT_ELEMENT_DESC input[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(FullbrightVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(FullbrightVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
            for(const auto& state:snapshot.states()) {
                unsigned at=0;
                for(;at<mPipelines.size();++at) if(samePipeline(state,mPipelines[at].state)) break;
                if(at==mPipelines.size()) {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
                    desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
                    desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                    desc.InputLayout={input,4}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
                    desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                        state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                    desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
                    // Ordinary base has no source polygon offset.
                    auto& blend=desc.BlendState.RenderTarget[0]; blend.BlendEnable=state.blendEnabled;
                    blend.SrcBlend=blendFactor(state.blendSource,false); blend.DestBlend=blendFactor(state.blendDestination,false);
                    blend.BlendOp=blendEquation(state.blendEquationRgb); blend.SrcBlendAlpha=blendFactor(state.alphaBlendSource,true);
                    blend.DestBlendAlpha=blendFactor(state.alphaBlendDestination,true); blend.BlendOpAlpha=blendEquation(state.blendEquationAlpha);
                    blend.RenderTargetWriteMask=state.colorWriteMask;
                    desc.DepthStencilState.DepthEnable=state.depthTest;
                    desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                    desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                    desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
                    desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                    Pipeline pipeline; pipeline.state=state;
                    hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                    mPipelines.push_back(std::move(pipeline));
                }
                mDrawPipelines.push_back(at);
            }
            const UINT64 vertexBytes=snapshot.vertices().size()*sizeof(FullbrightVertex);
            const UINT64 indexBytes=snapshot.indices().size()*sizeof(std::uint32_t);
            hr=uploadBuffer(device,vertexBytes,snapshot.vertices().data(),mVertices); if(FAILED(hr)) return hr;
            hr=uploadBuffer(device,indexBytes,snapshot.indices().data(),mIndices); if(FAILED(hr)) return hr;
            mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(FullbrightVertex)};
            mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
            hr=uploadBuffer(device,joints.size()*sizeof(joints[0]),joints.data(),mSkin); if(FAILED(hr)) return hr;
            mTextures.resize(snapshot.textures().size());
            for(std::size_t at=0;at<mTextures.size();++at) {
                hr=mTextures[at].create(device,snapshot.textures()[at]); if(FAILED(hr)) return hr;
            }
            D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heap.NumDescriptors=static_cast<UINT>(mTextures.size()); heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
            heap.NumDescriptors=static_cast<UINT>(snapshot.samplerTextureIndices().size());
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSamplers)); if(FAILED(hr)) return hr;
            mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            mSamplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();
            for(const auto& texture:mTextures) {
                device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv); srv.ptr+=mSrvStep;
            }
            auto sampler=mSamplers->GetCPUDescriptorHandleForHeapStart();
            for(auto image:snapshot.samplerTextureIndices()) {
                auto nativeSampler=mTextures[image].sampler;
                // Noncomparison filters ignore this field. Normalize it
                // without altering sampling or suppressing debug warnings.
                if(D3D12_DECODE_FILTER_REDUCTION(nativeSampler.Filter)!=D3D12_FILTER_REDUCTION_TYPE_COMPARISON)
                    nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
                device->CreateSampler(&nativeSampler,sampler); sampler.ptr+=mSamplerStep;
            }
            std::vector<std::uint8_t> constants(snapshot.draws().size()*constantStride,0);
            for(std::size_t at=0;at<snapshot.draws().size();++at) {
                const auto& matrices=view.matrices[at]; const auto& draw=snapshot.draws()[at];
                const auto& state=snapshot.states()[at]; std::array<float,constantWords> data{};
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
                std::copy_n(draw.textureMatrix.begin(),8,data.begin()+32);
                data[40]=draw.skinned?1.f:0.f; data[41]=state.alphaMask?1.f:0.f;
                data[42]=state.minimumAlpha;
                std::array<std::uint32_t,4> swizzle{};
                for(unsigned lane=0;lane<4;++lane) {
                    const auto value=state.textureSwizzle[lane];
                    swizzle[lane]=value==0?4:value==1?5:value-6403;
                }
                std::memcpy(data.data()+44,swizzle.data(),sizeof(swizzle));
                std::memcpy(constants.data()+at*constantStride,data.data(),sizeof(data));
            }
            hr=uploadBuffer(device,constants.size(),constants.data(),mConstants); if(FAILED(hr)) return hr;
            heap={}; heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
            mDraws=snapshot.draws(); mSkinOffsets=std::move(skinOffsets); mRecordedDraws.assign(mDraws.size(),0);
            mRigged=rigged; mMask=masked; mRiggedMask=riggedMasked;
            mIdentity=snapshot.identity(); mExtent={view.width,view.height};
            mCreated=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    HRESULT validateRecordTargets(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,std::uint32_t width,std::uint32_t height) const
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            width!=mExtent.width || height!=mExtent.height || !sameDevice(list) || !sameDevice(color) ||
            !sameDevice(depth) || inputAliases(color) || inputAliases(depth)) return E_INVALIDARG;
        const auto sameExtent=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width && desc.Height==height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1 && desc.SampleDesc.Quality==0;
        };
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        if(!sameExtent(colorDesc) || !sameExtent(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        if(mRecorded && (list!=mList.Get() || color!=mColor.Get() || depth!=mDepth.Get())) return E_INVALIDARG;
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override {
        if(!mCreated || mRecorded) return E_UNEXPECTED;
        return recordRange(list,color,depth,width,height,0,mDraws.size());
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(!count || first>mRecordedDraws.size() || count>mRecordedDraws.size()-first) return E_INVALIDARG;
        for(std::size_t at=first;at<first+count;++at) if(mRecordedDraws[at]) return E_UNEXPECTED;
        const HRESULT targetCheck=validateRecordTargets(list,color,depth,width,height);
        if(FAILED(targetCheck)) return targetCheck;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        if(!mRecorded) {
            Com<ID3D12Device> device;
            HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            device->CreateRenderTargetView(color,nullptr,rtv);
            D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; device->CreateDepthStencilView(depth,&view,dsv);
            mList=list; mColor=color; mDepth=depth;
        }
        mRecorded=true;
        if(!mUploaded) {
            for(const auto& texture:mTextures) if(!texture.record(list)) { mPoisoned=true; return E_UNEXPECTED; }
            mUploaded=true;
        }
        std::fill(mRecordedDraws.begin()+first,mRecordedDraws.begin()+first+count,std::uint8_t{1});
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get(),mSamplers.Get()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootSignature(mRoot.Get());
        for(std::size_t at=first;at<first+count;++at) {
            const auto& draw=mDraws[at]; list->SetPipelineState(mPipelines[mDrawPipelines[at]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+at*constantStride);
            auto image=mSrv->GetGPUDescriptorHandleForHeapStart(); image.ptr+=UINT64(draw.textureIndex)*mSrvStep;
            auto sampler=mSamplers->GetGPUDescriptorHandleForHeapStart(); sampler.ptr+=UINT64(draw.samplerIndex)*mSamplerStep;
            list->SetGraphicsRootDescriptorTable(1,image); list->SetGraphicsRootDescriptorTable(2,sampler);
            list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[at]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return S_OK;
    }
};
}
