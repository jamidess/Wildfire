// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_mesh_source_capture.h"
#include "../firedodo_impostor_mesh_source_stream.h"
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* message) { ++checks;if(!value) throw std::runtime_error(message); }
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
struct Fixture
{
    std::array<std::array<float,4>,12> positions{},weights{};
    std::array<std::array<float,3>,12> normals{};
    std::array<std::array<float,2>,12> uvs{};
    std::array<std::array<std::uint8_t,4>,12> colors{};
    std::array<std::uint16_t,10> indices{{65535,1,2,3,4,5,6,7,8,9}};
    std::vector<ImpostorMeshSourceFaceRange> ranges{{0,1,3,1,3},{1,4,6,4,3},{0,7,9,7,3}};
    std::vector<SimpleTextureBatch> groups;
    std::vector<std::uint16_t> nodes;
    std::vector<ImpostorMeshSourceRunSpan> spans;
    std::array<SkyTextureSnapshot,2> images;
    std::vector<GrassDrawSource> sources;
    ImpostorDepthCamera camera;
    GrassDrawMatrices pose;
    AvatarDrawState state;
    Fixture()
    {
        for(std::size_t at=0;at<positions.size();++at) {
            positions[at]={{static_cast<float>(at)*.05f,.1f,-2,0}};
            normals[at]={{0,0,1}};uvs[at]={{.2f,.7f}};colors[at]={{17,93,211,129}};
            weights[at]={{109.5f,0,0,0}};selector(at,at>=4 && at<=6?1u:0u);
        }
        weights[10].fill(std::numeric_limits<float>::quiet_NaN());
        for(std::size_t at=0;at<images.size();++at) {
            images[at].resource=11+at;images[at].revision=1;images[at].filter=SkyTextureFilter::Point;
            images[at].mips.push_back({1,1,{static_cast<std::uint8_t>(31+at),79,157,255}});
        }
        camera.enabled=true;camera.frame=1;camera.extent={16,16};camera.view=identity;
        camera.projection={{1.3f,0,0,0,0,1.2f,0,0,0,0,-1.01f,-.101f,0,0,-1,0}};
        pose.modelView=identity;pose.modelViewProjection=camera.projection;
        pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=.37f;
    }
    void selector(std::size_t vertex,std::uint32_t value) { std::memcpy(positions[vertex].data()+3,&value,4); }
    ImpostorMeshSourceStreamInput input(bool rigged=true) const
    {
        ImpostorMeshSourceStreamInput value;
        value.positions={reinterpret_cast<const std::uint8_t*>(positions.data()),sizeof(positions),sizeof(positions[0])};
        value.normals={reinterpret_cast<const std::uint8_t*>(normals.data()),sizeof(normals),sizeof(normals[0])};
        value.uvs={reinterpret_cast<const std::uint8_t*>(uvs.data()),sizeof(uvs),sizeof(uvs[0])};
        value.colors={reinterpret_cast<const std::uint8_t*>(colors.data()),sizeof(colors),sizeof(colors[0])};
        value.weights={reinterpret_cast<const std::uint8_t*>(weights.data()),sizeof(weights),sizeof(weights[0])};
        value.indices=reinterpret_cast<const std::uint8_t*>(indices.data());value.indexBytes=sizeof(indices);
        value.first=1;value.last=10;value.offset=1;value.count=9;value.paletteSize=2;value.rigged=rigged;value.indexed=true;
        return value;
    }
    bool lower(bool rigged=true)
    {
        sources.clear();
        if(!captureImpostorMeshSourceStream(input(rigged),ranges,groups,nodes,spans)) return false;
        pose.skin.joints.clear();
        if(rigged) pose.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});
        for(std::size_t at=0;at<groups.size();++at) {
            const auto& group=groups[at];GrassDrawSource source;
            source.resource=Id(100)+nodes[at];source.revision=1;source.skinned=rigged;
            source.vertices=group.vertices.data();source.vertexCount=group.vertices.size();
            source.indices=group.indices.data();source.indexCount=group.indices.size();
            source.texture=&images[group.textureIndex];source.alphaCutoff=state.minimumAlpha;sources.push_back(source);
        }
        return true;
    }
    static std::vector<ImpostorMeshSourceNode> topology()
    {
        return {{501,1,ImpostorMeshSourceNode::noParent,0},{502,1,0,0},{503,1,ImpostorMeshSourceNode::noParent,0}};
    }
    bool append(ImpostorMeshSourceCapture& capture,Id serial=1,ImpostorMeshSourceFamily family=ImpostorMeshSourceFamily::Mask)
    {
        return capture.appendPhysical(serial,family,sources,nodes,spans,1,9,pose,state);
    }
};

