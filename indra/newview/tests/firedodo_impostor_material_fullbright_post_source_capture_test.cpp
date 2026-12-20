// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_impostor_material_source_capture.h"
#include "../firedodo_impostor_material_fullbright_post_source_stream.h"
#include <iostream>
#include <stdexcept>
namespace {
using namespace firedodo_native;
unsigned checks=0;void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
constexpr Id frame=900,backend=903,epoch=42;constexpr std::uintptr_t cookie=92;
constexpr Extent extent{16,16};constexpr ImpostorIdentity ticket{101,102,103,backend};constexpr ImpostorCacheStamp stamp{1,1,1};
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
ImpostorDepthCamera camera(){ImpostorDepthCamera v;v.enabled=true;v.frame=frame;v.extent=extent;
    v.projection={{1.3f,0,0,0,0,1.2f,0,0,0,0,-1.01f,-.101f,0,0,-1,0}};v.view=identity;return v;}
struct Fixture {
    std::array<FullbrightVertex,3> vertices{};std::array<std::uint32_t,3> indices{{0,1,2}};SkyTextureSnapshot image;
    Fixture(){image.resource=501;image.revision=1;image.mips.push_back({1,1,{201,77,23,211}});
        for(unsigned at=0;at<3;++at){vertices[at].position={{at==1?.2f:0.f,at==2?.2f:0.f,-2.f}};
            vertices[at].uv={{.11f,.21f}};vertices[at].color={{29,61,127,211}};vertices[at].weights={{109.5f,0,0,0}};}}
    FullbrightDrawSource source(unsigned phase) const {FullbrightDrawSource v;v.resource=701;v.revision=1;v.vertices=vertices.data();v.vertexCount=3;
        v.indices=indices.data();v.indexCount=3;v.texture=&image;v.skinned=phase%2!=0;v.state.alphaMask=phase>=2;
        v.state.blendEnabled=!v.state.alphaMask;v.state.minimumAlpha=v.state.alphaMask?.37f:0.f;return v;}
    GrassDrawMatrices pose(unsigned phase) const {GrassDrawMatrices v;v.modelView=identity;v.modelViewProjection=camera().projection;
        v.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};if(phase%2)v.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});return v;}
};
ImpostorMaterialSourcePacket packet(Id sourceEpoch=epoch) {
    Fixture data;ImpostorMaterialSourceCapture owner;check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"pure fullbright source begins without deferred bank permissions");
    for(unsigned sweep=0;sweep<2;++sweep)for(unsigned phase=0;phase<4;++phase) {
        auto a=data.source(phase),b=a;b.resource++;
        check(owner.appendFullbrightPhysical(sweep,phase+1,{a,b},{0,1},{{13,3},{16,3}},13,6,data.pose(phase)),"one physical post invocation retains both exact node intervals");
        check(owner.witnessFullbrightPhase(sweep,phase),"each actual static/rigged ordinary/MASK phase is witnessed in both sweeps");
    }
    data.vertices[0].position[0]=99;data.image.mips[0].bytes[0]=0;
    ImpostorMaterialSourcePacket result;check(owner.finish(result)&&result.valid(),"both owned post banks freeze atomically");
    check(result.census.physicalDraws==0 && result.census.nativeRuns==0 && result.allPhysicalDraws()==8 && result.allRunCount()==16,
        "deferred-only counters stay neutral while aggregate limits include both post traversals");
    check(result.nodes[0].physicalDraws==8 && result.nodes[1].physicalDraws==8,"post node membership is charged once per physical invocation");
    for(unsigned sweep=0;sweep<2;++sweep) {
        const auto& post=result.fullbrightPost[sweep];check(post.snapshot.vertices()[0].position[0]!=99 && post.snapshot.textures()[0].mips[0].bytes[0]==201,
            "raw geometry and authored image ownership survive caller mutation");
        check(result.census.fullbrightPhysicalDraws[sweep]==4 && result.census.fullbrightNativeRuns[sweep]==8 &&
            result.census.fullbrightCrossNodePhysicalDraws[sweep]==4 && result.census.fullbrightPhysicalNodeMemberships[sweep]==8,
            "per-sweep physical, native-run, cross-node and membership census stays exact");
        for(unsigned phase=0;phase<4;++phase)check(result.census.fullbrightPhaseRuns[sweep][phase]==2,"all four post families retain independent counts");
    }
    return result;
}
void stream() {
    struct Vertex {std::array<float,3> p;std::uint32_t selector;std::array<float,2> uv;std::array<std::uint8_t,4> color;std::array<float,4> weights;};
    std::array<Vertex,6> vertices{};for(unsigned at=0;at<6;++at){vertices[at].p={{float(at),1,-2}};vertices[at].uv={{.3f,.8f}};
        vertices[at].selector=at<3?999:0;vertices[at].color={{17,33,65,129}};vertices[at].weights={{109.5f,0,0,0}};}
    vertices[2].selector=0;vertices[5].selector=1;std::array<std::uint16_t,6> indices{{0,1,2,3,4,5}};
    ImpostorMeshSourceStreamInput input;input.first=0;input.last=5;input.count=6;input.indexed=true;input.rigged=true;input.paletteSize=2;
    input.indices=reinterpret_cast<const std::uint8_t*>(indices.data());input.indexBytes=sizeof(indices);
    const auto field=[&](const void* p){const auto offset=static_cast<const std::uint8_t*>(p)-reinterpret_cast<const std::uint8_t*>(vertices.data());
        return ImpostorMeshSourceStreamField{static_cast<const std::uint8_t*>(p),sizeof(vertices)-std::size_t(offset),sizeof(Vertex)};};
    input.positions=field(vertices[0].p.data());input.uvs=field(vertices[0].uv.data());input.colors=field(vertices[0].color.data());input.weights=field(vertices[0].weights.data());
    std::vector<ImpostorMaterialFullbrightStreamRun> runs;
    check(captureImpostorMaterialFullbrightStream(input,{{1,0,5,0,6}},runs)&&runs.size()==2,"last provoking selectors create contiguous physical material runs without any normals");
    check(runs[0].vertices[0].color==vertices[0].color && runs[1].vertices[0].weights==vertices[3].weights && runs[1].span.firstIndex==3,
        "raw COLOR4U, clamp-tail skin and original ordered spans remain exact");
    for(unsigned mutation=0;mutation<8;++mutation) {
        auto bad=input;auto ranges=std::vector<ImpostorMeshSourceFaceRange>{{1,0,5,0,6}};
        switch(mutation){case 0:bad.positions.bytes=4;break;case 1:bad.uvs={};break;case 2:bad.colors.stride=1;break;
            case 3:bad.weights={};break;case 4:bad.indexBytes=2;break;case 5:bad.paletteSize=1;break;case 6:ranges[0].offset=1;break;case 7:ranges[0].node=128;break;}
        check(!captureImpostorMaterialFullbrightStream(bad,ranges,runs)&&runs.empty(),"active-stream truncation, foreign selectors and incomplete ranges fail atomically");
    }
}
void generation() {
    using Pass=ImpostorGenerationCapturePass;ImpostorGenerationCaptureFlags flags;flags.materialProfile=flags.materialFullbright=true;flags.attachmentDraws=2;
    check(flags.valid(),"pure post Material profile does not require a fictitious deferred family");
    ImpostorGenerationCapture owner(epoch);const auto depth=camera();check(owner.arm(frame,backend)&&owner.begin(ticket,cookie,stamp,extent,flags,&depth),"fullbright generation begins under exact source ticket");
    auto source=packet(owner.sourceEpoch());for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(owner.beginPass(pass)&&owner.endPass(0),"classic deferred passes remain explicitly observed");
    for(unsigned sweep=0;sweep<2;++sweep) {
        for(unsigned phase=0;phase<4;++phase) {
            check(owner.beginPass(Pass::FullbrightPost,nullptr,false,sweep*4+phase),"post phase ordering includes ordinary static/rigged then MASK static/rigged");
            check(owner.reserveReadback(4,65536)&&owner.materialFullbrightPhysicalDraw(cookie,owner.nextPhysicalSerial(),6,6,4,65536,2,2),"read credits and per-run/node ownership are charged by the executed physical call");
            check(owner.endPass(1),"each post family closes with exact physical census");
        }
        check(owner.beginPass(sweep?Pass::Post1:Pass::Post0,nullptr,true)&&owner.endPass(0),"avatar post remains genuinely empty after each attachment sweep");
    }
    ImpostorGenerationCensus census;census.complete=true;check(owner.finish(ticket,cookie,census,nullptr,&source),"both post sweeps publish one complete owned generation");
    ImpostorGenerationSource result;check(owner.take(result)&&result.valid()&&result.materialSource.fullbrightPost[1].snapshot.ready(),"published source retains the repeated post bank");
    for(unsigned mutation=0;mutation<7;++mutation) {
        auto bad=source;switch(mutation){case 0:bad.fullbrightPost[1].witnessedPhases[3]=false;break;case 1:++bad.fullbrightPost[0].draws[0].firstIndex;break;
            case 2:++bad.census.fullbrightPhaseRuns[1][0];break;case 3:++bad.nodes[1].physicalDraws;break;case 4:++bad.fullbrightPost[0].physical[0].nodeCount;break;
            case 5:bad.fullbrightPost[1]={};break;case 6:bad.fullbrightPost[0].physical[0].serial=2;break;}
        check(!bad.valid(),"missing repeat/witness/role/span/census evidence cannot publish partial fullbright geometry");
    }
    ImpostorGenerationCapture skipped;check(skipped.arm(frame,backend)&&skipped.begin(ticket,cookie,stamp,extent,flags,&depth),"negative sequencing fixture begins");
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(skipped.beginPass(pass)&&skipped.endPass(0),"negative fixture witnesses deferred prefix");
    check(!skipped.beginPass(Pass::Post0,nullptr,true),"post attachment sweeps cannot be inferred from an empty avatar pass");
}
}
int main(){try{packet();stream();generation();std::cout<<"PASS fullbright post source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL fullbright post source capture: "<<error.what()<<'\n';return 1;}}
