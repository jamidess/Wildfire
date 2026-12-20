// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_probe_light_clip.h"
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace light_clip_test
{
using namespace firedodo_native;
unsigned checks=0;
void need(bool value,const char* reason){++checks;if(!value)throw std::runtime_error(reason);}
ProbeLightClipProof cube()
{
    ProbeLightClipProof value;value.frame=91;value.extent={512,512};value.size=.25f;
    value.modelViewProjectionGL={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(unsigned n=0;n<8;++n)for(unsigned axis=0;axis<3;++axis)value.positions[n][axis]=(n&(1u<<axis))?1.f:-1.f;
    return value;
}
bool empty(const ProbeLightClipProof& value,unsigned* plane=nullptr,std::string* diagnostic=nullptr)
{return probeLightClipProvenEmpty(value,91,{512,512},diagnostic,plane);}
void planes()
{
    for(auto kind:{ProbeLightClipKind::PointBox,ProbeLightClipKind::SpotBox})
        for(auto mode:{ProbeLightClipDepth::NegativeOneToOne,ProbeLightClipDepth::ZeroToOne})
            for(unsigned target=0;target<6;++target)
            {
                auto value=cube();value.kind=kind;value.depthMode=mode;
                value.center[target/2]=(target%2)?3.f:-3.f;
                unsigned plane=99;std::string diagnostic;
                need(empty(value,&plane,&diagnostic),"strict common homogeneous plane proves an actual canonical light box has no fragments");
                need(plane==target && diagnostic.find("clipped-")==0,"proof reports the recomputed common rejecting plane");
                value.depthClamp=true;
                need(empty(value)==(target<4),"depth clamp disables only near/far rejection while preserving side-plane proofs");
            }
}
void boundaries()
{
    auto value=cube();need(!empty(value),"camera-inside box is never called empty");
    for(unsigned axis=0;axis<3;++axis)for(float sign:{-1.f,1.f})
    {
        value=cube();value.center[axis]=sign*1.25f;
        need(!empty(value),"exact clip-plane contact is inconclusive and rejects no-fragment admission");
        value.center[axis]=sign*1.2f;
        need(!empty(value),"partially intersecting volume is not discarded");
        value.center[axis]=sign*std::nextafter(1.25f,(std::numeric_limits<float>::infinity)());
        need(!empty(value),"one-ULP separation remains uncertain under GPU transform rounding");
        value.center[axis]=sign*1.251f;
        need(empty(value),"well-separated near-boundary box retains a conservative proof");
    }
    value=cube();value.depthMode=ProbeLightClipDepth::ZeroToOne;value.center[2]=-.25f;
    need(!empty(value),"zero-to-one near-plane contact rejects");value.center[2]=-.5f;
    need(empty(value),"zero-to-one near clipping is supported");value.depthMode=ProbeLightClipDepth::NegativeOneToOne;
    need(!empty(value),"the same box remains inside the legacy minus-one-to-one depth range");
    value=cube();value.modelViewProjectionGL[15]=-1;
    need(empty(value),"all-negative homogeneous W still permits a valid common side-plane rejection");
    value=cube();value.modelViewProjectionGL[15]=0;
    need(!empty(value),"zero-W vertices on the clip boundary cannot create a false empty proof");
    value.modelViewProjectionGL[3]=2;
    need(!empty(value),"mixed-sign W volume cannot pass an unjustified per-vertex outside test");
    value=cube();value.modelViewProjectionGL[0]=0;value.modelViewProjectionGL[1]=1;
    value.modelViewProjectionGL[4]=-1;value.modelViewProjectionGL[5]=0;value.modelViewProjectionGL[12]=3;
    unsigned plane=99;need(empty(value,&plane) && plane==1,"actual column-major rotated and translated linked transform is used");
    value=cube();value.center[0]=1.e12f;value.modelViewProjectionGL[12]=-1.e12f;
    need(!empty(value),"large cancellation remains conservatively uncertain instead of erasing GPU float error");
    value=cube();value.center[0]=3;std::swap(value.positions[0],value.positions[7]);
    need(empty(value),"all unique original cube corners may use a different vertex-buffer ordering");
}
void invalid()
{
    for(unsigned field=0;field<18;++field)
    {
        auto value=cube();value.center[0]=3;
        const auto nan=(std::numeric_limits<float>::quiet_NaN)();
        const auto inf=(std::numeric_limits<float>::infinity)();
        switch(field)
        {
        case 0:value.frame=0;break;case 1:value.frame=invalidCompletion;break;case 2:value.frame=92;break;
        case 3:value.extent.width=0;break;case 4:value.extent.height=256;break;case 5:value.extent.width=16385;break;
        case 6:value.kind=static_cast<ProbeLightClipKind>(2);break;
        case 7:value.depthMode=static_cast<ProbeLightClipDepth>(2);break;
        case 8:value.center[0]=nan;break;case 9:value.center[1]=inf;break;
        case 10:value.modelViewProjectionGL[0]=(std::numeric_limits<float>::max)();break;
        case 11:value.modelViewProjectionGL[15]=nan;break;case 12:value.size=nan;break;
        case 13:value.size=0;break;case 14:value.size=.001f;break;case 15:value.size=1000001.f;break;
        case 16:value.positions[0][0]=std::nextafter(-1.f,0.f);break;
        default:value.positions[0]=value.positions[1];break;
        }
        unsigned plane=99;std::string diagnostic;
        need(!empty(value,&plane,&diagnostic),"invalid source scope, numeric state or noncanonical actual cube never proves no fragments");
        need(plane==(std::numeric_limits<unsigned>::max)() && !diagnostic.empty(),"failed proofs clear their result plane and retain an auditable reason");
    }
    auto value=cube();value.center[0]=3;
    need(!probeLightClipProvenEmpty(value,0,{512,512}),"zero expected source frame rejects");
    need(!probeLightClipProvenEmpty(value,invalidCompletion,{512,512}),"invalid expected source frame rejects");
    need(!probeLightClipProvenEmpty(value,91,{0,512}),"invalid expected source extent rejects");
    value.center[0]=(std::numeric_limits<float>::max)();need(!empty(value),"overflow-sized source center rejects before transform arithmetic");
    value=cube();value.center[0]=3;value.positions[2][1]=(std::numeric_limits<float>::quiet_NaN)();
    need(!empty(value),"NaN in actual vertex-buffer data rejects");
    value=cube();value.center[0]=3;value.positions[2][1]=(std::numeric_limits<float>::infinity)();
    need(!empty(value),"infinity in actual vertex-buffer data rejects");
    value=cube();value.center[0]=-1.e12f;value.modelViewProjectionGL.fill(0);
    value.modelViewProjectionGL[0]=(std::numeric_limits<float>::denorm_min)();
    value.modelViewProjectionGL[5]=value.modelViewProjectionGL[8]=value.modelViewProjectionGL[15]=1.e-35f;
    need(!empty(value),"subnormal coefficient flush uncertainty cannot produce a false outside proof");
    value=cube();value.center[0]=3;const auto before=value;
    need(empty(value) && value.positions==before.positions && value.modelViewProjectionGL==before.modelViewProjectionGL &&
        value.center==before.center && value.size==before.size && value.frame==before.frame,"proof recomputation changes no captured original inputs");
}
}
int main()
{
    try
    {
        light_clip_test::planes();light_clip_test::boundaries();light_clip_test::invalid();
        std::cout<<"[PASS] Probe light clip CPU controls: "<<light_clip_test::checks
            <<"; actual canonical cube inputs, conservative homogeneous planes; GLContexts=0 GPUExecuted=0 renderedLightSupport=0 fullSceneComplete=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
