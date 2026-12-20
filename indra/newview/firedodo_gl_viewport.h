// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Include the platform OpenGL declarations before this header.
#pragma once
#include "../llrender/llglviewport.h"

// Stack-local snapshot for a pass whose draws preserve GL_VIEWPORT. Capture
// lazily so disabled replacement / passes without owned draws do not query GL.
// Never keep this across passes: render targets, offsets and sizes can change.
class FiredodoGLPassViewport
{
public:
    using Viewport = GLint[4];
    FiredodoGLPassViewport() = default;
    FiredodoGLPassViewport(const FiredodoGLPassViewport&) = delete;
    FiredodoGLPassViewport& operator=(const FiredodoGLPassViewport&) = delete;

    // Inspect only the pass-local cache flag; never queries or changes GL.
    bool captured() const { return mCaptured; }

    bool tryCaptureTarget(const void* owner)
    {
        if (mCaptured || !llgl_viewport::copyTarget(owner, mViewport)) return false;
        mCaptured = true;
        return true;
    }

    const Viewport& get()
    {
        if (!mCaptured)
        {
            glGetIntegerv(GL_VIEWPORT, mViewport);
            mCaptured = true;
        }
        return mViewport;
    }

private:
    GLint mViewport[4] = {};
    bool mCaptured = false;
};

// LLRenderTarget changes GL_VIEWPORT without changing the viewer's logical
// gGLViewport. A pass inserted inside a render target must preserve driver
// state, not restore the window/camera dimensions from that logical array.
class FiredodoScopedGLViewport
{
public:
    FiredodoScopedGLViewport(GLint x, GLint y, GLsizei width, GLsizei height,
                            const void* targetOwner = nullptr)
    {
        // Accept only current render-target provenance, never a pass snapshot
        // or the viewer's logical window viewport. Overrides/context changes
        // invalidate copyTarget and keep the real driver query as fallback.
        if (llgl_viewport::copyTarget(targetOwner, mPrevious)) mTargetOwner = targetOwner;
        else glGetIntegerv(GL_VIEWPORT, mPrevious);
        llSetGLViewport(x, y, width, height);
    }

    ~FiredodoScopedGLViewport() { restore(); }
    FiredodoScopedGLViewport(const FiredodoScopedGLViewport&) = delete;
    FiredodoScopedGLViewport& operator=(const FiredodoScopedGLViewport&) = delete;

    const GLint* previous() const { return mPrevious; }

    void restore()
    {
        if (mRestored) return;
        llSetGLViewport(mPrevious[0], mPrevious[1], mPrevious[2], mPrevious[3]);
        // Only known target viewports are zero-origin and checked against the
        // driver's limits. Re-establish that provenance for the next insertion.
        if (mTargetOwner) llgl_viewport::recordTarget(mTargetOwner, mPrevious[2], mPrevious[3]);
        mRestored = true;
    }

private:
    GLint mPrevious[4] = {};
    const void* mTargetOwner = nullptr;
    bool mRestored = false;
};
