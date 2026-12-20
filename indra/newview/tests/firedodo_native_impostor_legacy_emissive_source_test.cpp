// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma push_macro("main")
#undef main
#define main firedodoLegacyEmissiveUnusedBaselineMain
#include "firedodo_native_impostor_legacy_source_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_impostor.h"

namespace impostor_legacy_emissive_source_test
{
using namespace firedodo_native;
namespace base=impostor_legacy_source_test;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static std::vector<unsigned> passes(){std::vector<unsigned> result;for(unsigned pass=0;pass<24;++pass)result.push_back(pass);return result;}
static LegacyMaterialDraw& corruptDraw(ImpostorMaterialSourcePacket& source,std::size_t index=0)
{
    // Fault injection into this test-owned object only. No production mutator
    // bypasses snapshot capture, and the validator must still reject bad data.
    return const_cast<LegacyMaterialDraw&>(source.legacy.draws()[index]);
}
static void run()
{
    for(unsigned pass=0;pass<24;++pass)for(float brightness:{0.f,1.f}) {
        auto source=base::packet({pass},false,0,false,brightness);const bool masked=pass%3==1;
        need(source.valid()==(!masked || brightness==0),"all24 exact deferred slots admit OPAQUE/EMISSIVE0/1 and MASK0 only");
        if(masked&&brightness==1)continue;
        const auto& draw=source.legacy.draws()[0];const auto& pose=source.legacyView.matrices[0];
        const auto mode=masked?LegacyMaterialAlphaMode::AlphaMask:pass%3==2?LegacyMaterialAlphaMode::Emissive:LegacyMaterialAlphaMode::Opaque;
        need(draw.material.alphaMode==mode&&draw.material.emissiveBrightness==brightness&&source.legacyDraws[0].pass==pass,
            "original alpha family and exact linked fullbright value survive source ownership");
        need(source.census.legacyRuns==1&&source.census.legacyPassRuns[pass]==1&&source.census.maskRuns==std::size_t(masked),
            "EMISSIVE contributes its exact physical slot while never claiming a MASK run");
        LegacyMaterialDrawConstants constants(pose,draw);
        need(constants.data[66]==brightness&&constants.data[70]==static_cast<float>(mode),"existing canonical constants preserve brightness and EMISSIVE mode3");
        need(pose.skin.joints.size()==(pass>=12?110u:0u)&&source.triangleBase(0)==1,"static/linked110 variants retain their existing geometry owner and pose contract");
        std::uint64_t bytes=0;need(source.dynamicBytes(bytes)&&bytes==base::expectedBytes(source),"EMISSIVE permission adds no hidden payload or uncharged image/palette bytes");
    }
    auto all=base::packet(passes());need(all.valid()&&all.census.legacyRuns==24&&all.census.maskRuns==8,"pure all24 bank owns each OPAQUE/MASK/EMISSIVE pass exactly once");
    for(unsigned pass=0;pass<24;++pass)need(all.census.legacyPassRuns[pass]==1&&all.legacyDraws[pass].pass==pass,"complete fullslot census has no previously empty EMISSIVE gap");
    auto cross=base::packet(passes(),true);need(cross.valid()&&cross.census.crossNodePhysicalDraws==1,"all24 slots retain complete cross-node physical provenance");
    std::vector<float> values;for(unsigned pass=0;pass<24;++pass)values.push_back(pass%3==1?0.f:1.f);
    auto mixed=base::packet(passes(),false,0,false,0.f,&values);base::addMixedBanks(mixed);
    need(mixed.valid()&&mixed.census.legacyRuns==24&&mixed.census.pbrRuns==2,"all24 legacy families with actual0/1 mix with unchanged SIMPLE/PBR banks");
    need(mixed.legacy.draws()[2].material.emissiveBrightness==1&&mixed.legacy.draws()[1].material.emissiveBrightness==0,
        "nonzero fullbright remains scoped to real OPAQUE/EMISSIVE deferred families");
    std::uint64_t bytes=0;need(mixed.dynamicBytes(bytes)&&bytes==base::expectedBytes(mixed),"complete mixed source retains the common exact byte budget");
    for(float badBrightness:{-.1f,.25f,.999f,1.001f,2.f,(std::numeric_limits<float>::infinity)(),
        -(std::numeric_limits<float>::infinity)(),(std::numeric_limits<float>::quiet_NaN)()}) {
        for(unsigned pass:{0u,2u,12u,14u}){auto bad=base::packet({pass});corruptDraw(bad).material.emissiveBrightness=badBrightness;
            need(!bad.valid(),"fractional, negative, oversized and nonfinite brightness never gains deferred source permission");}
    }
    for(int mode:{-1,1,4,255}){auto bad=base::packet({2});corruptDraw(bad).material.alphaMode=static_cast<LegacyMaterialAlphaMode>(mode);
        need(!bad.valid(),"BLEND and unknown alpha modes never inherit EMISSIVE admission");}
    for(unsigned mutation=0;mutation<9;++mutation){auto bad=all;switch(mutation){
        case 0:bad.legacyDraws[2].pass=0;break;
        case 1:bad.legacyDraws[2].pass=1;break;
        case 2:--bad.census.legacyPassRuns[2];break;
        case 3:++bad.census.maskRuns;break;
        case 4:bad.events.erase(bad.events.begin()+2);break;
        case 5:std::swap(bad.events[1],bad.events[2]);break;
        case 6:bad.physical[2].bankSerial=2;break;
        case 7:bad.legacyDraws[2].state.blendEnabled=true;break;
        default:corruptDraw(bad,1).material.emissiveBrightness=1;break;
    }need(!bad.valid(),"new EMISSIVE slots require exact family/order/census/depth state while MASK fullbright remains fallback");}
    ImpostorGenerationSource source;source.variant=ImpostorSourceVariant::Material;source.identity={901,902,1,903};source.census.complete=true;source.materialSource=all;
    need(source.valid()&&source.materialPlaneCount()==4,"EMISSIVE remains inside the owned Material source envelope");
    source.variant=ImpostorSourceVariant::Legacy;need(!source.valid(),"historical Legacy source cannot carry the new nonneutral Material payload");
    source.variant=ImpostorSourceVariant::Mesh;source.meshSource=mixed.simple;source.materialSource={};
    need(source.valid()&&source.materialSource.neutral(),"historical Mesh source still works with a neutral Material packet");
    source.materialSource=all;need(!source.valid(),"historical Mesh source receives no EMISSIVE or Material payload permission");
    source.materialSource={};source.materialSource.census.legacyPassRuns[2]=1;
    need(!source.valid()&&!source.materialSource.neutral(),"even hidden inline EMISSIVE census is nonneutral for older source profiles");
    std::cout<<"PASS legacy emissive impostor source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){impostor_legacy_emissive_source_test::run();}
