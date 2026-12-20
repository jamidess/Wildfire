// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_viewer_texture_inbox.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks = 0, failures = 0;
void require(bool value, const char* message)
{
    ++checks;
    if (!value) { ++failures; std::printf("FAIL: %s\n", message); }
}
void reset(ViewerTextureInbox& inbox, std::uint64_t epoch)
{
    inbox.configure(true, epoch);
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Reset, "new owner Reset");
}
ViewerTextureInbox::Event upload(ViewerTextureInbox& inbox, std::uint64_t resource,
    std::uint32_t width = 2, std::uint32_t height = 2, std::uint8_t value = 7)
{
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4u, value);
    auto prepared = inbox.prepareRaw(resource, pixels.data(), pixels.size(), width, height, 4);
    require(static_cast<bool>(prepared), "upload source admitted");
    require(inbox.publish(std::move(prepared)), "main Update survives optional retention decision");
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Update && event.resource == resource,
        "main Update delivered with exact identity");
    require(event.snapshot.mips.size() == 1 && event.snapshot.mips[0].bytes.size() == pixels.size(),
        "main Update retains complete source bytes");
    return event;
}
void consume(ViewerTextureInbox& inbox)
{
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Update, "replay event consumed");
}
ViewerTextureInboxLimits limits(std::uint64_t bytes = 32, std::size_t entries = 2)
{
    ViewerTextureInboxLimits out;
    out.maxBytes = out.maxTextureBytes = 128; out.maxExtent = 16;
    out.maxJobs = 8; out.maxEntries = 16;
    out.backingBytes = bytes; out.backingEntries = entries;
    return out;
}

void wantedSurvivesAndExpires()
{
    ViewerTextureInbox inbox; reset(inbox, 1);
    const auto initial = upload(inbox, 1);
    const auto identity = initial.snapshot.mips[0].bytes.sharedIdentity();
    const std::uint64_t target = 1;
    require(inbox.setWanted(5, 1, 10, 130, &target, 1) == TextureCopyMiss::Ready, "bounded wanted lease installed");
    for (std::uint64_t resource = 2; resource < 302; ++resource) (void)upload(inbox, resource);
    auto offered = inbox.reofferRetained(1, 1, inbox.generation(), 16);
    require(offered.status == TextureReofferStatus::Offered && offered.backingWanted &&
        offered.backingProvenance == TextureBackingProvenance::Retained, "wanted target survives more than256 unrelated identities");
    require(offered.bytes == 16 && offered.copiedBytes == 0 && offered.revision > initial.revision,
        "protected replay remains charged and remints only the native revision");
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.snapshot.mips[0].bytes.sharedIdentity() == identity,
        "protected payload is the exact shared immutable source");
    inbox.advanceWanted(1, 130);
    for (std::uint64_t resource = 400; resource < 660; ++resource) (void)upload(inbox, resource);
    const auto expired = inbox.reofferRetained(1, 1, inbox.generation(), 16);
    require(expired.status == TextureReofferStatus::NeedCpuPayload && !expired.backingWanted &&
        expired.backingProvenance == TextureBackingProvenance::Evicted, "fixed deadline expires and permits ordinary LRU eviction");
}

void visibleLeaseAndPriority()
{
    ViewerTextureInbox inbox(limits(16, 1)); reset(inbox, 2);
    (void)upload(inbox, 10);
    require(inbox.touchVisible(10, 10), "existing source gets short visible lease");
    for (std::uint64_t resource = 20; resource < 600; ++resource) (void)upload(inbox, resource);
    auto hit = inbox.reofferRetained(10, 2, inbox.generation(), 16);
    require(hit.status == TextureReofferStatus::Offered && hit.backingVisible,
        "visible source survives same-frame churn including history overflow");
    consume(inbox);
    inbox.advanceWanted(2, 11);
    (void)upload(inbox, 600);
    auto rejected = inbox.reofferRetained(600, 2, inbox.generation(), 16);
    require(rejected.status == TextureReofferStatus::NeedCpuPayload &&
        rejected.backingProvenance == TextureBackingProvenance::Rejected &&
        rejected.backingReject == TextureBackingReject::ProtectedCapacity,
        "cold Update delivered but its retention explicitly rejects against protected data");
    const std::uint64_t wanted = 601;
    require(inbox.setWanted(9, 2, 11, 20, &wanted, 1) == TextureCopyMiss::Ready, "incoming wanted metadata admitted");
    (void)upload(inbox, wanted);
    const auto displaced = inbox.reofferRetained(10, 2, inbox.generation(), 16);
    require(displaced.backingProvenance == TextureBackingProvenance::Evicted,
        "wanted incoming may displace lower-priority visible data");
    require(inbox.touchVisible(wanted, 11), "wanted source also visible");
    (void)upload(inbox, 602);
    hit = inbox.reofferRetained(wanted, 2, inbox.generation(), 16);
    require(hit.status == TextureReofferStatus::Offered && hit.backingWanted,
        "cold data cannot evict wanted source even with entry and byte pressure");
    consume(inbox);
    inbox.clearWanted(9); inbox.advanceWanted(2, 13);
    (void)upload(inbox, 603);
    require(inbox.reofferRetained(wanted, 2, inbox.generation(), 16).backingProvenance == TextureBackingProvenance::Evicted,
        "clearWanted plus two-frame visible expiry releases protection");
}

