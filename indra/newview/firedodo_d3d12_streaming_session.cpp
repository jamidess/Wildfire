// <FS:Firedodo>
// firedodo_d3d12_streaming_session.cpp
// D3D12 Native Texture/Geometry Streaming, Continuous World Session, and pure D3D12 frame orchestration.

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"

bool FiredodoRenderBridge::nativeTextureStreamingRequested() const
{
    static LLCachedControl<bool> enabled(gSavedSettings,"RenderD3D12TextureStreaming",false);
    return enabled();
}

U64 FiredodoRenderBridge::nativeTextureStreamingEpoch() const
{
    return mNativeImpostorBackendEpoch;
}

firedodo_native::NativeOnceResult FiredodoRenderBridge::queueNativeTextureOnce(
    firedodo_native::RetainedOnceKey key,U64 start,U64 deadline,std::size_t selectedSourceDrawCount,
    const firedodo_native::GrassSnapshot& source,const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lighting)
{
    using namespace firedodo_native;
    if(mNativeRetainedGrassOnce || !key.valid() || !nativeTextureStreamingRequested() ||
        mNativeCopyTextureClosing || mNativeCopyTextureFailed || mGpuBudgetDeviceLost ||
        mNativeImpostorBackendShutdownRequested || key.deviceEpoch!=mNativeImpostorBackendEpoch ||
        !mD3D12Device || !mD3D12Queue || !mNativeCopyTextureCache ||
        (key.kind==NativeOnceKind::Simple?nativeTerrainSkyPresentationIncludesSimple():
            nativeTerrainSkyPresentationIncludesGrass())) return NativeOnceResult::Failed;
    try
    {
        if(!ensureNativeGeometryCache()) return NativeOnceResult::Failed;
        auto candidate=std::make_unique<NativeRetainedGrassOnceOwner>();
        candidate->key=key; candidate->device=mD3D12Device; candidate->queue=mD3D12Queue;
        candidate->cacheInstallSerial=mNativeCopyCacheInstallSerial;
        candidate->sourceFrame=source.identity().frame;
        static LLCachedControl<bool> generateMips(gSavedSettings,"RenderExperimentalD3D12NativeOnceMipGeneration",false);
        candidate->textureMipGeneration=generateMips();
        static LLCachedControl<bool> sampleMips(gSavedSettings,"RenderExperimentalD3D12NativeOnceMipSampling",false);
        candidate->textureMipSampling=sampleMips();
        NativeFinalizedOnceTextureConfig textureConfig;
        textureConfig.samplingPolicy=candidate->textureMipSampling?NativeFinalizedSamplingPolicy::GeneratedTrilinear:
            NativeFinalizedSamplingPolicy::PreserveCaptured;
        static LLCachedControl<bool> reuseCopy(gSavedSettings,"RenderExperimentalD3D12NativeOnceReuseCopySource",false);
        candidate->reuseCopySource=reuseCopy();
        static LLCachedControl<bool> reuseMip(gSavedSettings,"RenderExperimentalD3D12NativeOnceReuseMipOutput",false);
        candidate->reuseMipOutput=reuseMip();
        textureConfig.reuseCompletedOutputs=candidate->reuseMipOutput;
        textureConfig.sourceMode=candidate->reuseCopySource?NativeFinalizedOnceTextureSource::PublishedCopy:
            NativeFinalizedOnceTextureSource::FrozenCpu;
        if(gViewerWindow)
        {
            candidate->windowWidth=gViewerWindow->getWindowWidthRaw();
            candidate->windowHeight=gViewerWindow->getWindowHeightRaw();
        }
        const HRESULT accepted=candidate->job.accept(static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),
            *static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache),ViewerTextureInbox::instance(),
            key,start,LLFrameTimer::getFrameCount(),deadline,selectedSourceDrawCount,source,view,lighting,
            static_cast<GrassGeometryCache*>(mNativeGeometryCache),candidate->textureMipGeneration,&textureConfig);
        if(accepted!=S_OK)
        {
            LL_WARNS("Firedodo")<<"NativeGeometryOnce REJECT request="<<key.requestId
                <<" owner="<<key.ownerId<<" backend="<<key.deviceEpoch
                <<" textureMipGeneration="<<candidate->textureMipGeneration
                <<" textureMipSampling="<<candidate->textureMipSampling
                <<" reuseCopySource="<<candidate->reuseCopySource
                <<" reuseMipOutput="<<candidate->reuseMipOutput
                <<" failureHr=0x"<<std::hex<<static_cast<U32>(accepted)<<std::dec
                <<" phase="<<retainedOncePhaseName(candidate->job.stats().phase)<<LL_ENDL;
            // Creation can retain uncertain owners even though admission failed.
            if(candidate->job.created()) { candidate->retiring=true; mNativeRetainedGrassOnce=candidate.release(); }
            return NativeOnceResult::Failed;
        }
        const bool textureMipGeneration=candidate->textureMipGeneration;
        const bool textureMipSampling=candidate->textureMipSampling;
        const bool reuseCopySource=candidate->reuseCopySource;
        const bool reuseMipOutput=candidate->reuseMipOutput;
        mNativeRetainedGrassOnce=candidate.release();
        LL_INFOS("Firedodo")<<"NativeGeometryOnce ACCEPT request="<<key.requestId
            <<" owner="<<key.ownerId<<" backend="<<key.deviceEpoch
            <<" kind="<<(key.kind==NativeOnceKind::Simple?"Simple":"Grass")
            <<" frozenFrame="<<source.identity().frame<<" deadline="<<deadline
            <<" selectedSourceDraws="<<selectedSourceDrawCount<<" nativeDraws="<<source.draws().size()
            <<" textures="<<source.textures().size()
            <<" earlyTextureLeases="<<(!textureMipGeneration)
            <<" textureMipGeneration="<<textureMipGeneration
            <<" textureMipSampling="<<textureMipSampling
            <<" reuseCopySource="<<reuseCopySource
            <<" reuseMipOutput="<<reuseMipOutput
            <<" diagnosticPacket=1 fullSceneComplete=0"<<LL_ENDL;
        return NativeOnceResult::Pending;
    }
    catch(const std::exception&)
    {
        LL_WARNS("Firedodo")<<"NativeGeometryOnce admission allocation failed."<<LL_ENDL;
        return NativeOnceResult::Failed;
    }
}

firedodo_native::NativeOnceResult FiredodoRenderBridge::nativeTextureOnceResult(
    firedodo_native::RetainedOnceKey key) const
{
    const auto* owner=static_cast<NativeRetainedGrassOnceOwner*>(mNativeRetainedGrassOnce);
    if(!owner || owner->key!=key) return firedodo_native::NativeOnceResult::Inactive;
    if(owner->retiring) return firedodo_native::NativeOnceResult::Failed;
    return owner->job.result();
}

void FiredodoRenderBridge::cancelNativeTextureOnce(firedodo_native::RetainedOnceKey key)
{
    auto* owner=static_cast<NativeRetainedGrassOnceOwner*>(mNativeRetainedGrassOnce);
    if(!owner || owner->key!=key) return;
    owner->retiring=true;
    (void)releaseNativeTextureOnce();
}

