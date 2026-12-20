// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native translation of Linden Research's LGPL 2.1 emissiveV/F and
// pbrglowV/F sources, with their current textureUtilV UV convention.
#pragma once

#include "firedodo_native_glow.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_sky_upload.h"

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <string>

namespace firedodo_native
{
inline const char* nativeGlowShader()
{
    return R"(
cbuffer GlowConstants:register(b0) {
    row_major float4x4 clipTransform; row_major float4x4 modelView;
    float4 textureRow0; float4 textureRow1;
    float4 baseTransform0; float4 baseTransform1;
    float4 emissiveTransform0; float4 emissiveTransform1;
    float4 glowData; float4 emissiveFactor;
    uint4 baseSwizzle; uint4 emissiveSwizzle;
    float4 polygonOffset;
};
Texture2D<float4> baseMap:register(t0);
Texture2D<float4> emissiveMap:register(t1);
SamplerState baseSampler:register(s0); SamplerState emissiveSampler:register(s1);
StructuredBuffer<float4> skinRows:register(t2);
struct VIn { float3 position:POSITION; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float2 baseUv:TEXCOORD0;
    float2 emissiveUv:TEXCOORD1; float glow:COLOR0; };
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,glowData.w-1);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(weights[influence]==0) continue;
        uint base=joints[influence]*3;
        row0+=skinRows[base]*weights[influence];
        row1+=skinRows[base+1]*weights[influence];
        row2+=skinRows[base+2]*weights[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
float2 materialUv(float2 animated,float4 first,float4 second) {
    float2 uv=float2(animated.x,1-animated.y)*first.xy;
    float c=cos(first.z),s=sin(first.z);
    uv=float2(c*uv.x+s*uv.y,-s*uv.x+c*uv.y)+second.xy;
    return float2(uv.x,1-uv.y);
}
VOut vs(VIn input) {
    VOut output; float4 position=float4(input.position,1);
    if(glowData.z>.5) position=mul(mul(modelView,objectSkin(input.weights)),position);
    output.position=mul(clipTransform,position);
    float4 uv=float4(input.uv,0,1);
    float2 animated=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    output.baseUv=glowData.x>.5?materialUv(animated,baseTransform0,baseTransform1):animated;
    output.emissiveUv=materialUv(animated,emissiveTransform0,emissiveTransform1);
    output.glow=input.color.a; return output;
}
float selected(float4 value,uint selector) { return selector<4?value[selector]:selector==4?0:1; }
float4 swizzled(float4 value,uint4 selectors) {
    return float4(selected(value,selectors.x),selected(value,selectors.y),
        selected(value,selectors.z),selected(value,selectors.w));
}
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+.055)/1.055),2.4),step(.04045,value));
}
struct POut { float4 color:SV_Target; float depth:SV_Depth; };
POut ps(VOut input) {
    float4 base=swizzled(baseMap.Sample(baseSampler,input.baseUv),baseSwizzle);
    float energy=max(base.a*input.glow,0);
    if(glowData.x>.5) {
        clip(base.a-glowData.y);
        float3 emissive=swizzled(emissiveMap.Sample(emissiveSampler,input.emissiveUv),emissiveSwizzle).rgb;
        emissive=emissiveFactor.rgb*srgbToLinear(emissive);
        energy=max(max(emissive.r,emissive.g),emissive.b)*input.glow;
    }
    POut output; output.color=float4(0,0,0,energy);
    // The viewer uses fixed D24 depth. D32 rasterizer DepthBias instead
    // scales its constant with the primitive exponent and cannot represent
    // that fixed unit. Preserve the captured window-depth offset explicitly.
    float z=input.position.z;
    float slope=max(abs(ddx(z)),abs(ddy(z)));
    output.depth=polygonOffset.z>.5?saturate(z+polygonOffset.x*slope+polygonOffset.y):z;
    return output;
}
)";
}

// A single immutable image and geometry bank shared by all glow runs in one
// captured invocation. Descriptors are created directly in the visible heaps.
class GlowResourceSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrv,mSamplers;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<GrassDraw> mGeometry;
    std::vector<GlowDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    UINT mSrvStep=0,mSamplerStep=0;
    bool mUploaded=false;
