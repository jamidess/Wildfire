// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include "firedodo_native_impostor_attachment.h"
#include "firedodo_native_alpha_blend_scene.h"
#include "firedodo_native_impostor_completed_receiver.h"
#include <memory>

namespace firedodo_native
{
struct ImpostorModernSourceNativeFactory
{
    static bool make(ID3D12Device* device,const ReflectionProbeGpuSourceInputs& inputs,
        const std::shared_ptr<const ReflectionProbePublishedGeneration>& publication,
        ImpostorModernSourceNativeInputs& output)
    {
        // Inputs may themselves be borrowed from output's previous lease.
        const auto retainedInputs=inputs; const auto retainedPublication=publication;
        output={};
        if(!retainedInputs.matchesDevice(device) || !retainedPublication ||
            !retainedInputs.radiance.matches(retainedPublication->radiance) ||
            !retainedInputs.irradiance.matches(retainedPublication->irradiance)) return false;
        try {
            ImpostorModernSourceNativeInputs candidate;
            candidate.mMetadata=retainedInputs.metadata(); candidate.mPublication=retainedPublication;
            candidate.mGpuInputs=std::make_shared<const ReflectionProbeGpuSourceInputs>(retainedInputs);
            candidate.mGpuHandleBytes=sizeof(ReflectionProbeGpuSourceInputs);
            if(!candidate.valid()) return false;
            output=std::move(candidate); return true;
        }
        catch(...) { return false; }
    }
};

inline bool makeImpostorModernSourceNativeInputs(ID3D12Device* device,
    const ReflectionProbeGpuSourceInputs& inputs,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& publication,
    ImpostorModernSourceNativeInputs& output)
{ return ImpostorModernSourceNativeFactory::make(device,inputs,publication,output); }

// Source-compatible alpha-only mask: the source GL NDC depth is converted to
// D3D window depth before the native D24 GREATER test. RGB and the material
// planes remain those produced by the admitted deferred draws and MRT blending.
inline const char* nativeImpostorMaskShader()
{
    return R"(
float4 vs(uint vertex:SV_VertexID):SV_Position {
    float2 positions[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(positions[vertex],(.99999+1)*.5,1);
}
float4 ps():SV_Target { return float4(0,0,0,1); }
)";
}

namespace impostor_detail
{
struct AtlasState
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> device;
    Com<IUnknown> deviceIdentity;
    ImpostorGenerationSource source;
    std::array<ImpostorModernSourceNativeRevision,2> nativeProbeRevisions{};
    unsigned nativeProbePostPasses=0;
    unsigned nativeProbeMaterialPipelines=0;
    bool nativeSceneProbeCompatible=true;
    std::size_t completedSpatialProbeRows=0;
    std::shared_ptr<NativeOrdinaryProbeResources> completedProbes;
    std::uint64_t transientProbeBytes=0;
    ImpostorAtlasSourceRenderer renderer;
    std::array<std::unique_ptr<AlphaBlendSceneRecorder>,2> avatarPost;
    // Distinct native D24 snapshots, one immediately before each source eye
    // invocation. Only this producer creates/populates them; no source packet
    // can carry a caller-supplied or GL-rendered depth image.
    std::array<Com<ID3D12Resource>,2> contactDepth;
    std::uint64_t transientContactBytes=0;
    std::unique_ptr<DirectionalShadowRenderer> directionalShadows;
    std::uint64_t transientShadowBytes=0;
    Com<ID3D12RootSignature> maskRoot;
    Com<ID3D12PipelineState> maskPipeline;
    Com<ID3D12DescriptorHeap> maskRtv,maskDsv;
    std::array<Com<ID3D12Resource>,4> colors;
    Com<ID3D12Resource> depth,geometry;
    Com<ID3D12Fence> completion;
    UINT64 completionValue=0;
    bool recorded=false,submitted=false,retired=false,poisoned=false;
};
}

