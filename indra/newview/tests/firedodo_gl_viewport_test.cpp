// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Hidden WGL regression test for viewport preservation at a hybrid draw boundary.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
static unsigned viewportQueries = 0;
static void countedGetIntegerv(GLenum name, GLint* value)
{
    if (name == GL_VIEWPORT) ++viewportQueries;
    glGetIntegerv(name, value);
}
#define glGetIntegerv countedGetIntegerv
#include "../firedodo_gl_viewport.h"
#include "../firedodo_gl_composite_scissor.h"
#undef glGetIntegerv
#include "../firedodo_scene_performance.h"
#include "../firedodo_bridge_testable.h"
#include "../firedodo_alpha_sampler_cache.h"
#include "../firedodo_gl_proc_cache.h"
#include "../../llrender/llglcontextrevision.h"
#include "../../llrender/llsamplerrevision.h"
#include <cstring>
#include <fstream>
#include <sstream>

#include <cmath>
#include <cstdlib>
#include <iostream>

static void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

#include "firedodo_spellcheck_line_test.h"

static void requireViewport(const GLint* expected)
{
    GLint actual[4] = {};
    glGetIntegerv(GL_VIEWPORT, actual);
    for (unsigned i = 0; i < 4; ++i)
        require(actual[i] == expected[i], "hybrid insertion changed the caller's actual GL viewport");
}

static void verifyInsertion(const GLint* logicalWindow, const GLint* sceneViewport)
{
    // Model the viewer's window setup followed by LLRenderTarget::bindTarget.
    // The logical window array deliberately stays at full resolution.
    glViewport(logicalWindow[0], logicalWindow[1], logicalWindow[2], logicalWindow[3]);
    glViewport(sceneViewport[0], sceneViewport[1], sceneViewport[2], sceneViewport[3]);
    const unsigned queriesBefore = viewportQueries;
    FiredodoGLPassViewport passViewport;
    require(!passViewport.captured(), "new pass must be uncaptured");
    require(viewportQueries == queriesBefore, "unused pass queried GL eagerly");
    auto& perf = firedodo_perf::state();
    perf.clearWindow();
    for (unsigned draw = 0; draw < 6; ++draw)
    {
        firedodo_perf::Scope readTimer(passViewport.captured() ? perf.viewportCached : perf.viewportQuery);
        const auto& captured = passViewport.get();
        readTimer.finish();
        require(passViewport.captured(), "first get must mark the pass captured");
        {
            firedodo_perf::Scope checkTimer(perf.viewportCheck);
            const bool matches = firedodo_bridge::liveSceneReplacementRasterMatches(
                sceneViewport[2], sceneViewport[3], sceneViewport[2], sceneViewport[3], captured);
            require(matches == (sceneViewport[0] == 0 && sceneViewport[1] == 0),
                    "instrumented check must preserve offset viewport rejection");
        }
        for (unsigned axis = 0; axis < 4; ++axis)
            require(captured[axis] == sceneViewport[axis], "pass captured logical or stale viewport");
    }
    require(viewportQueries == queriesBefore + 1, "pass did not reuse its single viewport query");
    require(perf.viewportQuery.count == (perf.enabled ? 1u : 0u) &&
            perf.viewportCached.count == (perf.enabled ? 5u : 0u) &&
            perf.viewportCheck.count == (perf.enabled ? 6u : 0u),
            "query/cache/check attribution or disabled instrumentation mismatch");
    perf.clearWindow();
    require(perf.viewportQuery.count == 0 && perf.viewportCached.count == 0 && perf.viewportCheck.count == 0 &&
            perf.viewportQuery.sum == 0 && perf.viewportCached.sum == 0 && perf.viewportCheck.sum == 0 &&
            perf.viewportQuery.maximum == 0 && perf.viewportCached.maximum == 0 && perf.viewportCheck.maximum == 0,
            "viewport sample counts, sums and maxima must reset together");
    GLfloat before[4] = {}, after[4] = {};
    glRasterPos2f(0.5f, -0.5f);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, before);
    {
        FiredodoScopedGLViewport insertion(0, 0, 320, 180);
        const GLint inserted[4] = { 0, 0, 320, 180 };
        requireViewport(inserted);
        {
            FiredodoScopedGLViewport nested(3, 5, 64, 32);
            FiredodoGLPassViewport nestedPass;
            const GLint nestedExpected[4] = { 3, 5, 64, 32 };
            for (unsigned axis = 0; axis < 4; ++axis)
                require(nestedPass.get()[axis] == nestedExpected[axis], "nested pass reused outer viewport");
        }
        requireViewport(inserted);
        insertion.restore();
        requireViewport(sceneViewport);
        // Explicit restoration and scope exit must both preserve the caller.
    }
    requireViewport(sceneViewport);
    const unsigned queriesAfterInsertion = viewportQueries;
    for (unsigned axis = 0; axis < 4; ++axis)
        require(passViewport.get()[axis] == sceneViewport[axis], "insertion invalidated pass viewport");
    require(viewportQueries == queriesAfterInsertion, "restored pass queried viewport again");
    glRasterPos2f(0.5f, -0.5f);
    glGetFloatv(GL_CURRENT_RASTER_POSITION, after);
    require(std::abs(before[0] - after[0]) < 0.01f &&
            std::abs(before[1] - after[1]) < 0.01f,
            "the next ordinary GL draw projects to a different pixel after hybrid insertion");

    // Reproduce the old restoration: restoring logical window dimensions
    // must fail this fixture whenever the scene is rendered at another size.
    if (logicalWindow[2] != sceneViewport[2] || logicalWindow[3] != sceneViewport[3])
    {
        glViewport(logicalWindow[0], logicalWindow[1], logicalWindow[2], logicalWindow[3]);
        glRasterPos2f(0.5f, -0.5f);
        glGetFloatv(GL_CURRENT_RASTER_POSITION, after);
        require(std::abs(before[0] - after[0]) > 1.f || std::abs(before[1] - after[1]) > 1.f,
                "regression fixture did not reproduce the old full-window restoration displacement");
    }
    require(glGetError() == GL_NO_ERROR, "OpenGL viewport regression produced a driver error");
}

