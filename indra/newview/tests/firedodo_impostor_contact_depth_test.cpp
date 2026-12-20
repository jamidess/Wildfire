// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_contact_depth.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace impostor_contact_depth_test
{
using firedodo_native::ImpostorContactDepthScope;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock
{
    int current=71,framebuffer=17,readFramebuffer=23,maxUnits=16,unit=3,location=4;
    int linked=1,uniformCount=1,uniformCapacity=64,uniformType=0x8b5e,uniformSize=1;
    int sourceType=0x1702,sourceDepth=29,sourceLevel=0,sourceLayered=0,colorType=0x1702,color=31;
    int width=128,height=64,format=0x81a6,sampler=0;
    int colorLevel=0,colorLayered=0,colorFormat=0x8058,colorWidthDelta=0;
    std::array<int,4> colorBits{{8,8,8,8}};
    unsigned status=0x8cd5,error=0,active=0x84c7,nextTexture=101;
    std::array<int,4> viewport{{0,0,128,64}};
    std::array<unsigned,16> bindings{};
    std::array<unsigned,4> drawBuffers{{0x8ce0,0,0x8ce2,0}};
    std::string uniformName="depthMap";
    unsigned queries=0,creates=0,storage=0,parameters=0,copies=0,deletes=0,binds=0,activeCalls=0;
    unsigned failedQuery=0;
    bool failCopy=false,failStorage=false;
    std::set<unsigned> failedBinds;
    std::set<unsigned> failedActiveCalls;
    std::map<unsigned,int> imageRevision;
    std::vector<unsigned> copiedSources,copiedDestinations;
    std::map<unsigned,int> configured;
    std::function<void(unsigned,int*)> glGetIntegerv;
    std::function<unsigned()> glGetError;
    std::function<void(unsigned,unsigned,int*)> glGetProgramiv;
    std::function<void(unsigned,unsigned,int,int*,int*,unsigned*,char*)> glGetActiveUniform;
    std::function<int(unsigned,const char*)> glGetUniformLocation;
    std::function<void(unsigned,int,int*)> glGetUniformiv;
    std::function<void(unsigned)> glActiveTexture;
    std::function<void(unsigned,unsigned)> glBindTexture;
    std::function<void(unsigned,unsigned,unsigned,int*)> glGetNamedFramebufferAttachmentParameteriv;
    std::function<unsigned(unsigned,unsigned)> glCheckNamedFramebufferStatus;
    std::function<void(unsigned,int,unsigned,int*)> glGetTextureLevelParameteriv;
    std::function<void(unsigned,int,unsigned*)> glCreateTextures;
    std::function<void(unsigned,int,unsigned,int,int)> glTextureStorage2D;
    std::function<void(unsigned,unsigned,int)> glTextureParameteri;
    std::function<void(unsigned,unsigned,int,int,int,int,unsigned,unsigned,int,int,int,int,int,int,int)> glCopyImageSubData;
    std::function<void(int,const unsigned*)> glDeleteTextures;
    Mock() {
        for(unsigned at=0;at<bindings.size();++at) bindings[at]=200+at;
        imageRevision[static_cast<unsigned>(sourceDepth)]=1;
        glGetIntegerv=[this](unsigned name,int* output) {
            ++queries; if(name==failedQuery) { error=0x502; return; }
            switch(name) {
            case 0x8b8d:*output=current;break; case 0x8ca6:*output=framebuffer;break;
            case 0x8caa:*output=readFramebuffer;break; case 0x0ba2:std::copy(viewport.begin(),viewport.end(),output);break;
            case 0x84e0:*output=static_cast<int>(active);break; case 0x8b4d:*output=maxUnits;break;
            case 0x8069:*output=static_cast<int>(bindings.at(active-0x84c0));break;
            case 0x8919:*output=sampler;break; default:error=0x500;break;
            }
        };
        glGetError=[this]() { const unsigned value=error; error=0; return value; };
        glGetProgramiv=[this](unsigned,unsigned name,int* output) {
            *output=name==0x8b82?linked:name==0x8b86?uniformCount:uniformCapacity;
        };
        glGetActiveUniform=[this](unsigned,unsigned,int capacity,int* length,int* size,unsigned* type,char* name) {
            *length=static_cast<int>(uniformName.size()); *size=uniformSize; *type=static_cast<unsigned>(uniformType);
            if(*length<capacity) std::memcpy(name,uniformName.c_str(),uniformName.size()+1);
        };
        glGetUniformLocation=[this](unsigned,const char* name) { return std::strcmp(name,"depthMap")==0?location:-1; };
        glGetUniformiv=[this](unsigned,int,int* output) { *output=unit; };
        glActiveTexture=[this](unsigned selected) {
            ++activeCalls; if(failedActiveCalls.count(activeCalls)) { error=0x502; return; } active=selected;
        };
        glBindTexture=[this](unsigned target,unsigned texture) {
            ++binds; if(failedBinds.count(binds)) { error=0x502; return; }
            if(target!=0x0de1) { error=0x500; return; } bindings.at(active-0x84c0)=texture;
        };
        glGetNamedFramebufferAttachmentParameteriv=[this](unsigned target,unsigned attachment,unsigned field,int* output) {
            if(target!=static_cast<unsigned>(framebuffer)) { error=0x502; return; }
            if(attachment==0x8d00) {
                *output=field==0x8cd0?sourceType:field==0x8cd1?sourceDepth:field==0x8cd2?sourceLevel:sourceLayered;
            } else if(attachment==0x8ce0) *output=field==0x8cd0?colorType:field==0x8cd1?color:field==0x8cd2?colorLevel:colorLayered;
            else error=0x500;
        };
        glCheckNamedFramebufferStatus=[this](unsigned,unsigned) { return status; };
        glGetTextureLevelParameteriv=[this](unsigned texture,int level,unsigned field,int* output) {
            if(level!=0) { error=0x502; return; }
            if(texture==static_cast<unsigned>(sourceDepth)) {
                *output=field==0x1000?width:field==0x1001?height:format; return;
            }
            if(texture!=static_cast<unsigned>(color)) { error=0x502; return; }
            if(field>=0x805c&&field<=0x805f) *output=colorBits[field-0x805c];
            else *output=field==0x1000?width+colorWidthDelta:field==0x1001?height:colorFormat;
        };
        glCreateTextures=[this](unsigned target,int count,unsigned* output) {
            ++creates; if(target!=0x0de1 || count!=1) { error=0x502; return; } *output=nextTexture++;
        };
        glTextureStorage2D=[this](unsigned,int levels,unsigned storageFormat,int w,int h) {
            ++storage; if(failStorage || levels!=1 || storageFormat!=0x81a6 || w!=width || h!=height) error=0x502;
        };
        glTextureParameteri=[this](unsigned,unsigned name,int value) { ++parameters; configured[name]=value; };
        glCopyImageSubData=[this](unsigned source,unsigned sourceTarget,int sourceMip,int sx,int sy,int sz,
            unsigned destination,unsigned destinationTarget,int destinationMip,int dx,int dy,int dz,int w,int h,int d) {
            ++copies; copiedSources.push_back(source); copiedDestinations.push_back(destination);
            if(failCopy || source!=static_cast<unsigned>(sourceDepth) || source==destination ||
               sourceTarget!=0x0de1 || destinationTarget!=0x0de1 || sourceMip || destinationMip ||
               sx || sy || sz || dx || dy || dz || w!=width || h!=height || d!=1) { error=0x502; return; }
            imageRevision[destination]=imageRevision[source];
        };
        glDeleteTextures=[this](int count,const unsigned* textures) {
            if(count!=1 || !textures || !*textures) { error=0x502; return; }
            ++deletes; imageRevision.erase(*textures);
        };
    }
};
static void reject(const std::function<void(Mock&)>& mutate,const char* label) {
    Mock api; mutate(api); const auto bindings=api.bindings; const auto draw=api.drawBuffers;
    const unsigned active=api.active; const auto viewport=api.viewport;
    const int framebuffer=api.framebuffer,read=api.readFramebuffer;
    ImpostorContactDepthScope scope;
    check(!scope.begin(api,71,9,0) && !scope.active() && !scope.readyForDraw() && !scope.proof().valid() &&
        api.copies==0 && api.bindings==bindings && api.active==active && api.drawBuffers==draw &&
        api.viewport==viewport && api.framebuffer==framebuffer && api.readFramebuffer==read &&
        std::strlen(scope.diagnostic())>0,label);
}
static void run() {
    Mock api; ImpostorContactDepthScope scope;
    const auto original=api.bindings; const auto draw=api.drawBuffers; const auto viewport=api.viewport;
    check(scope.begin(api,71,9,0) && scope.readyForDraw() && scope.active(),"first atlas contact snapshot begins");
    const auto first=scope.proof();
    check(first.valid() && first.frame==9 && first.pass==0 && first.epoch==1 && first.program==71 &&
        first.sourceFramebuffer==17 && first.sourceDepth==29 && first.snapshotDepth==101 && first.width==128 && first.height==64,
        "proof binds exact source frame/pass/program/FBO/D24 image and new immutable snapshot");
    check(api.copies==1 && api.creates==1 && api.storage==1 && api.copiedSources[0]==29 &&
        api.copiedDestinations[0]==101 && api.imageRevision[101]==1 && api.bindings[3]==101 && api.active==0x84c7,
        "GPU-only copy selects snapshot on actual linked depthMap unit and restores prior active unit");
    check(api.configured[0x2801]==0x2600 && api.configured[0x2800]==0x2600 && api.configured[0x2802]==0x812f &&
        api.configured[0x2803]==0x812f && api.configured[0x813c]==0 && api.configured[0x813d]==0 && api.configured[0x884c]==0,
        "snapshot is single-level point/clamp ordinary depth sampling without comparison");
    check(api.framebuffer==17 && api.readFramebuffer==23 && api.viewport==viewport && api.drawBuffers==draw &&
        api.sourceDepth==29 && api.color==31,"snapshot never changes framebuffer viewport source attachments or color routing");
    api.imageRevision[29]=2;
    check(api.imageRevision[101]==1,"source writes after snapshot cannot affect that invocation input");
    const auto copies=api.copies,queries=api.queries;
    check(!scope.begin(api,71,9,1) && scope.proof().epoch==first.epoch && api.copies==copies && api.queries==queries,
        "reentrant invocation cannot replace active immutable snapshot");
    api.active=0x84c5;
    check(scope.end(api) && !scope.active() && !scope.proof().valid() && api.bindings==original && api.active==0x84c5,
        "end restores depth binding exactly while preserving the draw final active unit");
    check(scope.begin(api,71,9,1) && scope.proof().pass==1 && scope.proof().epoch==2 &&
        scope.proof().snapshotDepth==101 && api.creates==1 && api.copies==2 && api.imageRevision[101]==2,
        "second invocation reuses bounded allocation but copies updated source depth again");
    check(scope.end(api) && scope.release(api) && api.deletes==1,"retired scope reset deletes one owned scratch texture");
    check(scope.release(api) && api.deletes==1,"repeated reset is idempotent");
    check(!scope.end(api),"inactive end rejects");

    for(int extent:{1,512}) { Mock edge; edge.width=edge.height=extent; edge.viewport={{0,0,extent,extent}};
        ImpostorContactDepthScope bounded;
        check(bounded.begin(edge,71,9,0) && bounded.proof().width==static_cast<unsigned>(extent) && bounded.end(edge) && bounded.release(edge),
            "source size boundaries preserve exact extent");
    }
    Mock resize; ImpostorContactDepthScope resized;
    check(resized.begin(resize,71,10,0) && resized.end(resize),"resize fixture creates first snapshot");
    resize.width=256; resize.height=512; resize.viewport={{0,0,256,512}};
    check(resized.begin(resize,71,11,0) && resized.proof().epoch==2 && resized.proof().snapshotDepth==102 &&
        resized.proof().width==256 && resized.proof().height==512 && resize.creates==2 && resize.deletes==1 &&
        resized.end(resize) && resized.release(resize),"extent change releases old scratch before allocating exact bounded replacement");

    reject([](Mock& a){a.current=72;},"wrong current program rejects before copy");
    reject([](Mock& a){a.framebuffer=0;},"default draw framebuffer rejects");
    reject([](Mock& a){a.viewport[0]=1;},"offset atlas viewport rejects");
    reject([](Mock& a){a.viewport[2]=513;},"oversized atlas viewport rejects");
    reject([](Mock& a){a.viewport[3]=0;},"zero atlas viewport rejects");
    reject([](Mock& a){a.linked=0;},"unlinked source program rejects");
    reject([](Mock& a){a.uniformCount=0;},"missing reflection rejects");
    reject([](Mock& a){a.uniformCapacity=4097;},"unbounded reflection allocation rejects");
    reject([](Mock& a){a.uniformType=0x8b62;},"comparison depth sampler type rejects");
    reject([](Mock& a){a.uniformSize=2;},"array depth sampler count rejects");
    reject([](Mock& a){a.uniformCount=2;},"duplicate linked depth sampler metadata rejects before payload read");
    reject([](Mock& a){a.uniformName="depthMap[0]";},"indexed depth sampler rejects");
    reject([](Mock& a){a.uniformName="otherMap";},"inactive optimized-away depth sampler rejects");
    reject([](Mock& a){a.location=-1;},"invalid depth sampler location rejects");
    reject([](Mock& a){a.unit=-1;},"negative depth unit rejects");
    reject([](Mock& a){a.unit=16;},"out of range depth unit rejects");
    reject([](Mock& a){a.sourceType=0x8d41;},"renderbuffer depth cannot be copied as a 2D image");
    reject([](Mock& a){a.sourceDepth=0;},"missing source depth rejects");
    reject([](Mock& a){a.sourceLevel=1;},"nonzero source level rejects");
    reject([](Mock& a){a.sourceLayered=1;},"layered source attachment rejects");
    reject([](Mock& a){a.colorType=0;},"missing destination color attachment rejects");
    reject([](Mock& a){a.colorLevel=1;},"nonzero source color level rejects");
    reject([](Mock& a){a.colorLayered=1;},"layered source color rejects");
    reject([](Mock& a){a.colorFormat=0x881a;},"floating color is not source RGBA8 atlas");
    reject([](Mock& a){a.colorWidthDelta=1;},"color extent mismatch rejects");
    for(unsigned lane=0;lane<4;++lane) reject([lane](Mock& a){a.colorBits[lane]=16;},
        "source color channels must all have exactly eight bits");
    { Mock unsized;unsized.colorFormat=0x1908;ImpostorContactDepthScope admitted;
      check(admitted.begin(unsized,71,9,0)&&admitted.end(unsized)&&admitted.release(unsized),
        "actual LLRenderTarget unsized RGBA with four8bit channels admits like sized RGBA8"); }
    reject([](Mock& a){a.color=a.sourceDepth;},"depth/color image alias rejects");
    reject([](Mock& a){a.status=0x8cd6;},"incomplete source FBO rejects");
    reject([](Mock& a){a.width=127;},"actual depth extent mismatch rejects");
    reject([](Mock& a){a.format=0x8cac;},"floating depth input rejects D24-specific source contract");
    reject([](Mock& a){a.sampler=19;},"external sampler object cannot override point/clamp snapshot semantics");
    reject([](Mock& a){a.bindings[3]=0;},"missing original depth binding rejects");
    reject([](Mock& a){a.error=0x502;},"preexisting GL error rejects before mutations");
    for(unsigned name:{0x8b8du,0x8ca6u,0x8caau,0x0ba2u,0x84e0u,0x8b4du,0x8069u,0x8919u})
        reject([name](Mock& a){a.failedQuery=name;},"target/sampler query error rejects and preserves GL state");
    reject([](Mock& a){a.glCopyImageSubData={};},"missing GPU image-copy entry rejects");
    reject([](Mock& a){a.glCreateTextures={};},"missing DSA allocation entry rejects");
    reject([](Mock& a){a.glGetActiveUniform={};},"missing linked type reflection rejects");

    Mock badGeneration; ImpostorContactDepthScope invalid;
    check(!invalid.begin(badGeneration,0,9,0) && !invalid.begin(badGeneration,71,UINT64_MAX,0) &&
        !invalid.begin(badGeneration,71,9,2) && badGeneration.queries==0 && badGeneration.creates==0,
        "invalid program source-frame and invocation index reject before any GL access");
    Mock highNames; highNames.current=-71; highNames.framebuffer=-17; highNames.readFramebuffer=-23;
    highNames.sourceDepth=-29; highNames.color=-31; highNames.bindings[3]=0xffffff21u;
    highNames.imageRevision[static_cast<unsigned>(highNames.sourceDepth)]=3;
    const auto highBindings=highNames.bindings; ImpostorContactDepthScope unsignedNames;
    check(unsignedNames.begin(highNames,static_cast<unsigned>(highNames.current),9,0) &&
        unsignedNames.proof().sourceFramebuffer==static_cast<unsigned>(highNames.framebuffer) &&
        unsignedNames.proof().sourceDepth==static_cast<unsigned>(highNames.sourceDepth) &&
        unsignedNames.end(highNames) && highNames.bindings==highBindings && unsignedNames.release(highNames),
        "high-bit GL object names preserve unsigned bits through signed GL state queries");
    Mock activeQueryFailure; activeQueryFailure.failedActiveCalls={1};
    const auto activeQueryBindings=activeQueryFailure.bindings; ImpostorContactDepthScope activeQuery;
    check(!activeQuery.begin(activeQueryFailure,71,9,0) && !activeQuery.active() &&
        activeQueryFailure.active==0x84c7 && activeQueryFailure.bindings==activeQueryBindings && activeQueryFailure.copies==0,
        "failed unit selection before queries restores active unit without copying or changing another binding");
    Mock activeRestoreFailure; activeRestoreFailure.failedActiveCalls={2};
    const auto activeRestoreBindings=activeRestoreFailure.bindings; ImpostorContactDepthScope activeRestore;
    check(!activeRestore.begin(activeRestoreFailure,71,9,0) && activeRestore.active() &&
        !activeRestore.readyForDraw() && !activeRestore.proof().valid() && activeRestoreFailure.copies==0,
        "failed preflight active-unit rollback retains recovery ticket without authorizing any image copy");
    check(activeRestore.end(activeRestoreFailure) && activeRestoreFailure.active==0x84c7 &&
        activeRestoreFailure.bindings==activeRestoreBindings && activeRestore.release(activeRestoreFailure),
        "explicit preflight rollback retry restores original active unit and untouched bindings");
    Mock activeBindFailure; activeBindFailure.failedActiveCalls={3};
    const auto activeBindBindings=activeBindFailure.bindings; ImpostorContactDepthScope activeBind;
    check(!activeBind.begin(activeBindFailure,71,9,0) && !activeBind.active() && activeBindFailure.binds==0 &&
        activeBindFailure.bindings==activeBindBindings && activeBindFailure.active==0x84c7 && activeBind.release(activeBindFailure),
        "failed snapshot-unit selection never binds private image onto the previous active unit");

    Mock failedCopy; failedCopy.failCopy=true; const auto copyBindings=failedCopy.bindings;
    ImpostorContactDepthScope failed;
    check(!failed.begin(failedCopy,71,12,0) && !failed.active() && !failed.proof().valid() && failedCopy.copies==1 &&
        failedCopy.binds==0 && failedCopy.bindings==copyBindings && failedCopy.active==0x84c7,
        "failed GPU copy never binds unproduced scratch or authorizes source draw");
    failedCopy.failCopy=false;
    check(failed.begin(failedCopy,71,12,0) && failedCopy.creates==1 && failedCopy.copies==2 && failed.end(failedCopy) && failed.release(failedCopy),
        "corrected copy retry reuses valid bounded storage and creates a fresh proof");
    Mock failedStorage; failedStorage.failStorage=true; ImpostorContactDepthScope allocation;
    check(!allocation.begin(failedStorage,71,13,0) && !allocation.active() && failedStorage.deletes==1 && failedStorage.copies==0,
        "failed immutable storage deletes owned allocation before refusing");
    failedStorage.failStorage=false;
    check(allocation.begin(failedStorage,71,13,0) && failedStorage.creates==2 && allocation.end(failedStorage) && allocation.release(failedStorage),
        "storage failure does not poison later valid allocation");
    Mock bindFailure; bindFailure.failedBinds={1}; const auto beforeBind=bindFailure.bindings;
    ImpostorContactDepthScope bind;
    check(!bind.begin(bindFailure,71,14,0) && !bind.active() && !bind.proof().valid() && bindFailure.bindings==beforeBind && bindFailure.binds==2,
        "failed snapshot bind restores prior exact binding before returning failure");
    check(bind.release(bindFailure),"failed bind scratch remains explicitly releasable");
    Mock restoreFailure; const auto restoreBindings=restoreFailure.bindings; ImpostorContactDepthScope restoring;
    check(restoring.begin(restoreFailure,71,15,0),"restore failure fixture begins"); restoreFailure.failedBinds={2};
    check(!restoring.end(restoreFailure) && restoring.active() && !restoring.readyForDraw() && !restoring.proof().valid(),
        "failed binding restoration revokes proof and retains recovery ticket");
    restoreFailure.failedBinds.clear();
    check(restoring.end(restoreFailure) && restoreFailure.bindings==restoreBindings && restoring.release(restoreFailure),
        "explicit end retry restores exact source state after failed restoration");
    Mock missingRestore; ImpostorContactDepthScope missing;
    check(missing.begin(missingRestore,71,15,0),"missing restore entry fixture begins");
    const auto bindingEntry=missingRestore.glBindTexture; missingRestore.glBindTexture={};
    check(!missing.end(missingRestore) && missing.active() && !missing.proof().valid(),
        "missing restore entry revokes proof but preserves recovery ticket");
    missingRestore.glBindTexture=bindingEntry;
    check(missing.end(missingRestore) && missing.release(missingRestore),"restored API entry permits precise cleanup retry");
    Mock unexpectedBinding; const auto unexpectedOriginal=unexpectedBinding.bindings; ImpostorContactDepthScope tampered;
    check(tampered.begin(unexpectedBinding,71,15,0),"binding mutation fixture begins"); unexpectedBinding.bindings[3]=777;
    check(!tampered.end(unexpectedBinding) && !tampered.active() && unexpectedBinding.bindings==unexpectedOriginal && tampered.release(unexpectedBinding),
        "draw-time depth input replacement fails proof and still restores original world binding");
    Mock changedTarget; const auto changedBindings=changedTarget.bindings; ImpostorContactDepthScope changed;
    check(changed.begin(changedTarget,71,16,0),"target mutation fixture begins"); changedTarget.viewport[2]=127;
    check(!changed.end(changedTarget) && !changed.active() && changedTarget.bindings==changedBindings &&
        std::strcmp(changed.diagnostic(),"impostor-contact-target-changed")==0 && changed.release(changedTarget),
        "changed viewport fails source proof while restoring texture binding before refusal");
    Mock feedback; ImpostorContactDepthScope alias;
    check(alias.begin(feedback,71,17,0) && alias.end(feedback),"feedback fixture creates owned scratch");
    feedback.sourceDepth=101; feedback.width=256; feedback.viewport[2]=256;
    const auto priorDeletes=feedback.deletes,priorCopies=feedback.copies;
    check(!alias.begin(feedback,71,18,0) && feedback.deletes==priorDeletes && feedback.copies==priorCopies && !alias.active(),
        "scratch attached as source rejects before size-change release can delete active source depth");
    feedback.sourceDepth=29; check(alias.release(feedback),"feedback fixture retains private ownership for explicit safe release");
    Mock releaseError; ImpostorContactDepthScope releaseRetry;
    check(releaseRetry.begin(releaseError,71,18,0) && releaseRetry.end(releaseError),
        "preexisting release error fixture owns valid scratch storage");
    const auto releaseDeletes=releaseError.deletes;
    releaseError.error=0x502;
    check(!releaseRetry.release(releaseError) && releaseError.deletes==releaseDeletes &&
        releaseError.imageRevision.count(101)==1 &&
        std::strcmp(releaseRetry.diagnostic(),"impostor-contact-preexisting-delete-error")==0,
        "preexisting caller error refuses deletion before it can invalidate retained storage name");
    check(releaseRetry.begin(releaseError,71,18,1) && releaseError.creates==1 &&
        releaseRetry.end(releaseError) && releaseRetry.release(releaseError) &&
        releaseError.deletes==releaseDeletes+1 && releaseError.imageRevision.count(101)==0,
        "error recovery reuses still-valid depth storage then releases it exactly once");
    Mock destroyed; ImpostorContactDepthScope context;
    check(context.begin(destroyed,71,19,0),"context teardown fixture begins");
    const auto destroys=destroyed.deletes,contextQueries=destroyed.queries;
    context.discardForDestroyedContext();
    check(!context.active() && !context.proof().valid() && destroyed.deletes==destroys && destroyed.queries==contextQueries,
        "already-destroyed context discards names without touching dead GL context");
    Mock noShadow; ImpostorContactDepthScope gated;
    const auto beginIfUsed=[&](bool impostor,bool sunShadow,bool contact) {
        return impostor && sunShadow && contact?gated.begin(noShadow,71,20,0):true;
    };
    check(beginIfUsed(false,true,true) && beginIfUsed(true,false,true) && beginIfUsed(true,true,false) &&
        noShadow.queries==0 && noShadow.creates==0 && noShadow.copies==0 && noShadow.binds==0,
        "main/no-shadow/contact-disabled gates issue no GL queries allocations or copies");
    std::cout<<"[PASS] Impostor contact depth CPU/mock="<<checks
        <<" GLContexts=0 devices=0 readbacks=0 waits=0 perInvocationCopy=1 mainQueries=0"<<std::endl;
}
}
int main() { impostor_contact_depth_test::run(); return 0; }
