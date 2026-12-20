// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
// Correct the single-output avatar alpha draw only while generating an
// impostor. Without this scope the source FBO still routes unwritten fragment
// outputs to its specular/normal attachments, which is undefined OpenGL state.
// This helper owns no API or framebuffer pointer and performs no allocations.
// The caller supplies the generation-only gate and flushes queued GL draws.
class ImpostorAvatarDrawBufferScope
{
    std::array<std::uint32_t,32> mPrior{};
    int mFramebuffer=0,mCount=0;
    bool mActive=false,mNarrowed=false;
    const char* mDiagnostic="";
    void clear() {
        mPrior.fill(0); mFramebuffer=mCount=0; mActive=mNarrowed=false;
    }
public:
    static constexpr unsigned maxDrawBuffers=32;
    bool active() const { return mActive; }
    bool readyForDraw() const { return mActive && mNarrowed; }
    const char* diagnostic() const { return mDiagnostic; }
    // Only discard at an explicit release/reset of every affected target (or
    // its destroyed GL context). Errors and framebuffer changes require end()
    // recovery instead. This operation performs no GL calls or allocations.
    void discardForDestroyedTargets() { clear(); mDiagnostic=""; }
    template<class Api> bool begin(Api& api) {
        if(mActive) { mDiagnostic="impostor-avatar-target-scope-reentrant"; return false; }
        if(!api.glGetIntegerv || !api.glDrawBuffers || !api.glGetError)
            { mDiagnostic="missing-impostor-avatar-target-entry-point"; return false; }
        int framebuffer=0,count=0;
        api.glGetIntegerv(0x8ca6,&framebuffer); // GL_DRAW_FRAMEBUFFER_BINDING
        if(api.glGetError()!=0 || framebuffer==0)
            { mDiagnostic="impostor-avatar-target-framebuffer-query"; return false; }
        api.glGetIntegerv(0x8824,&count); // GL_MAX_DRAW_BUFFERS
        if(api.glGetError()!=0 || count<=0 || count>static_cast<int>(maxDrawBuffers))
            { mDiagnostic="impostor-avatar-target-count-query"; return false; }
        std::array<std::uint32_t,maxDrawBuffers> prior{};
        for(int slot=0;slot<count;++slot) {
            int selected=0; api.glGetIntegerv(0x8825+static_cast<std::uint32_t>(slot),&selected); // GL_DRAW_BUFFERi
            if(api.glGetError()!=0 || selected<0)
                { mDiagnostic="impostor-avatar-target-selection-query"; return false; }
            prior[static_cast<std::size_t>(slot)]=static_cast<std::uint32_t>(selected);
        }
        if(prior[0]!=0x8ce0) // GL_COLOR_ATTACHMENT0
            { mDiagnostic="impostor-avatar-target-zero-not-color-zero"; return false; }
        // Publish the restore ticket before the first mutation. If a failed
        // narrowing cannot be rolled back, end() remains an explicit retry.
        mPrior=prior; mFramebuffer=framebuffer; mCount=count; mActive=true;
        constexpr std::uint32_t colorZero=0x8ce0;
        api.glDrawBuffers(1,&colorZero);
        if(api.glGetError()!=0) {
            api.glDrawBuffers(mCount,mPrior.data());
            if(api.glGetError()!=0)
                { mDiagnostic="impostor-avatar-target-narrow-and-restore-failed"; return false; }
            clear(); mDiagnostic="impostor-avatar-target-narrow-failed-restored"; return false;
        }
        mNarrowed=true; mDiagnostic=""; return true;
    }
    template<class Api> bool end(Api& api) {
        if(!mActive) { mDiagnostic="impostor-avatar-target-scope-inactive"; return false; }
        if(!api.glGetIntegerv || !api.glDrawBuffers || !api.glGetError)
            { mDiagnostic="missing-impostor-avatar-target-restore-entry-point"; return false; }
        int framebuffer=0; api.glGetIntegerv(0x8ca6,&framebuffer);
        if(api.glGetError()!=0 || framebuffer!=mFramebuffer)
            { mDiagnostic="impostor-avatar-target-restore-framebuffer-mismatch"; return false; }
        api.glDrawBuffers(mCount,mPrior.data());
        if(api.glGetError()!=0)
            { mDiagnostic="impostor-avatar-target-restore-failed"; return false; }
        clear(); mDiagnostic=""; return true;
    }
};

// Viewer lifecycle hook: call immediately before releasing all impostor
// targets. It discards the thread-local restore ticket and draw-scope flags.
void discardImpostorAvatarTargetScope();
// The same single-output routing contract applies to fullbright post pools.
// Release its retained recovery ticket only when every source target is gone.
void discardImpostorFullbrightTargetScope();
// Forward source alpha is also a single-output shader family.
void discardImpostorAlphaTargetScope();
}