void atomicReclaimAndInvalidation()
{
    ViewerTextureInbox inbox(limits(64, 4)); reset(inbox, 3);
    (void)upload(inbox, 1, 3, 4); //48 bytes
    (void)upload(inbox, 2);       //16 bytes
    const std::uint64_t wanted = 1;
    require(inbox.setWanted(1, 3, 0, 120, &wanted, 1) == TextureCopyMiss::Ready, "byte-pressure wanted lease");
    const auto before = inbox.backingTelemetry();
    (void)upload(inbox, 3, 2, 4); //32 bytes; reclaiming the cold16 is insufficient
    require(inbox.backingTelemetry().evictions == before.evictions && inbox.backingTelemetry().bytes == 64,
        "impossible incoming retention cannot partially evict unrelated cold data");
    require(inbox.reofferRetained(3, 3, inbox.generation(), 32).backingReject == TextureBackingReject::ProtectedCapacity,
        "protected byte-capacity rejection is a recorded fact");
    auto cold = inbox.reofferRetained(2, 3, inbox.generation(), 16);
    require(cold.status == TextureReofferStatus::Offered, "cold predecessor remains after atomic rejection"); consume(inbox);
    require(inbox.touchVisible(1, 1), "known source visible before newer upload");
    auto older = inbox.prepareRaw(1, nullptr, 0, 2, 2, 4);
    require(!older, "known failed upload has no Prepared");
    auto invalidated = inbox.reofferRetained(1, 3, inbox.generation(), 48);
    require(invalidated.status == TextureReofferStatus::NeedCpuPayload &&
        invalidated.backingProvenance == TextureBackingProvenance::Invalidated &&
        invalidated.backingReject == TextureBackingReject::None && invalidated.backingVisible,
        "upload-start invalidation retains only interest metadata, never stale pixels or invented format rejection");
    std::array<std::uint8_t,16> pixels{};
    auto prior = inbox.prepareRaw(1, pixels.data(), pixels.size(), 2, 2, 4);
    auto newer = inbox.beginUpload(1);
    require(static_cast<bool>(newer) && !inbox.publish(std::move(prior)) && prior.ownedBytes() == 0,
        "new stamp still rejects older Prepared under retention protection");
    newer = {};
    (void)upload(inbox, 1);
    inbox.remove(1);
    const auto removed = inbox.reofferRetained(1, 3, inbox.generation(), 16);
    require(removed.backingProvenance == TextureBackingProvenance::Invalidated && !removed.backingVisible && !removed.backingWanted,
        "remove invalidates bytes and interest immediately");
}

void budgetsAndOwnerReset()
{
    ViewerTextureInbox inbox(limits()); reset(inbox, 4);
    (void)upload(inbox, 1);
    for (std::size_t n = 0; n < ViewerTextureInbox::maxVisibleAttemptsPerFrame; ++n)
        require(inbox.touchVisible(1, 5), "bounded duplicate input remains a metadata-only success");
    auto stats = inbox.backingTelemetry();
    require(stats.visibleTouches == 1 && stats.visibleDuplicates == 1023, "duplicate calls create one lease/touch");
    require(!inbox.touchVisible(1, 5) && inbox.backingTelemetry().visibleBudgetDrops == 1,
        "hard per-frame admitted lookup budget stops additional work");
    require(!inbox.touchVisible(1, 4) &&
        !inbox.touchVisible(1, (std::numeric_limits<std::uint64_t>::max)()-1) &&
        !inbox.touchVisible(1, (std::numeric_limits<std::uint64_t>::max)()),
        "reverse and overflowing frames cannot refresh leases or reset allowance");
    require(!inbox.touchVisible(1, 5), "rejected frame probes did not reset budget");
    require(inbox.touchVisible(1, 6), "next genuine frame opens a new bounded allowance");
    const auto entries = inbox.backingTelemetry().historyEntries;
    require(!inbox.touchVisible(999, 6) && inbox.backingTelemetry().historyEntries == entries,
        "visible miss allocates neither provenance nor pixels");
    const auto generation = inbox.generation();
    inbox.configure(false, 4);
    require(inbox.backingTelemetry().bytes == 0 && inbox.backingTelemetry().historyEntries == 0,
        "disable clears all pixels, leases and provenance");
    auto ignored = inbox.beginUpload(1);
    inbox.remove(1);
    require(!ignored && !inbox.touchVisible(1, 7) && inbox.backingTelemetry().historyEntries == 0,
        "unrelated GL work while disabled cannot repopulate stale provenance");
    reset(inbox, 4);
    require(inbox.reofferRetained(1, 4, generation, 16).backingProvenance == TextureBackingProvenance::Mismatch,
        "old generation query is explicitly mismatched");
    const auto missing = inbox.reofferRetained(1, 4, inbox.generation(), 16);
    require(missing.backingProvenance == TextureBackingProvenance::Unknown && !missing.backingVisible,
        "new owner has no inherited history or lease");
    for (std::uint64_t resource = 100; resource < 700; ++resource) (void)upload(inbox, resource);
    require(inbox.backingTelemetry().historyEntries == ViewerTextureBacking::historyCapacity &&
        inbox.backingTelemetry().historyEvictions > 0, "provenance remains hard bounded");
    require(inbox.reofferRetained(100, 4, inbox.generation(), 16).backingProvenance == TextureBackingProvenance::Unknown,
        "forgotten history is Unknown, not a false never-retained claim");
    require(std::strcmp(textureBackingProvenanceName(TextureBackingProvenance::Unknown), "Unknown") == 0 &&
        std::strcmp(textureBackingRejectName(TextureBackingReject::ProtectedCapacity), "ProtectedCapacity") == 0,
        "typed diagnostic names remain explicit");
}
}

int main()
{
    try { wantedSurvivesAndExpires(); visibleLeaseAndPriority(); atomicReclaimAndInvalidation(); budgetsAndOwnerReset(); }
    catch (const std::exception& error) { ++failures; std::printf("Unexpected exception: %s\n", error.what()); }
    std::printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