static void clearD3D12LiveGeometryMemoCache() noexcept;
static void shutdownD3D12MultiCorePoolIfStopping(bool stopping) noexcept;

void FiredodoRenderBridge::resetNativeWorldObjectRegistry() noexcept
{
    clearD3D12LiveGeometryMemoCache();
    auto* owner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    if(!owner) return;
    owner->registry.resetKeepSerials();
    owner->epochInitialized=false;
}

firedodo_native::WorldObjectRegistryTelemetry FiredodoRenderBridge::nativeWorldObjectRegistryTelemetry() const noexcept
{
    const auto* owner=static_cast<const NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    return owner?owner->registry.telemetry():firedodo_native::WorldObjectRegistryTelemetry{};
}

bool FiredodoRenderBridge::resolveNativeWorldDrawGeometry(
    const firedodo_native::ViewerWorldDrawIdentityDescriptor& descriptor,
    const std::vector<firedodo_native::GrassVertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const std::array<float,16>& modelMatrix,
    const std::array<float,16>& textureMatrix,
    const std::vector<std::array<float,12>>* skinJoints,
    float alphaCutoff,
    bool skinned,
    U64& outResourceId,
    U64& outContentRevision,
    firedodo_native::WorldObjectRegistryMutationReceipt* outReceipt) noexcept
{
    outResourceId=1;
    outContentRevision=1;
    if(outReceipt) *outReceipt={};
    try
    {
        auto* owner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
        if(!owner)
        {
            owner=new(std::nothrow) NativeBridgeWorldObjectRegistryOwner();
            if(!owner || !owner->registry.valid())
            {
                delete owner;
                return false;
            }
            mNativeWorldObjectRegistry=owner;
        }
        const U64 effectiveEpoch=descriptor.backendEpoch?descriptor.backendEpoch:mNativeImpostorBackendEpoch;
        if(!owner->epochInitialized || owner->backendEpoch!=effectiveEpoch)
        {
            if(owner->epochInitialized)
                owner->registry.resetKeepSerials();
            owner->backendEpoch=effectiveEpoch;
            owner->epochInitialized=true;
        }
        firedodo_native::Id resolvedBuffer=0;
        std::uint64_t resolvedRevision=0;
        firedodo_native::WorldObjectRegistryMutationReceipt localReceipt{};
        if(!owner->registry.observeViewerPoolDraw(descriptor,vertices,indices,modelMatrix,textureMatrix,
            skinJoints,alphaCutoff,skinned,resolvedBuffer,resolvedRevision,&localReceipt))
        {
            if(outReceipt) *outReceipt=localReceipt;
            return false;
        }
        if(outReceipt) *outReceipt=localReceipt;
        if(auto* cwBridge=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        {
            if(cwBridge->valid() && cwBridge->deviceEpoch()==effectiveEpoch)
                (void)cwBridge->observeRegistryMutation(owner->registry,localReceipt,descriptor.frame);
        }
        outResourceId=resolvedBuffer;
        outContentRevision=resolvedRevision;
        return true;
    }
    catch(...)
    {
        outResourceId=1;
        outContentRevision=1;
        if(outReceipt) *outReceipt={};
        return false;
    }
}

bool FiredodoRenderBridge::ensureNativeContinuousWorldBridge() noexcept
{
    try
    {
        if(mNativeCopyTextureClosing || mNativeCopyTextureFailed ||
            mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested)
        {
            return false;
        }
        if(!mD3D12Device && !initD3D12Backend())
            return false;
        auto* device=static_cast<ID3D12Device*>(mD3D12Device);
        if(!device || !mNativeImpostorBackendEpoch)
            return false;

        auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
        if(!owner)
        {
            owner=new(std::nothrow) firedodo_native::NativeContinuousWorldBridgeCoordinator();
            if(!owner) return false;
            mNativeContinuousWorldBridge=owner;
        }
        if(owner->poisoned())
            return false;

        const bool wasValid = owner->valid() &&
                              owner->device() == device &&
                              owner->deviceEpoch() == mNativeImpostorBackendEpoch;
        if(wasValid)
        {
            return true;
        }

        firedodo_native::NativeContinuousWorldBridgeConfig cfg{};
        cfg.assetBudget = {64ull * 1024ull * 1024ull, 32ull * 1024ull * 1024ull, 256u};
        cfg.arenaBudget = {16ull * 1024ull * 1024ull, 4ull * 1024ull * 1024ull, 16384u, 2048u};
        cfg.copyGeometry.maxJobsPerFrame = 16u;
        cfg.copyGeometry.maxPayloadBytesPerFrame = 32ull * 1024ull * 1024ull;
        cfg.copyGeometry.cache.maxEntries = 32;
        cfg.copyGeometry.cache.maxPendingJobs = 16;
        cfg.copyGeometry.cache.copy.slotCount = 16;
        cfg.copyGeometry.cache.copy.maxVersions = 64;
        cfg.updateBudget.maxTextureUploadsPerTick = 8u;
        cfg.updateBudget.maxBufferUploadsPerTick = 16u;
        cfg.updateBudget.maxUploadBytesPerTick = 16ull * 1024ull * 1024ull;
        cfg.updateBudget.maxAuxiliaryPassesPerTick = 4u;
        cfg.updateBudget.maxPendingUpdateQueueDepth = 128u;
        const HRESULT hr=owner->initialize(device,mNativeImpostorBackendEpoch,cfg);
        if(hr!=S_OK)
        {
            if(!owner->poisoned() && owner->closeNonBlocking()==S_OK)
            {
                delete owner;
                mNativeContinuousWorldBridge=nullptr;
            }
            return false;
        }

        owner->setF8WindowsReleaseProfileEnabled(true);
        owner->recordF8StartupBegin();

        if(const auto* regOwner=static_cast<const NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry))
        {
            if(regOwner->epochInitialized && regOwner->backendEpoch==mNativeImpostorBackendEpoch)
                (void)owner->syncRegistryState(regOwner->registry,LLFrameTimer::getFrameCount());
        }
        return true;
    }
    catch(...)
    {
        return false;
    }
}

static U64 sContinuousWorldPumpSeq = 0;

void FiredodoRenderBridge::pumpNativeContinuousWorldStreaming() noexcept
{
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner) return;
    if(mNativeCopyTextureClosing || mNativeCopyTextureFailed ||
        mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested ||
        owner->device()!=mD3D12Device || owner->deviceEpoch()!=mNativeImpostorBackendEpoch)
    {
        (void)releaseNativeContinuousWorldBridge();
        return;
    }
    sContinuousWorldPumpSeq = std::max<U64>(sContinuousWorldPumpSeq + 1u, static_cast<U64>(LLFrameTimer::getFrameCount()));
    (void)owner->pumpFrameNonBlocking(sContinuousWorldPumpSeq);
}

bool FiredodoRenderBridge::releaseNativeContinuousWorldBridge() noexcept
{
    clearD3D12LiveGeometryMemoCache();
    shutdownD3D12MultiCorePoolIfStopping(mNativeImpostorBackendShutdownRequested);
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner) return true;
    owner->recordF8CleanShutdown();
    const HRESULT closed=owner->closeNonBlocking();
    if(closed!=S_OK) return false;
    delete owner;
    mNativeContinuousWorldBridge=nullptr;
    return true;
}

