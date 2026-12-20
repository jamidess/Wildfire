// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_ngx_retirement.h"

static void testNgxRetirement()
{
    using namespace firedodo_native;
    unsigned drains=0,cleanups=0;
    auto certificate=retireNgx(
        [&]() { ++drains; return false; },
        [&]() { ++cleanups; return true; });
    require(!certificate.drained && !certificate.cleaned && !certificate.complete() &&
            drains==1 && cleanups==0,
            "NGX cleanup must not run after an unproven GPU drain");

    certificate=retireNgx(
        [&]() { ++drains; return true; },
        [&]() { ++cleanups; return false; });
    require(certificate.drained && !certificate.cleaned && !certificate.complete() &&
            drains==2 && cleanups==1,
            "NGX cleanup failure must remain distinct from a proven drain");

    unsigned order=0;
    certificate=retireNgx(
        [&]() { require(order++==0,"NGX drain must execute first"); return true; },
        [&]() { require(order++==1,"NGX cleanup must execute after drain"); return true; });
    require(certificate.complete() && order==2,
            "NGX retirement certificate requires ordered drain and cleanup proofs");

    NgxOwnership rejectedOwnership;
    NgxLease rejectedLegacy,rejectedNext;
    require(rejectedOwnership.acquire(NgxOwner::LegacyD3D11,rejectedLegacy)==NgxOwnershipResult::Granted,
            "handoff rejection fixture must acquire legacy owner");
    unsigned rejectedCallbacks=0;
    auto stale=rejectedLegacy; ++stale.generation;
    require(handoffNgx(rejectedOwnership,stale,NgxOwner::NativeD3D12,
                [&]() { ++rejectedCallbacks; return true; },
                [&]() { ++rejectedCallbacks; return true; },rejectedNext)==NgxOwnershipResult::Stale &&
            rejectedCallbacks==0 && !rejectedNext.valid(),
            "stale NGX handoff must reject before any external callback");

    NgxOwnership drainFailure;
    NgxLease drainLegacy,drainNext;
    require(drainFailure.acquire(NgxOwner::LegacyD3D11,drainLegacy)==NgxOwnershipResult::Granted,
            "drain failure fixture must acquire legacy owner");
    unsigned skippedCleanup=0;
    NgxRetirementCertificate drainProof;
    require(handoffNgx(drainFailure,drainLegacy,NgxOwner::NativeD3D12,
                []() { return false; },
                [&]() { ++skippedCleanup; return true; },drainNext,&drainProof)==NgxOwnershipResult::NeedsDrain &&
            drainFailure.draining() && drainFailure.owner()==NgxOwner::LegacyD3D11 &&
            drainFailure.pending()==NgxOwner::NativeD3D12 && skippedCleanup==0 &&
            !drainProof.complete() && !drainNext.valid(),
            "failed NGX handoff drain must remain exclusively fail-closed");

    NgxOwnership cleanupFailure;
    NgxLease cleanupLegacy,cleanupNext;
    require(cleanupFailure.acquire(NgxOwner::LegacyD3D11,cleanupLegacy)==NgxOwnershipResult::Granted,
            "cleanup failure fixture must acquire legacy owner");
    require(handoffNgx(cleanupFailure,cleanupLegacy,NgxOwner::NativeD3D12,
                []() { return true; },[]() { return false; },cleanupNext)==NgxOwnershipResult::NeedsCleanup &&
            cleanupFailure.draining() && cleanupFailure.owner()==NgxOwner::LegacyD3D11 &&
            cleanupFailure.pending()==NgxOwner::NativeD3D12 && !cleanupNext.valid(),
            "failed NGX handoff cleanup must not publish native ownership");

    NgxOwnership success;
    NgxLease successLegacy,successNative;
    require(success.acquire(NgxOwner::LegacyD3D11,successLegacy)==NgxOwnershipResult::Granted,
            "successful handoff fixture must acquire legacy owner");
    require(handoffNgx(success,successLegacy,NgxOwner::NativeD3D12,
                []() { return true; },[]() { return true; },successNative)==NgxOwnershipResult::Granted &&
            success.owns(successNative) && !success.owns(successLegacy) &&
            successNative.generation>successLegacy.generation,
            "successful NGX handoff must atomically publish a fresh native lease");
    std::cout<<"[PASS] NGX retirement: cleanup suppression, separate proofs and strict callback order"<<std::endl;
    std::cout<<"[PASS] NGX handoff executor: preflight rejection and fail-closed D3D11-to-D3D12 transfer"<<std::endl;
}
