// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_compose.h"
#include "firedodo_native_scene_resolve.h"
#include "firedodo_native_special_scene.h"
#include "firedodo_native_terrain_compose.h"
#include "firedodo_native_water_hybrid_compose.h"
#include "firedodo_native_targets.h"
#include "firedodo_native_alpha_blend_scene.h"
#include "firedodo_native_scene_post_recording.h"
#include "firedodo_native_glow_alpha_clear.h"
#include "firedodo_native_water_scene_recording.h"
#include "firedodo_native_deferred_sky_policy.h"
#include <array>
#include <memory>
#include <wrl/client.h>

namespace firedodo_native
{
// Up to three native whole-frame slots on one direct queue and monotonic fence.
// Each slot accepts the five ordered WindLight sources (haze, optional textured
// sun, optional moon, stars and clouds); omitted sources consume no layer.
// The caller owns command submission and retains this object, every snapshot
// and every command context through retirement. record() covers the complete
// Scene -> Resolve -> Compose resource sequence and leaves finalColor in
// COPY_SOURCE. seal() must be called after every command-list consumer has been
// appended and before that slot is submitted. A retired slot can be reused.
class CloudSceneRing
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    enum class Phase { Free, Recording, Submitted };
    struct Slot
    {
        std::unique_ptr<Targets> targets;
        CloudEmissiveComposer composer;
        std::array<TerrainLitSceneComposer,LitSceneLayerSet::capacity> geometryComposers;
        WaterSceneComposer waterComposer;
        std::unique_ptr<WaterHybridSceneComposer> hybridWaterComposer;
        std::unique_ptr<GlowAlphaClear> glowClear;
        Com<ID3D12DescriptorHeap> rtv,dsv;
        UINT rtvStride=0;
        Ticket ticket;
        Id signal=0;
        Phase phase=Phase::Free;
        bool reused=false;
        DeferredSkyColorPolicy skyPolicy{};
        bool hasSkyPolicy=false;
    };
    std::array<std::unique_ptr<Slot>,FrameRing::capacity> mSlots;
    std::unique_ptr<FrameRing> mRing;
    Com<ID3D12Device> mDevice;
    std::unique_ptr<SceneColorPreprocessor> mLegacySkyPreprocessor;
    unsigned mCount=0;
    Id mFenceIdentity=0;
    bool mPoisoned=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    CloudSceneRing()=default;
    CloudSceneRing(const CloudSceneRing&)=delete;
    CloudSceneRing& operator=(const CloudSceneRing&)=delete;