public:
    HRESULT create(ID3D12Device* device,const GlowSnapshot& source)
    {
        if(!device || !source.ready()) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto buffer=[&](UINT64 bytes,const void* data,Com<ID3D12Resource>& result) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE noRead={0,0};
            hr=result->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; result->Unmap(0,&written);
            return S_OK;
        };
        const auto& geometry=source.geometry();
        const UINT64 vertexBytes=geometry.vertices().size()*sizeof(GrassVertex);
        const UINT64 indexBytes=geometry.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=buffer(vertexBytes,geometry.vertices().data(),mVertices); if(FAILED(hr)) return hr;
        hr=buffer(indexBytes,geometry.indices().data(),mIndices); if(FAILED(hr)) return hr;
        mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(GrassVertex)};
        mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        mTextures.resize(source.textureCount());
        for(std::size_t index=0;index<source.textureCount();++index)
        {
            // Preserve the actual GL internal format: an sRGB image performs
            // hardware decoding before swizzle and the stock shader's explicit
            // srgb_to_linear expression, while linear images decode only there.
            hr=mTextures[index].create(device,source.texture(index)); if(FAILED(hr)) return hr;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.NumDescriptors=static_cast<UINT>(source.textureCount());
        descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        descriptor.NumDescriptors=static_cast<UINT>(source.samplerTextureIndices().size());
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mSamplers)); if(FAILED(hr)) return hr;
        mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        mSamplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();
        for(const auto& texture:mTextures)
        {
            device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv); srv.ptr+=mSrvStep;
        }
        auto sampler=mSamplers->GetCPUDescriptorHandleForHeapStart();
        for(auto index:source.samplerTextureIndices())
        {
            device->CreateSampler(&mTextures[index].sampler,sampler); sampler.ptr+=mSamplerStep;
        }
        mGeometry=geometry.draws(); mDraws=source.draws(); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!mUploaded)
        {
            for(const auto& image:mTextures) if(!image.record(list)) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); return true;
    }
    ID3D12DescriptorHeap* srvHeap() const { return mSrv.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplers.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned index) const {
        auto handle=mSrv->GetGPUDescriptorHandleForHeapStart(); handle.ptr+=UINT64(index)*mSrvStep; return handle; }
    D3D12_GPU_DESCRIPTOR_HANDLE sampler(unsigned index) const {
        auto handle=mSamplers->GetGPUDescriptorHandleForHeapStart(); handle.ptr+=UINT64(index)*mSamplerStep; return handle; }
    const std::vector<GrassDraw>& geometry() const { return mGeometry; }
    const std::vector<GlowDraw>& draws() const { return mDraws; }
};

