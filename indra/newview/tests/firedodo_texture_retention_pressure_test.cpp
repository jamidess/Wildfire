// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent CPU pressure oracles. No graphics API, viewer, profile or fetch.
#include "../firedodo_viewer_texture_inbox.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks = 0;
unsigned failures = 0;
constexpr std::uint64_t epoch = 7;

void expect(bool value, const char* label)
{
    ++checks;
    if (!value)
    {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", label);
    }
}

void drain(ViewerTextureInbox& inbox)
{
    ViewerTextureInbox::Event event;
    while (inbox.tryPop(event)) {}
}

void start(ViewerTextureInbox& inbox)
{
    inbox.configure(true, epoch);
    drain(inbox);
}

bool upload(ViewerTextureInbox& inbox, std::uint64_t resource,
            const std::vector<std::uint8_t>& pixels,
            unsigned width = 2, unsigned height = 2,
            SkyTextureSnapshot* observed = nullptr)
{
    auto prepared = inbox.prepareRaw(resource, pixels.data(), pixels.size(), width, height, 4);
    expect(static_cast<bool>(prepared), "control upload admitted by CPU inbox");
    if (!prepared) return false;
    const bool published = inbox.publish(std::move(prepared));
    expect(published, "control native publication succeeds independently of bank retention");
    unsigned updates = 0;
    ViewerTextureInbox::Event event;
    while (inbox.tryPop(event))
    {
        if (event.kind == ViewerTextureInbox::EventKind::Update && event.resource == resource)
        {
            ++updates;
            if (observed) *observed = event.snapshot;
        }
    }
    expect(updates == 1, "control exactly one real native Update consumed");
    const auto budget = inbox.backingTelemetry();
    const auto limits = inbox.limits();
    expect(budget.bytes <= limits.backingBytes && budget.entries <= limits.backingEntries,
           "bank byte and entry bounds hold during pressure");
    return published && updates == 1;
}

TextureReofferResult replay(ViewerTextureInbox& inbox, std::uint64_t resource)
{
    const auto result = inbox.reofferRetained(resource, inbox.epoch(), inbox.generation(),
                                             16u * 1024u * 1024u);
    if (result.status == TextureReofferStatus::Offered)
    {
        expect(result.source == TextureReofferSource::RetainedCpu && result.copiedBytes == 0 && result.bytes > 0,
               "retained replay shares immutable storage and charges full admission bytes");
    }
    drain(inbox);
    return result;
}

// Same lease, publication counts and image sizes as the preserved old-policy
// oracle. Only the expected survival outcome changes after the implementation.
void wantedPressure(bool large)
{
    ViewerTextureInbox inbox;
    start(inbox);
    const unsigned width = large ? 2048u : 2u;
    const unsigned height = large ? 1024u : 2u;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4u, 37);
    expect(upload(inbox, 1, pixels, width, height), "control wanted target upload");
    expect(replay(inbox, 1).status == TextureReofferStatus::Offered, "control wanted target initially retained");
    const std::uint64_t target = 1;
    expect(inbox.setWanted(91, epoch, 10, 130, &target, 1) == TextureCopyMiss::Ready,
           "control original wanted lease accepted");
    for (std::uint64_t frame = 10; frame <= 11; ++frame)
    {
        inbox.advanceWanted(epoch, frame);
        const unsigned count = large ? 10u : 257u;
        for (unsigned index = 0; index < count; ++index)
            (void)upload(inbox, 1000 + frame * 1000 + index, pixels, width, height);
    }
    const auto result = replay(inbox, target);
    expect(result.status == TextureReofferStatus::Offered && result.backingWanted,
           large ? "wanted resident survives byte pressure inside original lease" :
                   "wanted resident survives entry pressure inside original lease");
}

void visiblePressure(bool large)
{
    ViewerTextureInbox inbox;
    start(inbox);
    const unsigned width = large ? 2048u : 2u;
    const unsigned height = large ? 1024u : 2u;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4u, 43);
    (void)upload(inbox, 1, pixels, width, height);
    for (std::uint64_t frame = 10; frame <= 11; ++frame)
    {
        expect(inbox.touchVisible(1, frame), "control resident visible touch accepted");
        const unsigned count = large ? 10u : 257u;
        for (unsigned index = 0; index < count; ++index)
            (void)upload(inbox, 1000 + frame * 1000 + index, pixels, width, height);
    }
    const auto result = replay(inbox, 1);
    expect(result.status == TextureReofferStatus::Offered && result.backingVisible && !result.backingWanted,
           large ? "visible once per frame survives byte churn within lease" :
                   "visible once per frame survives entry churn within lease");
}

