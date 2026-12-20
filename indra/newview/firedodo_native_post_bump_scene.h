// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <utility>
#include "firedodo_native_post_bump.h"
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
// Native transcription of Linden Research objects/bumpV/F, LGPL 2.1.
// Both texture coordinates use the actual texture_matrix0. The fragment output
// is the unlit scalar emboss result in all four channels, before source blending.
inline const char* nativePostBumpShader()
{
    return R"(
cbuffer PostBumpConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    float4 textureRow0; float4 textureRow1; float4 drawData;
    uint4 textureSwizzle0; uint4 textureSwizzle1; float4 polygonOffset;
};
Texture2D<float4> texture0:register(t0); Texture2D<float4> texture1:register(t1);
StructuredBuffer<float4> skinRows:register(t2);
SamplerState sampler0:register(s0); SamplerState sampler1:register(s1);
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
struct VIn { float3 position:POSITION; float2 uv0:TEXCOORD0;
    float2 uv1:TEXCOORD1; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; };
VOut vs(VIn input) {
    VOut output; float4 p=float4(input.position,1);
    if(drawData.x>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        float4 eye=mul(eyeTransform,p); output.position=mul(modelViewProjection,eye);
    }
    else output.position=mul(modelViewProjection,p);
    float4 uv0=float4(input.uv0,0,1),uv1=float4(input.uv1,0,1);
    output.uv0=float2(dot(textureRow0,uv0),dot(textureRow1,uv0));
    output.uv1=float2(dot(textureRow0,uv1),dot(textureRow1,uv1));
    return output;
}
float swizzleValue(float4 value,uint selector) {
    if(selector==4) return 0; if(selector==5) return 1; return value[selector];
}
struct POut { float4 color:SV_Target; float depth:SV_Depth; };
POut ps(VOut input) {
    POut output;
    float a0=swizzleValue(texture0.Sample(sampler0,input.uv0),textureSwizzle0.w);
    float a1=swizzleValue(texture1.Sample(sampler1,input.uv1),textureSwizzle1.w);
    float bump=max(a0+(1-a1)-.5,0); output.color=float4(bump,bump,bump,bump);
    // GL has a measured constant D24 offset unit. D3D D32 hardware bias uses
    // an exponent-dependent unit and therefore remains disabled in the PSO.
    float z=input.position.z,slope=max(abs(ddx(z)),abs(ddy(z)));
    output.depth=polygonOffset.z>.5 ? saturate(z+polygonOffset.x*slope+polygonOffset.y) : z;
    return output;
}
)";
}