class GlowSceneRecorder:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    GlowResourceSet mResources;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mRtv,mDsv;
    Com<ID3D12Resource> mConstants,mSkin,mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    struct Pipeline { GlowDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::uint8_t> mRecordedDraws;
    GrassIdentity mIdentity;
    Extent mExtent;
    std::size_t mRiggedCount=0,mPbrCount=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false;
    static constexpr unsigned constantWords=76,constantStride=512;
    static D3D12_BLEND alphaFactor(std::uint32_t value)
    {
        switch(value) {
        case 0:return D3D12_BLEND_ZERO;
        case 1:case 0x0308:return D3D12_BLEND_ONE;
        case 0x0300:case 0x0302:return D3D12_BLEND_SRC_ALPHA;
        case 0x0301:case 0x0303:return D3D12_BLEND_INV_SRC_ALPHA;
        case 0x0304:case 0x0306:return D3D12_BLEND_DEST_ALPHA;
        case 0x0305:case 0x0307:return D3D12_BLEND_INV_DEST_ALPHA;
        default:return D3D12_BLEND_ZERO;
        }
    }
    static D3D12_BLEND_OP blendEquation(std::uint32_t value)
    {
        switch(value) {
        case 0x8007:return D3D12_BLEND_OP_MIN;
        case 0x8008:return D3D12_BLEND_OP_MAX;
        case 0x800A:return D3D12_BLEND_OP_SUBTRACT;
        case 0x800B:return D3D12_BLEND_OP_REV_SUBTRACT;
        default:return D3D12_BLEND_OP_ADD;
        }
    }
    static bool samePipeline(const GlowDrawState& a,const GlowDrawState& b)
    {
        return a.raster.depthTest==b.raster.depthTest && a.raster.depthWrite==b.raster.depthWrite &&
            a.raster.depthFunction==b.raster.depthFunction && a.raster.cullMode==b.raster.cullMode &&
            a.raster.blendEnabled==b.raster.blendEnabled &&
            a.raster.alphaBlendSource==b.raster.alphaBlendSource &&
            a.raster.alphaBlendDestination==b.raster.alphaBlendDestination &&
            a.raster.blendEquationAlpha==b.raster.blendEquationAlpha && a.colorWriteMask==b.colorWriteMask;
    }
    bool sameDevice(ID3D12DeviceChild* value) const {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return value && SUCCEEDED(value->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get(); }
public:
    GlowSceneRecorder()=default;
    GlowSceneRecorder(const GlowSceneRecorder&)=delete;
    GlowSceneRecorder& operator=(const GlowSceneRecorder&)=delete;
    bool ready() const override { return mCreated; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override {
        Com<IUnknown> identity; return mCreated && device &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get(); }
    Id frame() const override { return mIdentity.frame; }
    Extent extent() const override { return mExtent; }
    std::size_t drawCount() const override { return mCreated?mDrawPipelines.size():0; }
    std::size_t fullbrightCount() const override { return 0; }
    std::size_t riggedCount() const { return mCreated?mRiggedCount:0; }
    std::size_t pbrCount() const { return mCreated?mPbrCount:0; }

    HRESULT create(ID3D12Device* device,const GlowSnapshot& snapshot,const GrassFrameView& view,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !snapshot.ready() || !view.valid(snapshot.draws().size())) return E_INVALIDARG;
        std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        std::vector<UINT64> skinOffsets(snapshot.draws().size());
        const auto& geometry=snapshot.geometry(); std::size_t riggedCount=0;
        for(std::size_t index=0;index<geometry.draws().size();++index)
        {
            const auto& draw=geometry.draws()[index]; const auto& palette=view.matrices[index].skin.joints;
            if(draw.skinned!=!palette.empty())
                { if(diagnostics) *diagnostics="glow-skin-palette-draw-mismatch"; return E_INVALIDARG; }
            if(palette.empty()) continue;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validSkinWeights(geometry.vertices()[vertex].weights,palette.size()))
                    { if(diagnostics) *diagnostics="glow-skin-weight-palette-reference"; return E_INVALIDARG; }
            skinOffsets[index]=joints.size()*sizeof(joints[0]); joints.insert(joints.end(),palette.begin(),palette.end());
            ++riggedCount;
        }
        mAttempted=true;
        Com<ID3DBlob> vertex,pixel,error,serialized; const auto shader=nativeGlowShader();
        const auto fail=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-glow",nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return fail(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-glow",nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[4]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,1,0,0}};
        D3D12_ROOT_PARAMETER parameters[6]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[0].Descriptor={0,0}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned index=0;index<4;++index)
        {
            parameters[index+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[index+1].DescriptorTable={1,&ranges[index]};
            parameters[index+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        parameters[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[5].Descriptor={2,0}; parameters[5].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC root={6,parameters,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return fail(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& state:snapshot.states())
        {
            unsigned index=0; for(;index<mPipelines.size();++index)
                if(samePipeline(state,mPipelines[index].state)) break;
            if(index==mPipelines.size())
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
                desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                desc.InputLayout={input,4}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
                desc.RasterizerState.FrontCounterClockwise=TRUE;
                desc.RasterizerState.CullMode=state.raster.cullMode==AlphaBlendCullMode::None?D3D12_CULL_MODE_NONE:
                    state.raster.cullMode==AlphaBlendCullMode::Back?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                auto& blend=desc.BlendState.RenderTarget[0]; blend.BlendEnable=state.raster.blendEnabled;
                blend.SrcBlend=D3D12_BLEND_ZERO; blend.DestBlend=D3D12_BLEND_ONE; blend.BlendOp=D3D12_BLEND_OP_ADD;
                blend.SrcBlendAlpha=alphaFactor(state.raster.alphaBlendSource);
                blend.DestBlendAlpha=alphaFactor(state.raster.alphaBlendDestination);
                blend.BlendOpAlpha=blendEquation(state.raster.blendEquationAlpha);
                blend.RenderTargetWriteMask=state.colorWriteMask;
                desc.DepthStencilState.DepthEnable=state.raster.depthTest;
                desc.DepthStencilState.DepthWriteMask=state.raster.depthTest && state.raster.depthWrite?
                    D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.raster.depthFunction-0x0200+1);
                desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                Pipeline pipeline; pipeline.state=state;
                hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(pipeline));
            }
            mDrawPipelines.push_back(index); if(state.pbr) ++mPbrCount;
        }
        hr=mResources.create(device,snapshot); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto buffer=[&](UINT64 bytes,Com<ID3D12Resource>& result) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,IID_PPV_ARGS(&result)); };
        hr=buffer(joints.size()*sizeof(joints[0]),mSkin); if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE noRead={0,0};
        hr=mSkin->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,joints.data(),joints.size()*sizeof(joints[0])); mSkin->Unmap(0,nullptr);
        hr=buffer(snapshot.draws().size()*constantStride,mConstants); if(FAILED(hr)) return hr;
        hr=mConstants->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,snapshot.draws().size()*constantStride);
        for(std::size_t index=0;index<snapshot.draws().size();++index)
        {
            std::array<float,constantWords> data{}; const auto& matrices=view.matrices[index];
            const auto& draw=geometry.draws()[index]; const auto& state=snapshot.states()[index];
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
            std::copy_n(draw.textureMatrix.begin(),8,data.begin()+32);
            for(unsigned role=0;role<2;++role)
                std::copy(state.textureTransforms[role].begin(),state.textureTransforms[role].end(),data.begin()+40+role*8);
            data[56]=state.pbr?1.f:0.f; data[57]=state.minimumAlpha;
            data[58]=draw.skinned?1.f:0.f; data[59]=static_cast<float>(matrices.skin.joints.size());
            std::copy(state.emissiveColor.begin(),state.emissiveColor.end(),data.begin()+60);
            for(unsigned role=0;role<2;++role)
            {
                std::array<std::uint32_t,4> swizzle{};
                for(unsigned channel=0;channel<4;++channel)
                    swizzle[channel]=state.textureSwizzles[role][channel]==0?4:
                        state.textureSwizzles[role][channel]==1?5:state.textureSwizzles[role][channel]-6403;
                std::memcpy(data.data()+64+role*4,swizzle.data(),sizeof(swizzle));
            }
            data[72]=state.polygonOffsetFactor;
            data[73]=static_cast<float>(state.polygonOffsetUnits)*state.polygonOffsetDepthUnit;
            data[74]=state.polygonOffsetFill?1.f:0.f;
            std::memcpy(static_cast<std::uint8_t*>(mapped)+index*constantStride,data.data(),sizeof(data));
        }
        mConstants->Unmap(0,nullptr);
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=1;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
        mSkinOffsets=std::move(skinOffsets); mRiggedCount=riggedCount; mIdentity=snapshot.identity();
        mExtent={view.width,view.height}; mRecordedDraws.assign(snapshot.draws().size(),0); mCreated=true; return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        if(!mCreated || mRecorded) return E_UNEXPECTED;
        return recordRange(list,color,depth,width,height,0,mDrawPipelines.size());
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(!count || first>mRecordedDraws.size() || count>mRecordedDraws.size()-first) return E_INVALIDARG;
        for(std::size_t index=first;index<first+count;++index) if(mRecordedDraws[index]) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            width!=mExtent.width || height!=mExtent.height || !sameDevice(list) || !sameDevice(color) || !sameDevice(depth))
            return E_INVALIDARG;
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        const auto matches=[&](const D3D12_RESOURCE_DESC& desc) { return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
            desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1; };
        if(!matches(colorDesc) || !matches(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            (depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS && depthDesc.Format!=DXGI_FORMAT_D32_FLOAT) ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) || !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
            return E_INVALIDARG;
        if(mRecorded && (mList.Get()!=list || mColor.Get()!=color || mDepth.Get()!=depth)) return E_INVALIDARG;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        if(!mRecorded)
        {
            Com<ID3D12Device> device; HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            device->CreateRenderTargetView(color,nullptr,rtv);
            D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
            depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; device->CreateDepthStencilView(depth,&depthView,dsv);
            mList=list; mColor=color; mDepth=depth;
        }
        mRecorded=true;
        if(!mResources.record(list)) { mPoisoned=true; return E_UNEXPECTED; }
        std::fill(mRecordedDraws.begin()+first,mRecordedDraws.begin()+first+count,std::uint8_t{1});
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor); list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        ID3D12DescriptorHeap* heaps[]={mResources.srvHeap(),mResources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps); list->SetGraphicsRootSignature(mRoot.Get());
        for(std::size_t index=first;index<first+count;++index)
        {
            const auto& draw=mResources.draws()[index]; const auto& geometry=mResources.geometry()[index];
            list->SetPipelineState(mPipelines[mDrawPipelines[index]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+index*constantStride);
            for(unsigned role=0;role<2;++role)
            {
                list->SetGraphicsRootDescriptorTable(1+role*2,mResources.srv(draw.textureIndices[role]));
                list->SetGraphicsRootDescriptorTable(2+role*2,mResources.sampler(draw.samplerIndices[role]));
            }
            list->SetGraphicsRootShaderResourceView(5,mSkin->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->DrawIndexedInstanced(geometry.indexCount,1,geometry.firstIndex,0,0);
        }
        return S_OK;
    }
};
}