// Copyable lease of one immutable, GPU-retired native atlas generation. The
// shared state owns geometry uploads, command objects and every output plane.
// A billboard consumer retains its lease until its own submission retires.
// The lease cannot be fabricated from GL images or arbitrary caller resources.
class NativeImpostorAtlasImage
{
    std::shared_ptr<const impostor_detail::AtlasState> m;
    explicit NativeImpostorAtlasImage(std::shared_ptr<const impostor_detail::AtlasState> value):m(std::move(value)) {}
    friend class NativeImpostorAtlas;
public:
    NativeImpostorAtlasImage()=default;
    bool valid() const {
        // create() admitted the deep-owned source before recording. Transient
        // shadow/probe input leases retire after its authoritative fence; the
        // canonical image and source provenance do not change. Consumer
        // validation need not repeat skin/cloth admission for every descriptor.
        if(!m || !m->retired || m->poisoned || !m->source.identity.valid() || !m->completion || !m->completionValue ||
           !m->depth || !m->colors[0] || !m->colors[1] || !m->colors[2] ||
           ((m->source.sourceGeometryMetadata())!=bool(m->geometry))) return false;
        if(bool(m->colors[3])!=(m->source.materialPlaneCount()==4)) return false;
        const auto completed=m->completion->GetCompletedValue();
        return completed!=UINT64_MAX && completed>=m->completionValue;
    }
    const ImpostorIdentity& identity() const {
        static const ImpostorIdentity empty;
        return valid()?m->source.identity:empty;
    }
    Extent extent() const { return valid()?m->source.sourceExtent():Extent{}; }
    unsigned materialPlaneCount() const { return valid()?m->source.materialPlaneCount():0; }
    bool preservesPbrMaterials() const { return valid() && m->source.preservesPbrMaterials(); }
    bool isMeshSource() const { return valid() && m->source.variant==ImpostorSourceVariant::Mesh; }
    const ImpostorMeshSourceCensus& meshSourceCensus() const {
        static const ImpostorMeshSourceCensus empty;
        return isMeshSource()?m->source.meshSource.census:empty;
    }
    Id sourceFrame() const { return valid()?m->source.sourceFrame():0; }
    bool nativeSceneProbeCompatible() const { return valid() && m->nativeSceneProbeCompatible; }
    std::size_t completedSpatialProbeRowCount() const { return valid()?m->completedSpatialProbeRows:0; }
    unsigned nativeDefaultProbePostPasses() const { return valid()?m->nativeProbePostPasses:0; }
    unsigned nativeDefaultProbeMaterialPipelineCount() const { return valid()?m->nativeProbeMaterialPipelines:0; }
    ImpostorModernSourceNativeRevision nativeDefaultProbeRevision(unsigned pass=0) const {
        return valid() && pass<m->nativeProbeRevisions.size()?m->nativeProbeRevisions[pass]:ImpostorModernSourceNativeRevision{};
    }
    std::size_t simpleAttachmentDrawCount() const { return valid()?m->source.census.simpleAttachmentDraws:0; }
    std::size_t simpleAttachmentNativeRunCount() const { return valid()?m->source.simpleAttachmentNativeRunCount():0; }
    std::size_t alphaMaskAttachmentNativeRunCount() const { return valid()?m->source.alphaMaskAttachmentNativeRunCount():0; }
    const ImpostorIndexedAttachmentBatch& indexedAttachment() const {
        static const ImpostorIndexedAttachmentBatch empty;
        return valid()?m->source.indexedAttachment:empty;
    }
    // Diagnostic access to this lease's actual immutable retired packet.
    // The pointer is borrowed for no longer than the owning image lease.
    const ImpostorGenerationSource* indexedSourcePacket() const {
        return valid() && m->source.indexedAttachment.enabled()?&m->source:nullptr;
    }
    ImpostorRetiredSourceWitness retiredSourceWitness() const {
        return valid()?ImpostorRetiredSourceWitness(m,&m->source):ImpostorRetiredSourceWitness{};
    }
    // Borrowed diagnostic packet; valid only while this image or its sealed
    // witness retains the retired owner. It is not a new render input lease.
    const ImpostorGenerationSource* retiredSourcePacket() const { return valid()?&m->source:nullptr; }
    // Borrowed immutable material for one historical physical diffuse draw.
    // Indexed draws have their own palette/run contract and cannot use this.
    const SkyTextureSnapshot* simpleAttachmentMaterial(std::size_t physicalDraw) const {
        if(!valid() || m->source.indexedAttachment.enabled() ||
           physicalDraw>=m->source.census.simpleAttachmentDraws ||
           physicalDraw>=m->source.simpleAttachment.draws().size()) return nullptr;
        const auto texture=m->source.simpleAttachment.draws()[physicalDraw].textureIndex;
        const auto& materials=m->source.simpleAttachment.textures();
        return texture<materials.size()?&materials[texture]:nullptr;
    }
    std::size_t alphaMaskAttachmentDrawCount() const { return valid()?m->source.census.alphaMaskAttachmentDraws:0; }
    std::uint32_t alphaMaskAttachmentDrawMask() const { return valid()?m->source.simpleAttachmentAlphaMaskDrawMask:0; }
    std::array<float,8> alphaMaskAttachmentCutoffs() const {
        std::array<float,8> cutoffs{};
        if(valid()) for(std::size_t at=0;at<cutoffs.size() && at<m->source.simpleAttachmentStates.size();++at)
            if(m->source.simpleAttachmentAlphaMaskDrawMask&(1u<<at)) cutoffs[at]=m->source.simpleAttachmentStates[at].minimumAlpha;
        return cutoffs;
    }
    // The retired producer retains its actual selector. Orientation alone
    // cannot identify that selector, in particular for masked sources.
    ImpostorAvatarRasterMode sourceRasterMode() const {
        return valid()?m->renderer.sourceRasterMode():ImpostorAvatarRasterMode::Disabled;
    }
    float sourceRasterViewport() const { return valid()?m->renderer.sourceRasterViewport():0.f; }
    bool sourceYMirrored() const { return valid() && m->renderer.sourceYMirrored(); }
    ImpostorSourceSamplingPolicy sourceSamplingPolicy() const {
        return valid()?m->renderer.samplingPolicy():ImpostorSourceSamplingPolicy::CanonicalReference;
    }
    std::size_t simpleAttachmentVertexCount() const { return valid()?m->source.simpleAttachment.vertices().size():0; }
    std::size_t simpleAttachmentIndexCount() const { return valid()?m->source.simpleAttachment.indices().size():0; }
    std::size_t simpleAttachmentMeshRootCount() const { return valid()?m->source.census.simpleAttachmentMeshRoots:0; }
    std::size_t simpleAttachmentMeshDrawCount() const { return valid()?m->source.census.simpleAttachmentMeshDraws:0; }
    std::size_t simpleAttachmentMeshVertexCount() const { return valid()?m->source.census.simpleAttachmentMeshVertices:0; }
    std::size_t simpleAttachmentMeshIndexCount() const { return valid()?m->source.census.simpleAttachmentMeshIndices:0; }
    const ImpostorDepthCamera& depthCamera() const {
        static const ImpostorDepthCamera empty;
        return valid()?m->source.sourceDepthCamera():empty;
    }
    ID3D12Resource* depth() const { return valid() && m->source.sourceDepthCamera().enabled?m->depth.Get():nullptr; }
    ID3D12Resource* color(unsigned index) const { return valid() && index<m->source.materialPlaneCount()?m->colors[index].Get():nullptr; }
    // Optional producer-owned raster derivatives and exact triangle ownership.
    // It shares this immutable generation's authoritative completion fence.
    ID3D12Resource* geometry() const { return valid()?m->geometry.Get():nullptr; }
    DXGI_FORMAT format(unsigned index) const {
        if(!valid() || index>=m->source.materialPlaneCount()) return DXGI_FORMAT_UNKNOWN;
        if(index==3) return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return index==2?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    bool matchesDevice(ID3D12Device* device) const {
        if(!valid() || !device) return false;
        Microsoft::WRL::ComPtr<IUnknown> identity;
        return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==m->deviceIdentity.Get();
    }
    ID3D12Fence* completionFence() const { return valid()?m->completion.Get():nullptr; }
    UINT64 completionValue() const { return valid()?m->completionValue:0; }
};

// One finite native atlas generation. It renders authored deferred avatar inputs
// directly through AvatarRenderer with RGBA8/spec8/normal16 and real D24,
// appends the source alpha mask, then publishes shader-readable native planes.
// No viewer capture scheduling, main-view cache or runtime avatar replacement
// is provided. Source completeness is explicit and unsupported families fail.
// As with existing native producers, uncertain submission owners must remain
// alive through confirmed completion or backend teardown; no destructor wait.
class NativeImpostorAtlas
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    std::shared_ptr<impostor_detail::AtlasState> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    static void retireSourceShadows(impostor_detail::AtlasState& state) {
        // Called only after the atlas's authoritative fence retired. Recorders
        // own SRV references to the same maps, so release them before the bank.
        if(!state.retired) return;
        // Modern no-shadow sources also own native default-probe leases. The
        // immutable atlas pixels no longer depend on those input generations
        // after this authoritative fence; retain value-only revision evidence.
        if(!state.directionalShadows && !state.nativeProbePostPasses && !state.completedProbes) return;
        for(auto& recorder:state.avatarPost) recorder.reset();
        for(auto& snapshot:state.contactDepth) snapshot.Reset(); state.transientContactBytes=0;
        state.directionalShadows.reset(); state.transientShadowBytes=0;
        for(auto& post:state.source.avatarPost) {
            post.shadowCasters.reset(); post.shadowBankLease={};
            post.nativeInputs={};
        }
        for(auto& post:state.source.materialSource.alphaPost)post.litInputs.nativeInputs={};
        state.completedProbes.reset();state.transientProbeBytes=0;
    }
    static HRESULT createMask(impostor_detail::AtlasState& state,std::string* diagnostic)
    {
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto shader=nativeImpostorMaskShader();
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostic && error)
                diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-impostor-depth24-mask",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-impostor-depth24-mask",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return report(hr);
        const D3D12_ROOT_SIGNATURE_DESC root={0,nullptr,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        hr=state.device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&state.maskRoot)); if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={}; pipeline.pRootSignature=state.maskRoot.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=pipeline.BlendState.RenderTarget[0]; blend.BlendEnable=FALSE;
        blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALPHA;
        pipeline.DepthStencilState.DepthEnable=TRUE;
        pipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_GREATER;
        pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
        pipeline.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
        hr=state.device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&state.maskPipeline));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=state.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&state.maskRtv)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        return state.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&state.maskDsv));
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source,
        std::string* diagnostic=nullptr,const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !source.valid() || (source.sourceAvatar().ready() &&
            !AvatarGraphicsPipeline::validStates(source.sourceAvatar())))
            return E_INVALIDARG;
        bool hasNativePost=false;
        const ImpostorModernSourceNativeInputs* firstNative=nullptr;
        const auto validateNative=[&](const ImpostorModernSourceNativeInputs& binding) {
            if(binding.empty())return true;
            const auto* inputs=binding.gpuInputs();
            if(!binding.valid() || !inputs || !inputs->matchesDevice(device) || !inputs->matches(binding.metadata()) ||
                (binding.completedSpatial() && (!binding.completedResolution() ||
                    binding.completedResolution()->queue.Get()!=queue ||
                    !binding.sourceScopeMatches(source.identity,source.sourceEpoch()) ||
                    !binding.sourceCameraMatches(source.sourceDepthCamera()))) ||
                (firstNative && !firstNative->samePublication(binding)) ||
                (nativeDefaults && (!nativeDefaults->matchesDevice(device) || !nativeDefaults->matches(binding.metadata()))))return false;
            firstNative=&binding;hasNativePost=true;return true;
        };
        for(const auto& post:source.avatarPost) {
            if(post.nativeInputs.empty()) continue;
            if(!source.hasAvatarPost || !validateNative(post.nativeInputs)) {
                if(diagnostic) *diagnostic="impostor-native-default-probe-source-device-or-publication";
                return E_INVALIDARG;
            }
        }
        for(const auto& post:source.materialSource.alphaPost)if(!post.litInputs.nativeInputs.empty() &&
            (source.variant!=ImpostorSourceVariant::Material || !validateNative(post.litInputs.nativeInputs))) {
            if(diagnostic)*diagnostic="impostor-material-native-default-source-device-or-publication";
            return E_INVALIDARG;
        }
        if(nativeDefaults && !hasNativePost) {
            if(diagnostic) *diagnostic="impostor-native-default-probe-without-source-binding";
            return E_INVALIDARG;
        }
        try {
            auto candidate=std::make_shared<impostor_detail::AtlasState>();
            candidate->source=source; candidate->device=device;
            // Unlit/G-buffer-only sources need no probe pixels. Every actual
            // forward probe consumer must carry the completed offscreen seal.
            for(const auto& post:source.avatarPost)
                if(post.avatar.ready() && (post.hasSpatialProbes || (post.hasPbr && post.pbr.probesEnabled)) &&
                    !post.nativeInputs.completedSpatial())candidate->nativeSceneProbeCompatible=false;
            for(const auto& post:source.materialSource.alphaPost)
                if(post.litInputs.enabled && !post.litInputs.nativeInputs.completedSpatial())
                    candidate->nativeSceneProbeCompatible=false;
            if(firstNative && firstNative->completedSpatial())
            {
                if(!candidate->nativeSceneProbeCompatible || !impostorCompletedProbePackedBytes(
                    *firstNative->completedResolution(),candidate->transientProbeBytes))return E_INVALIDARG;
                candidate->completedProbes=std::make_shared<NativeOrdinaryProbeResources>();
                const auto& resolution=*firstNative->completedResolution();
                const auto packed=candidate->completedProbes->create(device,queue,resolution.selection,resolution.elements);
                if(FAILED(packed))return packed;
                candidate->completedSpatialProbeRows=resolution.elements.size();
            }
            for(unsigned pass=0;pass<2;++pass)candidate->nativeProbeRevisions[pass]=source.avatarPost[pass].nativeInputs.empty()?
                source.materialSource.alphaPost[pass].litInputs.nativeInputs.revision():source.avatarPost[pass].nativeInputs.revision();
            if(source.hasAvatarPost && source.avatarPost[0].shadowCasters) {
                auto lease=source.avatarPost[0].shadowBankLease;
                // Existing raw caller inputs still freeze defensively. A sealed
                // collector bank is already immutable and is retained directly.
                if(lease.empty() && !ImpostorDirectionalShadowBankLease::freeze(
                    *source.avatarPost[0].shadowCasters,lease)) return E_OUTOFMEMORY;
                if(!lease.valid() || (!source.avatarPost[0].shadowBankLease.empty() &&
                   lease.snapshot()!=source.avatarPost[0].shadowCasters.get())) return E_INVALIDARG;
                const auto bank=lease.sharedSnapshot();
                for(auto& post:candidate->source.avatarPost) {
                    post.shadowCasters=bank; post.shadowBankLease=lease;
                }
                if(!impostorDirectionalShadowMapBytes(*bank,candidate->transientShadowBytes)) return E_INVALIDARG;
                candidate->directionalShadows=std::make_unique<DirectionalShadowRenderer>();
                const HRESULT shadowHr=candidate->directionalShadows->create(device,*bank,diagnostic);
                if(FAILED(shadowHr)) return shadowHr;
            }
            HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate->deviceIdentity)); if(FAILED(hr)) return hr;
            TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=source.materialPlaneCount()==4;
            hr=candidate->renderer.create(device,queue,config,candidate->source,diagnostic,
                ImpostorSourceSamplingPolicy::Auto,candidate->completedProbes); if(FAILED(hr)) return hr;
            candidate->nativeProbePostPasses=candidate->renderer.nativeDefaultProbePostPasses();
            candidate->nativeProbeMaterialPipelines=candidate->renderer.nativeDefaultProbeMaterialPipelineCount();
            if(source.hasAvatarPost) for(unsigned pass=0;pass<2;++pass) {
                const auto& post=candidate->source.avatarPost[pass];
                if(post.contact.enabled) {
                    D3D12_RESOURCE_DESC depth={}; depth.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    depth.Width=source.sourceExtent().width; depth.Height=source.sourceExtent().height;
                    depth.DepthOrArraySize=depth.MipLevels=1; depth.SampleDesc.Count=1;
                    depth.Format=DXGI_FORMAT_R24G8_TYPELESS; depth.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
                    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
                    hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&depth,
                        D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&candidate->contactDepth[pass]));
                    if(FAILED(hr)) return hr;
                    // Conservative allocation-size telemetry includes hardware
                    // resource alignment, independently from CPU source bytes.
                    const auto allocation=device->GetResourceAllocationInfo(0,1,&depth);
                    if(allocation.SizeInBytes==UINT64_MAX || allocation.SizeInBytes>1024ull*1024 ||
                       candidate->transientContactBytes>2ull*1024*1024-allocation.SizeInBytes) return E_OUTOFMEMORY;
                    candidate->transientContactBytes+=allocation.SizeInBytes;
                }
                auto recorder=std::make_unique<AlphaBlendSceneRecorder>();
                hr=recorder->create(device,post.avatar,post.view,post.lighting,diagnostic,
                    post.hasAtmosphere?&post.atmosphere:nullptr,post.hasPbr?&post.pbr:nullptr,
                    candidate->directionalShadows.get(),post.hasSpatialProbes?&post.spatial:nullptr,
                    AlphaBlendTargetScope::ImpostorAvatarAlpha,post.directionalShadowPermutation,
                    post.directionalShadowPermutation?&post.shadowParameters:nullptr,
                    post.directionalShadowPermutation?&post.shadowScreenResolution:nullptr,
                    post.contact.enabled?&post.contact:nullptr,
                    source.sourceGeometryMetadata(),post.nativeInputs.completedSpatial()?nullptr:post.nativeInputs.gpuInputs(),
                    post.nativeInputs.empty()?nullptr:&post.nativeInputs,
                    post.nativeInputs.completedSpatial()?candidate->completedProbes:nullptr);
                if(FAILED(hr)) return hr;
                if(!post.nativeInputs.empty()) {
                    if(!recorder->nativeDefaultProbes() || recorder->defaultProbeUploadCount()!=0) {
                        if(diagnostic) *diagnostic="impostor-native-default-probe-not-bound";
                        return E_INVALIDARG;
                    }
                    ++candidate->nativeProbePostPasses;
                }
                candidate->avatarPost[pass]=std::move(recorder);
            }
            hr=createMask(*candidate,diagnostic); if(FAILED(hr)) return hr;
            m=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    HRESULT record()
    {
        if(!m || m->poisoned || m->recorded || m->submitted) return E_UNEXPECTED;
        HRESULT hr=m->renderer.record(m->source);
        if(FAILED(hr)) { m->poisoned=m->renderer.poisoned(); return hr; }
        auto* list=m->renderer.readbackCommands();
        if(!list) { m->poisoned=true; return E_UNEXPECTED; }
        for(unsigned plane=0;plane<m->source.materialPlaneCount();++plane) m->colors[plane]=m->renderer.output(plane);
        m->depth=m->renderer.depthOutput(); m->geometry=m->renderer.geometryMetadataOutput();
        m->completion=m->renderer.completionFence();
        m->completionValue=m->renderer.recordingValue();
        if(!m->colors[0] || !m->colors[1] || !m->colors[2] || !m->depth || !m->completion || !m->completionValue ||
           ((m->source.sourceGeometryMetadata())!=bool(m->geometry)))
            { m->poisoned=true; return E_UNEXPECTED; }
        if(m->source.materialPlaneCount()==4 && !m->colors[3]) { m->poisoned=true; return E_UNEXPECTED; }
        if(m->directionalShadows) {
            // Producer map recording and every post consumer share this exact
            // list and this atlas fence; no external shadow ticket or wait.
            hr=m->directionalShadows->record(list);
            if(FAILED(hr)) { m->poisoned=true; return hr; }
        }
        if(m->source.hasAvatarPost) {
            // The corrected source eye pass routes only output0. Replay both
            // actual captured invocations in order, rounding into RGBA8 at
            // each physical draw and sharing the original D24 coverage.
            transition(list,m->colors[0].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
            if(m->geometry) transition(list,m->geometry.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            for(unsigned pass=0;pass<2;++pass) {
                if(!m->avatarPost[pass]) { m->poisoned=true; return E_UNEXPECTED; }
                if(m->source.avatarPost[pass].contact.enabled) {
                    if(!m->contactDepth[pass]) { m->poisoned=true; return E_UNEXPECTED; }
                    // Snapshot just before this invocation: pass0 may genuinely
                    // write source depth, so pass1 receives a new immutable copy.
                    transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    list->CopyResource(m->contactDepth[pass].Get(),m->depth.Get());
                    transition(list,m->contactDepth[pass].Get(),D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
                }
                hr=m->avatarPost[pass]->record(list,m->colors[0].Get(),m->depth.Get(),
                    m->source.sourceExtent().width,m->source.sourceExtent().height,m->contactDepth[pass].Get(),m->geometry.Get());
                if(FAILED(hr)) { m->poisoned=true; return hr; }
            }
            transition(list,m->colors[0].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            if(m->geometry) transition(list,m->geometry.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        const auto rtv=m->maskRtv->GetCPUDescriptorHandleForHeapStart();
        const auto dsv=m->maskDsv->GetCPUDescriptorHandleForHeapStart();
        m->device->CreateRenderTargetView(m->colors[0].Get(),nullptr,rtv);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
        depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        depthView.Flags=D3D12_DSV_FLAG_READ_ONLY_DEPTH|D3D12_DSV_FLAG_READ_ONLY_STENCIL;
        m->device->CreateDepthStencilView(m->depth.Get(),&depthView,dsv);
        transition(list,m->colors[0].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_READ);
        list->SetGraphicsRootSignature(m->maskRoot.Get()); list->SetPipelineState(m->maskPipeline.Get());
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
        transition(list,m->colors[0].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        for(unsigned plane=1;plane<m->source.materialPlaneCount();++plane)
            transition(list,m->colors[plane].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,m->depth.Get(),D3D12_RESOURCE_STATE_DEPTH_READ,m->source.sourceDepthCamera().enabled?
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(m->geometry) transition(list,m->geometry.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m->recorded=true; return S_OK;
    }
    // Diagnostics may append copies before submit. Color planes are in
    // PIXEL_SHADER_RESOURCE: transition to COPY_SOURCE and back around a copy.
    // D24 depth uses depthOutputState(); depth-enabled immutable leases publish
    // it shader-readable. Diagnostics transition around copies and restore it.
    ID3D12GraphicsCommandList* readbackCommands() const {
        return m && m->recorded && !m->poisoned?m->renderer.readbackCommands():nullptr;
    }
    ID3D12Resource* output(unsigned plane) const {
        return m && m->recorded && !m->poisoned && plane<m->source.materialPlaneCount()?m->colors[plane].Get():nullptr;
    }
    ID3D12Resource* depthOutput() const { return m && m->recorded && !m->poisoned?m->depth.Get():nullptr; }
    D3D12_RESOURCE_STATES depthOutputState() const {
        return m && m->source.sourceDepthCamera().enabled?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_SOURCE;
    }
    bool poisoned() const { return m && (m->poisoned || m->renderer.poisoned()); }
    float sourceRasterViewport() const { return m?m->renderer.sourceRasterViewport():0.f; }
    ImpostorAvatarRasterMode sourceRasterMode() const { return m?m->renderer.sourceRasterMode():ImpostorAvatarRasterMode::Disabled; }
    bool sourceYMirrored() const { return m && m->renderer.sourceYMirrored(); }
    ImpostorSourceSamplingPolicy samplingPolicy() const {
        return m?m->renderer.samplingPolicy():ImpostorSourceSamplingPolicy::CanonicalReference;
    }
    const std::string& pixelShaderSource() const {
        static const std::string empty; return m?m->renderer.pixelShaderSource():empty;
    }
    ID3DBlob* pixelShaderBytecode() const { return m?m->renderer.pixelShaderBytecode():nullptr; }
    std::uint64_t transientProbeBytes() const { return m?m->transientProbeBytes:0; }
    std::uint64_t transientShadowBytes() const { return m?m->transientShadowBytes:0; }
    std::uint64_t transientContactBytes() const { return m?m->transientContactBytes:0; }
    HRESULT submit() {
        if(!m || m->poisoned || !m->recorded || m->submitted) return E_UNEXPECTED;
        const HRESULT hr=m->renderer.submit();
        if(FAILED(hr)) { m->poisoned=true; return hr; }
        m->recorded=false; m->submitted=true; return S_OK;
    }
    HRESULT ready() {
        if(!m || m->poisoned || !m->submitted || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->renderer.ready();
        if(SUCCEEDED(hr)) { m->retired=true; retireSourceShadows(*m); }
        else if(m->renderer.poisoned()) m->poisoned=true;
        return hr;
    }
    HRESULT wait(DWORD timeout=5000) {
        if(!m || m->poisoned || !m->submitted || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->renderer.wait(timeout);
        if(SUCCEEDED(hr)) { m->retired=true; retireSourceShadows(*m); }
        else if(m->renderer.poisoned()) m->poisoned=true;
        return hr;
    }
    NativeImpostorAtlasImage image() const {
        NativeImpostorAtlasImage result;
        if(m && m->retired && !m->poisoned) result=NativeImpostorAtlasImage(m);
        return result.valid()?result:NativeImpostorAtlasImage{};
    }
};
}