// The authoritative caller owns submission and retirement. This owner retains
// every upload, PSO, descriptor, command list and shared target until that fence.
class PostBumpSceneRecorder final:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mSrv,mSamplers,mRtv,mDsv;
    Com<ID3D12Resource> mVertices,mIndices,mConstants,mSkin,mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<PostBumpDraw> mDraws;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::uint8_t> mRecordedDraws;
    struct Pipeline { PostBumpDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity;
    Extent mExtent;
    UINT mSrvStep=0,mSamplerStep=0;
    std::size_t mRigged=0,mPolygonOffset=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false,mUploaded=false;
    static constexpr unsigned constantWords=56,constantStride=256;
    static_assert(constantWords*sizeof(float)<=constantStride && constantStride%256==0,
        "POST_BUMP constants require aligned CBVs");
    static_assert(PostBumpSnapshot::maxSamplers<=D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
        "POST_BUMP preserves the bounded shared sampler budget");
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
    static bool samePipeline(const PostBumpDrawState& a,const PostBumpDrawState& b) {
        // Calibrated bias and texture swizzles are immutable per-draw constants.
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
        const std::string source=nativePostBumpShader();
        std::lock_guard<std::mutex> lock(cache.mutex);
        if(cache.vertex && cache.pixel && cache.source==source) {
            vertex=cache.vertex; pixel=cache.pixel; error.Reset(); return S_OK;
        }
        Com<ID3DBlob> compiledVertex,compiledPixel;
        HRESULT hr=D3DCompile(source.data(),source.size(),"native-post-bump",nullptr,nullptr,
            "vs","vs_5_0",flags1,flags2,&compiledVertex,&error); if(FAILED(hr)) return hr;
        error.Reset(); hr=D3DCompile(source.data(),source.size(),"native-post-bump",nullptr,nullptr,
            "ps","ps_5_0",flags1,flags2,&compiledPixel,&error); if(FAILED(hr)) return hr;
        cache.source=source; cache.vertex=compiledVertex; cache.pixel=compiledPixel;
        vertex=std::move(compiledVertex); pixel=std::move(compiledPixel); return S_OK;
    }
public:
    PostBumpSceneRecorder()=default;
    PostBumpSceneRecorder(const PostBumpSceneRecorder&)=delete;
    PostBumpSceneRecorder& operator=(const PostBumpSceneRecorder&)=delete;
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
    std::size_t fullbrightCount() const override { return 0; }
    std::size_t riggedCount() const { return mCreated?mRigged:0; }
    std::size_t polygonOffsetDrawCount() const { return mCreated?mPolygonOffset:0; }
    ID3D12Resource* materialResourceAt(std::size_t index) const {
        return mCreated && index<mTextures.size()?mTextures[index].texture.Get():nullptr;
    }
    HRESULT create(ID3D12Device* device,const PostBumpSnapshot& snapshot,
        const GrassFrameView& view,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !snapshot.ready() || !view.valid(snapshot.draws().size())) return E_INVALIDARG;
        for(const auto& state:snapshot.states()) if(!state.valid()) return E_INVALIDARG;
        try {
            std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
            std::vector<UINT64> skinOffsets(snapshot.draws().size(),0);
            std::vector<PostBumpDrawState> pipelineStates;
            for(const auto& state:snapshot.states()) {
                if(std::any_of(pipelineStates.begin(),pipelineStates.end(),[&](const auto& prior) {
                    return samePipeline(state,prior);
                })) continue;
                if(pipelineStates.size()>=64) {
                    if(diagnostics) *diagnostics="post-bump-pipeline-state-limit";
                    return E_INVALIDARG;
                }
                pipelineStates.push_back(state);
            }
            std::size_t rigged=0,polygonOffset=0;
            for(std::size_t at=0;at<snapshot.draws().size();++at) {
                const auto& draw=snapshot.draws()[at]; const auto& palette=view.matrices[at].skin.joints;
                if(draw.skinned!=!palette.empty()) {
                    if(diagnostics) *diagnostics="post-bump-skin-palette-draw-mismatch";
                    return E_INVALIDARG;
                }
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                    if(draw.skinned && !validSkinWeights(snapshot.vertices()[vertex].weights,palette.size())) {
                        if(diagnostics) *diagnostics="post-bump-skin-weight-palette-reference";
                        return E_INVALIDARG;
                    }
                if(draw.skinned) {
                    skinOffsets[at]=joints.size()*sizeof(joints[0]);
                    joints.insert(joints.end(),palette.begin(),palette.end()); ++rigged;
                }
                polygonOffset+=snapshot.states()[at].polygonOffsetFill;
            }
            mAttempted=true;
            Com<ID3DBlob> vertex,pixel,error,serialized;
            const auto report=[&](HRESULT hr) {
                if(FAILED(hr) && diagnostics && error)
                    diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
                return hr;
            };
            HRESULT hr=shaderBytecode(vertex,pixel,error); if(FAILED(hr)) return report(hr);
            D3D12_DESCRIPTOR_RANGE ranges[4]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,1,0,0}};
            D3D12_ROOT_PARAMETER roots[6]={};
            roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
            for(unsigned at=0;at<4;++at) {
                roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                roots[at+1].DescriptorTable={1,&ranges[at]};
                roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            }
            roots[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
            roots[5].Descriptor={2,0}; roots[5].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
            D3D12_ROOT_SIGNATURE_DESC root={6,roots,0,nullptr,
                D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) return report(hr);
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
            const D3D12_INPUT_ELEMENT_DESC input[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(PostBumpVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(PostBumpVertex,uv0)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(PostBumpVertex,uv1)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
                {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(PostBumpVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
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
                    // DepthBias and SlopeScaledDepthBias stay zero on D32.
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
            const UINT64 vertexBytes=snapshot.vertices().size()*sizeof(PostBumpVertex);
            const UINT64 indexBytes=snapshot.indices().size()*sizeof(std::uint32_t);
            hr=uploadBuffer(device,vertexBytes,snapshot.vertices().data(),mVertices); if(FAILED(hr)) return hr;
            hr=uploadBuffer(device,indexBytes,snapshot.indices().data(),mIndices); if(FAILED(hr)) return hr;
            mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(PostBumpVertex)};
            mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
            hr=uploadBuffer(device,joints.size()*sizeof(joints[0]),joints.data(),mSkin); if(FAILED(hr)) return hr;
            mTextures.resize(snapshot.textures().size());
            for(std::size_t at=0;at<mTextures.size();++at) {
                hr=mTextures[at].create(device,snapshot.textures()[at]); if(FAILED(hr)) return hr;
                // Ordinary filtering ignores this field; D3D12 still requires
                // a valid enum when the sampler descriptor is constructed.
                mTextures[at].sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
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
                device->CreateSampler(&mTextures[image].sampler,sampler); sampler.ptr+=mSamplerStep;
            }
            std::vector<std::uint8_t> constants(snapshot.draws().size()*constantStride,0);
            for(std::size_t at=0;at<snapshot.draws().size();++at) {
                const auto& matrices=view.matrices[at]; const auto& draw=snapshot.draws()[at];
                const auto& state=snapshot.states()[at]; std::array<float,constantWords> data{};
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
                std::copy_n(draw.textureMatrix.begin(),8,data.begin()+32);
                data[40]=draw.skinned?1.f:0.f;
                std::array<std::uint32_t,8> swizzles{};
                for(unsigned role=0;role<2;++role) for(unsigned lane=0;lane<4;++lane) {
                    const auto value=state.textureSwizzles[role][lane];
                    swizzles[role*4+lane]=value==0?4:value==1?5:value-6403;
                }
                std::memcpy(data.data()+44,swizzles.data(),sizeof(swizzles));
                data[52]=state.polygonOffsetFactor;
                data[53]=state.polygonOffsetFill?
                    static_cast<float>(state.polygonOffsetUnits)*state.polygonOffsetDepthUnit:0.f;
                data[54]=state.polygonOffsetFill?1.f:0.f;
                std::memcpy(constants.data()+at*constantStride,data.data(),sizeof(data));
            }
            hr=uploadBuffer(device,constants.size(),constants.data(),mConstants); if(FAILED(hr)) return hr;
            heap={}; heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
            hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
            mDraws=snapshot.draws(); mSkinOffsets=std::move(skinOffsets); mRecordedDraws.assign(mDraws.size(),0);
            mRigged=rigged; mPolygonOffset=polygonOffset; mIdentity=snapshot.identity(); mExtent={view.width,view.height};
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
            for(unsigned role=0;role<2;++role) {
                auto image=mSrv->GetGPUDescriptorHandleForHeapStart(); image.ptr+=UINT64(draw.textureIndices[role])*mSrvStep;
                auto sampler=mSamplers->GetGPUDescriptorHandleForHeapStart(); sampler.ptr+=UINT64(draw.samplerIndices[role])*mSamplerStep;
                list->SetGraphicsRootDescriptorTable(1+role,image); list->SetGraphicsRootDescriptorTable(3+role,sampler);
            }
            list->SetGraphicsRootShaderResourceView(5,mSkin->GetGPUVirtualAddress()+mSkinOffsets[at]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return S_OK;
    }
};
}
