// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only proof of the bounded native spotlight selection policy. Admission
// validates real owned light/image packets; no GL calls or GPU resources occur.
#define NOMINMAX
#include "../firedodo_native_spot_light_selection.h"
#include "../firedodo_native_terrain_lighting.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <list>
#include <utility>
#include <vector>

namespace
{
using namespace firedodo_native;
std::size_t checks=0;
void check(bool value,const char* message)
{
    ++checks;
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}

struct Candidate
{
    Id identity=0;
    int classification=-1;
    TerrainSpotLight light;
    SkyTextureSnapshot projector;
    float shadowFade=.25f;
};

Candidate candidate(Id identity,int classification)
{
    Candidate result; result.identity=identity; result.classification=classification;
    result.light.positionEye={{.5f,-.25f,2.f}};
    result.light.radius=16.f; result.light.colorLinear={{.75f,.5f,.25f}};
    result.light.falloff=.5f; result.light.ambiance=.125f;
    result.light.projectorParameters={{1.f,15.f,1.f,-1.f}};
    result.projector.resource=identity+100;
    result.projector.role=SkyTextureRole::Environment;
    result.projector.format=SkyTextureFormat::SRGBA8;
    result.projector.u=SkyTextureWrap::Mirror; result.projector.v=SkyTextureWrap::Clamp;
    result.projector.filter=SkyTextureFilter::Trilinear;
    result.projector.mips={{2,1,{128,192,255,255,255,96,32,255}},
                           {1,1,{192,144,144,255}}};
    result.projector.revision=skyTextureContentRevision(result.projector);
    return result;
}

using Attempt=std::pair<Id,int>;
struct Admission
{
    std::vector<Id> classified;
    std::vector<Attempt> attempted;
    TerrainSpotLightSnapshot packet;
    Id selectedIdentity=0;

