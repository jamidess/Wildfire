// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable contracts for bounded demand and diagnostic packets. No viewer/GPU.
#include "../firedodo_native_texture_demand.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>

namespace
{
using namespace firedodo_native;
unsigned checks = 0, failures = 0;
void check(bool result, const char* message)
{
    ++checks;
    if (!result) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
void boundedAtomicDemand()
{
    TextureWantedSet wanted;
    const std::array<std::uint64_t, 3> initial{{11, 12, 13}};
    check(wanted.replace(1, 9, 10, 20, initial.data(), initial.size()) == TextureCopyMiss::StaleEpoch,
          "unconfigured demand cannot appear ready");
    check(wanted.configure(9, 3) == TextureCopyMiss::Ready, "configure bounded demand");
    check(wanted.replace(1, 9, 10, 20, initial.data(), initial.size()) == TextureCopyMiss::Ready &&
          wanted.size(9, 10) == 3 && wanted.contains(13, 9, 10), "exact wanted capacity admitted");
    const std::array<std::uint64_t, 4> replacement{{21, 22, 23, 24}};
    check(wanted.replace(1, 9, 11, 21, replacement.data(), replacement.size()) == TextureCopyMiss::Capacity,
          "configured wanted cap rejects excess unique token");
    check(wanted.size(9, 11) == 3 && wanted.contains(11, 9, 11) && wanted.contains(13, 9, 11) &&
          !wanted.contains(21, 9, 11), "failed replacement preserves complete previous set not prefix");
    const std::array<std::uint64_t, 4> duplicates{{21, 21, 22, 22}};
    check(wanted.replace(1, 9, 11, 21, duplicates.data(), duplicates.size()) == TextureCopyMiss::Ready &&
          wanted.size(9, 11) == 2, "duplicates consume one wanted slot per logical lifetime");
    const std::array<std::uint64_t, 2> invalidToken{{31, 0}};
    check(wanted.replace(1, 9, 12, 22, invalidToken.data(), invalidToken.size()) == TextureCopyMiss::InvalidRequest &&
          wanted.contains(21, 9, 12) && !wanted.contains(31, 9, 12), "invalid replacement remains atomic");
    std::array<std::uint64_t, 33> full{};
    for (std::size_t n = 0; n < full.size(); ++n) full[n] = 100 + n;
    check(wanted.configure(10) == TextureCopyMiss::Ready, "default wanted capacity");
    check(wanted.replace(3, 10, 1, 121, full.data(), 32) == TextureCopyMiss::Ready &&
          wanted.size(10, 1) == 32, "full fixed 32 wanted set fits");
    check(wanted.replace(3, 10, 2, 122, full.data(), 33) == TextureCopyMiss::Capacity &&
          wanted.size(10, 2) == 32, "33 wanted tokens never become a truncated successful set");
    check(wanted.configure(10, 33) == TextureCopyMiss::InvalidRequest && wanted.size(10, 2) == 32,
          "invalid configured cap cannot erase existing demand");
}

void ownerTtlEpochAndRemoval()
{
    TextureWantedSet wanted;
    const std::uint64_t token = 400;
    check(wanted.configure(7) == TextureCopyMiss::Ready &&
          wanted.replace(10, 7, 50, 55, &token, 1) == TextureCopyMiss::Ready, "owner installs finite interest");
    check(wanted.owner(7, 54) == 10 && wanted.contains(token, 7, 54), "wanted live until exclusive deadline");
    check(!wanted.contains(token, 7, 55) && wanted.size(7, 55) == 0 && wanted.owner(7, 55) == 0,
          "wanted expires exactly at deadline");
    check(wanted.replace(11, 7, 54, 60, &token, 1) == TextureCopyMiss::BusyDemand && wanted.owner(7, 54) == 10,
          "live owner cannot be silently replaced");
    wanted.clear(11);
    check(wanted.contains(token, 7, 54), "unrelated owner cannot clear live demand");
    check(wanted.advance(7, 55) == TextureCopyMiss::Ready && !wanted.contains(token, 7, 54),
          "advance at expiry prevents backwards-frame resurrection");
    check(wanted.replace(11, 7, 55, 56, &token, 1) == TextureCopyMiss::Ready && wanted.owner(7, 55) == 11,
          "expired owner releases bounded demand to next capture");
    check(wanted.advance(7, 54) == TextureCopyMiss::InvalidRequest && wanted.contains(token, 7, 55),
          "old frame rejected without altering valid current demand");
    check(wanted.remove(token) && !wanted.remove(token) && !wanted.contains(token, 7, 55) && wanted.owner(7, 55) == 0,
          "explicit removal releases interest once");
    check(wanted.replace(11, 7, 56, 176, &token, 1) == TextureCopyMiss::Ready,
          "exact maximum finite TTL accepted");
    check(wanted.replace(11, 7, 56, 177, &token, 1) == TextureCopyMiss::InvalidRequest && wanted.contains(token, 7, 56),
          "TTL over maximum rejected atomically");
    check(wanted.replace(11, 7, 56, 56, &token, 1) == TextureCopyMiss::InvalidRequest,
          "zero TTL is never accepted as live interest");
    check(wanted.advance(8, 56) == TextureCopyMiss::StaleEpoch && !wanted.contains(token, 8, 56),
          "other backend epoch cannot query or advance demand");
    check(wanted.configure(8) == TextureCopyMiss::Ready && !wanted.contains(token, 7, 56) && wanted.size(8, 56) == 0,
          "new backend epoch revokes old wanted membership");
    check(wanted.replace(11, 7, 57, 60, &token, 1) == TextureCopyMiss::StaleEpoch,
          "stale capture cannot repopulate new epoch");
    check(wanted.replace(0, 8, 1, 2, &token, 1) == TextureCopyMiss::InvalidRequest &&
          wanted.replace(1, 8, 1, 2, nullptr, 1) == TextureCopyMiss::InvalidRequest,
          "missing owner or token storage rejected");
    const auto invalid = TextureWantedSet::invalid;
    check(wanted.configure(0) == TextureCopyMiss::InvalidRequest && wanted.configure(invalid) == TextureCopyMiss::InvalidRequest &&
          wanted.advance(8, invalid) == TextureCopyMiss::InvalidRequest,
          "reserved epoch and frame sentinels rejected");
    check(wanted.replace(1, 8, invalid - 2, invalid, &token, 1) == TextureCopyMiss::InvalidRequest,
          "deadline sentinel cannot create effectively immortal interest");
    check(wanted.replace(2, 8, 3, 4, &token, 1) == TextureCopyMiss::Ready &&
          wanted.replace(2, 8, 3, 4, nullptr, 0) == TextureCopyMiss::Ready && wanted.owner(8, 3) == 0,
          "explicit empty replacement ends owner interest");
}

void wholePoolAndAtomicPackets()
{
    TextureDiagnosticPacket packet;
    for (std::size_t n = 0; n < 64; ++n)
    {
        const std::uint64_t resource = 1000 + n;
        const auto result = packet.consider(n, &resource, 1, n == 45);
        check(result == (n == 45 ? TexturePacketChoice::Selected : TexturePacketChoice::Unavailable),
              "whole pool scan does not consume capacity for unavailable prefix");
    }
    check(packet.sourceDraws() == 64 && packet.selectedDraws() == 1 && packet.selectedIndex(0) == 45 &&
          packet.resourceCount() == 1 && packet.resources()[0] == 1045 && packet.skippedUnavailable() == 63 &&
          packet.skippedCapacity() == 0, "draw beyond old 32 prefix can form explicit bounded packet");
    check(packet.selectedIndex(1) == TextureDiagnosticPacket::none, "packet never exposes unselected source index");
    TextureDiagnosticPacket all;
    for (std::size_t n = 0; n < 64; ++n)
    {
        const std::uint64_t resource = 2000 + n;
        const auto result = all.consider(n, &resource, 1, true);
        check(result == (n < 8 ? TexturePacketChoice::Selected : TexturePacketChoice::Capacity),
              "large complete source pool retains explicit diagnostic draw bound");
    }
    check(all.sourceDraws() == 64 && all.selectedDraws() == 8 && all.skippedCapacity() == 56 &&
          all.resourceCount() == 8 && all.selectedIndex(7) == 7,
          "bounded subset reports all excluded sources never full-scene pass");
    TextureDiagnosticPacket resources;
    std::array<std::uint64_t, 16> full{};
    for (std::size_t n = 0; n < full.size(); ++n) full[n] = 3000 + n;
    check(resources.consider(4, full.data(), full.size(), true) == TexturePacketChoice::Selected &&
          resources.resourceCount() == 16, "exact unique packet token budget accepted");
    const std::array<std::uint64_t, 2> extra{{3000, 4000}};
    check(resources.consider(5, extra.data(), extra.size(), true) == TexturePacketChoice::Capacity &&
          resources.selectedDraws() == 1 && resources.resourceCount() == 16 && resources.selectedIndex(0) == 4 &&
          resources.resources()[15] == 3015, "resource capacity failure cannot install partial draw or token prefix");
    const std::array<std::uint64_t, 3> duplicate{{3000, 3000, 3015}};
    check(resources.consider(7, duplicate.data(), duplicate.size(), true) == TexturePacketChoice::Selected &&
          resources.resourceCount() == 16 && resources.selectedIndex(1) == 7,
          "duplicate packet tokens reuse resource slots without losing draw identity");
    const std::array<std::uint64_t, 2> bad{{3000, 0}};
    check(resources.consider(8, bad.data(), bad.size(), true) == TexturePacketChoice::Invalid &&
          resources.selectedDraws() == 2 && resources.resourceCount() == 16 && resources.invalidDraws() == 1,
          "invalid token cannot partially mutate an existing packet");
    check(resources.consider(TextureDiagnosticPacket::none, full.data(), 1, true) == TexturePacketChoice::Invalid &&
          resources.consider(9, nullptr, 1, true) == TexturePacketChoice::Invalid &&
          resources.consider(10, full.data(), 257, true) == TexturePacketChoice::Invalid,
          "invalid source index pointer and oversized input count rejected before dereference");
}

void explicitMissVocabulary()
{
    const std::array<TextureCopyMiss, 17> values{{TextureCopyMiss::Ready, TextureCopyMiss::Disabled,
        TextureCopyMiss::InvalidRequest, TextureCopyMiss::StaleEpoch, TextureCopyMiss::Closing,
        TextureCopyMiss::Poisoned, TextureCopyMiss::PendingCopy, TextureCopyMiss::PendingAdmission,
        TextureCopyMiss::NeedCpuPayload, TextureCopyMiss::UnsupportedSource, TextureCopyMiss::BusyProducer,
        TextureCopyMiss::InboxBudget, TextureCopyMiss::Capacity, TextureCopyMiss::RevisionMismatch,
        TextureCopyMiss::Removed, TextureCopyMiss::Expired, TextureCopyMiss::BusyDemand}};
    const std::array<const char*, 17> names{{"Ready", "Disabled", "InvalidRequest", "StaleEpoch", "Closing",
        "Poisoned", "PendingCopy", "PendingAdmission", "NeedCpuPayload", "UnsupportedSource", "BusyProducer",
        "InboxBudget", "Capacity", "RevisionMismatch", "Removed", "Expired", "BusyDemand"}};
    for (std::size_t n = 0; n < values.size(); ++n)
    {
        check(std::strcmp(textureCopyMissName(values[n]), names[n]) == 0, "typed miss keeps explicit diagnostic name");
        for (std::size_t j = n + 1; j < values.size(); ++j)
            check(values[n] != values[j], "ready pending CPU-payload stale removal and capacity reasons stay distinct");
    }
    const TextureReofferResult missing;
    check(missing.status == TextureReofferStatus::NeedCpuPayload && missing.source == TextureReofferSource::None &&
          missing.bytes == 0 && missing.revision == 0 && missing.width == 0 && missing.height == 0 &&
          missing.components == 0 && missing.rawDiscard == -1,
          "missing CPU payload is explicit and never implies a source or published version");
}
}

int main()
{
    boundedAtomicDemand(); ownerTtlEpochAndRemoval(); wholePoolAndAtomicPackets(); explicitMissVocabulary();
    std::printf("Texture demand CPU: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
