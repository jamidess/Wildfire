// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_viewer_texture_inbox.h"
#include <array>
#include <cstdio>
#include <limits>
#include <stdexcept>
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
void resetEvent(ViewerTextureInbox& inbox)
{
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Reset,
        "configured owner emits Reset");
}
ViewerTextureInbox::Event updateEvent(ViewerTextureInbox& inbox)
{
    ViewerTextureInbox::Event event;
    require(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Update,
        "accepted event is available");
    return event;
}
ViewerTextureInbox::Event upload(ViewerTextureInbox& inbox, std::uint64_t resource, std::uint8_t value)
{
    std::array<std::uint8_t, 16> pixels{};
    pixels.fill(value);
    auto prepared = inbox.prepareRaw(resource, pixels.data(), pixels.size(), 2, 2, 4, 1);
    require(static_cast<bool>(prepared), "ordinary owned upload prepares");
    require(inbox.publish(std::move(prepared)), "ordinary GL-success publication accepts");
    return updateEvent(inbox);
}
ViewerTextureInboxLimits smallLimits()
{
    ViewerTextureInboxLimits limits;
    limits.maxBytes = 64; limits.maxTextureBytes = 64;
    limits.maxJobs = 4; limits.maxEntries = 8; limits.maxExtent = 8;
    limits.backingBytes = 32; limits.backingEntries = 2;
    return limits;
}

void ownershipAndReplay()
{
    ViewerTextureInbox inbox;
    inbox.configure(true, 1); resetEvent(inbox);
    std::array<std::uint8_t, 12> rgb{};
    rgb.fill(17);
    auto prepared = inbox.prepareRaw(10, rgb.data(), rgb.size(), 2, 2, 3, 2);
    const auto firstRevision = prepared.revision();
    require(inbox.publish(std::move(prepared)), "RGB upload publishes");
    auto original = updateEvent(inbox);
    const auto identity = original.snapshot.mips[0].bytes.sharedIdentity();
    require(identity != nullptr, "publication retains immutable shared pixels");
    rgb.fill(99);
    require(inbox.telemetry().bytes == 0 && inbox.backingTelemetry().bytes == 16,
        "consumed inbox has a separately charged RGBA backing");
    const auto generation = inbox.generation();
    auto result = inbox.reofferRetained(10, 1, generation, 16);
    require(result.status == TextureReofferStatus::Offered && result.source == TextureReofferSource::RetainedCpu,
        "no raw pointer is required for a retained offer");
    require(result.bytes == 16 && result.copiedBytes == 0 && result.revision > firstRevision,
        "shared replay charges full admission work and mints a newer revision without pixel copy");
    require(result.width == 2 && result.height == 2 && result.components == 4 && result.rawDiscard == 2,
        "actual retained dimensions/discard survive without scaling");
    require(result.backingReason == TextureBackingReason::Offered, "retained hit is explicitly typed");
    const auto busy = inbox.reofferRetained(10, 1, generation, 16);
    require(busy.status == TextureReofferStatus::BusyProducer && busy.bytes == 0,
        "pending admission is not repeatedly renamed");
    auto replay = updateEvent(inbox);
    const auto& mip = replay.snapshot.mips[0];
    require(mip.bytes.sharedIdentity() == identity && mip.bytes[0] == 17 && mip.bytes[3] == 255,
        "RGB conversion remains owned and exact same backing is shared");
    original.snapshot.mips[0].bytes[0] = 201;
    require(mip.bytes[0] == 17 && original.snapshot.mips[0].bytes.sharedIdentity() != identity,
        "outside owner mutation detaches instead of changing retained data");
    const auto frameLimited = inbox.reofferRetained(10, 1, generation, 15);
    require(frameLimited.status == TextureReofferStatus::InboxBudget && frameLimited.backingReason == TextureBackingReason::FrameBudget,
        "one-byte-short frame budget rejects a zero-copy replay too");
    require(inbox.telemetry().bytes == 0 && inbox.backingTelemetry().bytes == 16,
        "failed replay consumes no pending reservation and preserves only current backing");
    require(inbox.reofferRetained(10, 1, generation, 16).status == TextureReofferStatus::Offered,
        "second retired replay is allowed");
    auto twice = updateEvent(inbox);
    require(twice.snapshot.revision > replay.snapshot.revision &&
        twice.snapshot.mips[0].bytes.sharedIdentity() == identity, "revision changes, immutable bytes do not");
    inbox.remove(10);
    require(inbox.backingTelemetry().bytes == 0 &&
        inbox.reofferRetained(10, 1, generation, 16).status == TextureReofferStatus::NeedCpuPayload,
        "remove invalidates backing immediately before event pumping");
    ViewerTextureInbox::Event remove;
    require(inbox.tryPop(remove) && remove.kind == ViewerTextureInbox::EventKind::Remove, "remove event remains ordered");
}

