// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_render_bridge_stub.cpp
 * @brief Non-Windows implementation of the Firedodo rendering bridge API.
 *
 * Direct3D, CUDA and WGL_NV_DX_interop are Windows APIs.  Keeping this stub
 * separate lets the OpenGL renderer retain a single call site on all targets.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge.h"
#include "firedodo_native_sky_texture.h"
#include "firedodo_pipeline_progress.h"
#include "firedodo_native_world_object_registry.h"
#include "firedodo_native_continuous_world_bridge.h"

namespace { FiredodoRenderBridge* sExistingFiredodoBridge = nullptr; }

void firedodoBuildPipelinesBehindThePicture() noexcept {}

bool firedodoPipelineBuildProgress(std::size_t& outDone, std::size_t& outTotal) noexcept
{
    outDone = outTotal = 0u;
    return false;
}

FiredodoRenderBridge* FiredodoRenderBridge::getExistingInstance()
{
    return sExistingFiredodoBridge;
}

bool FiredodoRenderBridge::getGpuBudgetSnapshot(firedodo_gpu::BudgetSnapshot& out) const
{
    out = {};
    return false;
}

FiredodoRenderBridge& FiredodoRenderBridge::getInstance()
{
    static FiredodoRenderBridge instance;
    return instance;
}

FiredodoRenderBridge::FiredodoRenderBridge()
{
    sExistingFiredodoBridge = this;
}

FiredodoRenderBridge::~FiredodoRenderBridge()
{
    sExistingFiredodoBridge = nullptr;
}

bool FiredodoRenderBridge::init() { mInitialized = true; return true; }
void FiredodoRenderBridge::shutdown() { mInitialized = false; }
const char* FiredodoRenderBridge::getSuperResolutionTechName() const { return "OpenGL"; }
void FiredodoRenderBridge::setDLSSMode(EFiredodoDLSSMode mode) { mDLSSMode = mode; }
EFiredodoDLSSMode FiredodoRenderBridge::getDLSSMode() const { return mDLSSMode; }
void FiredodoRenderBridge::setFrameGenEnabled(bool enabled) { mFrameGenEnabled = enabled; }
bool FiredodoRenderBridge::isFrameGenEnabled() const { return false; }
bool FiredodoRenderBridge::evaluateDLSS(const Firedodo3DGuidancePack&) { return false; }
bool FiredodoRenderBridge::nativeTextureStreamingRequested() const { return false; }
bool FiredodoRenderBridge::captureNativeCpuTexture(U64 resource,firedodo_native::SkyTextureSnapshot& out) const
{ return lookupNativeCpuTexture(resource,out).reason==firedodo_native::TextureCopyMiss::Ready; }
U64 FiredodoRenderBridge::nativeTextureStreamingEpoch() const { return 0; }
firedodo_native::NativeCopyTextureLookup FiredodoRenderBridge::lookupNativeCpuTexture(U64 resource,
    firedodo_native::SkyTextureSnapshot& out) const
{
    out={}; firedodo_native::NativeCopyTextureLookup result;
    result.resource=resource;result.reason=firedodo_native::TextureCopyMiss::Disabled;return result;
}
firedodo_native::NativeCopyTextureLookup FiredodoRenderBridge::requestNativeCpuTexture(LLViewerTexture*,
    firedodo_native::SkyTextureSnapshot& out,firedodo_native::TextureReofferResult* offered)
{
    if(offered){*offered={};offered->status=firedodo_native::TextureReofferStatus::Disabled;}
    return lookupNativeCpuTexture(0,out);
}
firedodo_native::TextureCopyMiss FiredodoRenderBridge::setNativeTextureWanted(U64,U64,U64,U64,
    const std::uint64_t*,std::size_t) { return firedodo_native::TextureCopyMiss::Disabled; }
