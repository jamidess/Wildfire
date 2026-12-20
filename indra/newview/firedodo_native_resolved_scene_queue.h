// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Submission-backed native scene queue.
//
// One exclusive, unused Submission epoch owns the reservation sequence for
// scene recording, temporal resolve, appended consumers and retirement. This
// owner deliberately has no private queue or fence: the reservation passed to
// SceneResolver is the exact value later submitted and retired by Submission.
// Offscreen consumers may be appended to commands() before submit(). A later
// command-list consumer instead uses submitForConsumers(), appendConsumer(),
// finishConsumers(); exactly one such handoff may remain open at a time.
#pragma once
#include "firedodo_native_cloud_scene.h"
#include "firedodo_native_submission.h"
#include <array>

namespace firedodo_native
{
class ResolvedSceneQueue;

struct ResolvedSceneSubmission
{
    const ResolvedSceneQueue* owner=nullptr;
    Ticket scene;
    Id generation=0;
    Id reservation=0;
    unsigned slot=0;
    Frame frame{};
    Extent renderExtent{};
    Extent outputExtent{};
    std::uint32_t coverage=0;
    bool typed=false;
};

struct ResolvedSceneRecording
{
    ResolvedSceneSubmission submission{};
    ID3D12GraphicsCommandList* commands=nullptr;
    ID3D12Resource* sceneColor=nullptr;
    ID3D12Resource* finalColor=nullptr;
    ID3D12Resource* depth=nullptr;
    ID3D12Resource* motion=nullptr;
    bool valid() const
    {
        return submission.owner && submission.generation && submission.reservation &&
            submission.frame.valid() && submission.renderExtent.valid() &&
            submission.outputExtent.valid() && commands && sceneColor && finalColor && depth && motion;
    }
};

struct ResolvedSceneConsumer
{
    const ResolvedSceneQueue* owner=nullptr;
    Id generation=0;
    Id reservation=0;
    unsigned slot=0;
    Id token=0;
    bool valid() const
    { return owner && generation && reservation && token; }
};

class ResolvedSceneQueue
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    enum class Phase { Unused, Free, Recording, ConsumersOpen, Submitted, Complete };
    struct Slot
    {
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        ResolvedSceneSubmission ticket;
        Id consumerToken=0;
        Phase phase=Phase::Unused;
    };
    Submission* mTimeline=nullptr;
    SceneResolver* mResolver=nullptr;
    CloudSceneRing mScene;
    std::array<Slot,FrameRing::capacity> mSlots;
    Config mConfig{};
    unsigned mCount=0,mCursor=0,mInFlight=0;
    Id mGeneration=0,mNextReservation=1,mNextSubmit=1,mNextConsumerToken=1,
        mLastAcceptedFrame=0,mRetired=0;
    unsigned mOpenConsumers=0;
    bool mPoisoned=false;