void newSourceInvalidatesEvenWhenAdmissionFails()
{
    ViewerTextureInbox inbox;
    inbox.configure(true, 2); resetEvent(inbox);
    auto oldImage = upload(inbox, 20, 3);
    (void)oldImage;
    auto invalid = inbox.prepareRaw(20, nullptr, 0, 2, 2, 4);
    require(!invalid && inbox.backingTelemetry().bytes == 0,
        "new known upload invalidates before null-byte validation");
    require(inbox.reofferRetained(20, 2, inbox.generation(), 16).backingReason == TextureBackingReason::Missing,
        "failed prepare cannot reveal the former image as current");
    auto again = upload(inbox, 20, 4);
    (void)again;
    std::array<std::uint8_t, 16> pixels{};
    auto olderPrepared = inbox.prepareRaw(20, pixels.data(), pixels.size(), 2, 2, 4);
    {
        auto newerStart = inbox.beginUpload(20);
        require(static_cast<bool>(newerStart), "explicit new upload start is registered");
        auto rejected = inbox.prepareRaw(20, nullptr, 0, 2, 2, 4, 0, ViewerTextureSource::GlUpload, newerStart.stamp());
        require(!rejected && !inbox.publish(std::move(olderPrepared)),
            "new failed admission rejects a previously prepared older source stamp");
        require(olderPrepared.ownedBytes() == 0 && inbox.telemetry().bytes == 0,
            "stale Prepared frees pixels before returning its reservation");
        require(inbox.reofferRetained(20, 2, inbox.generation(), 16).status == TextureReofferStatus::NeedCpuPayload,
            "older Prepared cannot resurrect invalidated backing");
    }
    require(inbox.telemetry().uploads == 0, "explicit upload RAII is released");
    auto latest = upload(inbox, 20, 8);
    const auto offered = inbox.reofferRetained(20, 2, inbox.generation(), 16);
    require(offered.status == TextureReofferStatus::Offered && offered.revision > latest.snapshot.revision,
        "fresh successful source becomes current backing");
    const auto replay = updateEvent(inbox);
    require(static_cast<const SkyTextureSnapshot&>(replay.snapshot).mips[0].bytes[0] == 8,
        "latest source pixels win");
}

void budgetsAndLru()
{
    ViewerTextureInbox inbox(smallLimits());
    inbox.configure(true, 3); resetEvent(inbox);
    auto a = upload(inbox, 1, 1); auto b = upload(inbox, 2, 2);
    (void)a; (void)b;
    require(inbox.backingTelemetry().entries == 2 && inbox.backingTelemetry().bytes == 32,
        "independent entry/byte capacity reached exactly");
    require(inbox.reofferRetained(1, 3, inbox.generation(), 16).status == TextureReofferStatus::Offered,
        "replay touches LRU");
    auto touched = updateEvent(inbox); (void)touched;
    auto c = upload(inbox, 3, 3); (void)c;
    require(inbox.reofferRetained(2, 3, inbox.generation(), 16).status == TextureReofferStatus::NeedCpuPayload,
        "LRU evicts older unrelated backing");
    const auto stats = inbox.backingTelemetry();
    require(stats.entries == 2 && stats.bytes == 32 && stats.peakBytes == 32 && stats.evictions == 1,
        "physical backing charges stay within hard configured cap");
    inbox.configure(false, 3);
    require(inbox.backingTelemetry().bytes == 0 &&
        inbox.reofferRetained(1, 3, inbox.generation(), 16).status == TextureReofferStatus::Disabled,
        "disable drops backing without hidden image references");

    auto limits = smallLimits(); limits.maxBytes = 16; limits.maxTextureBytes = 16; limits.maxJobs = 1;
    ViewerTextureInbox full(limits); full.configure(true, 4); resetEvent(full);
    auto retained = upload(full, 40, 4); (void)retained;
    std::array<std::uint8_t, 16> pixels{};
    auto pending = full.prepareRaw(41, pixels.data(), pixels.size(), 2, 2, 4);
    require(full.publish(std::move(pending)), "unrelated pending work fills transport budget");
    auto blocked = full.reofferRetained(40, 4, full.generation(), 16);
    require(blocked.status == TextureReofferStatus::InboxBudget && blocked.backingReason == TextureBackingReason::InboxBudget,
        "backing replay cannot bypass job/byte admission capacity");
    auto start = full.beginUpload(40);
    auto failed = full.prepareRaw(40, pixels.data(), pixels.size(), 2, 2, 4, 0, ViewerTextureSource::GlUpload, start.stamp());
    require(!failed && full.reofferRetained(40, 4, full.generation(), 16).status == TextureReofferStatus::NeedCpuPayload,
        "new GL success with native budget failure cannot retain old current image");
}

