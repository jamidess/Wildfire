// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone CPU producer/owner handoff tests. No viewer, GL, D3D or profile I/O.
#include "../firedodo_viewer_texture_inbox.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks = 0, failures = 0;
void check(bool value, const char* name)
{
    ++checks;
    if (!value) { ++failures; std::fprintf(stderr, "FAIL: %s\n", name); }
}
std::array<std::uint8_t, 16> pixels{{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}};
ViewerTextureInbox::Prepared prepare(ViewerTextureInbox& inbox, std::uint64_t token)
{ return inbox.prepareRaw(token, pixels.data(), pixels.size(), 2, 2, 4); }
void initialReset(ViewerTextureInbox& inbox)
{
    ViewerTextureInbox::Event event;
    check(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Reset, "epoch produces explicit owner reset");
}
void ownedAndCoalesced()
{
    ViewerTextureInbox inbox;
    const auto token = ViewerTextureInbox::allocateResourceToken();
    check(token && ViewerTextureInbox::allocateResourceToken() != token, "unique lifetime tokens");
    check(!prepare(inbox, token), "disabled capture is empty");
    inbox.configure(true, 7);
    auto captured = prepare(inbox, token);
    check(static_cast<bool>(captured), "capture reserves owned pixels");
    const auto expected = pixels[0]; pixels[0] = 99;
    check(inbox.publish(std::move(captured)), "publish after simulated GL success");
    initialReset(inbox); // Must NOT drop newly captured work after enable.
    ViewerTextureInbox::Event event;
    check(inbox.tryPop(event) && event.snapshot.mips[0].bytes[0] == expected,
        "queued bytes survive input mutation and initial reset");
    check(event.resource == token && event.snapshot.resource == token &&
        event.snapshot.format == SkyTextureFormat::LinearRGBA8 && event.snapshot.lastMip == 0u &&
        event.snapshot.filter == SkyTextureFilter::Linear, "explicit base-only linear pilot contract");
    pixels[0] = expected;
    auto older = prepare(inbox, token), newer = prepare(inbox, token);
    check(inbox.publish(std::move(newer)), "newer worker completion accepted first");
    check(inbox.tryPop(event), "owner consumes newer before older worker finishes");
    check(!inbox.publish(std::move(older)), "old worker cannot overwrite already consumed newer revision");
    check(!inbox.tryPop(event), "stale worker produces no new event");
    auto first = prepare(inbox, token);
    check(inbox.publish(std::move(first)), "queue first revision");
    auto second = prepare(inbox, token);
    check(inbox.publish(std::move(second)), "coalesce later successful revision");
    check(inbox.tryPop(event) && !inbox.tryPop(event), "only newest queued revision consumed");
    check(inbox.telemetry().coalesced == 1 && inbox.telemetry().bytes == 0, "coalescing releases superseded bytes");
}
void limitsAndFailure()
{
    ViewerTextureInboxLimits limits; limits.maxBytes = 64; limits.maxTextureBytes = 16;
    limits.maxJobs = 1; limits.maxEntries = 4; limits.maxExtent = 4;
    ViewerTextureInbox inbox(limits); inbox.configure(true, 2); initialReset(inbox);
    {
        auto held = prepare(inbox, 1);
        check(static_cast<bool>(held) && !prepare(inbox, 2), "prepared jobs count against job cap");
        check(inbox.telemetry().bytes == 16 && inbox.telemetry().prepared == 1, "prepared bytes are budgeted before publish");
    }
    check(inbox.telemetry().bytes == 0 && inbox.telemetry().prepared == 0, "failed GL scope releases reservation");
    auto accepted = prepare(inbox, 1); check(inbox.publish(std::move(accepted)), "one queued job fits");
    check(!prepare(inbox, 1), "full budget rejects replacement reservation");
    ViewerTextureInbox::Event event;
    check(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Update,
        "rejected replacement keeps earlier successful queued data");
    check(!inbox.prepareRaw(1, pixels.data(), 15, 2, 2, 4), "exact raw byte count required");
    check(!inbox.prepareRaw(1, pixels.data(), 4, 2, 2, 1), "unsupported component interpretation rejected");
    check(!inbox.prepareRaw(1, pixels.data(), pixels.size(), 5, 5, 4), "oversized extent rejected");
    check(!inbox.prepareRaw(0, pixels.data(), pixels.size(), 2, 2, 4), "zero lifetime token rejected");
    const std::array<std::uint8_t,6> rgb{{7,8,9,10,11,12}};
    auto color = inbox.prepareRaw(3, rgb.data(), rgb.size(), 2, 1, 3);
    check(inbox.publish(std::move(color)) && inbox.tryPop(event) &&
        event.snapshot.mips[0].bytes[3] == 255 && event.snapshot.mips[0].bytes[7] == 255 &&
        event.snapshot.mips[0].bytes[4] == 10, "RGB expands to owned RGBA with opaque alpha");
}
void removalAndEpoch()
{
    ViewerTextureInbox inbox; inbox.configure(true, 4); initialReset(inbox);
    auto beforeRemoval = prepare(inbox, 10); inbox.remove(10);
    check(!inbox.publish(std::move(beforeRemoval)), "removal revokes captured but unpublished work");
    ViewerTextureInbox::Event event;
    check(inbox.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Remove && event.resource == 10,
        "owner receives source removal");
    auto stale = prepare(inbox, 20);
    inbox.configure(false, 4); inbox.configure(true, 5);
    auto fresh = prepare(inbox, 20);
    check(!inbox.publish(std::move(stale)), "prior epoch prepared work rejected");
    check(stale.ownedBytes() == 0, "rejected caller-owned Prepared releases pixels immediately");
    check(inbox.publish(std::move(fresh)), "new epoch producer work accepted");
    initialReset(inbox);
    check(inbox.tryPop(event) && event.epoch == 5, "new epoch update survives reset delivery");
    for (std::uint64_t token = 100; token < 400; ++token)
    {
        auto update = prepare(inbox, token);
        if (!inbox.publish(std::move(update)) || !inbox.tryPop(event)) { check(false, "finite metadata reused across many identities"); break; }
    }
    check(inbox.telemetry().bytes == 0 && inbox.telemetry().queued == 0, "popped metadata releases all owned bytes");
    ViewerTextureInboxLimits limit; limit.maxBytes = 64; limit.maxTextureBytes = 16; limit.maxJobs = 1; limit.maxEntries = 2;
    ViewerTextureInbox bounded(limit); bounded.configure(true, 1); initialReset(bounded);
    auto pending = prepare(bounded, 1); bounded.remove(1);
    check(!bounded.publish(std::move(pending)), "removal overflow invalidates old prepared generation");
    check(bounded.tryPop(event) && event.kind == ViewerTextureInbox::EventKind::Reset,
        "full removal channel emits bounded fail-closed reset");
    check(bounded.telemetry().bytes == 0 && bounded.telemetry().prepared == 0, "overflow releases prepared reservation");
    std::vector<ViewerTextureInbox::Prepared> retainedRejected;
    for (unsigned i = 0; i < 20; ++i)
    {
        bounded.configure(true, 100u + i);
        auto rejected = prepare(bounded, 50);
        bounded.configure(false, 100u + i);
        (void)bounded.publish(std::move(rejected));
        retainedRejected.push_back(std::move(rejected));
    }
    std::uint64_t retainedBytes = 0;
    for (const auto& rejected : retainedRejected) retainedBytes += rejected.ownedBytes();
    check(retainedBytes == 0 && bounded.telemetry().bytes == 0,
        "retaining rejected Prepared objects cannot accumulate unbudgeted pixels");
}
void concurrentProducers()
{
    ViewerTextureInboxLimits limits; limits.maxBytes = 256; limits.maxTextureBytes = 16;
    limits.maxJobs = 8; limits.maxEntries = 16;
    ViewerTextureInbox inbox(limits); inbox.configure(true, 9); initialReset(inbox);
    std::atomic<unsigned> running{4};
    std::vector<std::thread> threads;
    for (unsigned worker = 0; worker < 4; ++worker)
        threads.emplace_back([&, worker] {
            const auto token = ViewerTextureInbox::allocateResourceToken();
            const std::array<std::uint8_t,4> raw{{static_cast<std::uint8_t>(worker),2,3,255}};
            for (unsigned i = 0; i < 200; ++i)
            {
                auto prepared = inbox.prepareRaw(token, raw.data(), raw.size(), 1, 1, 4);
                if (prepared) (void)inbox.publish(std::move(prepared));
            }
            --running;
        });
    std::uint64_t consumed = 0;
    bool valid = true, bounded = true;
    ViewerTextureInbox::Event event;
    while (running.load() || inbox.telemetry().queued)
    {
        if (inbox.tryPop(event))
        {
            ++consumed;
            valid = valid && event.snapshot.validate() == SkyTextureCheck::Ready && event.epoch == 9;
        }
        const auto stats = inbox.telemetry();
        bounded = bounded && stats.bytes <= limits.maxBytes && stats.prepared + stats.queued <= limits.maxJobs;
        std::this_thread::yield();
    }
    for (auto& thread : threads) thread.join();
    const auto stats = inbox.telemetry();
    check(valid && bounded, "concurrent producers preserve payloads and hard global limits");
    check(stats.accepted > 0 && consumed + stats.coalesced == stats.accepted,
        "all accepted producer updates consumed or explicitly coalesced");
    check(stats.bytes == 0 && stats.prepared == 0 && stats.queued == 0, "concurrent exit leaves no reservations");
}
}
int main()
{
    ownedAndCoalesced(); limitsAndFailure(); removalAndEpoch(); concurrentProducers();
    std::printf("%s: %u checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