    ResolvedSceneSubmission* stored(ResolvedSceneSubmission ticket)
    {
        if(mPoisoned || ticket.owner!=this || !ticket.generation || !ticket.reservation ||
           ticket.slot>=mCount) return nullptr;
        auto& slot=mSlots[ticket.slot];
        if(slot.phase==Phase::Free || slot.phase==Phase::Unused ||
           slot.ticket.generation!=ticket.generation ||
           slot.ticket.reservation!=ticket.reservation ||
           slot.ticket.scene.generation!=ticket.scene.generation) return nullptr;
        return &slot.ticket;
    }
    Slot* find(ResolvedSceneSubmission ticket)
    {
        auto* value=stored(ticket);
        return value?&mSlots[value->slot]:nullptr;
    }
    const Slot* find(ResolvedSceneSubmission ticket) const
    { return const_cast<ResolvedSceneQueue*>(this)->find(ticket); }
    Slot* find(ResolvedSceneConsumer consumer)
    {
        if(mPoisoned || consumer.owner!=this || !consumer.valid() ||
           consumer.slot>=mCount) return nullptr;
        auto& slot=mSlots[consumer.slot];
        if(slot.phase!=Phase::ConsumersOpen ||
           slot.ticket.generation!=consumer.generation ||
           slot.ticket.reservation!=consumer.reservation ||
           slot.ticket.slot!=consumer.slot || slot.ticket.owner!=this ||
           slot.consumerToken!=consumer.token) return nullptr;
        return &slot;
    }
    HRESULT fail(HRESULT hr)
    {
        if(FAILED(hr)) {
            mPoisoned=true;
            mScene.poison();
            if(mTimeline) mTimeline->poison();
        }
        return hr;
    }
    HRESULT update()
    {
        if(!mTimeline || mPoisoned) return E_UNEXPECTED;
        Id completed=0;
        HRESULT hr=mTimeline->retired(completed);
        if(FAILED(hr)) return fail(hr);
        if(completed<mRetired || completed>mTimeline->lastRetirementSignal())
            return fail(E_UNEXPECTED);
        if(completed==mRetired) return S_OK;
        hr=mScene.retire(reinterpret_cast<Id>(mTimeline),completed);
        if(FAILED(hr)) return fail(hr);
        mRetired=completed;
        for(unsigned n=0;n<mCount;++n)
            if(mSlots[n].phase==Phase::Submitted &&
               mSlots[n].ticket.reservation<=completed)
                mSlots[n].phase=Phase::Complete;
        return S_OK;
    }
    HRESULT beginInternal(const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,std::uint32_t coverage,bool typed,
        ResolvedSceneSubmission& ticket,const TerrainLitSceneInput* terrain=nullptr,
        bool decodeLegacySkyBeforeTerrain=false,
        const LitSceneLayerSet* geometry=nullptr,
        ID3D12Resource* water=nullptr,const WaterHybridSceneInput* hybrid=nullptr,
        AlphaSceneRecording* preWaterAlpha=nullptr,AlphaSceneRecording* postWaterAlpha=nullptr,
        ScenePostRecording* postprocess=nullptr,AlphaSceneRecording* opaqueGlow=nullptr,
        ID3D12Resource* waterDepth=nullptr,WaterSceneRecording* nativeWater=nullptr,
        const DeferredSkyColorPolicy* skyPolicy=nullptr,AlphaSceneRecording* opaqueHaze=nullptr,
        AlphaSceneRecording* opaqueFullbrightShiny=nullptr,AlphaSceneRecording* avatarAlpha=nullptr)
    {
        ticket={};
        if(!mTimeline || !mResolver || mPoisoned) return E_UNEXPECTED;
        const HRESULT skyCheck=mScene.preflightSkyColorPolicy(frame,decodeLegacySkyBeforeTerrain,skyPolicy);
        if(FAILED(skyCheck)) return skyCheck;
        if(skyPolicy && (!geometry || !kinds || !layerCount)) return E_INVALIDARG;
        if(nativeWater && (water || waterDepth || hybrid || !geometry || !kinds)) return E_INVALIDARG;
        if(nativeWater)
        {
            if(!geometry->valid()) return E_INVALIDARG;
            for(unsigned layer=0;layer<geometry->count();++layer)
            {
                const auto* input=geometry->layer(layer);
                for(auto* output:{nativeWater->outputColor(),nativeWater->outputDepth(),nativeWater->outputCoverage()})
                    if(output==input->color() || output==input->depth()) return E_INVALIDARG;
            }
        }
        if(waterDepth && (!water || hybrid || !geometry || !kinds)) return E_INVALIDARG;
        if(waterDepth)
        {
            if(!geometry->valid()) return E_INVALIDARG;
            for(unsigned layer=0;layer<geometry->count();++layer)
            {
                const auto* input=geometry->layer(layer);
                if(water==input->color() || water==input->depth() ||
                   waterDepth==input->color() || waterDepth==input->depth()) return E_INVALIDARG;
            }
        }
        if(terrain && geometry) return E_INVALIDARG;
        if(preWaterAlpha && preWaterAlpha==postWaterAlpha) return E_INVALIDARG;
        if(opaqueHaze && (nativeWater || water || waterDepth || hybrid || !geometry || !kinds ||
           opaqueHaze==preWaterAlpha || opaqueHaze==postWaterAlpha)) return E_INVALIDARG;
        if(opaqueGlow && (!postprocess || !geometry || !kinds || hybrid ||
           opaqueGlow==preWaterAlpha || opaqueGlow==postWaterAlpha || opaqueGlow==opaqueHaze)) return E_INVALIDARG;
        if(postprocess && (!geometry || !kinds || !postprocess->ready() || postprocess->recorded() ||
           postprocess->frame()!=frame.number || postprocess->extent().width!=mConfig.render.width ||
           postprocess->extent().height!=mConfig.render.height)) return E_INVALIDARG;
        if(opaqueFullbrightShiny && (!geometry || !kinds || hybrid ||
           opaqueFullbrightShiny==preWaterAlpha || opaqueFullbrightShiny==postWaterAlpha ||
           opaqueFullbrightShiny==opaqueGlow || opaqueFullbrightShiny==opaqueHaze)) return E_INVALIDARG;
        if(avatarAlpha && (!geometry || !kinds || hybrid || avatarAlpha==preWaterAlpha ||
           avatarAlpha==postWaterAlpha || avatarAlpha==opaqueGlow || avatarAlpha==opaqueHaze ||
           avatarAlpha==opaqueFullbrightShiny)) return E_INVALIDARG;
        for(auto* alpha:{preWaterAlpha,postWaterAlpha,opaqueGlow,opaqueHaze,opaqueFullbrightShiny,avatarAlpha})
            if(alpha && (!alpha->ready() || alpha->recorded() || alpha->frame()!=frame.number ||
               alpha->extent().width!=mConfig.render.width ||
               alpha->extent().height!=mConfig.render.height)) return E_INVALIDARG;
        HRESULT hr=update(); if(FAILED(hr)) return hr;
        // A terrain producer can belong to an already-running diagnostic frame,
        // while this queue owns a fresh temporal resolver epoch. Preserve the
        // immutable source frame number and exposure, but make that first
        // terrain-only admission an explicit history reset.
        if((terrain || geometry) && !layerCount && !mLastAcceptedFrame && frame.reset==Reset::None)
        {
            frame.previous=0;
            frame.reset=Reset::FirstFrame;
        }
        // Temporal history is an ordered stream. The preceding recording must
        // be sealed and submitted before another reservation may be recorded;
        // submitted frames may still occupy all three GPU in-flight slots.
        if(mNextReservation!=mNextSubmit || mOpenConsumers) return E_PENDING;
        if(!frame.valid() || frame.number<=mLastAcceptedFrame ||
           (mLastAcceptedFrame && frame.reset==Reset::None && frame.previous!=mLastAcceptedFrame) ||
           mGeneration==invalidCompletion-1 || mNextReservation==invalidCompletion)
            return E_INVALIDARG;
        unsigned chosen=mCount;
        for(unsigned n=0;n<mCount;++n) {
            const unsigned index=(mCursor+n)%mCount;
            if(mSlots[index].phase==Phase::Free) { chosen=index; break; }
        }
        if(chosen==mCount) return E_PENDING;
        auto& slot=mSlots[chosen];
        hr=mScene.preflightNativeWater(chosen,nativeWater,frame);
        if(FAILED(hr)) return hr;
        hr=mScene.preflightWater(chosen,water,waterDepth,hybrid!=nullptr);
        if(FAILED(hr)) return hr;
        if(preWaterAlpha || postWaterAlpha || postprocess || opaqueGlow || opaqueHaze || opaqueFullbrightShiny || avatarAlpha)
        {
            // Reject caller input before opening the command list, so a failed
            // admission leaves this slot available for the next valid request.
            Com<ID3D12Device> device;
            hr=slot.list->GetDevice(IID_PPV_ARGS(&device));
            if(FAILED(hr)) return fail(hr);
            for(auto* alpha:{preWaterAlpha,postWaterAlpha,opaqueGlow,opaqueHaze,opaqueFullbrightShiny,avatarAlpha})
                if(alpha && !alpha->matchesDevice(device.Get())) return E_INVALIDARG;
            if(postprocess && !postprocess->matchesDevice(device.Get())) return E_INVALIDARG;
        }
        hr=slot.allocator->Reset();
        if(SUCCEEDED(hr)) hr=slot.list->Reset(slot.allocator.Get(),nullptr);
        if(FAILED(hr)) return fail(hr);
        Ticket scene;
        if(geometry)
        {
            if(kinds)
                hr=mScene.recordResolvedTyped(chosen,slot.list.Get(),layers,kinds,
                    layerCount,frame,*geometry,*mResolver,mNextReservation,scene,
                    decodeLegacySkyBeforeTerrain,water,hybrid,preWaterAlpha,postWaterAlpha,postprocess,opaqueGlow,waterDepth,nativeWater,skyPolicy,opaqueHaze,opaqueFullbrightShiny,avatarAlpha);
            else if(!layerCount)
                hr=mScene.recordResolved(chosen,slot.list.Get(),*geometry,*mResolver,
                    mNextReservation,scene);
            else hr=E_INVALIDARG;
        }
        else
            hr=terrain && !layerCount?mScene.recordResolved(chosen,slot.list.Get(),*terrain,frame,
                *mResolver,mNextReservation,scene):kinds?(terrain?mScene.recordResolvedTyped(chosen,slot.list.Get(),layers,kinds,
                layerCount,frame,*terrain,*mResolver,mNextReservation,scene,
                decodeLegacySkyBeforeTerrain):
                mScene.recordResolvedTyped(chosen,slot.list.Get(),layers,kinds,layerCount,
                frame,*mResolver,mNextReservation,scene)):
                mScene.recordResolved(chosen,slot.list.Get(),layers,layerCount,frame,
                    *mResolver,mNextReservation,scene);
        if(FAILED(hr)) return mScene.poisoned()?fail(hr):hr;
        slot.phase=Phase::Recording;
        slot.ticket={this,scene,++mGeneration,mNextReservation,chosen,frame,
            mConfig.render,mConfig.output,coverage,typed};
        ++mNextReservation;
        mLastAcceptedFrame=frame.number;
        mCursor=(chosen+1)%mCount;
        ++mInFlight;
        ticket=slot.ticket;
        return S_OK;
    }
public:
    ResolvedSceneQueue()=default;
    ResolvedSceneQueue(const ResolvedSceneQueue&)=delete;
    ResolvedSceneQueue& operator=(const ResolvedSceneQueue&)=delete;

