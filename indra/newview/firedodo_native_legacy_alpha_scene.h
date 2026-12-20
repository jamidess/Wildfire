// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_legacy_alpha_resources.h"
#include "firedodo_native_legacy_alpha_shader.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include <d3dcompiler.h>
#include <cstring>
#include <string>
#include <mutex>
#include <new>
namespace firedodo_native
{
// Immutable, ordered forward material run. No private queue: the scene owner
// retains this recorder, its upload staging and descriptors until fence retirement.
class LegacyAlphaSceneRecorder final:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    LegacyAlphaResourceSet mResources;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mRtv,mDsv;
    Com<ID3D12Resource> mConstants,mShadowConstants,mSsrConstants,mSkin,mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    struct Pipeline { AlphaBlendDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    std::vector<UINT64> mSkinOffsets;
    std::vector<bool> mDrawRecorded;
    GrassIdentity mIdentity;
    Extent mExtent;
    std::size_t mFullbrightCount=0,mRiggedSsrDrawCount=0;
    std::size_t mSpatialReflectionDrawCount=0,mRiggedSpatialReflectionDrawCount=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false,mDirectionalShadowsEnabled=false;
    static constexpr unsigned constantWords=280,constantStride=1280;
    static_assert(constantWords*sizeof(float)<=constantStride,"Forward material constants fit aligned CBVs");
    static D3D12_BLEND blendFactor(std::uint32_t value,bool alpha)
    {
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
        case 0x0308:return alpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA_SAT;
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
    static bool samePipeline(const AlphaBlendDrawState& a,const AlphaBlendDrawState& b)
    {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite &&
            a.depthFunction==b.depthFunction && a.cullMode==b.cullMode &&
            a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource &&
            a.blendDestination==b.blendDestination && a.alphaBlendSource==b.alphaBlendSource &&
            a.alphaBlendDestination==b.alphaBlendDestination &&
            a.blendEquationRgb==b.blendEquationRgb && a.blendEquationAlpha==b.blendEquationAlpha &&
            a.colorWriteMask==b.colorWriteMask;
    }

    static HRESULT shaderBytecode(const std::string& source,Com<ID3DBlob>& vertex,
        Com<ID3DBlob>& pixel,Com<ID3DBlob>& diagnostic)
    {
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        struct Entry
        {
            std::string keySource;
            std::array<std::string,5> keyStages;
            UINT compileFlags1=0,compileFlags2=0;
            Com<ID3DBlob> compiledVertex,compiledPixel,compileDiagnostic;
        };
        struct Cache { std::mutex gateMutex; std::array<Entry,4> entries; unsigned next=0; };
        static Cache cache;
        vertex.Reset(); pixel.Reset(); diagnostic.Reset();
        try
        {
            const std::array<std::string,5> stages{{"native-legacy-alpha","vs","vs_5_1","ps","ps_5_1"}};
            std::lock_guard<std::mutex> lock(cache.gateMutex);
            for(const auto& entry:cache.entries)
                if(entry.compiledVertex && entry.compiledPixel && entry.keySource==source && entry.keyStages==stages &&
                   entry.compileFlags1==flags1 && entry.compileFlags2==flags2)
                {
                    vertex=entry.compiledVertex; pixel=entry.compiledPixel; diagnostic=entry.compileDiagnostic;
                    return S_OK;
                }
            std::string ownedSource=source; auto ownedStages=stages;
            Com<ID3DBlob> candidateVertex,candidatePixel,candidateDiagnostic;
            HRESULT hr=D3DCompile(source.data(),source.size(),stages[0].c_str(),nullptr,nullptr,
                stages[1].c_str(),stages[2].c_str(),flags1,flags2,&candidateVertex,&candidateDiagnostic);
            if(FAILED(hr)) { diagnostic=std::move(candidateDiagnostic); return hr; }
            candidateDiagnostic.Reset();
            hr=D3DCompile(source.data(),source.size(),stages[0].c_str(),nullptr,nullptr,
                stages[3].c_str(),stages[4].c_str(),flags1,flags2,&candidatePixel,&candidateDiagnostic);
            if(FAILED(hr)) { diagnostic=std::move(candidateDiagnostic); return hr; }
            if(!candidateVertex || !candidatePixel) return E_FAIL;
            auto& entry=cache.entries[cache.next];
            entry.keySource.swap(ownedSource); entry.keyStages.swap(ownedStages);
            entry.compileFlags1=flags1; entry.compileFlags2=flags2;
            entry.compiledVertex=std::move(candidateVertex); entry.compiledPixel=std::move(candidatePixel);
            entry.compileDiagnostic=std::move(candidateDiagnostic);
            cache.next=(cache.next+1)%static_cast<unsigned>(cache.entries.size());
            vertex=entry.compiledVertex; pixel=entry.compiledPixel; diagnostic=entry.compileDiagnostic;
            return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }

    bool sameDevice(ID3D12DeviceChild* value) const {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return value && SUCCEEDED(value->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
    static HRESULT upload(ID3D12Device* device,const void* data,UINT64 bytes,Com<ID3D12Resource>& output) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=output->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
        const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; output->Unmap(0,&written); return S_OK;
    }
public:
    LegacyAlphaSceneRecorder()=default;
    LegacyAlphaSceneRecorder(const LegacyAlphaSceneRecorder&)=delete;
    LegacyAlphaSceneRecorder& operator=(const LegacyAlphaSceneRecorder&)=delete;
    bool ready() const override { return mCreated; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override {
        Com<IUnknown> identity;
        return mCreated && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    Id frame() const override { return mIdentity.frame; }
    Extent extent() const override { return mExtent; }
    std::size_t drawCount() const override { return mCreated?mDrawPipelines.size():0; }
    std::size_t fullbrightCount() const override { return mCreated?mFullbrightCount:0; }
    bool directionalShadowsEnabled() const { return mCreated && mDirectionalShadowsEnabled; }
    bool nativeDefaultProbes() const { return mCreated && mResources.nativeDefaultProbes(); }
    unsigned defaultProbeUploadCount() const { return mCreated?mResources.defaultProbeUploadCount():0; }
    // Resource/branch admission counts, independent of ray hits or visibility.
    bool spatialProbesEnabled() const { return mCreated && mResources.hasSpatialProbes(); }
    std::uint32_t spatialProbeLevel() const { return spatialProbesEnabled()?mResources.spatialProbeLevel():0; }
    std::size_t spatialProbeInfluenceCount() const { return spatialProbesEnabled()?mResources.spatialProbeInfluenceCount():0; }
    std::size_t spatialIrradianceCubeCount() const { return spatialProbesEnabled()?mResources.spatialIrradianceCubeCount():0; }
    std::size_t spatialLocalRadianceCubeCount() const { return spatialProbesEnabled()?mResources.spatialLocalRadianceCubeCount():0; }
    std::size_t spatialReflectionDrawCount() const { return spatialProbesEnabled()?mSpatialReflectionDrawCount:0; }
    std::size_t riggedSpatialReflectionDrawCount() const { return spatialProbesEnabled()?mRiggedSpatialReflectionDrawCount:0; }
    bool ssrEnabled() const { return mCreated && mResources.ssrHistoryFrame()!=0; }
    Id ssrHistoryFrame() const { return ssrEnabled()?mResources.ssrHistoryFrame():0; }
    std::size_t ssrDrawCount() const { return ssrEnabled()?mDrawPipelines.size():0; }
    std::size_t riggedSsrDrawCount() const { return ssrEnabled()?mRiggedSsrDrawCount:0; }

    HRESULT create(ID3D12Device* device,const LegacyAlphaSnapshot& snapshot,
        const GrassFrameView& view,const TerrainLightingParameters& lighting,
        std::string* diagnostics=nullptr,const AlphaBlendAtmosphereParameters* atmosphere=nullptr,
        const TerrainPbrLightingSnapshot* pbr=nullptr,const LegacyAlphaLights* localLights=nullptr,
        const DirectionalShadowRenderer* directionalShadows=nullptr,const SsrInput* ssr=nullptr,
        const PbrProbeSnapshot* spatialProbes=nullptr,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        ReflectionProbeGpuSourceInputs nativeInputs;
        ReflectionProbeSourceInputs nativeMetadata;
        const ReflectionProbeSourceInputs* nativeMetadataPointer=nullptr;
        if(ordinaryProbes && (nativeDefaults || spatialProbes ||
            !nativeOrdinaryProbeLightingValid(ordinaryProbes,device,snapshot.identity().frame,pbr)))return E_INVALIDARG;
        if(nativeDefaults || ordinaryProbes) {
            nativeInputs=ordinaryProbes?ordinaryProbes->defaultInputs():*nativeDefaults;
            if(!pbr || spatialProbes || !nativeInputs.matchesDevice(device) ||
                nativeInputs.radiance.info().kind!=ReflectionProbeArtifactKind::Radiance ||
                !nativeInputs.irradiance.valid() ||
                nativeInputs.radiance.info().generation!=nativeInputs.irradiance.info().generation) {
                if(diagnostics) *diagnostics="legacy-alpha-native-default-probe-policy-device";
                return E_INVALIDARG;
            }
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
        }
        if(!device || !snapshot.ready() || !view.valid(snapshot.draws().size()) || !lighting.valid() ||
            (atmosphere && !atmosphere->valid()) || (localLights && !localLights->valid()) ||
            (pbr && !pbr->validFor(snapshot.identity().frame,nativeMetadataPointer)) ||
            !directionalShadowForwardInputsValid(device,snapshot.identity().frame,directionalShadows)) return E_INVALIDARG;
        if(ssr) {
            if(!pbr || !pbr->probesEnabled) {
                if(diagnostics) *diagnostics="legacy-alpha-ssr-probes-disabled";
                return E_INVALIDARG;
            }
            if(!ssr->validFor(snapshot.identity().frame,{view.width,view.height}) ||
               ssr->parameters.inverseProjection!=pbr->inverseProjection) {
                if(diagnostics) *diagnostics="legacy-alpha-ssr-history-frame-projection";
                return E_INVALIDARG;
            }
            if(!ssr->history->matchesDevice(device)) {
                if(diagnostics) *diagnostics="legacy-alpha-ssr-history-device";
                return E_INVALIDARG;
            }
        }
        if(spatialProbes) {
            if(!pbr || !pbr->probesEnabled) {
                if(diagnostics) *diagnostics="legacy-alpha-spatial-probes-disabled";
                return E_INVALIDARG;
            }
            if(!spatialProbes->validFor(snapshot.identity().frame)) {
                if(diagnostics) *diagnostics="legacy-alpha-spatial-probe-packet-frame";
                return E_INVALIDARG;
            }
        }
        for(std::size_t index=0;index<snapshot.draws().size();++index) {
            const auto& draw=snapshot.draws()[index]; const auto& palette=view.matrices[index].skin.joints;
            if(draw.skinned!=!palette.empty()) return E_INVALIDARG;
            if(draw.material.specularColor[3]>0 && (!pbr || !pbr->hasLegacyLightFunc())) return E_INVALIDARG;
            if(draw.skinned) for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validSkinWeights(snapshot.vertices()[vertex].weights,palette.size())) return E_INVALIDARG;
        }
        mAttempted=true;
        // Keep the original complete source for the null-history permutation.
        // Successful immutable bytecode is cached independently of GPU owners.
        const std::string shader=pbr && pbr->class2CpuSky?nativeLegacyAlphaClass2Shader():
            (spatialProbes || ordinaryProbes)?nativeLegacyAlphaSpatialShader(ssr!=nullptr):
            ssr?nativeLegacyAlphaSsrShader():nativeLegacyAlphaShader();
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto fail=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostics && error)
                diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        HRESULT hr=shaderBytecode(shader,vertex,pixel,error); if(FAILED(hr)) return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[5]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,6,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,7,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,11,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,13,0,0}};
        // Three CBVs (6), one vertex SRV (2), five tables (5) = 13 DWORDs.
        D3D12_ROOT_PARAMETER roots[9]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[0].Descriptor={0,0};
        roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[1].DescriptorTable={1,&ranges[0]}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[2].DescriptorTable={1,&ranges[1]}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV; roots[3].Descriptor={6,0};
        roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[4].Descriptor={1,0};
        roots[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[5].DescriptorTable={1,&ranges[2]}; roots[5].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[6].DescriptorTable={1,&ranges[3]}; roots[6].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[7].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[7].Descriptor={2,0};
        roots[7].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[8].DescriptorTable={1,&ranges[4]}; roots[8].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[4]={};
        samplers[0].Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[0].AddressU=samplers[0].AddressV=samplers[0].AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[0].ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        samplers[0].MaxLOD=D3D12_FLOAT32_MAX; samplers[0].ShaderRegister=512;
        samplers[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        samplers[1]=samplers[0]; samplers[1].Filter=D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
        // GL MAX_LEVEL=0 clamps the resource, not sampler LOD. Min/mag is
        // selected after sampler LOD clamping (D3D functional spec 7.18.11).
        samplers[1].MaxLOD=D3D12_FLOAT32_MAX; samplers[1].ShaderRegister=513;
        samplers[2]=samplers[0]; samplers[2].Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        samplers[2].ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL; samplers[2].ShaderRegister=514;
        samplers[2].MaxAnisotropy=1;
        samplers[3]=samplers[0]; samplers[3].ShaderRegister=515;
        samplers[3].ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; samplers[3].MinLOD=samplers[3].MaxLOD=0;
        samplers[3].Filter=ssr && !ssr->parameters.colorLinear?
            D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        const auto ssrWrap=[](SsrTextureWrap value) {
            return value==SsrTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                value==SsrTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        samplers[3].AddressU=ssr?ssrWrap(ssr->parameters.colorWrapU):D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        samplers[3].AddressV=ssr?ssrWrap(ssr->parameters.colorWrapV):D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        samplers[3].AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        D3D12_ROOT_SIGNATURE_DESC root={9,roots,4,samplers,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return fail(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv))+8,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv))+16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& draw:snapshot.draws()) {
            const auto& state=draw.state;
            unsigned selected=0;
            for(;selected<mPipelines.size();++selected) if(samePipeline(state,mPipelines[selected].state)) break;
            if(selected==mPipelines.size()) {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
                desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                desc.InputLayout={input,8}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
                desc.RasterizerState.CullMode=state.cullMode==AlphaBlendCullMode::None?D3D12_CULL_MODE_NONE:
                    state.cullMode==AlphaBlendCullMode::Back?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                desc.RasterizerState.FrontCounterClockwise=TRUE;
                auto& blend=desc.BlendState.RenderTarget[0]; blend.BlendEnable=state.blendEnabled;
                blend.SrcBlend=blendFactor(state.blendSource,false); blend.DestBlend=blendFactor(state.blendDestination,false);
                blend.BlendOp=blendEquation(state.blendEquationRgb);
                blend.SrcBlendAlpha=blendFactor(state.alphaBlendSource,true); blend.DestBlendAlpha=blendFactor(state.alphaBlendDestination,true);
                blend.BlendOpAlpha=blendEquation(state.blendEquationAlpha); blend.RenderTargetWriteMask=state.colorWriteMask;
                desc.DepthStencilState.DepthEnable=state.depthTest;
                desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                Pipeline pipeline; pipeline.state=state;
                hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(pipeline));
            }
            mDrawPipelines.push_back(selected); if(draw.material.emissiveBrightness>=1) ++mFullbrightCount;
        }
        hr=mResources.create(device,snapshot,pbr,directionalShadows,ssr,spatialProbes,
            nativeDefaults?&nativeInputs:nullptr,ordinaryProbes); if(FAILED(hr)) return hr;
        const auto shadowData=directionalShadowForwardConstants(directionalShadows,{view.width,view.height});
        std::array<std::uint8_t,512> alignedShadowData{};
        std::memcpy(alignedShadowData.data(),shadowData.data(),sizeof(shadowData));
        hr=upload(device,alignedShadowData.data(),alignedShadowData.size(),mShadowConstants); if(FAILED(hr)) return hr;
        mDirectionalShadowsEnabled=directionalShadows && directionalShadows->parameters().enabled;
        const auto ssrData=ssrShaderConstants(ssr);
        hr=upload(device,ssrData.data(),sizeof(ssrData),mSsrConstants); if(FAILED(hr)) return hr;
        std::vector<std::uint8_t> constants(snapshot.draws().size()*constantStride);
        for(std::size_t index=0;index<snapshot.draws().size();++index) {
            std::array<float,constantWords> data{};
            const auto& matrices=view.matrices[index]; const auto& draw=snapshot.draws()[index];
            const auto* lights=draw.hasLights?&draw.lights:localLights;
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
            std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
            std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+44);
            std::copy(draw.material.specularColor.begin(),draw.material.specularColor.end(),data.begin()+60);
            data[64]=draw.material.envIntensity; data[65]=draw.material.emissiveBrightness;
            data[66]=draw.skinned?1.f:0.f; data[67]=lights?1.f:0.f;
            data[68]=draw.material.hasNormalMap?1.f:0.f; data[69]=draw.material.hasSpecularMap?1.f:0.f;
            data[70]=atmosphere?1.f:0.f; data[71]=pbr?pbrLightingProviderMode(*pbr):0.f;
            std::array<std::uint32_t,4> indices{{draw.samplerIndices[0],draw.samplerIndices[1],draw.samplerIndices[2],0}};
            std::memcpy(data.data()+72,indices.data(),sizeof(indices));
            std::array<std::uint32_t,12> swizzle{};
            for(unsigned role=0;role<3;++role) for(unsigned channel=0;channel<4;++channel) {
                const auto selector=draw.material.textureSwizzles[role][channel];
                swizzle[role*4+channel]=selector==0?4:selector==1?5:selector-6403;
            }
            std::memcpy(data.data()+76,swizzle.data(),sizeof(swizzle));
            std::copy(draw.state.waterPlane.begin(),draw.state.waterPlane.end(),data.begin()+88);
            data[92]=draw.state.waterSign; data[93]=pbr && pbr->hasLegacyLightFunc()?1.f:0.f;
            std::copy(lighting.lightDirection.begin(),lighting.lightDirection.end(),data.begin()+96); data[99]=lighting.preExposure;
            std::copy(lighting.sunlight.begin(),lighting.sunlight.end(),data.begin()+100); data[103]=lighting.classicMode;
            std::copy(lighting.ambient.begin(),lighting.ambient.end(),data.begin()+104); data[107]=lighting.skyAmbientScale;
            std::copy(lighting.lightNorm.begin(),lighting.lightNorm.end(),data.begin()+108); data[111]=lighting.skySunlightScale;
            std::copy(lighting.blueDensity.begin(),lighting.blueDensity.end(),data.begin()+112); data[115]=lighting.cloudShadow;
            data[116]=lighting.hazeDensity; data[117]=lighting.densityMultiplier; data[118]=lighting.maxY;
            if(atmosphere) {
                data[119]=atmosphere->distanceMultiplier;
                std::copy(atmosphere->blueHorizon.begin(),atmosphere->blueHorizon.end(),data.begin()+120); data[123]=atmosphere->hazeHorizon;
                std::copy(atmosphere->glow.begin(),atmosphere->glow.end(),data.begin()+124); data[127]=atmosphere->sunMoonGlowFactor;
                std::copy(atmosphere->waterFogColor.begin(),atmosphere->waterFogColor.end(),data.begin()+128);
                data[132]=atmosphere->waterFogDensity; data[133]=atmosphere->waterFogKS; data[134]=atmosphere->skyHdrScale;
            }
            if(pbr) {
                for(unsigned row=0;row<3;++row)
                    std::copy(pbr->environmentTransform.begin()+row*3,pbr->environmentTransform.begin()+row*3+3,data.begin()+136+row*4);
                data[139]=pbr->class2CpuSky?pbr->reflectionProbeAmbiance:pbr->maxProbeLod;
                data[143]=pbr->radianceScale; data[147]=pbr->irradianceScale;
                std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),data.begin()+148); data[151]=pbr->defaultProbeRadius;
            }
            if(spatialProbes || ordinaryProbes) {
                data[71]=2.f;
                for(unsigned row=0;row<3;++row)
                    std::copy_n((ordinaryProbes?ordinaryProbes->snapshot().environmentTransform():
                        spatialProbes->ambient().environmentTransform()).begin()+row*3,3,data.begin()+136+row*4);
                data[139]=ordinaryProbes?ordinaryProbes->maxProbeLod():spatialProbes->maxProbeLod();
                ++mSpatialReflectionDrawCount;
                if(draw.skinned) ++mRiggedSpatialReflectionDrawCount;
            }
            if(lights) {
                std::memcpy(data.data()+152,lights->position.data(),sizeof(lights->position));
                std::memcpy(data.data()+184,lights->direction.data(),sizeof(lights->direction));
                std::memcpy(data.data()+216,lights->attenuation.data(),sizeof(lights->attenuation));
                std::memcpy(data.data()+248,lights->diffuse.data(),sizeof(lights->diffuse));
            }
            std::memcpy(constants.data()+index*constantStride,data.data(),sizeof(data));
        }
        hr=upload(device,constants.data(),constants.size(),mConstants); if(FAILED(hr)) return hr;
        std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        mSkinOffsets.resize(snapshot.draws().size());
        for(std::size_t draw=0;draw<snapshot.draws().size();++draw) {
            const auto& palette=view.matrices[draw].skin.joints;
            if(palette.empty()) continue;
            if(ssr) ++mRiggedSsrDrawCount;
            mSkinOffsets[draw]=joints.size()*sizeof(joints[0]); joints.insert(joints.end(),palette.begin(),palette.end());
        }
        hr=upload(device,joints.data(),joints.size()*sizeof(joints[0]),mSkin); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=1; descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
        mIdentity=snapshot.identity(); mExtent={view.width,view.height};
        mDrawRecorded.assign(snapshot.draws().size(),false); mCreated=true; return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override {
        return recordRange(list,color,depth,width,height,0,drawCount());
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(!count || first>=drawCount() || count>drawCount()-first || !list ||
            list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth || color==depth ||
            width!=mExtent.width || height!=mExtent.height ||
            !sameDevice(list) || !sameDevice(color) || !sameDevice(depth) ||
            mResources.shadowAliases(color) || mResources.shadowAliases(depth) ||
            mResources.probeAliases(color) || mResources.probeAliases(depth) ||
            mResources.ssrAliases(color) || mResources.ssrAliases(depth) ||
            mResources.spatialAliases(color) || mResources.spatialAliases(depth)) return E_INVALIDARG;
        for(std::size_t index=first;index<first+count;++index) if(mDrawRecorded[index]) return E_UNEXPECTED;
        if(mRecorded && (mList.Get()!=list || mColor.Get()!=color || mDepth.Get()!=depth)) return E_INVALIDARG;
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        const auto matches=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width && desc.Height==height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1;
        };
        if(!matches(colorDesc) || !matches(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            (depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS && depthDesc.Format!=DXGI_FORMAT_D32_FLOAT) ||
            !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        mPoisoned=true; mRecorded=true; mList=list; mColor=color; mDepth=depth;
        for(std::size_t index=first;index<first+count;++index) mDrawRecorded[index]=true;
        if(!mResources.recordUploads(list)) return E_UNEXPECTED;
        Com<ID3D12Device> device; HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(color,nullptr,rtv);
        D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT; view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth,&view,dsv);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor); list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        ID3D12DescriptorHeap* descriptors[]={mResources.srvHeap(),mResources.samplerHeap()};
        list->SetDescriptorHeaps(2,descriptors); list->SetGraphicsRootSignature(mRoot.Get());
        list->SetGraphicsRootConstantBufferView(4,mShadowConstants->GetGPUVirtualAddress());
        list->SetGraphicsRootDescriptorTable(5,mResources.shadowSrv());
        list->SetGraphicsRootDescriptorTable(6,mResources.ssrSrv());
        list->SetGraphicsRootConstantBufferView(7,mSsrConstants->GetGPUVirtualAddress());
        list->SetGraphicsRootDescriptorTable(8,mResources.spatialSrv());
        const auto& draws=mResources.draws();
        for(std::size_t index=first;index<first+count;++index) {
            const auto& draw=draws[index]; list->SetPipelineState(mPipelines[mDrawPipelines[index]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+index*constantStride);
            list->SetGraphicsRootDescriptorTable(1,mResources.srv(static_cast<unsigned>(index)));
            list->SetGraphicsRootDescriptorTable(2,mResources.sampler());
            list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        mPoisoned=false; return S_OK;
    }
};
}
