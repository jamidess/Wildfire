// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable draw-policy contract only; real sampler descriptors/draws are GPU-tested.
#include "../firedodo_native_finalized_sampling_policy.h"
#include <array>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks = 0, failures = 0;
struct Group { const char* name; unsigned checks; };
std::vector<Group> groups;
void check(bool value, const char* label)
{
    ++checks;
    if (!value) { ++failures; std::cerr << "ASSERT:" << label << '\n'; }
}
struct Section
{
    const char* name; unsigned before = checks;
    explicit Section(const char* value) : name(value) {}
    ~Section() { groups.push_back({name, checks - before}); }
};
}

int main()
{
    using Policy = NativeFinalizedSamplingPolicy;
    constexpr std::array<SkyTextureFilter, 4> filters{{SkyTextureFilter::Point, SkyTextureFilter::Linear,
        SkyTextureFilter::Trilinear, SkyTextureFilter::NearestMipLinear}};
    {
        Section group("stable-modes-and-default");
        check(static_cast<unsigned>(Policy::PreserveCaptured) == 0, "preserve-mode-zero");
        check(static_cast<unsigned>(Policy::GeneratedTrilinear) == 1, "generated-mode-one");
        const Policy empty{};
        check(empty == Policy::PreserveCaptured, "value-initialized-policy-preserves");
        check(validNativeFinalizedSamplingPolicy(Policy::PreserveCaptured), "preserve-valid");
        check(validNativeFinalizedSamplingPolicy(Policy::GeneratedTrilinear), "generated-valid");
        check(SkyTextureSnapshot{}.filter == SkyTextureFilter::Linear, "source-default-still-linear");
    }
    {
        Section group("captured-filter-compatibility");
        for (auto filter : filters)
            check(nativeFinalizedSamplingSupportsFilter(Policy::PreserveCaptured, filter), "captured-filter-contract");
    }
    {
        Section group("generated-linear-only");
        const std::array<bool, 4> expected{{false, true, false, false}};
        for (std::size_t index = 0; index < filters.size(); ++index)
            check(nativeFinalizedSamplingSupportsFilter(Policy::GeneratedTrilinear, filters[index]) == expected[index],
                "generated-filter-contract");
    }
    {
        Section group("invalid-enums-fail-closed");
        constexpr auto invalid = (std::numeric_limits<unsigned>::max)();
        for (unsigned value : {2u, 3u, 255u, invalid})
        {
            const auto policy = static_cast<Policy>(value);
            check(!validNativeFinalizedSamplingPolicy(policy), "invalid-policy");
            check(!nativeFinalizedSamplingSupportsFilter(policy, SkyTextureFilter::Linear), "invalid-policy-linear-filter");
        }
        for (unsigned value : {4u, 5u, 255u, invalid})
        {
            const auto filter = static_cast<SkyTextureFilter>(value);
            check(!nativeFinalizedSamplingSupportsFilter(Policy::PreserveCaptured, filter), "invalid-captured-filter");
            check(!nativeFinalizedSamplingSupportsFilter(Policy::GeneratedTrilinear, filter), "invalid-generated-filter");
        }
    }
    std::cout << "{\"checks\":" << checks << ",\"failures\":" << failures
        << ",\"completed_gpu_tokens_constructed\":0,\"device_calls\":0,\"groups\":[";
    for (std::size_t index = 0; index < groups.size(); ++index)
    {
        if (index) std::cout << ',';
        std::cout << "{\"name\":\"" << groups[index].name << "\",\"checks\":" << groups[index].checks << '}';
    }
    std::cout << "]}\n";
    return failures ? 1 : 0;
}
