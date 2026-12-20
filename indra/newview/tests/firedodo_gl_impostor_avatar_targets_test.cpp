// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_avatar_targets.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <vector>

namespace impostor_targets_test {
using firedodo_native::ImpostorAvatarDrawBufferScope;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock {
    int framebuffer=17,maximum=8,error=0; unsigned queries=0,drawCalls=0,errorQueries=0;
    unsigned failedQuery=0; std::set<unsigned> failedDraws;
    std::array<std::uint32_t,32> selections{};
    std::vector<int> drawCounts;
    std::vector<std::array<std::uint32_t,32>> submittedSelections;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(int,const std::uint32_t*)> glDrawBuffers;
    std::function<unsigned()> glGetError;
    Mock() {
        selections[0]=0x8ce0; selections[1]=0x8ce5; selections[3]=0x8ce1;
        glGetIntegerv=[this](std::uint32_t name,int* output) {
            ++queries; if(name==failedQuery) { error=0x502; return; }
            if(name==0x8ca6) *output=framebuffer;
            else if(name==0x8824) *output=maximum;
            else if(name>=0x8825 && name<0x8825+32) *output=static_cast<int>(selections[name-0x8825]);
            else error=0x500;
        };
        glDrawBuffers=[this](int count,const std::uint32_t* inputs) {
            ++drawCalls; drawCounts.push_back(count); std::array<std::uint32_t,32> submitted{};
            if(count<=0 || count>32 || !inputs) { error=0x501; return; }
            std::copy_n(inputs,count,submitted.begin()); submittedSelections.push_back(submitted);
            if(failedDraws.count(drawCalls)) { error=0x502; return; }
            selections=submitted;
        };
        glGetError=[this]() { ++errorQueries; const auto result=static_cast<unsigned>(error); error=0; return result; };
    }
};
static void rejected(const std::function<void(Mock&)>& change,const char* label) {
    Mock api; change(api); const auto before=api.selections; ImpostorAvatarDrawBufferScope scope;
    check(!scope.begin(api)&&!scope.active()&&!scope.readyForDraw()&&api.drawCalls==0&&api.selections==before&&std::strlen(scope.diagnostic())>0,label);
}
static void run() {
    Mock api; const auto prior=api.selections; ImpostorAvatarDrawBufferScope scope;
    check(scope.begin(api)&&scope.active()&&scope.readyForDraw()&&api.queries==10&&api.drawCalls==1&&api.drawCounts[0]==1&&
        api.selections[0]==0x8ce0&&std::all_of(api.selections.begin()+1,api.selections.end(),[](auto value){return value==0;}),
        "generation scope snapshots every actual draw-buffer slot then selects only attachment zero");
    const auto queries=api.queries,draws=api.drawCalls;
    check(!scope.begin(api)&&scope.active()&&scope.readyForDraw()&&api.queries==queries&&api.drawCalls==draws,
        "reentrant begin refuses before queries/mutations without replacing the original restore ticket");
    check(scope.end(api)&&!scope.active()&&!scope.readyForDraw()&&api.drawCounts.back()==8&&api.selections==prior,
        "scope restores exact noncontiguous attachment selections and GL_NONE slots, not a guessed contiguous MRT array");
    const auto endedQueries=api.queries,endedDraws=api.drawCalls;
    check(!scope.end(api)&&api.queries==endedQueries&&api.drawCalls==endedDraws,"inactive end refuses without GL queries or mutation");
    Mock main; ImpostorAvatarDrawBufferScope untouched;
    const auto beginIfGeneration=[&](bool generation) { return generation?untouched.begin(main):true; };
    check(beginIfGeneration(false)&&main.queries==0&&main.drawCalls==0&&!untouched.active(),"outer main-view gate performs no target-scope query or mutation");
    for(int maximum:{1,32}) { Mock bound; bound.maximum=maximum; if(maximum==32) bound.selections[31]=0x8ce7;
        const auto saved=bound.selections; ImpostorAvatarDrawBufferScope exact;
        // Slots outside GL_MAX_DRAW_BUFFERS are not part of framebuffer state.
        auto expected=saved; for(int i=maximum;i<32;++i) expected[static_cast<std::size_t>(i)]=0;
        check(exact.begin(bound)&&bound.queries==static_cast<unsigned>(maximum+2)&&exact.end(bound)&&bound.drawCounts.back()==maximum&&bound.selections==expected,
            "one-slot and maximum32-slot source draw-buffer limits restore their complete admitted state");
    }
    Mock highName; highName.framebuffer=-17; ImpostorAvatarDrawBufferScope rawName;
    check(rawName.begin(highName)&&rawName.end(highName),"nonzero framebuffer name bits survive the signed integer GL query without an invented positive-name requirement");
    for(int maximum:{0,-1,33}) rejected([maximum](Mock& a){a.maximum=maximum;},"zero/negative/over-budget draw-buffer limits reject before mutation");
    rejected([](Mock& a){a.framebuffer=0;},"default framebuffer is outside impostor target scope");
    rejected([](Mock& a){a.selections[0]=0;},"output zero GL_NONE refuses instead of inventing attachment-zero routing");
    rejected([](Mock& a){a.selections[0]=0x8ce2;},"different output-zero attachment mapping refuses before mutation");
    rejected([](Mock& a){a.glGetIntegerv={};},"missing target query entry point refuses");
    rejected([](Mock& a){a.glDrawBuffers={};},"missing draw-buffer mutation entry point refuses");
    rejected([](Mock& a){a.glGetError={};},"missing source error observer refuses");
    for(unsigned name:{0x8ca6u,0x8824u,0x8825u,0x882cu}) rejected([name](Mock& a){a.failedQuery=name;},"framebuffer/count/first/last selection query errors reject atomically");
    Mock retry; retry.failedQuery=0x8828; ImpostorAvatarDrawBufferScope corrected;
    check(!corrected.begin(retry)&&!corrected.active()&&retry.drawCalls==0,"partial source selection query initially refuses");
    retry.failedQuery=0; const auto retryPrior=retry.selections;
    check(corrected.begin(retry)&&corrected.end(retry)&&retry.selections==retryPrior,"same scope captures corrected source after failed preflight");
    Mock narrow; narrow.failedDraws={1}; const auto narrowPrior=narrow.selections; ImpostorAvatarDrawBufferScope rolledBack;
    check(!rolledBack.begin(narrow)&&!rolledBack.active()&&!rolledBack.readyForDraw()&&narrow.drawCalls==2&&narrow.selections==narrowPrior&&
        std::strcmp(rolledBack.diagnostic(),"impostor-avatar-target-narrow-failed-restored")==0,"failed target narrowing restores the exact prior selections before rejecting the draw");
    narrow.failedDraws.clear(); check(rolledBack.begin(narrow)&&rolledBack.end(narrow)&&narrow.selections==narrowPrior,"narrowing failure with successful rollback permits corrected begin retry");
    Mock rollback; rollback.failedDraws={1,2}; const auto rollbackPrior=rollback.selections; ImpostorAvatarDrawBufferScope pending;
    check(!pending.begin(rollback)&&pending.active()&&!pending.readyForDraw()&&std::strcmp(pending.diagnostic(),"impostor-avatar-target-narrow-and-restore-failed")==0,
        "failed narrowing plus failed rollback retains its restore ticket and cannot authorize a draw");
    rollback.failedDraws.clear(); check(pending.end(rollback)&&!pending.active()&&rollback.selections==rollbackPrior,"pending failed rollback restores on explicit corrected end retry");
    Mock wrong; const auto wrongPrior=wrong.selections; ImpostorAvatarDrawBufferScope bound;
    check(bound.begin(wrong),"bound scope for framebuffer restore guard"); ++wrong.framebuffer; const auto wrongCalls=wrong.drawCalls;
    check(!bound.end(wrong)&&bound.active()&&wrong.drawCalls==wrongCalls,"framebuffer mismatch refuses to mutate another render target and retains the restore ticket");
    --wrong.framebuffer; check(bound.end(wrong)&&wrong.selections==wrongPrior,"same framebuffer permits corrected restore retry");
    Mock restore; const auto restorePrior=restore.selections; ImpostorAvatarDrawBufferScope ending;
    check(ending.begin(restore),"restore failure fixture begins with an actual narrow mapping"); restore.failedDraws={2};
    check(!ending.end(restore)&&ending.active()&&ending.readyForDraw()&&std::strcmp(ending.diagnostic(),"impostor-avatar-target-restore-failed")==0,
        "failed end restoration is diagnosed and retains exact saved selections for retry");
    restore.failedDraws.clear(); check(ending.end(restore)&&restore.selections==restorePrior,"corrected end retry restores exact source MRT mapping");
    Mock restoreQuery; ImpostorAvatarDrawBufferScope queryRetry; check(queryRetry.begin(restoreQuery),"restore query failure fixture narrows first");
    restoreQuery.failedQuery=0x8ca6; const auto restoreQueryDraws=restoreQuery.drawCalls;
    check(!queryRetry.end(restoreQuery)&&queryRetry.active()&&restoreQuery.drawCalls==restoreQueryDraws,"end framebuffer query error retains restore ticket without target mutation");
    restoreQuery.failedQuery=0; check(queryRetry.end(restoreQuery),"corrected framebuffer query permits exact end restoration");
    for(unsigned missing=0;missing<3;++missing) { Mock entries; ImpostorAvatarDrawBufferScope held; check(held.begin(entries),"missing restore entry fixture narrows first");
        const auto get=entries.glGetIntegerv; const auto draw=entries.glDrawBuffers; const auto error=entries.glGetError;
        if(missing==0) entries.glGetIntegerv={}; else if(missing==1) entries.glDrawBuffers={}; else entries.glGetError={};
        const auto before=entries.drawCalls; check(!held.end(entries)&&held.active()&&entries.drawCalls==before,"missing end entry point preserves pending restoration without mutation");
        entries.glGetIntegerv=get; entries.glDrawBuffers=draw; entries.glGetError=error; check(held.end(entries),"restored API entry point permits corrected end retry");
    }
    const auto beginWithRecovery=[](bool generation,ImpostorAvatarDrawBufferScope& ticket,Mock& source) {
        if(!generation) return true;
        if(ticket.active()&&!ticket.end(source)) return false;
        return ticket.begin(source);
    };
    Mock recover; const auto recoverPrior=recover.selections; ImpostorAvatarDrawBufferScope recovery;
    check(recovery.begin(recover),"begin-time recovery fixture narrows a source target"); recover.failedDraws={2};
    check(!recovery.end(recover)&&recovery.active(),"begin-time recovery fixture leaves an explicit failed-end ticket");
    recover.failedDraws.clear(); const auto recoverDraws=recover.drawCalls;
    check(beginWithRecovery(true,recovery,recover)&&recovery.readyForDraw()&&recover.drawCalls==recoverDraws+2&&
        recover.drawCounts[recoverDraws]==8&&recover.drawCounts[recoverDraws+1]==1,
        "next generation begin restores the retained same-framebuffer ticket before narrowing a new scope");
    check(recovery.end(recover)&&recover.selections==recoverPrior,"recovered scope preserves the original complete MRT selections");
    Mock destroyed; ImpostorAvatarDrawBufferScope discarded;
    check(discarded.begin(destroyed),"all-target-reset fixture starts with a pending source restore ticket");
    ++destroyed.framebuffer; const auto crossTargetDraws=destroyed.drawCalls;
    check(!beginWithRecovery(true,discarded,destroyed)&&discarded.active()&&destroyed.drawCalls==crossTargetDraws,
        "begin-time recovery refuses to mutate a different framebuffer or replace its pending ticket");
    const auto pendingQueries=destroyed.queries,pendingDraws=destroyed.drawCalls,pendingErrors=destroyed.errorQueries;
    check(beginWithRecovery(false,discarded,destroyed)&&discarded.active()&&destroyed.queries==pendingQueries&&
        destroyed.drawCalls==pendingDraws&&destroyed.errorQueries==pendingErrors,
        "main-view gate skips even pending-ticket recovery and performs no GL calls");
    // Simulate the explicit all-target release/reset, not an ordinary FBO swap.
    discarded.discardForDestroyedTargets();
    check(!discarded.active()&&!discarded.readyForDraw()&&std::strlen(discarded.diagnostic())==0&&
        destroyed.queries==pendingQueries&&destroyed.drawCalls==pendingDraws&&destroyed.errorQueries==pendingErrors,
        "all-target destruction discards pending selections and diagnostics without any GL call");
    destroyed.maximum=4; destroyed.selections.fill(0); destroyed.selections[0]=0x8ce0; destroyed.selections[2]=0x8ce6;
    const auto replacementPrior=destroyed.selections;
    check(beginWithRecovery(true,discarded,destroyed)&&discarded.end(destroyed)&&destroyed.drawCounts.back()==4&&destroyed.selections==replacementPrior,
        "new target after explicit destruction captures and restores its own selections rather than the discarded prior target");
    const auto inactiveQueries=destroyed.queries,inactiveDraws=destroyed.drawCalls,inactiveErrors=destroyed.errorQueries;
    discarded.discardForDestroyedTargets();
    check(!discarded.active()&&!discarded.readyForDraw()&&std::strlen(discarded.diagnostic())==0&&
        destroyed.queries==inactiveQueries&&destroyed.drawCalls==inactiveDraws&&destroyed.errorQueries==inactiveErrors,
        "repeated all-target-reset discard remains allocation-free and makes no GL calls");
    std::cout<<"[PASS] Impostor avatar target scope CPU/mock="<<checks<<" GLContexts=0 devices=0 mainQueries=0"<<std::endl;
}
}
int main() { impostor_targets_test::run(); return 0; }