void resetAndSceneCount()
{
    ViewerTextureInbox inbox;
    inbox.configure(true, 7); resetEvent(inbox);
    const auto generation = inbox.generation();
    std::array<std::uint8_t, 16> pixels{};
    auto stale = inbox.prepareRaw(70, pixels.data(), pixels.size(), 2, 2, 4);
    inbox.configure(false, 7); inbox.configure(true, 7); resetEvent(inbox);
    require(inbox.generation() != generation && !inbox.publish(std::move(stale)),
        "same-epoch disable/re-enable rejects old Prepared generation");
    require(inbox.telemetry().bytes == 0 && inbox.backingTelemetry().bytes == 0,
        "reset rejection leaves no reservation or retained pixels");
    require(inbox.reofferRetained(70, 7, generation, 16).status == TextureReofferStatus::StaleEpoch,
        "old request generation never replays into a new owner");
    for (std::uint64_t resource = 100; resource < 284; ++resource)
    {
        auto image = upload(inbox, resource, 9); (void)image;
    }
    const auto stats = inbox.backingTelemetry();
    require(stats.entries == 184 && stats.bytes == 184 * 16 && stats.bytes <= ViewerTextureBacking::maxBytes,
        "184 tiny distinct CPU bases survive beyond the GPU cache's32 slots");
    const auto offer = inbox.reofferRetained(100, 7, inbox.generation(), 16);
    require(offer.status == TextureReofferStatus::Offered, "oldest of184 resources can be readmitted without fetching");
    auto first = updateEvent(inbox); (void)first;
    inbox.configure(true, 8); resetEvent(inbox);
    require(inbox.backingTelemetry().entries == 0 && inbox.backingTelemetry().bytes == 0,
        "epoch reset releases every backing owner");
    require(inbox.reofferRetained(100, 7, inbox.generation(), 16).status == TextureReofferStatus::StaleEpoch,
        "cross-epoch replay is rejected");
    bool rejected = false;
    try { ViewerTextureBacking excessive(1, (std::numeric_limits<std::size_t>::max)()); (void)excessive; }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "oversized bank metadata rejects before allocating an unbounded vector");
}

void wantedUploadEntryPressure()
{
    auto limits = smallLimits(); limits.maxBytes = 16; limits.maxTextureBytes = 16;
    limits.maxJobs = 1; limits.maxEntries = 1;
    std::array<std::uint8_t, 16> pixels{};
    const std::uint64_t wanted = 2;
    {
        ViewerTextureInbox inbox(limits); inbox.configure(true, 9); resetEvent(inbox);
        auto unrelated = inbox.prepareRaw(1, pixels.data(), pixels.size(), 2, 2, 4);
        require(inbox.publish(std::move(unrelated)), "unrelated pending Update fills entry table");
        require(inbox.setWanted(17, 9, 1, 10, &wanted, 1) == TextureCopyMiss::Ready, "wanted resource is registered");
        auto start = inbox.beginUpload(wanted);
        require(static_cast<bool>(start) && inbox.telemetry().priorityDrops == 1,
            "wanted upload-start preempts only unrelated unclaimed pending Update");
        auto prepared = inbox.prepareRaw(wanted, pixels.data(), pixels.size(), 2, 2, 4, 0,
            ViewerTextureSource::GlUpload, start.stamp());
        require(static_cast<bool>(prepared) && inbox.publish(std::move(prepared)), "wanted pixels use recomputed free slot");
        const auto event = updateEvent(inbox);
        require(event.resource == wanted && inbox.telemetry().bytes == 0,
            "only the wanted Update reaches consumer after preemption");
    }
    {
        ViewerTextureInbox inbox(limits); inbox.configure(true, 10); resetEvent(inbox);
        auto protectedPrepared = inbox.prepareRaw(1, pixels.data(), pixels.size(), 2, 2, 4);
        require(inbox.setWanted(17, 10, 1, 10, &wanted, 1) == TextureCopyMiss::Ready, "prepared pressure wanted set");
        auto rejected = inbox.beginUpload(wanted);
        require(!rejected && inbox.telemetry().priorityDrops == 0 && protectedPrepared.ownedBytes() == 16,
            "wanted upload-start cannot evict another Prepared owner");
    }
    {
        ViewerTextureInbox inbox(limits); inbox.configure(true, 11); resetEvent(inbox);
        auto protectedUpload = inbox.beginUpload(1);
        require(inbox.setWanted(17, 11, 1, 10, &wanted, 1) == TextureCopyMiss::Ready, "upload pressure wanted set");
        auto rejected = inbox.beginUpload(wanted);
        require(!rejected && protectedUpload && inbox.telemetry().priorityDrops == 0,
            "wanted upload-start cannot evict an active upload attempt");
    }
    {
        ViewerTextureInbox inbox(limits); inbox.configure(true, 12); resetEvent(inbox);
        inbox.remove(1);
        require(inbox.setWanted(17, 12, 1, 10, &wanted, 1) == TextureCopyMiss::Ready, "remove pressure wanted set");
        auto rejected = inbox.beginUpload(wanted);
        ViewerTextureInbox::Event event;
        require(!rejected && inbox.telemetry().priorityDrops == 0 && inbox.tryPop(event) &&
            event.kind == ViewerTextureInbox::EventKind::Remove,
            "wanted upload-start never discards a Remove control event");
    }
}
}

int main()
{
    try { ownershipAndReplay(); newSourceInvalidatesEvenWhenAdmissionFails(); budgetsAndLru(); resetAndSceneCount(); wantedUploadEntryPressure(); }
    catch (const std::exception& error) { ++failures; std::printf("Unexpected exception: %s\n", error.what()); }
    std::printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
