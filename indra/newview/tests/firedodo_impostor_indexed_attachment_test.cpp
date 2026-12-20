// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace firedodo_native;
unsigned checks=0;
void check(bool condition,const char* message) { ++checks; if(!condition) throw std::runtime_error(message); }
constexpr Id frame=1401,backend=2803,cookie=9101,rootCookie=9102;
constexpr Extent extent{16,16};
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
SkyTextureSnapshot image(Id serial,std::uint8_t red) {
    SkyTextureSnapshot result; result.resource=serial; result.revision=17;
    result.filter=SkyTextureFilter::Point; result.u=SkyTextureWrap::Mirror; result.v=SkyTextureWrap::Repeat;
    result.mips.push_back({1,1,{red,70,130,255}}); return result;
}
struct Fixture {
    std::array<GrassVertex,12> vertices{};
    std::array<std::uint32_t,12> indices{{0,1,2,3,4,5,6,7,8,9,10,11}};
    std::array<std::uint32_t,12> selectors{{0,0,0,1,1,1,1,1,1,0,0,0}};
    std::array<ImpostorIndexedAttachmentFace,3> faces{{{0,3,0,3,0},{3,6,3,6,1},{9,3,9,3,0}}};
    std::array<SkyTextureSnapshot,2> palette{{image(18001,220),image(18002,30)}};
    GrassDrawMatrices pose;
    AvatarDrawState state;
    bool masked=false;
    explicit Fixture(bool mask=false):masked(mask) {
        for(unsigned at=0;at<vertices.size();++at) {
            vertices[at].position={{at%3==1?.7f:-.7f,at%3==2?.7f:-.7f,.4f}};
            vertices[at].normal={{0,0,1}}; vertices[at].uv={{at%3==1?1.f:0.f,at%3==2?1.f:0.f}};
            vertices[at].color={{255,255,255,255}};
        }
        vertices[0].uv[0]=-0.f; vertices[0].weights[0]=-0.f;
        pose.modelView=pose.modelViewProjection=identity; pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=masked?.5f:0.f;
    }
    ImpostorIndexedAttachmentBatchInput input() const {
        ImpostorIndexedAttachmentBatchInput result; result.resource=19001; result.revision=31;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size();
        result.selectors=selectors.data(); result.faces=faces.data(); result.faceCount=faces.size();
        result.palette={{&palette[0],&palette[1]}}; result.alphaMask=masked; result.alphaCutoff=state.minimumAlpha;
        return result;
    }
};
void begin(ImpostorGenerationCapture& collector,bool masked,const ImpostorGenerationCaptureLimits& limits={}) {
    ImpostorGenerationCaptureFlags flags; flags.attachmentDraws=1; flags.approvedSimpleAttachmentCookies[0]=rootCookie;
    flags.approvedSimpleAttachmentMeshRoots[0]=true; flags.approvedSimpleAttachmentAlphaMaskRoots[0]=masked;
    check(collector.arm(frame,backend,limits)&&collector.begin({190,191,192,backend},cookie,{1,2,3},extent,flags),
        "new transaction starts from the real bounded physical root flags and fresh collector lineage");
    check(collector.beginPass(masked?ImpostorGenerationCapturePass::DeferredAlphaMask:ImpostorGenerationCapturePass::DeferredSimple),
        "the actual homogeneous SIMPLE or MASK source phase opens once");
}
bool finish(ImpostorGenerationCapture& collector,bool masked,std::size_t physicalCensus=1) {
    check(collector.endPass(1),"three native runs end as exactly one actual physical GL draw");
    check(collector.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&collector.endPass(0),"empty rigid phase is explicitly observed");
    check(collector.beginPass(ImpostorGenerationCapturePass::DeferredBody),"body follows the complete attachment prefix");
    std::array<AvatarVertex,3> vertices{};
    for(unsigned at=0;at<3;++at) {
        vertices[at].position={{at==1?.6f:-.6f,at==2?.6f:-.6f,.8f}}; vertices[at].normal={{0,0,1}};
    }
    auto texture=image(18003,100); AvatarDrawState state; state.scope=AvatarDrawScope::ImpostorGeneration;
    AvatarDrawMatrices pose; pose.body=true; pose.modelViewProjection=identity;
    for(unsigned joint=0;joint<15;++joint) {
        pose.palette[joint]={{1,0,0,0}}; pose.palette[joint+15]={{0,1,0,0}}; pose.palette[joint+30]={{0,0,1,0}};
    }
    const std::array<std::uint32_t,3> indices{{0,1,2}};
    AvatarDrawSource source; source.resource=19002; source.revision=32; source.vertices=vertices.data(); source.vertexCount=3;
    source.indices=indices.data(); source.indexCount=3; source.texture=&texture; source.state=state; source.body=true;
    check(collector.deferredDraw(cookie,2,source,pose)&&collector.endPass(1),"next real source draw consumes serial2 rather than native run4");
    check(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&collector.endPass(0),"noop phase remains mandatory");
    for(auto pass:{ImpostorGenerationCapturePass::Post0,ImpostorGenerationCapturePass::Post1})
        check(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),"both empty post phases are positively witnessed");
    ImpostorGenerationCensus census; census.complete=true; census.opaqueBodyDraws=1;
    census.simpleAttachmentDraws=physicalCensus; census.alphaMaskAttachmentDraws=masked?physicalCensus:0;
    return collector.finish({190,191,192,backend},cookie,census);
}
ImpostorGenerationSource complete(bool masked) {
    Fixture fixture(masked); ImpostorGenerationCapture collector; begin(collector,masked);
    check(collector.indexedAttachmentDraw(cookie,1,rootCookie,fixture.input(),fixture.pose,fixture.state),
        "one complete indexed batch is atomically lowered through the actual collector");
    check(collector.stats().physicalDraws==1&&collector.stats().simpleAttachmentDraws==1&&collector.nextPhysicalSerial()==2,
        "physical serial and capture stats remain one despite the A/B/A native union");
    fixture.vertices[0].position[0]=99; fixture.indices[0]=11; fixture.selectors[0]=1;
    fixture.palette[0].mips[0].bytes[0]=0; fixture.faces[0].textureSlot=1;
    check(finish(collector,masked),"full source completeness accepts physical1 and independent native3");
    ImpostorGenerationSource result;
    check(collector.take(result)&&result.valid()&&!collector.take(result),"the full immutable source is available once");
    // take() deliberately clears a failed output, so obtain another independent
    // complete source for the caller after testing that behavior above.
    ImpostorGenerationCapture second; Fixture original(masked); begin(second,masked);
    check(second.indexedAttachmentDraw(cookie,1,rootCookie,original.input(),original.pose,original.state)&&finish(second,masked)&&second.take(result),
        "a fresh collector owns an independent repeat source rather than reusing spent content");
    return result;
}
void cpu() {
    for(bool masked:{false,true}) {
        Fixture fixture(masked); ImpostorIndexedAttachmentBatch batch;
        check(batch.capture(fixture.input(),fixture.pose,fixture.state)&&batch.valid()&&batch.runs().size()==3&&
            batch.runs()[0].firstIndex==0&&batch.runs()[0].indexCount==3&&batch.runs()[0].textureSlot==0&&
            batch.runs()[1].firstIndex==3&&batch.runs()[1].indexCount==6&&batch.runs()[1].textureSlot==1&&
            batch.runs()[2].firstIndex==9&&batch.runs()[2].indexCount==3&&batch.runs()[2].textureSlot==0,
            "the retained original four triangles rederive exact A/B/A order and primitive bases1,2,4");
        std::vector<SimpleTextureBatch> runs; std::vector<GrassDrawSource> draws;
        check(batch.nativeSources(runs,draws)&&draws.size()==3&&draws[0].texture==draws[2].texture&&draws[0].texture!=draws[1].texture,
            "later A run reuses only the exact retained A palette identity while B remains distinct");
        GrassSnapshot geometry; GrassFrameView view; view.width=view.height=16; view.matrices.assign(3,fixture.pose);
        std::vector<AvatarDrawState> states(3,fixture.state);
        check(geometry.capture({frame,1,19001,31},draws.data(),draws.size())==GrassCheck::Ready&&batch.matches(geometry,view,states),
            "actual GrassSnapshot compaction correspondence is checked against all original vertices indices textures states and matrices");
        std::swap(draws[0],draws[1]); GrassSnapshot wrongOrder;
        check(wrongOrder.capture({frame,1,19001,31},draws.data(),draws.size())==GrassCheck::Ready&&!batch.matches(wrongOrder,view,states),
            "same native counts with reordered coplanar texture runs cannot certify the original physical triangle order");
        states[2].minimumAlpha=std::nextafter(states[2].minimumAlpha,1.f);
        check(!batch.matches(geometry,view,states),"one-ULP per-run state substitutions fail exact source correspondence");
        states.assign(3,fixture.state); view.matrices[1].modelView[1]=-0.f;
        check(!batch.matches(geometry,view,states),"signed-zero matrix substitutions fail exact correspondence");
        auto source=complete(masked);
        check(source.valid()&&source.indexedAttachment.enabled()&&source.indexedAttachment.valid()&&
            source.census.simpleAttachmentDraws==1&&source.census.simpleAttachmentMeshDraws==1&&
            source.simpleAttachmentNativeRunCount()==3&&source.alphaMaskAttachmentNativeRunCount()==(masked?3u:0u)&&
            source.census.alphaMaskAttachmentDraws==(masked?1u:0u)&&source.simpleAttachmentMeshDrawMask==7&&
            source.simpleAttachmentAlphaMaskDrawMask==(masked?7u:0u)&&source.indexedAttachment.vertices()[0].position[0]!=99&&
            source.indexedAttachment.palette()[0].mips[0].bytes[0]==220,
            "completed source retains physical census1, native mask/run census3, compacted geometry and private original images");
        const auto baseline=source;
        std::uint64_t originalBytes=0,bytes=0,withoutBytes=0;
        check(source.indexedAttachment.dynamicBytes(originalBytes)&&originalBytes>0&&impostorCacheSourceBytes(source,bytes),
            "cache counts the retained original tape and both palette images in addition to lowered copies");
        source.indexedAttachment={};
        check(!source.valid()&&impostorCacheSourceBytes(source,withoutBytes)&&bytes-withoutBytes==2*originalBytes,
            "removing original ownership invalidates physical1/native3 and removes exactly its twice-retained dynamic charge");
        source=baseline; source.census.simpleAttachmentDraws=3;
        check(!source.valid(),"native run count cannot replace the documented physical source census");
        source=baseline; source.census.simpleAttachmentMeshDraws=3;
        check(!source.valid(),"native mesh runs cannot masquerade as three physical mesh invocations");
        source=baseline; source.simpleAttachmentMeshDrawMask=1;
        check(!source.valid(),"all native runs retain the actual single mesh root provenance");
        source=baseline; source.simpleAttachmentAlphaMaskDrawMask=masked?3:1;
        check(!source.valid(),"native family bits cannot be truncated or inferred from physical count or cutoff");
        source=baseline; source.simpleAttachment=wrongOrder;
        check(!source.valid(),"source validation independently rejects reordered native geometry even with all census fields intact");
        for(unsigned mutation=0;mutation<18;++mutation) {
            Fixture changed(masked); auto input=changed.input();
            switch(mutation) {
            case 0: changed.selectors[1]=1; break;
            case 1: changed.selectors[0]=2; break;
            case 2: changed.faces[1].textureSlot=0; break;
            case 3: changed.faces[1].firstIndex=2; break;
            case 4: changed.faces[1].indexCount=3; break;
            case 5: changed.faces[1].firstVertex=4; break;
            case 6: changed.indices[3]=0; break;
            case 7: input.faceCount=2; break;
            case 8: changed.palette[1].resource=changed.palette[0].resource; break;
            case 9: input.palette[1]=nullptr; break;
            case 10: changed.vertices[0].position[0]=std::numeric_limits<float>::quiet_NaN(); break;
            case 11: changed.vertices[0].normal={{0,0,0}}; break;
            case 12: changed.pose.skin.joints.push_back({}); break;
            case 13: changed.state.minimumAlpha=std::nextafter(changed.state.minimumAlpha,1.f); break;
            case 14: input.alphaCutoff=-.1f; break;
            case 15: input.vertexCount=GrassSnapshot::maxVertices+1; break;
            case 16: changed.palette[0].mips[0].bytes.pop_back(); break;
            default: changed.state.colorWriteMasks[1]=0; break;
            }
            ImpostorIndexedAttachmentBatch refused;
            check(!refused.capture(input,changed.pose,changed.state)&&refused.neutral(),
                "invalid selector ownership original face coverage material identity attributes or state fail without partial batch publication");
            ImpostorGenerationCapture collector; begin(collector,masked);
            check(!collector.indexedAttachmentDraw(cookie,1,rootCookie,input,changed.pose,changed.state)&&
                collector.stats().failed&&collector.stats().physicalDraws==1&&collector.stats().simpleAttachmentDraws==0&&
                collector.nextPhysicalSerial()==2,
                "rejected indexed union spends one actual physical event but publishes no accepted native prefix");
        }
        ImpostorGenerationCapture wrongCensus; begin(wrongCensus,masked);
        check(wrongCensus.indexedAttachmentDraw(cookie,1,rootCookie,fixture.input(),fixture.pose,fixture.state)&&!finish(wrongCensus,masked,3),
            "full collector refuses native3 substituted into the independent external physical census");
        ImpostorGenerationCapture duplicate; begin(duplicate,masked);
        check(duplicate.indexedAttachmentDraw(cookie,1,rootCookie,fixture.input(),fixture.pose,fixture.state)&&
            !duplicate.indexedAttachmentDraw(cookie,2,rootCookie,fixture.input(),fixture.pose,fixture.state)&&
            duplicate.stats().failed&&duplicate.stats().simpleAttachmentDraws==1,
            "a second physical indexed invocation cannot append to this one-batch profile");
        std::uint64_t pixels=0,reservedBytes=0; std::size_t vertices=0,indices=0;
        check(ImpostorIndexedAttachmentBatch::reservation(fixture.input(),pixels,reservedBytes,vertices,indices)&&pixels==20&&vertices==24&&indices==24,
            "preallocation reservation covers original two images plus A/B/A run images and original plus compacted upper geometry");
        ImpostorGenerationCaptureLimits limits; limits.maxOwnedSourceBytes=reservedBytes-1;
        ImpostorGenerationCapture budget; begin(budget,masked,limits);
        check(!budget.indexedAttachmentDraw(cookie,1,rootCookie,fixture.input(),fixture.pose,fixture.state)&&
            budget.stats().simpleAttachmentDraws==0&&budget.stats().frameSourceBytes==0,
            "insufficient logical quota refuses before original or native ownership and before any charge");
    }
    check(ImpostorIndexedAttachmentBatch{}.neutral()&&!ImpostorIndexedAttachmentBatch{}.enabled(),
        "legacy sources start with neutral indexed metadata and retain their existing one-to-one contract");
}
}
int main() {
    try { cpu(); std::cout<<"PASS impostor indexed attachment CPU "<<checks<<" checks\n"; return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n"; return 1; }
}
