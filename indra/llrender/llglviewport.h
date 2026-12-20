// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Include OpenGL declarations first. Only render-target binds establish known
// viewport provenance; ordinary viewport changes conservatively invalidate it.
#pragma once

namespace llgl_viewport
{
struct State
{
    const void* owner = nullptr;
    const void* context = nullptr;
    GLint viewport[4] = {};
    GLint maximum[2] = {};
};
inline State& state() { static thread_local State value; return value; }
inline void invalidate() { state().owner = nullptr; }
// Call before context switches/destruction, including recreation with a reused
// native handle. No state is shared with background upload contexts.
inline void resetContext() { state() = {}; }

inline void recordTarget(const void* owner, GLsizei width, GLsizei height)
{
    invalidate();
#if defined(_WIN32)
    const void* context = wglGetCurrentContext();
    if (!context) return;
    auto& value = state();
    if (value.context != context)
    {
        value = {};
        value.context = context;
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, value.maximum);
    }
    // glViewport clamps oversized dimensions: never publish the requested
    // dimensions as actual state unless they fit the current context's limits.
    if (!owner || width <= 0 || height <= 0 ||
        width > value.maximum[0] || height > value.maximum[1]) return;
    value.viewport[0] = value.viewport[1] = 0;
    value.viewport[2] = width; value.viewport[3] = height;
    value.owner = owner;
#endif
}
inline bool copyTarget(const void* owner, GLint (&viewport)[4])
{
#if defined(_WIN32)
    const auto& value = state();
    if (!owner || value.owner != owner || value.context != wglGetCurrentContext()) return false;
    for (unsigned i = 0; i < 4; ++i) viewport[i] = value.viewport[i];
    return true;
#else
    return false;
#endif
}
}

inline void llSetGLViewport(GLint x, GLint y, GLsizei width, GLsizei height)
{
    llgl_viewport::invalidate();
    glViewport(x, y, width, height);
}

inline void llSetRenderTargetViewport(const void* owner, GLsizei width, GLsizei height)
{
    llSetGLViewport(0, 0, width, height);
    llgl_viewport::recordTarget(owner, width, height);
}
