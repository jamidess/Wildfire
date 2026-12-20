// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_ngx_ownership.h"

static void testNgxOwnership()
{
    using namespace firedodo_native;
    NgxOwnership ownership;
    NgxLease legacy,native,reacquired;
    require(ownership.owner()==NgxOwner::None && !ownership.draining(),
        "NGX ownership starts unowned");
    require(ownership.acquire(NgxOwner::None,legacy)==NgxOwnershipResult::Invalid &&
        ownership.acquire(NgxOwner::LegacyD3D11,legacy)==NgxOwnershipResult::Granted &&
        legacy.valid() && ownership.owns(legacy),
        "legacy NGX obtains one generation lease");
    require(ownership.acquire(NgxOwner::NativeD3D12,native)==NgxOwnershipResult::Busy &&
        ownership.acquire(NgxOwner::LegacyD3D11,native)==NgxOwnershipResult::Busy,
        "parallel and duplicate NGX initialization are refused");

    NgxLease stale=legacy; ++stale.generation;
    require(ownership.beginHandoff(stale,NgxOwner::NativeD3D12)==NgxOwnershipResult::Stale &&
        ownership.beginHandoff(legacy,NgxOwner::LegacyD3D11)==NgxOwnershipResult::Invalid &&
        ownership.beginHandoff(legacy,NgxOwner::NativeD3D12)==NgxOwnershipResult::Granted &&
        ownership.draining() && ownership.pending()==NgxOwner::NativeD3D12 &&
        !ownership.owns(legacy),
        "handoff enters an exclusive legacy-draining phase");
    require(ownership.acquire(NgxOwner::NativeD3D12,native)==NgxOwnershipResult::Busy &&
        ownership.release(legacy,true,true)==NgxOwnershipResult::Busy &&
        ownership.completeHandoff(legacy,false,false,native)==NgxOwnershipResult::NeedsDrain &&
        ownership.completeHandoff(legacy,true,false,native)==NgxOwnershipResult::NeedsCleanup &&
        ownership.owner()==NgxOwner::LegacyD3D11 && ownership.draining(),
        "native NGX cannot start before explicit legacy drain and cleanup proofs");
    require(ownership.cancelHandoff(legacy)==NgxOwnershipResult::Granted &&
        ownership.owns(legacy) && !ownership.draining() &&
        ownership.cancelHandoff(legacy)==NgxOwnershipResult::Invalid,
        "canceled handoff restores the exact legacy lease");

    require(ownership.beginHandoff(legacy,NgxOwner::NativeD3D12)==NgxOwnershipResult::Granted &&
        ownership.completeHandoff(legacy,true,true,native)==NgxOwnershipResult::Granted &&
        native.valid() && native.generation>legacy.generation &&
        ownership.owns(native) && !ownership.owns(legacy),
        "drained handoff atomically replaces legacy with native NGX");
    require(ownership.release(legacy,true,true)==NgxOwnershipResult::Stale &&
        ownership.release(native,false,false)==NgxOwnershipResult::NeedsDrain &&
        ownership.release(native,true,false)==NgxOwnershipResult::NeedsCleanup &&
        ownership.owns(native) &&
        ownership.release(native,true,true)==NgxOwnershipResult::Granted &&
        ownership.owner()==NgxOwner::None,
        "native release requires drain and stale generations stay rejected");
    require(ownership.acquire(NgxOwner::LegacyD3D11,reacquired)==NgxOwnershipResult::Granted &&
        reacquired.generation>native.generation && ownership.owns(reacquired),
        "a later owner receives a non-reused generation");
    std::cout<<"[PASS] NGX ownership: exclusive D3D11/D3D12 lease, drain/cleanup-gated handoff and stale rejection"<<std::endl;
}
