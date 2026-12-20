// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_admission.h"
static void testNativeAdmission()
{
    using namespace firedodo_native;
    AdmissionInput in;
    require(admit(in).action==AdmissionAction::LegacyFrame,"native default keeps legacy presenter");
    in.requested=true; in.frame=4; in.epoch=2; in.inventoryFrame=4; in.inventoryEpoch=2;
    in.config={{640,360},{1280,720}};
    in.inventoryComplete=in.sessionReady=in.resourcesReady=in.dlssReady=true;
    in.required=in.supported=knownCoverage;
    require(admit(in).action==AdmissionAction::PrepareNativeHandoff,"ready does not implicitly take HWND");
    in.presenter=Presenter::Native;
    require(admit(in).action==AdmissionAction::NativeFrame,"complete native frame admitted");
    for(unsigned bit=0;bit<13;++bit) {
        auto bad=in; bad.supported&=~(1u<<bit);
        auto result=admit(bad);
        require(result.action==AdmissionAction::DrainToLegacy && result.missing==(1u<<bit),"every missing scene class blocks native frame");
        bad.presenter=Presenter::Legacy;
        require(admit(bad).action==AdmissionAction::LegacyFrame,"missing scene stays whole-frame legacy");
    }
    for(unsigned fault=0;fault<10;++fault) {
        auto bad=in;
        switch(fault) {
        case 0: bad.inventoryComplete=false; break;
        case 1: --bad.inventoryFrame; break;
        case 2: --bad.inventoryEpoch; break;
        case 3: bad.resourcesReady=false; break;
        case 4: bad.sessionReady=false; break;
        case 5: bad.dlssReady=false; break;
        case 6: bad.config.output={}; break;
        case 7: bad.requested=false; break;
        case 8: bad.required|=1u<<31; bad.supported|=1u<<31; break;
        case 9: bad.frame=0; break;
        }
        require(admit(bad).action==AdmissionAction::DrainToLegacy,"native rejection requires explicit drain/handoff");
        bad.presenter=Presenter::Legacy;
        require(admit(bad).action==AdmissionAction::LegacyFrame,"rejected frame keeps legacy ownership");
    }
    in.required=0; in.supported=Opaque;
    require(admit(in).missing==(Ui|Hud|PostEffects),"empty scene still needs full composition");
    in.supported=knownCoverage; in.dlssReady=false; in.nativeResolveReady=true;
    require(admit(in).reason==AdmissionReason::MissingResolve,"no silent substitution for requested DLSS");
    in.requireDlss=false;
    require(admit(in).action==AdmissionAction::NativeFrame,"explicit native resolve can be admitted");
    in.deviceFailed=true;
    require(admit(in).action==AdmissionAction::Stop,"device failure does not trigger unsafe immediate fallback");
    in.deviceFailed=false; in.presenter=Presenter::None;
    require(admit(in).action==AdmissionAction::Stop,"unowned HWND needs explicit ownership establishment");
    std::cout<<"[PASS] Native whole-frame admission: coverage, inventory identity, resolve choice and presentation handoff"<<std::endl;
}