void FiredodoRenderBridge::clearNativeTextureWanted(U64) {}
firedodo_native::NativeOnceResult FiredodoRenderBridge::queueNativeTextureOnce(
    firedodo_native::RetainedOnceKey,U64,U64,std::size_t,const firedodo_native::GrassSnapshot&,
    const firedodo_native::GrassFrameView&,const firedodo_native::TerrainLightingParameters*)
{ return firedodo_native::NativeOnceResult::Failed; }
firedodo_native::NativeOnceResult FiredodoRenderBridge::nativeTextureOnceResult(firedodo_native::RetainedOnceKey) const
{ return firedodo_native::NativeOnceResult::Inactive; }
void FiredodoRenderBridge::cancelNativeTextureOnce(firedodo_native::RetainedOnceKey) {}
void FiredodoRenderBridge::resetNativeWorldObjectRegistry() noexcept {}
firedodo_native::WorldObjectRegistryTelemetry FiredodoRenderBridge::nativeWorldObjectRegistryTelemetry() const noexcept { return {}; }
bool FiredodoRenderBridge::ensureNativeContinuousWorldBridge() noexcept { return false; }
void FiredodoRenderBridge::pumpNativeContinuousWorldStreaming() noexcept {}
bool FiredodoRenderBridge::releaseNativeContinuousWorldBridge() noexcept { return true; }
firedodo_native::NativeContinuousWorldBridgeTelemetry FiredodoRenderBridge::nativeContinuousWorldBridgeTelemetry() const noexcept { return {}; }
void FiredodoRenderBridge::setNativeF4aWorldProfileEnabled(bool) noexcept {}
bool FiredodoRenderBridge::isNativeF4aWorldProfileEnabled() const noexcept { return false; }
firedodo_native::NativeF4aHandoffTelemetry FiredodoRenderBridge::nativeF4aWorldHandoffTelemetry() const noexcept { return {}; }
firedodo_native::NativeF4aTickReceipt FiredodoRenderBridge::executeNativeF4aWorldProfileTick(
    const firedodo_native::NativeF4aExecutionRequest&) noexcept
{
    firedodo_native::NativeF4aTickReceipt receipt{};
    receipt.check=firedodo_native::NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
    receipt.requiresFullHybridGlPath=true;
    return receipt;
}
void FiredodoRenderBridge::setNativeF4bFullWorldProfileEnabled(bool) noexcept {}
bool FiredodoRenderBridge::isNativeF4bFullWorldProfileEnabled() const noexcept { return false; }
firedodo_native::NativeF4bHandoffAndSourceTelemetry FiredodoRenderBridge::nativeF4bFullWorldTelemetry() const noexcept { return {}; }
bool FiredodoRenderBridge::enqueueNativeF4bInWorldMediaSurfaceUpdate(
    const firedodo_native::NativeF4bInWorldMediaFrame&,
    std::uint64_t) noexcept { return false; }
firedodo_native::NativeF4bTickReceipt FiredodoRenderBridge::executeNativeF4bFullWorldProfileTick(
    const firedodo_native::NativeF4bExecutionRequest&) noexcept
{
    firedodo_native::NativeF4bTickReceipt receipt{};
    receipt.profileCheck=firedodo_native::NativeF4bProfileCheck::RejectedBridgeUnavailable;
    return receipt;
}
void FiredodoRenderBridge::setNativeF4cSessionProfileEnabled(bool) noexcept {}
bool FiredodoRenderBridge::isNativeF4cSessionProfileEnabled() const noexcept { return false; }
firedodo_native::NativeF4cSessionTelemetry FiredodoRenderBridge::nativeF4cSessionTelemetry() const noexcept { return {}; }
bool FiredodoRenderBridge::shouldSuppressLegacyGlSwapBuffersForF4c() const noexcept { return false; }
bool FiredodoRenderBridge::enqueueNativeF4cUiWebMediaFrame(
    const firedodo_native::NativeWebMediaFramePacket&) noexcept { return false; }
firedodo_native::NativeF4cTickReceipt FiredodoRenderBridge::executeNativeF4cSessionTick(
    const firedodo_native::NativeF4cExecutionRequest&) noexcept
{
    firedodo_native::NativeF4cTickReceipt receipt{};
    receipt.profileCheck=firedodo_native::NativeF4cProfileCheck::RejectedBridgeUnavailable;
    return receipt;
}
void FiredodoRenderBridge::setNativeF8WindowsReleaseProfileEnabled(bool) noexcept {}
bool FiredodoRenderBridge::isNativeF8WindowsReleaseProfileEnabled() const noexcept { return false; }
void FiredodoRenderBridge::setNativeF8BackendModePreference(
    firedodo_native::NativeF8BackendModePreference) noexcept {}