firedodo_native::NativeContinuousWorldBridgeTelemetry FiredodoRenderBridge::nativeContinuousWorldBridgeTelemetry() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->telemetry():firedodo_native::NativeContinuousWorldBridgeTelemetry{};
}

void FiredodoRenderBridge::setNativeF4aWorldProfileEnabled(bool enabled) noexcept
{
    if(enabled && !mNativeContinuousWorldBridge)
        (void)ensureNativeContinuousWorldBridge();
    if(auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        owner->setF4aWorldProfileEnabled(enabled);
}

bool FiredodoRenderBridge::isNativeF4aWorldProfileEnabled() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner && owner->isF4aWorldProfileEnabled();
}

firedodo_native::NativeF4aHandoffTelemetry FiredodoRenderBridge::nativeF4aWorldHandoffTelemetry() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f4aTelemetry():firedodo_native::NativeF4aHandoffTelemetry{};
}

firedodo_native::NativeF4aTickReceipt FiredodoRenderBridge::executeNativeF4aWorldProfileTick(
    const firedodo_native::NativeF4aExecutionRequest& request) noexcept
{
    firedodo_native::NativeF4aTickReceipt receipt{};
    if(!ensureNativeContinuousWorldBridge())
    {
        receipt.check=firedodo_native::NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
        receipt.requiresFullHybridGlPath=true;
        return receipt;
    }
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
    {
        receipt.check=firedodo_native::NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
        receipt.requiresFullHybridGlPath=true;
        return receipt;
    }
    auto* regOwner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    firedodo_native::NativeWorldObjectRegistry* registry=
        (regOwner && regOwner->epochInitialized && regOwner->backendEpoch==mNativeImpostorBackendEpoch)
            ? &regOwner->registry
            : nullptr;
    return owner->executeF4aWorldProfileTick(registry,request);
}

void FiredodoRenderBridge::setNativeF4bFullWorldProfileEnabled(bool enabled) noexcept
{
    if(enabled && !mNativeContinuousWorldBridge)
        (void)ensureNativeContinuousWorldBridge();
    if(auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        owner->setF4bFullWorldProfileEnabled(enabled);
}

bool FiredodoRenderBridge::isNativeF4bFullWorldProfileEnabled() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner && owner->isF4bFullWorldProfileEnabled();
}

firedodo_native::NativeF4bHandoffAndSourceTelemetry FiredodoRenderBridge::nativeF4bFullWorldTelemetry() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f4bTelemetry():firedodo_native::NativeF4bHandoffAndSourceTelemetry{};
}

bool FiredodoRenderBridge::enqueueNativeF4bInWorldMediaSurfaceUpdate(
    const firedodo_native::NativeF4bInWorldMediaFrame& mediaFrame,
    std::uint64_t submittedAtFrame) noexcept
{
    if(!ensureNativeContinuousWorldBridge())
        return false;
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
        return false;
    try
    {
        return owner->enqueueInWorldMediaSurfaceUpdate(mediaFrame,submittedAtFrame);
    }
    catch(...)
    {
        return false;
    }
}

firedodo_native::NativeF4bTickReceipt FiredodoRenderBridge::executeNativeF4bFullWorldProfileTick(
    const firedodo_native::NativeF4bExecutionRequest& request) noexcept
{
    firedodo_native::NativeF4bTickReceipt receipt{};
    if(!ensureNativeContinuousWorldBridge())
    {
        receipt.profileCheck=firedodo_native::NativeF4bProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
    {
        receipt.profileCheck=firedodo_native::NativeF4bProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* regOwner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    firedodo_native::NativeWorldObjectRegistry* registry=
        (regOwner && regOwner->epochInitialized && regOwner->backendEpoch==mNativeImpostorBackendEpoch)
            ? &regOwner->registry
            : nullptr;
    return owner->executeF4bFullWorldProfileTick(registry,request);
}

void FiredodoRenderBridge::setNativeF4cSessionProfileEnabled(bool enabled) noexcept
{
    if(enabled && !mNativeContinuousWorldBridge)
        (void)ensureNativeContinuousWorldBridge();
    if(auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        owner->setF4cNativeSessionProfileEnabled(enabled);
}

bool FiredodoRenderBridge::isNativeF4cSessionProfileEnabled() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner && owner->isF4cNativeSessionProfileEnabled();
}

firedodo_native::NativeF4cSessionTelemetry FiredodoRenderBridge::nativeF4cSessionTelemetry() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f4cTelemetry():firedodo_native::NativeF4cSessionTelemetry{};
}

bool FiredodoRenderBridge::shouldSuppressLegacyGlSwapBuffersForF4c() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner && owner->shouldSuppressLegacyGlSwapBuffers();
}

bool FiredodoRenderBridge::enqueueNativeF4cUiWebMediaFrame(
    const firedodo_native::NativeWebMediaFramePacket& mediaPacket) noexcept
{
    if(!ensureNativeContinuousWorldBridge())
        return false;
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
        return false;
    try
    {
        return owner->enqueueF4cUiWebMediaFrame(mediaPacket);
    }
    catch(...)
    {
        return false;
    }
}

firedodo_native::NativeF4cTickReceipt FiredodoRenderBridge::executeNativeF4cSessionTick(
    const firedodo_native::NativeF4cExecutionRequest& request) noexcept
{
    firedodo_native::NativeF4cTickReceipt receipt{};
    if(!ensureNativeContinuousWorldBridge())
    {
        receipt.profileCheck=firedodo_native::NativeF4cProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
    {
        receipt.profileCheck=firedodo_native::NativeF4cProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* regOwner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    firedodo_native::NativeWorldObjectRegistry* registry=
        (regOwner && regOwner->epochInitialized && regOwner->backendEpoch==mNativeImpostorBackendEpoch)
            ? &regOwner->registry
            : nullptr;
    return owner->executeF4cNativeSessionTick(registry,request);
}

void FiredodoRenderBridge::setNativeF8WindowsReleaseProfileEnabled(bool enabled) noexcept
{
    if(enabled && !mNativeContinuousWorldBridge)
        (void)ensureNativeContinuousWorldBridge();
    if(auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        owner->setF8WindowsReleaseProfileEnabled(enabled);
}

bool FiredodoRenderBridge::isNativeF8WindowsReleaseProfileEnabled() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner && owner->isF8WindowsReleaseProfileEnabled();
}

void FiredodoRenderBridge::setNativeF8BackendModePreference(
    firedodo_native::NativeF8BackendModePreference preference) noexcept
{
    if(!mNativeContinuousWorldBridge)
        (void)ensureNativeContinuousWorldBridge();
    if(auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge))
        owner->setF8BackendModePreference(preference);
}

firedodo_native::NativeF8BackendModePreference FiredodoRenderBridge::nativeF8BackendModePreference() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f8BackendModePreference():firedodo_native::NativeF8BackendModePreference::Automatic;
}

firedodo_native::NativeF8ResolvedBackend FiredodoRenderBridge::nativeF8ResolvedBackend() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f8ResolvedBackend():firedodo_native::NativeF8ResolvedBackend::CompatibilityOpenGL;
}

