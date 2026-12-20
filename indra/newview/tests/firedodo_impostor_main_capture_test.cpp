// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_main_capture.h"
#include "../firedodo_gl_impostor_main_capture.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace impostor_main_capture_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool condition,const char* reason) { ++checks; if(!condition) throw std::runtime_error(reason); }
static constexpr Id frame=1001,backend=2001;
static constexpr std::uint32_t width=64,height=48;
static constexpr std::array<std::uint32_t,3> sourceTextures{{101,102,103}};
static constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};

// Deliberately cannot construct a NativeImpostorAtlasImage. This CPU-only lease
// double exercises collector ownership/chronology, not a GPU publication claim.
struct Payload { ImpostorIdentity identity; Id sourceFrame=frame-10; bool retired=true; };
struct Image {
    std::shared_ptr<const Payload> owner;
    bool valid() const { return owner && owner->retired && owner->identity.valid(); }
    ImpostorIdentity identity() const { return owner?owner->identity:ImpostorIdentity{}; }
    Id sourceFrame() const { return owner?owner->sourceFrame:0; }
};
struct Draw {
    Image image; ImpostorIdentity identity;
    std::array<ImpostorBillboardVertex,6> vertices{};
    std::array<float,16> modelViewProjection=impostor_main_capture_test::identity;
    std::array<float,16> textureMatrix=impostor_main_capture_test::identity;
    ImpostorBillboardState state;
};
struct Frame {
    static constexpr std::size_t maxDraws=8;
    Id frame=0,backend=0; std::uint32_t width=0,height=0; std::vector<Draw> draws;
    bool valid() const {
        if(!frame || !backend || !width || !height || width>4096 || height>4096 || draws.empty() || draws.size()>maxDraws) return false;
        for(const auto& draw:draws) {
            if(!draw.identity.valid() || draw.identity.backend!=backend || !draw.image.valid() ||
               !sameImpostorBillboardIdentity(draw.identity,draw.image.identity()) ||
               !draw.image.sourceFrame() || draw.image.sourceFrame()>frame || !draw.state.valid()) return false;
            for(float value:draw.modelViewProjection) if(!std::isfinite(value)) return false;
            for(float value:draw.textureMatrix) if(!std::isfinite(value)) return false;
            for(const auto& vertex:draw.vertices) {
                for(float value:vertex.position) if(!std::isfinite(value)) return false;
                for(float value:vertex.uv) if(!std::isfinite(value)) return false;
            }
        }
        return true;
    }
};
static Draw draw(Id avatar=11,Id generation=51) {
    Draw result; result.identity={avatar,31,generation,backend};
    result.image.owner=std::make_shared<const Payload>(Payload{result.identity,frame-10,true});
    check(captureImpostorBillboardVertices({{3,4,5}},{{1,1,1}},{{0,1,0}},{{2,3}},result.vertices),"source six nonnormalized-axis vertices");
    return result;
}
// This CPU-only image owns no D3D object; it exposes the same metadata access
// needed by the production per-draw validator, including a nonnull depth token.
struct DiagnosticImage {
    Image lease;
    Extent atlasExtent{32,32};
    ImpostorDepthCamera camera;
    bool depthPresent=true;
    bool valid() const { return lease.valid(); }
    ImpostorIdentity identity() const { return lease.identity(); }
    Id sourceFrame() const { return lease.sourceFrame(); }
    Extent extent() const { return atlasExtent; }
    const void* depth() const { return depthPresent?this:nullptr; }
    const ImpostorDepthCamera& depthCamera() const { return camera; }
};
struct DiagnosticDraw {
    DiagnosticImage image; ImpostorIdentity identity;
    std::array<ImpostorBillboardVertex,6> vertices{};
    std::array<float,16> modelViewProjection=impostor_main_capture_test::identity;
    std::array<float,16> textureMatrix=impostor_main_capture_test::identity;
    ImpostorBillboardState state;
    ImpostorDepthCamera depthCamera;
    bool suppressDiagnostic=false;
};
struct DiagnosticFrame {
    static constexpr std::size_t maxDraws=8;
    Id frame=0,backend=0; std::uint32_t width=0,height=0;
    std::vector<DiagnosticDraw> draws;
    bool valid(std::string* diagnostic=nullptr) const {
        if(diagnostic) diagnostic->clear();
        if(!frame || !backend || !width || !height || draws.empty()) return false;
        for(const auto& value:draws)
            if(!validImpostorBillboardDraw(value,frame,backend,width,height,value.suppressDiagnostic?nullptr:diagnostic)) return false;
        return true;
    }
};
static ImpostorDepthCamera diagnosticCamera(Id captureFrame,Extent captureExtent)
{
    ImpostorDepthCamera result; result.enabled=true; result.frame=captureFrame; result.extent=captureExtent;
    constexpr float nearDistance=.25f,farDistance=4.f;
    result.projection={{1,0,0,0,0,1,0,0,0,0,-farDistance/(farDistance-nearDistance),
        -farDistance*nearDistance/(farDistance-nearDistance),0,0,-1,0}};
    result.view=identity; result.coordinateOrigin={{1048576.25,2097152.5,64}};
    result.anchor={{3,4,5}}; return result;
}
static DiagnosticDraw diagnosticDraw()
{
    const auto seed=draw(); DiagnosticDraw result;
    result.identity=seed.identity; result.vertices=seed.vertices; result.state=seed.state;
    result.textureMatrix=seed.textureMatrix; result.image.lease=seed.image;
    result.image.camera=diagnosticCamera(result.image.sourceFrame(),result.image.atlasExtent);
    result.depthCamera=diagnosticCamera(frame,{width,height});
    result.modelViewProjection=impostorDepthMultiply(result.depthCamera.projection,result.depthCamera.view);
    for(auto& vertex:result.vertices) vertex.position={{vertex.uv[0]-.5f,vertex.uv[1]-.5f,-1}};
    return result;
}
static void validationDiagnostics()
{
    const auto original=diagnosticDraw(); std::string reason="prior failure";
    check(validImpostorBillboardDraw(original,frame,backend,width,height,&reason)&&reason.empty()&&
        validImpostorBillboardDraw(original,frame,backend,width,height),
        "metadata-only lease double passes the actual production depth validator with and without diagnostics");
    const std::array<const char*,27> expected{{
        "impostor-main-invalid-draw-identity","impostor-main-draw-backend-mismatch","impostor-main-invalid-native-lease",
        "impostor-main-native-lease-identity-mismatch","impostor-main-native-source-frame-invalid","impostor-main-invalid-billboard-state",
        "impostor-main-native-atlas-extent-invalid","impostor-main-nonfinite-mvp","impostor-main-nonfinite-texture-matrix",
        "impostor-main-depth-camera-invalid","impostor-main-source-depth-missing","impostor-main-source-depth-camera-disabled",
        "impostor-main-source-depth-camera-invalid","impostor-main-depth-test-disabled","impostor-main-depth-write-disabled",
        "impostor-main-depth-function-not-lequal","impostor-depth-coordinate-origin-or-anchor-changed",
        "impostor-depth-coordinate-origin-or-anchor-changed","unsupported-impostor-depth-texture-matrix",
        "impostor-depth-main-mvp-camera-mismatch","impostor-depth-camera-origin-moved","impostor-depth-frustum-behind-main-eye",
        "impostor-main-depth-noncanonical-uv","impostor-main-nonfinite-position","impostor-main-nonfinite-uv",
        "impostor-main-nonfinite-transformed-position","impostor-main-nonfinite-transformed-uv"}};
    for(unsigned variant=0;variant<expected.size();++variant) {
        auto changed=original;
        switch(variant) {
        case 0: changed.identity.avatar=0; break;
        case 1: ++changed.identity.backend; break;
        case 2: changed.image.lease={}; break;
        case 3: { auto foreign=changed.identity; ++foreign.generation;
            changed.image.lease.owner=std::make_shared<const Payload>(Payload{foreign,frame-10,true}); break; }
        case 4: changed.image.lease.owner=std::make_shared<const Payload>(Payload{changed.identity,frame+1,true}); break;
        case 5: changed.state.minimumAlpha=2; break;
        case 6: changed.image.atlasExtent.width=0; break;
        case 7: changed.modelViewProjection[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 8: changed.textureMatrix[0]=std::numeric_limits<float>::infinity(); break;
        case 9: --changed.depthCamera.frame; break;
        case 10: changed.image.depthPresent=false; break;
        case 11: changed.image.camera.enabled=false; break;
        case 12: ++changed.image.camera.frame; break;
        case 13: changed.state.depthTest=false; break;
        case 14: changed.state.depthWrite=false; break;
        case 15: changed.state.depthFunction=0x0201; break;
        case 16: changed.depthCamera.coordinateOrigin[0]+=.25; break;
        case 17: changed.depthCamera.anchor[0]+=.25f; break;
        case 18: changed.textureMatrix[3]=.125f; break;
        case 19: changed.modelViewProjection[0]*=.9f; break;
        case 20: changed.depthCamera.view[3]=.01f;
            changed.modelViewProjection=impostorDepthMultiply(changed.depthCamera.projection,changed.depthCamera.view); break;
        case 21: changed.depthCamera.view[0]=changed.depthCamera.view[10]=-1;
            changed.modelViewProjection=impostorDepthMultiply(changed.depthCamera.projection,changed.depthCamera.view); break;
        case 22: changed.vertices[0].uv[0]=.125f; break;
        case 23: changed.vertices[0].position[0]=std::numeric_limits<float>::infinity(); break;
        case 24: changed.depthCamera.enabled=false; changed.vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 25: changed.depthCamera.enabled=false; changed.modelViewProjection[0]=std::numeric_limits<float>::max();
            changed.vertices[0].position[0]=std::numeric_limits<float>::max(); break;
        default: changed.depthCamera.enabled=false; changed.textureMatrix[0]=std::numeric_limits<float>::max(); changed.vertices[0].uv[0]=2; break;
        }
        reason="previous diagnostic";
        check(!validImpostorBillboardDraw(changed,frame,backend,width,height,&reason)&&reason==expected[variant]&&
            !validImpostorBillboardDraw(changed,frame,backend,width,height),
            "each original failed predicate has a specific reason and the same boolean result without diagnostic output");
    }
    check(original.depthCamera.anchor==std::array<float,3>{{3,4,5}}&&original.image.camera.anchor==original.depthCamera.anchor&&
        original.textureMatrix==identity&&original.vertices[0].uv==std::array<float,2>{{0,0}},
        "validation and negative private copies never mutate source cameras or original corner data");
    ImpostorBillboardFrame empty;
    check(!empty.valid(&reason)&&reason=="impostor-main-frame-context-or-draw-count-invalid"&&!empty.valid(),
        "real frame context reports its original rejection without a GPU lease");
    empty.frame=frame; empty.backend=backend; empty.width=width; empty.height=height; empty.draws.emplace_back();
    empty.clear[0]=std::numeric_limits<float>::quiet_NaN();
    check(!empty.valid(&reason)&&reason=="impostor-main-nonfinite-clear"&&!empty.valid(),
        "real frame clear validity retains the same predicate and ordering");
    auto planar=original; planar.depthCamera.enabled=false; planar.image.depthPresent=false;
    planar.image.camera={}; planar.state.depthTest=false; planar.state.depthWrite=false;
    planar.state.depthFunction=0x0201; planar.vertices[0].uv={{.125f,.25f}};
    check(validImpostorBillboardDraw(planar,frame,backend,width,height,&reason)&&reason.empty()&&
        validImpostorBillboardDraw(planar,frame,backend,width,height),
        "planar draw retains its original finite noncanonical UV and disabled depth admission");
    BasicImpostorMainCapture<DiagnosticFrame> rich;
    DiagnosticFrame complete;
    check(rich.arm(frame,backend,width,height)&&rich.observe()==1&&rich.append(1,0x1001,original.identity,original)&&
        rich.finish(1)&&rich.stats().complete&&rich.stats().owned==1&&rich.take(complete)&&complete.valid(),
        "rich validator keeps the successful owned draw and exact census behavior");
    auto changed=original; changed.depthCamera.anchor[0]+=.25f;
    check(rich.arm(frame,backend,width,height)&&rich.observe()==1&&!rich.append(1,0x1001,changed.identity,changed)&&
        rich.diagnostic()=="impostor-depth-coordinate-origin-or-anchor-changed"&&rich.stats().owned==0&&rich.stats().unsupported==1,
        "collector forwards exact existing reprojection reason and rejects the same physical draw");
    check(!rich.finish(1)&&rich.diagnostic()=="impostor-depth-coordinate-origin-or-anchor-changed"&&!rich.stats().complete,
        "failed frame retains its first specific reason through finalization and never certifies success");
    changed=original; changed.state.depthWrite=false; changed.suppressDiagnostic=true;
    check(rich.arm(frame,backend,width,height)&&rich.observe()==1&&!rich.append(1,0x1001,changed.identity,changed)&&
        rich.diagnostic()=="invalid-impostor-main-executed-state",
        "rich validator with unavailable optional diagnostic retains the original generic rejection");
    BasicImpostorMainCapture<Frame> plain; auto invalid=draw(); invalid.state.minimumAlpha=2;
    check(plain.arm(frame,backend,width,height)&&plain.observe()==1&&!plain.append(1,0x1001,invalid.identity,invalid)&&
        plain.diagnostic()=="invalid-impostor-main-executed-state",
        "existing valid-only CPU double remains compatible through the SFINAE fallback");
}
using Capture=BasicImpostorMainCapture<Frame>;
static void collector() {
    Capture capture;
    check(!capture.arm(0,backend,width,height),"zero frame reject");
    check(!capture.arm(frame,0,width,height),"zero backend reject");
    check(!capture.arm(frame,backend,4097,height),"viewport upper limit");
    check(!capture.arm(frame,backend,width,0),"viewport zero");
    check(capture.arm(frame,backend,width,height),"valid arm");
    check(capture.frame()==frame && capture.backend()==backend && capture.width()==width && capture.height()==height,"exact frame context");
    Frame empty;
    check(capture.finish(0) && capture.stats().complete && capture.take(empty) && empty.draws.empty(),"zero executed census clean skip");
    check(!capture.take(empty),"empty take once");
    check(capture.arm(frame,backend,width,height),"arm next frame");
    auto a=draw(11,51),b=draw(12,52); const auto originalA=a;
    std::weak_ptr<const Payload> lifetime=a.image.owner;
    check(capture.observe()==1 && capture.append(1,0x1001,a.identity,a),"first executed draw");
    a.vertices[0].position[0]=999; a.modelViewProjection[0]=777; a.image={}; a.identity.generation=123;
    check(!lifetime.expired(),"captured lease copied before borrowed source reset");
    check(capture.observe()==2 && capture.append(2,0x1002,b.identity,b),"second executed draw in chronology");
    check(capture.finish(2) && capture.stats().physical==2 && capture.stats().owned==2 && capture.stats().complete,"exact positive census");
    Frame owned;
    check(capture.take(owned) && owned.valid(),"take owned complete frame");
    check(owned.draws[0].identity.avatar==11 && owned.draws[1].identity.avatar==12,"physical order preserved");
    check(owned.draws[0].vertices[0].position==originalA.vertices[0].position && owned.draws[0].modelViewProjection==originalA.modelViewProjection,"immediate immutable state copy");
    check(!capture.take(owned),"source packet take once");
    check(capture.observe()==0,"observe outside finalized frame");
    check(capture.arm(frame+1,backend,width,height),"new frame resets only frame-local census");
    check(!capture.arm(frame+2,backend,width,height),"cannot replace active census");
    capture.cancel("test-cancel");
    for(unsigned variant=0;variant<10;++variant) {
        check(capture.arm(frame,backend,width,height),"rejection fixture arm");
        auto candidate=draw(); auto expected=candidate.identity; std::uintptr_t cookie=0x1001;
        if(variant==0) cookie=0;
        if(variant==1) expected.backend++;
        if(variant==2) expected.generation++;
        if(variant==3) candidate.image={};
        if(variant==4) candidate.image.owner=std::make_shared<const Payload>(Payload{candidate.identity,frame+1,true});
        if(variant==5) candidate.image.owner=std::make_shared<const Payload>(Payload{candidate.identity,0,true});
        if(variant==6) candidate.image.owner=std::make_shared<const Payload>(Payload{candidate.identity,frame,false});
        if(variant==7) candidate.state.minimumAlpha=2;
        if(variant==8) candidate.vertices[2].uv[1]=(std::numeric_limits<float>::quiet_NaN)();
        if(variant==9) candidate.modelViewProjection[3]=(std::numeric_limits<float>::infinity)();
        check(capture.observe()==1 && !capture.append(1,cookie,expected,candidate),"foreign stale missing or invalid source reject");
        check(!capture.finish(1) && !capture.stats().complete && !capture.take(empty),"no partial frame publication");
        check(!capture.diagnostic().empty(),"rejection retains explicit reason");
    }
    check(capture.arm(frame,backend,width,height),"missing draw fixture");
    check(capture.observe()==1 && !capture.reject(1,"no-retired-native-image",true),"missing source explicit");
    check(capture.stats().physical==1 && capture.stats().missing==1 && capture.stats().owned==0,"missing census no silent GL fallback");
    check(!capture.finish(1) && capture.diagnostic()=="no-retired-native-image","first failure remains");
    check(capture.arm(frame,backend,width,height),"unsupported fixture");
    check(capture.observe()==1 && !capture.reject(1,"wrong-program"),"unsupported executed source explicit");
    check(capture.observe()==2 && !capture.append(2,0x1001,b.identity,b),"failed frame still counts later physical draw");
    check(capture.stats().physical==2 && capture.stats().unsupported==2 && !capture.finish(2),"failed census never repaired by subset");
    check(capture.arm(frame,backend,width,height),"unresolved fixture");
    check(capture.observe()==1 && capture.observe()==2,"unresolved previous observation detected");
    check(!capture.finish(2) && capture.stats().unsupported==1,"unresolved source cannot certify");
    check(capture.arm(frame,backend,width,height),"serial fixture");
    check(capture.observe()==1 && !capture.append(2,0x1001,b.identity,b) && !capture.finish(1),"foreign physical serial reject");
    check(capture.arm(frame,backend,width,height),"census mismatch fixture");
    check(capture.observe()==1 && capture.append(1,0x1001,b.identity,b) && !capture.finish(2),"external exact census mismatch reject");
    check(capture.arm(frame,backend,width,height),"draw bound fixture");
    for(unsigned at=1;at<=Frame::maxDraws+1;++at) {
        check(capture.observe()==at,"physical bound counts actual source");
        const bool appended=capture.append(at,0x1001,b.identity,b);
        check(appended==(at<=Frame::maxDraws),"bounded owned frame does not truncate silently");
    }
    check(!capture.finish(Frame::maxDraws+1) && capture.stats().owned==Frame::maxDraws,"overflow census fails whole frame");
}

static void deferredSources() {
    Capture capture; auto warm=draw(12,52);
    Frame untouched; untouched.frame=9999;
    check(capture.arm(frame,backend,width,height),"cold-then-warm census arm");
    check(capture.observe()==1 && capture.deferSource(1),"one admitted source preparation resolves its exact observed draw");
    check(capture.stats().physical==1 && capture.stats().missing==1 && capture.stats().owned==0 &&
        capture.stats().unsupported==0 && capture.diagnostic()=="impostor-main-native-cache-preparing",
        "preparing records missing without inventing an image or unsupported draw");
    check(!capture.take(untouched) && untouched.frame==9999,"preparing census cannot publish before finalization");
    check(capture.observe()==2 && capture.append(2,0x1002,warm.identity,warm),
        "valid later warm draw is owned after a deferred cold draw");
    check(capture.stats().physical==2 && capture.stats().missing==1 && capture.stats().owned==1 &&
        capture.stats().unsupported==0,"mixed census distinguishes the real missing source from later supported ownership");
    check(!capture.finish(2) && !capture.stats().complete && !capture.take(untouched) && untouched.frame==9999 &&
        capture.diagnostic()=="impostor-main-native-cache-preparing",
        "resolved missing-only census stays incomplete and never publishes its supported subset");
    check(capture.arm(frame+1,backend,width,height),"fresh retry clears only prior frame preparation accounting");
    const auto cold=draw(11,53);
    check(capture.observe()==1 && capture.append(1,0x1001,cold.identity,cold) &&
        capture.observe()==2 && capture.append(2,0x1002,warm.identity,warm) && capture.finish(2),
        "later complete retry owns both exact retired native leases");
    Frame complete;
    check(capture.stats().missing==0 && capture.stats().unsupported==0 && capture.diagnostic().empty() &&
        capture.take(complete) && complete.valid() && complete.draws.size()==2 &&
        complete.draws[0].identity.avatar==11 && complete.draws[1].identity.avatar==12,
        "fresh successful retry publishes the complete actual physical order with no preparing residue");

    check(capture.arm(frame,backend,width,height),"warm-before-cold census arm");
    check(capture.observe()==1 && capture.append(1,0x1002,warm.identity,warm) &&
        capture.observe()==2 && capture.deferSource(2) &&
        capture.observe()==3 && capture.append(3,0x1002,warm.identity,warm),
        "preparation between warm draws preserves both later and earlier supported ownership");
    check(!capture.finish(3) && capture.stats().owned==2 && capture.stats().missing==1 &&
        capture.stats().unsupported==0 && !capture.take(untouched),"a middle missing draw still prevents any partial image");

    check(capture.arm(frame,backend,width,height),"duplicate deferral serial fixture");
    check(capture.observe()==1 && capture.deferSource(1) && !capture.deferSource(1),
        "the same physical serial cannot defer its source twice");
    check(capture.stats().missing==1 && capture.diagnostic()=="impostor-main-defer-source-serial" &&
        !capture.finish(1) && !capture.take(untouched),"duplicate deferral is a real error and cannot look like preparation");

    check(capture.arm(frame,backend,width,height),"foreign deferral serial fixture");
    check(capture.observe()==1 && !capture.deferSource(2) && capture.stats().missing==0 &&
        !capture.finish(1) && capture.diagnostic()=="impostor-main-defer-source-serial",
        "foreign deferral cannot resolve or charge another observed draw");

    check(capture.arm(frame,backend,width,height),"preparing then unsupported fixture");
    check(capture.observe()==1 && capture.deferSource(1) && capture.observe()==2 &&
        !capture.reject(2,"unsupported-following-program"),"actual unsupported draw after preparation remains a rejection");
    check(capture.diagnostic()=="unsupported-following-program" && capture.stats().unsupported==1 &&
        capture.stats().missing==1 && !capture.finish(2) && !capture.take(untouched),
        "real unsupported cause replaces provisional preparation and cannot be retried as a missing-only frame");

    check(capture.arm(frame,backend,width,height),"unsupported before preparing fixture");
    check(capture.observe()==1 && !capture.reject(1,"unsupported-first-program") &&
        capture.observe()==2 && !capture.deferSource(2),"deferral cannot clear an existing unsupported-frame failure");
    check(capture.diagnostic()=="unsupported-first-program" && capture.stats().unsupported==1 &&
        capture.stats().missing==1 && !capture.finish(2),"prior hard failure remains authoritative despite later missing source");

    check(capture.arm(frame,backend,width,height),"preparing external census mismatch fixture");
    check(capture.observe()==1 && capture.deferSource(1) && !capture.finish(2) &&
        capture.diagnostic()=="impostor-main-incomplete-census" && !capture.take(untouched),
        "preparation cannot hide a mismatched external physical census");
    check(!capture.deferSource(1) && capture.stats().missing==1,
        "finalized frame cannot accept another source deferral");
}

struct Uniform { std::string name; unsigned type; int count=1; };
struct Mock {
    std::vector<Uniform> uniforms{{"modelview_projection_matrix",0x8b5c,1},{"texture_matrix0",0x8b5c,1},
        {"minimum_alpha",0x1406,1},{"diffuseMap",0x8b5e,1},{"specularMap",0x8b5e,1},{"normalMap",0x8b5e,1}};
    std::array<float,16> mvp=identity,uv=identity; float cutoff=.13f;
    int current=77,linked=1,capacity=64,missingLocation=-1,queryErrorLocation=-1;
    unsigned error=0,floatReads=0,metadataReads=0,active=0x84c7,restores=0;
    int maxUnits=16,selectedSampler=0,wrongBindingPlane=-1,wrongMetadataField=-1,wrongMetadataTexture=-1;
    std::array<int,3> units{{1,2,3}};
    std::array<int,4> viewport{{0,0,static_cast<int>(width),static_cast<int>(height)}},scissor{{0,0,static_cast<int>(width),static_cast<int>(height)}};
    std::array<double,2> range{{0,1}}; std::array<int,2> polygon{{0x1b02,0x1b02}};
    int depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901,clipOrigin=0x8ca1,clipMode=0x935e,profile=1;
    bool depthWrite=true; std::set<unsigned> enabled{{0x0b71,0x0b44}},indexed;
    std::array<std::uint8_t,4> masks{{7,15,3,0}};
};
static Mock* mock=nullptr;
static void getInteger(unsigned name,int* output) {
    switch(name) {
    case 0x8b8d:*output=mock->current;break; case 0x0b74:*output=mock->depthFunction;break;
    case 0x0b45:*output=mock->cullFace;break; case 0x0b46:*output=mock->frontFace;break;
    case 0x935c:*output=mock->clipOrigin;break; case 0x935d:*output=mock->clipMode;break;
    case 0x9126:*output=mock->profile;break; case 0x84e0:*output=static_cast<int>(mock->active);break;
    case 0x8b4d:*output=mock->maxUnits;break;
    case 0x0b40:std::copy(mock->polygon.begin(),mock->polygon.end(),output);break;
    case 0x0ba2:std::copy(mock->viewport.begin(),mock->viewport.end(),output);break;
    case 0x0c10:std::copy(mock->scissor.begin(),mock->scissor.end(),output);break;
    case 0x8919:*output=mock->selectedSampler;break;
    case 0x8069: {
        *output=0;
        for(unsigned plane=0;plane<3;++plane) if(mock->active==0x84c0+static_cast<unsigned>(mock->units[plane]))
            *output=static_cast<int>(sourceTextures[plane])+(mock->wrongBindingPlane==static_cast<int>(plane)?1:0);
        break;
    }
    default:*output=0;break;
    }
}
static void getProgram(unsigned,unsigned name,int* output) {
    if(name==0x8b82) *output=mock->linked;
    else if(name==0x8b86) *output=static_cast<int>(mock->uniforms.size());
    else *output=mock->capacity;
}
static void activeUniform(unsigned,unsigned at,int capacity,int* length,int* count,unsigned* type,char* output) {
    const auto& uniform=mock->uniforms.at(at); *length=static_cast<int>(uniform.name.size()); *count=uniform.count; *type=uniform.type;
    if(capacity>*length) std::memcpy(output,uniform.name.c_str(),uniform.name.size()+1);
}
static int location(unsigned,const char* name) {
    for(unsigned at=0;at<mock->uniforms.size();++at) if(mock->uniforms[at].name==name) return mock->missingLocation==static_cast<int>(at)?-1:static_cast<int>(at);
    return -1;
}
static void uniformFloat(unsigned,int at,float* output) {
    ++mock->floatReads;
    if(at==mock->queryErrorLocation) mock->error=0x0502;
    if(at==0) std::copy(mock->mvp.begin(),mock->mvp.end(),output);
    if(at==1) std::copy(mock->uv.begin(),mock->uv.end(),output);
    if(at==2) *output=mock->cutoff;
}
static void uniformInteger(unsigned,int at,int* output) { *output=mock->units.at(static_cast<std::size_t>(at-3)); }
static void getDouble(unsigned,double* output) { std::copy(mock->range.begin(),mock->range.end(),output); }
static void getBoolean(unsigned,unsigned char* output) { *output=mock->depthWrite?1:0; }
static void getBooleanIndexed(unsigned,unsigned plane,unsigned char* output) {
    for(unsigned lane=0;lane<4;++lane) output[lane]=(mock->masks[plane]&(1u<<lane))?1:0;
}
static unsigned char enabled(unsigned name) { return mock->enabled.count(name)?1:0; }
static unsigned char enabledIndexed(unsigned name,unsigned plane) { return mock->indexed.count(name+plane)?1:0; }
static void activeTexture(unsigned unit) { mock->active=unit; if(unit==0x84c7) ++mock->restores; }
static void textureMetadata(unsigned texture,unsigned name,int* output) {
    ++mock->metadataReads;
    const std::array<unsigned,10> names{{0x2801,0x2800,0x2802,0x2803,0x8e42,0x8e43,0x8e44,0x8e45,0x813c,0x884c}};
    const std::array<int,10> values{{texture==101?0x2600:0x2601,texture==101?0x2600:0x2601,
        0x8370,0x8370,0x1903,0x1904,0x1905,0x1906,0,0}};
    *output=0;
    for(unsigned at=0;at<names.size();++at) if(names[at]==name) *output=values[at]+(
        mock->wrongMetadataField==static_cast<int>(at) && mock->wrongMetadataTexture==static_cast<int>(texture)?1:0);
}
static unsigned getError() { const auto value=mock->error; mock->error=0; return value; }
struct Api {
    decltype(&getInteger) glGetIntegerv=&getInteger; decltype(&getProgram) glGetProgramiv=&getProgram;
    decltype(&activeUniform) glGetActiveUniform=&activeUniform; decltype(&location) glGetUniformLocation=&location;
    decltype(&uniformFloat) glGetUniformfv=&uniformFloat; decltype(&uniformInteger) glGetUniformiv=&uniformInteger;
    decltype(&getDouble) glGetDoublev=&getDouble; decltype(&getBoolean) glGetBooleanv=&getBoolean;
    decltype(&getBooleanIndexed) glGetBooleani_v=&getBooleanIndexed; decltype(&enabled) glIsEnabled=&enabled;
    decltype(&enabledIndexed) glIsEnabledi=&enabledIndexed; decltype(&activeTexture) glActiveTexture=&activeTexture;
    decltype(&textureMetadata) glGetTextureParameteriv=&textureMetadata; decltype(&getError) glGetError=&getError;
};
static void observer() {
    Mock state; mock=&state; Api api; std::string diagnostic; ImpostorBillboardDraw observed;
    state.mvp[12]=.25f; state.mvp[14]=-.75f; state.uv[12]=.17f; state.uv[13]=.31f;
    check(captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic,true),"strict actual source state accepted");
    check(observed.modelViewProjection==treeClipFromOpenGL(state.mvp) && observed.textureMatrix==treeMatrixFromOpenGL(state.uv),"MVP depth conversion and UV transpose exact");
    check(observed.state.minimumAlpha==.13f && observed.state.colorWriteMasks==state.masks && observed.state.depthWrite,"cutoff and all MRT masks exact");
    check(state.active==0x84c7 && state.restores==1 && state.floatReads==3 && state.metadataReads==30,"only matrices/raster/sampler metadata read active unit restored");
    const auto accepted=observed;
    for(unsigned field=0;field<6;++field) {
        for(unsigned variant=0;variant<4;++variant) {
            state=Mock{}; mock=&state;
            if(variant==0) state.uniforms[field].type=0x8b52;
            if(variant==1) state.uniforms[field].count=2;
            if(variant==2) state.uniforms[field].name+="[0]";
            if(variant==3) state.missingLocation=static_cast<int>(field);
            check(!captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic),"typed reflection/missing location rejected");
            check(state.floatReads==0 && !diagnostic.empty(),"reflection rejected before float write or metadata query");
            check(observed.modelViewProjection==accepted.modelViewProjection && observed.state.minimumAlpha==accepted.state.minimumAlpha,"failed observer leaves caller state intact");
        }
    }
    for(unsigned variant=0;variant<31;++variant) {
        state=Mock{}; mock=&state;
        switch(variant) {
        case 0:state.current=76;break; case 1:state.linked=0;break; case 2:state.capacity=4097;break;
        case 3:state.mvp[5]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 4:state.uv[6]=(std::numeric_limits<float>::infinity)();break;
        case 5:state.cutoff=-1;break; case 6:state.queryErrorLocation=1;break;
        case 7:state.indexed.insert(0x0be2);break; case 8:state.indexed.insert(0x0be2+3);break;
        case 9:state.range[0]=.1;break; case 10:state.clipOrigin=0x8ca2;break; case 11:state.clipMode=0x935f;break;
        case 12:state.enabled.insert(0x0bf2);break; case 13:state.enabled.insert(0x0b90);break;
        case 14:state.enabled.insert(0x8037);break; case 15:state.enabled.insert(0x864f);break;
        case 16:state.enabled.insert(0x8c89);break; case 17:state.enabled.insert(0x3000+7);break;
        case 18:state.polygon[0]=0x1b01;break; case 19:state.viewport[0]=1;break; case 20:state.viewport[2]--;break;
        case 21:state.indexed.insert(0x0c11);state.scissor[2]--;break;
        case 22:state.maxUnits=0;break; case 23:state.units[2]=17;break;
        case 24:state.selectedSampler=4;break; case 25:state.wrongBindingPlane=1;break;
        case 26:state.wrongMetadataTexture=101;state.wrongMetadataField=0;break;
        case 27:state.wrongMetadataTexture=102;state.wrongMetadataField=3;break;
        case 28:state.wrongMetadataTexture=103;state.wrongMetadataField=4;break;
        case 29:state.depthFunction=0;break; case 30:state.cullFace=0x0408;break;
        }
        check(!captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic,true),"unsupported live source state fail explicit");
        check(!diagnostic.empty() && state.active==0x84c7,"failure reason with restored active binding");
    }
    for(unsigned plane=0;plane<3;++plane) for(unsigned field=0;field<10;++field) {
        state=Mock{};mock=&state;state.wrongMetadataTexture=static_cast<int>(sourceTextures[plane]);state.wrongMetadataField=static_cast<int>(field);
        check(!captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic) && state.active==0x84c7,
            "each source sampler metadata lane supported contract required and restore on failure");
    }
    state=Mock{};mock=&state; state.depthWrite=false;state.enabled.erase(0x0b71);state.enabled.erase(0x0b44);
    state.indexed.insert(0x0c11);state.scissor={{-1,-2,66,51}};
    check(captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic) &&
        !observed.state.depthWrite && !observed.state.depthTest && !observed.state.cullEnabled,"source disabled depth/cull and full-covering scissor preserved");
    api.glGetUniformfv=nullptr;
    check(!captureImpostorMainDrawState(api,77,sourceTextures,width,height,observed,diagnostic),"missing entry point explicit");
}
}
int main() {
    try {
        impostor_main_capture_test::validationDiagnostics();
        impostor_main_capture_test::collector(); impostor_main_capture_test::deferredSources(); impostor_main_capture_test::observer();
        std::cout<<"PASS impostor-main-capture CPU checks="<<impostor_main_capture_test::checks
            <<" nativeDevices=0 GLContexts=0 GLAtlasPixelReads=0 GPUWaits=0\n"; return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL impostor-main-capture "<<error.what()<<"\n"; return 1; }
}
