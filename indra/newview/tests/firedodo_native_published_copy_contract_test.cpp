// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only fixture. The driver supplies exact production excerpts as .inc
// files beside its frozen private copy; do not compile this template directly.
#include "firedodo_native_completion.h"
#include "firedodo_native_sky_texture.h"
#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>
using HRESULT=std::int32_t;
constexpr HRESULT S_OK=0,S_FALSE=1,E_FAIL=static_cast<HRESULT>(0x80004005u);
constexpr HRESULT E_ABORT=static_cast<HRESULT>(0x80004004u),E_INVALIDARG=static_cast<HRESULT>(0x80070057u);
constexpr HRESULT E_UNEXPECTED=static_cast<HRESULT>(0x8000ffffu),E_OUTOFMEMORY=static_cast<HRESULT>(0x8007000eu);
constexpr HRESULT DXGI_ERROR_DEVICE_REMOVED=static_cast<HRESULT>(0x887a0005u);
constexpr unsigned ERROR_ARITHMETIC_OVERFLOW=534;
inline HRESULT HRESULT_FROM_WIN32(unsigned value){return static_cast<HRESULT>(0x80070000u|value);}
inline bool FAILED(HRESULT value){return value<0;} inline bool SUCCEEDED(HRESULT value){return value>=0;}
struct ID3D12Resource{};
struct D3D12_SHADER_RESOURCE_VIEW_DESC{unsigned marker=123;};
template<class T>struct FakeCom{T* pointer=nullptr;T* Get()const{return pointer;}T* operator->()const{return pointer;}};
struct FakeFence{std::uint64_t completed=0;};
struct FakeSignalQueue{HRESULT result=S_OK;unsigned signals=0;std::uint64_t last=0;
 HRESULT Signal(FakeFence*,std::uint64_t value){++signals;last=value;return result;}};