firedodo_native::NativeF8WindowsReleaseTelemetry FiredodoRenderBridge::nativeF8WindowsReleaseTelemetry() const noexcept
{
    const auto* owner=static_cast<const firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    return owner?owner->f8Telemetry():firedodo_native::NativeF8WindowsReleaseTelemetry{};
}

firedodo_native::NativeF8TickReceipt FiredodoRenderBridge::executeNativeF8WindowsReleaseSessionTick(
    const firedodo_native::NativeF8ExecutionRequest& request) noexcept
{
    firedodo_native::NativeF8TickReceipt receipt{};
    if(!ensureNativeContinuousWorldBridge())
    {
        receipt.profileCheck=firedodo_native::NativeF8ProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* owner=static_cast<firedodo_native::NativeContinuousWorldBridgeCoordinator*>(mNativeContinuousWorldBridge);
    if(!owner)
    {
        receipt.profileCheck=firedodo_native::NativeF8ProfileCheck::RejectedBridgeUnavailable;
        return receipt;
    }
    auto* regOwner=static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    firedodo_native::NativeWorldObjectRegistry* registry=
        (regOwner && regOwner->epochInitialized && regOwner->backendEpoch==mNativeImpostorBackendEpoch)
            ? &regOwner->registry
            : nullptr;
    return owner->executeF8WindowsReleaseSessionTick(registry,request);
}

// Shared only by the explicit Once path. Geometry contents, not GL buffer
// addresses or frame counters, determine reuse inside the packet cache.
bool FiredodoRenderBridge::ensureNativeGeometryCache()
{
    using namespace firedodo_native;
    auto* cache=static_cast<GrassGeometryCache*>(mNativeGeometryCache);
    auto* queue=static_cast<ID3D12CommandQueue*>(mD3D12Queue);
    if(cache) return cache->frameDriven() && cache->deviceEpoch()==mNativeImpostorBackendEpoch && cache->matchesConsumerQueue(queue);
    if(!mD3D12Device || !queue || !mNativeCopyTextureCache || mNativeCopyTextureClosing ||
        mNativeCopyTextureFailed || mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested) return false;
    auto candidate=std::make_unique<GrassGeometryCache>();
    HRESULT hr=candidate->create(static_cast<ID3D12Device*>(mD3D12Device),queue,mNativeImpostorBackendEpoch,
        GrassGeometryCache::defaultConfig(),GrassGeometryProgressMode::CallerFrameBudget);
    if(hr==S_OK)
    {
        // Consume the empty creation frame before publishing the cache. A
        // second beginFrame in this same LL-frame must not admit late capture.
        const HRESULT primed=candidate->advanceFrame(static_cast<U32>(LLFrameTimer::getFrameCount()),0,0);
        if(FAILED(primed) && primed!=E_PENDING)hr=primed;
    }
    if(hr!=S_OK)
    {
        // An uncertain failed creation retains the entire cache/device owner.
        if(candidate->closeNonBlocking()!=S_OK) mNativeGeometryCache=candidate.release();
        return false;
    }
    mNativeGeometryCache=candidate.release();
    return true;
}

// Admission belongs to the frame loop. Capture/lookup later in this frame
// cannot start another geometry upload; a newly captured packet waits a frame.
void FiredodoRenderBridge::pumpNativeGeometryStreaming()
{
    using namespace firedodo_native;
    if(!mNativeGeometryCache || !nativeTextureStreamingRequested() || mNativeCopyTextureClosing ||
        mNativeCopyTextureFailed || mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested) return;
    auto* cache=static_cast<GrassGeometryCache*>(mNativeGeometryCache);
    const HRESULT known=cache->failureReason();
    if(FAILED(known)){mNativeCopyTextureFailed=true;return;}
    // One job and the full default 12 MiB staging slot. A legal packet can
    // always fit an otherwise empty frame; this is payload, not resident VRAM.
    const HRESULT hr=cache->advanceFrame(static_cast<U32>(LLFrameTimer::getFrameCount()),1,12ull*1024*1024);
    if(FAILED(hr) && hr!=E_PENDING)
    {
        const HRESULT failure=cache->failureReason(); // Pure latch after possible execution.
        if(SUCCEEDED(failure) && hr==E_OUTOFMEMORY)
        {
            LL_WARNS_ONCE("Firedodo") << "NativeGeometryFrame allocation deferred; next frame may recover owned work" << LL_ENDL;
            return; // The consumed frame quota is never refunded or retried here.
        }
        mNativeCopyTextureFailed=true;
        LL_WARNS_ONCE("Firedodo") << "NativeGeometryFrame pump failed; owners retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
    }
}

// Jobs own frozen packets/bindings. Their retirement precedes the shared cache
// and the existing texture-cache/device shutdown continuation.
bool FiredodoRenderBridge::releaseNativeGeometryCache()
{
    if(mNativeRetainedGrassOnce) return false;
    auto* cache=static_cast<firedodo_native::GrassGeometryCache*>(mNativeGeometryCache);
    if(!cache) return true;
    if(cache->closeNonBlocking()!=S_OK) return false;
    delete cache; mNativeGeometryCache=nullptr;
    return true;
}

bool FiredodoRenderBridge::releaseNativeTextureOnce()
{
    auto* owner=static_cast<NativeRetainedGrassOnceOwner*>(mNativeRetainedGrassOnce);
    if(!owner) return true;
    owner->retiring=true;
    const HRESULT closed=owner->job.closeNonBlocking();
    if(closed!=S_OK) return false;
    delete owner; mNativeRetainedGrassOnce=nullptr; return true;
}

void FiredodoRenderBridge::pumpNativeTextureOnce()
{
    using namespace firedodo_native;
    auto* owner=static_cast<NativeRetainedGrassOnceOwner*>(mNativeRetainedGrassOnce);
    if(!owner) return;
    const U64 frame=LLFrameTimer::getFrameCount();
    if(frame==owner->lastFrame) return;
    owner->lastFrame=frame;
    if(!nativeTextureStreamingRequested() || mNativeCopyTextureClosing || mNativeCopyTextureFailed ||
        mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested ||
        owner->key.deviceEpoch!=mNativeImpostorBackendEpoch || owner->device!=mD3D12Device ||
        owner->queue!=mD3D12Queue || owner->cacheInstallSerial!=mNativeCopyCacheInstallSerial ||
        (owner->key.kind==NativeOnceKind::Simple?nativeTerrainSkyPresentationIncludesSimple():
            nativeTerrainSkyPresentationIncludesGrass()) ||
        (gViewerWindow && (owner->windowWidth!=gViewerWindow->getWindowWidthRaw() ||
            owner->windowHeight!=gViewerWindow->getWindowHeightRaw()))) owner->retiring=true;
    if(owner->retiring) { (void)releaseNativeTextureOnce(); return; }
    const auto result=owner->job.poll(owner->key,mNativeImpostorBackendEpoch,frame);
    if(result!=owner->logged && result!=NativeOnceResult::Pending)
    {
        owner->logged=result;
        // Copy CPU diagnostics before nonblocking retirement can release this owner.
        const auto stats=owner->job.stats();
        const auto* request=owner->job.request();
        const auto* source=request?request->source():nullptr;
        const auto* firstTexture=source && !source->textures().empty()?&source->textures().front():nullptr;
        LL_INFOS("Firedodo")<<"NativeGeometryOnce "<<(result==NativeOnceResult::Submitted?"PASS":"FAIL")
            <<" request="<<owner->key.requestId<<" owner="<<owner->key.ownerId
            <<" backend="<<owner->key.deviceEpoch
            <<" kind="<<(owner->key.kind==NativeOnceKind::Simple?"Simple":"Grass")
            <<" frozenFrame="<<owner->sourceFrame<<" observedFrame="<<frame
            <<" textureMipGeneration="<<owner->textureMipGeneration
            <<" textureMipSampling="<<owner->textureMipSampling
            <<" reuseCopySource="<<owner->reuseCopySource
            <<" reuseMipOutput="<<owner->reuseMipOutput
            <<" nativeSubmission="<<(result==NativeOnceResult::Submitted)
            <<" diagnosticPacket=1 fullSceneComplete=0 GLReadback=0"<<LL_ENDL;
        LL_INFOS("Firedodo")<<"NativeGeometryOnceDiag v=1 request="<<owner->key.requestId
            <<" owner="<<owner->key.ownerId<<" backend="<<owner->key.deviceEpoch
            <<" kind="<<(owner->key.kind==NativeOnceKind::Simple?"Simple":"Grass")
            <<" phase="<<retainedOncePhaseName(stats.phase)
            <<" failureRecorded="<<stats.failureRecorded
            <<" failurePhase="<<retainedOncePhaseName(stats.failurePhase)
            <<" failurePlane="<<retainedOncePlaneName(stats.failurePlane)
            <<" failureHr=0x"<<std::hex<<static_cast<U32>(stats.failure)
            <<" firstFailureHr=0x"<<static_cast<U32>(stats.failureHRESULT)<<std::dec
            <<" rasterSubmitAttempted="<<stats.rasterSubmitAttempted
            <<" gbufferSubmitted="<<stats.gbufferSubmitted<<" gbufferVerified="<<stats.gbufferVerified
            <<" textureMipsRequested="<<stats.textureMipsRequested<<" textureMipsPrepared="<<stats.textureMipsPrepared
            <<" textureSamplingPolicy="<<static_cast<unsigned>(stats.textureSamplingPolicy)
            <<" textureSourceMode="<<static_cast<unsigned>(stats.textureSourceMode)
            <<" textureMemoRequested="<<stats.textureMemoRequested
            <<" lightingRequested="<<stats.lightingRequested
            <<" lightingSubmitAttempted="<<stats.lightingSubmitAttempted
            <<" lightingSubmitted="<<stats.lightingSubmitted<<" lightingVerified="<<stats.lightingVerified
            <<" readbacksVerified="<<stats.readbacksVerified
            <<" coveragePlane="<<retainedOncePlaneName(stats.rasterCoveragePlane)
            <<" coveragePixels="<<stats.rasterCoveragePixels
            <<" diffuseZeroAlphaPixels="<<stats.diffuseZeroAlphaPixels
            <<" normalMaterialAlphaPixels="<<stats.normalMaterialAlphaPixels
            <<" depthActivePixels="<<stats.depthActivePixels
            <<" lightingZeroAlphaPixels="<<stats.lightingZeroAlphaPixels
            <<" lightingOneAlphaPixels="<<stats.lightingOneAlphaPixels
            <<" width="<<stats.width<<" height="<<stats.height<<" sourceFrame="<<stats.sourceFrame
            <<" selectedTextureCount="<<stats.textures
            <<" selectedFirstResource="<<(firstTexture?firstTexture->resource:0)
            <<" selectedFirstRevision="<<(firstTexture?firstTexture->revision:0)
            <<" requestPresent="<<(request!=nullptr)
            <<" requestFailureCode="<<(request?static_cast<unsigned>(request->failureReason()):0u)
            <<" requestFailureHr=0x"<<std::hex<<static_cast<U32>(request?request->failure():S_OK)<<std::dec
            <<" diagnosticPacket=1 fullSceneComplete=0 GLReadback=0"<<LL_ENDL;
        if(const auto* mipOwner=owner->job.finalizedTextures())
        {
            const auto mip=mipOwner->telemetry();
            LL_INFOS("Firedodo")<<"NativeGeometryOnceTextureMips v=1 request="<<owner->key.requestId
                <<" backend="<<owner->key.deviceEpoch<<" sourceCount="<<mip.sourceCount
                <<" uniqueSources="<<mip.uniqueSources<<" sourceBytes="<<mip.sourceBytes
                <<" samplingPolicy="<<static_cast<unsigned>(mip.samplingPolicy)
                <<" sourceMode="<<static_cast<unsigned>(mip.sourceMode)
                <<" reuseCompletedOutputs="<<mip.reuseCompletedOutputs
                <<" memoHit="<<mip.memoHit<<" memoStored="<<mip.memoStored
                <<" completedOffers="<<mip.stream.completedOffers
                <<" outputAllocationBytes="<<mip.outputAllocationBytes
                <<" copySubmissions="<<mip.stream.finalizer.copy.copySubmissions
                <<" postSubmissions="<<mip.stream.finalizer.postSubmissions
                <<" mipDispatches="<<mip.stream.finalizer.mipDispatches
                <<" submittedTails="<<mip.submittedTails<<" unusedTails="<<mip.unusedTails
                <<" tailIssued="<<mip.tailIssued<<" tailObserved="<<mip.tailObserved
                <<" publicCopySubmissions="<<mip.stream.finalizer.sourceCopy.copySubmissions
                <<" borrowedAdmissions="<<mip.stream.finalizer.borrowedAdmissions
                <<" extraFrozenSourceCopy="<<(mip.sourceMode==NativeFinalizedOnceTextureSource::FrozenCpu)
                <<" publicInboxConsumer=COPY-cache"<<LL_ENDL;
        }
        for(unsigned plane=0;plane<stats.gbuffer.size();++plane)
        {
            const auto& image=stats.gbuffer[plane];
            LL_INFOS("Firedodo")<<"NativeGeometryOnceReadback v=1 request="<<owner->key.requestId
                <<" owner="<<owner->key.ownerId<<" backend="<<owner->key.deviceEpoch
                <<" plane=GBuffer"<<plane<<" inspectAttempted="<<stats.gbufferInspectAttempted[plane]
                <<" inspectSucceeded="<<stats.gbufferInspectSucceeded[plane]
                <<" inspectHr=0x"<<std::hex<<static_cast<U32>(stats.gbufferInspectHRESULT[plane])<<std::dec
                <<" pixels="<<image.pixels<<" finite="<<image.finite<<" nonzeroPixels="<<image.nonzeroPixels
                <<" minimum="<<image.minimum<<" maximum="<<image.maximum<<LL_ENDL;
        }
        LL_INFOS("Firedodo")<<"NativeGeometryOnceReadback v=1 request="<<owner->key.requestId
            <<" owner="<<owner->key.ownerId<<" backend="<<owner->key.deviceEpoch
            <<" plane=Depth inspectAttempted="<<stats.depthInspectAttempted
            <<" inspectSucceeded="<<stats.depthInspectSucceeded
            <<" inspectHr=0x"<<std::hex<<static_cast<U32>(stats.depthInspectHRESULT)<<std::dec
            <<" pixels="<<stats.depth.pixels<<" finite="<<stats.depth.finite
            <<" nonzeroPixels="<<stats.depth.nonzeroPixels
            <<" minimum="<<stats.depth.minimum<<" maximum="<<stats.depth.maximum<<LL_ENDL;
        if(stats.lightingRequested || stats.lightingInspectAttempted)
            LL_INFOS("Firedodo")<<"NativeGeometryOnceReadback v=1 request="<<owner->key.requestId
                <<" owner="<<owner->key.ownerId<<" backend="<<owner->key.deviceEpoch
                <<" plane=Lighting inspectAttempted="<<stats.lightingInspectAttempted
                <<" inspectSucceeded="<<stats.lightingInspectSucceeded
                <<" inspectHr=0x"<<std::hex<<static_cast<U32>(stats.lightingInspectHRESULT)<<std::dec
                <<" pixels="<<stats.lighting.pixels<<" finite="<<stats.lighting.finite
                <<" nonzeroPixels="<<stats.lighting.nonzeroPixels
                <<" minimum="<<stats.lighting.minimum<<" maximum="<<stats.lighting.maximum<<LL_ENDL;
    }
    if(result==NativeOnceResult::Failed)
    {
        owner->retiring=true;
        (void)releaseNativeTextureOnce();
    }
    // Keep successful completion until the exact caller acknowledges it.
}

firedodo_native::NativeCopyTextureLookup FiredodoRenderBridge::lookupNativeCpuTexture(U64 resource,
    firedodo_native::SkyTextureSnapshot& out) const
{
    using namespace firedodo_native;
    out={}; NativeCopyTextureLookup result; result.resource=resource; result.epoch=mNativeImpostorBackendEpoch;
    if(!nativeTextureStreamingRequested()) { result.reason=TextureCopyMiss::Disabled; return result; }
    if(mNativeCopyTextureClosing) { result.reason=TextureCopyMiss::Closing; return result; }
    auto* cache=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache);
    if(!cache) { result.reason=TextureCopyMiss::Disabled; return result; }
    return cache->lookup(resource,mNativeImpostorBackendEpoch,out);
}

