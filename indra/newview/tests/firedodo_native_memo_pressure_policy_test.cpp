// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real portable scoped pressure policy/controller; synthetic CPU observations.
#include "../firedodo_native_memo_pressure_policy.h"
#include <iostream>
#include <vector>
namespace
{
using namespace firedodo_native;
using firedodo_gpu::BudgetSnapshot;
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
BudgetSnapshot sample(std::uint64_t serial, std::uint64_t usage = 800, std::uint64_t budget = 1000)
{
    BudgetSnapshot s; s.attempted = s.scopeValid = s.luidKnown = true;
    s.backendEpoch = 73; s.luidLow = 11; s.luidHigh = -3; s.nodeIndex = 0; s.serial = serial;
    s.ageSeconds = 0.1; s.result = 0; s.local.known = true; s.local.result = 0;
    s.local.usageBytes = usage; s.local.budgetBytes = budget; return s;
}
void configure(NativeMemoPressurePolicy& p, std::uint64_t context = 501)
{ p.configure(73,11,-3,context); }
void activate(NativeMemoPressurePolicy& p, std::uint64_t serial = 1)
{ configure(p); (void)p.observe(sample(serial,1100)); }
}
int main()
{
    {
        Section group("binding-and-valid-local"); NativeMemoPressurePolicy p;
        check(!p.observe(sample(1)),"unconfigured-rejects");
        check(p.contextUid() == 0,"empty-context"); configure(p);
        check(p.contextUid() == 501,"configured-context");
        check(p.observe(sample(1)),"valid-local-observed");
        check(p.sampleValid() && !p.active() && p.serial() == 1 && p.ageSeconds() == 0.1,"healthy-state");
        auto partial = sample(2); partial.nonLocal.known = false; partial.nonLocal.result = partial.result = -2;
        check(p.observe(partial),"partial-local-still-valid");
        check(!p.active() && p.serial() == 2,"partial-local-state");
        p.configure(74,11,-3,502); check(!p.observe(sample(1)),"old-epoch-rejected");
        auto rebound = sample(1); rebound.backendEpoch = 74; check(p.observe(rebound),"new-epoch-accepted");
        configure(p,503); check(p.serial() == 0 && !p.active() && p.contextUid() == 503,"fresh-install-resets");
    }
    {
        Section group("scope-invalid-preserves");
        for (unsigned field = 0; field < 8; ++field)
        {
            NativeMemoPressurePolicy p; activate(p); auto bad = sample(2);
            if (field == 0) bad.attempted = false; else if (field == 1) bad.scopeValid = false;
            else if (field == 2) bad.luidKnown = false; else if (field == 3) ++bad.backendEpoch;
            else if (field == 4) bad.nodeIndex = 1; else if (field == 5) ++bad.luidLow;
            else if (field == 6) ++bad.luidHigh; else bad.backendEpoch = 0;
            check(p.active() && p.serial() == 1,"scope-seed-active");
            check(!p.observe(bad),"unknown-must-preserve-pressure");
            check(p.active() && p.serial() == 1 && !p.sampleValid(),"unknown-must-preserve-pressure");
        }
    }
    {
        Section group("unknown-and-failed-local-preserves");
        for (unsigned field = 0; field < 16; ++field)
        {
            NativeMemoPressurePolicy p; activate(p,10); auto bad = sample(11);
            if (field == 0) bad.ageSeconds = (std::numeric_limits<double>::quiet_NaN)();
            else if (field == 1) bad.ageSeconds = (std::numeric_limits<double>::infinity)();
            else if (field == 2) bad.ageSeconds = -1; else if (field == 3) bad.ageSeconds = 7;
            else if (field == 4) bad.serial = 0;
            else if (field == 5) bad.serial = (std::numeric_limits<std::uint64_t>::max)();
            else if (field == 6) bad.serial = 9; else if (field == 7) bad.local.known = false;
            else if (field == 8) bad.local.result = -1; else if (field == 9) bad.local.budgetBytes = 0;
            else if (field == 10) { bad.result = -3; bad.nonLocal.result = -2; }
            else if (field == 11) { bad.result = bad.nonLocal.result = -2; bad.nonLocal.known = true; }
            else if (field == 12) bad.result = static_cast<std::int32_t>(0x887A0005u);
            else if (field == 13) bad.local.result = static_cast<std::int32_t>(0x887A0007u);
            else if (field == 14) bad.result = bad.nonLocal.result = static_cast<std::int32_t>(0x887A0006u);
            else bad.result = bad.nonLocal.result = static_cast<std::int32_t>(0x887A0020u);
            check(p.active() && p.serial() == 10,"unknown-seed-active");
            check(!p.observe(bad),"unknown-must-preserve-pressure");
            check(p.active() && p.serial() == 10 && !p.sampleValid(),"unknown-must-preserve-pressure");
        }
    }
    {
        Section group("sample-hysteresis-and-duplicate"); NativeMemoPressurePolicy p; configure(p);
        check(p.observe(sample(1,960)),"near-valid");
        check(!p.active() && p.decision().nearSamples == 1,"near-first-only");
        for (unsigned repeat = 0; repeat < 10; ++repeat)
            check(p.observe(sample(1,960)) && !p.decision().newSample && !p.active() && p.decision().nearSamples == 1,"duplicate-no-progress");
        check(p.observe(sample(2,960)) && p.active(),"two-distinct-near-enter");
        check(p.observe(sample(3,0)),"healthy-valid");
        check(p.active() && p.decision().healthySamples == 1,"healthy-first-holds");
        check(p.observe(sample(3,0)) && p.decision().healthySamples == 1,"healthy-duplicate-no-progress");
        check(p.observe(sample(4,0)) && p.active() && p.decision().healthySamples == 2,"healthy-second-holds");
        check(p.observe(sample(5,0)) && !p.active() && p.decision().released,"three-healthy-release");
        check(p.observe(sample(6,1001)) && p.active() && p.decision().entered,"overassigned-immediate");
        check(p.observe(sample(7,901)) && p.active() && !p.decision().healthySamples,"healthy-reserve-boundary-above");
        check(p.observe(sample(8,900)) && p.active() && p.decision().healthySamples == 1,"healthy-reserve-boundary-equal");
        check(p.observe(sample(9,900)) && p.active(),"healthy-reserve-second");
        check(p.observe(sample(10,900)) && !p.active(),"healthy-reserve-third");
    }
    {
        Section group("invalid-between-near-and-recovery"); NativeMemoPressurePolicy p; configure(p);
        check(p.observe(sample(1,960)),"unknown-must-preserve-pressure");
        check(!p.active() && p.decision().nearSamples == 1,"unknown-must-preserve-pressure");
        auto bad = sample(2,0); bad.ageSeconds = 7;
        check(!p.observe(bad),"unknown-must-preserve-pressure");
        check(!p.active() && p.serial() == 1 && p.decision().nearSamples == 1,"unknown-must-preserve-pressure");
        check(p.observe(sample(2,960)) && p.active(),"unknown-must-preserve-pressure");
        check(p.observe(sample(3,0)),"unknown-must-preserve-pressure");
        check(p.active() && p.decision().healthySamples == 1,"unknown-must-preserve-pressure");
        bad = sample(4,0); bad.local.known = false;
        check(!p.observe(bad),"unknown-must-preserve-pressure");
        check(p.active() && p.serial() == 3 && p.decision().healthySamples == 1,"unknown-must-preserve-pressure");
        check(p.observe(sample(4,0)) && p.active() && p.decision().healthySamples == 2,"unknown-must-preserve-pressure");
        check(p.observe(sample(5,0)) && !p.active(),"unknown-must-preserve-pressure");
    }
    {
        Section group("scope-rebind-and-extremes"); NativeMemoPressurePolicy p; activate(p,100);
        check(p.active() && p.serial() == 100,"before-rebind-active");
        configure(p,502); check(!p.active() && p.serial() == 0 && p.contextUid() == 502,"same-epoch-new-install-empty");
        check(p.observe(sample(1)) && !p.active(),"new-install-serial-one");
        p.configure(74,12,-4,503); check(!p.observe(sample(2)),"old-binding-rejected");
        auto next = sample(1,1100); next.backendEpoch = 74; next.luidLow = 12; next.luidHigh = -4;
        check(p.observe(next) && p.active(),"new-binding-overassigned");
        next.serial = 2; next.local.usageBytes = (std::numeric_limits<std::uint64_t>::max)(); next.local.budgetBytes = next.local.usageBytes-1;
        check(p.observe(next) && p.active(),"large-accounting-no-overflow");
        check(p.decision().reserveBytes == firedodo_gpu::TexturePressureController::maxReserveBytes,"reserve-cap");
        next.serial = 3; next.local.budgetBytes = 1; next.local.usageBytes = 0;
        check(p.observe(next) && p.active(),"tiny-positive-budget-first");
        next.serial = 4; check(p.observe(next) && p.active(),"tiny-positive-budget-second");
        next.serial = 5; check(p.observe(next) && !p.active(),"tiny-positive-budget-third");
        next.serial = 6; next.ageSeconds = 6; check(p.observe(next),"inclusive-age-six");
        next.serial = 7; next.ageSeconds = 6.000001;
        check(!p.observe(next) && p.serial() == 6,"unknown-must-preserve-pressure");
        next.ageSeconds = 0; next.local.budgetBytes = next.local.usageBytes = 500;
        check(p.observe(next) && !p.active() && p.decision().nearSamples == 1,"budget-equality-first-near");
        next.serial = 8; check(p.observe(next) && p.active(),"budget-equality-second-near");
        next.serial = 9; next.ageSeconds = 5.9; next.nonLocal.known = true; next.nonLocal.result = 0;
        check(p.observe(next),"fully-known-valid");
    }
    std::cout << "{\"checks\":" << checks << ",\"failures\":" << failures
        << ",\"completed_gpu_tokens_constructed\":0,\"device_calls\":0,\"groups\":[";
    for (std::size_t i = 0; i < groups.size(); ++i)
    { if (i) std::cout << ','; std::cout << "{\"name\":\"" << groups[i].name << "\",\"checks\":" << groups[i].checks << '}'; }
    std::cout << "]}\n"; return failures ? 1 : 0;
}
