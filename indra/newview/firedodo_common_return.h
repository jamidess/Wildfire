// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure ownership protocol used by the opt-in viewer pair-return scope.
#pragma once
#include <cstdint>

namespace firedodo_bridge
{
inline bool commonReturnEnabled(bool requested, bool grouped, bool pairAcquire, bool splitReady,
    bool combinedOptIn=false)
{
    return requested && grouped && (!pairAcquire || combinedOptIn) && !splitReady;
}

class CommonReturn
{
public:
    struct Generation { unsigned slot; std::uint64_t ready; };
    struct Ticket
    {
        std::uint64_t context=0, run=0, fence=0, value=0;
        unsigned mask=0;
    };
    enum class Phase { Collecting, Sealed, Closed, Poisoned };

    // Integration must supply non-reused context/run identities, retain the
    // planned slot leases and real fence lifetime, and reserve monotonic fence
    // values. This object owns no GPU handles and never waits or signals.
    CommonReturn(std::uint64_t context, std::uint64_t run, Generation first, Generation second)
        : mContext(context), mRun(run), mPlan{first,second}
    {
        if (!context || !run || !first.ready || !second.ready || first.slot==second.slot)
            mPhase=Phase::Poisoned;
    }
    CommonReturn(const CommonReturn&)=delete;
    CommonReturn& operator=(const CommonReturn&)=delete;

    // Call only after checked GL acquisition of this exact generation.
    bool acquired(Generation generation)
    {
        const unsigned bit=bitFor(generation);
        if (mPhase!=Phase::Collecting || !bit || (mAcquired&bit)) return false;
        mAcquired|=bit; mPending|=bit; return true;
    }
    // Call immediately after the draw is enqueued, before any later error.
    bool composited(Generation generation)
    {
        const unsigned bit=bitFor(generation);
        if (mPhase!=Phase::Collecting || mConsumed>=2 ||
            bit!=(1u<<mConsumed) || !(mAcquired&bit)) return false;
        ++mConsumed; return true;
    }
    bool seal(std::uint64_t fenceIdentity, std::uint64_t value, Ticket& ticket)
    {
        ticket={};
        if (mPhase!=Phase::Collecting || (mAcquired && (!fenceIdentity || !value))) return false;
        mTicket={mContext,mRun,mAcquired ? fenceIdentity : 0,mAcquired ? value : 0,mAcquired};
        mPhase=Phase::Sealed; ticket=mTicket; return true;
    }
    // checkedSuccess must include all GL status checks, not fence completion.
    // An empty mask needs no signal; the integration may close it immediately.
    bool commit(const Ticket& ticket, bool checkedSuccess)
    {
        if (mPhase!=Phase::Sealed || !matches(ticket)) return false;
        if (!checkedSuccess) { poison(); return false; }
        mPending=0; mPhase=Phase::Closed; return true;
    }
    // Includes uncertain acquisition, signal/check failure and context loss.
    // No reset/retry API: draining or cleanup cannot silently rehabilitate it.
    void poison() { mPhase=Phase::Poisoned; }
    Phase phase() const { return mPhase; }
    unsigned consumedPrefix() const { return mConsumed; }
    unsigned pendingMask() const { return mPending; }
    bool canScheduleReuse(Generation generation) const
    { return mPhase==Phase::Closed && bitFor(generation)!=0; }
    // true means enqueue a wait on THIS fence/value before reuse, NOT that the
    // GPU is finished. Unacquired packages retain their previous dependency.
    bool dependency(Generation generation, Ticket& ticket) const
    {
        ticket={};
        if (mPhase!=Phase::Closed || !(mAcquired&bitFor(generation))) return false;
        ticket=mTicket; return true;
    }
private:
    unsigned bitFor(Generation generation) const
    {
        for (unsigned i=0;i<2;++i)
            if (generation.slot==mPlan[i].slot && generation.ready==mPlan[i].ready) return 1u<<i;
        return 0;
    }
    bool matches(const Ticket& ticket) const
    {
        return ticket.context==mTicket.context && ticket.run==mTicket.run &&
            ticket.fence==mTicket.fence && ticket.value==mTicket.value && ticket.mask==mTicket.mask;
    }
    std::uint64_t mContext, mRun;
    Generation mPlan[2];
    Ticket mTicket;
    unsigned mAcquired=0, mPending=0, mConsumed=0;
    Phase mPhase=Phase::Collecting;
};
}