bool FiredodoRenderBridge::captureNativeCpuTexture(U64 resource,
    firedodo_native::SkyTextureSnapshot& out) const
{
    return lookupNativeCpuTexture(resource,out).reason==firedodo_native::TextureCopyMiss::Ready;
}

firedodo_native::TextureCopyMiss FiredodoRenderBridge::setNativeTextureWanted(U64 owner,U64 epoch,
    U64 frame,U64 deadline,const std::uint64_t* resources,std::size_t count)
{
    using namespace firedodo_native;
    if(!nativeTextureStreamingRequested()) return TextureCopyMiss::Disabled;
    if(mNativeCopyTextureClosing) return TextureCopyMiss::Closing;
    auto* cache=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache);
    return cache?cache->setWanted(owner,epoch,frame,deadline,resources,count):TextureCopyMiss::Disabled;
}

void FiredodoRenderBridge::clearNativeTextureWanted(U64 owner)
{
    if(auto* cache=static_cast<firedodo_native::NativeCopyTextureCache*>(mNativeCopyTextureCache))
        cache->clearWanted(owner);
}

firedodo_native::NativeCopyTextureLookup FiredodoRenderBridge::requestNativeCpuTexture(
    LLViewerTexture* source,firedodo_native::SkyTextureSnapshot& out,
    firedodo_native::TextureReofferResult* offered)
{
    using namespace firedodo_native;
    if(offered) *offered={};
    auto result=lookupNativeCpuTexture(source?source->getNativeCopyTextureResource():0,out);
    if(!source || result.reason!=TextureCopyMiss::NeedCpuPayload) return result;
    const U64 frame=LLFrameTimer::getFrameCount();
    if(frame!=mNativeCopyReofferFrame)
    { mNativeCopyReofferFrame=frame; mNativeCopyReofferBytes=0; mNativeCopyReoffers=0; }
    constexpr U64 budget=64ull*1024*1024;
    if(mNativeCopyReoffers>=32 || mNativeCopyReofferBytes>=budget)
    { result.reason=TextureCopyMiss::InboxBudget; return result; }
    const auto sourceResult=source->reofferNativeCopyTexture(mNativeImpostorBackendEpoch,
        budget-mNativeCopyReofferBytes);
    if(offered) *offered=sourceResult;
    if(sourceResult.bytes) { ++mNativeCopyReoffers; mNativeCopyReofferBytes+=sourceResult.bytes; }
    switch(sourceResult.status)
    {
    case TextureReofferStatus::Offered: result.reason=TextureCopyMiss::PendingAdmission; break;
    case TextureReofferStatus::NeedCpuPayload: result.reason=TextureCopyMiss::NeedCpuPayload; break;
    case TextureReofferStatus::UnsupportedSource: result.reason=TextureCopyMiss::UnsupportedSource; break;
    case TextureReofferStatus::BusyProducer: result.reason=TextureCopyMiss::BusyProducer; break;
    case TextureReofferStatus::InboxBudget: result.reason=TextureCopyMiss::InboxBudget; break;
    case TextureReofferStatus::StaleEpoch: result.reason=TextureCopyMiss::StaleEpoch; break;
    case TextureReofferStatus::InvalidRequest: result.reason=TextureCopyMiss::InvalidRequest; break;
    case TextureReofferStatus::Disabled: result.reason=TextureCopyMiss::Disabled; break;
    }
    if(auto* cache=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache))
        cache->noteMiss(result.resource,result.reason);
    return result;
}

