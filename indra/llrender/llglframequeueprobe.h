// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llglframequeueprobepolicy.h"

#if LL_WINDOWS && !LL_MESA_HEADLESS
#include "llgl.h"
#include "llerror.h"
#include <chrono>

namespace llgl_frame_queue
{
struct WindowsApi
{
    HWND window = nullptr;
    bool available() const { return glFenceSync && glClientWaitSync && glDeleteSync; }
    std::uintptr_t currentContext() const { return reinterpret_cast<std::uintptr_t>(wglGetCurrentContext()); }
    double nowMs() const
    {
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::uintptr_t makeFence() const
    { return reinterpret_cast<std::uintptr_t>(glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0)); }
    Completion pollFence(std::uintptr_t value) const
    {
        const auto status=glClientWaitSync(reinterpret_cast<GLsync>(value),0,0);
        if(status==GL_ALREADY_SIGNALED || status==GL_CONDITION_SATISFIED) return Completion::Complete;
        return status==GL_TIMEOUT_EXPIRED?Completion::Pending:Completion::Failed;
    }
    void deleteFence(std::uintptr_t value) const { glDeleteSync(reinterpret_cast<GLsync>(value)); }
    int swapInterval() const { return wglGetSwapIntervalEXT?wglGetSwapIntervalEXT():-1; }
    PresentationMode presentationMode() const
    {
        PresentationMode result;
        if(!window) return result;
        MONITORINFOEXW monitor={}; monitor.cbSize=sizeof(monitor);
        const auto handle=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
        DEVMODEW mode={}; mode.dmSize=sizeof(mode);
        if(handle && GetMonitorInfoW(handle,reinterpret_cast<MONITORINFO*>(&monitor)) &&
            EnumDisplaySettingsW(monitor.szDevice,ENUM_CURRENT_SETTINGS,&mode))
        {
            result.width=static_cast<int>(mode.dmPelsWidth); result.height=static_cast<int>(mode.dmPelsHeight);
            result.hertz=mode.dmDisplayFrequency>1?static_cast<int>(mode.dmDisplayFrequency):0;
        }
        return result;
    }
    void report(const Report& value) const
    {
        LL_INFOS("Firedodo") << "GLFrameQueueDiagnostic v1 event=" << value.event
            << " frame=" << value.frame << " context=" << value.context
            << " pendingMarkers=" << value.pending << " maxPendingMarkers=" << value.maxPending
            << " inserted=" << value.inserted << " skipped=" << value.skipped
            << " completed=" << value.completed << " awaitingLaterSwap=" << value.awaitingSwap
            << " oldestMs=" << value.oldestMs << " oldestFrameLag=" << value.oldestFrameLag
            << " maxCompletionFrameLag=" << value.maxCompletionFrameLag
            << " maxCompletionMs=" << value.maxCompletionMs
            << " swapCalls=" << value.swapCalls << " swapCpuTotalMs=" << value.swapTotalMs
            << " swapCpuMaxMs=" << value.swapMaxMs << " intervalMs=" << value.intervalMs
            << " actualSwapInterval=" << value.swapInterval
            << " monitorMode=" << value.mode.width << 'x' << value.mode.height << '@' << value.mode.hertz
            << " pollTimeoutNs=0 pollBudget=4 capacity=32 forcedFlush=0 gpuWaitAdded=0"
            << " mainContextMarkersOnly=1 displayCompletionProof=0 globalQueueDepthProof=0" << LL_ENDL;
    }
};
struct LocalState { WindowsApi api; Probe<WindowsApi> probe{api}; };
inline LocalState& localState() { static thread_local LocalState value; return value; }
inline void setEnabled(bool value, void* platformWindow)
{
    auto& state = localState();
    state.api.window = static_cast<HWND>(platformWindow);
    state.probe.setEnabled(value);
}
inline void markSubmitted() { localState().probe.markSubmitted(); }
inline void shutdown() { localState().probe.shutdown(); }
inline void beforeContextChange() { localState().probe.beforeContextChange(); }
class SwapObservation
{
    Probe<WindowsApi>::SwapTicket mTicket;
public:
    SwapObservation():mTicket(localState().probe.beginSwap()) {}
    SwapObservation(const SwapObservation&)=delete;
    SwapObservation& operator=(const SwapObservation&)=delete;
    ~SwapObservation() { localState().probe.endSwap(mTicket); }
};
}
#else
namespace llgl_frame_queue
{
inline void setEnabled(bool, void*) {}
inline void markSubmitted() {}
inline void shutdown() {}
inline void beforeContextChange() {}
class SwapObservation {};
}
#endif
