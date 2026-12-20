// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_adapter_identity.h"

static void testAdapterIdentity()
{
    using namespace firedodo_native;
    const AdapterIdentity first{0x12345678u,17};
    const AdapterIdentity second{0x87654321u,-9};
    const AdapterIdentity lowCollision{first.low,first.high+1};

    require(eligibleAdapter(nvidiaVendorId,false,first) &&
        !eligibleAdapter(0x8086,false,first) &&
        !eligibleAdapter(nvidiaVendorId,true,first),
        "native adapter selection requires a hardware NVIDIA adapter");
    require(eligibleAdapter(nvidiaVendorId,false,second,&second) &&
        !eligibleAdapter(nvidiaVendorId,false,first,&second) &&
        !eligibleAdapter(nvidiaVendorId,false,lowCollision,&first),
        "D3D11 and D3D12 adapter selection matches the complete LUID");
    std::cout<<"[PASS] D3D adapter identity: NVIDIA hardware gate and exact cross-API LUID match"<<std::endl;
}