static void verifyKnownTargetViewport(HDC dc, HGLRC originalContext)
{
    int scene = 0, nested = 0;
    llgl_viewport::resetContext();
    for (const auto width : {2228, 1024, 3841})
    {
        llSetRenderTargetViewport(&scene, width, 1147);
        const unsigned before = viewportQueries;
        FiredodoGLPassViewport pass;
        require(pass.tryCaptureTarget(&scene), "bound target viewport must seed the pass");
        require(!pass.tryCaptureTarget(&scene), "a pass must only capture once");
        require(pass.get()[2] == width && pass.get()[3] == 1147 && viewportQueries == before,
                "known resized target must not query GL_VIEWPORT or reuse window dimensions");
        requireViewport(pass.get());
        for (unsigned draw = 0; draw < 6; ++draw)
        {
            const unsigned beforeInsertion = viewportQueries;
            {
                FiredodoScopedGLViewport insertion(0, 0, 320, 180, &scene);
                require(viewportQueries == beforeInsertion, "known composite viewport queried GL");
                const GLint inserted[4] = {0, 0, 320, 180};
                requireViewport(inserted);
                {
                    FiredodoScopedGLViewport inner(3, 5, 64, 32, &scene);
                    require(viewportQueries == beforeInsertion + 1,
                            "nested override must query actual viewport");
                }
                requireViewport(inserted);
                insertion.restore();
                requireViewport(pass.get());
            }
            FiredodoGLPassViewport restoredKnown;
            require(restoredKnown.tryCaptureTarget(&scene), "known restoration lost provenance");
            requireViewport(restoredKnown.get());
        }
        const unsigned beforeUnknown = viewportQueries;
        FiredodoGLPassViewport wrongTarget;
        require(!wrongTarget.tryCaptureTarget(&nested), "wrong target must not inherit viewport provenance");
        wrongTarget.get();
        require(viewportQueries == beforeUnknown + 1, "unknown target must retain one real query");

        llSetGLViewport(11, 17, 1024, 512);
        {
            const unsigned beforeOverride = viewportQueries;
            FiredodoScopedGLViewport insertion(0, 0, 320, 180, &scene);
            require(viewportQueries == beforeOverride + 1, "overridden target must query GL");
            const GLint expected[4] = {11, 17, 1024, 512};
            insertion.restore();
            requireViewport(expected);
        }
        FiredodoGLPassViewport offset;
        require(!offset.tryCaptureTarget(&scene), "explicit override must invalidate target provenance");
        require(offset.get()[0] == 11 && offset.get()[1] == 17 &&
                !firedodo_bridge::liveSceneReplacementRasterMatches(1024,512,1024,512,offset.get()),
                "offset fallback must read real state and reject replacement");

        llSetRenderTargetViewport(&nested, 64, 32);
        FiredodoGLPassViewport nestedPass;
        require(nestedPass.tryCaptureTarget(&nested) && nestedPass.get()[2] == 64,
                "nested target must establish its own provenance");
        llSetRenderTargetViewport(&scene, width, 1147); // LLRenderTarget::flush rebinds parent
        FiredodoGLPassViewport restored;
        require(restored.tryCaptureTarget(&scene) && restored.get()[2] == width,
                "parent rebind must replace nested dimensions");
        {
            FiredodoScopedGLViewport insertion(0, 0, 320, 180);
        }
        requireViewport(restored.get());
        FiredodoGLPassViewport afterGuard;
        require(!afterGuard.tryCaptureTarget(&scene), "arbitrary save/restore must conservatively invalidate provenance");
        requireViewport(afterGuard.get());
    }
    GLint maximum[2] = {};
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maximum);
    llSetRenderTargetViewport(&scene, maximum[0] + 1, 32);
    FiredodoGLPassViewport clamped;
    require(!clamped.tryCaptureTarget(&scene) && clamped.get()[2] == maximum[0],
            "oversized target must query the clamped viewport, not publish requested dimensions");
    llSetRenderTargetViewport(&scene, 0, 32);
    FiredodoGLPassViewport empty;
    require(!empty.tryCaptureTarget(&scene), "empty target must not seed a viewport");

    llSetRenderTargetViewport(&scene, 64, 32);
    glPushAttrib(GL_VIEWPORT_BIT);
    llSetRenderTargetViewport(&nested, 128, 96);
    llgl_viewport::invalidate();
    glPopAttrib();
    FiredodoGLPassViewport popped;
    require(!popped.tryCaptureTarget(&nested) && popped.get()[2] == 64,
            "attribute restoration must invalidate tracked target viewport");

    const HGLRC other = wglCreateContext(dc);
    require(other != nullptr && wglMakeCurrent(dc, other), "activate second WGL context");
    // Even without an explicit reset, native context mismatch rejects old data.
    FiredodoGLPassViewport switched;
    require(!switched.tryCaptureTarget(&scene), "another GL context must not inherit known viewport");
    llgl_viewport::resetContext();
    require(wglMakeCurrent(dc, originalContext), "restore original WGL context");
    FiredodoGLPassViewport returned;
    require(!returned.tryCaptureTarget(&scene), "context reset must discard all viewport provenance");
    wglDeleteContext(other);
    require(glGetError() == GL_NO_ERROR, "known viewport test produced a GL error");
}

