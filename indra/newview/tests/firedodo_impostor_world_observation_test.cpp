// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_world_observation.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* reason)
{
    ++checks;
    if(!value) throw std::runtime_error(reason);
}
ImpostorWorldObservationKey key()
{
    ImpostorWorldObservationKey value;
    value.identity={11,12,13,14}; value.sourceFrame=100; value.avatarCookie=42;
    value.metadata.rootCount=value.metadata.meshRoots=1; value.metadata.rootFaces={{2,0}};
    value.metadata.geometry={1,110,198,1,110,198};
    value.width=value.height=512; value.preserveDepth=true;
    return value;
}
ImpostorWorldObservationMain mainFor(const ImpostorWorldObservationKey& source)
{
    ImpostorWorldObservationMain value; value.source=source;
    value.readyFrame=value.mainFrame=source.sourceFrame+1; value.targetDraws=1;
    value.naturalImpostor=value.attachmentsUnchanged=value.sourceLeaseRetired=value.consumerRetired=true;
    value.depthCamera=source.preserveDepth;
    return value;
}
template<class Change> void rejectsKey(Change change,const char* reason)
{
    const auto original=key(); auto changed=original; change(changed);
    check(!changed.valid(),reason);
    check(!sameImpostorWorldObservationKey(original,changed),"invalid source key cannot match valid source");
    check(!sameImpostorWorldObservationKey(changed,changed),"invalid keys cannot certify each other");
    check(!validImpostorWorldObservationMain(original,mainFor(changed)),"invalid observed source binding is rejected");
}
template<class Change> void changedValidKey(Change change,const char* reason)
{
    const auto original=key(); auto changed=original; change(changed);
    check(changed.valid(),"negative identity control remains individually valid");
    check(!sameImpostorWorldObservationKey(original,changed),reason);
    check(!validImpostorWorldObservationMain(original,mainFor(changed)),"foreign or stale valid source cannot authorize comparison");
}
void bindings()
{
    const auto source=key(); const auto main=mainFor(source);
    check(source.valid() && sameImpostorWorldObservationKey(source,source),"owned one-mesh depth key is valid");
    check(validImpostorWorldObservationMain(source,main),"exact source and authoritative retired natural main bind");
    check(!ImpostorWorldObservationKey{}.valid() &&
        !sameImpostorWorldObservationKey({},{}),"default invalid keys are not a comparison identity");
    for(auto dimension:{1u,511u,512u}) {
        auto bounded=source; bounded.width=bounded.height=dimension;
        check(bounded.valid() && validImpostorWorldObservationMain(bounded,mainFor(bounded)),
            "observation accepts exact supported extents including odd dimensions without a raster-policy inference");
    }
    const auto maximum=(std::numeric_limits<std::uint64_t>::max)();
    for(unsigned lane=0;lane<4;++lane) for(auto invalid:{std::uint64_t(0),maximum})
        rejectsKey([&](auto& value) {
            // Individual named members avoid relying on object layout.
            if(lane==0)value.identity.avatar=invalid;
            else if(lane==1)value.identity.resource=invalid;
            else if(lane==2)value.identity.generation=invalid;
            else value.identity.backend=invalid;
        },"every identity component rejects zero or reserved maximum");
    for(auto invalid:{std::uint64_t(0),maximum})
        rejectsKey([&](auto& value) { value.sourceFrame=invalid; },"source frame must be a valid monotonic identity");
    rejectsKey([](auto& value){value.avatarCookie=0;},"missing avatar lifetime cookie rejected");
    rejectsKey([](auto& value){value.avatarCookie=(std::numeric_limits<std::uintptr_t>::max)();},"reserved lifetime cookie rejected");
    rejectsKey([](auto& value){value.preserveDepth=false;},"planar source is outside this diagnostic");
    rejectsKey([](auto& value){value.planarWorldMask=true;},"old depth key cannot acquire planar admission flag");
    for(auto invalid:{0u,513u,(std::numeric_limits<std::uint32_t>::max)()}) {
        rejectsKey([&](auto& value){value.width=invalid;},"unsupported source width rejected");
        rejectsKey([&](auto& value){value.height=invalid;},"unsupported source height rejected");
    }
    rejectsKey([](auto& value){value.metadata.rootCount=0;},"no root cannot certify one-mesh scope");
    rejectsKey([](auto& value){value.metadata.rootCount=2;value.metadata.rootFaces[1]=1;},"a second attachment root is not admitted");
    rejectsKey([](auto& value){value.metadata.meshRoots=0;},"prim-only source is not admitted");
    rejectsKey([](auto& value){value.metadata.meshRoots=2;},"two mesh roots are not admitted");
    rejectsKey([](auto& value){value.metadata.rootFaces[0]=0;},"root face hole rejected");
    rejectsKey([](auto& value){value.metadata.rootFaces[0]=9;},"root face budget retained");
    rejectsKey([](auto& value){value.metadata.rootFaces[1]=1;},"unowned trailing root face rejected");
    rejectsKey([](auto& value){value.metadata.geometry.draws=0;},"missing owned mesh geometry rejected");
    rejectsKey([](auto& value){value.metadata.geometry.draws=9;},"original geometry draw bound retained");
    rejectsKey([](auto& value){value.metadata.geometry.vertices=2;},"insufficient source vertices rejected");
    rejectsKey([](auto& value){value.metadata.geometry.indices=197;},"non-triangular source indices rejected");
    rejectsKey([](auto& value){value.metadata.geometry.meshDraws=0;},"missing declared mesh draws rejected");
    rejectsKey([](auto& value){value.metadata.geometry.meshVertices=111;},"mesh vertices beyond source rejected");
    rejectsKey([](auto& value){value.metadata.geometry.meshIndices=201;},"mesh indices beyond source rejected");
    for(unsigned lane=0;lane<4;++lane)
        changedValidKey([&](auto& value) {
            if(lane==0)++value.identity.avatar;
            else if(lane==1)++value.identity.resource;
            else if(lane==2)++value.identity.generation;
            else ++value.identity.backend;
        },"all foreign or stale source identity components remain exact");
    changedValidKey([](auto& value){++value.sourceFrame;},"different source frame cannot match");
    changedValidKey([](auto& value){++value.avatarCookie;},"different avatar incarnation cannot match");
    changedValidKey([](auto& value){--value.width;},"different valid width cannot match");
    changedValidKey([](auto& value){--value.height;},"different valid height cannot match");
    changedValidKey([](auto& value){value.metadata.rootFaces[0]=1;},"root face census cannot change");
    changedValidKey([](auto& value){value.metadata.geometry.indices=value.metadata.geometry.meshIndices=201;},"source index census cannot change");
    for(auto invalid:{std::uint64_t(0),source.sourceFrame-1,source.sourceFrame,maximum}) {
        auto changed=main; changed.readyFrame=changed.mainFrame=invalid;
        check(!validImpostorWorldObservationMain(source,changed),"ready/main must be one valid frame strictly after source");
    }
    for(auto invalid:{std::uint64_t(0),main.mainFrame-1,main.mainFrame+1,maximum}) {
        auto changed=main; changed.mainFrame=invalid;
        check(!validImpostorWorldObservationMain(source,changed),"main must be exactly the admitted ready frame");
    }
    for(auto invalid:{std::size_t(0),std::size_t(2),(std::numeric_limits<std::size_t>::max)()}) {
        auto changed=main; changed.targetDraws=invalid;
        check(!validImpostorWorldObservationMain(source,changed),"exactly one matching target draw is required");
    }
    for(unsigned flag=0;flag<5;++flag) {
        auto changed=main;
        if(flag==0)changed.naturalImpostor=false;
        else if(flag==1)changed.attachmentsUnchanged=false;
        else if(flag==2)changed.sourceLeaseRetired=false;
        else if(flag==3)changed.consumerRetired=false;
        else changed.depthCamera=false;
        check(!validImpostorWorldObservationMain(source,changed),"each natural/source/depth/retirement witness is independently mandatory");
    }
}
struct Pixels
{
    struct Extent {std::uint32_t width=1,height=1;} extent;
    std::array<std::vector<float>,3> colors;
    std::vector<float> depth;
};
Pixels pixels()
{
    Pixels value; for(auto& plane:value.colors) plane.assign(4,0.f);
    value.colors[0][3]=1; value.depth.assign(1,0.f); return value;
}
void comparison()
{
    auto source=key(); source.width=source.height=1; const auto main=mainFor(source);
    const auto gl=pixels(); auto native=gl;
    const auto forward=[&](const Pixels& candidate) {
        const auto bound=compareImpostorWorldObservationSource(source,main,gl,candidate);
        const auto original=compareNativeRegressionSource(gl,candidate);
        check(bound.valid==original.valid && bound.passed==original.passed && bound.diagnostic==original.diagnostic &&
            bound.pixels==original.pixels && bound.coverageMismatches==original.coverageMismatches &&
            bound.colorMismatchPixels==original.colorMismatchPixels && bound.colorMaxError==original.colorMaxError &&
            bound.depthMismatchPixels==original.depthMismatchPixels && bound.depthMaxSteps==original.depthMaxSteps,
            "bound diagnostic forwards every existing comparison field exactly without a tolerance or filtering change");
        return bound;
    };
    const auto exact=forward(native);
    check(exact.valid&&exact.passed&&exact.pixels==1,"bound complete source pixels compare without renderer dependencies");
    auto bad=main; bad.consumerRetired=false;
    const auto refused=compareImpostorWorldObservationSource(source,bad,gl,native);
    check(!refused.valid&&!refused.passed&&refused.pixels==0&&
        refused.diagnostic=="world-depth-source-observation-binding-invalid","unretired image pair never reaches numeric comparison");
    auto larger=source; larger.width=2;
    const auto mismatch=compareImpostorWorldObservationSource(larger,mainFor(larger),gl,native);
    check(!mismatch.valid&&mismatch.diagnostic=="world-depth-source-observation-key-extent-mismatch",
        "matching pixel images cannot evade expected source extent binding");
    constexpr std::array<float,3> bounds{{.0041f,.0041f,.00006f}};
    for(unsigned plane=0;plane<3;++plane) {
        native=gl; native.colors[plane][0]=bounds[plane];
        const auto rejected=forward(native);
        check(rejected.valid&&!rejected.passed&&rejected.colorMismatchPixels[plane]==1,
            "every original color boundary retains greater-than-or-equal rejection");
        native.colors[plane][0]=std::nextafter(bounds[plane],0.f);
        check(forward(native).passed,
            "one float below the unchanged color boundary passes");
    }
    constexpr float depthBound=2.f/16777215.f;
    native=gl; native.depth[0]=depthBound;
    check(forward(native).passed,"exact original two-step D24 boundary passes");
    native.depth[0]=std::nextafter(depthBound,(std::numeric_limits<float>::infinity)());
    check(!forward(native).passed,"first float beyond original D24 boundary is rejected");
    native=gl; native.colors[0][3]=0;
    check(forward(native).coverageMismatches==1,"original binary alpha coverage witness remains exact");
    native=gl; native.colors[1][0]=(std::numeric_limits<float>::quiet_NaN)();
    check(!forward(native).valid,"nonfinite diagnostic pixels remain rejected by the existing comparison");
    native=gl; native.depth.clear();
    check(!forward(native).valid,"incomplete diagnostic pixels remain rejected by the existing comparison");
}
void maskFamilyBindings()
{
    const auto opaque=key(); auto mask=opaque;
    mask.attachmentAlphaMask=true; mask.alphaMaskAttachmentDraws=1;
    mask.alphaMaskAttachmentDrawMask=1; mask.alphaMaskAttachmentCutoffs[0]=.5f;
    check(mask.valid()&&sameImpostorWorldObservationKey(mask,mask),"explicit all-mask source is independently valid");
    check(!sameImpostorWorldObservationKey(opaque,mask),"equal geometry and pixels cannot change explicit source family");
    check(validImpostorWorldObservationMain(mask,mainFor(mask)),"mask family reaches comparison only through exact main binding");
    for(unsigned changed=0;changed<8;++changed) {
        auto bad=mask;
        if(changed==0)bad.attachmentAlphaMask=false;
        if(changed==1)bad.alphaMaskAttachmentDraws=0;
        if(changed==2)bad.alphaMaskAttachmentDraws=2;
        if(changed==3)bad.alphaMaskAttachmentDrawMask=0;
        if(changed==4)bad.alphaMaskAttachmentDrawMask=2;
        if(changed==5)bad.alphaMaskAttachmentCutoffs[0]=-.01f;
        if(changed==6)bad.alphaMaskAttachmentCutoffs[0]=(std::numeric_limits<float>::quiet_NaN)();
        if(changed==7)bad.alphaMaskAttachmentCutoffs[1]=.5f;
        check(!bad.valid()&&!sameImpostorWorldObservationKey(mask,bad),"mask family census and finite frozen cutoffs fail closed");
    }
    for(float cutoff:{0.f,.25f,1.f}) {
        auto changed=mask; changed.alphaMaskAttachmentCutoffs[0]=cutoff;
        check(changed.valid()&&!sameImpostorWorldObservationKey(mask,changed),"different valid cutoff cannot reuse an admitted source key");
    }
    auto zero=mask; zero.alphaMaskAttachmentCutoffs[0]=0.f;
    auto negativeZero=zero; negativeZero.alphaMaskAttachmentCutoffs[0]=-0.f;
    check(negativeZero.valid()&&!sameImpostorWorldObservationKey(zero,negativeZero),"cutoff identity preserves exact binary32 zero sign");
    for(unsigned changed=0;changed<3;++changed) {
        auto bad=opaque;
        if(changed==0)bad.alphaMaskAttachmentDraws=1;
        if(changed==1)bad.alphaMaskAttachmentDrawMask=1;
        if(changed==2)bad.alphaMaskAttachmentCutoffs[0]=.5f;
        check(!bad.valid(),"opaque v1 key cannot carry hidden mask family context");
    }
    for(std::size_t draws=1;draws<=8;++draws) {
        auto bounded=mask; bounded.metadata.geometry.draws=bounded.metadata.geometry.meshDraws=draws;
        bounded.alphaMaskAttachmentDraws=draws;
        bounded.alphaMaskAttachmentDrawMask=(1u<<static_cast<unsigned>(draws))-1u;
        bounded.alphaMaskAttachmentCutoffs.fill(0.f);
        check(bounded.valid(),"all-mask exact draw bitmask retains original eight-draw bound");
        if(draws>1) {
            auto mixed=bounded; --mixed.alphaMaskAttachmentDraws; mixed.alphaMaskAttachmentDrawMask>>=1;
            check(!mixed.valid(),"partial or mixed-family world source is not admitted");
        }
    }
}
void twoMaskRoots()
{
    auto source=key(); source.attachmentAlphaMask=true;
    source.metadata.rootCount=source.metadata.meshRoots=2; source.metadata.rootFaces={{2,3}};
    source.metadata.geometry={2,216,384,2,216,384};
    source.alphaMaskAttachmentDraws=2;source.alphaMaskAttachmentDrawMask=3;
    source.alphaMaskAttachmentCutoffs[0]=.5f;source.alphaMaskAttachmentCutoffs[1]=.25f;
    check(source.valid()&&sameImpostorWorldObservationKey(source,source),"two homogeneous mesh mask roots admit separate v3 context");
    check(validImpostorWorldObservationMain(source,mainFor(source)),"exact complete two-root source binds retired main");
    for(unsigned field=0;field<11;++field) {
        auto changed=source;
        if(field==0)changed.attachmentAlphaMask=false;
        if(field==1)changed.metadata.meshRoots=1;
        if(field==2)changed.metadata.rootFaces[0]=0;
        if(field==3)changed.metadata.rootFaces[1]=0;
        if(field==4)changed.metadata.geometry.draws=changed.metadata.geometry.meshDraws=1;
        if(field==5)changed.metadata.geometry.meshDraws=1;
        if(field==6)--changed.metadata.geometry.meshVertices;
        if(field==7)changed.metadata.geometry.meshIndices-=3;
        if(field==8)changed.alphaMaskAttachmentDraws=1;
        if(field==9)changed.alphaMaskAttachmentDrawMask=1;
        if(field==10)changed.alphaMaskAttachmentCutoffs[2]=.125f;
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed),"two-root profile rejects missing root/mesh/family/census ownership");
    }
    for(unsigned field=0;field<4;++field) {
        auto changed=source;
        if(field==0)--changed.metadata.rootFaces[0];
        if(field==1)--changed.metadata.rootFaces[1];
        if(field==2)std::swap(changed.metadata.rootFaces[0],changed.metadata.rootFaces[1]);
        if(field==3)std::swap(changed.alphaMaskAttachmentCutoffs[0],changed.alphaMaskAttachmentCutoffs[1]);
        check(changed.valid()&&!sameImpostorWorldObservationKey(source,changed),"valid different root-slot or cutoff ownership cannot reuse source identity");
        check(!validImpostorWorldObservationMain(source,mainFor(changed)),"consumer cannot substitute a different complete root census");
    }
    auto maximum=source;maximum.metadata.rootFaces={{8,8}};
    maximum.metadata.geometry.draws=maximum.metadata.geometry.meshDraws=8;
    maximum.alphaMaskAttachmentDraws=8;maximum.alphaMaskAttachmentDrawMask=255;
    check(maximum.valid(),"two mesh roots retain eight total draws and per-root face bounds");
    auto tooMany=maximum;tooMany.metadata.geometry.draws=tooMany.metadata.geometry.meshDraws=9;
    tooMany.alphaMaskAttachmentDraws=9;tooMany.alphaMaskAttachmentDrawMask=511;
    check(!tooMany.valid(),"two roots never expand original total draw budget");
}
void planarMaskBindings()
{
    for(std::size_t roots:{std::size_t(1),std::size_t(2)}) {
        auto depth=key();depth.attachmentAlphaMask=true;
        depth.metadata.rootCount=depth.metadata.meshRoots=roots;
        depth.metadata.rootFaces={{2,roots==2?3u:0u}};
        depth.metadata.geometry={roots,110*roots,198*roots,roots,110*roots,198*roots};
        depth.alphaMaskAttachmentDraws=roots;depth.alphaMaskAttachmentDrawMask=(1u<<static_cast<unsigned>(roots))-1u;
        depth.alphaMaskAttachmentCutoffs[0]=.5f;if(roots==2)depth.alphaMaskAttachmentCutoffs[1]=.25f;
        check(depth.valid(),"existing depth mask profile remains independently valid");
        auto planar=depth;planar.preserveDepth=false;planar.planarWorldMask=true;
        check(planar.valid()&&validImpostorWorldObservationMain(planar,mainFor(planar)),"separate planar profile binds exact natural consumer mode");
        check(!sameImpostorWorldObservationKey(depth,planar),"identical geometry/cutoffs cannot exchange depth and planar profiles");
        check(!validImpostorWorldObservationMain(depth,mainFor(planar))&&
            !validImpostorWorldObservationMain(planar,mainFor(depth)),"both cross-mode source substitutions fail");
        auto wrongCamera=mainFor(planar);wrongCamera.depthCamera=true;
        check(!validImpostorWorldObservationMain(planar,wrongCamera),"planar source cannot accept a depth-camera consumer");
        auto missingFlag=planar;missingFlag.planarWorldMask=false;
        check(!missingFlag.valid(),"clearing preserveDepth on old mask key never implicitly admits planar");
        auto contradictory=planar;contradictory.preserveDepth=true;
        check(!contradictory.valid(),"planar profile cannot carry a depth-mode source");
        for(unsigned count=0;count<3;++count) {
            auto partial=planar;
            if(count==0)partial.metadata.geometry.meshDraws=roots-1;
            if(count==1)--partial.metadata.geometry.meshVertices;
            if(count==2)partial.metadata.geometry.meshIndices-=3;
            check(!partial.valid(),"planar profile requires every source draw/vertex/index owned by mesh roots");
        }
        auto opaque=planar;opaque.attachmentAlphaMask=false;
        opaque.alphaMaskAttachmentDrawMask=0;opaque.alphaMaskAttachmentDraws=0;opaque.alphaMaskAttachmentCutoffs.fill(0.f);
        check(!opaque.valid(),"new planar profile does not admit opaque legacy attachments");
        planar.width=planar.height=1;
        const auto gl=pixels();auto native=gl;
        check(compareImpostorWorldObservationSource(planar,mainFor(planar),gl,native).passed,"planar consumer retains complete source MRT and D24 comparison");
        native.depth[0]=std::nextafter(2.f/16777215.f,(std::numeric_limits<float>::infinity)());
        const auto mismatch=compareImpostorWorldObservationSource(planar,mainFor(planar),gl,native);
        check(mismatch.valid&&!mismatch.passed&&mismatch.depthMismatchPixels==1,"planar consumer never exempts source D24 mismatches");
    }
    auto original=key();original.attachmentAlphaMask=true;original.alphaMaskAttachmentDraws=1;
    original.alphaMaskAttachmentDrawMask=1;original.alphaMaskAttachmentCutoffs[0]=.5f;
    --original.metadata.geometry.meshVertices;
    check(original.valid(),"pre-existing one-root depth v2 census semantics remain unchanged");
}
ImpostorWorldObservationKey mixedKey(bool depth=true,bool maskRootFirst=false)
{
    auto source=key();source.preserveDepth=depth;source.mixedWorldAttachments=true;
    source.mixedRootAlphaMask={{maskRootFirst,!maskRootFirst}};
    source.metadata.rootCount=source.metadata.meshRoots=2;source.metadata.rootFaces={{2,3}};
    source.metadata.geometry={3,216,384,3,216,384};
    source.alphaMaskAttachmentDraws=2;source.alphaMaskAttachmentDrawMask=6;
    source.alphaMaskAttachmentCutoffs={{0,.25f,.5f,0,0,0,0,0}};
    return source;
}
void mixedWorldBindings()
{
    for(bool depth:{false,true}) for(bool maskRootFirst:{false,true}) {
        const auto source=mixedKey(depth,maskRootFirst);
        check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),"new mixed profile binds both consumer modes and either canonical root family order");
        for(unsigned field=0;field<15;++field) {
            auto bad=source;
            if(field==0)bad.mixedWorldAttachments=false;
            if(field==1)bad.attachmentAlphaMask=true;
            if(field==2)bad.planarWorldMask=true;
            if(field==3)bad.mixedRootAlphaMask={{false,false}};
            if(field==4)bad.mixedRootAlphaMask={{true,true}};
            if(field==5)bad.metadata.meshRoots=1;
            if(field==6)--bad.metadata.geometry.meshVertices;
            if(field==7)bad.metadata.geometry.meshIndices-=3;
            if(field==8)bad.alphaMaskAttachmentDrawMask=0;
            if(field==9)bad.alphaMaskAttachmentDrawMask=7;
            if(field==10)bad.alphaMaskAttachmentDrawMask=3;
            if(field==11)bad.alphaMaskAttachmentDraws=3;
            if(field==12)bad.alphaMaskAttachmentCutoffs[0]=.5f;
            if(field==13)bad.alphaMaskAttachmentCutoffs[0]=-0.f;
            if(field==14)bad.alphaMaskAttachmentCutoffs[3]=.5f;
            check(!bad.valid()&&!sameImpostorWorldObservationKey(source,bad),"mixed profile rejects hidden admission, homogeneous family, partial mesh, invalid mask subset or opaque cutoff");
        }
        auto opposite=source;opposite.preserveDepth=!depth;
        check(opposite.valid()&&!sameImpostorWorldObservationKey(source,opposite),"new mixed profile explicitly binds actual consumer mode");
        check(!validImpostorWorldObservationMain(source,mainFor(opposite)),"mixed consumer cannot substitute the other valid mode");
        auto wrongCamera=mainFor(source);wrongCamera.depthCamera=!depth;
        check(!validImpostorWorldObservationMain(source,wrongCamera),"actual mixed consumer camera must match requested mode exactly");
        auto rootSwap=source;std::swap(rootSwap.mixedRootAlphaMask[0],rootSwap.mixedRootAlphaMask[1]);
        check(rootSwap.valid()&&!sameImpostorWorldObservationKey(source,rootSwap),"canonical root family membership remains immutable");
        auto zeroCutoff=source;zeroCutoff.alphaMaskAttachmentCutoffs[1]=0.f;
        auto signedZero=zeroCutoff;signedZero.alphaMaskAttachmentCutoffs[1]=-0.f;
        check(signedZero.valid()&&!sameImpostorWorldObservationKey(zeroCutoff,signedZero),"active MASK zero cutoff is family-explicit and bitwise bound");
    }
    for(std::size_t draws=2;draws<=8;++draws) for(std::size_t masks=1;masks<draws;++masks) {
        auto source=mixedKey();source.metadata.geometry.draws=source.metadata.geometry.meshDraws=draws;
        source.alphaMaskAttachmentDraws=masks;source.alphaMaskAttachmentDrawMask=
            ((1u<<static_cast<unsigned>(draws))-1u)^((1u<<static_cast<unsigned>(draws-masks))-1u);
        source.alphaMaskAttachmentCutoffs.fill(0.f);
        check(source.valid(),"every nonempty bounded SIMPLE prefix and MASK suffix is explicit even at zero cutoff");
    }
    auto old=key();old.mixedRootAlphaMask={{false,true}};
    check(!old.valid(),"old opaque key cannot carry unprofiled mixed root families");
}
ImpostorWorldObservationKey indexedKey(bool mask,std::size_t runs=3)
{
    auto source=key();source.indexedAttachment=true;source.nativeAttachmentRuns=runs;
    source.metadata.rootFaces[0]=(std::max)(std::size_t(3),runs);
    source.attachmentAlphaMask=mask;
    if(mask) {
        source.alphaMaskAttachmentDraws=1;source.alphaMaskAttachmentDrawMask=1;
        source.alphaMaskAttachmentCutoffs[0]=.375f;
        source.nativeAlphaMaskRunMask=(1u<<static_cast<unsigned>(runs))-1u;
        for(std::size_t at=0;at<runs;++at)source.nativeAlphaMaskRunCutoffs[at]=.375f;
    }
    return source;
}
void indexedAttachmentBindings()
{
    for(bool mask:{false,true}) {
        for(std::size_t runs=2;runs<=8;++runs) {
            const auto source=indexedKey(mask,runs);
            check(source.valid()&&sameImpostorWorldObservationKey(source,source),"new indexed profile admits one physical mesh draw and bounded native texture runs");
            check(validImpostorWorldObservationMain(source,mainFor(source))&&source.metadata.geometry.draws==1&&
                source.alphaMaskAttachmentDraws==(mask?1u:0u),"native runs cannot replace physical one-draw family census or exact retired main");
        }
        const auto source=indexedKey(mask);
        auto twoFaces=indexedKey(mask,2);twoFaces.metadata.rootFaces[0]=2;
        check(twoFaces.valid(),"minimum two indexed faces can own the two positively used native texture runs");
        for(auto faces:{std::size_t(1),std::size_t(2)}) {
            auto bad=source;bad.metadata.rootFaces[0]=faces;
            check(!bad.valid(),"one face or more native runs than uniform contiguous face intervals cannot certify indexed ownership");
        }
        for(auto count:{std::size_t(0),std::size_t(1),std::size_t(9),(std::numeric_limits<std::size_t>::max)()}) {
            auto bad=source;bad.nativeAttachmentRuns=count;
            check(!bad.valid()&&!sameImpostorWorldObservationKey(source,bad),"indexed run census is bounded two through eight before bit shifting");
        }
        for(unsigned field=0;field<18;++field) {
            auto bad=source;
            if(field==0){bad.metadata.rootCount=bad.metadata.meshRoots=2;bad.metadata.rootFaces[1]=1;}
            if(field==1)bad.metadata.meshRoots=0;
            if(field==2)bad.metadata.geometry.draws=bad.metadata.geometry.meshDraws=3;
            if(field==3)bad.metadata.geometry.meshDraws=0;
            if(field==4)--bad.metadata.geometry.meshVertices;
            if(field==5)bad.metadata.geometry.meshIndices-=3;
            if(field==6)bad.preserveDepth=false;
            if(field==7){bad.preserveDepth=false;bad.planarWorldMask=true;}
            if(field==8)bad.mixedWorldAttachments=true;
            if(field==9)bad.mixedRootAlphaMask={{false,true}};
            if(field==10)bad.indexedAttachment=false;
            if(field==11)bad.alphaMaskAttachmentDraws=mask?3:1;
            if(field==12)bad.alphaMaskAttachmentDrawMask=mask?7:1;
            if(field==13)bad.alphaMaskAttachmentCutoffs[1]=.125f;
            if(field==14)bad.nativeAlphaMaskRunMask^=1;
            if(field==15)bad.nativeAlphaMaskRunMask|=256;
            if(field==16)bad.nativeAlphaMaskRunCutoffs[0]=.5f;
            if(field==17)bad.nativeAlphaMaskRunCutoffs[3]=.125f;
            check(!bad.valid()&&!sameImpostorWorldObservationKey(source,bad),"indexed profile rejects mode/root/mesh/physical-native census mixing and unfrozen cutoff ownership");
        }
        for(std::size_t at=0;at<8;++at) {
            auto bad=source;bad.nativeAlphaMaskRunCutoffs[at]=(std::numeric_limits<float>::quiet_NaN)();
            check(!bad.valid(),"every native cutoff lane rejects nonfinite values even when unselected");
            bad=source;bad.nativeAlphaMaskRunCutoffs[at]=-0.f;
            check(!bad.valid(),"native active lanes match physical cutoff bits and unused lanes require canonical positive zero");
        }
        for(float value:{-.001f,1.001f,(std::numeric_limits<float>::infinity)()}) {
            auto bad=source;bad.nativeAlphaMaskRunCutoffs[1]=value;
            check(!bad.valid(),"invalid native cutoff cannot become valid through physical family context");
        }
        for(auto runs:{std::size_t(2),std::size_t(8)}) {
            const auto changed=indexedKey(mask,runs);
            check(changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
                !validImpostorWorldObservationMain(source,mainFor(changed)),"different individually valid native run census cannot reuse retired source identity");
        }
        auto legacy=source;legacy.indexedAttachment=false;legacy.nativeAttachmentRuns=0;
        legacy.nativeAlphaMaskRunMask=0;legacy.nativeAlphaMaskRunCutoffs.fill(0.f);
        check(legacy.valid()&&!sameImpostorWorldObservationKey(source,legacy)&&
            !validImpostorWorldObservationMain(source,mainFor(legacy)),"otherwise identical old physical source cannot substitute for indexed source provenance");
        auto wrongCamera=mainFor(source);wrongCamera.depthCamera=false;
        check(!validImpostorWorldObservationMain(source,wrongCamera),"new indexed profile requires actual depth-camera consumer");
        auto sample=source;sample.width=sample.height=1;auto gl=pixels();auto native=gl;
        check(compareImpostorWorldObservationSource(sample,mainFor(sample),gl,native).passed,"indexed binding forwards unchanged full source comparison");
        native.depth[0]=std::nextafter(2.f/16777215.f,(std::numeric_limits<float>::infinity)());
        const auto mismatch=compareImpostorWorldObservationSource(sample,mainFor(sample),gl,native);
        check(mismatch.valid&&!mismatch.passed&&mismatch.depthMismatchPixels==1,"indexed profile retains original D24 bound without excluding source pixels");
    }
    auto positiveZero=indexedKey(true);positiveZero.alphaMaskAttachmentCutoffs[0]=0.f;
    positiveZero.nativeAlphaMaskRunCutoffs.fill(0.f);
    auto negativeZero=positiveZero;negativeZero.alphaMaskAttachmentCutoffs[0]=-0.f;
    for(std::size_t at=0;at<negativeZero.nativeAttachmentRuns;++at)negativeZero.nativeAlphaMaskRunCutoffs[at]=-0.f;
    check(positiveZero.valid()&&negativeZero.valid()&&!sameImpostorWorldObservationKey(positiveZero,negativeZero),"genuine MASK signed zero is accepted only with exactly matching physical/native words and bound bitwise");
    auto changedCutoff=indexedKey(true);changedCutoff.alphaMaskAttachmentCutoffs[0]=.75f;
    for(std::size_t at=0;at<changedCutoff.nativeAttachmentRuns;++at)changedCutoff.nativeAlphaMaskRunCutoffs[at]=.75f;
    check(changedCutoff.valid()&&!sameImpostorWorldObservationKey(indexedKey(true),changedCutoff)&&
        !validImpostorWorldObservationMain(indexedKey(true),mainFor(changedCutoff)),"another valid exact physical/native cutoff cannot replace frozen source");
    auto oldMask=key();oldMask.attachmentAlphaMask=true;oldMask.alphaMaskAttachmentDraws=oldMask.alphaMaskAttachmentDrawMask=1;
    oldMask.alphaMaskAttachmentCutoffs[0]=.375f;
    auto oldTwo=oldMask;oldTwo.metadata.rootCount=oldTwo.metadata.meshRoots=2;oldTwo.metadata.rootFaces[1]=1;
    oldTwo.metadata.geometry={2,216,384,2,216,384};oldTwo.alphaMaskAttachmentDraws=2;
    oldTwo.alphaMaskAttachmentDrawMask=3;oldTwo.alphaMaskAttachmentCutoffs[1]=.25f;
    auto planar=oldMask;planar.preserveDepth=false;planar.planarWorldMask=true;
    auto planarTwo=oldTwo;planarTwo.preserveDepth=false;planarTwo.planarWorldMask=true;
    for(const auto& old:std::vector<ImpostorWorldObservationKey>{key(),oldMask,oldTwo,planar,planarTwo,mixedKey(),mixedKey(false)}) {
        check(old.valid(),"all prior opaque, one/two MASK, planar and mixed profiles retain default neutral indexed fields");
        for(unsigned field=0;field<4;++field) {
            auto hidden=old;
            if(field==0)hidden.nativeAttachmentRuns=3;
            if(field==1)hidden.nativeAlphaMaskRunMask=7;
            if(field==2)hidden.nativeAlphaMaskRunCutoffs[0]=.375f;
            if(field==3)hidden.nativeAlphaMaskRunCutoffs[7]=-0.f;
            check(!hidden.valid(),"legacy profiles cannot hide unprofiled indexed native run evidence or noncanonical zero tails");
        }
    }
}
ImpostorWorldObservationKey planarIndexedKey(bool mask,std::size_t runs=3)
{
    auto source=indexedKey(mask,runs);source.preserveDepth=false;source.planarWorldIndexed=true;
    return source;
}
void planarIndexedAttachmentBindings()
{
    for(bool mask:{false,true}) {
        for(std::size_t runs=2;runs<=8;++runs) {
            const auto source=planarIndexedKey(mask,runs);
            check(source.valid()&&sameImpostorWorldObservationKey(source,source),"explicit planar indexed profile retains physical1/native2..8 for SIMPLE and MASK");
            check(validImpostorWorldObservationMain(source,mainFor(source))&&!mainFor(source).depthCamera,
                "planar indexed consumer requires actual disabled depth camera without changing source ownership");
        }
        const auto depth=indexedKey(mask),planar=planarIndexedKey(mask);
        check(depth.valid()&&!depth.planarWorldIndexed&&planar.valid()&&!sameImpostorWorldObservationKey(depth,planar),
            "old indexed depth key stays valid while identical planar packet has a separate explicit mode identity");
        check(!validImpostorWorldObservationMain(depth,mainFor(planar))&&!validImpostorWorldObservationMain(planar,mainFor(depth)),
            "neither valid consumer mode can consume the other mode's frozen indexed source key");
        for(unsigned field=0;field<9;++field) {
            auto bad=planar;
            if(field==0)bad.planarWorldIndexed=false;
            if(field==1)bad.preserveDepth=true;
            if(field==2)bad.planarWorldMask=true;
            if(field==3)bad.mixedWorldAttachments=true;
            if(field==4)bad.indexedAttachment=false;
            if(field==5)bad.metadata.geometry.draws=bad.metadata.geometry.meshDraws=3;
            if(field==6)bad.nativeAttachmentRuns=1;
            if(field==7)bad.nativeAlphaMaskRunCutoffs[7]=-0.f;
            if(field==8){bad.metadata.rootCount=bad.metadata.meshRoots=2;bad.metadata.rootFaces[1]=1;}
            check(!bad.valid()&&!sameImpostorWorldObservationKey(planar,bad),
                "planar indexed admission rejects flag/mode migration, legacy profile aliases, changed physical/root counts and noncanonical native context");
        }
        for(unsigned field=0;field<7;++field) {
            auto bad=mainFor(planar);
            if(field==0)bad.depthCamera=true;
            if(field==1)bad.sourceLeaseRetired=false;
            if(field==2)bad.consumerRetired=false;
            if(field==3)bad.attachmentsUnchanged=false;
            if(field==4)bad.naturalImpostor=false;
            if(field==5)bad.readyFrame=bad.mainFrame=planar.sourceFrame;
            if(field==6)bad.targetDraws=2;
            check(!validImpostorWorldObservationMain(planar,bad),"planar mode does not relax actual camera, lease retirement, natural role, frame or unique target witnesses");
        }
        for(auto runs:{std::size_t(2),std::size_t(8)}) {
            const auto other=planarIndexedKey(mask,runs);
            check(other.valid()&&!validImpostorWorldObservationMain(planar,mainFor(other)),
                "a different individually valid planar native run lease cannot replace actual frozen packet context");
        }
        auto sample=planar;sample.width=sample.height=1;const auto gl=pixels();auto native=gl;
        check(compareImpostorWorldObservationSource(sample,mainFor(sample),gl,native).passed,
            "planar indexed source observation retains all original source MRT/D24 pixels");
        native.depth[0]=std::nextafter(2.f/16777215.f,(std::numeric_limits<float>::infinity)());
        const auto mismatch=compareImpostorWorldObservationSource(sample,mainFor(sample),gl,native);
        check(mismatch.valid&&!mismatch.passed&&mismatch.depthMismatchPixels==1,
            "flat consumer cannot waive original source depth comparison or widen its numerical bound");
    }
    auto oldMask=key();oldMask.attachmentAlphaMask=true;oldMask.alphaMaskAttachmentDraws=oldMask.alphaMaskAttachmentDrawMask=1;
    auto oldTwo=oldMask;oldTwo.metadata.rootCount=oldTwo.metadata.meshRoots=2;oldTwo.metadata.rootFaces[1]=1;
    oldTwo.metadata.geometry={2,216,384,2,216,384};oldTwo.alphaMaskAttachmentDraws=2;oldTwo.alphaMaskAttachmentDrawMask=3;
    auto oldPlanar=oldMask;oldPlanar.preserveDepth=false;oldPlanar.planarWorldMask=true;
    auto oldPlanarTwo=oldTwo;oldPlanarTwo.preserveDepth=false;oldPlanarTwo.planarWorldMask=true;
    for(const auto& original:std::vector<ImpostorWorldObservationKey>{key(),oldMask,oldTwo,oldPlanar,oldPlanarTwo,
        mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        check(original.valid(),"every prior profile retains its unchanged default planar indexed flag");
        auto hidden=original;hidden.planarWorldIndexed=true;
        check(!hidden.valid(),"no default, legacy, mixed or depth indexed key can borrow explicit planar indexed admission");
    }
    auto zero=planarIndexedKey(true);zero.alphaMaskAttachmentCutoffs[0]=0.f;zero.nativeAlphaMaskRunCutoffs.fill(0.f);
    auto signedZero=zero;signedZero.alphaMaskAttachmentCutoffs[0]=-0.f;
    for(std::size_t at=0;at<signedZero.nativeAttachmentRuns;++at)signedZero.nativeAlphaMaskRunCutoffs[at]=-0.f;
    check(zero.valid()&&signedZero.valid()&&!sameImpostorWorldObservationKey(zero,signedZero)&&
        !validImpostorWorldObservationMain(zero,mainFor(signedZero)),"planar indexed mode preserves signed-zero cutoff identity through physical/native/source-consumer ownership");
}
void otherPrimDepthBindings()
{
    auto source=key(); source.explicitOtherPerFacePrimDepth=true;source.sourceRasterMode=3;
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),
        "explicit OTHER SIMPLE per-face prim key independently admits only the fresh depth profile");
    for(unsigned mutation=0;mutation<20;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimDepth=false;break;
        case 1:changed.sourceRasterMode=0;break;case 2:changed.sourceRasterMode=4;break;case 3:changed.sourceRasterMode=2;break;
        case 4:changed.preserveDepth=false;break;case 5:changed.planarWorldMask=true;break;
        case 6:changed.mixedWorldAttachments=true;break;case 7:changed.attachmentAlphaMask=true;break;
        case 8:changed.indexedAttachment=true;break;case 9:changed.planarWorldIndexed=true;break;
        case 10:changed.metadata.meshRoots=1;break;case 11:changed.metadata.rootCount=2;break;
        case 12:changed.metadata.rootFaces[0]=1;break;case 13:changed.metadata.rootFaces[1]=1;break;
        case 14:changed.metadata.geometry.draws=1;break;case 15:changed.metadata.geometry.meshDraws=1;break;
        case 16:changed.metadata.geometry.meshVertices=3;break;case 17:changed.metadata.geometry.meshIndices=3;break;
        case 18:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;
        default:changed.nativeAlphaMaskRunCutoffs[7]=-0.f;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "prim profile cannot borrow old mesh, mask, indexed, planar, raster or signed-zero context");
    }
    for(const auto& old:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        check(old.valid()&&!old.explicitOtherPerFacePrimDepth&&!old.sourceRasterMode,"every old profile retains neutral new fields");
        auto flag=old;flag.explicitOtherPerFacePrimDepth=true;
        check(!flag.valid(),"setting new permission alone cannot migrate a previous mesh key");
        auto mode=old;mode.sourceRasterMode=3;
        check(!mode.valid(),"a hidden raster field cannot widen any old observation profile");
    }
    auto foreign=source;foreign.identity.generation++;
    check(foreign.valid()&&!sameImpostorWorldObservationKey(source,foreign)&&
        !validImpostorWorldObservationMain(source,mainFor(foreign)),"valid different prim generation cannot replace current source identity");
}
void otherTwoPrimMode3DepthBindings()
{
    auto source=key();source.explicitOtherPerFacePrimDepth=true;source.sourceRasterMode=3;
    source.metadata.rootCount=2;source.metadata.meshRoots=0;source.metadata.rootFaces={{2,2}};
    source.metadata.geometry={4,24,96,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),
        "two distinct SIMPLE per-face roots have a separate actual mode3 depth key");
    for(unsigned left=1;left<=9;++left)for(unsigned right=1;right<=9;++right)for(unsigned draws=1;draws<=9;++draws) {
        auto value=source;value.metadata.rootFaces={{left,right}};value.metadata.geometry={draws,draws*6u,draws*24u,0,0,0};
        check(value.valid()==(left>=2&&left<=8&&right>=2&&right<=8&&draws>=4&&draws<=8&&draws<=left+right),
            "two-root admission independently bounds both face counts and physical draw sum");
    }
    for(unsigned mutation=0;mutation<23;++mutation) {
        auto value=source;
        switch(mutation) {
        case 0:value.sourceRasterMode=1;break;case 1:value.sourceRasterMode=0;break;case 2:value.sourceRasterMode=2;break;
        case 3:value.preserveDepth=false;break;case 4:value.explicitOtherPerFacePrimDepth=false;break;
        case 5:value.explicitOtherPerFacePrimMaskDepth=true;break;case 6:value.explicitOtherPerFacePrimPlanar=true;break;
        case 7:value.explicitOtherPerFacePrimMaskPlanar=true;break;case 8:value.attachmentAlphaMask=true;break;
        case 9:value.metadata.rootCount=3;break;case 10:value.metadata.meshRoots=1;break;case 11:value.metadata.rootFaces[0]=1;break;
        case 12:value.metadata.rootFaces[1]=1;break;case 13:value.metadata.geometry.draws=3;break;case 14:value.metadata.geometry.draws=5;break;
        case 15:value.metadata.geometry.meshDraws=1;break;case 16:value.metadata.geometry.meshVertices=3;break;
        case 17:value.metadata.geometry.meshIndices=3;break;case 18:value.mixedWorldAttachments=true;break;
        case 19:value.indexedAttachment=true;break;case 20:value.planarWorldMask=true;break;
        case 21:value.alphaMaskAttachmentCutoffs[0]=-0.f;break;default:value.nativeAlphaMaskRunCutoffs[0]=-0.f;break;
        }
        check(!value.valid()&&!sameImpostorWorldObservationKey(source,value)&&!validImpostorWorldObservationMain(source,mainFor(value)),
            "two-root SIMPLE depth3 cannot borrow another raster, role, mesh, family, indexed or nonneutral source");
    }
    auto one=source;one.metadata.rootCount=1;one.metadata.rootFaces[1]=0;one.metadata.geometry={2,12,48,0,0,0};
    check(one.valid()&&!sameImpostorWorldObservationKey(source,one)&&!validImpostorWorldObservationMain(source,mainFor(one)),
        "accepted one-root depth3 remains valid but cannot replace two-root source identity");
    auto swapped=source;swapped.metadata.rootFaces={{3,2}};source.metadata.rootFaces={{2,3}};
    check(source.valid()&&swapped.valid()&&!sameImpostorWorldObservationKey(source,swapped),
        "ordered frozen per-root face census is part of source equality");
}
void otherPrimMode1DepthBindings()
{
    auto source=key();source.explicitOtherPerFacePrimDepth=true;source.sourceRasterMode=1;
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),
        "actual mode1 SIMPLE prim has its own exact valid depth source key");
    auto mode3=source;mode3.sourceRasterMode=3;
    check(mode3.valid()&&!sameImpostorWorldObservationKey(source,mode3)&&
        !validImpostorWorldObservationMain(source,mainFor(mode3))&&
        !validImpostorWorldObservationMain(mode3,mainFor(source)),
        "mode1 and mode3 are individually admitted but never substitute for the source or retired lease");
    for(unsigned mutation=0;mutation<25;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimDepth=false;break;
        case 1:changed.explicitOtherPerFacePrimMaskDepth=true;break;
        case 2:changed.sourceRasterMode=0;break;case 3:changed.sourceRasterMode=2;break;case 4:changed.sourceRasterMode=4;break;
        case 5:changed.preserveDepth=false;break;case 6:changed.planarWorldMask=true;break;
        case 7:changed.mixedWorldAttachments=true;break;case 8:changed.attachmentAlphaMask=true;break;
        case 9:changed.indexedAttachment=true;break;case 10:changed.planarWorldIndexed=true;break;
        case 11:changed.metadata.meshRoots=1;break;case 12:changed.metadata.rootCount=2;break;
        case 13:changed.metadata.rootFaces[0]=1;break;case 14:changed.metadata.rootFaces[1]=1;break;
        case 15:changed.metadata.geometry.draws=1;break;case 16:changed.metadata.geometry.meshDraws=1;break;
        case 17:changed.metadata.geometry.meshVertices=3;break;case 18:changed.metadata.geometry.meshIndices=3;break;
        case 19:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;case 20:changed.alphaMaskAttachmentCutoffs[0]=.5f;break;
        case 21:changed.nativeAlphaMaskRunCutoffs[7]=-0.f;break;case 22:changed.nativeAttachmentRuns=2;break;
        case 23:changed.mixedRootAlphaMask[0]=true;break;default:changed.sourceRasterMode=(std::numeric_limits<std::uint32_t>::max)();break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "new mode1 cannot borrow MASK, planar, mixed, indexed, mesh, invalid raster or nonneutral material context");
    }
    for(unsigned field=0;field<8;++field) {
        auto changed=mainFor(source);
        if(field==0)changed.depthCamera=false;
        if(field==1)changed.sourceLeaseRetired=false;
        if(field==2)changed.consumerRetired=false;
        if(field==3)changed.attachmentsUnchanged=false;
        if(field==4)changed.naturalImpostor=false;
        if(field==5)changed.readyFrame=changed.mainFrame=source.sourceFrame;
        if(field==6)changed.targetDraws=0;
        if(field==7)changed.targetDraws=2;
        check(!validImpostorWorldObservationMain(source,changed),
            "source mode1 remains depth and requires unique retired same-frame natural consumer");
    }
    for(const auto& old:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        auto changed=old;changed.sourceRasterMode=1;
        check(old.valid()&&!changed.valid(),"old mesh and mixed/indexed profiles cannot smuggle new actual mode1 metadata");
    }
}
void otherPrimMaskDepthBindings()
{
    auto source=key();source.explicitOtherPerFacePrimMaskDepth=true;source.sourceRasterMode=3;
    source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
    source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),
        "separate explicit OTHER MASK per-face prim owns exact depth source/cutoff identity");
    for(unsigned mutation=0;mutation<30;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimMaskDepth=false;break;
        case 1:changed.explicitOtherPerFacePrimDepth=true;break;
        case 2:changed.sourceRasterMode=0;break;case 3:changed.sourceRasterMode=4;break;case 4:changed.sourceRasterMode=2;break;
        case 5:changed.preserveDepth=false;break;case 6:changed.planarWorldMask=true;break;
        case 7:changed.mixedWorldAttachments=true;break;case 8:changed.attachmentAlphaMask=false;break;
        case 9:changed.indexedAttachment=true;break;case 10:changed.planarWorldIndexed=true;break;
        case 11:changed.metadata.meshRoots=1;break;case 12:changed.metadata.rootCount=2;break;
        case 13:changed.metadata.rootFaces[0]=1;break;case 14:changed.metadata.rootFaces[1]=1;break;
        case 15:changed.metadata.geometry.draws=1;break;case 16:changed.metadata.geometry.meshDraws=1;break;
        case 17:changed.metadata.geometry.meshVertices=3;break;case 18:changed.metadata.geometry.meshIndices=3;break;
        case 19:changed.alphaMaskAttachmentDrawMask=1;break;case 20:changed.alphaMaskAttachmentDraws=1;break;
        case 21:changed.alphaMaskAttachmentCutoffs[0]=-0.f;break;case 22:changed.alphaMaskAttachmentCutoffs[1]=-1.f;break;
        case 23:changed.alphaMaskAttachmentCutoffs[0]=1.01f;break;
        case 24:changed.alphaMaskAttachmentCutoffs[0]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 25:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;case 26:changed.alphaMaskAttachmentCutoffs[7]=.5f;break;
        case 27:changed.nativeAlphaMaskRunCutoffs[7]=-0.f;break;case 28:changed.nativeAttachmentRuns=2;break;
        default:changed.mixedRootAlphaMask[0]=true;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "MASK prim cannot borrow SIMPLE, planar, mesh, mixed, indexed, mode or malformed chronological cutoff state");
    }
    for(unsigned at=0;at<2;++at) {
        auto changed=source;changed.alphaMaskAttachmentCutoffs[at]=.5f;
        check(changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "individually valid changed physical MASK cutoff cannot replace the retired source word");
    }
    auto reordered=source;std::swap(reordered.alphaMaskAttachmentCutoffs[0],reordered.alphaMaskAttachmentCutoffs[1]);
    check(reordered.valid()&&!sameImpostorWorldObservationKey(source,reordered),"cutoff tape is chronological, not an unordered set");
    for(const auto& old:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        check(old.valid()&&!old.explicitOtherPerFacePrimMaskDepth,"legacy profiles retain neutral MASK prim opt-in");
        auto changed=old;changed.explicitOtherPerFacePrimMaskDepth=true;
        check(!changed.valid(),"new MASK permission alone cannot migrate any existing mesh profile");
    }
    auto simple=source;simple.explicitOtherPerFacePrimMaskDepth=false;simple.explicitOtherPerFacePrimDepth=true;
    simple.attachmentAlphaMask=false;simple.alphaMaskAttachmentDrawMask=0;simple.alphaMaskAttachmentDraws=0;
    simple.alphaMaskAttachmentCutoffs.fill(0.f);
    check(simple.valid()&&!sameImpostorWorldObservationKey(source,simple),"accepted SIMPLE prim remains separate and unchanged");
}
void otherPrimMaskMode1DepthBindings()
{
    auto source=key();source.explicitOtherPerFacePrimMaskDepth=true;source.sourceRasterMode=1;
    source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
    source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source)),
        "actual mode1 MASK prim has its own full valid depth and chronological-cutoff key");
    auto mode3=source;mode3.sourceRasterMode=3;
    check(mode3.valid()&&!sameImpostorWorldObservationKey(source,mode3)&&
        !validImpostorWorldObservationMain(source,mainFor(mode3))&&
        !validImpostorWorldObservationMain(mode3,mainFor(source)),
        "mirrored MASK modes1and3 are distinct valid source identities and cannot exchange a retired lease");
    for(unsigned mutation=0;mutation<30;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimMaskDepth=false;break;
        case 1:changed.explicitOtherPerFacePrimDepth=true;break;
        case 2:changed.sourceRasterMode=0;break;case 3:changed.sourceRasterMode=2;break;case 4:changed.sourceRasterMode=4;break;
        case 5:changed.preserveDepth=false;break;case 6:changed.planarWorldMask=true;break;
        case 7:changed.mixedWorldAttachments=true;break;case 8:changed.attachmentAlphaMask=false;break;
        case 9:changed.indexedAttachment=true;break;case 10:changed.planarWorldIndexed=true;break;
        case 11:changed.metadata.meshRoots=1;break;case 12:changed.metadata.rootCount=2;break;
        case 13:changed.metadata.rootFaces[0]=1;break;case 14:changed.metadata.rootFaces[1]=1;break;
        case 15:changed.metadata.geometry.draws=1;break;case 16:changed.metadata.geometry.meshDraws=1;break;
        case 17:changed.metadata.geometry.meshVertices=3;break;case 18:changed.metadata.geometry.meshIndices=3;break;
        case 19:changed.alphaMaskAttachmentDrawMask=1;break;case 20:changed.alphaMaskAttachmentDraws=1;break;
        case 21:changed.alphaMaskAttachmentCutoffs[0]=-0.f;break;case 22:changed.alphaMaskAttachmentCutoffs[1]=-1.f;break;
        case 23:changed.alphaMaskAttachmentCutoffs[0]=1.01f;break;
        case 24:changed.alphaMaskAttachmentCutoffs[0]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 25:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;case 26:changed.alphaMaskAttachmentCutoffs[7]=.5f;break;
        case 27:changed.nativeAlphaMaskRunCutoffs[7]=-0.f;break;case 28:changed.nativeAttachmentRuns=2;break;
        default:changed.mixedRootAlphaMask[0]=true;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "new MASK mode1 cannot borrow SIMPLE, planar, mixed, indexed, mesh, invalid raster or malformed cutoff context");
    }
    for(unsigned at=0;at<2;++at) {
        auto changed=source;changed.alphaMaskAttachmentCutoffs[at]=.5f;
        check(changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "every actual mode1 physical cutoff word remains exact through source retirement");
    }
    auto reversed=source;std::swap(reversed.alphaMaskAttachmentCutoffs[0],reversed.alphaMaskAttachmentCutoffs[1]);
    check(reversed.valid()&&!sameImpostorWorldObservationKey(source,reversed),
        "MASK mode1 cutoff chronology is not an unordered coverage statistic");
    for(unsigned field=0;field<8;++field) {
        auto changed=mainFor(source);
        if(field==0)changed.depthCamera=false;if(field==1)changed.sourceLeaseRetired=false;
        if(field==2)changed.consumerRetired=false;if(field==3)changed.attachmentsUnchanged=false;
        if(field==4)changed.naturalImpostor=false;if(field==5)changed.readyFrame=changed.mainFrame=source.sourceFrame;
        if(field==6)changed.targetDraws=0;if(field==7)changed.targetDraws=2;
        check(!validImpostorWorldObservationMain(source,changed),
            "MASK source mode1 still requires the unique actual retired natural depth consumer");
    }
}
void otherPrimPlanarMode1Bindings()
{
    auto source=key();source.explicitOtherPerFacePrimPlanar=true;source.preserveDepth=false;source.sourceRasterMode=1;
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source))&&!mainFor(source).depthCamera,
        "separate actualmode1 SIMPLE planar key selects one disabled-depth consumer without inferring source camera metadata");
    auto depth=source;depth.explicitOtherPerFacePrimPlanar=false;depth.explicitOtherPerFacePrimDepth=true;depth.preserveDepth=true;
    check(depth.valid()&&!sameImpostorWorldObservationKey(source,depth)&&
        !validImpostorWorldObservationMain(source,mainFor(depth))&&!validImpostorWorldObservationMain(depth,mainFor(source)),
        "individually valid depth and planar profiles cannot exchange source/retired ownership");
    for(unsigned mutation=0;mutation<27;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimPlanar=false;break;case 1:changed.explicitOtherPerFacePrimDepth=true;break;
        case 2:changed.explicitOtherPerFacePrimMaskDepth=true;break;case 3:changed.sourceRasterMode=0;break;
        case 4:changed.sourceRasterMode=2;break;case 5:changed.sourceRasterMode=4;break;
        case 6:changed.preserveDepth=true;break;case 7:changed.planarWorldMask=true;break;
        case 8:changed.mixedWorldAttachments=true;break;case 9:changed.attachmentAlphaMask=true;break;
        case 10:changed.indexedAttachment=true;break;case 11:changed.planarWorldIndexed=true;break;
        case 12:changed.metadata.meshRoots=1;break;case 13:changed.metadata.rootCount=2;break;
        case 14:changed.metadata.rootFaces[0]=1;break;case 15:changed.metadata.rootFaces[1]=1;break;
        case 16:changed.metadata.geometry.draws=1;break;case 17:changed.metadata.geometry.meshDraws=1;break;
        case 18:changed.metadata.geometry.meshVertices=3;break;case 19:changed.metadata.geometry.meshIndices=3;break;
        case 20:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;case 21:changed.alphaMaskAttachmentCutoffs[0]=.5f;break;
        case 22:changed.nativeAlphaMaskRunCutoffs[7]=-0.f;break;case 23:changed.nativeAttachmentRuns=2;break;
        case 24:changed.mixedRootAlphaMask[0]=true;break;case 25:++changed.height;break;default:changed.sourceRasterMode=(std::numeric_limits<std::uint32_t>::max)();break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),
            "planar mode1 cannot borrow depth MASK mixed indexed mesh unsupported mode or nonneutral context");
    }
    for(unsigned field=0;field<8;++field) {
        auto changed=mainFor(source);
        if(field==0)changed.depthCamera=true;if(field==1)changed.sourceLeaseRetired=false;
        if(field==2)changed.consumerRetired=false;if(field==3)changed.attachmentsUnchanged=false;
        if(field==4)changed.naturalImpostor=false;if(field==5)changed.readyFrame=changed.mainFrame=source.sourceFrame;
        if(field==6)changed.targetDraws=0;if(field==7)changed.targetDraws=2;
        check(!validImpostorWorldObservationMain(source,changed),"planar profile requires exactly one actual retired same-frame natural planar consumer");
    }
    for(const auto& old:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        auto changed=old;changed.explicitOtherPerFacePrimPlanar=true;
        check(old.valid()&&!old.explicitOtherPerFacePrimPlanar&&!changed.valid(),"old mesh/mixed/indexed profiles never gain new planar prim permission");
    }
}
void otherPrimPlanarMode3Bindings()
{
    auto source=key();source.explicitOtherPerFacePrimPlanar=true;source.preserveDepth=false;source.sourceRasterMode=3;
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source))&&!mainFor(source).depthCamera,
        "actualmode3 SIMPLE planar key retains explicit disabled-depth consumer intent");
    auto mode1=source;mode1.sourceRasterMode=1;
    auto depth=source;depth.explicitOtherPerFacePrimPlanar=false;depth.explicitOtherPerFacePrimDepth=true;depth.preserveDepth=true;
    for(const auto& other:std::vector<ImpostorWorldObservationKey>{mode1,depth})
        check(other.valid()&&!sameImpostorWorldObservationKey(source,other)&&
            !validImpostorWorldObservationMain(source,mainFor(other))&&!validImpostorWorldObservationMain(other,mainFor(source)),
            "valid mode1 planar and mode3 depth identities never borrow mode3 planar source ownership");
    for(unsigned height:{1u,3u,511u,512u}) {
        auto canonical=source;canonical.height=height;auto quad=canonical;quad.sourceRasterMode=1;
        check(canonical.valid()&&quad.valid()==!(height&1u),"only mode1 Quad planar extents require paired even-height rows");
        check(validImpostorWorldObservationMain(canonical,mainFor(canonical))&&!mainFor(canonical).depthCamera,
            "bounded canonical mode3 planar extent never selects a depth consumer");
    }
    for(unsigned mutation=0;mutation<15;++mutation) {
        auto changed=source;
        switch(mutation) {
        case 0:changed.sourceRasterMode=0;break;case 1:changed.sourceRasterMode=2;break;
        case 2:changed.sourceRasterMode=4;break;case 3:changed.preserveDepth=true;break;
        case 4:changed.explicitOtherPerFacePrimDepth=true;break;case 5:changed.explicitOtherPerFacePrimMaskDepth=true;break;
        case 6:changed.attachmentAlphaMask=true;break;case 7:changed.metadata.meshRoots=1;break;
        case 8:changed.metadata.rootCount=2;break;case 9:changed.indexedAttachment=true;break;
        case 10:changed.planarWorldMask=true;break;case 11:changed.mixedWorldAttachments=true;break;
        case 12:changed.height=0;break;case 13:changed.height=513;break;default:changed.explicitOtherPerFacePrimPlanar=false;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&
            !validImpostorWorldObservationMain(source,mainFor(changed)),"mode3 planar admits no other role family unsupported selector or extent");
    }
}
void otherPrimMaskPlanarMode1Bindings()
{
    auto source=key();source.explicitOtherPerFacePrimMaskPlanar=true;source.preserveDepth=false;source.sourceRasterMode=1;
    source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
    source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source))&&!mainFor(source).depthCamera,
        "independent MASK planar mode1 key binds its exact cutoff tape without depth reconstruction");
    for(unsigned height:{1u,3u,511u,512u}) {auto odd=source;odd.height=height;
        check(odd.valid()&&validImpostorWorldObservationMain(odd,mainFor(odd)),"MASK canonical mode1 planar extents retain bounded odd heights");}
    auto depth=source;depth.explicitOtherPerFacePrimMaskPlanar=false;depth.explicitOtherPerFacePrimMaskDepth=true;depth.preserveDepth=true;
    auto simple=source;simple.explicitOtherPerFacePrimMaskPlanar=false;simple.explicitOtherPerFacePrimPlanar=true;
    simple.attachmentAlphaMask=false;simple.alphaMaskAttachmentDrawMask=0;simple.alphaMaskAttachmentDraws=0;simple.alphaMaskAttachmentCutoffs={};
    for(const auto& other:std::vector<ImpostorWorldObservationKey>{depth,simple})
        check(other.valid()&&!sameImpostorWorldObservationKey(source,other)&&!validImpostorWorldObservationMain(source,mainFor(other)),
            "other valid depth and SIMPLE planar roles never authorize the fourth MASK planar profile");
    for(unsigned mutation=0;mutation<24;++mutation) {auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimMaskPlanar=false;break;case 1:changed.explicitOtherPerFacePrimMaskDepth=true;break;
        case 2:changed.explicitOtherPerFacePrimDepth=true;break;case 3:changed.explicitOtherPerFacePrimPlanar=true;break;
        case 4:changed.preserveDepth=true;break;case 5:changed.sourceRasterMode=0;break;case 6:changed.sourceRasterMode=2;break;
        case 7:changed.sourceRasterMode=4;break;case 8:changed.attachmentAlphaMask=false;break;case 9:changed.planarWorldMask=true;break;
        case 10:changed.mixedWorldAttachments=true;break;case 11:changed.indexedAttachment=true;break;case 12:changed.metadata.meshRoots=1;break;
        case 13:changed.metadata.rootCount=2;break;case 14:changed.metadata.rootFaces[0]=1;break;case 15:changed.metadata.geometry.draws=1;break;
        case 16:changed.alphaMaskAttachmentDrawMask=1;break;case 17:changed.alphaMaskAttachmentDraws=1;break;
        case 18:changed.alphaMaskAttachmentCutoffs[0]=-0.f;break;case 19:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;
        case 20:changed.alphaMaskAttachmentCutoffs[7]=.5f;break;case 21:changed.nativeAttachmentRuns=2;break;
        case 22:changed.height=0;break;default:changed.height=513;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&!validImpostorWorldObservationMain(source,mainFor(changed)),
            "MASK planar ownership rejects every other role mode census and noncanonical cutoff context");
    }
    auto cutoff=source;cutoff.alphaMaskAttachmentCutoffs[0]=.5f;
    check(cutoff.valid()&&!sameImpostorWorldObservationKey(source,cutoff),"valid changed MASK cutoff remains a distinct source identity");
    for(const auto& other:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        auto changed=other;changed.explicitOtherPerFacePrimMaskPlanar=true;
        check(other.valid()&&!changed.valid(),"legacy mesh mixed indexed and default profiles gain no fourth-role admission");
    }
}
void otherPrimMaskPlanarMode3Bindings()
{
    auto source=key();source.explicitOtherPerFacePrimMaskPlanar=true;source.preserveDepth=false;source.sourceRasterMode=3;
    source.attachmentAlphaMask=true;source.alphaMaskAttachmentDrawMask=3;source.alphaMaskAttachmentDraws=2;
    source.alphaMaskAttachmentCutoffs={{.375f,.75f,0,0,0,0,0,0}};
    source.metadata.meshRoots=0;source.metadata.geometry={2,12,48,0,0,0};
    check(source.valid()&&validImpostorWorldObservationMain(source,mainFor(source))&&!mainFor(source).depthCamera,
        "independent MASK planar mode3 key binds its exact cutoff tape without depth reconstruction");
    for(unsigned height:{1u,3u,511u,512u}) {auto odd=source;odd.height=height;
        check(odd.valid()&&validImpostorWorldObservationMain(odd,mainFor(odd)),"MASK canonical mode1 planar extents retain bounded odd heights");}
    auto mode1=source;mode1.sourceRasterMode=1;
    check(mode1.valid()&&!sameImpostorWorldObservationKey(source,mode1)&&!validImpostorWorldObservationMain(source,mainFor(mode1)),
        "both canonical MASK modes remain valid but never share the exact source identity");
    auto depth=source;depth.explicitOtherPerFacePrimMaskPlanar=false;depth.explicitOtherPerFacePrimMaskDepth=true;depth.preserveDepth=true;
    auto simple=source;simple.explicitOtherPerFacePrimMaskPlanar=false;simple.explicitOtherPerFacePrimPlanar=true;
    simple.attachmentAlphaMask=false;simple.alphaMaskAttachmentDrawMask=0;simple.alphaMaskAttachmentDraws=0;simple.alphaMaskAttachmentCutoffs={};
    for(const auto& other:std::vector<ImpostorWorldObservationKey>{depth,simple})
        check(other.valid()&&!sameImpostorWorldObservationKey(source,other)&&!validImpostorWorldObservationMain(source,mainFor(other)),
            "other valid depth and SIMPLE planar roles never authorize the fourth MASK planar profile");
    for(unsigned mutation=0;mutation<24;++mutation) {auto changed=source;
        switch(mutation) {
        case 0:changed.explicitOtherPerFacePrimMaskPlanar=false;break;case 1:changed.explicitOtherPerFacePrimMaskDepth=true;break;
        case 2:changed.explicitOtherPerFacePrimDepth=true;break;case 3:changed.explicitOtherPerFacePrimPlanar=true;break;
        case 4:changed.preserveDepth=true;break;case 5:changed.sourceRasterMode=0;break;case 6:changed.sourceRasterMode=2;break;
        case 7:changed.sourceRasterMode=4;break;case 8:changed.attachmentAlphaMask=false;break;case 9:changed.planarWorldMask=true;break;
        case 10:changed.mixedWorldAttachments=true;break;case 11:changed.indexedAttachment=true;break;case 12:changed.metadata.meshRoots=1;break;
        case 13:changed.metadata.rootCount=2;break;case 14:changed.metadata.rootFaces[0]=1;break;case 15:changed.metadata.geometry.draws=1;break;
        case 16:changed.alphaMaskAttachmentDrawMask=1;break;case 17:changed.alphaMaskAttachmentDraws=1;break;
        case 18:changed.alphaMaskAttachmentCutoffs[0]=-0.f;break;case 19:changed.alphaMaskAttachmentCutoffs[7]=-0.f;break;
        case 20:changed.alphaMaskAttachmentCutoffs[7]=.5f;break;case 21:changed.nativeAttachmentRuns=2;break;
        case 22:changed.height=0;break;default:changed.height=513;break;
        }
        check(!changed.valid()&&!sameImpostorWorldObservationKey(source,changed)&&!validImpostorWorldObservationMain(source,mainFor(changed)),
            "MASK planar ownership rejects every other role mode census and noncanonical cutoff context");
    }
    auto cutoff=source;cutoff.alphaMaskAttachmentCutoffs[0]=.5f;
    check(cutoff.valid()&&!sameImpostorWorldObservationKey(source,cutoff),"valid changed MASK cutoff remains a distinct source identity");
    for(const auto& other:std::vector<ImpostorWorldObservationKey>{key(),mixedKey(),mixedKey(false),indexedKey(false),indexedKey(true)}) {
        auto changed=other;changed.explicitOtherPerFacePrimMaskPlanar=true;
        check(other.valid()&&!changed.valid(),"legacy mesh mixed indexed and default profiles gain no fourth-role admission");
    }
}
void verdicts()
{
    using Parity=ImpostorWorldObservationParity;
    NativeRegressionSourceComparison pass; pass.valid=pass.passed=true;
    auto fail=pass; fail.passed=false;
    auto invalid=pass; invalid.valid=false;
    check(impostorWorldObservationParity(true,pass)==Parity::Pass,"measured valid shader comparison passes");
    check(impostorWorldObservationParity(true,fail)==Parity::Fail,"measured numerical mismatch remains FAIL");
    check(impostorWorldObservationParity(true,invalid)==Parity::Unavailable,"invalid comparison cannot announce PASS");
    check(impostorWorldObservationParity(false,pass)==Parity::Unavailable,"stale successful result without measurement is unavailable");
    for(auto shader:{Parity::Pass,Parity::Fail,Parity::Unavailable}) {
        const std::string expected=shader==Parity::Pass?"source PASS":shader==Parity::Fail?"source FAIL":"source UNAVAILABLE";
        check(impostorWorldObservationParityName(shader)==std::string(shader==Parity::Pass?"pass":
            shader==Parity::Fail?"fail":"not-measured"),"machine-readable primary status retains strict three-way verdict");
        for(auto legacy:{Parity::Pass,Parity::Fail,Parity::Unavailable}) {
            const auto notice=impostorWorldObservationNotice(true,shader,legacy);
            check(notice.find(expected)!=std::string::npos,"actual shader result alone determines user-facing source verdict");
            check(notice.find("actual GL shader depth")!=std::string::npos &&
                notice.find("Legacy depth export diagnostic:")!=std::string::npos &&
                notice.find("Full-scene parity not measured")!=std::string::npos,
                "primary reference, legacy diagnostic and limited scope remain explicit");
            const auto unavailable=impostorWorldObservationNotice(false,shader,legacy);
            check(unavailable.find("source UNAVAILABLE")!=std::string::npos && unavailable.find("PASS")==std::string::npos,
                "report failure cannot announce a successful comparison");
        }
    }
    check(impostorWorldObservationNotice(true,Parity::Pass,Parity::Fail).find("diagnostic: differs")!=std::string::npos,
        "legacy numerical mismatch remains visible without obscuring shader PASS");
    check(impostorWorldObservationNotice(true,Parity::Unavailable,Parity::Pass).find("source UNAVAILABLE")!=std::string::npos,
        "legacy PASS never becomes a shader fallback");
}
}

int main()
{
    try {bindings();comparison();maskFamilyBindings();twoMaskRoots();planarMaskBindings();mixedWorldBindings();indexedAttachmentBindings();planarIndexedAttachmentBindings();otherPrimDepthBindings();otherTwoPrimMode3DepthBindings();otherPrimMode1DepthBindings();otherPrimMaskDepthBindings();otherPrimMaskMode1DepthBindings();otherPrimPlanarMode1Bindings();otherPrimPlanarMode3Bindings();otherPrimMaskPlanarMode1Bindings();otherPrimMaskPlanarMode3Bindings();verdicts();std::cout<<"PASS world depth source observation CPU "<<checks<<" checks devices=0 GLContexts=0\n";return 0;}
    catch(const std::exception& error) {std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