void protectedAdmissionIsAtomic()
{
    ViewerTextureInboxLimits limits;
    limits.backingEntries = 3;
    limits.backingBytes = 48;
    ViewerTextureInbox inbox(limits);
    start(inbox);
    const std::vector<std::uint8_t> small(16, 19);
    const std::vector<std::uint8_t> larger(32, 23);
    (void)upload(inbox, 1, small);
    (void)upload(inbox, 2, small);
    (void)upload(inbox, 3, small);
    expect(inbox.touchVisible(2, 10) && inbox.touchVisible(3, 10), "control two protected resident payloads");
    const auto before = inbox.backingTelemetry();
    (void)upload(inbox, 4, larger, 4, 2);
    const auto after = inbox.backingTelemetry();
    const auto rejected = replay(inbox, 4);
    expect(rejected.status == TextureReofferStatus::NeedCpuPayload &&
           rejected.backingProvenance == TextureBackingProvenance::Rejected &&
           rejected.backingReject == TextureBackingReject::ProtectedCapacity,
           "cold bank rejection is explicit while native Update remains valid");
    expect(after.bytes == before.bytes && after.entries == before.entries && after.evictions == before.evictions,
           "rejected admission never partially evicts eligible cold entries");
    expect(replay(inbox, 1).status == TextureReofferStatus::Offered,
           "cold survivor remains after impossible protected admission");
    inbox.advanceWanted(epoch, 12);
    (void)upload(inbox, 5, larger, 4, 2);
    expect(replay(inbox, 5).status == TextureReofferStatus::Offered,
           "visible lease expiry restores ordinary admission without permanent pin");
}

void wantedOutranksVisible()
{
    ViewerTextureInboxLimits limits;
    limits.backingEntries = 2;
    limits.backingBytes = 32;
    ViewerTextureInbox inbox(limits);
    start(inbox);
    const std::vector<std::uint8_t> pixels(16, 31);
    (void)upload(inbox, 1, pixels);
    (void)upload(inbox, 2, pixels);
    expect(inbox.touchVisible(1, 20) && inbox.touchVisible(2, 20), "control full visible bank");
    const std::uint64_t next = 3;
    expect(inbox.setWanted(4, epoch, 20, 100, &next, 1) == TextureCopyMiss::Ready,
           "control incoming wanted resource accepted");
    (void)upload(inbox, 3, pixels);
    expect(replay(inbox, 3).status == TextureReofferStatus::Offered,
           "wanted arrival may preempt a visible resident");
    expect(replay(inbox, 1).backingProvenance == TextureBackingProvenance::Evicted,
           "visible victim has explicit eviction provenance");
    const std::uint64_t allWanted[] = {2, 3, 4};
    expect(inbox.setWanted(4, epoch, 20, 100, allWanted, 3) == TextureCopyMiss::Ready,
           "control all residents and incoming resource wanted");
    const auto before = inbox.backingTelemetry();
    (void)upload(inbox, 4, pixels);
    const auto rejected = replay(inbox, 4);
    expect(rejected.status == TextureReofferStatus::NeedCpuPayload &&
           rejected.backingReject == TextureBackingReject::ProtectedCapacity,
           "wanted arrival cannot evict another wanted resident");
    expect(inbox.backingTelemetry().evictions == before.evictions &&
           replay(inbox, 2).status == TextureReofferStatus::Offered &&
           replay(inbox, 3).status == TextureReofferStatus::Offered,
           "all wanted backpressure preserves every existing payload");
    inbox.advanceWanted(epoch, 100);
    (void)upload(inbox, 5, pixels);
    const auto expired = replay(inbox, 5);
    expect(expired.status == TextureReofferStatus::Offered && !expired.backingWanted,
           "wanted expiry at original deadline restores cold admission without permanent pin");
}