void streamOwnership()
{
    Fixture fixture;
    check(fixture.lower() && fixture.groups.size()==3 && fixture.nodes==std::vector<std::uint16_t>{0,1,0},
        "one physical invocation retains interleaved ownership 0/1/0");
    for(std::size_t run=0;run<fixture.groups.size();++run) {
        check(fixture.spans[run].firstIndex==1+3*run && fixture.spans[run].indexCount==3,
            "every compacted run owns its exact absolute original index interval");
        check(fixture.groups[run].vertices.size()==3 && fixture.groups[run].indices==std::vector<std::uint32_t>{0,1,2} &&
            fixture.groups[run].vertices[0].weights[0]==109.5f &&
            fixture.groups[run].vertices[0].color==std::array<std::uint8_t,4>{{17,93,211,129}},
            "raw tail weights/colors and triangle order survive per-face compaction");
    }
    for(std::size_t vertex=4;vertex<=6;++vertex) fixture.selector(vertex,0);
    check(fixture.lower() && fixture.groups.size()==3 && fixture.groups[0].textureIndex==0 &&
        fixture.groups[1].textureIndex==0 && fixture.groups[2].textureIndex==0,
        "equal materials on adjacent different nodes retain explicit provenance boundaries");
    fixture=Fixture{};fixture.ranges={{0,1,6,1,6},{1,7,9,7,3}};
    check(fixture.lower() && fixture.nodes==std::vector<std::uint16_t>{0,0,1} &&
        fixture.groups[0].textureIndex==0 && fixture.groups[1].textureIndex==1 && fixture.groups[2].textureIndex==0,
        "indexed lowering preserves both material changes within a face and later node changes");
    const auto refuse=[&](const std::vector<ImpostorMeshSourceFaceRange>& bad,const char* message) {
        check(!captureImpostorMeshSourceStream(fixture.input(),bad,fixture.groups,fixture.nodes,fixture.spans) &&
            fixture.groups.empty() && fixture.nodes.empty() && fixture.spans.empty(),message);
    };
    auto bad=fixture.ranges;bad[1].offset=6;refuse(bad,"overlapping source face tape refuses atomically");
    bad=fixture.ranges;bad[1].offset=8;refuse(bad,"gapped source face tape refuses atomically");
    bad=fixture.ranges;std::swap(bad[0],bad[1]);refuse(bad,"reordered physical source faces refuse");
    bad=fixture.ranges;bad.pop_back();refuse(bad,"a supported prefix cannot stand in for the full physical draw");
    bad=fixture.ranges;bad[1].node=128;refuse(bad,"out-of-budget owner node refuses");
    bad=fixture.ranges;bad[1].last=12;refuse(bad,"face bounds outside the physical vertex range refuse");
    bad=fixture.ranges;bad[1].count=2;refuse(bad,"nontriangle face tape refuses");
    bad=fixture.ranges;bad[1].first=8;refuse(bad,"index referencing another face's vertex interval refuses");
    fixture.selector(2,1);refuse(fixture.ranges,"mixed selector triangle cannot manufacture material ownership");
}

ImpostorMeshSourcePacket packetFrom(Fixture& fixture,bool rigged=true)
{
    check(fixture.lower(rigged),"portable fixture lowers certified physical faces");
    ImpostorMeshSourceCapture capture;
    check(capture.begin({1,2,3,4},fixture.camera,Fixture::topology()),"independent source capture begins");
    check(fixture.append(capture),"one physical event may own multiple target-avatar nodes");
    ImpostorMeshSourcePacket packet;
    check(capture.finish(packet) && packet.valid(),"complete physical provenance publishes an owned packet");
    return packet;
}