    int classify(const Candidate& source)
    {
        classified.push_back(source.identity);
        return source.classification;
    }
    bool admit(const Candidate& source,int channel)
    {
        attempted.emplace_back(source.identity,channel);
        // Failure cannot partially replace the admitted packet. These are
        // production light/image validity checks, not a test validity bit.
        TerrainSpotLightSnapshot owned;
        owned.lights.push_back(source.light);
        owned.lights.front().projectorParameters[3]=channel>=2?source.shadowFade:-1.f;
        owned.projector=source.projector;
        owned.shadowChannel=channel;
        if(!owned.valid()) return false;
        packet=std::move(owned);
        selectedIdentity=source.identity;
        return true;
    }
};

template<class Range>
NativeSpotLightSelection select(const Range& source,std::size_t limit,bool prioritize,Admission& admission)
{
    return selectNativeSpotLight(source.begin(),source.end(),limit,prioritize,
        [&](const Candidate& value) { return admission.classify(value); },
        [&](const Candidate& value,int channel) { return admission.admit(value,channel); });
}

void selected(const NativeSpotLightSelection& result,const Admission& admission,
    std::size_t ordinal,int channel,std::size_t visited,std::size_t shadowed,
    std::size_t ordinary,std::size_t rejected,Id identity,const std::vector<Attempt>& attempts)
{
    check(result.selected && result.selectedOrdinal==ordinal && result.channel==channel,
        "selected original ordinal and exact current shadow channel");
    check(result.visitedPrefix==visited && result.attemptedShadowed==shadowed &&
        result.attemptedOrdinary==ordinary && result.rejected==rejected,
        "bounded prefix and actual full-admission telemetry");
    check(admission.attempted==attempts,"authored attempt order, skips and failed-shadow non-retry");
    check(admission.selectedIdentity==identity && admission.packet.valid() &&
        admission.packet.lights.size()==TerrainSpotLightSnapshot::maxLights &&
        admission.packet.shadowChannel==channel && admission.packet.projector.resource==identity+100,
        "only the complete chosen one-light/image packet is published");
    check((channel<0 && admission.packet.lights.front().projectorParameters[3]==-1.f) ||
        (channel>=2 && admission.packet.lights.front().projectorParameters[3]>=0.f),
        "ordinary and shadow-channel fade policy stays consistent");
}

void none(const NativeSpotLightSelection& result,const Admission& admission,
    std::size_t visited,std::size_t shadowed,std::size_t ordinary,std::size_t rejected,
    const std::vector<Attempt>& attempts)
{
    check(!result.selected && result.selectedOrdinal==NativeSpotLightSelection::none && result.channel==-1,
        "no selection has explicit neutral identity/channel");
    check(result.visitedPrefix==visited && result.attemptedShadowed==shadowed &&
        result.attemptedOrdinary==ordinary && result.rejected==rejected,
        "none/cap/invalid result reports actual bounded admissions");
    check(admission.attempted==attempts && admission.selectedIdentity==0 &&
        admission.packet.lights.empty() && !admission.packet.valid(),
        "invalid or absent candidates cannot publish a partial packet");
}

void priorityCases()
{
    std::vector<Candidate> source{candidate(1,-1),candidate(2,3),candidate(3,2)};
    Admission a; auto result=select(source,32,true,a);
    selected(result,a,1,3,2,1,0,0,2,{{2,3}});
    check(a.classified==std::vector<Id>{1,2},"slot1 wins before later slot0 by source order, not slot number");

    source={candidate(1,-1),candidate(2,2),candidate(3,3)};
    a={}; result=select(source,32,true,a);
    selected(result,a,1,2,2,1,0,0,2,{{2,2}});

    source[1].light.radius=0.f;
    a={}; result=select(source,32,true,a);
    selected(result,a,2,3,3,2,0,1,3,{{2,2},{3,3}});
    check(a.classified==std::vector<Id>{1,2,3},"invalid actual slot0 light permits valid later slot1 before ordinary");

    source={candidate(1,-1),candidate(2,3),candidate(3,2)};
    source[1].projector.mips.front().bytes.pop_back();
    a={}; result=select(source,32,true,a);
    selected(result,a,2,2,3,2,0,1,3,{{2,3},{3,2}});
    check(source[1].projector.validate()==SkyTextureCheck::InvalidData,
        "malformed owned projector pixels actually reject, rather than a precomputed flag");

    source={candidate(1,-1),candidate(2,2),candidate(3,3),candidate(4,-2),candidate(5,-1)};
    source[0].light.projectorNormalEye={{0,0,0}};
    source[1].shadowFade=std::numeric_limits<float>::quiet_NaN();
    source[2].projector.revision=0;
    a={}; result=select(source,32,true,a);
    selected(result,a,4,-1,5,2,2,3,5,{{2,2},{3,3},{1,-1},{5,-1}});
    check(a.classified==std::vector<Id>{1,2,3,4,5,1,2,3,4,5},
        "fallback restarts the same prefix and never re-admits rejected shadow candidates");
}

void capAndFallbackCases()
{
    std::vector<Candidate> source{candidate(1,-2),candidate(2,-1),candidate(3,-2),candidate(4,2)};
    Admission a; auto result=select(source,3,true,a);
    selected(result,a,1,-1,3,0,1,0,2,{{2,-1}});
    check(a.classified==std::vector<Id>{1,2,3,1,2},
        "nonspot/disabled-attachment occurrences consume prefix, outside shadow is never queried");

    a={}; result=select(source,4,true,a);
    selected(result,a,3,2,4,1,0,0,4,{{4,2}});
    check(a.classified==std::vector<Id>{1,2,3,4},"shadow at exact last allowed ordinal is included");

    a={}; result=select(source,0,true,a);
    none(result,a,0,0,0,0,{});
    check(a.classified.empty(),"zero light limit performs no metadata or texture-admission work");

    source={candidate(1,-2),candidate(2,-1),candidate(3,-1),candidate(4,-1)};
    source[1].light.radius=std::numeric_limits<float>::infinity();
    source[2].projector.role=SkyTextureRole::CloudCurrent;
    a={}; result=select(source,32,true,a);
    selected(result,a,3,-1,4,0,3,2,4,{{2,-1},{3,-1},{4,-1}});
    check(a.classified==std::vector<Id>{1,2,3,4,1,2,3,4},
        "ordinary-only fallback uses real invalid-light/image checks and stable original order");

    source={candidate(1,-2),candidate(2,0),candidate(3,1),candidate(4,4)};
    a={}; result=select(source,32,true,a);
    none(result,a,4,0,0,0,{});
    check(a.classified==std::vector<Id>{1,2,3,4,1,2,3,4},
        "unsupported metadata classes never reach projector capture");

    source={candidate(1,2),candidate(2,-1)};
    source[0].projector.mips.clear(); source[1].light.radius=0.f;
    a={}; result=select(source,2,true,a);
    none(result,a,2,1,1,2,{{1,2},{2,-1}});

    source.clear(); a={}; result=select(source,32,true,a);
    none(result,a,0,0,0,0,{});
    check(a.classified.empty(),"empty nearby set performs no admission work");

    std::list<Candidate> forward{candidate(1,-2),candidate(2,-1),candidate(3,3)};
    a={}; result=select(forward,std::numeric_limits<std::size_t>::max(),true,a);
    selected(result,a,2,3,3,1,0,0,3,{{3,3}});
    check(a.classified==std::vector<Id>{1,2,3},"forward iterators and huge configured limit stop at actual range end");
}

void neutralAndOwnershipCases()
{
    std::vector<Candidate> source{candidate(1,-1),candidate(2,2)};
    Admission a; auto result=select(source,32,false,a);
    selected(result,a,0,-1,1,0,1,0,1,{{1,-1}});
    check(a.classified==std::vector<Id>{1},"standalone no-preference policy preserves first valid spotlight");

    source={candidate(1,3),candidate(2,-1)};
    a={}; result=select(source,32,false,a);
    selected(result,a,0,3,1,1,0,0,1,{{1,3}});
    source[0].light.radius=0.f;
    a={}; result=select(source,32,false,a);
    selected(result,a,1,-1,2,1,1,1,2,{{1,3},{2,-1}});
    check(a.classified==std::vector<Id>{1,2},"one-phase standalone search attempts each original occurrence once");

    // RenderShadowDetail-disabled metadata supplies ordinary classification;
    // even a drawable formerly belonging to a slot must carry channel/fade -1.
    source={candidate(1,-1),candidate(2,-1)};
    source[0].shadowFade=.8f;
    a={}; result=select(source,32,true,a);
    selected(result,a,0,-1,2,0,1,0,1,{{1,-1}});
    check(a.packet.lights.front().projectorParameters[3]==-1.f,
        "disabled shadow metadata cannot leave a stale shadow fade on ordinary fallback");

    source={candidate(1,2)};
    a={}; result=select(source,32,true,a);
    selected(result,a,0,2,1,1,0,0,1,{{1,2}});
    const auto capturedMip0=a.packet.projector.mips[0].bytes;
    const auto capturedMip1=a.packet.projector.mips[1].bytes;
    const auto capturedLight=a.packet.lights.front().colorLinear;
    source[0].projector.mips[0].bytes.assign(8,0);
    source[0].projector.mips[1].bytes.assign(4,0);
    source[0].light.colorLinear={{0,0,0}};
    source.clear();
    check(a.packet.valid() && a.packet.projector.mips[0].bytes==capturedMip0 &&
        a.packet.projector.mips[1].bytes==capturedMip1 &&
        a.packet.lights.front().colorLinear==capturedLight,
        "complete selected mip chain and light stay owned after caller mutation/destruction");
}
}

int main()
{
    priorityCases(); capAndFallbackCases(); neutralAndOwnershipCases();
    std::cout<<"[PASS] NativeSpotLightSelection CPU: "<<checks
        <<" checks; real owned packet admission, stable shadow/ordinary priority, exact capped prefix, two-slot fallback, standalone/disabled/none, attempt telemetry and ownership; no GL/GPU"<<std::endl;
    return 0;
}
