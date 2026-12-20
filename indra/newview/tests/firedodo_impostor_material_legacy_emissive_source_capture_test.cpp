// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established owned-source fixture without executing its baseline main.
#define main firedodoLegacySourceBaselineMain
#include "firedodo_impostor_material_legacy_source_capture_test.cpp"
#undef main

namespace {
ImpostorMaterialSourcePacket emissivePacket(Id sourceEpoch) {
    Fixture data;ImpostorMaterialSourceCapture owner;
    check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"all24-stage source begins with the original Material identity and node bounds");
    for(unsigned pass=0;pass<24;++pass) {
        auto source=data.source(pass);source.resource+=pass*2;source.material.emissiveBrightness=pass%3!=1&&(pass&1)?1.f:0.f;
        auto child=source;child.resource++;
        check(owner.appendLegacyPhysical(Id(pass)+1,pass,{source,child},{0,1},{{13,3},{16,3}},13,6,data.pose(pass),{}),
            "all24 source variants preserve each original physical call and both node memberships");
    }
    data.vertices[0].color[3]=0;data.images[0].mips[0].bytes[3]=0;
    ImpostorMaterialSourcePacket result;
    check(owner.finish(result)&&result.valid(),"all24 real deferred phases finish atomically in one purelegacy packet");
    check(result.census.legacyRuns==48&&result.census.physicalDraws==24&&result.census.maskRuns==16&&
        result.census.riggedRuns==24&&result.census.crossNodePhysicalDraws==24&&result.census.pbrRuns==0,
        "emissive is neither alphaMASK nor PBR and physical counts remain distinct from native runs");
    for(unsigned pass=0;pass<24;++pass) {
        const auto& draw=result.legacy.draws()[pass*2];
        check(result.census.legacyPassRuns[pass]==2&&result.legacyDraws[pass*2].pass==pass&&
            draw.material.emissiveBrightness==(pass%3!=1&&(pass&1)?1.f:0.f),"all24 exact slot counts and actualboolean brightness survive ownership");
    }
    check(result.legacy.vertices()[0].color[3]==211&&result.legacy.textures()[0].mips[0].bytes[3]==211,
        "authored texture/COLOR4U alpha remain owned inputs for EMISSIVE rather than reconstructed coverage");
    return result;
}
void emissiveDomain() {
    Fixture data;
    for(unsigned pass=0;pass<24;++pass)for(unsigned brightness=0;brightness<2;++brightness) {
        ImpostorMaterialSourceCapture owner;
        check(owner.begin({frame,epoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0}}),
            "each physical permutation has an independent atomic collector");
        auto source=data.source(pass);source.material.emissiveBrightness=float(brightness);
        const bool supported=pass%3!=1||brightness==0;
        check(owner.appendLegacyPhysical(1,pass,{source},{0},{{0,3}},0,3,data.pose(pass),{})==supported,
            "OPAQUE/EMISSIVE admit booleanbrightness while MASKfullbright remains a post-family refusal");
        ImpostorMaterialSourcePacket output;
        check(supported?(owner.finish(output)&&output.valid()):!owner.valid(),"unsupported material state cannot publish a partial packet");
    }
    const std::array<float,7> invalid{{-.1f,.25f,.999f,1.001f,2.f,(std::numeric_limits<float>::infinity)(),
        (std::numeric_limits<float>::quiet_NaN)()}};
    for(float brightness:invalid) {
        ImpostorMaterialSourceCapture owner;check(owner.begin({frame,epoch,ticket.resource,ticket.generation},camera(),
            {{801,1,ImpostorMeshSourceNode::noParent,0}}),"invalid linkedbrightness fixture begins");
        auto source=data.source(2);source.material.emissiveBrightness=brightness;
        check(!owner.appendLegacyPhysical(1,2,{source},{0},{{0,3}},0,3,data.pose(2),{})&&!owner.valid(),
            "nonfinite, fractional and out-of-range brightness values never masquerade as LLDrawInfo boolean state");
    }
}
void emissiveGeneration() {
    ImpostorGenerationCaptureFlags flags;flags.materialProfile=true;flags.materialLegacy=true;flags.attachmentDraws=2;
    ImpostorGenerationCapture capture(epoch);const auto depth=camera();
    check(capture.arm(frame,backend)&&capture.begin(ticket,cookie,stamp,extent,flags,&depth),"all24 source generation preserves its real envelope");
    auto source=emissivePacket(capture.sourceEpoch());
    for(unsigned pass=0;pass<24;++pass) {
        check(capture.beginPass(ImpostorGenerationCapturePass::DeferredLegacyMaterial,nullptr,false,pass),"genuinefullPass order opens every legacyphase");
        check(capture.reserveReadback(12,65536)&&capture.materialLegacyPhysicalDraw(cookie,capture.nextPhysicalSerial(),6,6,12,65536,pass),
            "each EMISSIVE or otherdeferred physical call consumes the same irreversible source budget");
        check(capture.endPass(1),"an emissive phase can contain a certified draw rather than an inferredempty witness");
    }
    using Pass=ImpostorGenerationCapturePass;
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(capture.beginPass(pass)&&capture.endPass(0),"optionalclassic bodypasses remain explicit");
    for(auto pass:{Pass::Post0,Pass::Post1})check(capture.beginPass(pass,nullptr,true)&&capture.endPass(0),"this stage adds no postpermission");
    ImpostorGenerationCensus census;census.complete=true;
    check(capture.finish(ticket,cookie,census,nullptr,&source),"all24 physical and packetcensus agree at publication");
    ImpostorGenerationSource output;
    check(capture.take(output)&&output.valid()&&output.variant==ImpostorSourceVariant::Material&&
        !output.hasAvatarPost&&output.materialSource.census.legacyRuns==48,"material emission introduces no new postpayload or historicalprofile permission");
    for(unsigned mutation=0;mutation<6;++mutation) {
        auto bad=source;
        switch(mutation) {
        case 0:bad.legacyDraws[4].pass=0;break;
        case 1:bad.census.legacyPassRuns[2]=0;break;
        case 2:std::swap(bad.events[3],bad.events[4]);break;
        case 3:bad.physical[2].firstEvent++;break;
        case 4:bad.legacyDraws[4].physicalSerial=1;break;
        case 5:bad.nodes[1].physicalDraws--;break;
        }
        check(!bad.valid(),"expandedemission admission retains exact slot/event/physical/node correspondence");
    }
}
}
int main() {
    try {emissiveDomain();emissiveGeneration();std::cout<<"PASS material legacy emissive source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material legacy emissive source capture: "<<error.what()<<'\n';return 1;}
}