void collectorOwnership()
{
    Fixture fixture;auto packet=packetFrom(fixture);
    check(packet.physical.size()==1 && packet.physical[0].serial==1 && packet.physical[0].firstIndex==1 &&
        packet.physical[0].indexCount==9 && packet.physical[0].firstRun==0 && packet.physical[0].runCount==3 &&
        packet.physical[0].nodeCount==2 && packet.census.physicalDraws==1 && packet.census.nativeRuns==3 &&
        packet.census.crossNodePhysicalDraws==1 && packet.census.physicalNodeMemberships==2,
        "physical invocation count stays one while its unique node memberships count two");
    check(packet.nodes[0].physicalDraws==1 && packet.nodes[1].physicalDraws==1 && packet.nodes[2].physicalDraws==0 &&
        packet.geometry.textures().size()==2,"a repeated node/material is counted once per physical event");
    fixture.groups[0].vertices[0].position[0]=91;fixture.images[0].mips[0].bytes[0]=0;fixture.pose.skin.joints[109][3]=88;
    fixture.nodes[0]=2;fixture.spans[0].firstIndex=99;
    check(packet.geometry.vertices()[0].position[0]!=91 && packet.geometry.textures()[0].mips[0].bytes[0]==31 &&
        packet.view.matrices[0].skin.joints[109][3]==0 && packet.draws[0].node==0 && packet.runSpans[0].firstIndex==1,
        "caller geometry, material, effective pose and owner tape cannot mutate the frozen packet");
    const auto reject=[&](const std::function<void(ImpostorMeshSourcePacket&)>& change,const char* message) {
        auto bad=packet;change(bad);check(!bad.valid(),message);
    };
    reject([](auto& p){++p.census.physicalDraws;},"native runs cannot be inflated into physical source events");
    reject([](auto& p){++p.census.physicalNodeMemberships;},"forged membership census refuses");
    reject([](auto& p){p.census.crossNodePhysicalDraws=0;},"hidden cross-node physical event refuses");
    reject([](auto& p){p.physical[0].nodeCount=3;},"physical member node count must match unique run owners");
    reject([](auto& p){p.nodes[0].physicalDraws=2;},"repeated node runs cannot inflate a node's physical count");
    reject([](auto& p){++p.runSpans[1].firstIndex;},"gap in original index provenance refuses");
    reject([](auto& p){--p.runSpans[1].firstIndex;},"overlap in original index provenance refuses");
    reject([](auto& p){p.runSpans[1].indexCount=6;},"native run size must match its original physical interval");
    reject([](auto& p){p.runSpans.pop_back();},"truncated source provenance cannot publish");
    reject([](auto& p){p.physical[0].firstIndex=UINT32_MAX;},"physical original-index overflow refuses");
    reject([](auto& p){p.physical.clear();p.runSpans.clear();p.census.crossNodePhysicalDraws=0;p.census.physicalNodeMemberships=0;},
        "removing provenance does not broaden the original one-node contract");
    reject([](auto& p){p.draws[1].state.minimumAlpha=.5f;},"all node runs share the same physically observed state");
    reject([](auto& p){p.view.matrices[1].skin.joints[109][3]=.5f;},"node change does not authorize different effective skin state");
    Fixture second;check(second.lower(),"fresh duplicate physical fixture lowers");ImpostorMeshSourceCapture capture;
    check(capture.begin({1,2,3,4},second.camera,Fixture::topology()) && second.append(capture,1) && second.append(capture,2),
        "the same nodes may occur in two distinct physical invocations");
    check(capture.finish(packet) && packet.census.physicalDraws==2 && packet.census.physicalNodeMemberships==4 &&
        packet.nodes[0].physicalDraws==2 && packet.nodes[1].physicalDraws==2 && packet.physical[1].firstRun==3,
        "per-node membership counts stay independent of texture runs and original VBO offset reuse");
    Fixture staticFixture;packet=packetFrom(staticFixture,false);
    check(packet.census.staticRuns==3 && packet.census.riggedRuns==0,
        "the same certified multi-node physical tape supports ordinary static geometry");
}