    HRESULT create(ID3D12Device* device,Config config,unsigned slots,Id owner,Id fenceIdentity)
    {
        if(mRing || mCount) return E_UNEXPECTED;
        if(!device || !config.valid() || !slots || slots>FrameRing::capacity ||
           !owner || !fenceIdentity) return E_INVALIDARG;
        std::array<std::unique_ptr<Slot>,FrameRing::capacity> candidates;
        for(unsigned n=0;n<slots;++n) {
            candidates[n]=std::make_unique<Slot>();
            candidates[n]->targets=std::make_unique<Targets>();
            HRESULT hr=candidates[n]->targets->create(device,config);
            if(FAILED(hr)) return hr;
            hr=candidates[n]->composer.create(device);
            if(FAILED(hr)) return hr;
            for(auto& composer:candidates[n]->geometryComposers)
            {
                hr=composer.create(device);
                if(FAILED(hr)) return hr;
            }
            hr=candidates[n]->waterComposer.create(device);
            if(FAILED(hr)) return hr;
            D3D12_DESCRIPTOR_HEAP_DESC descriptor={};
            descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; descriptor.NumDescriptors=2;
            hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidates[n]->rtv));
            if(FAILED(hr)) return hr;
            descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; descriptor.NumDescriptors=1;
            hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidates[n]->dsv));
            if(FAILED(hr)) return hr;
            candidates[n]->rtvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            auto colorHandle=candidates[n]->rtv->GetCPUDescriptorHandleForHeapStart();
            auto motionHandle=colorHandle; motionHandle.ptr+=candidates[n]->rtvStride;
            device->CreateRenderTargetView(candidates[n]->targets->color.Get(),nullptr,colorHandle);
            device->CreateRenderTargetView(candidates[n]->targets->motion.Get(),nullptr,motionHandle);
            D3D12_DEPTH_STENCIL_VIEW_DESC depthView={};
            depthView.Format=DXGI_FORMAT_D32_FLOAT;
            depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(candidates[n]->targets->depth.Get(),&depthView,
                candidates[n]->dsv->GetCPUDescriptorHandleForHeapStart());
        }
        auto ring=std::make_unique<FrameRing>(owner,fenceIdentity,config);
        if(ring->poisoned()) return E_INVALIDARG;
        mSlots=std::move(candidates); mRing=std::move(ring); mDevice=device; mCount=slots;
        mFenceIdentity=fenceIdentity; return S_OK;
    }

    // Validate water before reserving a scene slot or resetting its commands.
    // Producer inputs cannot alias any ring-owned output generation.
    HRESULT preflightWater(unsigned index,ID3D12Resource* water,
        ID3D12Resource* waterDepth=nullptr,bool hybrid=false,ID3D12Resource* waterCoverage=nullptr) const
    {
        if(!mRing || mPoisoned) return E_UNEXPECTED;
        if(index>=mCount) return E_INVALIDARG;
        const auto& slot=*mSlots[index];
        if(slot.phase!=Phase::Free) return E_PENDING;
        if(!water) return (waterDepth || waterCoverage)?E_INVALIDARG:S_OK;
        if(hybrid) return (waterDepth || waterCoverage)?E_INVALIDARG:S_OK;
        const auto extent=mRing->config().render;
        if(!slot.waterComposer.validInputs(water,slot.targets->color.Get(),extent.width,extent.height,
            waterDepth,waterDepth?slot.targets->depth.Get():nullptr,waterCoverage)) return E_INVALIDARG;
        for(unsigned other=0;other<mCount;++other)
        {
            const auto& targets=*mSlots[other]->targets;
            for(auto* output:{targets.color.Get(),targets.depth.Get(),targets.motion.Get(),
                targets.resolved.Get(),targets.finalColor.Get()})
                if(output==water || (waterDepth && output==waterDepth) || (waterCoverage && output==waterCoverage)) return E_INVALIDARG;
        }
        return S_OK;
    }

    HRESULT preflightNativeWater(unsigned index,WaterSceneRecording* water,Frame frame) const
    {
        if(!water) return S_OK;
        if(!mRing || mPoisoned) return E_UNEXPECTED;
        if(index>=mCount) return E_INVALIDARG;
        const auto& slot=*mSlots[index];
        if(slot.phase!=Phase::Free) return E_PENDING;
        const auto extent=mRing->config().render;
        if(!water->ready() || water->recorded() || !water->matchesDevice(mDevice.Get()) ||
           water->frame()!=frame.number || water->extent().width!=extent.width ||
           water->extent().height!=extent.height || !water->outputColor() ||
           !water->outputDepth()) return E_INVALIDARG;
        HRESULT hr=water->preflight(slot.targets->color.Get(),slot.targets->depth.Get());
        if(FAILED(hr)) return hr;
        if(water->preservesSceneAlpha()!=bool(water->outputCoverage())) return E_INVALIDARG;
        return preflightWater(index,water->outputColor(),water->outputDepth(),false,water->outputCoverage());
    }

    // Check before allocator/list reset. Shared preprocessing is immutable
    // while earlier consumers may be in flight. Changed scale needs a new
    // retired queue epoch rather than releasing the old owner's resources.
    HRESULT preflightSkyColorPolicy(Frame frame,bool decode,const DeferredSkyColorPolicy* policy) const
    {
        if(!mRing || mPoisoned) return E_UNEXPECTED;
        const auto extent=mRing->config().render;
        if(policy && (!decode || !policy->valid() || policy->frameId!=frame.number ||
           policy->extent.width!=extent.width || policy->extent.height!=extent.height)) return E_INVALIDARG;
        const float scale=policy?policy->scale():1.f;
        if(decode && mLegacySkyPreprocessor && mLegacySkyPreprocessor->skyHdrScale()!=scale)
            return E_INVALIDARG;
        return S_OK;
    }

    HRESULT record(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot& snapshot,Frame frame,Ticket& ticket)
    {
        const CloudOutputSnapshot* layers[]={&snapshot};
        return recordInternal(index,list,layers,nullptr,1,frame,nullptr,0,ticket);
    }

    HRESULT record(unsigned index,ID3D12GraphicsCommandList* list,
        const SpecialSceneInput& input,Ticket& ticket)
    {
        if(!input.valid()) { ticket={}; return E_INVALIDARG; }
        const auto extent=input.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return recordInternal(index,list,input.snapshots(),kinds.data(),input.count(),
            input.frame(),nullptr,0,ticket);
    }

    HRESULT record(unsigned index,ID3D12GraphicsCommandList* list,
        const SpecialSceneInput& input,const TerrainLitSceneInput& terrain,Ticket& ticket)
    {
        if(!input.valid() || !terrain.valid() ||
           input.frame().number!=terrain.frame().number ||
           input.extent().width!=terrain.extent().width ||
           input.extent().height!=terrain.extent().height) { ticket={}; return E_INVALIDARG; }
        const auto extent=input.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return recordInternal(index,list,input.snapshots(),kinds.data(),input.count(),
            input.frame(),nullptr,0,ticket,&terrain);
    }

    HRESULT record(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,unsigned layerCount,Frame frame,Ticket& ticket)
    { return recordInternal(index,list,layers,nullptr,layerCount,frame,nullptr,0,ticket); }

    HRESULT recordTyped(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,Ticket& ticket)
    {
        if(!kinds) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,layers,kinds,layerCount,frame,nullptr,0,ticket);
    }

    HRESULT recordTyped(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,const TerrainLitSceneInput& terrain,Ticket& ticket)
    {
        if(!kinds) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,layers,kinds,layerCount,frame,nullptr,0,ticket,&terrain);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot& snapshot,Frame frame,SceneResolver& resolver,
        Id reservation,Ticket& ticket)
    {
        const CloudOutputSnapshot* layers[]={&snapshot};
        return recordInternal(index,list,layers,nullptr,1,frame,&resolver,reservation,ticket);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const SpecialSceneInput& input,SceneResolver& resolver,Id reservation,Ticket& ticket)
    {
        if(!input.valid()) { ticket={}; return E_INVALIDARG; }
        const auto extent=input.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return recordInternal(index,list,input.snapshots(),kinds.data(),input.count(),
            input.frame(),&resolver,reservation,ticket);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const SpecialSceneInput& input,const TerrainLitSceneInput& terrain,
        SceneResolver& resolver,Id reservation,Ticket& ticket)
    {
        if(!input.valid() || !terrain.valid() ||
           input.frame().number!=terrain.frame().number ||
           input.extent().width!=terrain.extent().width ||
           input.extent().height!=terrain.extent().height) { ticket={}; return E_INVALIDARG; }
        const auto extent=input.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return recordInternal(index,list,input.snapshots(),kinds.data(),input.count(),
            input.frame(),&resolver,reservation,ticket,&terrain);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const SpecialSceneInput& input,const LitSceneLayerSet& geometry,
        SceneResolver& resolver,Id reservation,Ticket& ticket,
        bool decodeLegacySkyBeforeGeometry=false,const DeferredSkyColorPolicy* skyPolicy=nullptr,AlphaSceneRecording* opaqueHaze=nullptr,
        AlphaSceneRecording* opaqueFullbrightShiny=nullptr,AlphaSceneRecording* avatarAlpha=nullptr)
    {
        if(!input.valid() || !geometry.valid() ||
           input.frame().number!=geometry.frame().number ||
           input.extent().width!=geometry.extent().width ||
           input.extent().height!=geometry.extent().height) { ticket={}; return E_INVALIDARG; }
        const auto extent=input.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        return recordInternal(index,list,input.snapshots(),kinds.data(),input.count(),
            input.frame(),&resolver,reservation,ticket,nullptr,
            decodeLegacySkyBeforeGeometry,&geometry,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,skyPolicy,opaqueHaze,opaqueFullbrightShiny,avatarAlpha);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const TerrainLitSceneInput& terrain,SceneResolver& resolver,
        Id reservation,Ticket& ticket)
    { return recordResolved(index,list,terrain,terrain.frame(),resolver,reservation,ticket); }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const TerrainLitSceneInput& terrain,Frame frame,SceneResolver& resolver,
        Id reservation,Ticket& ticket)
    {
        if(!terrain.valid() || !frame.valid() || frame.number!=terrain.frame().number)
            { ticket={}; return E_INVALIDARG; }
        const auto extent=terrain.extent();
        if(!mRing || extent.width!=mRing->config().render.width ||
           extent.height!=mRing->config().render.height) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,nullptr,nullptr,0,frame,
            &resolver,reservation,ticket,&terrain);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const LitSceneLayerSet& geometry,SceneResolver& resolver,
        Id reservation,Ticket& ticket)
    {
        if(!geometry.valid()) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,nullptr,nullptr,0,geometry.frame(),
            &resolver,reservation,ticket,nullptr,false,&geometry);
    }

    HRESULT recordResolved(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,unsigned layerCount,Frame frame,
        SceneResolver& resolver,Id reservation,Ticket& ticket)
    { return recordInternal(index,list,layers,nullptr,layerCount,frame,&resolver,reservation,ticket); }

    HRESULT recordResolvedTyped(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,SceneResolver& resolver,Id reservation,Ticket& ticket)
    {
        if(!kinds) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,layers,kinds,layerCount,frame,&resolver,reservation,ticket);
    }

    HRESULT recordResolvedTyped(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,const TerrainLitSceneInput& terrain,
        SceneResolver& resolver,Id reservation,Ticket& ticket,
        bool decodeLegacySkyBeforeTerrain=false)
    {
        if(!kinds) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,layers,kinds,layerCount,frame,&resolver,reservation,
            ticket,&terrain,decodeLegacySkyBeforeTerrain);
    }

    HRESULT recordResolvedTyped(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,const LitSceneLayerSet& geometry,
        SceneResolver& resolver,Id reservation,Ticket& ticket,
        bool decodeLegacySkyBeforeGeometry=false,
        ID3D12Resource* water=nullptr,const WaterHybridSceneInput* hybrid=nullptr,
        AlphaSceneRecording* preWaterAlpha=nullptr,AlphaSceneRecording* postWaterAlpha=nullptr,
        ScenePostRecording* postprocess=nullptr,AlphaSceneRecording* opaqueGlow=nullptr,
        ID3D12Resource* waterDepth=nullptr,WaterSceneRecording* nativeWater=nullptr,
        const DeferredSkyColorPolicy* skyPolicy=nullptr,AlphaSceneRecording* opaqueHaze=nullptr,
        AlphaSceneRecording* opaqueFullbrightShiny=nullptr,AlphaSceneRecording* avatarAlpha=nullptr)
    {
        if(!kinds) { ticket={}; return E_INVALIDARG; }
        return recordInternal(index,list,layers,kinds,layerCount,frame,&resolver,reservation,
            ticket,nullptr,decodeLegacySkyBeforeGeometry,&geometry,water,hybrid,preWaterAlpha,postWaterAlpha,postprocess,opaqueGlow,waterDepth,nativeWater,skyPolicy,opaqueHaze,opaqueFullbrightShiny,avatarAlpha);
    }

