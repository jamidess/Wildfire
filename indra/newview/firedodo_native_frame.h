// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure planning contract for the first D3D12-only offscreen slice.
// Owns no GPU resources and issues no barriers, submissions, signals or waits.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
using Id = std::uint64_t;
constexpr Id invalidCompletion = std::numeric_limits<Id>::max();
struct Extent
{
    unsigned width=0, height=0;
    bool valid() const { return width && height && width<=16384 && height<=16384; }
};
struct Config
{
    Extent render, output;
    bool valid() const
    {
        return render.valid() && output.valid() && render.width<=output.width
            && render.height<=output.height;
    }
};
enum class Reset { None, FirstFrame, CameraCut, Resize, ModeChange, Discontinuity };
struct Frame
{
    Id number=0, previous=0;
    Reset reset=Reset::None;
    float jitterX=0, jitterY=0; // current render-pixel offset; not baked into motion
    float preExposure=1;
    bool valid() const
    {
        return number && previous<number && std::isfinite(jitterX)
            && std::isfinite(jitterY) && std::isfinite(preExposure) && preExposure>0
            && (reset!=Reset::None || previous!=0);
    }
};
// First-slice semantics, NOT a promise of compatibility with an NGX binding:
// scene/resolved/final color: linear HDR RGBA16F, RGB pre-exposed by preExposure.
// depth: standard [0,1], near=0/far=1, D32 with a shader-readable view.
// motion: RG32F, previous minus current in render pixels, excluding jitter.
// Motion must never contain material UVs. Sky/background and reset pixels
// require explicit producer handling. NGX flags/scales remain adapter work.
enum class State { RenderTarget, DepthWrite, ShaderRead, UnorderedAccess, CopySource };
struct States
{
    State color=State::RenderTarget, depth=State::DepthWrite, motion=State::RenderTarget;
    State resolved=State::UnorderedAccess, finalColor=State::RenderTarget;
};
enum class Pass { Scene, Resolve, Compose, Complete };
enum class Phase { Free, Recording, Submitted };
struct Ticket { Id owner=0, epoch=0, generation=0; unsigned slot=0; };

class FrameRing
{
public:
    static constexpr unsigned capacity=3;
    // owner and fenceIdentity must be nonzero and never reused for another
    // live owner/timeline. One graphics queue and one monotonic retirement
    // fence only. Multi-queue consumers are deliberately unsupported.
    FrameRing(Id owner, Id fenceIdentity, Config config)
        : mOwner(owner), mFence(fenceIdentity), mConfig(config),
          mPoisoned(!owner || !fenceIdentity || !config.valid()) {}
    FrameRing(const FrameRing&)=delete;
    FrameRing& operator=(const FrameRing&)=delete;

    bool begin(unsigned index, Frame frame, Ticket& ticket)
    {
        ticket={};
        if (mPoisoned || index>=capacity || !frame.valid() || frame.number<=mLastFrame
            || (!mLastFrame && frame.reset==Reset::None)
            || mSlots[index].phase!=Phase::Free || mGeneration==invalidCompletion-1) return false;
        for (const auto& slot:mSlots)
            if (slot.phase!=Phase::Free && slot.frame.number==frame.number) return false;
        auto& slot=mSlots[index];
        slot={}; slot.phase=Phase::Recording; slot.frame=frame;
        slot.generation=++mGeneration;
        ticket={mOwner,mEpoch,slot.generation,index};
        return true;
    }
    // Call only after the corresponding pass has been recorded. These states
    // are desired boundary states; the eventual adapter must emit real barriers.
    bool finishPass(Ticket ticket, Pass pass)
    {
        auto* slot=find(ticket);
        if (!slot || slot->phase!=Phase::Recording || slot->pass!=pass) return false;
        switch (pass)
        {
        case Pass::Scene:
            slot->states.color=slot->states.depth=slot->states.motion=State::ShaderRead;
            slot->pass=Pass::Resolve; return true;
        case Pass::Resolve:
            slot->states.resolved=State::ShaderRead;
            slot->pass=Pass::Compose; return true;
        case Pass::Compose:
            slot->states.finalColor=State::CopySource;
            slot->pass=Pass::Complete; return true;
        default: return false;
        }
    }
    // Seal BEFORE ExecuteCommandLists. The fence signal must follow ALL uses,
    // including final-color readback/copy. A failed/uncertain execution or signal
    // must call poison(); submitted work can never be cancelled back to Free.
    bool seal(Ticket ticket, Id signal)
    {
        auto* slot=find(ticket);
        if (!slot || slot->phase!=Phase::Recording || slot->pass!=Pass::Complete
            || !signal || signal==invalidCompletion || signal<=mLastSignal
            || signal<=mCompleted || slot->frame.number<=mLastFrame
            || (slot->frame.reset==Reset::None && slot->frame.previous!=mLastFrame)) return false;
        slot->phase=Phase::Submitted; slot->retire=signal;
        mLastSignal=signal; mLastFrame=slot->frame.number;
        return true;
    }
    bool cancel(Ticket ticket)
    {
        auto* slot=find(ticket);
        if (!slot || slot->phase!=Phase::Recording) return false;
        *slot={}; return true;
    }
    bool retire(Id fenceIdentity, Id completed)
    {
        if (mPoisoned || fenceIdentity!=mFence) return false;
        if (completed==invalidCompletion) { poison(); return false; }
        if (completed<mCompleted || completed>mLastSignal) return false;
        mCompleted=completed;
        for (auto& slot:mSlots)
            if (slot.phase==Phase::Submitted && slot.retire<=completed) slot={};
        return true;
    }
    bool reconfigure(Config config)
    {
        if (mPoisoned || !config.valid() || mEpoch==invalidCompletion-1) return false;
        for (const auto& slot:mSlots) if (slot.phase!=Phase::Free) return false;
        mConfig=config; ++mEpoch; mLastFrame=0; // next frame must explicitly reset history
        return true;
    }
    void poison() { mPoisoned=true; } // terminal; no resource-release permission implied
    bool poisoned() const { return mPoisoned; }
    bool inspect(Ticket ticket, States& states, Pass& pass) const
    {
        const auto* slot=find(ticket);
        if (!slot) return false;
        states=slot->states; pass=slot->pass; return true;
    }
    const Config& config() const { return mConfig; }
private:
    struct Slot
    {
        Phase phase=Phase::Free; Pass pass=Pass::Scene;
        Frame frame; States states; Id generation=0, retire=0;
    };
    const Slot* find(Ticket ticket) const
    {
        if (mPoisoned || ticket.owner!=mOwner || ticket.epoch!=mEpoch
            || !ticket.generation || ticket.slot>=capacity) return nullptr;
        const auto& slot=mSlots[ticket.slot];
        return slot.phase!=Phase::Free && slot.generation==ticket.generation ? &slot : nullptr;
    }
    Slot* find(Ticket ticket)
    { return const_cast<Slot*>(static_cast<const FrameRing*>(this)->find(ticket)); }
    Id mOwner, mFence, mEpoch=1, mGeneration=0, mLastSignal=0, mCompleted=0, mLastFrame=0;
    Config mConfig;
    bool mPoisoned;
    std::array<Slot,capacity> mSlots{};
};
}
