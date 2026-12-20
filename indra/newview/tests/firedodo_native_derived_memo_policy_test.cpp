// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual portable key/base-byte/accounting helpers; no GPU token or device fakes.
#include "../firedodo_native_derived_memo_policy.h"
#include <array>
#include <iostream>
#include <vector>
namespace
{
using namespace firedodo_native;
unsigned checks = 0, failures = 0;
struct Group { const char* name; unsigned checks; };
std::vector<Group> groups;
void check(bool value, const char* label)
{ ++checks; if (!value) { ++failures; std::cerr << "ASSERT:" << label << '\n'; } }
struct Section
{
    const char* name; unsigned before = checks;
    explicit Section(const char* value) : name(value) {}
    ~Section() { groups.push_back({name,checks-before}); }
};
SkyTextureSnapshot source()
{
    SkyTextureSnapshot value; value.resource = 11; value.revision = 4;
    SkyTextureMip mip; mip.width = mip.height = 2; mip.bytes = MipByteBuffer(16,127);
    value.mips.push_back(std::move(mip)); return value;
}
bool key(const SkyTextureSnapshot& input, NativeDerivedMipMemoPhysical physical, NativeDerivedMipMemoKey& out,
    std::uint64_t epoch = 3, std::uint64_t generation = 7, unsigned conversion = 1,
    NativeTextureMipMode mode = NativeTextureMipMode::FullChainAreaBox)
{ return makeNativeDerivedMipMemoKey(input,physical,epoch,generation,conversion,mode,out); }
}
int main()
{
    const auto original = source(); const NativeDerivedMipMemoPhysical physical{21,3,9,44,6};
    NativeDerivedMipMemoKey exact;
    {
        Section section("exact-scalar-key");
        check(original.validate() == SkyTextureCheck::Ready,"source-valid");
        check(key(original,physical,exact),"key-valid");
        check(exact == NativeDerivedMipMemoKey(exact),"copy-key-equal");
        std::array<NativeDerivedMipMemoKey,21> changed;
        changed.fill(exact);
        ++changed[0].physical.owner; ++changed[1].physical.epoch; ++changed[2].physical.serial;
        ++changed[3].physical.resource; ++changed[4].physical.revision; ++changed[5].epoch;
        ++changed[6].generation; ++changed[7].resource; ++changed[8].revision;
        changed[9].role = SkyTextureRole::Moon; changed[10].format = SkyTextureFormat::SRGBA8;
        changed[11].u = SkyTextureWrap::Repeat; changed[12].v = SkyTextureWrap::Mirror;
        changed[13].filter = SkyTextureFilter::Point; changed[14].hasLastMip = true; ++changed[15].lastMip;
        ++changed[16].width; ++changed[17].height; ++changed[18].sourceLevels; ++changed[19].conversion;
        changed[20].mipMode = NativeTextureMipMode::SingleLevel;
        for (std::size_t i = 0; i < changed.size(); ++i)
            check(!(exact == changed[i]), i == 6 ? "generation-is-part-of-key" : "memo-key-field");
    }
    {
        Section section("invalid-key-is-transactional");
        auto output = exact;
        for (unsigned field = 0; field < 5; ++field)
        {
            auto missing = physical;
            if (field == 0) missing.owner = 0; else if (field == 1) missing.epoch = 0;
            else if (field == 2) missing.serial = 0; else if (field == 3) missing.resource = 0; else missing.revision = 0;
            check(!key(original,missing,output),"invalid-physical-zero");
            const auto invalid = (std::numeric_limits<std::uint64_t>::max)(); missing = physical;
            if (field == 0) missing.owner = invalid; else if (field == 1) missing.epoch = invalid;
            else if (field == 2) missing.serial = invalid; else if (field == 3) missing.resource = invalid; else missing.revision = invalid;
            check(!key(original,missing,output),"invalid-physical-max");
        }
        auto changed = original; changed.resource = 0; check(!key(changed,physical,output),"invalid-logical-resource");
        changed = original; changed.revision = 0; check(!key(changed,physical,output),"invalid-logical-revision");
        check(!key(original,physical,output,0),"invalid-epoch");
        check(!key(original,physical,output,3,0),"invalid-generation");
        check(!key(original,physical,output,4),"physical-epoch-mismatch");
        check(!key(original,physical,output,3,7,0),"invalid-conversion-zero");
        check(!key(original,physical,output,3,7,2),"invalid-conversion-two");
        check(!key(original,physical,output,3,7,1,NativeTextureMipMode::SingleLevel),"fixed-fullchain-profile");
        changed = original; changed.format = SkyTextureFormat::SRGBA8; check(!key(changed,physical,output),"fixed-linear-profile");
        changed = original; SkyTextureMip mip; mip.width = mip.height = 1; mip.bytes = MipByteBuffer(4,0); changed.mips.push_back(mip);
        check(!key(changed,physical,output),"single-source-level");
        changed = original; changed.mips[0].bytes = MipByteBuffer(15,0); check(!key(changed,physical,output),"bad-payload-size");
        check(output == exact,"invalid-key-preserves-output");
    }
    {
        Section section("exact-publication-base-bytes");
        check(sameNativeDerivedMemoBaseBytes(original,original),"base-byte-identity");
        auto changed = original; changed.mips[0].bytes[0] ^= 1; check(!sameNativeDerivedMemoBaseBytes(changed,original),"payload-mismatch");
        changed = original; changed.filter = SkyTextureFilter::Point; changed.u = SkyTextureWrap::Repeat;
        check(sameNativeDerivedMemoBaseBytes(changed,original),"captured-sampler-intentionally-independent");
        changed = original; ++changed.resource; check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-resource-mismatch");
        changed = original; ++changed.revision; check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-revision-mismatch");
        changed = original; changed.mips[0].width = 1; changed.mips[0].height = 4; check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-dimensions-mismatch");
        changed = original; changed.format = SkyTextureFormat::SRGBA8; check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-format-mismatch");
        changed = original; changed.mips.clear(); check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-missing");
        changed = original; SkyTextureMip mip; mip.width = mip.height = 1; mip.bytes = MipByteBuffer(4,0); changed.mips.push_back(mip);
        check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-topology-mismatch");
        changed = original; changed.mips[0].bytes = MipByteBuffer(15,0); check(!sameNativeDerivedMemoBaseBytes(changed,original),"base-invalid-bytes");
        changed = original; shareSkyTextureMips(changed); auto shared = changed;
        check(sameNativeDerivedMemoBaseBytes(changed,shared),"shared-base-equal");
        changed.mips[0].bytes[0] ^= 1; check(!sameNativeDerivedMemoBaseBytes(changed,shared),"cow-base-mismatch");
    }
    {
        Section section("retention-accounting");
        for (std::size_t live = 0; live <= 2; ++live) for (std::size_t retained = 0; retained <= 2; ++retained)
            for (bool jobs : {false,true})
                check(nativeDerivedMemoCanRelease(live,live*65536,retained,retained*65536,jobs) == (!jobs && live == retained),"retention-accounting");
        check(!nativeDerivedMemoCanRelease(1,131072,1,65536,false),"retention-accounting");
        check(!nativeDerivedMemoCanRelease(1,65536,1,131072,false),"retention-accounting");
        check(!nativeDerivedMemoCanRelease(17,17*65536,17,17*65536,false),"retention-accounting");
        check(nativeDerivedMemoCanRelease(16,16*65536,16,16*65536,false),"retention-accounting");
    }
    std::cout << "{\"checks\":" << checks << ",\"failures\":" << failures
        << ",\"completed_gpu_tokens_constructed\":0,\"device_calls\":0,\"groups\":[";
    for (std::size_t i = 0; i < groups.size(); ++i)
    { if (i) std::cout << ','; std::cout << "{\"name\":\"" << groups[i].name << "\",\"checks\":" << groups[i].checks << '}'; }
    std::cout << "]}\n"; return failures ? 1 : 0;
}
