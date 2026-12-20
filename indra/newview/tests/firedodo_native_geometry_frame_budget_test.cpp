// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real portable frame gate. All identities/results are CPU metadata, not GPU rights.
#include "../firedodo_native_geometry_frame_budget.h"
#include <iostream>
#include <vector>
namespace
{
using namespace firedodo_native;
using Check = GeometryFrameBudgetCheck;
unsigned checks = 0, failures = 0;
struct Group { const char* name; unsigned checks; }; std::vector<Group> groups;
void check(bool value, const char* label)
{ ++checks; if (!value) { ++failures; std::cerr << "ASSERT:" << label << '\n'; } }
struct Section
{
    const char* name; unsigned before = checks;
    explicit Section(const char* value) : name(value) {}
    ~Section() { groups.push_back({name,checks-before}); }
};
constexpr auto max64 = (std::numeric_limits<std::uint64_t>::max)();
constexpr auto max32 = (std::numeric_limits<std::uint32_t>::max)();
bool passive(const GeometryFrameBudgetPermit& permit)
{ return !permit.admissionAllowed && !permit.maximumJobs && !permit.maximumPayloadBytes; }
}
int main()
{
    {
        Section section("binding"); GeometryFrameBudget p; GeometryFrameBudgetPermit out{true,9,8,7};
        check(!p.configured() && !p.hasFrame() && !p.epoch() && !p.installationUid(),"unconfigured-state");
        check(p.consume(73,11,0,1,12,out)==Check::NotConfigured,"unconfigured-consume");
        check(passive(out) && out.frame==0,"unconfigured-clears-permit");
        const std::uint64_t bad[4][2]={{0,11},{max64,11},{73,0},{73,max64}};
        for (const auto& identity : bad)
        {
            check(p.configure(identity[0],identity[1])==Check::InvalidIdentity,"invalid-binding");
            check(!p.configured() && !p.hasFrame(),"invalid-binding-preserves");
        }
        check(p.configure(73,11)==Check::Ready,"bind-once");
        check(p.configured() && p.epoch()==73 && p.installationUid()==11,"bound-getters");
        check(p.configure(74,12)==Check::InvalidIdentity,"rebind-cannot-reset");
        check(p.epoch()==73 && p.installationUid()==11 && !p.hasFrame(),"rebind-preserves");
    }
    {
        Section section("scope-and-first-permit"); GeometryFrameBudget p; (void)p.configure(73,11);
        GeometryFrameBudgetPermit out;
        const std::uint64_t bad[4][2]={{0,11},{74,11},{73,0},{73,12}};
        for (const auto& identity : bad)
        {
            check(p.consume(identity[0],identity[1],8,2,512,out)==Check::InvalidIdentity,"wrong-consume-scope");
            check(!p.hasFrame() && passive(out),"wrong-scope-cannot-spend");
        }
        check(p.consume(73,11,8,2,512,out)==Check::Ready,"first-permit");
        check(out.admissionAllowed && out.frame==8 && out.maximumJobs==2 && out.maximumPayloadBytes==512,"effective-caps");
        check(p.hasFrame() && p.lastFrame()==8,"consumed-before-work");
        check(p.consume(73,11,8,100,max64,out)==Check::PollOnly,"same-frame-must-not-reopen");
        check(passive(out),"same-frame-must-not-reopen");
        check(p.consume(74,11,9,2,512,out)==Check::InvalidIdentity,"new-epoch-needs-new-cache");
        check(p.lastFrame()==8 && passive(out),"invalid-epoch-preserves-frame");
    }
    {
        Section section("same-stale-and-zero-caps");
        for (unsigned kind=0;kind<3;++kind)
        {
            GeometryFrameBudget p; (void)p.configure(73,11); GeometryFrameBudgetPermit out;
            check(p.consume(73,11,20,kind==1?2u:0u,kind==1?0ull:(kind==2?0ull:512ull),out)==Check::PollOnly,"zero-cap-passive");
            check(p.hasFrame() && p.lastFrame()==20 && passive(out),"zero-cap-must-consume");
            check(p.consume(73,11,20,2,512,out)==Check::PollOnly,"zero-cap-must-consume");
            check(passive(out),"zero-cap-must-consume");
            check(p.consume(73,11,21,2,512,out)==Check::Ready,"next-frame-recovers-after-zero");
        }
        GeometryFrameBudget p; (void)p.configure(73,11); GeometryFrameBudgetPermit out;
        check(p.consume(73,11,100,1,232,out)==Check::Ready,"permit-before-ordinary-failed-pump");
        // No actual pump/fence is fabricated: the policy has no refund API.
        check(p.consume(73,11,100,2,1024,out)==Check::PollOnly,"same-frame-must-not-reopen");
        check(passive(out),"same-frame-must-not-reopen");
        check(p.lastFrame()==100,"failed-pump-cannot-reset-anchor");
        const std::uint32_t stale[]={99,98,100u+0x80000000u,100u+0x80000001u};
        for (const auto frame : stale)
        {
            check(p.consume(73,11,frame,1,232,out)==Check::PollOnly,"stale-or-ambiguous-passive");
            check(p.lastFrame()==100 && passive(out),"stale-cannot-move-anchor");
        }
        check(p.consume(73,11,101,(std::numeric_limits<unsigned>::max)(),max64,out)==Check::Ready,"full-cap-width");
        check(out.maximumJobs==(std::numeric_limits<unsigned>::max)() && out.maximumPayloadBytes==max64,"full-cap-not-truncated");
    }
    {
        Section section("raw-u32-wrap"); GeometryFrameBudget p; (void)p.configure(73,11); GeometryFrameBudgetPermit out;
        check(p.consume(73,11,max32,1,232,out)==Check::Ready,"max-u32-is-ordinary-frame");
        check(p.lastFrame()==max32 && out.frame==max32,"max-frame-retained");
        check(p.consume(73,11,max32,1,232,out)==Check::PollOnly,"same-frame-must-not-reopen");
        check(p.consume(73,11,0,1,232,out)==Check::Ready,"u32-wrap-forward");
        check(p.lastFrame()==0 && out.frame==0 && out.admissionAllowed,"zero-is-valid-after-wrap");
        check(p.consume(73,11,0,1,232,out)==Check::PollOnly,"same-frame-must-not-reopen");
        check(p.consume(73,11,max32,1,232,out)==Check::PollOnly,"old-max-after-wrap");
        check(p.consume(73,11,1,1,232,out)==Check::Ready,"one-after-wrap");
        check(p.consume(73,11,7,1,232,out)==Check::Ready,"forward-gap");
        check(p.consume(73,11,7u+0x80000000u,1,232,out)==Check::PollOnly,"half-range-is-ambiguous");
        check(p.consume(73,11,7u+0x7fffffffu,1,232,out)==Check::Ready,"largest-forward-distance");
        check(p.lastFrame()==0x80000006u,"largest-forward-anchor");
        check(p.consume(73,11,0,1,232,out)==Check::Ready,"large-forward-wrap");
    }
    {
        Section section("new-install-and-no-refund"); GeometryFrameBudget a,b,c; GeometryFrameBudgetPermit out;
        (void)a.configure(73,11); (void)b.configure(73,12);
        check(a.consume(73,11,42,1,232,out)==Check::Ready,"old-install-first");
        check(b.consume(73,12,42,1,232,out)==Check::Ready,"new-install-independent");
        check(a.consume(73,12,43,1,232,out)==Check::InvalidIdentity,"new-uid-cannot-use-old-policy");
        check(a.lastFrame()==42 && passive(out),"wrong-uid-preserves-old");
        check(a.consume(73,11,42,1,232,out)==Check::PollOnly,"same-frame-must-not-reopen");
        check(passive(out),"same-frame-must-not-reopen");
        check(c.configure(74,13)==Check::Ready,"fresh-epoch-instance");
        check(c.consume(74,13,42,1,232,out)==Check::Ready,"fresh-epoch-quota");
        check(a.epoch()==73 && b.installationUid()==12 && c.epoch()==74,"bindings-stay-separate");
        check(a.configure(73,12)==Check::InvalidIdentity,"no-rebind-refund");
        check(a.lastFrame()==42 && a.installationUid()==11,"no-refund-state");
        check(a.consume(73,11,43,1,232,out)==Check::Ready,"real-next-frame-progress");
    }
    std::cout << "{\"schema\":\"firedodo-geometry-frame-policy-cpu-v1\",\"checks\":" << checks
        << ",\"failures\":" << failures << ",\"device_calls\":0,\"completed_gpu_tokens_constructed\":0,\"groups\":[";
    for (std::size_t i=0;i<groups.size();++i)
    { if (i) std::cout << ','; std::cout << "{\"name\":\"" << groups[i].name << "\",\"checks\":" << groups[i].checks << '}'; }
    std::cout << "]}\n"; return failures?1:0;
}