void visibleAttemptAndUniqueBounds()
{
    static_assert(ViewerTextureInbox::maxVisibleAttemptsPerFrame == 1024, "approved attempt cap");
    static_assert(ViewerTextureInbox::maxVisibleTouchesPerFrame == 256, "approved unique-touch cap");
    const std::vector<std::uint8_t> pixels(16, 17);
    ViewerTextureInbox inbox;
    start(inbox);
    for (std::uint64_t id = 1; id <= 256; ++id) (void)upload(inbox, id, pixels);
    expect(inbox.touchVisible(1, 0), "frame zero accepts an existing visible payload");
    for (unsigned n = 1; n < ViewerTextureInbox::maxVisibleAttemptsPerFrame; ++n)
        (void)inbox.touchVisible(1, 0);
    expect(!inbox.touchVisible(2, 0) && !replay(inbox, 2).backingVisible,
           "duplicate touches consume attempts and cannot bypass attempt cap");
    expect(!inbox.touchVisible(2, std::numeric_limits<std::uint64_t>::max()) &&
           !inbox.touchVisible(2, std::numeric_limits<std::uint64_t>::max() - 1),
           "overflow frame touches reject without renewing allowance");
    expect(!inbox.touchVisible(2, 0), "rejected saturated frames do not reset frame allowance");
    for (std::uint64_t id = 1; id <= 256; ++id)
        expect(inbox.touchVisible(id, 1), "control next frame unique existing touch");
    const std::uint64_t newcomer = 257;
    expect(inbox.setWanted(4, epoch, 1, 100, &newcomer, 1) == TextureCopyMiss::Ready,
           "control protected newcomer for unique-touch boundary");
    (void)upload(inbox, newcomer, pixels);
    expect(!inbox.touchVisible(newcomer, 1), "unique-touch cap survives replacement of an already touched payload");
    expect(inbox.touchVisible(newcomer, 2), "unique-touch allowance renews on next valid frame");
    inbox.advanceWanted(epoch, 4);
    expect(!replay(inbox, newcomer).backingVisible, "duplicate touches never extend beyond fixed two-frame lease");

    ViewerTextureInbox missing;
    start(missing);
    (void)upload(missing, 1, pixels);
    for (unsigned n = 0; n < ViewerTextureInbox::maxVisibleAttemptsPerFrame; ++n)
        expect(!missing.touchVisible(10000 + n, 0), "missing payload touch never creates a bank entry");
    expect(!missing.touchVisible(1, 0), "missing attempts consume the same bounded inlet budget");
    expect(missing.touchVisible(1, 1), "valid next frame recovers from missing-attempt pressure");
}

void backwardsAndSaturatedFrames()
{
    ViewerTextureInbox inbox;
    start(inbox);
    const std::vector<std::uint8_t> pixels(16, 53);
    (void)upload(inbox, 1, pixels);
    (void)upload(inbox, 2, pixels);
    expect(inbox.touchVisible(1, 10), "control valid lease before bad frames");
    expect(!inbox.touchVisible(2, 9), "backwards frame cannot create a visibility lease");
    expect(!inbox.touchVisible(2, std::numeric_limits<std::uint64_t>::max() - 1) &&
           !inbox.touchVisible(2, std::numeric_limits<std::uint64_t>::max()),
           "saturated frame cannot create a visibility lease");
    expect(replay(inbox, 1).backingVisible && !replay(inbox, 2).backingVisible,
           "rejected backwards or saturated touches preserve current leases");
    inbox.advanceWanted(epoch, 9);
    expect(replay(inbox, 1).backingVisible, "backwards advance cannot prematurely expire a current lease");
    inbox.advanceWanted(epoch, 12);
    expect(!replay(inbox, 1).backingVisible, "forward expiry uses original deadline after rejected bad frames");
    inbox.advanceWanted(epoch, std::numeric_limits<std::uint64_t>::max() - 1);
    expect(!inbox.touchVisible(1, 12) && !replay(inbox, 1).backingVisible,
           "saturated advance cannot leave a permanent visibility pin");
}

void failedUploadInvalidatesProtectedPixels()
{
    ViewerTextureInboxLimits limits;
    limits.maxTextureBytes = 32;
    ViewerTextureInbox inbox(limits);
    start(inbox);
    const std::vector<std::uint8_t> pixels(16, 71);
    const std::vector<std::uint8_t> oversize(64, 73);
    (void)upload(inbox, 1, pixels);
    expect(inbox.touchVisible(1, 10), "control protected old upload");
    auto stale = inbox.prepareRaw(2, pixels.data(), pixels.size(), 2, 2, 4);
    expect(static_cast<bool>(stale), "control prepared upload before supersession");
    {
        auto attempt = inbox.beginUpload(1);
        expect(attempt.stamp() != 0, "control replacement upload begins");
        auto bad = inbox.prepareRaw(1, oversize.data(), oversize.size(), 4, 4, 4, 0,
                                    ViewerTextureSource::GlUpload, attempt.stamp());
        expect(!bad, "control replacement fails before copy under unchanged image budget");
    }
    const auto invalidated = replay(inbox, 1);
    expect(invalidated.status == TextureReofferStatus::NeedCpuPayload &&
           invalidated.backingProvenance == TextureBackingProvenance::Invalidated,
           "new upload invalidates protected old pixels even when prepare fails");
    expect(!inbox.touchVisible(1, 11), "visibility observation cannot resurrect missing invalidated pixels");
    inbox.advanceWanted(epoch, 12);
    expect(!replay(inbox, 1).backingVisible, "invalidated metadata cannot retain an expired visibility lease");
    {
        auto newer = inbox.beginUpload(2);
        expect(newer.stamp() != 0, "control newer upload stamp");
    }
    expect(!inbox.publish(std::move(stale)), "old prepared payload cannot resurrect after newer upload begins");
    drain(inbox);
}

