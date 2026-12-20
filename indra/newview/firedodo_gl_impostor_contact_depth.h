// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace firedodo_native
{
// The custom contact ray marcher projects with the current impostor camera.
// Its depth input must therefore be a separate snapshot of that atlas, rather
// than the unrelated previous world depth or its actively written attachment.
struct ImpostorContactDepthProof
{
    std::uint64_t frame=0,epoch=0;
    std::uint32_t pass=0,program=0,sourceFramebuffer=0,sourceDepth=0,snapshotDepth=0,width=0,height=0;
    bool valid() const {
        return epoch && frame!=std::numeric_limits<std::uint64_t>::max() && pass<2 && program &&
            sourceFramebuffer && sourceDepth && snapshotDepth && sourceDepth!=snapshotDepth &&
            width && height && width<=512 && height<=512;
    }
};

// This helper changes one texture binding only. Allocation and the depth copy
// use DSA, preserving draw/read framebuffer, attachments, viewport and routing.
// Each begin makes a new GPU copy, including Post1 after Post0 depth writes.
// No GL depth pixels are mapped/read, no queue is waited and no setting changes.
class ImpostorContactDepthScope
{
    std::uint32_t mTexture=0,mWidth=0,mHeight=0;
    std::uint64_t mEpoch=0;
    int mUnit=-1,mPriorTexture=0;
    std::array<int,4> mViewport{};
    int mReadFramebuffer=0,mColor=0;
    bool mActive=false,mReady=false;
    bool mBindingPending=false;
    unsigned mRestoreActive=0;
    ImpostorContactDepthProof mProof;
    const char* mDiagnostic="";
    void clearScope() {
        mUnit=-1; mPriorTexture=0; mActive=mReady=mBindingPending=false; mRestoreActive=0; mProof={};
    }
    template<class Api> bool restoreBinding(Api& api,bool* expectedSnapshot=nullptr) {
        int original=static_cast<int>(mRestoreActive);
        if(!mRestoreActive) {
            api.glGetIntegerv(0x84e0,&original);
            if(api.glGetError()!=0 || original<0x84c0) return false;
        }
        mRestoreActive=static_cast<unsigned>(original);
        api.glActiveTexture(0x84c0+static_cast<unsigned>(mUnit));
        if(api.glGetError()!=0) {
            api.glActiveTexture(static_cast<unsigned>(original));
            if(api.glGetError()==0) mRestoreActive=0;
            return false;
        }
        if(expectedSnapshot) {
            int binding=0,sampler=-1;
            api.glGetIntegerv(0x8069,&binding); api.glGetIntegerv(0x8919,&sampler);
            *expectedSnapshot=api.glGetError()==0 && (!mBindingPending ||
                (static_cast<unsigned>(binding)==mTexture && sampler==0));
        }
        if(mBindingPending) api.glBindTexture(0x0de1,static_cast<unsigned>(mPriorTexture));
        const bool bound=api.glGetError()==0;
        api.glActiveTexture(static_cast<unsigned>(original));
        const bool active=api.glGetError()==0;
        if(active) mRestoreActive=0;
        return active && bound;
    }
public:
    bool active() const { return mActive; }
    bool readyForDraw() const { return mActive && mReady && mProof.valid(); }
    const char* diagnostic() const { return mDiagnostic; }
    ImpostorContactDepthProof proof() const { return readyForDraw()?mProof:ImpostorContactDepthProof{}; }
    // Use only after GL context destruction. Ordinary target reset calls release.
    void discardForDestroyedContext() { clearScope(); mTexture=mWidth=mHeight=0; mDiagnostic=""; }
    template<class Api> bool release(Api& api) {
        if(mActive && !end(api) && mActive) return false;
        if(mTexture) {
            if(!api.glDeleteTextures || !api.glGetError) { mDiagnostic="impostor-contact-delete-entry-point"; return false; }
            // An earlier caller error must not turn a successful deletion
            // into a retained name for storage that no longer exists.
            if(api.glGetError()!=0) { mDiagnostic="impostor-contact-preexisting-delete-error"; return false; }
            api.glDeleteTextures(1,&mTexture);
            if(api.glGetError()!=0) { mDiagnostic="impostor-contact-delete-failed"; return false; }
        }
        mTexture=mWidth=mHeight=0; mDiagnostic=""; return true;
    }
    template<class Api> bool begin(Api& api,std::uint32_t program,std::uint64_t frame,std::uint32_t pass) {
        const auto fail=[&](const char* reason) { mDiagnostic=reason; return false; };
        if(mActive) return fail("impostor-contact-reentrant");
        if(!program || frame==std::numeric_limits<std::uint64_t>::max() || pass>1 || mEpoch==UINT64_MAX)
            return fail("impostor-contact-invalid-generation");
        if(!api.glGetIntegerv || !api.glGetError || !api.glGetProgramiv || !api.glGetActiveUniform ||
           !api.glGetUniformLocation || !api.glGetUniformiv || !api.glActiveTexture || !api.glBindTexture ||
           !api.glGetNamedFramebufferAttachmentParameteriv || !api.glCheckNamedFramebufferStatus ||
           !api.glGetTextureLevelParameteriv || !api.glCreateTextures || !api.glTextureStorage2D ||
           !api.glTextureParameteri || !api.glCopyImageSubData || !api.glDeleteTextures)
            return fail("impostor-contact-missing-entry-point");
        if(api.glGetError()!=0) return fail("impostor-contact-preexisting-gl-error");
        int current=0,framebuffer=0,readFramebuffer=0,original=0,maxUnits=0;
        std::array<int,4> viewport{};
        api.glGetIntegerv(0x8b8d,&current); api.glGetIntegerv(0x8ca6,&framebuffer);
        api.glGetIntegerv(0x8caa,&readFramebuffer); api.glGetIntegerv(0x0ba2,viewport.data());
        api.glGetIntegerv(0x84e0,&original); api.glGetIntegerv(0x8b4d,&maxUnits);
        if(api.glGetError()!=0 || current==0 || static_cast<unsigned>(current)!=program || framebuffer==0 ||
           original<0x84c0 || maxUnits<=0 || original-0x84c0>=maxUnits ||
           viewport[0] || viewport[1] || viewport[2]<=0 || viewport[3]<=0 || viewport[2]>512 || viewport[3]>512)
            return fail("impostor-contact-current-program-target-or-viewport");
        int linked=0,count=0,capacity=0;
        api.glGetProgramiv(program,0x8b82,&linked); api.glGetProgramiv(program,0x8b86,&count);
        api.glGetProgramiv(program,0x8b87,&capacity);
        if(api.glGetError()!=0 || !linked || count<=0 || count>16384 || capacity<=0 || capacity>4096)
            return fail("impostor-contact-linked-reflection");
        bool found=false;
        try {
            std::vector<char> name(static_cast<std::size_t>(capacity),0);
            for(int at=0;at<count;++at) {
                int length=0,size=0; unsigned type=0;
                api.glGetActiveUniform(program,static_cast<unsigned>(at),capacity,&length,&size,&type,name.data());
                if(api.glGetError()!=0 || length<=0 || length>=capacity)
                    return fail("impostor-contact-uniform-reflection");
                if(std::strcmp(name.data(),"depthMap")==0) {
                    if(found || type!=0x8b5e || size!=1) return fail("impostor-contact-depth-sampler-shape");
                    found=true;
                } else if(std::strncmp(name.data(),"depthMap[",9)==0)
                    return fail("impostor-contact-depth-sampler-array");
            }
        } catch(...) { return fail("impostor-contact-reflection-allocation"); }
        if(!found) return fail("impostor-contact-depth-sampler-missing");
        const int location=api.glGetUniformLocation(program,"depthMap"); int unit=-1;
        if(api.glGetError()!=0 || location<0) return fail("impostor-contact-depth-sampler-location");
        api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || unit<0 || unit>=maxUnits) return fail("impostor-contact-depth-sampler-unit");
        int sourceType=0,sourceDepth=0,sourceLevel=-1,layered=1,colorType=0,color=0,colorLevel=-1,colorLayered=1;
        const auto attachment=[&](unsigned name,unsigned field,int* output) {
            api.glGetNamedFramebufferAttachmentParameteriv(static_cast<unsigned>(framebuffer),name,field,output);
        };
        attachment(0x8d00,0x8cd0,&sourceType); attachment(0x8d00,0x8cd1,&sourceDepth);
        attachment(0x8d00,0x8cd2,&sourceLevel); attachment(0x8d00,0x8da7,&layered);
        attachment(0x8ce0,0x8cd0,&colorType); attachment(0x8ce0,0x8cd1,&color);
        attachment(0x8ce0,0x8cd2,&colorLevel); attachment(0x8ce0,0x8da7,&colorLayered);
        const auto status=api.glCheckNamedFramebufferStatus(static_cast<unsigned>(framebuffer),0x8ca9);
        if(api.glGetError()!=0 || status!=0x8cd5 || sourceType!=0x1702 || sourceDepth==0 ||
           sourceLevel!=0 || layered!=0 || colorType!=0x1702 || color==0 || color==sourceDepth || colorLevel || colorLayered)
            return fail("impostor-contact-source-attachment");
        int width=0,height=0,format=0;
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(sourceDepth),0,0x1000,&width);
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(sourceDepth),0,0x1001,&height);
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(sourceDepth),0,0x1003,&format);
        if(api.glGetError()!=0 || width!=viewport[2] || height!=viewport[3] || format!=0x81a6)
            return fail("impostor-contact-source-d24-extent");
        int colorWidth=0,colorHeight=0,colorFormat=0;
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(color),0,0x1000,&colorWidth);
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(color),0,0x1001,&colorHeight);
        api.glGetTextureLevelParameteriv(static_cast<unsigned>(color),0,0x1003,&colorFormat);
        if(api.glGetError()!=0 || colorWidth!=width || colorHeight!=height || (colorFormat!=0x8058 && colorFormat!=0x1908))
            return fail("impostor-contact-source-rgba8-extent");
        for(const unsigned component:{0x805cu,0x805du,0x805eu,0x805fu}) {
            int bits=0; api.glGetTextureLevelParameteriv(static_cast<unsigned>(color),0,component,&bits);
            if(api.glGetError()!=0 || bits!=8) return fail("impostor-contact-source-color-component-size");
        }
        if(mTexture && mTexture==static_cast<unsigned>(sourceDepth))
            return fail("impostor-contact-snapshot-feedback");
        // Merely changing the active unit has a precise rollback, including on
        // query failure; no LLTexUnit cached binding is modified by this scope.
        api.glActiveTexture(0x84c0+static_cast<unsigned>(unit));
        int prior=0,sampler=-1; api.glGetIntegerv(0x8069,&prior); api.glGetIntegerv(0x8919,&sampler);
        const bool unitValid=api.glGetError()==0 && prior!=0 && sampler==0;
        api.glActiveTexture(static_cast<unsigned>(original));
        if(api.glGetError()!=0) {
            // Even a failed active-unit rollback retains an explicit recovery
            // ticket. No image binding or source data has been changed yet.
            mUnit=unit; mPriorTexture=prior; mViewport=viewport; mReadFramebuffer=readFramebuffer; mColor=color;
            mActive=true; mReady=mBindingPending=false; mRestoreActive=static_cast<unsigned>(original);
            mProof={frame,0,pass,program,static_cast<unsigned>(framebuffer),
                static_cast<unsigned>(sourceDepth),0,static_cast<unsigned>(width),static_cast<unsigned>(height)};
            return fail("impostor-contact-original-active-unit-restore");
        }
        if(!unitValid) return fail("impostor-contact-original-depth-binding");
        if(mTexture && (mWidth!=static_cast<unsigned>(width) || mHeight!=static_cast<unsigned>(height))) {
            if(!release(api)) return false;
        }
        if(!mTexture) {
            unsigned texture=0; api.glCreateTextures(0x0de1,1,&texture);
            if(api.glGetError()!=0 || !texture) return fail("impostor-contact-create-snapshot");
            mTexture=texture;
            api.glTextureStorage2D(mTexture,1,0x81a6,width,height);
            constexpr std::array<unsigned,8> names{{0x2801,0x2800,0x2802,0x2803,0x813c,0x813d,0x884c,0x884d}};
            constexpr std::array<int,8> values{{0x2600,0x2600,0x812f,0x812f,0,0,0,0x0203}};
            for(unsigned at=0;at<names.size();++at) api.glTextureParameteri(mTexture,names[at],values[at]);
            if(api.glGetError()!=0) {
                api.glDeleteTextures(1,&mTexture); mTexture=mWidth=mHeight=0;
                return fail("impostor-contact-snapshot-storage");
            }
            mWidth=static_cast<unsigned>(width); mHeight=static_cast<unsigned>(height);
        }
        if(mTexture==static_cast<unsigned>(sourceDepth)) return fail("impostor-contact-snapshot-feedback");
        api.glCopyImageSubData(static_cast<unsigned>(sourceDepth),0x0de1,0,0,0,0,
            mTexture,0x0de1,0,0,0,0,width,height,1);
        if(api.glGetError()!=0) return fail("impostor-contact-snapshot-copy");
        // Own the restoration ticket before binding, so a failed bind can be
        // retried with end(); unsafe binding state is never reported ready.
        mUnit=unit; mPriorTexture=prior; mViewport=viewport; mReadFramebuffer=readFramebuffer; mColor=color;
        mActive=true; mReady=mBindingPending=false;
        mProof={frame,++mEpoch,pass,program,static_cast<unsigned>(framebuffer),
            static_cast<unsigned>(sourceDepth),mTexture,mWidth,mHeight};
        api.glActiveTexture(0x84c0+static_cast<unsigned>(unit));
        const bool selected=api.glGetError()==0;
        if(selected) {
            mBindingPending=true; api.glBindTexture(0x0de1,mTexture);
        }
        const bool bound=api.glGetError()==0 && selected;
        mRestoreActive=static_cast<unsigned>(original);
        api.glActiveTexture(static_cast<unsigned>(original));
        const bool activeRestored=api.glGetError()==0;
        if(activeRestored) mRestoreActive=0;
        if(!activeRestored || !bound) {
            if(restoreBinding(api)) clearScope();
            return fail("impostor-contact-snapshot-bind");
        }
        mReady=true; mDiagnostic=""; return true;
    }
    template<class Api> bool end(Api& api) {
        if(!mActive) { mDiagnostic="impostor-contact-inactive"; return false; }
        if(!api.glGetIntegerv || !api.glGetError || !api.glActiveTexture || !api.glBindTexture ||
           !api.glGetNamedFramebufferAttachmentParameteriv) {
            mReady=false; mDiagnostic="impostor-contact-restore-entry-point"; return false;
        }
        // Restore even when the caller accidentally changed render targets;
        // an error then fails capture without leaving the private depth bound.
        bool expectedSnapshot=false;
        const bool restored=restoreBinding(api,&expectedSnapshot);
        int framebuffer=0,readFramebuffer=0,sourceDepth=0,color=0;
        std::array<int,4> viewport{};
        api.glGetIntegerv(0x8ca6,&framebuffer); api.glGetIntegerv(0x8caa,&readFramebuffer);
        api.glGetIntegerv(0x0ba2,viewport.data());
        api.glGetNamedFramebufferAttachmentParameteriv(mProof.sourceFramebuffer,0x8d00,0x8cd1,&sourceDepth);
        api.glGetNamedFramebufferAttachmentParameteriv(mProof.sourceFramebuffer,0x8ce0,0x8cd1,&color);
        const bool target=api.glGetError()==0 && expectedSnapshot && framebuffer==static_cast<int>(mProof.sourceFramebuffer) &&
            readFramebuffer==mReadFramebuffer && sourceDepth==static_cast<int>(mProof.sourceDepth) &&
            color==mColor && viewport==mViewport;
        if(!restored) { mReady=false; mDiagnostic="impostor-contact-restore-binding"; return false; }
        clearScope(); mDiagnostic=target?"":"impostor-contact-target-changed"; return target;
    }
};

// Metadata-only observation of the currently active viewer avatar post pass.
// An inactive, failed or retired scope never returns a usable proof.
bool currentImpostorContactDepthProof(ImpostorContactDepthProof& output) noexcept;
// Pipeline resets this at each ordinary generateImpostor entry and refuses
// publication/retry suppression when any of its contact scopes failed.
void beginImpostorContactDepthGeneration(bool eligible=true) noexcept;
bool impostorContactDepthGenerationFailed() noexcept;
}
