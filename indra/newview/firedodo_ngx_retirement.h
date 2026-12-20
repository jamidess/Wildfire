// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Ordered, allocation-free NGX retirement proof orchestration.
// Cleanup must never run until the caller has proved GPU retirement.
#pragma once

#include "firedodo_ngx_ownership.h"
#include <utility>

namespace firedodo_native
{
struct NgxRetirementCertificate
{
    bool drained=false;
    bool cleaned=false;

    bool complete() const { return drained && cleaned; }
};

template<typename Drain,typename Cleanup>
NgxRetirementCertificate retireNgx(Drain&& drain,Cleanup&& cleanup)
{
    NgxRetirementCertificate certificate;
    certificate.drained=static_cast<bool>(std::forward<Drain>(drain)());
    if(certificate.drained)
    {
        certificate.cleaned=static_cast<bool>(std::forward<Cleanup>(cleanup)());
    }
    return certificate;
}

// One-way, fail-closed backend transfer. A failed proof intentionally leaves
// ownership in its draining phase; callers must retain all old/new resources
// and may not silently resume either producer.
template<typename Drain,typename Cleanup>
NgxOwnershipResult handoffNgx(NgxOwnership& ownership,NgxLease current,
                              NgxOwner requested,Drain&& drain,Cleanup&& cleanup,
                              NgxLease& next,NgxRetirementCertificate* proof=nullptr)
{
    next={};
    const auto begun=ownership.beginHandoff(current,requested);
    if(begun!=NgxOwnershipResult::Granted) return begun;

    const auto certificate=retireNgx(
        std::forward<Drain>(drain),std::forward<Cleanup>(cleanup));
    if(proof) *proof=certificate;
    if(!certificate.drained) return NgxOwnershipResult::NeedsDrain;
    if(!certificate.cleaned) return NgxOwnershipResult::NeedsCleanup;
    return ownership.completeHandoff(current,true,true,next);
}
}
