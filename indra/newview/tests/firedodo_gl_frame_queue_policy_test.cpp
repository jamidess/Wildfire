// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../../llrender/llglframequeueprobepolicy.h"
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace llgl_frame_queue;
static void require(bool good,const char* label)
{ if(!good) { std::cerr<<"FAIL: "<<label<<std::endl; std::exit(1); } }
struct Api
{
    std::uintptr_t context=7,next=1;
    bool supported=true,creationFails=false;
    double time=0;
    unsigned clockCalls=0,contextCalls=0,availabilityCalls=0,makeCalls=0,polls=0,deletes=0,modeCalls=0;
    std::map<std::uintptr_t,Completion> status;
    std::vector<Report> reports;
    bool available() { ++availabilityCalls; return supported; }
    std::uintptr_t currentContext() { ++contextCalls; return context; }
    double nowMs() { ++clockCalls; return time; }
    std::uintptr_t makeFence() { ++makeCalls; if(creationFails) return 0; status[next]=Completion::Pending; return next++; }
    Completion pollFence(std::uintptr_t sync) { ++polls; return status.at(sync); }
    void deleteFence(std::uintptr_t sync) { ++deletes; status.erase(sync); }
    int swapInterval() { return 0; }
    PresentationMode presentationMode() { ++modeCalls; return {3440,1440,100}; }
    void report(const Report& value) { reports.push_back(value); }
    unsigned work() const { return clockCalls+contextCalls+availabilityCalls+makeCalls+polls+deletes+modeCalls; }
};
static void disabled()
{
    Api api; Probe<Api> probe(api);
    for(unsigned n=0;n<100;++n) { probe.setEnabled(false); probe.markSubmitted();
        const auto swap=probe.beginSwap(); probe.endSwap(swap); probe.beforeContextChange(); probe.shutdown(); }
    require(api.work()==0 && api.reports.empty(),"steady off has zero GL, context, clock or report work");
}
static void boundedAndTiming()
{
    Api api; Probe<Api> probe(api); probe.setEnabled(true);
    require(probe.active()&&api.modeCalls==1,"enabled context captures mode once");
    for(unsigned n=0;n<Probe<Api>::capacity;++n) { api.time=n*10.; probe.markSubmitted(); probe.setEnabled(true); }
    require(probe.pending()==32&&api.makeCalls==32,"fixed marker capacity");
    for(unsigned n=0;n<10;++n) probe.markSubmitted();
    require(api.makeCalls==32,"full ring skips marker creation");
    const auto start=probe.beginSwap(); api.time+=3; probe.endSwap(start);
    const auto second=probe.beginSwap(); api.time+=4; probe.endSwap(second);
    const unsigned previous=api.polls;
    for(auto& entry:api.status) entry.second=Completion::Complete;
    api.time=10001; probe.setEnabled(true);
    require(api.polls-previous==4&&probe.pending()==28&&api.deletes==4,"four polls maximum even when whole ring completes");
    const auto report=api.reports.back();
    require(report.event==std::string("sample")&&report.pending==28&&report.maxPending==32&&report.skipped==10,
        "bounded pending/high-water/skips census");
    require(report.swapCalls==2&&report.swapTotalMs==7&&report.swapMaxMs==4,"CPU swap duration independent of GPU completion");
    require(report.oldestMs==9961&&report.maxCompletionMs==10001&&report.maxCompletionFrameLag>0,
        "oldest and completion age/frame lag");
    require(report.awaitingSwap==0&&report.mode.hertz==100,"later swaps submit prior markers, real mode retained");
    probe.setEnabled(false); require(api.deletes==32&&probe.pending()==0,"disable owns all remaining marker deletion");
    const auto offWork=api.work(); probe.setEnabled(false); probe.markSubmitted();
    require(api.work()==offWork,"steady off after cleanup is zero work");
}
static void submissionAndLifecycle()
{
    Api api; Probe<Api> probe(api); probe.setEnabled(true); probe.markSubmitted();
    api.time=10000; probe.setEnabled(true);
    require(api.reports.back().awaitingSwap==1,"post-swap marker explicitly awaits later swap, not proof of GPU backlog");
    probe.beforeContextChange(); require(api.deletes==1&&!probe.active(),"pre-context-change deletes while owner is current");
    api.context=8; probe.setEnabled(true); probe.markSubmitted();
    require(probe.active()&&api.modeCalls==2,"new context generation captures independent interval/mode");
    api.context=9; probe.setEnabled(true);
    require(!probe.active()&&probe.pending()==1&&api.deletes==1,"unexpected foreign context stops without unsafe deletion");
    const auto count=api.reports.size(); const auto work=api.work(); probe.setEnabled(true); probe.markSubmitted();
    require(api.reports.size()==count&&api.work()==work,"stopped diagnostics do not retry per frame");
    probe.shutdown(); require(api.deletes==1&&probe.pending()==1,"shutdown cannot delete foreign context markers");
    api.context=8; probe.beforeContextChange(); require(api.deletes==2&&probe.pending()==0,"owner context lifecycle safely retries retained cleanup");
}
static void failures()
{
    Api missing; missing.supported=false; Probe<Api> a(missing); a.setEnabled(true);
    require(!a.active()&&missing.reports.size()==1&&missing.clockCalls==0,"missing API fail once before any clock/context work");
    a.setEnabled(true); require(missing.reports.size()==1,"missing API does not repeat");
    Api noContext; noContext.context=0; Probe<Api> b(noContext); b.setEnabled(true);
    require(!b.active()&&noContext.reports.size()==1,"missing context stops");
    b.beforeContextChange(); noContext.context=7; b.setEnabled(true); require(b.active(),"explicit lifecycle reset permits missing-context retry"); b.shutdown();
    Api creation; creation.creationFails=true; Probe<Api> c(creation); c.setEnabled(true); c.markSubmitted();
    require(!c.active()&&c.pending()==0,"fence creation failure stops without fabricated marker"); c.shutdown();
    Api polling; Probe<Api> d(polling); d.setEnabled(true); d.markSubmitted(); polling.status.begin()->second=Completion::Failed;
    d.setEnabled(true); require(!d.active()&&d.pending()==1,"poll failure keeps bounded owner handles for explicit cleanup");
    d.shutdown(); require(d.pending()==0&&polling.deletes==1,"poll failure shutdown cleans once without wait");
}
int main()
{
    disabled(); boundedAndTiming(); submissionAndLifecycle(); failures();
    std::cout<<"[PASS] GL frame queue policy: disabled zero work, bounded32/four-poll FIFO, swap/submission ages, strict owner lifecycle, failure once and cleanup; CPU-only/no GL context"<<std::endl;
}