void resetEpochAndHistory()
{
    const std::vector<std::uint8_t> pixels(16, 83);
    ViewerTextureInbox inbox;
    start(inbox);
    (void)upload(inbox, 1, pixels);
    expect(inbox.touchVisible(1, 10), "control lease before reset");
    const std::uint64_t one = 1;
    expect(inbox.setWanted(9, epoch, 10, 100, &one, 1) == TextureCopyMiss::Ready,
           "control wanted before reset");
    const auto oldGeneration = inbox.generation();
    auto old = inbox.prepareRaw(2, pixels.data(), pixels.size(), 2, 2, 4);
    inbox.configure(false, epoch);
    inbox.configure(true, epoch);
    expect(!inbox.publish(std::move(old)), "disable reenable invalidates all earlier prepared bytes");
    drain(inbox);
    expect(inbox.reofferRetained(1, epoch, oldGeneration, 16).status == TextureReofferStatus::StaleEpoch,
           "generation change rejects old replay identity");
    const auto absent = replay(inbox, 1);
    expect(absent.status == TextureReofferStatus::NeedCpuPayload &&
           absent.backingProvenance == TextureBackingProvenance::Unknown &&
           !absent.backingVisible && !absent.backingWanted,
           "reset clears payloads leases and provenance history");
    (void)upload(inbox, 1, pixels);
    expect(inbox.touchVisible(1, 0), "reset restores valid frame zero without stale clock");
    inbox.remove(1);
    drain(inbox);
    expect(replay(inbox, 1).status == TextureReofferStatus::NeedCpuPayload && !inbox.touchVisible(1, 1),
           "explicit removal cannot be undone by visibility or retained replay");
    inbox.configure(true, epoch + 1);
    drain(inbox);
    expect(inbox.reofferRetained(1, epoch, inbox.generation(), 16).status == TextureReofferStatus::StaleEpoch,
           "epoch change rejects old replay identity");
    expect(replay(inbox, 1).backingProvenance == TextureBackingProvenance::Unknown,
           "epoch reset clears old removal provenance");

    ViewerTextureInboxLimits limits;
    limits.backingEntries = 1;
    limits.backingBytes = 16;
    ViewerTextureInbox history(limits);
    start(history);
    for (std::uint64_t id = 1; id <= 600; ++id) (void)upload(history, id, pixels);
    expect(replay(history, 599).backingProvenance == TextureBackingProvenance::Evicted,
           "recent eviction remains identifiable in bounded history");
    const auto forgotten = replay(history, 1);
    const auto neverObserved = replay(history, 999999);
    expect(forgotten.backingProvenance == TextureBackingProvenance::Unknown &&
           neverObserved.backingProvenance == TextureBackingProvenance::Unknown,
           "bounded history returns Unknown without claiming a resource was never produced");
}

void immutableSharing()
{
    ViewerTextureInbox inbox;
    start(inbox);
    std::vector<std::uint8_t> pixels(16, 97);
    SkyTextureSnapshot original;
    (void)upload(inbox, 1, pixels, 2, 2, &original);
    const auto& originalBytes = original.mips[0].bytes;
    const auto* identity = originalBytes.data();
    expect(originalBytes.isShared() && originalBytes.size() == 16, "control original publication is immutable shared storage");
    pixels.assign(16, 3);
    expect(originalBytes[0] == 97, "caller mutation cannot alter retained pixels");
    expect(inbox.touchVisible(1, 0), "control shared payload visible touch");
    const auto result = inbox.reofferRetained(1, epoch, inbox.generation(), 16);
    expect(result.status == TextureReofferStatus::Offered && result.bytes == 16 && result.copiedBytes == 0 &&
           result.revision > original.revision,
           "retained replay remints native revision without a pixel copy");
    bool observed = false;
    ViewerTextureInbox::Event event;
    while (inbox.tryPop(event))
    {
        if (event.kind != ViewerTextureInbox::EventKind::Update) continue;
        const auto& shared = event.snapshot.mips[0].bytes;
        observed = shared.isShared() && shared.data() == identity && shared[0] == 97;
    }
    expect(observed, "visibility and replay preserve exact immutable byte allocation identity");
}
}

int main()
{
    wantedPressure(false);
    wantedPressure(true);
    visiblePressure(false);
    visiblePressure(true);
    protectedAdmissionIsAtomic();
    wantedOutranksVisible();
    visibleAttemptAndUniqueBounds();
    backwardsAndSaturatedFrames();
    failedUploadInvalidatesProtectedPixels();
    resetEpochAndHistory();
    immutableSharing();
    std::printf("Texture retention independent pressure: %u checks, %u failures\n", checks, failures);
    return checks && !failures ? 0 : 1;
}
