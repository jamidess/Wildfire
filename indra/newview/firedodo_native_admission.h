// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure whole-frame admission policy wired into NativeMainWindowPresenter (M7).
// Coverage is supplied by the frame/epoch-bound PoolInventory and pass certification,
// never inferred from successful rendering of a partial subset.
#pragma once
#include "firedodo_native_frame.h"

namespace firedodo_native
{
enum Coverage : std::uint32_t {
    Opaque=1u<<0, Alpha=1u<<1, Terrain=1u<<2, Avatar=1u<<3,
    Water=1u<<4, Particles=1u<<5, Sky=1u<<6, Shadows=1u<<7,
    Probes=1u<<8, PostEffects=1u<<9, Hud=1u<<10, Ui=1u<<11,
    Pbr=1u<<12
};
constexpr std::uint32_t knownCoverage=(1u<<13)-1;
enum class Presenter { Legacy, Native, None };
enum class AdmissionAction { LegacyFrame, PrepareNativeHandoff, NativeFrame, DrainToLegacy, Stop };
enum class AdmissionReason { Ready, Disabled, InvalidFrame, StaleInventory, IncompleteInventory,
    UnsupportedCoverage, MissingResources, MissingResolve, UnavailableSession, UnsafeOwnership };

inline constexpr const char* presenterName(Presenter p) noexcept
{
    switch(p)
    {
    case Presenter::Legacy: return "Legacy";
    case Presenter::Native: return "Native";
    case Presenter::None: return "None";
    }
    return "UnknownPresenter";
}

inline constexpr const char* admissionActionName(AdmissionAction a) noexcept
{
    switch(a)
    {
    case AdmissionAction::LegacyFrame: return "LegacyFrame";
    case AdmissionAction::PrepareNativeHandoff: return "PrepareNativeHandoff";
    case AdmissionAction::NativeFrame: return "NativeFrame";
    case AdmissionAction::DrainToLegacy: return "DrainToLegacy";
    case AdmissionAction::Stop: return "Stop";
    }
    return "UnknownAdmissionAction";
}

inline constexpr const char* admissionReasonName(AdmissionReason r) noexcept
{
    switch(r)
    {
    case AdmissionReason::Ready: return "Ready";
    case AdmissionReason::Disabled: return "Disabled";
    case AdmissionReason::InvalidFrame: return "InvalidFrame";
    case AdmissionReason::StaleInventory: return "StaleInventory";
    case AdmissionReason::IncompleteInventory: return "IncompleteInventory";
    case AdmissionReason::UnsupportedCoverage: return "UnsupportedCoverage";
    case AdmissionReason::MissingResources: return "MissingResources";
    case AdmissionReason::MissingResolve: return "MissingResolve";
    case AdmissionReason::UnavailableSession: return "UnavailableSession";
    case AdmissionReason::UnsafeOwnership: return "UnsafeOwnership";
    }
    return "UnknownAdmissionReason";
}

struct AdmissionInput
{
    bool requested=false,requireDlss=true;
    Presenter presenter=Presenter::Legacy;
    Id frame=0,epoch=0,inventoryFrame=0,inventoryEpoch=0;
    Config config{};
    bool inventoryComplete=false,sessionReady=false,resourcesReady=false;
    bool dlssReady=false,nativeResolveReady=false,deviceFailed=false;
    std::uint32_t required=0,supported=0;
};
struct Admission
{
    AdmissionAction action;
    AdmissionReason reason;
    std::uint32_t missing=0;
};
inline Admission admit(const AdmissionInput& in)
{
    // Unknown/no owner and device failure are not permission to fall back on a
    // live HWND. Stop retains ownership until explicit teardown is proven safe.
    if(in.deviceFailed || (in.presenter!=Presenter::Legacy && in.presenter!=Presenter::Native))
        return {AdmissionAction::Stop,AdmissionReason::UnsafeOwnership};
    const auto reject=[&](AdmissionReason reason,std::uint32_t missing=0) -> Admission {
        return {in.presenter==Presenter::Native?AdmissionAction::DrainToLegacy:AdmissionAction::LegacyFrame,reason,missing};
    };
    if(!in.requested) return reject(AdmissionReason::Disabled);
    if(!in.frame || !in.epoch || !in.config.valid()) return reject(AdmissionReason::InvalidFrame);
    if(in.inventoryFrame!=in.frame || in.inventoryEpoch!=in.epoch) return reject(AdmissionReason::StaleInventory);
    if(!in.inventoryComplete) return reject(AdmissionReason::IncompleteInventory);
    // UI/HUD/post composition are mandatory even for a seemingly empty scene.
    const std::uint32_t required=in.required|Ui|Hud|PostEffects;
    const std::uint32_t missing=required&~in.supported;
    if((in.required|in.supported)&~knownCoverage || missing)
        return reject(AdmissionReason::UnsupportedCoverage,missing|(in.required&~knownCoverage));
    if(!in.sessionReady) return reject(AdmissionReason::UnavailableSession);
    if(!in.resourcesReady) return reject(AdmissionReason::MissingResources);
    if(in.requireDlss?!in.dlssReady:!in.nativeResolveReady) return reject(AdmissionReason::MissingResolve);
    return {in.presenter==Presenter::Native?AdmissionAction::NativeFrame:AdmissionAction::PrepareNativeHandoff,
        AdmissionReason::Ready};
}
}
