// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Repeated genuine same-level default source updates; local role stays separate.
#pragma once
#include "firedodo_native_probe_source_limits.h"
#include "firedodo_native_probe_local_update.h"
#include "firedodo_native_probe_default_source.h"
namespace firedodo_native
{
struct NativeDefaultProbeUpdateScope
{
    ProbeSourceIdentity source;
    ReflectionProbeUpdateConfig config;
    Id backendEpoch=0;
    bool hdr=true;
    bool valid() const
    {
        return source.valid() && source.cubeIndex==0 && backendEpoch && backendEpoch!=invalidCompletion &&
            config.valid() && config.sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment && config.probeLevel>0 && !config.shadows;
    }
    bool matches(const NativeDefaultProbeUpdateScope& other) const
    {return valid() && other.valid() && source==other.source && config==other.config &&
        backendEpoch==other.backendEpoch && hdr==other.hdr;}
};
// Device-free admission, reusing the registry's complete source/census/assets
// validator. It accepts value metadata only and invokes no native device API.
inline NativeLocalProbeUpdateCheck nativeDefaultProbeCaptureAdmission(const ProbeDefaultCapturedFace& face,
    const NativeDefaultProbeUpdateScope& scope,ReflectionProbeSourcePhase phase,unsigned nextFace,
    Id lastFrame=0,Id lastTicket=0,std::string* diagnostics=nullptr)
{
    const auto result=[&](NativeLocalProbeUpdateCheck value,const char* reason) {
        if(diagnostics)*diagnostics=reason;return value;
    };
    if(!scope.valid() || face.source.identity!=scope.source || !(face.config==scope.config))
        return result(NativeLocalProbeUpdateCheck::InvalidScope,"default-update-capture-source-scope");
    if(face.source.frame<lastFrame || (lastTicket && face.ticket<=lastTicket))
        return result(NativeLocalProbeUpdateCheck::Stale,"default-update-capture-stale-frame-ticket");
    if(face.source.phase!=phase || face.source.face!=nextFace)
        return result(NativeLocalProbeUpdateCheck::WrongFace,"default-update-capture-next-phase-face");
    if(!ProbeSourcePayloadLimits::validFaceBytes(face.payloadByteLimit) ||
        !face.payloadBytes || face.payloadBytes>face.payloadByteLimit)
        return result(NativeLocalProbeUpdateCheck::Limit,"default-update-capture-payload-limit");
    if(face.source.resetFade!=1.f ||
        !NativeProbePublicationRegistry::validateDefaultCaptureMetadata(face,scope.source.managerEpoch))
        return result(NativeLocalProbeUpdateCheck::InvalidCapture,"default-update-capture-metadata");
    return result(NativeLocalProbeUpdateCheck::Accepted,"accepted");
}

// Retain this owner until safeToRelease() reports the producer's authoritative
// fence retirement. cancel()/invalidate() drop only unsubmitted captures;
// submitted work and all native source leases remain owned until retirement.
// Poll invalidated owners to drain them. A poisoned submission needs backend
// teardown and must never be released on an assumed or elapsed completion.
class NativeDefaultProbeUpdateCoordinator
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    class CapturedDraw final:public ReflectionProbeNativeSourceDraw
    {
        std::shared_ptr<const ProbeDefaultCapturedFace> mCapture;
        std::shared_ptr<NativeProbePublicationRegistry> mRegistry;
        ProbeSourceIdentity mSource;
        ReflectionProbeUpdateIdentity mProducer;
        Id mGeneration=0;
        Com<ID3D12Device> mDevice;
        Com<ID3D12CommandQueue> mQueue;
        DefaultProbeSpatialSourceDraw mDraw;
    public:
        std::string diagnostic;
        CapturedDraw(std::shared_ptr<const ProbeDefaultCapturedFace> capture,
            std::shared_ptr<NativeProbePublicationRegistry> registry,const ProbeSourceIdentity& source,
            const ReflectionProbeUpdateIdentity& producer,Id generation,ID3D12Device* device,ID3D12CommandQueue* queue):
            mCapture(std::move(capture)),mRegistry(std::move(registry)),mSource(source),mProducer(producer),
            mGeneration(generation),mDevice(device),mQueue(queue){}
        HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
            const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& inputs) override
        {
            NativeProbeSourceResolution resolved;
            if(mRegistry->resolveDefault(*mCapture,mSource,mProducer,mGeneration,inputs,resolved,&diagnostic)!=NativeProbeRegistryCheck::Ready)
                return E_INVALIDARG;
            std::shared_ptr<const ProbeDefaultSourcePacket> packet;
            if(!makeProbeDefaultSourcePacket(mCapture,resolved,packet,&diagnostic))return E_INVALIDARG;
            HRESULT hr=mDraw.create(mDevice.Get(),mQueue.Get(),std::move(packet),&diagnostic);
            if(SUCCEEDED(hr))hr=mDraw.record(list,target,rtv,observation,inputs);
            if(FAILED(hr) && diagnostic.empty())diagnostic=mDraw.diagnostics();
            return hr;
        }
    };
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    NativeDefaultProbeUpdateScope mScope;
    std::shared_ptr<NativeProbePublicationRegistry> mRegistry;
    ReflectionProbeGpuProducer mProducer;
    ReflectionProbeNativeGeneration mPublished;
    std::shared_ptr<const ProbeDefaultCapturedFace> mQueued;
    ProbeSourceContext mCycleSource;
    Id mGeneration=0,mLastFrame=0,mLastTicket=0;
    std::size_t mQueuedBytes=0;
    bool mAttempted=false,mCreated=false,mCycle=false,mInvalidated=false,mWaiting=false;
    NativeLocalProbeUpdateCheck mCheck=NativeLocalProbeUpdateCheck::Accepted;

    NativeLocalProbeUpdateCheck status(NativeLocalProbeUpdateCheck value,const char* reason,std::string* diagnostic)
    {mCheck=value;if(diagnostic)*diagnostic=reason;return value;}
    bool sameCycleSource(const ProbeSourceContext& value) const
    {
        return !mCycle || (value.identity==mCycleSource.identity && value.origin==mCycleSource.origin &&
            value.nearClip==mCycleSource.nearClip && value.resolution==mCycleSource.resolution &&
            reflectionProbeSourceSameExtent(value.sourceExtent,mCycleSource.sourceExtent) &&
            value.resetFade==mCycleSource.resetFade && value.baseAmbiance==mCycleSource.baseAmbiance);
    }
