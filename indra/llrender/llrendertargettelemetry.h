// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Optional CPU wall attribution. No GL calls; state is local to the render thread.
#pragma once
#include <array>
#include <chrono>
#include <cstdint>

namespace llrt_telemetry
{
enum class Context : unsigned { Other, Reflection, UI2D };
enum class Stage : unsigned
{
    Bind, Restore, ReflectionUpdate, ProbeFace, UI2D,
    UISetup, UIContent, UIOverlay, UIOriginReset,
    UIViewerDraw, UIRootDraw, UIViewerBeforeRoot, UIViewerAfterRoot, UISpellcheck,
    UITextDraw, FontGenerate, FontReplay,
    UITextWidget, UIButton, UILineEditor, FontCore, UIHighlightRects,
    UIButtonState, UIButtonImages, UIButtonLabel, UIButtonChildren, UIButtonLabelPrepare,
    FrameMain, FrameInput, FrameIdle, FrameDisplay, FrameAfterDisplay, FrameMaintenance,
    FrameYield, FrameBackgroundSleep, FrameLimitSleep, FrameReflex, FrameSwap,
    DisplayPrelude, DisplayPrepare, DisplayShadows, DisplayImages, DisplaySort,
    DisplayGeometry, DisplayLighting, DisplayUI, DisplayFinalize, DisplayPresent,
    PostSetup, PostSSR, PostExposure, PostTonemap, PostCAS, PostGamma, PostGlow,
    PostDoF, PostDLSS, PostFXAA, PostSMAA, PostNeural, PostCombine,
    PostAuxiliary, PostScreen, PostTail,
    DLSSVelocity, DLSSGuidance, DLSSEvaluate, DLSSFallback, DLSSBridgeSetup,
    DLSSInputLock, DLSSInputCopy, DLSSInputUnlock, DLSSInputFlush, DLSSParameters,
    DLSSNGX, DLSSOutputFlush, DLSSOutputLock, DLSSOutputCopy, DLSSOutputUnlock, Count
};
struct Sample
{
    double total=0, maximum=0;
    unsigned count=0;
    void add(double ms) { total+=ms; if(ms>maximum) maximum=ms; ++count; }
};
struct HighlightCounts
{
    std::uint64_t calls=0, emptyCalls=0, lines=0, dimensions=0, emptyDimensions=0, rectangles=0;
};
struct State
{
    bool enabled=false;
    Context context=Context::Other;
    std::uint64_t epoch=0;
    std::array<std::array<Sample,3>,static_cast<unsigned>(Stage::Count)> samples{};
    std::array<HighlightCounts,3> highlights{};
    void clear() { samples={}; highlights={}; ++epoch; }
};
inline State& state() { static thread_local State value; return value; }
// One completed rectangle query; no strings, GL calls or extra clock reads.
class HighlightObservation
{
    State* target=state().enabled ? &state() : nullptr;
    Context context=state().context;
    std::uint64_t epoch=state().epoch, lines=0, dimensions=0;
public:
    HighlightObservation()=default;
    HighlightObservation(const HighlightObservation&)=delete;
    HighlightObservation& operator=(const HighlightObservation&)=delete;
    void line() { if(target) ++lines; }
    void dimension() { if(target) ++dimensions; }
    void finish(std::uint64_t rectangles)
    {
        if (!target) return;
        if (target->enabled && target->epoch==epoch)
        {
            auto& value=target->highlights[static_cast<unsigned>(context)];
            ++value.calls; value.lines+=lines; value.dimensions+=dimensions;
            value.rectangles+=rectangles;
            if (!rectangles) { ++value.emptyCalls; value.emptyDimensions+=dimensions; }
        }
        target=nullptr;
    }
};
class Scope
{
    using Clock=std::chrono::steady_clock;
    State* target;
    Stage stage;
    Context context;
    std::uint64_t epoch;
    Clock::time_point start;
public:
    explicit Scope(Stage value) : target(state().enabled ? &state() : nullptr),
        stage(value), context(state().context), epoch(state().epoch),
        start(target ? Clock::now() : Clock::time_point{}) {}
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
    void finish()
    {
        if (!target) return;
        if (target->enabled && target->epoch==epoch)
            target->samples[static_cast<unsigned>(stage)][static_cast<unsigned>(context)].add(
                std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        target=nullptr;
    }
    ~Scope() { finish(); }
};
class ContextScope
{
    Context previous;
public:
    explicit ContextScope(Context value) : previous(state().context) { state().context=value; }
    ContextScope(const ContextScope&)=delete;
    ContextScope& operator=(const ContextScope&)=delete;
    ~ContextScope() { state().context=previous; }
};
}
