// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual output metadata policy; no pixels, Device, or completed GPU tokens.
#include "../firedodo_native_finalized_texture.h"
#include <array>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <type_traits>
#include <vector>

namespace
{
using namespace firedodo_native;
using Extent = NativeTextureMipExtent;
using Layout = NativeTextureMipLayout;
using Mode = NativeTextureMipMode;
unsigned checks = 0, failures = 0;
struct Group { const char* name; unsigned checks; };
std::vector<Group> groups;
void require(bool value, const char* label)
{
    ++checks;
    if (!value) { ++failures; std::fprintf(stderr, "ASSERT:%s\n", label); }
}
template<class F> void group(const char* name, F function)
{
    const auto before = checks; function(); groups.push_back({name, checks-before});
}
static_assert(!std::is_constructible<NativeFinalizedTexture, NativeFinalizedTextureInfo>::value,
    "Public CPU metadata must not mint a completed GPU token");
static_assert(noexcept(makeNativeTextureMipLayout(1, 1, Mode::SingleLevel, std::declval<Layout&>())),
    "Shape admission must be noexcept");

bool empty(const Layout& value)
{
    if (value.count || value.logicalBytes) return false;
    for (const auto& e : value.levels) if (e.width || e.height) return false;
    return true;
}
Layout poison()
{
    Layout result; result.count = 0xaabbccddu;
    result.logicalBytes = (std::numeric_limits<std::uint64_t>::max)();
    for (auto& e : result.levels) e = {0xabcdef01u, 0xfedcba98u};
    return result;
}
void defaults()
{
    require(Layout::maxExtent == 16384 && Layout::maxLevels == 15, "fixed-metadata-limits");
    require(empty(Layout{}), "default-layout-empty");
    require(validNativeTextureMipMode(Mode::SingleLevel), "single-mode-known");
    require(validNativeTextureMipMode(Mode::FullChainAreaBox), "full-mode-known");
    require(!validNativeTextureMipMode(static_cast<Mode>(0)), "zero-mode-unknown");
    require(!validNativeTextureMipMode(static_cast<Mode>(3)), "unlisted-mode-unknown");
    require(NativeTextureFinalizePlan{}.mipMode == Mode::SingleLevel, "actual-plan-default-single");
    require(NativeFinalizedTextureInfo{}.mipMode == Mode::SingleLevel, "actual-info-default-single");
}
void fixed(std::uint32_t w, std::uint32_t h, std::initializer_list<Extent> expected,
    std::uint64_t expectedBytes)
{
    Layout actual;
    const bool accepted = makeNativeTextureMipLayout(w, h, Mode::FullChainAreaBox, actual);
    require(accepted, "fixed-chain-accepted");
    bool equal = actual.count == expected.size() && actual.count <= actual.levels.size();
    std::size_t i = 0;
    for (const auto& e : expected)
    {
        equal = equal && i < actual.levels.size() &&
            actual.levels[i].width == e.width && actual.levels[i].height == e.height;
        ++i;
    }
    require(equal, "fixed-chain-topology");
    require(actual.logicalBytes == expectedBytes, "fixed-chain-logical-bytes");
}
void fixedChains()
{
    fixed(1,1,{{1,1}},16);
    fixed(3,2,{{3,2},{1,1}},112);
    fixed(3,3,{{3,3},{1,1}},160);
    fixed(5,3,{{5,3},{2,1},{1,1}},288);
    fixed(7,5,{{7,5},{3,2},{1,1}},672);
    fixed(9,9,{{9,9},{4,4},{2,2},{1,1}},1632);
    fixed(13,9,{{13,9},{6,4},{3,2},{1,1}},2368);
    fixed(1,7,{{1,7},{1,3},{1,1}},176);
    fixed(7,1,{{7,1},{3,1},{1,1}},176);
}
void boundary(std::uint32_t w, std::uint32_t h, unsigned count, std::uint64_t bytes)
{
    Layout actual;
    require(makeNativeTextureMipLayout(w,h,Mode::FullChainAreaBox,actual), "boundary-full-accepted");
    require(actual.count == count, "boundary-full-count");
    const bool terminal = actual.count && actual.count <= actual.levels.size() &&
        actual.levels[0].width == w && actual.levels[0].height == h &&
        actual.levels[actual.count-1].width == 1 && actual.levels[actual.count-1].height == 1;
    require(terminal, "boundary-full-terminal");
    require(actual.logicalBytes == bytes, "boundary-full-logical-bytes");
}
void boundaries()
{
    boundary(1,8192,14,262128);
    boundary(8192,1,14,262128);
    boundary(1,16384,15,524272);
    boundary(16384,1,15,524272);
    boundary(8192,8192,14,1431655760ull);
    boundary(16384,16384,15,5726623056ull);
}
void singles()
{
    const Extent sizes[]={{1,1},{3,3},{5,3},{1,7},{7,1},{1,8192},{8192,1},
        {1,16384},{16384,1},{16384,16384}};
    for (const auto e : sizes)
    {
        Layout actual;
        require(makeNativeTextureMipLayout(e.width,e.height,Mode::SingleLevel,actual), "single-mode-accepted");
        require(actual.count == 1, "single-mode-one-level");
        require(actual.levels[0].width == e.width && actual.levels[0].height == e.height,
            "single-mode-base-extent");
        require(actual.logicalBytes == std::uint64_t(e.width)*e.height*16, "single-mode-bytes");
    }
}
void invalidCase(std::uint32_t w, std::uint32_t h, Mode mode)
{
    auto actual = poison();
    require(!makeNativeTextureMipLayout(w,h,mode,actual), "invalid-request-rejected");
    require(empty(actual), "invalid-output-cleared");
}
void invalidRequests()
{
    constexpr auto max = (std::numeric_limits<std::uint32_t>::max)();
    const Extent sizes[]={{0,0},{0,1},{1,0},{16385,1},{1,16385},{16385,16385},
        {max,1},{1,max},{max,max}};
    for (const auto e : sizes)
        for (const auto mode : {Mode::SingleLevel,Mode::FullChainAreaBox})
            invalidCase(e.width,e.height,mode);
    for (const auto value : {0u,3u,255u,max}) invalidCase(7,5,static_cast<Mode>(value));
}

// Independent original-dimension quotient oracle: no iterative half of the
// previous extent and no call to the production builder/count/byte helper.
Layout reference(std::uint32_t w, std::uint32_t h)
{
    constexpr std::uint32_t divisors[]={1,2,4,8,16,32,64,128,256,512,1024,2048,4096,8192,16384};
    Layout result;
    for (const auto divisor : divisors)
    {
        const auto qx=w/divisor, qy=h/divisor;
        const Extent e{qx ? qx : 1u,qy ? qy : 1u};
        result.levels[result.count++]=e;
        result.logicalBytes += std::uint64_t(e.width)*e.height*16;
        if (e.width == 1 && e.height == 1) break;
    }
    return result;
}
void sweepOne(std::uint32_t w, std::uint32_t h)
{
    const auto expected=reference(w,h); Layout actual;
    require(makeNativeTextureMipLayout(w,h,Mode::FullChainAreaBox,actual), "sweep-full-accepted");
    bool equal=actual.count == expected.count && actual.count <= actual.levels.size();
    for (unsigned i=0;i<expected.count;++i)
        equal=equal && actual.levels[i].width == expected.levels[i].width &&
            actual.levels[i].height == expected.levels[i].height;
    require(equal, "sweep-full-topology");
    require(actual.logicalBytes == expected.logicalBytes, "sweep-full-logical-bytes");
    Layout single;
    require(makeNativeTextureMipLayout(w,h,Mode::SingleLevel,single) && single.count == 1 &&
        single.levels[0].width == w && single.levels[0].height == h &&
        single.logicalBytes == std::uint64_t(w)*h*16, "sweep-single-mode");
}
void smallSweep()
{
    for (std::uint32_t w=1;w<=129;++w)
        for (std::uint32_t h=1;h<=129;++h) sweepOne(w,h);
}
void boundarySweep()
{
    const std::uint32_t sizes[]={1,2,3,4,5,7,8,9,127,128,129,4095,4096,8191,8192,16383,16384};
    for (const auto w : sizes) for (const auto h : sizes) sweepOne(w,h);
}
}
int main()
{
    group("metadata-defaults",defaults);
    group("fixed-chains",fixedChains);
    group("large-and-skinny-boundaries",boundaries);
    group("single-level",singles);
    group("invalid-and-output-reset",invalidRequests);
    group("small-dimension-sweep",smallSweep);
    group("boundary-dimension-sweep",boundarySweep);
    std::printf("{\"checks\":%u,\"failures\":%u,\"completed_gpu_tokens_constructed\":0,\"device_calls\":0,\"groups\":[",checks,failures);
    for (std::size_t i=0;i<groups.size();++i)
        std::printf("%s{\"name\":\"%s\",\"checks\":%u}",i ? "," : "",groups[i].name,groups[i].checks);
    std::printf("]}\n"); return failures ? 1 : 0;
}
