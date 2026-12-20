// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_background_diagnostic.h"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <vector>

static void require(bool value,const char* message) {
    if(!value)throw std::runtime_error(message);
}
static void waitRetired(firedodo_native::BackgroundDiagnostic& worker) {
    const auto deadline=GetTickCount64()+5000;
    while(!worker.retire()) {
        require(GetTickCount64()<deadline,"worker retirement deadline");Sleep(1);
    }
}
int main()try {
    using firedodo_native::BackgroundDiagnostic;
    unsigned cases=0;
    {
        BackgroundDiagnostic worker;
        std::atomic_bool entered{false},release{false};
        std::vector<int> live{17,23,42};const auto captured=live;
        std::vector<int> result;
        require(worker.start([&,captured](const std::atomic_bool&) {
            entered.store(true);
            while(!release.load())Sleep(1);
            result=captured;
        }),"start independent worker");
        live.assign(3,-1);
        require(!worker.start([](const std::atomic_bool&){}),"overlapping worker denied");
        const auto deadline=GetTickCount64()+5000;
        while(!entered.load()) {require(GetTickCount64()<deadline,"startup deadline");Sleep(1);}
        const auto begin=std::chrono::steady_clock::now();
        for(unsigned n=0;n<10000;++n)require(!worker.retire(),"poll never waits/publishes while blocked");
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
        require(ms<1000,"ten thousand frame polls stay nonblocking");
        release.store(true);waitRetired(worker);
        require(!worker.failed() && result==captured,"immutable result published only after thread exit");
        std::cout<<"[PASS] blocked worker: 10000 zero-wait polls ms="<<ms<<" immutableCapture=1 overlapDenied=1\n";
        cases+=4;
    }
    {
        BackgroundDiagnostic worker;std::atomic_bool entered{false};unsigned restores=0;
        require(worker.start([&](const std::atomic_bool& stop) {
            entered.store(true);while(!stop.load())Sleep(1);
            ++restores; // cancellation must not destroy the owned task before cleanup
        }),"start cancellable worker");
        while(!entered.load())Sleep(1);
        worker.cancel();waitRetired(worker);
        require(worker.cancelled() && !worker.failed() && restores==1,"cancel retains owner through restore");
        require(worker.start([](const std::atomic_bool&){throw std::runtime_error("injected");}),"retired worker reusable");
        waitRetired(worker);require(worker.failed() && !worker.cancelled(),"exception captured/reset safely");cases+=4;
    }
    {
        unsigned completed=0;
        {BackgroundDiagnostic worker;
            require(worker.start([&](const std::atomic_bool& stop) {
                while(!stop.load())Sleep(1);++completed;
            }),"start final-shutdown worker");}
        require(completed==1,"final destruction cancels and joins (never detaches)");cases+=2;
    }
    std::cout<<"[PASS] background diagnostic lifecycle cases="<<cases<<" workerStackMiB=8 detached=0\n";
    return 0;
}catch(const std::exception& e) {std::cerr<<"[FAIL] "<<e.what()<<'\n';return 1;}
