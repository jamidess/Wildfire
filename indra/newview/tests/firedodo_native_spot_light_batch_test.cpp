// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only boundary proof for several independently owned projector lights.
// No GL calls, D3D device, GPU queue or viewer process is created here.
#define NOMINMAX
#include "../firedodo_native_spot_light_selection.h"
#include "../firedodo_native_terrain_lighting.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <list>
#include <utility>

namespace
{
using namespace firedodo_native;
std::size_t checks=0;
void check(bool value,const char* message)
{
    ++checks;
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
SkyTextureSnapshot asset(Id identity,unsigned variant=0)
{
    SkyTextureSnapshot image; image.resource=identity;
    image.format=SkyTextureFormat::SRGBA8;
    image.filter=static_cast<SkyTextureFilter>(variant%3);
    image.u=static_cast<SkyTextureWrap>(variant%3);
    image.v=static_cast<SkyTextureWrap>((variant+1)%3);
    image.mips={{2,2,{128,64,32,255,32,192,96,192,255,96,64,128,64,32,224,255}},
                {1,1,{96,128,160,208}}};
    image.revision=skyTextureContentRevision(image); return image;
}
TerrainSpotLight light(int channel=-1,float fade=.25f)
{
    TerrainSpotLight result; result.radius=32;
    result.positionEye={{.5f,-.25f,2.f}};
    result.colorLinear={{.75f,.5f,.25f}};
    result.falloff=.5f; result.ambiance=.125f;
    result.projectorParameters={{1.f,31.f,1.f,channel<0?-1.f:fade}};
    return result;
}
TerrainSpotLightSnapshot packet()
{
    TerrainSpotLightSnapshot p;
    p.projectors={asset(101,0),asset(102,1),asset(103,2)};
    p.lights={light(2,.125f),light(3,.625f),light(-1)};
    p.bindings={{0,2},{1,3},{2,-1}}; return p;
}
void snapshotCases()
{
    auto p=packet();
    check(p.valid() && p.batched(),"three independent assets and two real shadow channels admit one owned batch");
    check(p.projectorCount()==3 && p.usesShadowSlot(0) && p.usesShadowSlot(1) && p.hasShadows(),
        "both selected native slots are required even with an additional unshadowed light");
    for(unsigned n=0;n<3;++n)
    {
        check(p.bindingAt(n).projectorAsset==n && p.bindingAt(n).shadowChannel==p.bindings[n].shadowChannel,
            "per-light asset and actual GL source channel preserve their authored association");
        check(p.projectorAt(n).resource==101+n && p.projectorAt(n).filter==static_cast<SkyTextureFilter>(n),
            "asset lookup preserves each independent identity and effective sampler");
    }
    auto wrong=p; wrong.bindings.pop_back(); check(!wrong.valid(),"missing one routing entry rejects the whole batch");
    wrong=p; wrong.bindings.push_back({0,-1}); check(!wrong.valid(),"extra routing entry rejects the whole batch");
    wrong=p; wrong.bindings[1].projectorAsset=3; check(!wrong.valid(),"out-of-bounds projector reference rejects before upload");
    wrong=p; wrong.bindings[2].projectorAsset=0; check(!wrong.valid(),"unused owned asset rejects instead of allocating hidden descriptors");
    wrong=p; wrong.projectors.push_back(wrong.projectors.front());
    wrong.lights.push_back(light(-1)); wrong.bindings.push_back({3,-1});
    check(!wrong.valid(),"duplicate resource and content revision reject instead of duplicating an asset");
    wrong=p; wrong.projector=asset(200); check(!wrong.valid(),"legacy asset cannot coexist with explicit batch assets");
    wrong=p; wrong.shadowChannel=2; check(!wrong.valid(),"legacy selected shadow channel cannot coexist with batch routing");
    wrong=p; wrong.bindings[0].shadowChannel=0; check(!wrong.valid(),"directional red channel cannot route a projector shadow");
    wrong=p; wrong.bindings[0].shadowChannel=1; check(!wrong.valid(),"ambient-occlusion green channel cannot route a projector shadow");
    wrong=p; wrong.bindings[0].shadowChannel=4; check(!wrong.valid(),"unknown shadow channel rejects");
    wrong=p; wrong.bindings[0].shadowChannel=-2; check(!wrong.valid(),"unknown negative shadow channel rejects");
    wrong=p; wrong.lights[0].projectorParameters[3]=-1; check(!wrong.valid(),"selected slot requires a real additive shadow fade");
    wrong=p; wrong.lights[2].projectorParameters[3]=0; check(!wrong.valid(),"unshadowed light cannot silently become a shadowed light");
    wrong=p; wrong.lights[1].projectorParameters[3]=1.001f; check(!wrong.valid(),"shadow fade above one rejects");
    wrong=p; wrong.lights[0].colorLinear[1]=std::numeric_limits<float>::quiet_NaN();
    check(!wrong.valid(),"nonfinite light contribution rejects before commands");
    wrong=p; wrong.inverseProjection[7]=std::numeric_limits<float>::infinity();
    check(!wrong.valid(),"nonfinite common camera rejects before commands");
    wrong=p; wrong.projectors[1].mips[0].bytes.pop_back(); check(!wrong.valid(),"truncated independently owned second texture rejects");
    wrong=p; wrong.projectors[2].role=SkyTextureRole::CloudCurrent; check(!wrong.valid(),"projector asset role must be Environment");
    wrong=p; wrong.projectors[1].resource=0; check(!wrong.valid(),"missing second projector identity rejects");
    wrong=p; wrong.projectors[2].revision=0; check(!wrong.valid(),"missing third projector revision rejects");
    wrong=p; wrong.projectors[1].filter=static_cast<SkyTextureFilter>(3); check(!wrong.valid(),"unsupported effective sampler rejects");

    auto shared=p;
    shared.projectors.resize(1); for(auto& b:shared.bindings) b.projectorAsset=0;
    check(shared.valid(),"many independently positioned lights may share one deduplicated owned texture");
    auto ordinary=shared;
    for(std::size_t n=0;n<ordinary.lights.size();++n) { ordinary.bindings[n].shadowChannel=-1; ordinary.lights[n].projectorParameters[3]=-1; }
    check(ordinary.valid() && !ordinary.hasShadows() && !ordinary.usesShadowSlot(0) && !ordinary.usesShadowSlot(1),
        "an all-unshadowed batch requires no synthetic neutral shadow generation");
    auto oneSlot=shared; oneSlot.bindings[1].shadowChannel=2;
    check(oneSlot.valid() && oneSlot.usesShadowSlot(0) && !oneSlot.usesShadowSlot(1),
        "two lights referencing slot zero retain one exact slot requirement");
    auto owned=p; const auto bytes=owned.projectors[1].mips[0].bytes;
    p.projectors[1].mips[0].bytes.assign(16,0); p.lights[1].radius=0; p.bindings.clear();
    check(owned.valid() && owned.projectors[1].mips[0].bytes==bytes && owned.lights[1].radius==32,
        "owned light transforms, routing and texture bytes survive caller mutation");
    p={}; check(owned.valid(),"owned aggregate survives caller packet destruction");

    TerrainSpotLightSnapshot legacy; legacy.lights={light(2)};
    legacy.projector=asset(501); legacy.shadowChannel=2;
    check(legacy.valid() && !legacy.batched() && legacy.projectorCount()==1,
        "unchanged standalone one-light packet stays admitted through the old API");
    check(legacy.bindingAt(0).projectorAsset==0 && legacy.bindingAt(0).shadowChannel==2,
        "legacy adapter retains its selected source channel");
    legacy.lights.push_back(light(2)); check(!legacy.valid(),"legacy mode remains explicitly limited to one independently owned projector");
    TerrainSpotLightSnapshot empty; check(!empty.valid(),"empty light packet cannot masquerade as an admitted batch");
}
void boundsCases()
{
    TerrainSpotLightSnapshot p; p.projectors={asset(601)};
    p.lights.assign(TerrainSpotLightSnapshot::maxBatchLights,light(-1));
    p.bindings.assign(p.lights.size(),TerrainSpotLightBinding{0,-1});
    check(p.valid(),"exact 256 independently bounded lights sharing one asset admit");
    p.lights.push_back(light(-1)); p.bindings.push_back({0,-1});
    check(!p.valid(),"257th light rejects before any GPU allocation");
    p={};
    for(std::size_t n=0;n<TerrainSpotLightSnapshot::maxProjectors;++n)
    { p.projectors.push_back(asset(700+n,static_cast<unsigned>(n))); p.lights.push_back(light(-1)); p.bindings.push_back({static_cast<std::uint32_t>(n),-1}); }
    check(p.valid(),"exact 12 independent shader-visible texture/sampler assets admit");
    p.projectors.push_back(asset(800)); p.lights.push_back(light(-1)); p.bindings.push_back({12,-1});
    check(!p.valid(),"13th projector asset rejects before exceeding the fixed SM5 sampler boundary");

    // A single complete selected-base Point image may occupy the exact byte
    // budget. The second individually valid 1x1 asset makes the aggregate
    // exceed it, so this proves a total bound rather than a per-image bound.
    p={}; SkyTextureSnapshot large; large.resource=901; large.revision=1;
    large.filter=SkyTextureFilter::Point; large.lastMip=0;
    large.mips={{4096,4096,std::vector<std::uint8_t>(static_cast<std::size_t>(TerrainSpotLightSnapshot::maxProjectorBytes),128)}};
    check(large.validate()==SkyTextureCheck::Ready,"authored exact-budget single image is itself valid");
    p.projectors.push_back(std::move(large)); p.lights.push_back(light(-1)); p.bindings.push_back({0,-1});
    check(p.valid(),"exact aggregate projector byte boundary admits");
    auto tiny=asset(902); tiny.mips={{1,1,{128,64,32,255}}}; tiny.revision=skyTextureContentRevision(tiny);
    check(tiny.validate()==SkyTextureCheck::Ready,"independently valid four-byte second image fixture");
    p.projectors.push_back(std::move(tiny)); p.lights.push_back(light(-1)); p.bindings.push_back({1,-1});
    check(!p.valid(),"individually valid assets exceeding the aggregate byte budget reject");
    p.projectors.pop_back(); p.lights.pop_back(); p.bindings.pop_back();
    check(p.valid(),"removing the excess asset restores admission without a poisoned packet");
}
void scalarCases()
{
    const auto p=packet(); const std::array<float,4> diffuse{{.72f,.41f,.29f,.5f}};
    const std::array<float,4> normal{{.5f,.5f,0,0}};
    const std::array<float,3> eye{{.25f,.25f,.5f}};
    const std::array<float,2> visibility{{.15f,.45f}};
    for(unsigned classic=0;classic<2;++classic)
    {
        TerrainLightingParameters parameters; parameters.classicMode=static_cast<float>(classic); parameters.preExposure=2.3f;
        const auto actual=shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,parameters,&p,1,&visibility);
        std::array<float,3> sum{};
        for(unsigned n=0;n<3;++n)
        {
            TerrainSpotLightSnapshot one; one.inverseProjection=p.inverseProjection; one.lights={p.lights[n]};
            one.projector=p.projectors[p.bindings[n].projectorAsset]; one.shadowChannel=p.bindings[n].shadowChannel;
            const auto part=shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,parameters,&one,
                one.shadowChannel>=2?visibility[static_cast<unsigned>(one.shadowChannel-2)]:1.f);
            check(part[0]>0 && part[1]>0 && part[2]>0,"each independently textured reference light contributes nonzero RGB");
            for(unsigned c=0;c<3;++c) sum[c]+=part[c];
        }
        for(unsigned c=0;c<3;++c)
            check(std::abs(actual[c]-sum[c])<=32*std::numeric_limits<float>::epsilon()*std::max(1.f,std::abs(sum[c])),
                "CPU batch routing equals independent legacy one-light contributions with one selected visibility per light");
        check(shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,parameters,&p)==std::array<float,3>{},
            "CPU diagnostic cannot invent missing batch shadow planes");
        const std::array<float,2> wrongSlots{{visibility[1],visibility[0]}};
        check(shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,parameters,&p,1,&wrongSlots)!=actual,
            "authored CPU slot association control has a nonzero visible effect");
        auto noFade=p; noFade.lights[0].projectorParameters[3]=noFade.lights[1].projectorParameters[3]=0;
        check(shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,parameters,&noFade,1,&visibility)!=actual,
            "authored late additive shadow fade control has a nonzero visible effect");
    }
    auto invalid=visibility; invalid[1]=std::numeric_limits<float>::quiet_NaN();
    check(shadeTerrainSpotLightsDiagnostic(diffuse,normal,eye,TerrainLightingParameters{},&p,1,&invalid)==std::array<float,3>{},
        "nonfinite second diagnostic visibility rejects atomically");
}
// Stable collection uses a forward-only source with unsupported entries and
// independent rejected textures. Rejected admission never aborts later lights.
void collectionCases()
{
    struct Source { Id id; int channel; bool admits; };
    const std::list<Source> source{{1,-2,false},{2,-1,true},{3,2,false},{4,3,true},{5,-1,true},{6,0,false},{7,2,true}};
    std::vector<std::pair<Id,int>> attempts; std::vector<Id> admitted;
    const auto classify=[](const Source& s) { return s.channel; };
    const auto admit=[&](const Source& s,int channel) { attempts.emplace_back(s.id,channel); if(s.admits) admitted.push_back(s.id); return s.admits; };
    const auto result=collectNativeSpotLights(source.begin(),source.end(),5,classify,admit);
    check(result.visitedPrefix==5 && result.attemptedShadowed==2 && result.attemptedOrdinary==2,
        "exact original nearby prefix counts every occurrence including nonprojectors");
    check(result.admitted==3 && result.admittedShadowed==1 && result.admittedOrdinary==2 && result.rejected==1,
        "actual successful and rejected complete-packet admissions have independent telemetry");
    check(attempts==std::vector<std::pair<Id,int>>{{2,-1},{3,2},{4,3},{5,-1}} && admitted==std::vector<Id>{2,4,5},
        "single source traversal preserves order without prioritizing shadows or aborting after a rejected asset");
    attempts.clear(); admitted.clear();
    const auto zero=collectNativeSpotLights(source.begin(),source.end(),0,classify,admit);
    check(zero.visitedPrefix==0 && zero.admitted==0 && attempts.empty(),"zero nearby limit performs no classification or texture admission");
    const auto all=collectNativeSpotLights(source.begin(),source.end(),std::numeric_limits<std::size_t>::max(),classify,admit);
    check(all.visitedPrefix==7 && all.admitted==4 && all.rejected==1 && all.attemptedShadowed==3 && all.attemptedOrdinary==2,
        "large limit safely stops at the forward range end and skips unknown classes");
    check(admitted==std::vector<Id>{2,4,5,7},"later shadowed light remains collectable after earlier shadowed rejection");
}
}
int main()
{
    snapshotCases(); boundsCases(); scalarCases(); collectionCases();
    std::cout<<"[PASS] "<<checks<<" native projector batch CPU boundary checks: independent texture/sampler/slot routing, owned snapshots, exact light/asset/byte caps and stable nearby collection"<<std::endl;
    return 0;
}