template<typename T> static T shaderProc(const char* name)
{
    const auto address = wglGetProcAddress(name);
    require(address != nullptr, "load hidden sampler test GL procedure");
    return reinterpret_cast<T>(address);
}

#include "firedodo_sky_velocity_test.h"
#include "firedodo_dlss_pixel_probe_test.h"

static void verifyPersistentSamplers(HDC dc, HGLRC context)
{
    const auto createShader = shaderProc<GLuint (APIENTRY*)(GLenum)>("glCreateShader");
    const auto shaderSource = shaderProc<void (APIENTRY*)(GLuint, GLsizei, const char* const*, const GLint*)>("glShaderSource");
    const auto compileShader = shaderProc<void (APIENTRY*)(GLuint)>("glCompileShader");
    const auto getShaderiv = shaderProc<void (APIENTRY*)(GLuint, GLenum, GLint*)>("glGetShaderiv");
    const auto createProgram = shaderProc<GLuint (APIENTRY*)()>("glCreateProgram");
    const auto attachShader = shaderProc<void (APIENTRY*)(GLuint, GLuint)>("glAttachShader");
    const auto linkProgram = shaderProc<void (APIENTRY*)(GLuint)>("glLinkProgram");
    const auto getProgramiv = shaderProc<void (APIENTRY*)(GLuint, GLenum, GLint*)>("glGetProgramiv");
    const auto useProgram = shaderProc<void (APIENTRY*)(GLuint)>("glUseProgram");
    const auto location = shaderProc<GLint (APIENTRY*)(GLuint, const char*)>("glGetUniformLocation");
    const auto uniform1i = shaderProc<void (APIENTRY*)(GLint, GLint)>("glUniform1i");
    const auto getUniformiv = shaderProc<void (APIENTRY*)(GLuint, GLint, GLint*)>("glGetUniformiv");
    const auto getActiveUniform = shaderProc<void (APIENTRY*)(GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, char*)>("glGetActiveUniform");
    const auto deleteShader = shaderProc<void (APIENTRY*)(GLuint)>("glDeleteShader");
    const auto deleteProgram = shaderProc<void (APIENTRY*)(GLuint)>("glDeleteProgram");
    const char* source = "#version 120\nuniform sampler2D testSampler; uniform int control; uniform bool toggle; void main() { gl_FragColor = texture2D(testSampler, gl_TexCoord[0].xy) * (float(control) + (toggle ? 1.0 : 0.0)); }";
    const GLuint shader = createShader(0x8B30); // GL_FRAGMENT_SHADER
    shaderSource(shader, 1, &source, nullptr); compileShader(shader);
    GLint status = 0;
    getShaderiv(shader, 0x8B81, &status); // GL_COMPILE_STATUS
    require(status != 0, "compile sampler fixture");
    const GLuint program = createProgram();
    attachShader(program, shader); linkProgram(program);
    getProgramiv(program, 0x8B82, &status); // GL_LINK_STATUS
    require(status != 0, "link sampler fixture");
    GLint sampler = location(program, "testSampler");
    require(sampler >= 0, "sampler fixture location");
    const GLint control=location(program,"control"), toggle=location(program,"toggle");
    require(control >= 0 && toggle >= 0, "active int/bool fixture controls");
    LLSamplerRevision revision;
    revision.reset();
    GLint activeCount=0;
    getProgramiv(program,0x8B86,&activeCount); // GL_ACTIVE_UNIFORMS
    unsigned controls=0;
    for (GLint i=0; i<activeCount; ++i)
    {
        char name[128]{}; GLsizei length=0; GLint size=0; GLenum type=0;
        getActiveUniform(program,static_cast<GLuint>(i),128,&length,&size,&type,name);
        if (size == 1 && (type == GL_INT || type == 0x8B56) && !std::strchr(name,'[')) // GL_BOOL
        {
            revision.registerNonSampler(location(program,name)); ++controls;
        }
    }
    require(controls == 2, "reflection must classify only the int/bool controls, not the sampler");
    useProgram(program); uniform1i(sampler, 0);
    using Cache = FiredodoAlphaSamplerCache;
    Cache cache;
    Cache::Key key{&shader, context, program, revision.value(), 5, llgl_context::revision()};
    Cache::Units units{};
    unsigned reads = 0;
    const auto read = [&](Cache::Units& output)
    {
        ++reads;
        output = {0,1,2,3,4,-1};
        getUniformiv(program, sampler, &output[0]);
        return output[0] == 0 || output[0] == 5;
    };
    require(cache.get(0,key,read,units) == Cache::Result::Loaded && units[0] == 0, "initial GL sampler read");
    for (unsigned frame = 0; frame < 60; ++frame)
    {
        useProgram(0); glViewport(0,0,32 + frame % 2,32); useProgram(program);
        revision.write(control); uniform1i(control,static_cast<GLint>(frame));
        revision.write(toggle); uniform1i(toggle,static_cast<GLint>(frame % 2));
        key.revision=revision.value();
        require(cache.get(0,key,read,units) == Cache::Result::Cached && reads == 1,
                "changing reflected int/bool controls must not cause sampler rereads");
    }
    // Mirror the production LLGLSLShader revision hook around actual GL writes.
    revision.write(sampler); key.revision=revision.value(); uniform1i(sampler, 5);
    require(cache.get(0,key,read,units) == Cache::Result::Loaded && units[0] == 5 && reads == 2,
            "integer mutation must refresh the real GL sampler");
    revision.reset(); key.revision=revision.value(); linkProgram(program);
    getProgramiv(program, 0x8B82, &status);
    require(status != 0, "same-name sampler fixture relink");
    sampler = location(program, "testSampler");
    require(sampler >= 0, "relinked sampler fixture location");
    require(cache.get(0,key,read,units) == Cache::Result::Loaded && units[0] == 0 && reads == 3,
            "relink with same program name must observe reset GL uniforms");
    llgl_context::invalidate();
    require(wglMakeCurrent(nullptr,nullptr) != FALSE, "release sampler fixture context");
    llgl_context::invalidate();
    require(wglMakeCurrent(dc,context) != FALSE, "restore same native sampler fixture context");
    key.contextRevision = llgl_context::revision();
    require(cache.get(0,key,read,units) == Cache::Result::Loaded && reads == 4,
            "return to identical native handle must revalidate GL samplers");
    require(glGetError() == GL_NO_ERROR, "sampler persistence GL error");
    useProgram(0); deleteProgram(program); deleteShader(shader);
    std::cout << "[PASS] Persistent real GL sampler: 60 changing int/bool frames without reread, sampler write, same-ID relink and context return" << std::endl;
}