firedodo_native::NativeF8BackendModePreference FiredodoRenderBridge::nativeF8BackendModePreference() const noexcept
{
    return firedodo_native::NativeF8BackendModePreference::Automatic;
}
firedodo_native::NativeF8ResolvedBackend FiredodoRenderBridge::nativeF8ResolvedBackend() const noexcept
{
    return firedodo_native::NativeF8ResolvedBackend::CompatibilityOpenGL;
}
firedodo_native::NativeF8WindowsReleaseTelemetry FiredodoRenderBridge::nativeF8WindowsReleaseTelemetry() const noexcept
{
    return {};
}
firedodo_native::NativeF8TickReceipt FiredodoRenderBridge::executeNativeF8WindowsReleaseSessionTick(
    const firedodo_native::NativeF8ExecutionRequest&) noexcept
{
    firedodo_native::NativeF8TickReceipt receipt{};
    receipt.profileCheck=firedodo_native::NativeF8ProfileCheck::RejectedBridgeUnavailable;
    return receipt;
}
bool FiredodoRenderBridge::resolveNativeWorldDrawGeometry(
    const firedodo_native::ViewerWorldDrawIdentityDescriptor&,
    const std::vector<firedodo_native::GrassVertex>&,
    const std::vector<std::uint32_t>&,
    const std::array<float,16>&,
    const std::array<float,16>&,
    const std::vector<std::array<float,12>>*,
    float,
    bool,
    U64& outResourceId,
    U64& outContentRevision,
    firedodo_native::WorldObjectRegistryMutationReceipt* outReceipt) noexcept
{
    outResourceId=1; outContentRevision=1;
    if(outReceipt) *outReceipt={};
    return false;
}
void FiredodoRenderBridge::pumpNativeTextureOnce() {}
bool FiredodoRenderBridge::releaseNativeTextureOnce() { return true; }
firedodo_native::CacheCloseIdentity FiredodoRenderBridge::nativeTextureCloseIdentity() const noexcept { return {}; }
bool FiredodoRenderBridge::retireNativeTextureCacheAtShutdown() { return true; }
void FiredodoRenderBridge::maintainNativeTextureClose() {}
void FiredodoRenderBridge::pumpNativeTextureStreaming() {}
F32 FiredodoRenderBridge::getDLSSResolutionScale() const { return 1.0f; }

LLVector2 FiredodoRenderBridge::getHaltonJitter(U32 frame, U32 width, U32 height)
{
    auto halton = [](U32 index, U32 base)
    {
        F32 result = 0.0f;
        F32 fraction = 1.0f / static_cast<F32>(base);
        while (index)
        {
            result += fraction * static_cast<F32>(index % base);
            index /= base;
            fraction /= static_cast<F32>(base);
        }
        return result;
    };
    return LLVector2(width ? (halton(frame + 1, 2) - 0.5f) / width : 0.0f,
                     height ? (halton(frame + 1, 3) - 0.5f) / height : 0.0f);
}

void FiredodoRenderBridge::beginFrame() { ++mFrameCounter; }
void FiredodoRenderBridge::endFrame() {}
void FiredodoRenderBridge::cancelLiveScenePrefetch() {}
bool FiredodoRenderBridge::processFrameGeneration() { return false; }
void FiredodoRenderBridge::captureHUDLessScene() {}
bool FiredodoRenderBridge::initFrameGeneration() { return false; }
void FiredodoRenderBridge::shutdownFrameGeneration() {}
bool FiredodoRenderBridge::allocateFrameGenResources(U32, U32) { return false; }
void FiredodoRenderBridge::releaseFrameGenResources() {}
void FiredodoRenderBridge::renderLiveGBufferComposite(S32, S32) {}
void FiredodoRenderBridge::renderDebugOverlay(S32, S32) {}
bool FiredodoRenderBridge::runAllPreflights() { return false; }

bool FiredodoRenderBridge::initD3D12() { return false; }
void FiredodoRenderBridge::shutdownD3D12() {}
bool FiredodoRenderBridge::setupArchSpoof() { return false; }
bool FiredodoRenderBridge::initD3D12SwapChain(void*, U32, U32) { return false; }
bool FiredodoRenderBridge::releaseD3D12SwapChain() { return true; }
bool FiredodoRenderBridge::presentD3D12() { return false; }