namespace firedodo_native
{
#include "copy_types.inc"
class NativeCopyQueue
{
    template<class T>using Com=FakeCom<T>;
    static constexpr std::size_t holdsPerVersion=8;
public:
#include "copy_version.inc"
    struct ConsumerTimeline{TimelineKey key{};FakeFence actualFence;FakeSignalQueue actualQueue;
        FakeCom<FakeFence> fence{&actualFence};FakeSignalQueue* queue=&actualQueue;std::uint64_t issued=0;};
    struct State
    {
        NativeCopyQueueConfig config;std::uint64_t owner=55,nextLease=1;
        std::array<Version,1> versions{};std::array<ConsumerTimeline,2> consumers{};
        std::size_t consumerCount=2;CompletionProgress progress{9};ID3D12Resource resource;
        HRESULT failure=S_OK;bool closing=false;mutable unsigned healthCalls=0;unsigned polls=0;
        State(){config.deviceEpoch=9;consumers[0].key={9,2,QueueKind::Direct};consumers[1].key={9,3,QueueKind::Compute};
            (void)progress.registerTimeline({9,1,QueueKind::Copy});(void)progress.recordSubmission({{9,1,QueueKind::Copy},1});
            (void)progress.observe({9,1,QueueKind::Copy},1);for(const auto& c:consumers)(void)progress.registerTimeline(c.key);
            auto& v=versions[0];v.ticket={55,9,1,1,7};v.texture.pointer=&resource;v.used=v.submitted=v.copied=true;
            v.copyCompletion={{9,1,QueueKind::Copy},1};(void)v.requirements.add(v.copyCompletion);}
        HRESULT healthy()const{++healthCalls;return failure;}
        HRESULT poison(HRESULT value){if(SUCCEEDED(failure))failure=FAILED(value)?value:E_FAIL;progress.poison();return failure;}
        ConsumerTimeline* consumer(TimelineKey key){for(auto& c:consumers)if(c.key==key)return &c;return nullptr;}
#include "copy_state.inc"
    };
    std::unique_ptr<State> mState=std::make_unique<State>();
    State& state(){return *mState;}
    NativeCopyTextureTicket ticket()const{return mState->versions[0].ticket;}
    TimelineKey direct()const{return mState->consumers[0].key;}
    TimelineKey compute()const{return mState->consumers[1].key;}
    unsigned pins()const{unsigned n=0;for(const auto& h:mState->versions[0].holds)if(h.active&&h.kind==Hold::Kind::Pin)++n;return n;}
    unsigned holds()const{unsigned n=0;for(const auto& h:mState->versions[0].holds)if(h.active)++n;return n;}
    HRESULT poll(){auto& s=*mState;if(FAILED(s.healthy()))return s.failure;++s.polls;
        for(const auto& c:s.consumers){if(c.fence->completed==completionInvalidValue)return s.poison(DXGI_ERROR_DEVICE_REMOVED);
            if(s.progress.observe(c.key,c.fence->completed)!=CompletionCheck::Ready)return s.poison(E_FAIL);}return S_OK;}
#include "copy_methods.inc"
};
#include "published_source.inc"
struct LogicalContext{bool valid=true;};
class NativeCopyTextureCache
{
    static HRESULT logical(void* context,std::uint64_t resource,std::uint64_t epoch,std::uint64_t generation)noexcept
    {return static_cast<LogicalContext*>(context)->valid&&resource==77&&epoch==9&&generation==4?S_OK:E_ABORT;}
public:
    static HRESULT mint(NativeCopyQueue& queue,LogicalContext& context,NativePublishedCopySource& output)
    {
        NativePublishedCopySource candidate;candidate.mQueue=&queue;candidate.mContext=&context;candidate.mLogicalCheck=&logical;
        candidate.mEpoch=9;candidate.mGeneration=4;candidate.mSnapshot.resource=77;candidate.mSnapshot.revision=9;
        SkyTextureMip mip;mip.width=mip.height=2;mip.bytes.resize(16);candidate.mSnapshot.mips.push_back(std::move(mip));
        const auto hr=queue.pin(queue.ticket(),queue.compute(),candidate.mPin,candidate.mView);
        if(hr==S_OK)output=std::move(candidate);return hr;
    }
};
}
namespace
{
using namespace firedodo_native;
unsigned checks=0,failures=0;struct Group{const char* name;unsigned checks;};std::vector<Group> groups;
void check(bool value,const char* label){++checks;if(!value){++failures;std::cerr<<"ASSERT:"<<label<<'\n';}}
#define C(value,label) check(static_cast<bool>(value),label)
struct Section{const char* name;unsigned before=checks;explicit Section(const char* value):name(value){}
 ~Section(){groups.push_back({name,checks-before});}};
void pinIsNotPermission(){Section group("neutral-pin-is-not-read-permission");NativeCopyQueue q;NativeCopyConsumerLease normal;
 NativeCopyTexturePin pin;NativeCopyTextureView view;CompletionPoint point;
 C(q.acquire(q.ticket(),q.direct(),normal,view)==S_OK,"legacy-read-before-pin");
 C(q.pin(q.ticket(),q.compute(),pin,view)==S_OK&&pin.valid(),"neutral-pin-created");
 C(q.pins()==1&&q.holds()==2,"neutral-pin-counts-lifetime");
 C(view.ticket.serial==1&&view.texture!=nullptr,"pin-physical-view-frozen");
 NativeCopyConsumerLease forged{pin.owner,pin.deviceEpoch,pin.versionSerial,pin.serial,pin.timeline};
 C(q.seal(forged,point)==E_INVALIDARG&&!point.valid(),"neutral-pin-cannot-seal-as-read");
 C(q.cancel(forged)==E_INVALIDARG&&q.pins()==1,"neutral-pin-cannot-cancel-as-read");
 C(q.state().consumers[1].actualQueue.signals==0,"pin-never-signals");
 C(q.cancel(normal)==S_OK,"legacy-read-cancel");C(q.cancel(pin)==S_OK&&!pin.valid(),"pin-cancel-clears-on-success");
 C(q.holds()==0,"neutral-cleanup-complete");}
void orderedHandoff(){Section group("actual-extracted-exclusive-handoff");NativeCopyQueue q;NativeCopyConsumerLease old,read,other;
 NativeCopyTexturePin pin,pin2;NativeCopyTextureView view;CompletionPoint point;
 C(q.acquire(q.ticket(),q.direct(),old,view)==S_OK,"old-direct-read-acquired");
 C(q.pin(q.ticket(),q.compute(),pin,view)==S_OK,"pin-before-direct-drain");
 C(q.promotePinToExclusiveRead(pin,read,view)==S_FALSE&&pin.valid()&&!read.valid(),"unsealed-read-blocks-promotion");
 C(q.state().versions[0].exclusiveIntentSerial==pin.serial,"first-attempt-latches-intent");
 C(q.acquire(q.ticket(),q.direct(),other,view)==S_FALSE,"intent-blocks-new-read");
 C(q.seal(old,point)==S_OK&&point.value==1,"old-direct-actual-signal");
 C(q.state().consumers[0].actualFence.completed==0,"signal-is-not-completion");
 C(q.promotePinToExclusiveRead(pin,read,view)==S_FALSE&&pin.valid(),"sealed-pending-blocks-promotion");
 q.state().consumers[0].actualFence.completed=1;
 C(q.promotePinToExclusiveRead(pin,read,view)==S_OK&&!pin.valid()&&read.valid(),"observed-direct-allows-promotion");
 C(view.texture==&q.state().resource&&view.ticket.revision==7,"promoted-read-exact-physical-n");
 C(q.acquire(q.ticket(),q.direct(),other,view)==S_FALSE,"exclusive-unsealed-blocks-direct");
 C(q.pin(q.ticket(),q.compute(),pin2,view)==S_OK,"another-neutral-pin-allowed");
 NativeCopyConsumerLease read2;
 C(q.promotePinToExclusiveRead(pin2,read2,view)==S_FALSE&&pin2.valid(),"other-exclusive-blocks-promotion");
 C(q.seal(read,point)==S_OK&&point.timeline==q.compute()&&point.value==1,"exclusive-real-compute-seal");
 C(q.acquire(q.ticket(),q.direct(),other,view)==S_FALSE,"sealed-exclusive-still-blocks-direct");
 C(q.promotePinToExclusiveRead(pin2,read2,view)==S_FALSE,"sealed-exclusive-blocks-next-promotion");
 q.state().consumers[1].actualFence.completed=1;
 C(q.promotePinToExclusiveRead(pin2,read2,view)==S_OK&&!pin2.valid(),"observed-compute-allows-next-promotion");
 C(q.cancel(read2)==S_OK,"unexecuted-exclusive-cancel");
 C(q.acquire(q.ticket(),q.direct(),other,view)==S_OK,"normal-read-resumes-after-compute");
 C(q.cancel(other)==S_OK&&q.holds()==0,"handoff-cleanup-complete");}
void retiredPin(){Section group("frozen-retiring-n-remains-promotable");NativeCopyQueue q;NativeCopyTexturePin pin;NativeCopyTextureView view;NativeCopyConsumerLease read;
 C(q.pin(q.ticket(),q.compute(),pin,view)==S_OK,"capture-current-n-pin");q.state().versions[0].retirementRequested=true;
 C(q.ready(q.ticket(),view)==S_FALSE,"retiring-n-not-new-lookup");
 C(q.promotePinToExclusiveRead(pin,read,view)==S_OK,"old-pin-promotes-retiring-n");
 C(view.ticket.serial==1&&view.ticket.revision==7&&q.state().versions[0].retirementRequested,"old-ticket-not-rebound");
 C(q.cancel(read)==S_OK&&q.holds()==0,"retiring-source-read-cancelled");}
void cancellation(){Section group("intent-cancellation-and-neutral-pins");NativeCopyQueue q;NativeCopyTexturePin a,b;NativeCopyTextureView view;NativeCopyConsumerLease old,read,extra;
 C(q.acquire(q.ticket(),q.direct(),old,view)==S_OK,"cancel-fixture-old-read");C(q.pin(q.ticket(),q.compute(),a,view)==S_OK,"cancel-fixture-pin");
 C(q.promotePinToExclusiveRead(a,read,view)==S_FALSE,"cancel-fixture-intent");C(q.cancel(a)==S_OK&&!a.valid(),"intent-pin-cancelled");
 C(q.acquire(q.ticket(),q.direct(),extra,view)==S_OK,"cancelled-intent-unblocks-normal");
 C(q.cancel(old)==S_OK&&q.cancel(extra)==S_OK,"cancel-prior-read-holds");
 C(q.pin(q.ticket(),q.compute(),a,view)==S_OK&&q.pin(q.ticket(),q.compute(),b,view)==S_OK,"two-neutral-pins");
 C(q.promotePinToExclusiveRead(a,read,view)==S_OK,"neutral-pin-does-not-block");C(q.cancel(read)==S_OK,"first-exclusive-cancelled");
 C(q.promotePinToExclusiveRead(b,read,view)==S_OK,"remaining-pin-promotes");C(q.cancel(read)==S_OK&&q.holds()==0,"neutral-promotion-cleanup");}
void failureRetention(){Section group("exclusive-failure-retains-ownership");NativeCopyQueue q;NativeCopyTexturePin pin;NativeCopyTextureView view;NativeCopyConsumerLease read;CompletionPoint point;
 C(q.pin(q.ticket(),q.compute(),pin,view)==S_OK&&q.promotePinToExclusiveRead(pin,read,view)==S_OK,"failure-fixture-exclusive");
 q.state().consumers[1].actualQueue.result=E_ABORT;
 C(q.seal(read,point)==E_ABORT&&!point.valid(),"failed-signal-not-completion");C(q.holds()==1&&q.state().versions[0].exclusiveIntentSerial!=0,"failed-signal-retains-exclusive");
 const auto polls=q.state().polls;C(q.poll()==E_ABORT&&q.state().polls==polls,"known-failure-no-more-observation");
 C(q.cancel(read)==E_ABORT&&q.holds()==1,"known-failure-cannot-release-read");
 NativeCopyQueue lost;C(lost.pin(lost.ticket(),lost.compute(),pin,view)==S_OK&&lost.promotePinToExclusiveRead(pin,read,view)==S_OK,"max-fixture-exclusive");
 C(lost.seal(read,point)==S_OK,"max-fixture-actual-signal");lost.state().consumers[1].actualFence.completed=completionInvalidValue;
 C(lost.poll()==DXGI_ERROR_DEVICE_REMOVED,"max-is-removed-not-completion");C(lost.state().versions[0].used,"max-retains-physical-version");}
void typedSource(){Section group("actual-typed-source-moves-logical-guards");NativeCopyQueue q;LogicalContext context;NativePublishedCopySource source;
 C(NativeCopyTextureCache::mint(q,context,source)==S_OK&&source.valid(),"typed-source-minted");
 C(source.snapshot().resource==77&&source.snapshot().revision==9&&source.physicalTicket().resource==1,"logical-versus-physical-identities");
 C(source.physicalView().texture==&q.state().resource&&source.queue()==&q,"typed-physical-owner-frozen");
 NativePublishedCopySource moved(std::move(source));C(!source.created()&&moved.valid(),"move-empties-source");
 context.valid=false;NativeCopyConsumerLease read;NativeCopyTextureView view;
 C(moved.validateLogical()==E_ABORT&&moved.promote(read,view)==E_ABORT&&moved.valid(),"logical-revoke-before-promotion");
 context.valid=true;C(moved.promote(read,view)==S_OK&&!moved.valid()&&moved.created(),"typed-promotion-consumes-only-pin");
 C(moved.cancel()==E_UNEXPECTED,"promoted-token-cannot-cancel-read");C(q.cancel(read)==S_OK,"real-unexecuted-read-returned");
 moved.completeRead();const auto before=q.state().healthCalls;C(moved.cancel()==S_OK&&q.state().healthCalls==before,"acknowledged-read-cancel-no-query");
 moved=NativePublishedCopySource{};C(!moved.created(),"resolved-token-clears-metadata");
 NativePublishedCopySource a,b;C(NativeCopyTextureCache::mint(q,context,a)==S_OK&&NativeCopyTextureCache::mint(q,context,b)==S_OK,"two-move-protection-pins");
 a=std::move(b);C(a.valid()&&b.valid()&&q.pins()==2,"unresolved-destination-not-overwritten");
 C(a.cancel()==S_OK&&b.cancel()==S_OK&&q.holds()==0,"typed-move-protection-cleanup");
 const auto health=q.state().healthCalls;{NativePublishedCopySource abandoned;C(NativeCopyTextureCache::mint(q,context,abandoned)==S_OK,"abandoned-cpu-pin-fixture");}
 C(q.pins()==1&&q.state().healthCalls==health+1,"destructor-does-not-query-or-cancel");}
void boundaries(){Section group("bounded-pin-slots-and-token-validation");NativeCopyQueue q;std::array<NativeCopyTexturePin,8> pins;NativeCopyTextureView view;NativeCopyConsumerLease read;
 NativeCopyTexturePin invalid;C(q.pin(q.ticket(),q.direct(),invalid,view)==E_INVALIDARG&&!invalid.valid(),"only-registered-compute-pin");
 for(auto& pin:pins)C(q.pin(q.ticket(),q.compute(),pin,view)==S_OK,"bounded-pin-slot-admitted");
 C(q.pins()==8,"eight-pin-bound");C(q.pin(q.ticket(),q.compute(),invalid,view)==S_FALSE&&!invalid.valid(),"ninth-pin-backpressure");
 const auto first=pins[0];C(q.pin(q.ticket(),q.compute(),pins[0],view)==E_INVALIDARG&&pins[0].serial==first.serial,"live-output-not-overwritten");
 auto forged=first;++forged.serial;forged.versionSerial=99;
 C(q.promotePinToExclusiveRead(forged,read,view)==E_INVALIDARG&&!read.valid(),"foreign-pin-cannot-promote");
 for(auto& pin:pins)C(q.cancel(pin)==S_OK&&!pin.valid(),"bounded-pin-slot-returned");C(q.holds()==0,"bounded-cleanup-complete");}
}
int main(){pinIsNotPermission();orderedHandoff();retiredPin();cancellation();failureRetention();typedSource();boundaries();
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"gpu_executed\":false,\"device_calls\":0,\"groups\":[";
 for(std::size_t i=0;i<groups.size();++i){if(i)std::cout<<',';std::cout<<"{\"name\":\""<<groups[i].name<<"\",\"checks\":"<<groups[i].checks<<'}';}
 std::cout<<"]}\n";return failures?1:0;}