firedodo_native::CacheCloseIdentity FiredodoRenderBridge::nativeTextureCloseIdentity() const noexcept
{
    return {reinterpret_cast<std::uintptr_t>(mNativeCopyTextureCache),mNativeCopyCacheInstallSerial,
        mNativeImpostorBackendEpoch,reinterpret_cast<std::uintptr_t>(mD3D12Device),
        reinterpret_cast<std::uintptr_t>(mD3D12Queue)};
}

// Called only from the proven shutdown cache stage, after all earlier owners.
bool FiredodoRenderBridge::retireNativeTextureCacheAtShutdown()
{
    using namespace firedodo_native;
    if(!mNativeCopyTextureCache)
        return mNativeCopyCloseRetry.state==CacheCloseRetryState::Idle ||
            mNativeCopyCloseRetry.state==CacheCloseRetryState::Closed;
    const auto identity=nativeTextureCloseIdentity();
    const auto state=mNativeCopyCloseRetry.state;
    if(state==CacheCloseRetryState::PoisonRetained || state==CacheCloseRetryState::StaleRetained) return false;
    if(!identity.valid() || (state==CacheCloseRetryState::Pending &&
        !mNativeCopyCloseRetry.token.identity.same(identity)) ||
        (state==CacheCloseRetryState::Closed &&
         identity.installSerial<=mNativeCopyCloseRetry.token.identity.installSerial))
    {
        (void)mNativeCopyCloseRetry.observeClose(identity,CacheCloseOutcome::Failed);
        return false; // Never dereference an invalid/stale/consumed owner.
    }
    auto* cache=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache);
    const HRESULT closed=cache->closeNonBlocking();
    const auto outcome=closed==S_OK?CacheCloseOutcome::Complete:
        closed==S_FALSE?CacheCloseOutcome::Pending:CacheCloseOutcome::Failed;
    const auto step=mNativeCopyCloseRetry.observeClose(identity,outcome);
    if(step!=CacheCloseStep::DeleteAllowed) return false;
    delete cache; mNativeCopyTextureCache=nullptr; return true;
}