static void verifyInteropEntryCache(HDC dc, HGLRC context)
{
    using Cache=FiredodoGLProcCache<PROC,3>;
    Cache cache;
    Cache::Procedures entries{};
    unsigned reads=0;
    const auto read=[&](auto& procedures)
    {
        ++reads;
        procedures[0]=wglGetProcAddress("glSemaphoreParameterui64vEXT");
        procedures[1]=wglGetProcAddress("glWaitSemaphoreEXT");
        procedures[2]=wglGetProcAddress("glSignalSemaphoreEXT");
    };
    const auto get=[&]() { return cache.get(wglGetCurrentContext(),llgl_context::revision(),read,entries); };
    require(get()==Cache::Result::Loaded,"load real WGL semaphore procedures");
    const auto original=entries;
    for (unsigned frame=0; frame<60; ++frame)
        require(get()==Cache::Result::Cached && entries==original,"real WGL procedures persist across frames");
    require(reads==1,"steady context requires only one bundle lookup");
    const HGLRC second=wglCreateContext(dc);
    require(second!=nullptr,"create second entry cache test context");
    llgl_context::invalidate();
    require(wglMakeCurrent(dc,second)!=FALSE,"switch entry cache test context");
    require(get()==Cache::Result::Loaded && reads==2,"second WGL context reloads procedures");
    llgl_context::invalidate();
    require(wglMakeCurrent(nullptr,nullptr)!=FALSE,"release entry cache test context");
    require(get()==Cache::Result::Invalid && entries==Cache::Procedures{} && reads==2,
        "no current WGL context exposes no pointers and makes no lookup");
    llgl_context::invalidate();
    require(wglMakeCurrent(dc,context)!=FALSE,"restore entry cache test context");
    require(get()==Cache::Result::Loaded && reads==3,"return to original native context reloads");
    llgl_context::invalidate();
    require(wglDeleteContext(second)!=FALSE,"delete second entry cache test context");
    require(get()==Cache::Result::Loaded && reads==4,"lifecycle epoch invalidates unchanged current handle");
    require(glGetError()==GL_NO_ERROR,"entry cache fixture GL error");
    std::cout<<"[PASS] Real WGL entry cache: 60-frame reuse, second context, no context, return and lifecycle epoch"<<std::endl;
}