void collectorRefusals()
{
    Fixture fixture;check(fixture.lower(),"negative fixture lowers once");
    const auto reject=[&](const std::function<void(std::vector<std::uint16_t>&,std::vector<ImpostorMeshSourceRunSpan>&,
        std::vector<GrassDrawSource>&,std::uint32_t&,std::uint32_t&)>& change,const char* message) {
        auto nodes=fixture.nodes;auto spans=fixture.spans;auto sources=fixture.sources;
        std::uint32_t first=1,count=9;change(nodes,spans,sources,first,count);
        ImpostorMeshSourceCapture capture;ImpostorMeshSourcePacket packet;
        check(capture.begin({1,2,3,4},fixture.camera,Fixture::topology()),"negative capture begins independently");
        check(!capture.appendPhysical(1,ImpostorMeshSourceFamily::Mask,sources,nodes,spans,first,count,fixture.pose,fixture.state) &&
            !capture.finish(packet) && packet.neutral(),message);
    };
    reject([](auto& n,auto&,auto&,auto&,auto&){n.pop_back();},"missing run owner rejects the entire source");
    reject([](auto&,auto& s,auto&,auto&,auto&){s.pop_back();},"missing original run span rejects the entire source");
    reject([](auto& n,auto&,auto&,auto&,auto&){n[1]=3;},"node absent from frozen topology refuses");
    reject([](auto&,auto& s,auto&,auto&,auto&){++s[1].firstIndex;},"collector rejects original source index gaps");
    reject([](auto&,auto& s,auto&,auto&,auto&){--s[1].firstIndex;},"collector rejects original source index overlap");
    reject([](auto&,auto&,auto&,auto&,auto& c){c=12;},"unrepresented physical suffix rejects");
    reject([](auto&,auto&,auto&,auto& f,auto&){f=UINT32_MAX;},"collector rejects physical interval overflow before copying");
    reject([](auto&,auto&,auto& r,auto&,auto&){r[1].skinned=false;},"one physical event cannot mix static and effective objectSkin");
    reject([](auto&,auto&,auto& r,auto&,auto&){r[1].textureMatrix[3]=.2f;},"one physical event cannot invent a different animated texture matrix");
    ImpostorMeshSourceCapture capture;ImpostorMeshSourcePacket packet;
    check(capture.begin({1,2,3,4},fixture.camera,Fixture::topology()) && !fixture.append(capture,2) &&
        !capture.finish(packet) && packet.neutral(),"missing first physical invocation cannot publish its later suffix");
    check(capture.begin({1,2,3,4},fixture.camera,Fixture::topology()),"native run bound fixture begins");
    auto excessive=fixture.sources;excessive.resize(65,excessive.front());
    std::vector<std::uint16_t> owners(65,0);std::vector<ImpostorMeshSourceRunSpan> spans;
    for(std::uint32_t at=0;at<65;++at) spans.push_back({at*3,3});
    check(!capture.appendPhysical(1,ImpostorMeshSourceFamily::Mask,excessive,owners,spans,0,195,fixture.pose,fixture.state) &&
        capture.vertexCount()==0 && !capture.finish(packet),"multi-node support retains the existing 64-run bound before ownership copies");
    check(capture.begin({1,2,3,4},fixture.camera,Fixture::topology()) &&
        capture.appendPhysical(1,1,ImpostorMeshSourceFamily::Mask,fixture.sources,fixture.pose,fixture.state) &&
        capture.finish(packet) && packet.valid() && packet.physical.size()==1 && packet.physical[0].firstIndex==0 &&
        packet.physical[0].nodeCount==1 && packet.census.crossNodePhysicalDraws==0 &&
        packet.census.physicalNodeMemberships==1 && packet.nodes[1].physicalDraws==1,
        "old single-node append signature remains compatible and emits its complete synthetic index tape");
}
}
int main()
{
    try {streamOwnership();collectorOwnership();collectorRefusals();std::cout<<"PASS "<<checks<<" cross-node mesh capture checks\n";return 0;}
    catch(const std::exception& error) {std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n";return 1;}
}