void FiredodoRenderBridge::maintainNativeTextureClose()
{
    using namespace firedodo_native;
    if(!mNativeCopyTextureClosing) return;
    if(mNativeCopyClosePrerequisiteArmed)
    {
        const auto identity=nativeTextureCloseIdentity();
        if(!identity.valid() || !mNativeCopyClosePrerequisite.same(identity))
        {
            (void)mNativeCopyCloseRetry.observeClose(mNativeCopyClosePrerequisite,CacheCloseOutcome::Failed);
            return; // Never run a stale retained-owner/cache continuation.
        }
        if(!releaseNativeTextureOnce()) return;
        if(!releaseNativeGeometryCache()) return;
        mNativeCopyClosePrerequisiteArmed=false;
        (void)retireNativeTextureCacheAtShutdown(); // First cache close after the latched owner proof.
        mNativeCopyCloseRetry.lastMaintenanceFrame=LLFrameTimer::getFrameCount();
        mNativeCopyCloseRetry.maintenanceSeen=true;
        return;
    }
    (void)mNativeCopyCloseRetry.maintain(nativeTextureCloseIdentity(),LLFrameTimer::getFrameCount(),
        [this](const CacheCloseIdentity&) noexcept {
            const HRESULT hr=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache)->closeNonBlocking();
            return hr==S_OK?CacheCloseOutcome::Complete:
                hr==S_FALSE?CacheCloseOutcome::Pending:CacheCloseOutcome::Failed;
        },
        [this](const CacheCloseIdentity&) noexcept {
            delete static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache);
            mNativeCopyTextureCache=nullptr;
        });
    // Cache-only retirement: closing stays sticky; no core teardown or rearm.
}

bool FiredodoRenderBridge::maintainNativeTextureMemoPressure(bool fresh)
{
    using namespace firedodo_native;
    if(!mNativeCopyTextureCache || mNativeCopyTextureClosing || mNativeCopyTextureFailed ||
        mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested) return false;
    auto* cache=static_cast<NativeCopyTextureCache*>(mNativeCopyTextureCache);
    const HRESULT known=cache->failureReason(); // Pure latch before any optional device/DXGI query.
    if(FAILED(known))
    {
        mNativeCopyTextureFailed=true;
        LL_WARNS_ONCE("Firedodo") << "NativeTextureMemoPressure source failed; owners retained hr=0x"
            << std::hex << known << std::dec << LL_ENDL;
        return false;
    }
    if(!fresh || !cache->derivedMemoBudgetTracking()) return true;
    // The existing predicate is a legal main-world context, not a user toggle.
    // Refresh remains two-second throttled; other passes may use only the old
    // validated publication and CPU-only maintenance, never an extra OS query.
    if(firedodoInteropTimingEnabled()) refreshGpuBudgetSnapshot();
    if(mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested || mNativeCopyTextureClosing) return false;
    firedodo_gpu::BudgetSnapshot sample;
    (void)getGpuBudgetSnapshot(sample); // Unavailable remains explicit unknown.
    const auto before=cache->telemetry();
    const HRESULT observed=cache->observeDerivedMemoBudget(sample);
    if(FAILED(observed))
    {
        mNativeCopyTextureFailed=true; return false;
    }
    const HRESULT trimmed=cache->trimDerivedMemoNonBlocking();
    if(FAILED(trimmed))
    {
        mNativeCopyTextureFailed=true; return false;
    }
    const auto after=cache->telemetry();
    if(after.memoTrimCount!=before.memoTrimCount)
        LL_INFOS("Firedodo") << "NativeTextureMemoTrim epoch=" << mNativeImpostorBackendEpoch
            << " cacheInstall=" << mNativeCopyCacheInstallSerial << " contextUid=" << after.memoPressureContextUid
            << " sampleSerial=" << after.memoPressureSerial << " ageSeconds=" << after.memoPressureAgeSeconds
            << " pressureActive=" << after.memoPressureActive << " sampleValid=" << after.memoPressureSampleValid
            << " ownerBytesDropped=" << after.memoTrimLastOwnedBytesDropped
            << " outputsDropped=" << after.memoTrimLastOutputsDropped
            << " producerBytesStillTracked=" << after.memoCurrentProducerBytes
            << " source=DXGI-process-LOCAL noPhysicalUsageDropClaim=1" << LL_ENDL;
    return true; // S_FALSE trim is ordinary active-session backpressure.
}