    HRESULT create(ID3D12Device* device,Submission& timeline,SceneResolver& resolver,
        Config config,unsigned slots)
    {
        if(mTimeline || mCount) return E_UNEXPECTED;
        if(!device || !config.valid() || !slots || slots>FrameRing::capacity ||
           !timeline.valid() || timeline.poisoned() || timeline.stopped() ||
           timeline.lastSubmitted() || timeline.lastRetirementSignal()) return E_INVALIDARG;
        HRESULT hr=timeline.validateDevice(device); if(FAILED(hr)) return hr;
        std::array<Slot,FrameRing::capacity> candidates;
        for(unsigned n=0;n<slots;++n) {
            hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&candidates[n].allocator));
            if(SUCCEEDED(hr)) hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                candidates[n].allocator.Get(),nullptr,IID_PPV_ARGS(&candidates[n].list));
            if(SUCCEEDED(hr)) hr=candidates[n].list->Close();
            if(FAILED(hr)) return hr;
            candidates[n].phase=Phase::Free;
        }
        hr=mScene.create(device,config,slots,reinterpret_cast<Id>(this),
            reinterpret_cast<Id>(&timeline));
        if(FAILED(hr)) return hr;
        mSlots=std::move(candidates); mTimeline=&timeline; mResolver=&resolver;
        mConfig=config; mCount=slots;
        return S_OK;
    }
    HRESULT begin(const CloudOutputSnapshot& snapshot,Frame frame,
        ResolvedSceneSubmission& ticket)
    {
        const CloudOutputSnapshot* layers[]={&snapshot};
        return beginInternal(layers,nullptr,1,frame,0,false,ticket);
    }
    HRESULT begin(const SpecialSceneInput& input,ResolvedSceneSubmission& ticket)
    {
        if(!input.valid()) { ticket={}; return E_INVALIDARG; }
        if(input.extent().width!=mConfig.render.width ||
           input.extent().height!=mConfig.render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return beginInternal(input.snapshots(),kinds.data(),input.count(),input.frame(),
            input.coverage(),true,ticket);
    }
    HRESULT begin(const SpecialSceneInput& input,const TerrainLitSceneInput& terrain,
        ResolvedSceneSubmission& ticket,bool decodeLegacySkyBeforeTerrain=false)
    {
        if(!input.valid() || !terrain.valid() ||
           input.frame().number!=terrain.frame().number ||
           input.extent().width!=terrain.extent().width ||
           input.extent().height!=terrain.extent().height ||
           input.extent().width!=mConfig.render.width ||
           input.extent().height!=mConfig.render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return beginInternal(input.snapshots(),kinds.data(),input.count(),input.frame(),
            input.coverage()|terrain.coverage(),true,ticket,&terrain,
            decodeLegacySkyBeforeTerrain);
    }
    HRESULT begin(const SpecialSceneInput& input,const LitSceneLayerSet& geometry,
        ResolvedSceneSubmission& ticket,bool decodeLegacySkyBeforeGeometry=false,
        ID3D12Resource* water=nullptr,const WaterHybridSceneInput* hybrid=nullptr,
        AlphaSceneRecording* preWaterAlpha=nullptr,AlphaSceneRecording* postWaterAlpha=nullptr,
        ScenePostRecording* postprocess=nullptr,AlphaSceneRecording* opaqueGlow=nullptr,
        ID3D12Resource* waterDepth=nullptr,WaterSceneRecording* nativeWater=nullptr,
        const DeferredSkyColorPolicy* skyPolicy=nullptr,AlphaSceneRecording* opaqueHaze=nullptr,
        AlphaSceneRecording* opaqueFullbrightShiny=nullptr,AlphaSceneRecording* avatarAlpha=nullptr)
    {
        if(!input.valid() || !geometry.valid() ||
           input.frame().number!=geometry.frame().number ||
           input.extent().width!=geometry.extent().width ||
           input.extent().height!=geometry.extent().height ||
           input.extent().width!=mConfig.render.width ||
           input.extent().height!=mConfig.render.height) { ticket={}; return E_INVALIDARG; }
        if((waterDepth && (!water || hybrid)) ||
           (hybrid && (!water || !hybrid->matches(input.frame(),input.extent()))))
            { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return beginInternal(input.snapshots(),kinds.data(),input.count(),input.frame(),
            input.coverage()|geometry.coverage()|((water || nativeWater)?Coverage::Water:0u)|
                ((preWaterAlpha || postWaterAlpha || opaqueGlow || opaqueFullbrightShiny || avatarAlpha)?Coverage::Alpha:0u),true,ticket,nullptr,
            decodeLegacySkyBeforeGeometry,&geometry,water,hybrid,preWaterAlpha,postWaterAlpha,postprocess,opaqueGlow,waterDepth,nativeWater,skyPolicy,opaqueHaze,opaqueFullbrightShiny,avatarAlpha);
    }
    HRESULT begin(const TerrainLitSceneInput& terrain,ResolvedSceneSubmission& ticket)
    {
        if(!terrain.valid() || terrain.extent().width!=mConfig.render.width ||
           terrain.extent().height!=mConfig.render.height) { ticket={}; return E_INVALIDARG; }
        return beginInternal(nullptr,nullptr,0,terrain.frame(),terrain.coverage(),true,
            ticket,&terrain);
    }
    HRESULT begin(const LitSceneLayerSet& geometry,ResolvedSceneSubmission& ticket)
    {
        if(!geometry.valid() || geometry.extent().width!=mConfig.render.width ||
           geometry.extent().height!=mConfig.render.height) { ticket={}; return E_INVALIDARG; }
        return beginInternal(nullptr,nullptr,0,geometry.frame(),geometry.coverage(),true,
            ticket,nullptr,false,&geometry);
    }
    ID3D12GraphicsCommandList* commands(ResolvedSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?slot->list.Get():nullptr;
    }
    ID3D12Resource* finalColor(ResolvedSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.finalColor(ticket.scene):nullptr;
    }
    ID3D12Resource* depth(ResolvedSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.depth(ticket.scene):nullptr;
    }
    ID3D12Resource* motion(ResolvedSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.motion(ticket.scene):nullptr;
    }
    HRESULT recording(ResolvedSceneSubmission ticket,ResolvedSceneRecording& output) const
    {
        output={};
        const auto* slot=find(ticket);
        if(!slot) return E_INVALIDARG;
        if(slot->phase!=Phase::Recording) return E_PENDING;
        output={slot->ticket,slot->list.Get(),mScene.color(ticket.scene),mScene.finalColor(ticket.scene),
            mScene.depth(ticket.scene),mScene.motion(ticket.scene)};
        if(!output.valid()) { output={}; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT submitForConsumers(ResolvedSceneSubmission ticket,ResolvedSceneConsumer& consumer)
    {
        consumer={};
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording || mOpenConsumers) return E_INVALIDARG;
        if(ticket.reservation!=mNextSubmit) return E_PENDING;
        HRESULT hr=slot->list->Close();
        if(FAILED(hr)) return fail(hr);
        hr=mScene.seal(ticket.scene,ticket.reservation);
        if(FAILED(hr)) return fail(hr);
        hr=mTimeline->submit(slot->list.Get(),ticket.reservation);
        if(FAILED(hr)) return fail(hr);
        slot->phase=Phase::ConsumersOpen;
        if(mNextConsumerToken==invalidCompletion) return fail(E_UNEXPECTED);
        slot->consumerToken=mNextConsumerToken++;
        consumer={this,ticket.generation,ticket.reservation,ticket.slot,slot->consumerToken};
        ++mOpenConsumers;
        ++mNextSubmit;
        return S_OK;
    }
    HRESULT appendConsumer(ResolvedSceneConsumer consumer,ID3D12GraphicsCommandList* commands)
    {
        auto* slot=find(consumer);
        if(!slot) return E_INVALIDARG;
        const HRESULT hr=mTimeline->appendConsumer(commands,consumer.reservation);
        // Caller validation (missing/wrong-device list) does not make already
        // submitted producer work uncertain. Only timeline/device failure is
        // terminal for the epoch.
        return hr==E_INVALIDARG?hr:(FAILED(hr)?fail(hr):hr);
    }
    HRESULT finishConsumers(ResolvedSceneConsumer consumer)
    {
        auto* slot=find(consumer);
        if(!slot) return E_INVALIDARG;
        const HRESULT hr=mTimeline->finishConsumers(consumer.reservation);
        if(FAILED(hr)) return fail(hr);
        slot->phase=Phase::Submitted;
        slot->consumerToken=0;
        --mOpenConsumers;
        return S_OK;
    }
    HRESULT submit(ResolvedSceneSubmission ticket)
    {
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording) return E_INVALIDARG;
        if(ticket.reservation!=mNextSubmit) return E_PENDING;
        HRESULT hr=slot->list->Close();
        if(FAILED(hr)) return fail(hr);
        hr=mScene.seal(ticket.scene,ticket.reservation);
        if(FAILED(hr)) return fail(hr);
        hr=mTimeline->submit(slot->list.Get(),ticket.reservation);
        if(FAILED(hr)) return fail(hr);
        slot->phase=Phase::Submitted;
        hr=mTimeline->finishConsumers(ticket.reservation);
        if(FAILED(hr)) return fail(hr);
        ++mNextSubmit;
        return S_OK;
    }
    HRESULT ready(ResolvedSceneSubmission ticket)
    {
        auto* slot=find(ticket);
        if(!slot) return E_INVALIDARG;
        if(slot->phase==Phase::ConsumersOpen) return E_PENDING;
        if(slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)
            return E_INVALIDARG;
        HRESULT hr=update(); if(FAILED(hr)) return hr;
        return slot->phase==Phase::Complete?S_OK:E_PENDING;
    }
    HRESULT wait(ResolvedSceneSubmission ticket,DWORD timeout=5000)
    {
        if(timeout==INFINITE) return E_INVALIDARG;
        auto* slot=find(ticket);
        if(!slot) return E_INVALIDARG;
        if(slot->phase==Phase::ConsumersOpen) return E_PENDING;
        if(slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)
            return E_INVALIDARG;
        HRESULT hr=mTimeline->waitRetired(ticket.reservation,timeout);
        if(FAILED(hr)) return hr;
        hr=update(); if(FAILED(hr)) return hr;
        slot=find(ticket);
        return slot && slot->phase==Phase::Complete?S_OK:E_UNEXPECTED;
    }
    HRESULT release(ResolvedSceneSubmission ticket)
    {
        auto* slot=find(ticket); if(!slot) return E_INVALIDARG;
        const HRESULT hr=ready(ticket); if(FAILED(hr)) return hr;
        slot=find(ticket); if(!slot) return E_UNEXPECTED;
        slot->ticket={}; slot->consumerToken=0; slot->phase=Phase::Free;
        --mInFlight;
        return S_OK;
    }
    void poison() { fail(E_FAIL); }
    bool poisoned() const { return mPoisoned || mScene.poisoned() ||
        (mTimeline && mTimeline->poisoned()); }
    unsigned inFlight() const { return mInFlight; }
    unsigned openConsumers() const { return mOpenConsumers; }
};
}
