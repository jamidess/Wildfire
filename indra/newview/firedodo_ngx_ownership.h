// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure ownership state for mutually exclusive NGX API backends.
//
// This object does not initialize NGX and does not prove GPU retirement. The
// caller may complete a handoff or release only after its current backend has
// stopped producers, retired all submitted work and destroyed its NGX state.
#pragma once

#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class NgxOwner
{
    None,
    LegacyD3D11,
    NativeD3D12
};

enum class NgxOwnershipResult
{
    Granted,
    Busy,
    Stale,
    Invalid,
    NeedsDrain,
    NeedsCleanup
};

struct NgxLease
{
    NgxOwner owner=NgxOwner::None;
    std::uint64_t generation=0;

    bool valid() const { return owner!=NgxOwner::None && generation!=0; }
};

class NgxOwnership
{
    NgxOwner mOwner=NgxOwner::None;
    NgxOwner mPending=NgxOwner::None;
    std::uint64_t mGeneration=0;
    bool mDraining=false;

    bool matches(NgxLease lease) const
    {
        return lease.valid() && lease.owner==mOwner &&
            lease.generation==mGeneration;
    }

    bool nextGeneration()
    {
        if(mGeneration==std::numeric_limits<std::uint64_t>::max()) return false;
        ++mGeneration;
        return true;
    }

public:
    NgxOwnershipResult acquire(NgxOwner requested,NgxLease& lease)
    {
        lease={};
        if(requested==NgxOwner::None) return NgxOwnershipResult::Invalid;
        if(mOwner!=NgxOwner::None || mDraining) return NgxOwnershipResult::Busy;
        if(!nextGeneration()) return NgxOwnershipResult::Invalid;
        mOwner=requested;
        lease={mOwner,mGeneration};
        return NgxOwnershipResult::Granted;
    }

    NgxOwnershipResult beginHandoff(NgxLease current,NgxOwner requested)
    {
        if(requested==NgxOwner::None || requested==mOwner)
            return NgxOwnershipResult::Invalid;
        if(!matches(current)) return NgxOwnershipResult::Stale;
        if(mDraining) return NgxOwnershipResult::Busy;
        mPending=requested;
        mDraining=true;
        return NgxOwnershipResult::Granted;
    }

    NgxOwnershipResult cancelHandoff(NgxLease current)
    {
        if(!matches(current)) return NgxOwnershipResult::Stale;
        if(!mDraining || mPending==NgxOwner::None)
            return NgxOwnershipResult::Invalid;
        mPending=NgxOwner::None;
        mDraining=false;
        return NgxOwnershipResult::Granted;
    }

    NgxOwnershipResult completeHandoff(NgxLease current,bool drained,
        bool cleaned,NgxLease& lease)
    {
        lease={};
        if(!matches(current)) return NgxOwnershipResult::Stale;
        if(!mDraining || mPending==NgxOwner::None)
            return NgxOwnershipResult::Invalid;
        if(!drained) return NgxOwnershipResult::NeedsDrain;
        if(!cleaned) return NgxOwnershipResult::NeedsCleanup;
        if(!nextGeneration()) return NgxOwnershipResult::Invalid;
        mOwner=mPending;
        mPending=NgxOwner::None;
        mDraining=false;
        lease={mOwner,mGeneration};
        return NgxOwnershipResult::Granted;
    }

    NgxOwnershipResult release(NgxLease current,bool drained,bool cleaned)
    {
        if(!matches(current)) return NgxOwnershipResult::Stale;
        if(mDraining) return NgxOwnershipResult::Busy;
        if(!drained) return NgxOwnershipResult::NeedsDrain;
        if(!cleaned) return NgxOwnershipResult::NeedsCleanup;
        mOwner=NgxOwner::None;
        return NgxOwnershipResult::Granted;
    }

    bool owns(NgxLease lease) const { return matches(lease) && !mDraining; }
    NgxOwner owner() const { return mOwner; }
    NgxOwner pending() const { return mPending; }
    bool draining() const { return mDraining; }
};
}