private:
    HRESULT recordInternal(unsigned index,ID3D12GraphicsCommandList* list,
        const CloudOutputSnapshot* const* layers,const SpecialSourceKind* kinds,
        unsigned layerCount,Frame frame,
        SceneResolver* resolver,Id reservation,Ticket& ticket,
        const TerrainLitSceneInput* terrain=nullptr,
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
        if(!mRing || mPoisoned) return E_UNEXPECTED;
        if(index>=mCount) return E_INVALIDARG;
        auto& slot=*mSlots[index];
        if(slot.phase!=Phase::Free) return E_PENDING;
        const HRESULT skyCheck=preflightSkyColorPolicy(frame,decodeLegacySkyBeforeTerrain,skyPolicy);
        if(FAILED(skyCheck)) return skyCheck;
        if(nativeWater)
        {
            if(water || waterDepth || hybrid || !geometry || !kinds) return E_INVALIDARG;
            const HRESULT nativeCheck=preflightNativeWater(index,nativeWater,frame);
            if(FAILED(nativeCheck)) return nativeCheck;
            water=nativeWater->outputColor(); waterDepth=nativeWater->outputDepth();
        }
        const HRESULT waterCheck=preflightWater(index,water,waterDepth,hybrid!=nullptr);
        if(FAILED(waterCheck)) return waterCheck;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !frame.valid() ||
            (resolver && (!reservation || reservation==invalidCompletion)) ||
            layerCount>CloudEmissiveComposer::maxLayers ||
            (layerCount && !layers) || (!layerCount && !terrain && !geometry) ||
            (terrain && geometry) ||
            (decodeLegacySkyBeforeTerrain &&
             ((!terrain && !geometry) || !layerCount || !kinds || !resolver || !reservation)))
            return E_INVALIDARG;
        if(terrain && (!terrain->valid() || terrain->frame().number!=frame.number ||
           terrain->extent().width!=mRing->config().render.width ||
           terrain->extent().height!=mRing->config().render.height)) return E_INVALIDARG;
        if(geometry && (!geometry->valid() || geometry->frame().number!=frame.number ||
           geometry->extent().width!=mRing->config().render.width ||
           geometry->extent().height!=mRing->config().render.height)) return E_INVALIDARG;
        if(waterDepth)
        {
            if(!geometry || !kinds || hybrid || !water) return E_INVALIDARG;
            Com<ID3D12Device> commandDevice;
            Com<IUnknown> commandIdentity,sceneIdentity;
            if(FAILED(list->GetDevice(IID_PPV_ARGS(&commandDevice))) ||
               FAILED(commandDevice.As(&commandIdentity)) || FAILED(mDevice.As(&sceneIdentity)) ||
               commandIdentity.Get()!=sceneIdentity.Get()) return E_INVALIDARG;
            for(unsigned layer=0;layer<geometry->count();++layer)
            {
                const auto* input=geometry->layer(layer);
                if(water==input->color() || water==input->depth() ||
                   waterDepth==input->color() || waterDepth==input->depth() ||
                   (nativeWater && nativeWater->outputCoverage() &&
                    (nativeWater->outputCoverage()==input->color() || nativeWater->outputCoverage()==input->depth()))) return E_INVALIDARG;
            }
        }
        if(preWaterAlpha && preWaterAlpha==postWaterAlpha) return E_INVALIDARG;
        if(opaqueHaze && (nativeWater || water || waterDepth || hybrid || !geometry || !kinds ||
           opaqueHaze==preWaterAlpha || opaqueHaze==postWaterAlpha)) return E_INVALIDARG;
        if(opaqueGlow && (!postprocess || !geometry || !kinds || hybrid ||
           opaqueGlow==preWaterAlpha || opaqueGlow==postWaterAlpha || opaqueGlow==opaqueHaze)) return E_INVALIDARG;
        if(opaqueFullbrightShiny && (!geometry || !kinds || hybrid ||
           opaqueFullbrightShiny==preWaterAlpha || opaqueFullbrightShiny==postWaterAlpha ||
           opaqueFullbrightShiny==opaqueGlow || opaqueFullbrightShiny==opaqueHaze)) return E_INVALIDARG;
        if(avatarAlpha && (!geometry || !kinds || hybrid || avatarAlpha==preWaterAlpha ||
           avatarAlpha==postWaterAlpha || avatarAlpha==opaqueGlow || avatarAlpha==opaqueHaze ||
           avatarAlpha==opaqueFullbrightShiny)) return E_INVALIDARG;
        for(auto* alpha:{preWaterAlpha,postWaterAlpha,opaqueGlow,opaqueHaze,opaqueFullbrightShiny,avatarAlpha})
            if(alpha && (!alpha->ready() || alpha->recorded() || !alpha->matchesDevice(mDevice.Get()) ||
               alpha->frame()!=frame.number ||
               alpha->extent().width!=mRing->config().render.width ||
               alpha->extent().height!=mRing->config().render.height)) return E_INVALIDARG;
        if(postprocess && (!postprocess->ready() || postprocess->recorded() ||
           !postprocess->matchesDevice(mDevice.Get()) || postprocess->frame()!=frame.number ||
           postprocess->extent().width!=mRing->config().render.width ||
           postprocess->extent().height!=mRing->config().render.height)) return E_INVALIDARG;
        if(postprocess && !slot.glowClear)
        {
            auto candidate=std::make_unique<GlowAlphaClear>();
            const HRESULT created=candidate->create(mDevice.Get());
            if(FAILED(created)) return created;
            slot.glowClear=std::move(candidate);
        }
        for(unsigned n=0;n<layerCount;++n)
            if(!layers[n] || layers[n]->count()!=4 || !layers[n]->resource(3)) return E_INVALIDARG;
        const float skyScale=skyPolicy?skyPolicy->scale():1.f;
        if(decodeLegacySkyBeforeTerrain && !mLegacySkyPreprocessor)
        {
            auto candidate=std::make_unique<SceneColorPreprocessor>();
            const HRESULT created=candidate->create(mDevice.Get(),mRing->config().render,
                SceneColorPreparation::LegacySkyGBuffer,skyScale);
            if(FAILED(created)) return created;
            mLegacySkyPreprocessor=std::move(candidate);
        }
        if(hybrid)
        {
            if(!water || !hybrid->matches(frame,mRing->config().render)) return E_INVALIDARG;
            if(!slot.hybridWaterComposer)
            {
                auto candidate=std::make_unique<WaterHybridSceneComposer>();
                const HRESULT created=candidate->create(mDevice.Get());
                if(FAILED(created)) return created;
                slot.hybridWaterComposer=std::move(candidate);
            }
        }
        if(!mRing->begin(index,frame,ticket) || mRing->finishPass(ticket,Pass::Resolve)) return E_INVALIDARG;
        // Copy CPU policy now; no borrowed capture pointer survives recording.
        slot.hasSkyPolicy=skyPolicy!=nullptr;
        slot.skyPolicy=skyPolicy?*skyPolicy:DeferredSkyColorPolicy{};
        const auto config=mRing->config();
        const auto colorHandle=slot.rtv->GetCPUDescriptorHandleForHeapStart();
        auto motionHandle=colorHandle; motionHandle.ptr+=slot.rtvStride;
        const auto depthHandle=slot.dsv->GetCPUDescriptorHandleForHeapStart();
        HRESULT hr=S_OK;
        if(slot.reused) {
            transition(list,slot.targets->color.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list,slot.targets->depth.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_DEPTH_WRITE);
            transition(list,slot.targets->motion.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list,slot.targets->resolved.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            transition(list,slot.targets->finalColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        const float black[4]={0,0,0,1};
        const float zero[4]={0,0,0,0};
        list->ClearRenderTargetView(colorHandle,black,0,nullptr);
        list->ClearRenderTargetView(motionHandle,zero,0,nullptr);
        list->ClearDepthStencilView(depthHandle,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        for(unsigned n=0;SUCCEEDED(hr) && n<layerCount;++n)
        {
            auto mode=CloudEmissiveComposer::Mode::AdditivePremultiplied;
            if(kinds)
            {
                if(kinds[n]==SpecialSourceKind::SkySun || kinds[n]==SpecialSourceKind::SkyMoon)
                    mode=CloudEmissiveComposer::Mode::AlphaOverPremultiplied;
                else if(kinds[n]==SpecialSourceKind::SkyCloud)
                    mode=CloudEmissiveComposer::Mode::AlphaOverStraight;
            }
            hr=slot.composer.record(list,*layers[n],slot.targets->color.Get(),
                config.render.width,config.render.height,mode);
        }
        if(SUCCEEDED(hr) && decodeLegacySkyBeforeTerrain)
        {
            ID3D12Resource* prepared=nullptr;
            if(SUCCEEDED(hr))
            {
                transition(list,slot.targets->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                hr=mLegacySkyPreprocessor->recordBefore(list,slot.targets->color.Get(),
                    reservation,prepared);
            }
            if(SUCCEEDED(hr))
            {
                transition(list,prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(list,slot.targets->color.Get(),
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(slot.targets->color.Get(),prepared);
                transition(list,slot.targets->color.Get(),D3D12_RESOURCE_STATE_COPY_DEST,
                    D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(list,prepared,D3D12_RESOURCE_STATE_COPY_SOURCE,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                hr=mLegacySkyPreprocessor->recordAfter(list,reservation,prepared);
            }
        }
        if(SUCCEEDED(hr) && terrain)
            hr=slot.geometryComposers[0].record(list,*terrain,slot.targets->color.Get(),
                slot.targets->depth.Get(),config.render.width,config.render.height);
        for(unsigned n=0;SUCCEEDED(hr) && geometry && n<geometry->count();++n)
            hr=slot.geometryComposers[n].record(list,*geometry->layer(n),
                slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        // Stock BUMP/fullbright-shiny is forward opaque, before glow and water haze.
        if(SUCCEEDED(hr) && opaqueFullbrightShiny)
            hr=opaqueFullbrightShiny->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        // POOL_AVATAR transparent follows FULLBRIGHT_MASK, before GLOW/haze.
        // It has no waterClip; retain its physical color/depth pass order here.
        if(SUCCEEDED(hr) && avatarAlpha)
            hr=avatarAlpha->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && opaqueGlow)
            hr=slot.glowClear->record(list,slot.targets->color.Get(),config.render.width,config.render.height);
        if(SUCCEEDED(hr) && opaqueGlow)
            hr=opaqueGlow->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && nativeWater)
            hr=nativeWater->recordOpaqueHaze(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && opaqueHaze)
            hr=opaqueHaze->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && preWaterAlpha)
            hr=preWaterAlpha->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && nativeWater)
            hr=nativeWater->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && water)
        {
            if(hybrid)
                hr=slot.hybridWaterComposer->record(list,water,*hybrid,
                    slot.targets->color.Get(),slot.targets->depth.Get());
            else
                hr=slot.waterComposer.record(list,water,slot.targets->color.Get(),
                    config.render.width,config.render.height,opaqueGlow!=nullptr,
                    waterDepth,waterDepth?slot.targets->depth.Get():nullptr,
                    nativeWater?nativeWater->outputCoverage():nullptr);
        }
        if(SUCCEEDED(hr) && postprocess && !opaqueGlow)
            hr=slot.glowClear->record(list,slot.targets->color.Get(),config.render.width,config.render.height);
        if(SUCCEEDED(hr) && postWaterAlpha)
            hr=postWaterAlpha->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(SUCCEEDED(hr) && postprocess)
            hr=postprocess->record(list,slot.targets->color.Get(),slot.targets->depth.Get(),
                config.render.width,config.render.height);
        if(FAILED(hr)) { mPoisoned=true; mRing->poison(); return hr; }
        transition(list,slot.targets->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list,slot.targets->depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list,slot.targets->motion.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if(!mRing->finishPass(ticket,Pass::Scene)) { mPoisoned=true; return E_UNEXPECTED; }
        CopySceneResolver copy;
        hr=(resolver?resolver:&copy)->record(list,*slot.targets,config,frame,reservation);
        if(FAILED(hr)) { mPoisoned=true; mRing->poison(); return hr; }
        transition(list,slot.targets->resolved.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if(!mRing->finishPass(ticket,Pass::Resolve)) { mPoisoned=true; return E_UNEXPECTED; }
        transition(list,slot.targets->resolved.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,slot.targets->finalColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(slot.targets->finalColor.Get(),slot.targets->resolved.Get());
        transition(list,slot.targets->finalColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(!mRing->finishPass(ticket,Pass::Compose)) { mPoisoned=true; return E_UNEXPECTED; }
        slot.ticket=ticket; slot.phase=Phase::Recording; return S_OK;
    }

public:
    HRESULT seal(Ticket ticket,Id signal)
    {
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording || mPoisoned) return E_INVALIDARG;
        if(!mRing->seal(ticket,signal)) return E_INVALIDARG;
        slot->signal=signal; slot->phase=Phase::Submitted; return S_OK;
    }
    HRESULT retire(Id fenceIdentity,Id completed)
    {
        if(!mRing || mPoisoned) return E_UNEXPECTED;
        if(fenceIdentity!=mFenceIdentity || !mRing->retire(fenceIdentity,completed)) return E_INVALIDARG;
        for(unsigned n=0;n<mCount;++n) {
            auto& slot=*mSlots[n];
            if(slot.phase==Phase::Submitted && slot.signal<=completed) {
                if(slot.composer.recorded() && FAILED(slot.composer.recycle()))
                    { mPoisoned=true; mRing->poison(); return E_UNEXPECTED; }
                for(auto& composer:slot.geometryComposers)
                    if(composer.recorded() && FAILED(composer.recycle()))
                        { mPoisoned=true; mRing->poison(); return E_UNEXPECTED; }
                if(slot.waterComposer.recorded() && FAILED(slot.waterComposer.recycle()))
                    { mPoisoned=true; mRing->poison(); return E_UNEXPECTED; }
                if(slot.hybridWaterComposer) slot.hybridWaterComposer->recycle();
                slot.ticket={}; slot.signal=0; slot.phase=Phase::Free; slot.reused=true;
            }
        }
        return S_OK;
    }
    ID3D12Resource* finalColor(Ticket ticket) const
    {
        const auto* slot=find(ticket);
        return slot ? slot->targets->finalColor.Get() : nullptr;
    }
    ID3D12Resource* color(Ticket ticket) const
    {
        const auto* slot=find(ticket);
        return slot ? slot->targets->color.Get() : nullptr;
    }
    ID3D12Resource* depth(Ticket ticket) const
    {
        const auto* slot=find(ticket);
        return slot ? slot->targets->depth.Get() : nullptr;
    }
    ID3D12Resource* motion(Ticket ticket) const
    {
        const auto* slot=find(ticket);
        return slot ? slot->targets->motion.Get() : nullptr;
    }
    void poison()
    {
        mPoisoned=true;
        if(mRing) mRing->poison();
    }
    bool poisoned() const { return mPoisoned || (mRing && mRing->poisoned()); }
private:
    Slot* find(Ticket ticket)
    {
        if(!ticket.generation || ticket.slot>=mCount) return nullptr;
        auto& slot=*mSlots[ticket.slot];
        return slot.phase!=Phase::Free && slot.ticket.owner==ticket.owner &&
            slot.ticket.epoch==ticket.epoch && slot.ticket.generation==ticket.generation ? &slot : nullptr;
    }
    const Slot* find(Ticket ticket) const
    { return const_cast<CloudSceneRing*>(this)->find(ticket); }
};

// Compatibility owner for diagnostics that deliberately admit one scene frame.
class CloudSceneFrame
{
    CloudSceneRing mRing;
    Ticket mTicket;
public:
    HRESULT create(ID3D12Device* device,Config config,Id owner,Id fenceIdentity)
    { return mRing.create(device,config,1,owner,fenceIdentity); }
    HRESULT record(ID3D12GraphicsCommandList* list,const CloudOutputSnapshot& snapshot,Frame frame)
    {
        Ticket ticket;
        const HRESULT hr=mRing.record(0,list,snapshot,frame,ticket);
        if(SUCCEEDED(hr)) mTicket=ticket;
        return hr==E_PENDING?E_UNEXPECTED:hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,const CloudOutputSnapshot* const* layers,
        unsigned layerCount,Frame frame)
    {
        Ticket ticket;
        const HRESULT hr=mRing.record(0,list,layers,layerCount,frame,ticket);
        if(SUCCEEDED(hr)) mTicket=ticket;
        return hr==E_PENDING?E_UNEXPECTED:hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,const SpecialSceneInput& input)
    {
        Ticket ticket;
        const HRESULT hr=mRing.record(0,list,input,ticket);
        if(SUCCEEDED(hr)) mTicket=ticket;
        return hr==E_PENDING?E_UNEXPECTED:hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,const SpecialSceneInput& input,
        const TerrainLitSceneInput& terrain)
    {
        Ticket ticket;
        const HRESULT hr=mRing.record(0,list,input,terrain,ticket);
        if(SUCCEEDED(hr)) mTicket=ticket;
        return hr==E_PENDING?E_UNEXPECTED:hr;
    }
    HRESULT recordResolved(ID3D12GraphicsCommandList* list,const SpecialSceneInput& input,
        SceneResolver& resolver,Id reservation)
    {
        Ticket ticket;
        const HRESULT hr=mRing.recordResolved(0,list,input,resolver,reservation,ticket);
        if(SUCCEEDED(hr)) mTicket=ticket;
        return hr==E_PENDING?E_UNEXPECTED:hr;
    }
    HRESULT seal(Id signal) { return mRing.seal(mTicket,signal); }
    HRESULT retire(Id fenceIdentity,Id completed) { return mRing.retire(fenceIdentity,completed); }
    ID3D12Resource* finalColor() const { return mRing.finalColor(mTicket); }
    ID3D12Resource* depth() const { return mRing.depth(mTicket); }
    ID3D12Resource* motion() const { return mRing.motion(mTicket); }
    bool poisoned() const { return mRing.poisoned(); }
};
}
