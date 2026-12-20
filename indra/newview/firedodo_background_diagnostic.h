// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <atomic>
#include <exception>
#include <functional>
#include <utility>
#include <windows.h>
#include <process.h>

namespace firedodo_native {
// One owned job, no detached thread and no viewer/GL callbacks. Publication
// happens only after the OS thread has exited, not merely after a result flag.
// The larger reserved stack is required by the diagnostic shader compiler.
class BackgroundDiagnostic {
    HANDLE thread=nullptr;
    std::atomic_bool stop{false};
    std::atomic_bool published{false};
    std::function<void(const std::atomic_bool&)> task;
    std::exception_ptr failure;
    static unsigned __stdcall run(void* context) noexcept {
        auto& self=*static_cast<BackgroundDiagnostic*>(context);
        try {self.task(self.stop);}catch(...) {self.failure=std::current_exception();}
        self.published.store(true,std::memory_order_release);
        return 0;
    }
public:
    BackgroundDiagnostic()=default;
    BackgroundDiagnostic(const BackgroundDiagnostic&)=delete;
    BackgroundDiagnostic& operator=(const BackgroundDiagnostic&)=delete;
    ~BackgroundDiagnostic() {cancel();join();}
    bool start(std::function<void(const std::atomic_bool&)> work) {
        if(thread || !work)return false;
        stop.store(false);published.store(false);failure=nullptr;task=std::move(work);
        thread=reinterpret_cast<HANDLE>(_beginthreadex(nullptr,8u*1024u*1024u,
            run,this,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr));
        if(!thread) {task={};return false;}
        return true;
    }
    void cancel() noexcept {stop.store(true,std::memory_order_relaxed);}
    bool cancelled() const noexcept {return stop.load(std::memory_order_relaxed);}
    // Frame polling MUST use this zero-wait path; join is only for final exit.
    bool retire() noexcept {
        if(!thread)return true;
        if(WaitForSingleObject(thread,0)!=WAIT_OBJECT_0)return false;
        if(!published.load(std::memory_order_acquire))return false;
        CloseHandle(thread);thread=nullptr;task={};return true;
    }
    void join() noexcept {
        if(thread) {
            WaitForSingleObject(thread,INFINITE);
            (void)published.load(std::memory_order_acquire);
            CloseHandle(thread);thread=nullptr;task={};
        }
    }
    bool failed() const noexcept {return failure!=nullptr;} // only after retirement
};
} // namespace firedodo_native