public:
    static constexpr std::size_t maxQueuedFaces=1,maxQueuedPayloadBytes=ProbeSourcePayloadLimits::maxFaceBytes;
    static constexpr bool fullSceneComplete=false,nativeReplayReady=false;
    NativeDefaultProbeUpdateCoordinator()=default;
    NativeDefaultProbeUpdateCoordinator(const NativeDefaultProbeUpdateCoordinator&)=delete;
    NativeDefaultProbeUpdateCoordinator& operator=(const NativeDefaultProbeUpdateCoordinator&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeDefaultProbeUpdateScope& scope,
        ReflectionProbeUpdateIdentity requested,std::shared_ptr<NativeProbePublicationRegistry> registry,
        std::string* diagnostic=nullptr)
    {
        if(diagnostic)diagnostic->clear();
        if(mAttempted || !device || !queue || !scope.valid() || !registry ||
            !registry->matchesScope(device,queue,requested.backend,requested.provider,scope.source.managerEpoch) ||
            requested.defaultProbe!=scope.source.sourceSerial)
            return E_INVALIDARG;
        mAttempted=true;mScope=scope;mRegistry=std::move(registry);mDevice=device;mQueue=queue;
        const HRESULT hr=mProducer.create(device,queue,requested,scope.config,scope.hdr);
        if(FAILED(hr)){if(diagnostic)*diagnostic="default-update-producer-create";return hr;}
        mCreated=true;return S_OK;
    }
    ReflectionProbeSourcePhase wantedPhase() const
    {return mCycle && mProducer.policy().stage()==ReflectionProbeUpdateStage::BounceFaces?
        ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct;}
    unsigned wantedFace() const {return mCycle?mProducer.policy().faceCount()%6:0;}
    Id wantedGeneration() const {return mCycle?mGeneration:(mGeneration<invalidCompletion-1?mGeneration+1:0);}
    const ReflectionProbeUpdateIdentity& identity() const {return mProducer.policy().identity();}
    bool wants(const ProbeSourceContext& source)
    {
        // EEP ambiance can change without a manager source-version change.
        // Detect changed frozen context even while a packet or native fence
        // is held; merely returning false would strand that generation.
        // Cancellation retains submitted work and the prior publication, and
        // a later genuine Direct0 observation starts the replacement.
        if(mCreated && !mInvalidated && mCycle && source.valid() && source.defaultEnvironment &&
            source.identity==mScope.source && source.frame>=mLastFrame && !sameCycleSource(source))
        {cancel();mCheck=NativeLocalProbeUpdateCheck::Stale;return false;}
        if(!mCreated || mInvalidated || mProducer.poisoned() || mQueued || !mProducer.retired() ||
            !source.valid() || !source.defaultEnvironment || source.identity!=mScope.source || source.resetFade!=1.f ||
            source.resolution!=mScope.config.resolution ||
            !reflectionProbeSourceSameExtent(source.sourceExtent,mScope.config.sourceExtent()) ||
            source.frame<mLastFrame || !sameCycleSource(source))return false;
        if(mCycle && mProducer.policy().stage()!=ReflectionProbeUpdateStage::DirectFaces &&
            mProducer.policy().stage()!=ReflectionProbeUpdateStage::BounceFaces)return false;
        return source.phase==wantedPhase() && source.face==wantedFace();
    }
    NativeLocalProbeUpdateCheck offer(std::shared_ptr<const ProbeDefaultCapturedFace> capture,
        const NativeDefaultProbeUpdateScope& current,std::string* diagnostic=nullptr)
    {
        if(!mCreated || mInvalidated || !mScope.matches(current))
        {if(mCreated && !mScope.matches(current))invalidate();return status(NativeLocalProbeUpdateCheck::InvalidScope,"default-update-offer-scope",diagnostic);}
        if(mProducer.poisoned())return status(NativeLocalProbeUpdateCheck::Poisoned,"default-update-producer-poisoned",diagnostic);
        if(mQueued || !mProducer.retired())return status(NativeLocalProbeUpdateCheck::Busy,"default-update-one-pending-or-flight",diagnostic);
        if(!capture)return status(NativeLocalProbeUpdateCheck::InvalidCapture,"default-update-null-capture",diagnostic);
        if(!(capture->scene.identity==identity()) || capture->scene.generation!=wantedGeneration())
            return status(NativeLocalProbeUpdateCheck::InvalidCapture,"default-update-producer-generation",diagnostic);
        if(mCycle && mProducer.policy().stage()!=ReflectionProbeUpdateStage::DirectFaces &&
            mProducer.policy().stage()!=ReflectionProbeUpdateStage::BounceFaces)
            return status(NativeLocalProbeUpdateCheck::Busy,"default-update-await-native-phase",diagnostic);
        const auto admitted=nativeDefaultProbeCaptureAdmission(*capture,mScope,wantedPhase(),wantedFace(),mLastFrame,mLastTicket,diagnostic);
        if(admitted!=NativeLocalProbeUpdateCheck::Accepted){mCheck=admitted;return admitted;}
        if(!sameCycleSource(capture->source))
        {cancel();return status(NativeLocalProbeUpdateCheck::Stale,"default-update-cycle-source-changed",diagnostic);}
        mQueuedBytes=capture->payloadBytes;mLastFrame=capture->source.frame;mLastTicket=capture->ticket;
        mQueued=std::move(capture);mWaiting=false;
        return status(NativeLocalProbeUpdateCheck::Accepted,"accepted",diagnostic);
    }
    HRESULT poll(const NativeDefaultProbeUpdateScope& current,std::string* diagnostic=nullptr)
    {
        if(diagnostic)diagnostic->clear();
        if(!mCreated)return E_UNEXPECTED;
        if(!mScope.matches(current))invalidate();
        // Canceled/invalidated owners still drain their authoritative fence.
        // No new filter can start after cancel() reset the pending policy.
        HRESULT hr=mProducer.poll(diagnostic);
        if(FAILED(hr) && hr!=E_PENDING)
        {mCheck=NativeLocalProbeUpdateCheck::Poisoned;return hr;}
        if(mInvalidated)return mProducer.retired()?S_FALSE:E_PENDING;
        const auto publication=mProducer.published();
        if(mCycle && publication.valid() && publication.witness->generation==mGeneration && mProducer.retired())
        {
            const auto published=mRegistry->publish(mScope.source,mProducer.policy().identity(),mScope.config,publication,diagnostic);
            // The producer has already committed this native generation. A
            // rejected registry replacement cannot be rolled back to its old
            // feedback pair, so require a fresh owner instead of retrying a
            // divergent producer/registry pair. Independently held leases live.
            if(published!=NativeProbeRegistryCheck::Ready){invalidate();return E_INVALIDARG;}
            mPublished=publication;mCycle=false;mCycleSource={};mWaiting=false;
        }
        if(!mQueued)return mProducer.retired()?S_OK:E_PENDING;
        if(!mProducer.retired())return E_PENDING;
        if(!mCycle)
        {
            if(mGeneration>=invalidCompletion-1){cancel();return E_UNEXPECTED;}
            hr=mProducer.begin(++mGeneration,mQueued->source.resetFade);
            if(FAILED(hr)){cancel();return hr;}
            mCycle=true;mCycleSource=mQueued->source;
        }
        NativeProbeSourceResolution resolved;
        const auto inputs=mProducer.sourceInputs();
        const auto ready=mRegistry->resolveDefault(*mQueued,mScope.source,mProducer.policy().identity(),mGeneration,inputs,resolved,diagnostic);
        if(ready==NativeProbeRegistryCheck::NotReady || ready==NativeProbeRegistryCheck::Incompatible)
        {
            mWaiting=true;mCheck=NativeLocalProbeUpdateCheck::WaitingForNativeDependencies;
            if(diagnostic)*diagnostic="WAIT_NATIVE_DEPENDENCIES: "+*diagnostic;
            return E_PENDING;
        }
        if(ready!=NativeProbeRegistryCheck::Ready){cancel();mCheck=NativeLocalProbeUpdateCheck::InvalidCapture;return E_INVALIDARG;}
        mWaiting=false;
        auto draw=std::make_shared<CapturedDraw>(mQueued,mRegistry,mScope.source,mProducer.policy().identity(),
            mGeneration,mDevice.Get(),mQueue.Get());
        hr=mProducer.recordFace(mQueued->scene.observation,draw);
        if(FAILED(hr))
        {if(diagnostic && !draw->diagnostic.empty())*diagnostic=draw->diagnostic;cancel();return hr;}
        mQueued.reset();mQueuedBytes=0;mCheck=NativeLocalProbeUpdateCheck::Accepted;return S_OK;
    }
    NativeProbeRegistryCheck publishDependency(const ProbeSourceIdentity& source,
        const ReflectionProbeUpdateIdentity& producer,const ReflectionProbeUpdateConfig& config,
        const ReflectionProbeNativeGeneration& publication,std::string* diagnostic=nullptr)
    {
        if(!mCreated || mInvalidated || source.sourceSerial==mScope.source.sourceSerial ||
            source.cubeIndex==mScope.source.cubeIndex ||
            source.managerEpoch!=mScope.source.managerEpoch || !reflectionProbeSourceStorageCompatible(mScope.config,config))
        {if(diagnostic)*diagnostic="default-update-dependency-source-scope";return NativeProbeRegistryCheck::InvalidSource;}
        return mRegistry->publish(source,producer,config,publication,diagnostic);
    }
    NativeProbeRegistryCheck ensureBootstrapForQueued(const ReflectionProbeNativeSourceBootstrap& bootstrap,
        std::string* diagnostic=nullptr)
    {
        if(!mCreated || mInvalidated || !mQueued || mProducer.poisoned() ||
            !reflectionProbeSourceBootstrapCompatible(bootstrap,mDevice.Get(),mProducer.policy().identity().queue,
                mProducer.policy().identity().backend,mProducer.policy().identity().provider,mScope.source.managerEpoch,mScope.config) ||
            bootstrap.radiance().srv().Format!=(mScope.hdr?DXGI_FORMAT_R11G11B10_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM))
        {if(diagnostic)*diagnostic="default-update-neutral-bootstrap-scope-or-no-packet";return NativeProbeRegistryCheck::InvalidScope;}
        // Only an already admitted, sealed actual selection may introduce
        // source-only neutral rows. This never manufactures a scene witness.
        return mRegistry->installBootstraps(mQueued->selection.rows,mScope.config,bootstrap,diagnostic);
    }
    void cancel()
    {mProducer.cancel();mQueued.reset();mQueuedBytes=0;mCycle=false;mCycleSource={};mWaiting=false;}
    void invalidate()
    {
        cancel();mInvalidated=true;
        if(mRegistry)mRegistry->erase(mScope.source);
    }
    bool safeToRelease() const
    {return reflectionProbeViewerSafeToRelease(mProducer.created(),mProducer.poisoned(),mProducer.submitted(),mProducer.retired());}
    bool cycleActive() const noexcept {return mCycle;}
    bool waitingForNativeDependencies() const {return mWaiting;}
    std::size_t queuedFaces() const {return mQueued?1u:0u;}
    std::size_t queuedBytes() const {return mQueuedBytes;}
    Id generation() const {return mGeneration;}
    NativeLocalProbeUpdateCheck lastCheck() const {return mCheck;}
    const NativeDefaultProbeUpdateScope& scope() const {return mScope;}
    const ReflectionProbeGpuProducer& producer() const {return mProducer;}
    ReflectionProbeNativeGeneration published() const {return mInvalidated?ReflectionProbeNativeGeneration{}:mPublished;}
};
}
