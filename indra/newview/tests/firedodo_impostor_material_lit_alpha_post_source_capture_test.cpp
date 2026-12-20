// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_IMPOSTOR_ALPHA_POST_CAPTURE_COMPANION
#include "firedodo_impostor_material_alpha_post_source_capture_test.cpp"
#include "../firedodo_impostor_material_lit_alpha_post_source_stream.h"
namespace {
ImpostorMaterialAlphaLighting litAlphaLighting() {
    ImpostorMaterialAlphaLighting value;value.enabled=true;value.lighting.preExposure=1;
    for(unsigned face=0;face<6;++face) {auto& image=value.skyFaces[face];image.resource=900;image.revision=1;image.role=SkyTextureRole::Environment;
        image.format=SkyTextureFormat::LinearRGBA8;image.u=image.v=SkyTextureWrap::Clamp;image.filter=SkyTextureFilter::Linear;image.lastMip=0;
        image.mips.push_back({64,64,std::vector<std::uint8_t>(64*64*4,std::uint8_t(90+face))});}
    Fixture fixture;value.brdf=fixture.image;value.legacyLightFunc=fixture.image;value.legacyLightFunc.resource=901;
    value.legacyLightFunc.format=SkyTextureFormat::LinearRGBA32F;value.legacyLightFunc.u=value.legacyLightFunc.v=SkyTextureWrap::Clamp;
    value.legacyLightFunc.filter=SkyTextureFilter::Point;value.legacyLightFunc.lastMip=0;value.legacyLightFunc.mips={{1,1,std::vector<std::uint8_t>(16)}};
    const std::array<float,4> lookup{{.5f,.5f,.5f,1.f}};std::memcpy(value.legacyLightFunc.mips[0].bytes.data(),lookup.data(),16);
    check(value.valid(),"fixture owns original CPU cube faces and analytic lookup tables");return value;
}
struct LitAlphaFixture {
    Fixture ordinary;
    std::array<LegacyMaterialVertex,3> legacyVertices{};
    std::array<PbrMeshVertex,3> pbrVertices{};
    std::array<std::uint32_t,3> elements{{0,1,2}};
    LitAlphaFixture() {
        for(unsigned at=0;at<3;++at) {auto& legacy=legacyVertices[at];auto& pbr=pbrVertices[at];
            legacy.position=ordinary.vertices[at].position;legacy.normal={{0,0,1}};legacy.tangent={{1,0,0,1}};
            legacy.color={{201,140,80,170}};legacy.weights=ordinary.vertices[at].weights;legacy.uv={{{{0,0}},{{.25f,.5f}},{{.75f,.125f}}}};
            pbr.position=legacy.position;pbr.normal=legacy.normal;pbr.tangent=legacy.tangent;pbr.color=legacy.color;pbr.weights=legacy.weights;pbr.uv={{.25f,.75f}};
        }
    }
    LegacyAlphaDrawSource legacy(unsigned mask,unsigned phase,unsigned sweep) const {
        LegacyAlphaDrawSource value;value.resource=910+mask;value.revision=1;value.vertices=legacyVertices.data();value.vertexCount=3;
        value.indices=elements.data();value.indexCount=3;value.skinned=phase==0;value.hasLights=true;
        value.material.hasNormalMap=(mask&8u)!=0;value.material.hasSpecularMap=(mask&4u)!=0;value.material.emissiveBrightness=mask&4u?1.f:0.f;
        value.material.specularColor={{.5f,.4f,.3f,.75f}};value.material.envIntensity=.2f;
        value.state.minimumAlpha=0;value.state.depthWrite=phase==0 || sweep==1;value.state.waterPlane={{0,0,1,20}};
        value.textures.fill(&ordinary.image);return value;
    }
    PbrAlphaDrawSource pbr(unsigned phase,unsigned sweep) const {
        PbrAlphaDrawSource value;value.resource=950;value.revision=1;value.vertices=pbrVertices.data();value.vertexCount=3;
        value.indices=elements.data();value.indexCount=3;value.skinned=phase==0;value.hasLights=true;value.state.minimumAlpha=0;
        value.state.depthWrite=phase==0 || sweep==1;value.state.waterPlane={{0,0,1,20}};value.material.metallicFactor=.5f;value.material.roughnessFactor=.2f;
        value.material.emissiveColor={{.1f,.2f,.3f}};value.textures.fill(&ordinary.image);return value;
    }
};
ImpostorMaterialSourcePacket litAlphaPacket(Id sourceEpoch=epoch) {
    LitAlphaFixture fixture;auto lighting=litAlphaLighting();ImpostorMaterialSourceCapture owner;
    check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"lit alpha collector starts");
    for(unsigned sweep=0;sweep<2;++sweep) {
        check(owner.witnessAlphaSkipScreenCopy(sweep,false) && owner.witnessAlphaLitInputs(sweep,lighting),"each source traversal owns immutable actual depth policy and CPU sky lighting");
        Id serial=0;
        for(unsigned phase=0;phase<2;++phase) {
            for(unsigned mask:{1u,5u,9u,13u}) {auto a=fixture.legacy(mask,phase,sweep),b=a;b.resource++;
                check(owner.appendLegacyAlphaPhysical(sweep,++serial,{a,b},{0,1},{{13,3},{16,3}},13,6,fixture.ordinary.pose(phase==0?3u:2u)),"all eight physical legacy BLEND permutations preserve exact cross-node intervals");
                if(mask==5) {auto p=fixture.pbr(phase,sweep),q=p;q.resource++;
                    check(owner.appendPbrAlphaPhysical(sweep,++serial,{p,q},{0,1},{{13,3},{16,3}},13,6,fixture.ordinary.pose(phase==0?3u:2u)),"PBR remains between adjacent legacy calls in observed order");}
                if(mask==9)for(bool bright:{false,true}) {auto a0=alphaSource(fixture.ordinary,phase,sweep,bright,false),b0=a0;b0.geometry.resource++;
                    check(owner.appendAlphaPhysical(sweep,++serial,{a0,b0},{0,1},{{13,3},{16,3}},13,6,fixture.ordinary.pose(phase==0?3u:2u)),"ordinary and fullbright interleave with both lit families without regrouping");}
            }
            check(owner.witnessAlphaPhase(sweep,phase),"both live phase boundaries are witnessed");
        }
    }
    lighting.skyFaces[0].mips[0].bytes[0]=0;fixture.legacyVertices[0].position[0]=99;
    ImpostorMaterialSourcePacket packet;check(owner.finish(packet) && packet.valid(),"all four alpha families publish one complete source packet");
    check(packet.allPhysicalDraws()==28 && packet.allRunCount()==56 && packet.census.nativeRuns==0,"lit additions use aggregate existing physical/run budgets without entering deferred counters");
    for(unsigned sweep=0;sweep<2;++sweep) {const auto& post=packet.alphaPost[sweep];
        check(post.legacy.draws().size()==16 && post.pbr.draws().size()==4 && post.draws.size()==8 && post.events.size()==28,"typed banks and exact mixed master tape retain every native run");
        check(post.event(0).bank==ImpostorMaterialAlphaBank::Legacy && post.event(4).bank==ImpostorMaterialAlphaBank::Pbr && post.event(8).bank==ImpostorMaterialAlphaBank::Simple &&
            post.event(12).bank==ImpostorMaterialAlphaBank::Legacy,"master tape preserves live material/family switching");
        check(post.litInputs.skyFaces[0].mips[0].bytes[0]!=0 && post.legacy.vertices()[0].position[0]!=99,"lighting and material geometry own immutable source data");
        check(packet.census.alphaPhaseRuns[sweep][0]==14 && packet.census.alphaPhaseRuns[sweep][1]==14 && packet.census.alphaPhysicalNodeMemberships[sweep]==28,
            "all lit phases and cross-node physical memberships are included");
    }
    return packet;
}
void litAlphaNegatives() {
    auto packet=litAlphaPacket();
    for(unsigned mutation=0;mutation<8;++mutation) {auto bad=packet;
        switch(mutation){case 0:bad.alphaPost[0].litInputs={};break;case 1:bad.alphaPost[1].events.clear();break;
            case 2:++bad.alphaPost[0].events[0].draw;break;case 3:++bad.alphaPost[1].legacyDraws[0].physicalSerial;break;
            case 4:++bad.alphaPost[0].physical[0].firstDraw;break;case 5:bad.alphaPost[1].litInputs.skyFaces[2].mips[0].bytes.clear();break;
            case 6:++bad.census.alphaNativeRuns[0];break;case 7:bad.alphaPost[1].witnessedPhases[1]=false;break;}
        check(!bad.valid(),"missing lighting, sorted tape, ownership, repeated phase or exact census evidence rejects atomically");}
    LitAlphaFixture fixture;ImpostorMaterialSourceCapture owner;check(owner.begin({frame,epoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0}}),"negative collector starts");
    check(owner.witnessAlphaSkipScreenCopy(0,false),"negative fixture observes actual depth mode");
    check(!owner.appendLegacyAlphaPhysical(0,1,{fixture.legacy(1,0,0)},{0},{{13,3}},13,3,fixture.ordinary.pose(3)),"a lit physical draw requires its actual source lighting before capture");
    ImpostorMaterialSourceCapture changed;check(changed.begin({frame,epoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0}}),"immutable lighting fixture starts");
    auto first=litAlphaLighting();check(changed.witnessAlphaLitInputs(0,first),"first lighting is owned");first.environmentTransform[0]=.5f;
    check(!changed.witnessAlphaLitInputs(0,first),"source-eye lighting changes within a sweep are rejected");
}
}
int main(){try{alphaPacket();alphaPacket(epoch,true);alphaStream();alphaGeneration();litAlphaPacket();litAlphaNegatives();std::cout<<"PASS lit alpha post source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL lit alpha post source capture: "<<error.what()<<'\n';return 1;}}
