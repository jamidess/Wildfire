// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// No viewer/window. Separate sampled-depth hypothesis, never an epsilon fix.
#include "../firedodo_water_guard_control.h"
#include "../firedodo_water_depth_probe.h"
#include <iostream>
#include <cstdlib>
#include <limits>
static void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<'\n'; std::exit(1); }
}
int main() {
    using namespace firedodo_native;
    // Literal frame10569 exports, not a reconstruction of GPU instructions.
    WaterRefractionPacket gl={{{.973222136f,.4047212f,.981495321f,.404957384f},
        {.981495321f,.404957384f,.981495321f,.404957384f},
        {.995770097f,-23.1101322f,.99575907f,-23.051199f},
        {-23.0854187f,1,1,1}, {.982157171f,.404976279f,.980833471f,.404938489f}}};
    auto native=gl;
    native[0]={.973221779f,.404719412f,.981496871f,.404952377f};
    native[1]={.981496871f,.404952377f,.973221779f,.404719412f};
    native[2]={.995770097f,-23.1098766f,.995755136f,-23.0301876f};
    native[3]={-23.0853233f,1,1,2};
    native[4]={.973221779f,.404719412f,.973221779f,.404719412f};
    require(waterDepthBoundaryGuardEligible(gl,native),"different sampled depths/Z/guards are a distinct eligible hypothesis");
    const std::array<float,4> rgba={.114929f,.104126f,.106384f,1};
    require(waterDepthBoundaryGuardBaselineExact(native,native,rgba,rgba),"exact packet and ORIGINAL RGBA required before GL-Z pass");
    auto signedZero=native; signedZero[4][0]=0;
    auto changedZero=signedZero; changedZero[4][0]=-0.f;
    require(signedZero==changedZero && !waterDepthBoundaryGuardBaselineExact(signedZero,changedZero,rgba,rgba),
        "numerical equality cannot waive a packet bit change");
    for(unsigned c=0;c<4;++c) {
        auto color=rgba; color[c]=std::nextafter(color[c],2.f);
        require(!waterDepthBoundaryGuardBaselineExact(native,native,rgba,color),"all four original RGBA components are exact gates");
    }
    auto bad=native; bad[2][2]=gl[2][2];
    require(!waterDepthBoundaryGuardEligible(gl,bad),"equal-depth arithmetic belongs only to prior control");
    bad=native; bad[2][3]=gl[2][3];
    require(!waterDepthBoundaryGuardEligible(gl,bad),"equal reconstructed Z is not this hypothesis");
    bad=native; bad[3][3]=gl[3][3];
    require(!waterDepthBoundaryGuardEligible(gl,bad),"equal guard is not a causal branch control");
    for(unsigned p=0;p<5;++p) for(unsigned c=0;c<4;++c) {
        bad=native; bad[p][c]=std::numeric_limits<float>::quiet_NaN();
        require(!waterDepthBoundaryGuardEligible(gl,bad),"all native components finite");
        auto badGl=gl; badGl[p][c]=std::numeric_limits<float>::infinity();
        require(!waterDepthBoundaryGuardEligible(badGl,native),"all GL components finite");
    }
    WaterSceneSampler sampler; sampler.filter=WaterSceneFilter::Point;
    WaterDepthInputs a{},b{};
    require(makeWaterDepthInputs(gl,3841,1978,sampler,a) && makeWaterDepthInputs(native,3841,1978,sampler,b) &&
        a[2][2]==3769 && a[2][3]==801 && b[2][2]==3769 && b[2][3]==800,
        "literal CPU footprint straddles one row; not GPU texel-selection certification");
    // Simulate the existing guard export invariant, not native shading or RGB.
    auto candidate=native; candidate[2][3]=gl[2][3]; candidate[3][3]=1;
    candidate[1][2]=candidate[1][0]; candidate[1][3]=candidate[1][1];
    require(waterWarpGuardControlInputsUnchanged(native,native,native[2][3]) &&
        waterWarpGuardControlInputsUnchanged(native,candidate,gl[2][3]),
        "native-Z negative and GL-Z branch intervention keep raw depth and all non-target pre-guard inputs");
    bad=candidate; bad[2][2]=gl[2][2];
    require(!waterWarpGuardControlInputsUnchanged(native,bad,gl[2][3]),"raw depth replacement must reject");
    bad=candidate; bad[3][0]=gl[3][0];
    require(!waterWarpGuardControlInputsUnchanged(native,bad,gl[2][3]),"simultaneous water-Z replacement must reject");
    bad=candidate; bad[3][3]=2;
    require(!waterWarpGuardControlInputsUnchanged(native,bad,gl[2][3]),"original strict .05 guard marker is required");
    const auto selected=selectWaterGuardPoints({{3738,800,.103f,true},{3738,800,.1f,true},
        {1033,1663,.009f,false},{3227,1075,.02f,true}},1);
    require(selected==std::vector<std::size_t>{0},"one unique highest-error point; rejected/ineligible does not waive admission");
    WaterGuardControl uv{6,5,0,false,true,{{.5f,.5f}}};
    require(uv.valid(16,16),"UV-only control ABI admitted");
    uv.warpedSceneZ=true; require(!uv.valid(16,16),"UV cannot alias literal warped-Z control"); uv.warpedSceneZ=false;
    for(unsigned axis=0;axis<2;++axis) {
        auto invalid=uv; invalid.guardUv[axis]=std::numeric_limits<float>::infinity();
        require(!invalid.valid(16,16),"UV-only inputs must be finite");
    }
    // Synthetic branch intervention, not an assertion about GPU reconstruction.
    auto uvCandidate=candidate; uvCandidate[2][2]=gl[2][2];
    require(waterDepthUvGuardInputsUnchanged(native,native) && waterDepthUvGuardInputsUnchanged(native,uvCandidate),
        "UV-only control permits native sampled depth/Z changes, not non-target inputs");
    unsigned uvNegatives=0;
    for(unsigned plane=0;plane<4;++plane) for(unsigned c=0;c<(plane==0?4u:plane==3?3u:2u);++c) {
        auto changed=uvCandidate; changed[plane][c]=std::nextafter(changed[plane][c],1000.f);
        require(!waterDepthUvGuardInputsUnchanged(native,changed),"every non-target input bit is mandatory"); ++uvNegatives;
    }
    auto zeroNative=native; zeroNative[0][0]=0;
    auto zeroCandidate=zeroNative; zeroCandidate[0][0]=-0.f;
    require(!waterDepthUvGuardInputsUnchanged(zeroNative,zeroCandidate),"UV-only signed zero input change rejected");
    for(unsigned axis=0;axis<2;++axis) {
        auto changed=uvCandidate; changed[1][axis+2]=std::nextafter(changed[1][axis+2],1000.f);
        require(!waterDepthUvGuardInputsUnchanged(native,changed),"final RGB UV must select original reference or warp, not injected UV");
    }
    uvCandidate[3][3]=2; require(!waterDepthUvGuardInputsUnchanged(native,uvCandidate),"UV-only original .05 strict marker required");
    std::cout<<"[PASS] Guard UV-only ABI, exclusive finite inputs, "<<uvNegatives<<" non-target input mutations, signed-zero and guard-marker negatives\n";
    std::cout<<"[PASS] Depth-boundary guard: distinct admission, finite negatives, literal row boundary, unchanged raw depth/water-Z, original .05 decision and one-point bound\n";
}
