// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define main firedodoFullbrightCompanionCaptureMain
#include "firedodo_impostor_material_fullbright_post_source_capture_test.cpp"
#undef main
#include "../firedodo_impostor_material_alpha_post_source_stream.h"
namespace {
ImpostorAlphaPostDrawSource alphaSource(const Fixture& data,unsigned phase,unsigned sweep,bool bright,bool skip) {
    ImpostorAlphaPostDrawSource v;v.geometry=data.source(phase==0?3u:2u);v.geometry.state.alphaMask=true;
    v.geometry.state.blendEnabled=true;v.geometry.state.colorWriteMask=15;v.geometry.state.minimumAlpha=.1f;
    v.geometry.state.depthWrite=phase==0 || sweep==1 || skip;v.parameters.mode=bright?ImpostorAlphaPostMode::Fullbright:ImpostorAlphaPostMode::Ordinary;
    if(!bright){v.parameters.waterPlane={{0,0,1,5}};v.parameters.waterSign=-1;v.parameters.classicMode=1;}return v;
}
ImpostorMaterialSourcePacket alphaPacket(Id sourceEpoch=epoch,bool skip=false) {
    Fixture data;ImpostorMaterialSourceCapture owner;check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"pure sorted alpha source begins without deferred or fullbright-post permissions");
    for(unsigned sweep=0;sweep<2;++sweep) {
        check(owner.witnessAlphaSkipScreenCopy(sweep,skip),"actual per-sweep depth policy is witnessed independently of draw presence");
        Id serial=0;
        for(unsigned phase=0;phase<2;++phase) {
            for(unsigned call=0;call<3;++call) {
                auto a=alphaSource(data,phase,sweep,call==1,skip),b=a;b.geometry.resource++;
                check(owner.appendAlphaPhysical(sweep,++serial,{a,b},{0,1},{{13,3},{16,3}},13,6,data.pose(phase==0?3u:2u)),
                    "mixed ordinary/fullbright calls retain actual rigged-before-static and cross-node physical order");
            }
            check(owner.witnessAlphaPhase(sweep,phase),"both actual alpha phases are explicitly observed in each traversal");
        }
    }
    data.vertices[0].position[0]=99;data.image.mips[0].bytes[0]=0;
    ImpostorMaterialSourcePacket result;check(owner.finish(result)&&result.valid(),"all ordered alpha source data freeze atomically without GL atlas imports");
    check(result.census.physicalDraws==0 && result.census.nativeRuns==0 && result.allPhysicalDraws()==12 && result.allRunCount()==24,
        "deferred counters stay neutral while alpha participates in aggregate limits");
    for(unsigned sweep=0;sweep<2;++sweep) {
        const auto& post=result.alphaPost[sweep];check(post.skipScreenCopy==skip && result.census.alphaPhysicalDraws[sweep]==6 &&
            result.census.alphaNativeRuns[sweep]==12 && result.census.alphaCrossNodePhysicalDraws[sweep]==6 &&
            result.census.alphaPhysicalNodeMemberships[sweep]==12,"exact alpha bank policy and physical membership census are retained");
        check(result.census.alphaPhaseRuns[sweep][0]==6 && result.census.alphaPhaseRuns[sweep][1]==6,"rigged and static alpha counts remain distinct");
        check(post.snapshot.vertices()[0].position[0]!=99 && post.snapshot.textures()[0].mips[0].bytes[0]==201,"source arrays and authored pixels are independently owned");
        check(post.draws[0].parameters.mode==ImpostorAlphaPostMode::Ordinary && post.draws[2].parameters.mode==ImpostorAlphaPostMode::Fullbright &&
            post.draws[4].parameters.mode==ImpostorAlphaPostMode::Ordinary,"adjacent families cannot be regrouped or sorted after observation");
    }
    check(result.nodes[0].physicalDraws==12 && result.nodes[1].physicalDraws==12,"each alpha physical call contributes once to both actual nodes");return result;
}
void alphaStream() {
    Fixture data;std::array<std::uint16_t,3> elements{{2,0,1}};ImpostorMeshSourceStreamInput input;
    input.first=0;input.last=2;input.count=3;input.rigged=true;input.indices=reinterpret_cast<const std::uint8_t*>(elements.data());input.indexBytes=sizeof(elements);
    const auto field=[&](const void* value){const auto offset=static_cast<const std::uint8_t*>(value)-reinterpret_cast<const std::uint8_t*>(data.vertices.data());
        return ImpostorMeshSourceStreamField{static_cast<const std::uint8_t*>(value),sizeof(data.vertices)-std::size_t(offset),sizeof(FullbrightVertex)};};
    input.positions=field(data.vertices[0].position.data());input.uvs=field(data.vertices[0].uv.data());input.colors=field(data.vertices[0].color.data());input.weights=field(data.vertices[0].weights.data());
    std::vector<ImpostorMaterialAlphaStreamRun> runs;check(captureImpostorMaterialAlphaStream(input,{{1,0,2,0,3}},runs)&&runs.size()==1,
        "FOR_IMPOSTOR needs no invented normals, tangents or lighting streams");
    check(runs[0].vertices[0].position==data.vertices[2].position && runs[0].vertices[0].color==data.vertices[2].color &&
        runs[0].vertices[0].weights==data.vertices[2].weights,"raw source ordering, byte tint and all110 palette indices remain exact");
    check(impostorAlphaPostGroupEligible(true,false,false,0,10,5) && impostorAlphaPostGroupEligible(true,false,true,0,10,5),"straddling groups are eligible on either camera side");
    check(!impostorAlphaPostGroupEligible(false,false,false,0,10,5) && !impostorAlphaPostGroupEligible(true,true,false,0,10,5) &&
        !impostorAlphaPostGroupEligible(true,false,false,0,4,5) && !impostorAlphaPostGroupEligible(true,false,true,6,10,5),"source-skipped/dead/nonrendered groups cannot be inferred as captured");
}
void alphaGeneration() {
    using Pass=ImpostorGenerationCapturePass;ImpostorGenerationCaptureFlags flags;flags.materialProfile=flags.materialAlpha=true;flags.attachmentDraws=2;
    check(flags.valid(),"pure ordinary/fullbright alpha is its own owned Material profile");
    ImpostorGenerationCapture owner(epoch);const auto depth=camera();check(owner.arm(frame,backend)&&owner.begin(ticket,cookie,stamp,extent,flags,&depth),"alpha generation begins with exact source ticket");
    auto source=alphaPacket(owner.sourceEpoch());
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(owner.beginPass(pass)&&owner.endPass(0),"all deferred avatar phases remain explicitly observed");
    for(unsigned sweep=0;sweep<2;++sweep) {
        check(owner.beginPass(sweep?Pass::Post1:Pass::Post0,nullptr,true)&&owner.endPass(0),"genuinely empty avatar post precedes this sweep's alpha attachments");
        for(unsigned phase=0;phase<2;++phase) {
            check(owner.beginPass(Pass::AlphaPost,nullptr,false,sweep*2+phase),"alpha source phases follow live rigged-before-static order");
            for(unsigned call=0;call<3;++call)check(owner.reserveReadback(4,65536) &&
                owner.materialAlphaPhysicalDraw(cookie,owner.nextPhysicalSerial(),6,6,4,65536,2,2),"one actual physical invocation consumes exact readback/run/node credits");
            check(owner.endPass(3),"alpha physical census closes exactly");
        }
    }
    ImpostorGenerationCensus census;census.complete=true;check(owner.finish(ticket,cookie,census,nullptr,&source),"both post traversals publish a complete alpha source");
    ImpostorGenerationSource output;check(owner.take(output)&&output.valid()&&output.materialSource.alphaPost[1].snapshot.ready(),"published generation owns both alpha banks");
    for(unsigned mutation=0;mutation<8;++mutation) {
        auto bad=source;switch(mutation){case 0:bad.alphaPost[1].witnessedPhases[1]=false;break;case 1:++bad.alphaPost[0].draws[0].firstIndex;break;
            case 2:++bad.census.alphaPhaseRuns[1][0];break;case 3:++bad.nodes[1].physicalDraws;break;case 4:++bad.alphaPost[0].physical[0].nodeCount;break;
            case 5:bad.alphaPost[1]={};break;case 6:bad.alphaPost[0].skipScreenCopy=true;break;
            case 7:bad.alphaPost[0].draws[0].parameters.mode=ImpostorAlphaPostMode::Fullbright;break;}
        check(!bad.valid(),"missing repeat/witness/span/family/policy/census evidence atomically rejects the source");
    }
    ImpostorGenerationCapture skipped;check(skipped.arm(frame,backend)&&skipped.begin(ticket,cookie,stamp,extent,flags,&depth),"negative order fixture starts");
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(skipped.beginPass(pass)&&skipped.endPass(0),"negative fixture observes deferred prefix");
    check(!skipped.beginPass(Pass::AlphaPost,nullptr,false,0),"alpha cannot move ahead of the avatar post boundary");
    flags.materialAlpha=false;flags.materialFullbright=true;ImpostorGenerationCapture mismatch;
    check(mismatch.arm(frame,backend)&&mismatch.begin(ticket,cookie,stamp,extent,flags,&depth),"separate declared fullbright profile can be tested against forged alpha payload");
    auto wrong=alphaPacket(mismatch.sourceEpoch());
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(mismatch.beginPass(pass)&&mismatch.endPass(0),"declared unrelated avatar prefix is observed");
    for(unsigned sweep=0;sweep<2;++sweep) {
        for(unsigned phase=0;phase<4;++phase)check(mismatch.beginPass(Pass::FullbrightPost,nullptr,false,sweep*4+phase)&&mismatch.endPass(0),
            "declared unrelated fullbright phases are explicitly observed without forged draws");
        check(mismatch.beginPass(sweep?Pass::Post1:Pass::Post0,nullptr,true)&&mismatch.endPass(0),"declared unrelated avatar posts are empty");
    }
    check(!mismatch.finish(ticket,cookie,census,nullptr,&wrong),"direct payload cannot bypass the declared source-family policy");
}
}
#ifndef FIREDODO_IMPOSTOR_ALPHA_POST_CAPTURE_COMPANION
int main(){try{alphaPacket();alphaPacket(epoch,true);alphaStream();alphaGeneration();std::cout<<"PASS alpha post source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL alpha post source capture: "<<error.what()<<'\n';return 1;}}
#endif