bool FiredodoRenderBridge::initReflex() { return false; }
void FiredodoRenderBridge::shutdownReflex() {}
void FiredodoRenderBridge::setLatencyMarker(int, U64) {}
bool firedodoBeginFrameReflexIfPending(U64 frameNumber) noexcept
{
    static U64 sLastReflexSimStartFrame = 0u;
    if (frameNumber != 0u && sLastReflexSimStartFrame == frameNumber)
    {
        return false;
    }
    sLastReflexSimStartFrame = frameNumber;
    return true;
}

void FiredodoRenderBridge::sleepReflex() {}
void FiredodoRenderBridge::setReflexMode(int mode) { mReflexMode = mode; }

bool FiredodoRenderBridge::initDXR() { return false; }
void FiredodoRenderBridge::shutdownDXR() {}
bool FiredodoRenderBridge::isDXREnabled() const { return false; }
void FiredodoRenderBridge::setDXREnabled(bool) {}
bool FiredodoRenderBridge::buildSceneBVH() { return false; }
bool FiredodoRenderBridge::dispatchRayTracing(const Firedodo3DGuidancePack&) { return false; }
bool FiredodoRenderBridge::allocateRTResources(U32, U32) { return false; }
void FiredodoRenderBridge::followWorldSize(U32, U32, void*) noexcept {}
void FiredodoRenderBridge::releaseRTResources() {}

bool FiredodoRenderBridge::initVRS() { return false; }
void FiredodoRenderBridge::shutdownVRS() {}
bool FiredodoRenderBridge::isVRSEnabled() const { return false; }
void FiredodoRenderBridge::setVRSEnabled(bool) {}
bool FiredodoRenderBridge::updateShadingRateMap(const Firedodo3DGuidancePack&) { return false; }
bool FiredodoRenderBridge::allocateVRSResources(U32, U32) { return false; }
void FiredodoRenderBridge::releaseVRSResources() {}

bool FiredodoRenderBridge::initDLSSRR() { return false; }
void FiredodoRenderBridge::shutdownDLSSRR() {}
bool FiredodoRenderBridge::isDLSSRREnabled() const { return false; }
void FiredodoRenderBridge::setDLSSRREnabled(bool) {}
bool FiredodoRenderBridge::evaluateDLSSRR(const Firedodo3DGuidancePack&) { return false; }
bool FiredodoRenderBridge::allocateDLSSRRResources(U32, U32) { return false; }
void FiredodoRenderBridge::releaseDLSSRRResources() {}

bool FiredodoRenderBridge::initRTXDI() { return false; }
void FiredodoRenderBridge::shutdownRTXDI() {}
bool FiredodoRenderBridge::isRTXDIEnabled() const { return false; }
void FiredodoRenderBridge::setRTXDIEnabled(bool) {}
bool FiredodoRenderBridge::updateRTXDILights(const std::vector<FiredodoRTXDILight>&) { return false; }
bool FiredodoRenderBridge::dispatchRTXDI(const Firedodo3DGuidancePack&) { return false; }
bool FiredodoRenderBridge::allocateRTXDIResources(U32, U32) { return false; }
void FiredodoRenderBridge::releaseRTXDIResources() {}

bool FiredodoRenderBridge::initRTXVSR() { return false; }
void FiredodoRenderBridge::shutdownRTXVSR() {}
bool FiredodoRenderBridge::isRTXVSREnabled() const { return false; }
void FiredodoRenderBridge::setRTXVSREnabled(bool) {}
U32 FiredodoRenderBridge::getRTXVSRQuality() const { return 0; }
void FiredodoRenderBridge::setRTXVSRQuality(U32) {}
bool FiredodoRenderBridge::processVideoSuperResolution(U8*, S32, S32, S32) { return false; }
bool FiredodoRenderBridge::allocateVSRResources(U32, U32) { return false; }
void FiredodoRenderBridge::releaseVSRResources() {}

bool FiredodoRenderBridge::initMeshShaders() { return false; }
void FiredodoRenderBridge::shutdownMeshShaders() {}
bool FiredodoRenderBridge::isMeshShaderEnabled() const { return false; }
void FiredodoRenderBridge::setMeshShaderEnabled(bool) {}
bool FiredodoRenderBridge::processMeshletCulling(U32 count, U32& visible) { visible = count; return false; }
bool FiredodoRenderBridge::dispatchMeshShaders(const Firedodo3DGuidancePack&) { return false; }

bool FiredodoRenderBridge::initD3D12Backend() { return false; }
