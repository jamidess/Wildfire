// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_frame.h"
#include "firedodo_native_admission_test.h"
#include "firedodo_native_inventory_test.h"

#include "firedodo_native_sky_geometry_test.h"
static void testNativeFrame()
{
    testNativeAdmission();
    testNativeInventory();
    testNativeSkyGeometry();
    using namespace firedodo_native;
    const Config config{{1280,720},{1920,1080}};
    FrameRing ring(1,7,config);
    auto complete=[&](Ticket t) {
        require(ring.finishPass(t,Pass::Scene),"native scene");
        require(ring.finishPass(t,Pass::Resolve),"native resolve");
        require(ring.finishPass(t,Pass::Compose),"native compose");
    };
    Ticket a,b,c,other;
    require(!ring.begin(3,{1,0,Reset::FirstFrame},a),"native slot bounds");
    require(!ring.begin(0,{1,0,Reset::None},a),"native first history reset required");
    require(ring.begin(0,{1,0,Reset::FirstFrame},a),"native first begin");
    require(!ring.begin(0,{2,1},other),"native recording busy");
    require(!ring.begin(1,{1,0,Reset::FirstFrame},other),"native duplicate frame");
    require(!ring.finishPass(a,Pass::Resolve) && !ring.seal(a,1),"native ordered pass gate");
    States states; Pass pass;
    require(ring.inspect(a,states,pass) && states.depth==State::DepthWrite,"native depth initial");
    complete(a);
    require(ring.inspect(a,states,pass) && states.color==State::ShaderRead
        && states.depth==State::ShaderRead && states.motion==State::ShaderRead
        && states.resolved==State::ShaderRead && states.finalColor==State::CopySource,
        "native consumer boundary states");
    require(!ring.finishPass(a,Pass::Compose),"native duplicate pass");
    require(!ring.seal(a,0) && !ring.seal(a,invalidCompletion),"native signal validity");
    require(ring.seal(a,2),"native seal first");
    require(!ring.cancel(a) && !ring.reconfigure(config),"native inflight cannot cancel or resize");
    require(ring.begin(1,{2,1},b),"native second begin"); complete(b);
    require(!ring.seal(b,2) && ring.seal(b,4),"native monotonic signal");
    require(ring.begin(2,{3,2},c),"native third begin"); complete(c);
    require(ring.seal(c,6),"native third seal");
    require(!ring.begin(0,{4,3},other),"native full ring no overwrite");
    require(!ring.retire(8,6) && !ring.retire(7,7),"native wrong fence or impossible completion");
    require(ring.retire(7,1) && !ring.begin(0,{4,3},other),"native delayed completion");
    require(ring.retire(7,2) && !ring.inspect(a,states,pass),"native exact retirement");
    require(ring.begin(0,{4,3},other),"native retired slot reuse");
    require(!ring.cancel(a),"native stale generation cannot cancel new frame");
    auto wrong=other; wrong.owner=9;
    require(!ring.cancel(wrong),"native foreign owner");
    require(ring.cancel(other) && !ring.cancel(other),"native pre-submit cancellation once");
    require(!ring.retire(7,1) && ring.retire(7,6),"native completion monotonic");
    require(!ring.reconfigure({{0,720},{1920,1080}}),"native invalid resize");
    require(ring.reconfigure({{960,540},{1920,1080}}),"native drained resize");
    require(!ring.begin(0,{5,3},other),"native resize reset required");
    require(ring.begin(0,{5,0,Reset::Resize},other),"native resize reset accepted");
    wrong=other; --wrong.epoch;
    require(!ring.cancel(wrong),"native previous resource epoch rejected");
    complete(other); require(ring.seal(other,8),"native resize keeps fence timeline");
    require(!ring.retire(7,invalidCompletion) && ring.poisoned(),"native device removal terminal");
    require(!ring.retire(7,8) && !ring.cancel(other) && !ring.reconfigure(config),"native no resurrection");

    FrameRing invalid(0,7,config);
    require(invalid.poisoned(),"native invalid identity");
    FrameRing uncertain(2,9,config);
    require(uncertain.begin(0,{1,0,Reset::FirstFrame},a),"native uncertain begin");
    uncertain.poison();
    require(!uncertain.cancel(a) && !uncertain.begin(1,{2,0,Reset::CameraCut},b),
        "native uncertain submission prevents reuse");
    Frame bad{2,1}; bad.preExposure=0;
    require(!bad.valid(),"native zero exposure rejected");
    bad.preExposure=1; bad.jitterX=std::numeric_limits<float>::quiet_NaN();
    require(!bad.valid(),"native nonfinite jitter rejected");

    FrameRing order(3,10,config);
    require(order.begin(0,{1,0,Reset::FirstFrame},a),"native history begin");
    for (auto p:{Pass::Scene,Pass::Resolve,Pass::Compose})
        require(order.finishPass(a,p),"native first recording");
    require(order.seal(a,1) && order.begin(1,{3,2},b),"native missing predecessor setup");
    for (auto p:{Pass::Scene,Pass::Resolve,Pass::Compose})
        require(order.finishPass(b,p),"native later recording");
    require(!order.seal(b,2) && order.cancel(b),"native missing predecessor rejected");
    require(order.begin(1,{3,1,Reset::Discontinuity},b),"native explicit discontinuity");
    for (auto p:{Pass::Scene,Pass::Resolve,Pass::Compose})
        require(order.finishPass(b,p),"native reset recording");
    require(order.seal(b,2),"native reset can skip frames");
    std::cout<<"[PASS] Native D3D12 frame contract: states, history, leases, retirement, resize and loss"<<std::endl;
}