int main()
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass = {};
    windowClass.style = CS_OWNDC;
    windowClass.lpfnWndProc = DefWindowProcW;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"FiredodoHiddenViewportTest";
    require(RegisterClassW(&windowClass) != 0, "register hidden WGL test window");
    const HWND window = CreateWindowW(windowClass.lpszClassName, L"", WS_POPUP,
                                      0, 0, 64, 64, nullptr, nullptr, instance, nullptr);
    require(window != nullptr, "create hidden WGL test window");
    const HDC dc = GetDC(window);
    PIXELFORMATDESCRIPTOR format = {};
    format.nSize = sizeof(format);
    format.nVersion = 1;
    format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    format.iPixelType = PFD_TYPE_RGBA;
    format.cColorBits = 24;
    const int pixelFormat = ChoosePixelFormat(dc, &format);
    require(pixelFormat != 0 && SetPixelFormat(dc, pixelFormat, &format), "set WGL pixel format");
    const HGLRC context = wglCreateContext(dc);
    require(context != nullptr && wglMakeCurrent(dc, context), "activate hidden WGL context");
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    for (bool enabled : {false,true})
    {
        const GLint prior[4]={11,17,40,30}; const int bounded[4]={20,10,50,25};
        glScissor(prior[0],prior[1],prior[2],prior[3]);
        if(enabled) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
        {
            FiredodoCompositeScissorBox guard(bounded);
            GLint actual[4]; glGetIntegerv(GL_SCISSOR_BOX,actual);
            const GLint expected[4]={20,enabled?17:10,enabled?31:50,enabled?18:25};
            require(std::equal(actual,actual+4,expected),"scissor intersects preexisting caller box only when enabled");
            require(bool(glIsEnabled(GL_SCISSOR_TEST))==enabled,"box scope leaves enable state untouched");
        }
        GLint restored[4]; glGetIntegerv(GL_SCISSOR_BOX,restored);
        require(std::equal(restored,restored+4,prior),"scissor restores caller box");
    }
    glDisable(GL_SCISSOR_TEST);
    std::cout<<"[PASS] Composite scissor intersection and caller-state restoration"<<std::endl;
    const GLint windowViewport[4] = { 0, 0, 3841, 1978 };
    const GLint balancedViewport[4] = { 0, 0, 2228, 1147 };
    const GLint offsetViewport[4] = { 11, 17, 1024, 512 };
    for (unsigned frame = 0; frame < 8; ++frame)
    {
        firedodo_perf::state().enabled = (frame % 2) != 0;
        verifyInsertion(windowViewport, balancedViewport);
        verifyInsertion(windowViewport, offsetViewport);
        verifyInsertion(windowViewport, windowViewport);
    }
    verifyKnownTargetViewport(dc, context);
    verifyPersistentSamplers(dc, context);
    verifySkyVelocity();
    verifyDLSSPixelProbe();
    verifyInteropEntryCache(dc, context);
    for (bool strict : {false,true}) for (bool needsWait : {false,true})
    for (bool priorError : {false,true}) for (bool operationError : {false,true})
    {
        while(glGetError()!=GL_NO_ERROR) {}
        if(priorError) glEnable(0xFFFFFFFFu); // deliberately invalid GL capability
        const bool accepted=firedodo_bridge::liveGLWaitBoundary(strict,needsWait,
            []() { while(glGetError()!=GL_NO_ERROR) {} },
            [&](bool enqueue) {
                // Error attribution test only; actual semaphore coverage is
                // exercised by the mixed-image interop regression.
                if(enqueue && operationError) glEnable(0xFFFFFFFFu);
                return glGetError()==GL_NO_ERROR;
            });
        require(accepted == !((strict && priorError) || (needsWait && operationError)),
                "real GL strict boundary must fail closed on earlier or operation errors");
    }
    std::cout << "[PASS] Real GL error boundary: 16 strict/legacy, earlier/operation error and already-waited cases" << std::endl;
    for (bool priorError : {false,true}) for (bool laterError : {false,true})
    {
        while (glGetError()!=GL_NO_ERROR) {}
        if (priorError) glEnable(0xffffffffu);
        GLenum observed=GL_NO_ERROR;
        unsigned prechecks=0, boundaries=0;
        const bool accepted=firedodo_bridge::liveGLCheckedPairReuse(true,
            [&]() { ++prechecks; observed=glGetError(); return observed==GL_NO_ERROR; },
            [&]() {
                ++boundaries;
                if (laterError) glEnable(0xffffffffu);
                return firedodo_bridge::liveGLWaitBoundary(true,false,
                    []() { require(false,"reused acquisition must not drain errors"); },
                    [&](bool enqueue) {
                        require(!enqueue,"reused acquisition must not enqueue another wait");
                        observed=glGetError(); return observed==GL_NO_ERROR;
                    });
            });
        require(prechecks==1 && boundaries==unsigned(!priorError) &&
            accepted==(!priorError && !laterError),"real pair reuse checked preflight fails closed");
        require(observed==GLenum((priorError || laterError) ? GL_INVALID_ENUM : GL_NO_ERROR),
            "real pair reuse preserves failing error for recovery");
    }
    std::cout << "[PASS] Real GL pair reuse preflight: early/later errors, no extra wait, fail-closed" << std::endl;
    spellcheck_test::run();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(context);
    ReleaseDC(window, dc);
    DestroyWindow(window);
    UnregisterClassW(windowClass.lpszClassName, instance);
    std::cout << "[PASS] GL viewport preservation and next-draw raster placement: scaled, offset, native, nested, repeated" << std::endl;
    std::cout << "[PASS] Old logical-window restoration reproduces pixel displacement" << std::endl;
    std::cout << "[PASS] Lazy pass viewport: one query for repeated draws, fresh capture after pass/size/offset changes" << std::endl;
    std::cout << "[PASS] Viewport telemetry: query/cache/check attribution, disabled behavior and window reset" << std::endl;
    std::cout << "[PASS] Known target viewport: no query, resize, nested rebind, override/offset, clamp, empty, attributes and context fallback" << std::endl;
    return 0;
}
