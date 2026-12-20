// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual portable inbox, paired legacy/typed admission. No viewer or GPU.
#include "../firedodo_viewer_texture_inbox.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace allocation_test
{
std::atomic<int> remaining{-1};
std::atomic<unsigned> failures{0};
}
// Only this single-threaded test executable replaces allocation. The fail flag
// is armed around one prepareRaw call, after inbox construction, then disarmed
// before assertions/stdio. No production test hook or allocator is changed.
void* operator new(std::size_t bytes)
{
    auto count=allocation_test::remaining.load(std::memory_order_relaxed);
    if(count>=0)
    {
        if(count==0)
        {
            allocation_test::remaining.store(-1,std::memory_order_relaxed);
            ++allocation_test::failures; throw std::bad_alloc();
        }
        allocation_test::remaining.store(count-1,std::memory_order_relaxed);
    }
    if(auto* value=std::malloc(bytes?bytes:1)) return value;
    throw std::bad_alloc();
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* value) noexcept { std::free(value); }
void operator delete[](void* value) noexcept { std::free(value); }
void operator delete(void* value,std::size_t) noexcept { std::free(value); }
void operator delete[](void* value,std::size_t) noexcept { std::free(value); }

namespace
{
using namespace firedodo_native;
using Reason=TexturePrepareRawReason;
unsigned checks=0,failures=0;
unsigned groups=0;std::uint32_t exercisedReasons=0;
void check(bool value,const char* label)
{ ++checks;if(!value){++failures;std::fprintf(stderr,"ASSERT:%s\n",label);} }
void observed(Reason reason)
{ const auto value=static_cast<unsigned>(reason);if(value<20)exercisedReasons|=std::uint32_t{1}<<value; }
std::array<std::uint8_t,64> raw{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}};
ViewerTextureInboxLimits limits(std::size_t entries=4,std::size_t jobs=4,std::uint64_t bytes=64)
{
    ViewerTextureInboxLimits out;out.maxBytes=bytes;out.maxTextureBytes=16;
    out.maxEntries=entries;out.maxJobs=jobs;out.maxExtent=4;
    out.backingBytes=0;out.backingEntries=0;return out;
}
bool same(const ViewerTextureInboxTelemetry& a,const ViewerTextureInboxTelemetry& b)
{
    return a.bytes==b.bytes && a.prepared==b.prepared && a.queued==b.queued && a.accepted==b.accepted &&
        a.rejected==b.rejected && a.coalesced==b.coalesced && a.stale==b.stale && a.removed==b.removed &&
        a.resets==b.resets && a.priorityDrops==b.priorityDrops && a.wantedPops==b.wantedPops &&
        a.uploads==b.uploads && a.backingReplays==b.backingReplays && a.backingMisses==b.backingMisses && a.enabled==b.enabled;
}
struct Pair
{
    ViewerTextureInbox oldApi,typed;
    explicit Pair(ViewerTextureInboxLimits value=limits()):oldApi(value),typed(value){}
    void enable()
    {
        oldApi.configure(true,7);typed.configure(true,7);
        ViewerTextureInbox::Event a,b;
        check(oldApi.tryPop(a)&&typed.tryPop(b)&&a.kind==ViewerTextureInbox::EventKind::Reset&&b.kind==a.kind,"paired initial Reset");
    }
    void equal() { check(same(oldApi.telemetry(),typed.telemetry()),"legacy and typed full telemetry match"); }
    void wanted(std::uint64_t token)
    {
        check(oldApi.setWanted(9,7,10,130,&token,1)==TextureCopyMiss::Ready &&
            typed.setWanted(9,7,10,130,&token,1)==TextureCopyMiss::Ready,"paired wanted lease");
    }
};
struct Args
{
    std::uint64_t token=1;const std::uint8_t* data=raw.data();std::size_t bytes=16;
    std::uint32_t width=2,height=2;unsigned components=4,discard=0;
    ViewerTextureSource source=ViewerTextureSource::CpuReoffer;std::uint64_t stamp=0;
};
struct PreparedPair { ViewerTextureInbox::Prepared oldApi,typed;Reason reason; };
PreparedPair prepare(Pair& pair,const Args& a,Reason expected,bool accepted)
{
    Reason reason=static_cast<Reason>(255);
    auto old=pair.oldApi.prepareRaw(a.token,a.data,a.bytes,a.width,a.height,a.components,a.discard,a.source,a.stamp);
    auto typed=pair.typed.prepareRaw(a.token,a.data,a.bytes,a.width,a.height,a.components,a.discard,a.source,a.stamp,reason);
    observed(reason);
    check(static_cast<bool>(old)==accepted&&static_cast<bool>(typed)==accepted,"paired prepare admission");
    check(reason==expected,"precise per-attempt reason");
    check(old.ownedBytes()==typed.ownedBytes()&&old.revision()==typed.revision(),"paired reservation size and revision");
    pair.equal();return {std::move(old),std::move(typed),reason};
}
void publish(Pair& pair,PreparedPair& prepared,bool expected=true)
{
    check(pair.oldApi.publish(std::move(prepared.oldApi))==expected &&
        pair.typed.publish(std::move(prepared.typed))==expected,"paired publication outcome");
    pair.equal();
}
void empty(Pair& pair)
{
    const auto s=pair.typed.telemetry();pair.equal();
    check(s.bytes==0&&s.prepared==0&&s.queued==0&&s.uploads==0,"all reservations and upload holds returned");
}
void inputReasons()
{
    groups|=1;
    {Pair pair;Args a;auto p=prepare(pair,a,Reason::Disabled,false);empty(pair);}
    {Pair pair;Args a;a.source=ViewerTextureSource::GlUpload;a.token=0;a.data=nullptr;
     auto p=prepare(pair,a,Reason::UploadUnavailable,false);empty(pair);}
    struct InputCase { Reason reason;unsigned change; };
    const std::array<InputCase,9> cases{{{Reason::InvalidResource,0},{Reason::NullPixels,1},{Reason::InvalidExtent,2},
        {Reason::InvalidExtent,3},{Reason::UnsupportedComponents,4},{Reason::ByteCountMismatch,5},
        {Reason::TextureByteLimit,6},{Reason::DiscardOutOfRange,7},{Reason::ByteCountMismatch,8}}};
    for(const auto& test:cases)
    {
        Pair pair;pair.enable();Args a;
        switch(test.change)
        {
        case 0:a.token=0;break;case 1:a.data=nullptr;break;case 2:a.width=0;break;
        case 3:a.width=5;break;case 4:a.components=2;break;case 5:a.bytes=15;break;
        case 6:a.width=3;a.height=2;a.bytes=24;break;case 7:a.discard=32;break;
        case 8:a.bytes=15;a.discard=32;break;default:break;
        }
        auto p=prepare(pair,a,test.reason,false);
        check(pair.typed.telemetry().rejected==0&&pair.typed.telemetry().stale==0,"early validation does not rewrite legacy counters");empty(pair);
    }
    {Pair pair;pair.enable();Args a;a.source=ViewerTextureSource::GlUpload;a.data=nullptr;
     auto p=prepare(pair,a,Reason::NullPixels,false);
     check(pair.typed.telemetry().uploads==0,"implicit upload hold released after invalid pixels");empty(pair);}
}
void sourceAndRemovalReasons()
{
    groups|=2;
    {Pair pair;pair.enable();Args a;a.source=ViewerTextureSource::GlUpload;a.stamp=999;
     auto p=prepare(pair,a,Reason::StaleUpload,false);check(pair.typed.telemetry().stale==1,"stale stamp keeps stale counter");empty(pair);}
    {
        Pair pair;pair.enable();auto old1=pair.oldApi.beginUpload(1),typed1=pair.typed.beginUpload(1);
        auto old2=pair.oldApi.beginUpload(1),typed2=pair.typed.beginUpload(1);
        check(old1&&typed1&&old2&&typed2,"two live upload stamps exist");
        Args a;a.source=ViewerTextureSource::GlUpload;a.stamp=old1.stamp();
        check(old1.stamp()==typed1.stamp()&&old2.stamp()==typed2.stamp(),"paired upload stamps match");
        auto p=prepare(pair,a,Reason::StaleUpload,false);
        a.source=ViewerTextureSource::CpuReoffer;a.stamp=0;
        auto busy=prepare(pair,a,Reason::BusyUpload,false);
        check(pair.typed.telemetry().stale==1&&pair.typed.telemetry().rejected==1&&pair.typed.telemetry().uploads==2,"busy and stale preserve separate counters");
    }
    {Pair pair;pair.enable();pair.oldApi.remove(1);pair.typed.remove(1);Args a;
     auto p=prepare(pair,a,Reason::Removed,false);
     ViewerTextureInbox::Event x,y;
     check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y)&&x.kind==ViewerTextureInbox::EventKind::Remove&&y.kind==x.kind,"rejection retains Remove delivery");empty(pair);}
    {
        Pair pair;pair.enable();Args a;auto p=prepare(pair,a,Reason::Prepared,true);
        pair.oldApi.configure(false,7);pair.typed.configure(false,7);publish(pair,p,false);
        check(p.reason==Reason::Prepared&&p.typed.ownedBytes()==0,"prepare reason is not publication authority after reset");empty(pair);
    }
}
void budgetsAndPriority()
{
    groups|=4;
    const std::array<Reason,3> outcomes{{Reason::EntriesFull,Reason::JobsFull,Reason::ByteBudget}};
    for(unsigned which=0;which<outcomes.size();++which)
    {
        Pair pair(limits(which==0?1:4,which==1?1:4,which==2?16:64));pair.enable();
        {
            Args a;auto held=prepare(pair,a,Reason::Prepared,true);a.token=2;
            auto declined=prepare(pair,a,outcomes[which],false);
            check(pair.typed.telemetry().bytes==16&&pair.typed.telemetry().prepared==1,"rejection retains charged Prepared payload");
        }
        empty(pair);Args a;auto reusable=prepare(pair,a,Reason::Prepared,true);
    }
    {
        Pair pair(limits(2,2,32));pair.enable();Args a;
        auto first=prepare(pair,a,Reason::Prepared,true);publish(pair,first);
        a.token=2;auto second=prepare(pair,a,Reason::Prepared,true);publish(pair,second);
        pair.wanted(3);a.token=3;auto wanted=prepare(pair,a,Reason::Prepared,true);
        check(pair.typed.telemetry().priorityDrops==1&&pair.typed.telemetry().bytes==32,"wanted work preempts exactly one cold pending update");
        publish(pair,wanted);ViewerTextureInbox::Event x,y;
        check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y)&&x.resource==3&&y.resource==3,"wanted update pops before remaining cold update");
        check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y)&&x.resource==2&&y.resource==2,"unpreempted cold update survives");empty(pair);
    }
    {
        Pair pair(limits(1,4,64));pair.enable();Args a;auto held=prepare(pair,a,Reason::Prepared,true);
        pair.wanted(2);a.token=2;auto declined=prepare(pair,a,Reason::EntriesFull,false);
        check(pair.typed.telemetry().priorityDrops==0&&pair.typed.telemetry().prepared==1,"wanted cannot preempt held Prepared");
    }
    {
        Pair pair(limits(1,4,64));pair.enable();pair.oldApi.remove(1);pair.typed.remove(1);pair.wanted(2);
        Args a;a.token=2;auto declined=prepare(pair,a,Reason::EntriesFull,false);
        check(pair.typed.telemetry().priorityDrops==0,"wanted cannot preempt Remove");
    }
    {
        Pair pair(limits(4,1,64));pair.enable();auto old=pair.oldApi.beginUpload(1),typed=pair.typed.beginUpload(1);
        check(old&&typed,"upload hold occupies max upload admission");Args a;a.token=2;a.source=ViewerTextureSource::GlUpload;
        auto declined=prepare(pair,a,Reason::UploadUnavailable,false);
        check(pair.typed.telemetry().uploads==1&&pair.typed.telemetry().rejected==0,"implicit unavailable upload preserves old admission counters");
    }
}
void ownedPixelsAndRetention()
{
    groups|=8;
    auto config=limits();config.backingBytes=32;config.backingEntries=4;
    Pair pair(config);pair.enable();std::array<std::uint8_t,6> rgb{{7,8,9,10,11,12}};
    Args a;a.data=rgb.data();a.bytes=rgb.size();a.width=2;a.height=1;a.components=3;a.source=ViewerTextureSource::GlUpload;
    auto prepared=prepare(pair,a,Reason::Prepared,true);rgb.fill(99);
    check(prepared.typed.ownedBytes()==8&&pair.typed.telemetry().bytes==8,"RGB expansion is charged as RGBA before publication");
    publish(pair,prepared);ViewerTextureInbox::Event x,y;
    check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y),"paired RGB owned event available");
    const std::array<std::uint8_t,8> expected{{7,8,9,255,10,11,12,255}};
    check(x.snapshot.validate()==SkyTextureCheck::Ready&&y.snapshot.validate()==SkyTextureCheck::Ready&&
        x.snapshot.mips.size()==1&&y.snapshot.mips.size()==1&&x.snapshot.mips[0].bytes.size()==8&&y.snapshot.mips[0].bytes.size()==8,"paired snapshots are valid explicit base mip");
    if(x.snapshot.mips.size()==1&&y.snapshot.mips.size()==1&&x.snapshot.mips[0].bytes.size()==8&&y.snapshot.mips[0].bytes.size()==8)
        check(std::memcmp(x.snapshot.mips[0].bytes.data(),expected.data(),8)==0&&std::memcmp(y.snapshot.mips[0].bytes.data(),expected.data(),8)==0,"source mutation cannot alter RGB-expanded copied payload");
    check(x.snapshot.format==SkyTextureFormat::LinearRGBA8&&y.snapshot.format==x.snapshot.format&&
        x.snapshot.lastMip==0u&&y.snapshot.lastMip==0u&&x.snapshot.filter==SkyTextureFilter::Linear,"format filter and mip interpretation preserved");
    auto replayOld=pair.oldApi.reofferRetained(1,7,pair.oldApi.generation(),8);
    auto replayTyped=pair.typed.reofferRetained(1,7,pair.typed.generation(),8);
    check(replayOld.status==TextureReofferStatus::Offered&&replayTyped.status==replayOld.status&&
        replayTyped.copiedBytes==0&&replayTyped.bytes==8,"published owned bytes remain available for charged immutable retention replay");
    check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y)&&y.snapshot.mips.size()==1&&y.snapshot.mips[0].bytes.size()==8,"retained replay delivers actual payload");empty(pair);
    a=Args{};a.source=ViewerTextureSource::GlUpload;auto rgba=prepare(pair,a,Reason::Prepared,true);publish(pair,rgba);
    check(pair.oldApi.tryPop(x)&&pair.typed.tryPop(y)&&x.snapshot.mips.size()==1&&y.snapshot.mips.size()==1&&x.snapshot.mips[0].bytes.size()==16&&y.snapshot.mips[0].bytes.size()==16&&
        std::memcmp(x.snapshot.mips[0].bytes.data(),raw.data(),16)==0&&std::memcmp(y.snapshot.mips[0].bytes.data(),raw.data(),16)==0,"RGBA copy preserves all four source channels");empty(pair);
}
void allocationRollback()
{
    groups|=16;
    for(int failAt=0;failAt<2;++failAt)
    {
        Pair pair;pair.enable();Reason reason=Reason::NotObserved;
        const auto before=allocation_test::failures.load();
        allocation_test::remaining.store(failAt);auto old=pair.oldApi.prepareRaw(1,raw.data(),16,2,2,4,0,ViewerTextureSource::CpuReoffer,0);allocation_test::remaining.store(-1);
        allocation_test::remaining.store(failAt);auto typed=pair.typed.prepareRaw(1,raw.data(),16,2,2,4,0,ViewerTextureSource::CpuReoffer,0,reason);allocation_test::remaining.store(-1);
        observed(reason);
        check(allocation_test::failures.load()==before+2,"each scoped allocation fault actually fired");
        check(!old&&!typed&&reason==Reason::PayloadConstructionFailed,"actual payload construction failure is distinguished");
        check(old.ownedBytes()==0&&typed.ownedBytes()==0,"allocation failure leaves no owned pixels");empty(pair);
        check(pair.typed.telemetry().rejected==0&&pair.typed.telemetry().accepted==0,"allocation rollback preserves legacy counters");
        Args a;auto fresh=prepare(pair,a,Reason::Prepared,true);
        check(fresh.typed.revision()==2,"failed reserved copy burns revision but returns reusable budget");
    }
}
void reasonNames()
{
    groups|=32;
    const std::array<const char*,20> names{{"NotObserved","Prepared","UploadUnavailable","Disabled","InvalidResource","NullPixels",
        "InvalidExtent","UnsupportedComponents","ByteCountMismatch","TextureByteLimit","DiscardOutOfRange","SequenceExhausted",
        "TagExhausted","StaleUpload","BusyUpload","Removed","EntriesFull","JobsFull","ByteBudget","PayloadConstructionFailed"}};
    for(unsigned i=0;i<names.size();++i)
        check(std::strcmp(texturePrepareRawReasonName(static_cast<Reason>(i)),names[i])==0,"all bounded reason names map exactly");
    check(std::strcmp(texturePrepareRawReasonName(static_cast<Reason>(255)),"Unknown")==0,"unknown reason enum is diagnostic Unknown");
}
}
int main()
{
    inputReasons();sourceAndRemovalReasons();budgetsAndPriority();ownedPixelsAndRetention();allocationRollback();reasonNames();
    constexpr auto all=(std::uint32_t{1}<<20)-1;
    constexpr auto unexercised=(std::uint32_t{1}<<static_cast<unsigned>(Reason::NotObserved))|
        (std::uint32_t{1}<<static_cast<unsigned>(Reason::SequenceExhausted))|
        (std::uint32_t{1}<<static_cast<unsigned>(Reason::TagExhausted));
    check(groups==63,"all six actual-header case groups executed");
    check(exercisedReasons==(all&~unexercised),"all seventeen publicly reachable outcome codes exercised");
    std::printf("%u checks, %u failures\n",checks,failures);return failures?1:0;
}
