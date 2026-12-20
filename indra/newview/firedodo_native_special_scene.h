// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_admission.h"
#include "firedodo_native_cloud_snapshot.h"
#include <array>
#include <cstdint>
#include <utility>

namespace firedodo_native
{
// Ordered, frame-bound native inputs that contribute to one whole-frame scene.
// This is a non-owning admission view: producers retain their immutable output
// snapshots through scene retirement. It performs no barriers or submission.
// Numeric order is the production WindLight draw order and therefore the only
// order admitted when sources are accumulated into one native scene.
enum class SpecialSourceKind : std::uint8_t { SkyHaze, SkySun, SkyMoon, SkyStar, SkyCloud };

class SpecialSceneInput
{
public:
    static constexpr unsigned capacity=5;
    struct Layer
    {
        SpecialSourceKind kind=SpecialSourceKind::SkyHaze;
        const CloudOutputSnapshot* snapshot=nullptr;
    };
private:
    Frame mFrame{};
    Extent mExtent{};
    std::array<Layer,capacity> mLayers{};
    std::array<const CloudOutputSnapshot*,capacity> mSnapshots{};
    unsigned mCount=0;
    std::uint32_t mCoverage=0;

    static bool compatible(const CloudOutputSnapshot& snapshot,Extent extent)
    {
        if(snapshot.count()!=4) return false;
        for(unsigned n=0;n<4;++n)
        {
            auto* resource=snapshot.resource(n);
            if(!resource) return false;
            const auto desc=resource->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
               desc.Width!=extent.width || desc.Height!=extent.height ||
               desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1)
                return false;
        }
        return snapshot.resource(3)->GetDesc().Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
    }
public:
    SpecialSceneInput()=default;
    SpecialSceneInput(Frame frame,Extent extent):mFrame(frame),mExtent(extent) {}

    bool add(SpecialSourceKind kind,const CloudOutputSnapshot& snapshot,
        Id sourceFrame,Extent sourceExtent)
    {
        if(!mFrame.valid() || !mExtent.valid() || mCount==capacity ||
           sourceFrame!=mFrame.number || sourceExtent.width!=mExtent.width ||
           sourceExtent.height!=mExtent.height || !compatible(snapshot,mExtent)) return false;
        if(mCount && static_cast<unsigned>(kind)<=static_cast<unsigned>(mLayers[mCount-1].kind))
            return false;
        for(unsigned n=0;n<mCount;++n) if(mLayers[n].kind==kind) return false;
        mLayers[mCount]={kind,&snapshot};
        mSnapshots[mCount]=&snapshot;
        ++mCount;
        mCoverage|=Sky;
        return true;
    }
    bool valid() const
    { return mFrame.valid() && mExtent.valid() && mCount && (mCoverage&~knownCoverage)==0; }
    bool completeSkyPair() const
    {
        return valid() && mCount==2 && mLayers[0].kind==SpecialSourceKind::SkyHaze &&
            mLayers[1].kind==SpecialSourceKind::SkyCloud && mCoverage==Sky;
    }
    bool completeSky() const
    {
        return valid() && mCount==3 && mLayers[0].kind==SpecialSourceKind::SkyHaze &&
            mLayers[1].kind==SpecialSourceKind::SkyStar &&
            mLayers[2].kind==SpecialSourceKind::SkyCloud && mCoverage==Sky;
    }
    const Frame& frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    std::uint32_t coverage() const { return mCoverage; }
    unsigned count() const { return mCount; }
    const Layer& layer(unsigned n) const { return mLayers[n]; }
    const CloudOutputSnapshot* const* snapshots() const { return mSnapshots.data(); }
    bool apply(AdmissionInput& admission) const
    {
        if(!valid() || admission.frame!=mFrame.number ||
           admission.config.render.width!=mExtent.width ||
           admission.config.render.height!=mExtent.height) return false;
        admission.supported|=mCoverage;
        return true;
    }
};

// Move-only lifetime package for one complete special-scene generation.
//
// SpecialSceneInput is intentionally only a non-owning recording view.  This
// package transfers already-retired producer snapshots into a frame owner so
// the original renderer slots can be reused while later Scene/DLSS/presentation
// consumers keep the exact resources alive.  A view returned by input() must
// never outlive this package.
class SpecialSceneFrameOwner
{
    Frame mFrame{};
    Extent mExtent{};
    std::array<SpecialSourceKind,SpecialSceneInput::capacity> mKinds{};
    std::array<CloudOutputSnapshot,SpecialSceneInput::capacity> mSnapshots{};
    unsigned mCount=0;

    bool rebuild(SpecialSceneInput& output,Frame frame,const CloudOutputSnapshot* extra=nullptr,
        SpecialSourceKind extraKind=SpecialSourceKind::SkyHaze,Id extraFrame=0,
        Extent extraExtent={}) const
    {
        if(frame.number!=mFrame.number) return false;
        output=SpecialSceneInput(frame,mExtent);
        for(unsigned n=0;n<mCount;++n)
            if(!output.add(mKinds[n],mSnapshots[n],frame.number,mExtent)) return false;
        return !extra || output.add(extraKind,*extra,extraFrame,extraExtent);
    }
public:
    SpecialSceneFrameOwner()=default;
    SpecialSceneFrameOwner(Frame frame,Extent extent):mFrame(frame),mExtent(extent) {}
    SpecialSceneFrameOwner(const SpecialSceneFrameOwner&)=delete;
    SpecialSceneFrameOwner& operator=(const SpecialSceneFrameOwner&)=delete;
    SpecialSceneFrameOwner(SpecialSceneFrameOwner&&)=default;
    SpecialSceneFrameOwner& operator=(SpecialSceneFrameOwner&&)=default;

    bool adopt(SpecialSourceKind kind,CloudOutputSnapshot&& snapshot,
        Id sourceFrame,Extent sourceExtent)
    {
        if(mCount==mSnapshots.size()) return false;
        SpecialSceneInput trial;
        if(!rebuild(trial,mFrame,&snapshot,kind,sourceFrame,sourceExtent)) return false;
        mKinds[mCount]=kind;
        mSnapshots[mCount]=std::move(snapshot);
        ++mCount;
        return true;
    }
    SpecialSceneInput input() const
    {
        return input(mFrame);
    }
    SpecialSceneInput input(Frame frame) const
    {
        SpecialSceneInput result;
        if(!rebuild(result,frame)) return {};
        return result;
    }
    const CloudOutputSnapshot* snapshot(SpecialSourceKind kind) const
    {
        for(unsigned n=0;n<mCount;++n) if(mKinds[n]==kind) return &mSnapshots[n];
        return nullptr;
    }
    const Frame& frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    unsigned count() const { return mCount; }
    bool valid() const { return input().valid(); }
};
}