void FiredodoRenderBridge::pumpNativeTextureStreaming()
{
    maintainNativeTextureClose(); // Before loading a cache pointer or any early return.
    auto& inbox=firedodo_native::ViewerTextureInbox::instance();
    auto* cache=static_cast<firedodo_native::NativeCopyTextureCache*>(mNativeCopyTextureCache);
    if(!nativeTextureStreamingRequested() || mNativeCopyTextureClosing ||
        mGpuBudgetDeviceLost || mNativeImpostorBackendShutdownRequested || mNativeCopyTextureFailed)
    {
        inbox.configure(false,mNativeImpostorBackendEpoch);
        if(cache && !mNativeCopyTextureClosing) (void)cache->pump(0,0);
        if(!nativeTextureStreamingRequested()) mNativeCopyTextureFailed=false;
        return;
    }
    if(!cache && !mNativeCopyTextureFailed)
    {
        if(mNativeCopyCacheInstallSerial>=~U64(0)-1)
        {
            inbox.configure(false,mNativeImpostorBackendEpoch);
            mNativeCopyTextureFailed=true; return;
        }
        if(!initD3D12Backend())
        {
            inbox.configure(false,mNativeImpostorBackendEpoch);
            mNativeCopyTextureFailed=true;
            LL_WARNS("Firedodo") << "NativeTextureCopy unavailable: D3D12 backend initialization failed." << LL_ENDL;
            return;
        }
        auto candidate=std::make_unique<firedodo_native::NativeCopyTextureCache>();
        const HRESULT hr=candidate->create(static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,inbox);
        if(hr!=S_OK)
        {
            inbox.configure(false,mNativeImpostorBackendEpoch);
            mNativeCopyTextureFailed=true;
            LL_WARNS("Firedodo") << "NativeTextureCopy creation failed hr=0x" << std::hex << hr << std::dec << LL_ENDL;
            return;
        }
        ++mNativeCopyCacheInstallSerial;
        cache=candidate.release(); mNativeCopyTextureCache=cache;
        LL_INFOS("Firedodo") << "NativeTextureCopy ready epoch=" << mNativeImpostorBackendEpoch
            << " queue=COPY consumer=DIRECT cpuOwned=1 pilot=RGB-RGBA8-base-level" << LL_ENDL;
    }
    if(!cache) return;
    inbox.configure(true,mNativeImpostorBackendEpoch);
    // Hard per-frame admission cap; no CPU fence wait and no unbounded side queue.
    const U64 frame=LLFrameTimer::getFrameCount();
    const bool fresh=frame!=mNativeCopyPumpFrame;
    mNativeCopyPumpFrame=frame;
    if(!maintainNativeTextureMemoPressure(fresh))
    {
        inbox.configure(false,mNativeImpostorBackendEpoch); return;
    }
    cache->advanceWanted(frame);
    const HRESULT hr=cache->pump(fresh?32u:0u,fresh?64ull*1024*1024:0ull);
    if(FAILED(hr))
    {
        inbox.configure(false,mNativeImpostorBackendEpoch);
        mNativeCopyTextureFailed=true;
        LL_WARNS_ONCE("Firedodo") << "NativeTextureCopy pump failed; owners retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
    }
    if(fresh && (mFrameCounter%120)==0)
    {
        const auto stats=cache->queue().telemetry();
        const auto inboxStats=inbox.telemetry();
        const auto backingStats=inbox.backingTelemetry();
        LL_INFOS("Firedodo") << "NativeTextureCopy frame=" << mFrameCounter
            << " submitted=" << stats.copySubmissions << " completed=" << stats.copyCompletions
            << " ready=" << stats.readyVersions << " held=" << stats.consumerHolds
            << " uploadBytes=" << stats.uploadBytesInUse << " destinationBytes=" << stats.residentDestinationBytes
            << " poisoned=" << stats.poisoned << " GLReadback=0"
            << " wanted=" << cache->telemetry().wanted
            << " cacheEvictions=" << cache->telemetry().evictions
            << " consumerAcquires=" << cache->telemetry().consumerAcquires
            << " consumerSeals=" << cache->telemetry().consumerSeals
            << " inboxPriorityDrops=" << inboxStats.priorityDrops
            << " backingBytes=" << backingStats.bytes << " backingEntries=" << backingStats.entries
            << " backingEvictions=" << backingStats.evictions << " backingInvalidations=" << backingStats.invalidations
            << " backingReplays=" << inboxStats.backingReplays << " backingMisses=" << inboxStats.backingMisses
            << " activeUploads=" << inboxStats.uploads << LL_ENDL;
    }
}

void FiredodoRenderBridge::beginFrame()
{
    pumpNativeTextureStreaming();
    pumpNativeGeometryStreaming();
    pumpNativeTextureOnce();
    if (firedodoInteropTimingEnabled()) refreshGpuBudgetSnapshot();
    pollNativeDefaultProbeSource();
    pollNativeLocalProbeUpdates();
    if(auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache))
    {
        std::size_t published=0,discarded=0;
        const HRESULT retired=cache->poll(&published,&discarded);
        if(published || discarded)
        {
            const auto stats=cache->stats();
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCache RETIRE published=" << published
                << " staleDiscarded=" << discarded << " resident=" << stats.residentImages
                << " pending=" << stats.pendingProducers << " pendingShadowProducers=" << stats.pendingShadowProducers
                << " pendingShadowSourceBytes=" << stats.pendingShadowSourceBytes
                << " ownedShadowSourceBytes=" << stats.ownedShadowSourceBytes << " sourceBytes=" << stats.ownedSourceBytes
                << " GLAtlasUploads=0 backend=" << mNativeImpostorBackendEpoch << LL_ENDL;
        }
        if(FAILED(retired) && retired!=E_PENDING)
            LL_WARNS_ONCE("Firedodo") << "#Firedodo# NativeImpostorCache POLL_FAIL hr=0x"
                << std::hex << retired << std::dec << "; producer ownership retained." << LL_ENDL;
    }
    pollNativeWaterNormalFrameDiagnostic();
    pumpNativeContinuousWorldStreaming();
    mFrameCounter++;
    mFrameGenEnabled = isFrameGenEnabled();
    const EFiredodoDLSSMode configuredDLSSMode = getDLSSMode();
    if (configuredDLSSMode != mDLSSMode)
    {
        mDLSSMode = configuredDLSSMode;
        invalidateDLSSOptimalSettings();
        mDLSSResetPending = true;
        gPipeline.requestResizeScreenTexture();
        LL_INFOS("Firedodo") << "DLSS preference change detected; scheduling render-target resize and history reset." << LL_ENDL;
    }
    m3DGuidedNeuralRendering = is3DGuidedNeuralRenderingEnabled();
}

static void clearD3D12LiveGeometryMemoCache() noexcept
{
    sLiveGeometryMemoByKey.clear();
}

static void shutdownD3D12MultiCorePoolIfStopping(bool stopping) noexcept
{
    if (stopping)
    {
        FiredodoD3D12MultiCorePool::instance().shutdown();
    }
}

bool FiredodoRenderBridge::releaseLiveGBuffer()
{
    mLiveGBuffer = nullptr;
    mLiveSceneReplacementActive = false;
    return true;
}

void FiredodoRenderBridge::suspendLiveSceneReplacementPresentation()
{
    mLiveSceneReplacementActive = false;
}

void FiredodoRenderBridge::clearLiveSceneReplacementOwnership()
{
    mLiveSceneReplacementActive = false;
    mLiveSceneReplacementObjectIds.clear();
    mLiveSceneReplacementDrawIdentities.clear();
}

void FiredodoRenderBridge::updateLiveSceneReplacementOwnership()
{
}

void FiredodoRenderBridge::updateLiveGBuffer()
{
    pollNativeWaterNormalFrameDiagnostic();
}

void FiredodoRenderBridge::endFrame()
{
    if (mNativeContinuousWorldBridge != nullptr)
    {
        (void)releaseNativeContinuousWorldBridge();
        clearD3D12LiveGeometryMemoCache();
    }
}

void FiredodoRenderBridge::cancelLiveScenePrefetch()
{
}

bool FiredodoRenderBridge::validateLiveSceneDrawInput(
    const LLUUID&, U64, const LLMatrix4*, LiveSceneDrawInput&)
{
    return false;
}

bool FiredodoRenderBridge::prepareLiveGBufferSceneReplacementFrame(
    const LLUUID&, U64, const LLMatrix4*, const LLDrawInfo*, bool)
{
    return false;
}

unsigned FiredodoRenderBridge::renderLiveGBufferSceneReplacementRun(
    const LLDrawInfo&, const LLDrawInfo*, FiredodoGLPassViewport&,
    FiredodoAlphaSamplerCache&, S32, S32, bool)
{
    return 0u;
}

bool FiredodoRenderBridge::renderLiveGBufferSceneReplacement(
    const LLUUID&, U64, const LLMatrix4*, FiredodoGLPassViewport&,
    FiredodoAlphaSamplerCache&, S32, S32, bool, bool, const LLDrawInfo*,
    bool, bool* composited, bool, const firedodo_bridge::LiveAssetPreflight*)
{
    if (composited) *composited = false;
    return false;
}

void FiredodoRenderBridge::renderLiveGBufferComposite(S32, S32)
{
}

// </FS:Firedodo>