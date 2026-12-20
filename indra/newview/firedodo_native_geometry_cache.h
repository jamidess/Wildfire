// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone reusable immutable geometry cache. One render-owner thread only.
// Logical generations are distinct from the fixed physical queue slot IDs.
// No viewer/GL integration, CPU waits, capability changes or implicit fallback.
#pragma once

#include "firedodo_native_geometry_cache_policy.h"
#include "firedodo_native_geometry_copy_queue.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

namespace firedodo_native
{
enum class GeometryCacheCheck
{
    Ready, Accepted, Unchanged, PendingCopy, UploadFull, ResidentBudget,
    CpuBudget, JobsFull, VersionsFull, IdentityCapacity, Protected, FrameBudget,
    Removed, Stale, RevisionConflict, Invalid, Poison, Closing,
    AllocationFailure, Oversize, Evicted, Missing
};
inline const char* geometryCacheCheckName(GeometryCacheCheck value) noexcept
{
    switch (value)
    {
#define FIREDODO_GEOMETRY_CACHE_NAME(x) case GeometryCacheCheck::x: return #x
        FIREDODO_GEOMETRY_CACHE_NAME(Ready); FIREDODO_GEOMETRY_CACHE_NAME(Accepted);
        FIREDODO_GEOMETRY_CACHE_NAME(Unchanged); FIREDODO_GEOMETRY_CACHE_NAME(PendingCopy);
        FIREDODO_GEOMETRY_CACHE_NAME(UploadFull); FIREDODO_GEOMETRY_CACHE_NAME(ResidentBudget);
        FIREDODO_GEOMETRY_CACHE_NAME(CpuBudget); FIREDODO_GEOMETRY_CACHE_NAME(JobsFull);
        FIREDODO_GEOMETRY_CACHE_NAME(VersionsFull); FIREDODO_GEOMETRY_CACHE_NAME(IdentityCapacity);
        FIREDODO_GEOMETRY_CACHE_NAME(Protected); FIREDODO_GEOMETRY_CACHE_NAME(FrameBudget);
        FIREDODO_GEOMETRY_CACHE_NAME(Removed);
        FIREDODO_GEOMETRY_CACHE_NAME(Stale); FIREDODO_GEOMETRY_CACHE_NAME(RevisionConflict);
        FIREDODO_GEOMETRY_CACHE_NAME(Invalid); FIREDODO_GEOMETRY_CACHE_NAME(Poison);
        FIREDODO_GEOMETRY_CACHE_NAME(Closing); FIREDODO_GEOMETRY_CACHE_NAME(AllocationFailure);
        FIREDODO_GEOMETRY_CACHE_NAME(Oversize); FIREDODO_GEOMETRY_CACHE_NAME(Evicted);
        FIREDODO_GEOMETRY_CACHE_NAME(Missing);
#undef FIREDODO_GEOMETRY_CACHE_NAME
    }
    return "Invalid";
}
struct NativeGeometryCacheConfig
{
    NativeGeometryCopyConfig copy{};
    std::size_t maxEntries = 8, maxPendingJobs = 8;
    // Owned immutable vertex/index payloads, including published/retiring
    // versions and replacement capture peak; not total process/allocator RAM.
    std::uint64_t cpuBytes = 32ull * 1024 * 1024;
};
struct NativeGeometryCacheView
{
    GeometryCacheHandle handle{};
    std::uint64_t logicalResource = 0, logicalRevision = 0;
    NativeGeometryCopyView geometry{}; // Borrow only; acquire BEFORE recording.
};
struct NativeGeometryCacheLease
{
    GeometryCacheHandle handle{};
    std::uint64_t logicalRevision = 0;
    NativeGeometryCopyLease geometry{};
};
// Per-call work allowance: previously queued Execute attempts plus successful
// new staging. A fresh job's Execute is not charged twice. Receipts survive
// later ordinary allocation failure and uncertain submission failure.
struct NativeGeometryCachePumpReceipt
{
    unsigned recoveredJobs = 0, admittedJobs = 0, attemptedJobs = 0, submittedJobs = 0;
    std::uint64_t recoveredPayloadBytes = 0, admittedPayloadBytes = 0;
    std::uint64_t attemptedPayloadBytes = 0, submittedPayloadBytes = 0;
    unsigned chargedJobs() const noexcept { return recoveredJobs + admittedJobs; }
    std::uint64_t chargedPayloadBytes() const noexcept { return recoveredPayloadBytes + admittedPayloadBytes; }
};

struct NativeGeometryCacheTelemetry
{
    NativeGeometryCopyTelemetry copy{};
    std::uint64_t cpuBytes = 0, cpuPeakBytes = 0;
    std::uint64_t acceptedUpdates = 0, unchangedUpdates = 0, coalescedUpdates = 0;
    std::uint64_t publishedUpdates = 0, evictions = 0, removals = 0, backpressure = 0;
    std::size_t entries = 0, retiringEntries = 0, pendingJobs = 0, liveVersions = 0;
    bool active = false, closing = false, poisoned = false;
};

class NativeGeometryCache
{
    static constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
    enum class Phase { Free, Uploading, Published, Retiring };
    struct Version
    {
        GeometryCacheHandle handle{};
        std::uint64_t logicalRevision = 0;
        GeometrySnapshot source;
        GeometryCpuReservation cpu{};
        NativeGeometryCopyTicket ticket{};
        std::array<NativeGeometryCopyLease, 8> leases{};
        Phase phase = Phase::Free;
    };
    struct Entry
    {
        GeometryCacheHandle handle{};
        std::uint64_t highestRevision = 0, waitingRevision = 0, lastUse = 0;
        GeometrySnapshot waiting;
        GeometryCpuReservation cpu{};
        std::size_t published = none, uploading = none;
    };
    struct State
    {
        GeometryCachePolicy policy;
        NativeGeometryCopyQueue queue;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        NativeGeometryCacheConfig config;
        std::vector<Entry> entries;
        std::vector<Version> versions;
        NativeGeometryCacheTelemetry stats;
        std::uint64_t clock = 0;
        std::size_t nextPump = 0;
        bool closing = false, created = false;
#if defined(FIREDODO_GEOMETRY_CACHE_TEST_HOOKS)
        bool failAdmission = false;
        unsigned failAfterAdmissions = 0;
        HRESULT admissionFailure = E_OUTOFMEMORY;
#endif
    };
    std::unique_ptr<State> m;
    bool mAttempted = false;
    HRESULT mLastError = S_OK;

    GeometryCacheCheck result(GeometryCacheCheck check, HRESULT hr = S_OK) noexcept
    { mLastError = hr; return check; }
    GeometryCacheCheck blocked(GeometryCacheCheck check) noexcept
    { if (m) ++m->stats.backpressure; return result(check, S_FALSE); }
    static GeometryCacheCheck policyCheck(GeometryCachePolicyCheck check) noexcept
    {
        switch (check)
        {
        case GeometryCachePolicyCheck::Ready: return GeometryCacheCheck::Ready;
        case GeometryCachePolicyCheck::AlreadyRegistered: return GeometryCacheCheck::Unchanged;
        case GeometryCachePolicyCheck::SlotsFull: return GeometryCacheCheck::IdentityCapacity;
        case GeometryCachePolicyCheck::Protected: return GeometryCacheCheck::Protected;
        case GeometryCachePolicyCheck::Removed: return GeometryCacheCheck::Removed;
        case GeometryCachePolicyCheck::NotRegistered: return GeometryCacheCheck::Missing;
        case GeometryCachePolicyCheck::CpuBudgetExhausted: return GeometryCacheCheck::CpuBudget;
        case GeometryCachePolicyCheck::CpuSnapshotsFull: return GeometryCacheCheck::VersionsFull;
        case GeometryCachePolicyCheck::OwnerMismatch:
        case GeometryCachePolicyCheck::StaleEpoch:
        case GeometryCachePolicyCheck::StaleHandle: return GeometryCacheCheck::Stale;
        default: return GeometryCacheCheck::Invalid;
        }
    }
    GeometryCacheCheck admission() noexcept
    {
        if (!m || !m->created) return result(GeometryCacheCheck::Invalid, E_UNEXPECTED);
        if (m->queue.telemetry().poisoned) return result(GeometryCacheCheck::Poison, m->queue.failureReason());
        if (m->closing) return result(GeometryCacheCheck::Closing, E_ABORT);
        return GeometryCacheCheck::Ready;
    }
    GeometryCacheCheck valid(GeometryCacheHandle handle) noexcept
    {
        const auto ready = admission();
        if (ready != GeometryCacheCheck::Ready) return ready;
        return result(policyCheck(m->policy.validate(handle)));
    }
    static bool hasLeases(const Version& version) noexcept
    {
        for (const auto& lease : version.leases) if (lease.valid()) return true;
        return false;
    }
    static D3D12_RESOURCE_DESC buffer(std::uint64_t bytes) noexcept
    {
        D3D12_RESOURCE_DESC description{}; description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        description.Width = bytes; description.Height = 1; description.DepthOrArraySize = 1;
        description.MipLevels = 1; description.SampleDesc.Count = 1;
        description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; return description;
    }
    GeometryCacheCheck allocationBytes(std::uint64_t vertices, std::uint64_t indices,
        std::uint64_t& output) noexcept
    {
        output = 0;
        const auto vd = buffer(vertices), id = buffer(indices);
        const auto va = m->device->GetResourceAllocationInfo(0, 1, &vd);
        const auto ia = m->device->GetResourceAllocationInfo(0, 1, &id);
        if (!va.SizeInBytes || !ia.SizeInBytes || va.SizeInBytes == geometryCacheInvalid ||
            ia.SizeInBytes == geometryCacheInvalid || ia.SizeInBytes > geometryCacheInvalid - va.SizeInBytes)
            return result(GeometryCacheCheck::Invalid, E_FAIL);
        output = va.SizeInBytes + ia.SizeInBytes; return GeometryCacheCheck::Ready;
    }
    static bool same(const GeometrySnapshot& owned, const GeometrySnapshotSource& source) noexcept
    {
        return source.vertices && source.indices && owned.ready() &&
            owned.vertexBytes() == source.vertexBytes && owned.vertexStride() == source.vertexStride &&
            owned.indexCount() == source.indexCount &&
            std::memcmp(owned.vertexData(), source.vertices, static_cast<std::size_t>(source.vertexBytes)) == 0 &&
            std::memcmp(owned.indexData(), source.indices, static_cast<std::size_t>(owned.indexBytes())) == 0;
    }
    void touch(Entry& entry) noexcept
    {
        if (m->clock == geometryCacheInvalid - 1)
        { for (auto& old : m->entries) old.lastUse = 0; m->clock = 0; }
        entry.lastUse = ++m->clock;
    }
    GeometryCacheCheck poison(HRESULT hr) noexcept
    {
        if (m) { m->queue.poisonUncertainSubmission(hr); hr = m->queue.failureReason(); }
        return result(GeometryCacheCheck::Poison, FAILED(hr) ? hr : E_FAIL);
    }
    bool releaseCpu(GeometryCpuReservation& reservation) noexcept
    {
        if (!reservation.valid()) return true;
        if (m->policy.releaseCpu(reservation) != GeometryCachePolicyCheck::Ready)
        { (void)poison(E_UNEXPECTED); return false; }
        reservation = {}; return true;
    }
    bool clearVersion(Version& version) noexcept
    {
        if (!releaseCpu(version.cpu)) return false;
        version = {}; return true;
    }
    bool retireVersion(std::size_t index) noexcept
    {
        if (index == none) return true;
        auto& version = m->versions[index];
        if (version.phase == Phase::Free) return true;
        const bool alreadyRetiring = version.phase == Phase::Retiring;
        const auto hr = m->queue.retire(version.ticket);
        // E_INVALIDARG is accepted ONLY for a known exact retiring ticket that
        // queue.poll() has already reclaimed. No completion is inferred for a
        // fresh/unknown ticket, timeout, removal intent or arbitrary HRESULT.
        if (hr == S_OK || (alreadyRetiring && hr == E_INVALIDARG)) return clearVersion(version);
        if (hr == S_FALSE) { version.phase = Phase::Retiring; return true; }
        (void)poison(hr); return false;
    }
    bool sweep() noexcept
    {
        for (std::size_t i = 0; i < m->versions.size(); ++i)
            if (m->versions[i].phase == Phase::Retiring && !retireVersion(i)) return false;
        for (auto& entry : m->entries)
        {
            if (!m->policy.isRetiring(entry.handle)) continue;
            bool remains = false;
            for (const auto& version : m->versions)
                if (version.phase != Phase::Free && version.handle == entry.handle) remains = true;
            if (remains || entry.waiting.ready()) continue;
            if (m->policy.releaseRetired(entry.handle) != GeometryCachePolicyCheck::Ready)
            { (void)poison(E_UNEXPECTED); return false; }
            entry = {};
        }
        return true;
    }
    static bool sameTicket(const NativeGeometryCopyTicket& a, const NativeGeometryCopyTicket& b) noexcept
    { return a.owner == b.owner && a.deviceEpoch == b.deviceEpoch && a.serial == b.serial && a.resource == b.resource && a.revision == b.revision; }
    static bool sameLease(const NativeGeometryCopyLease& a, const NativeGeometryCopyLease& b) noexcept
    { return a.owner == b.owner && a.deviceEpoch == b.deviceEpoch && a.versionSerial == b.versionSerial && a.serial == b.serial && a.timeline == b.timeline; }
    Version* leaseVersion(const NativeGeometryCacheLease& lease, NativeGeometryCopyLease*& held) noexcept
    {
        held = nullptr;
        if (!m || !lease.geometry.valid()) return nullptr;
        for (auto& version : m->versions)
            if (version.phase != Phase::Free && version.handle == lease.handle && version.logicalRevision == lease.logicalRevision)
                for (auto& candidate : version.leases) if (sameLease(candidate, lease.geometry))
                { held = &candidate; return &version; }
        return nullptr;
    }
public:
    NativeGeometryCache() = default;
    NativeGeometryCache(const NativeGeometryCache&) = delete;
    NativeGeometryCache& operator=(const NativeGeometryCache&) = delete;
    NativeGeometryCache(NativeGeometryCache&&) = delete;
    NativeGeometryCache& operator=(NativeGeometryCache&&) = delete;
    ~NativeGeometryCache()
    {
        // Explicit nonblocking close is mandatory. An uncertain owner is kept
        // intact with fences/queues/CPU data; no destructor-time GPU/OS calls.
        if (m) (void)m.release();
    }
    HRESULT create(ID3D12Device* device, const NativeGeometryCacheConfig& config = {}) noexcept
    {
        if (mAttempted || m) return E_UNEXPECTED;
        if (!device || !config.maxEntries || config.maxEntries > GeometryCachePolicy::maxEntries ||
            !config.maxPendingJobs || config.maxPendingJobs > config.maxEntries ||
            config.copy.maxVersions < config.maxEntries || config.copy.maxVersions > 64 ||
            !config.cpuBytes || config.cpuBytes > 1024ull * 1024 * 1024) return E_INVALIDARG;
        mAttempted = true;
        try
        {
            auto candidate = std::make_unique<State>(); candidate->config = config; candidate->device = device;
            candidate->entries.resize(config.maxEntries); candidate->versions.resize(config.copy.maxVersions);
            GeometryCachePolicyLimits limits;
            limits.maxEntries = config.maxEntries; limits.maxCpuSnapshots = config.copy.maxVersions + config.maxEntries + 1;
            limits.maxCpuBytes = config.cpuBytes;
            const auto owner = geometry_copy_detail::reserveIdentity();
            if (!owner || candidate->policy.create(owner, config.copy.deviceEpoch, limits) != GeometryCachePolicyCheck::Ready)
                return E_INVALIDARG;
            const auto hr = candidate->queue.create(device, config.copy);
            if (hr != S_OK) return hr;
            candidate->created = true; m = std::move(candidate); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    HRESULT lastError() const noexcept { return mLastError; }
    HRESULT failureReason() const noexcept { return m ? m->queue.failureReason() : S_OK; }
    HRESULT registerConsumerTimeline(QueueKind kind, ID3D12CommandQueue* queue,
        ID3D12Fence* fence, TimelineKey& output) noexcept
    {
        output = {};
        if (admission() != GeometryCacheCheck::Ready) return mLastError;
        return m->queue.registerConsumerTimeline(kind, queue, fence, output);
    }
    GeometryCacheCheck registerResource(std::uint64_t resource, GeometryCacheHandle& output) noexcept
    {
        output = {}; const auto ready = admission(); if (ready != GeometryCacheCheck::Ready) return ready;
        const auto check = m->policy.registerResource(resource, output);
        if (check == GeometryCachePolicyCheck::Ready)
        { auto& entry = m->entries[output.slot]; entry = {}; entry.handle = output; touch(entry); }
        return result(policyCheck(check));
    }
    GeometryCacheCheck update(GeometryCacheHandle handle, const GeometrySnapshotSource& source) noexcept
    {
        const auto checked = valid(handle); if (checked != GeometryCacheCheck::Ready) return checked;
        auto& entry = m->entries[handle.slot];
        if (source.resource != m->policy.resource(handle) || !source.revision || source.revision == geometryCacheInvalid ||
            !source.vertices || !source.indices || !source.vertexBytes || !source.indexCount ||
            source.vertexStride < 4 || source.vertexStride > GeometrySnapshotLimits::hardMaxVertexStride || source.vertexStride % 4 ||
            source.vertexBytes % source.vertexStride || source.indexCount > UINT_MAX || source.indexCount > geometryCacheInvalid / 4)
            return result(GeometryCacheCheck::Invalid, E_INVALIDARG);
        if (source.revision < entry.highestRevision) return result(GeometryCacheCheck::Stale, E_INVALIDARG);
        if (source.revision == entry.highestRevision)
        {
            const GeometrySnapshot* old = entry.waiting.ready() ? &entry.waiting : nullptr;
            if (!old)
                for (const auto& version : m->versions)
                    if (version.phase != Phase::Free && version.handle == handle && version.logicalRevision == source.revision)
                    { old = &version.source; break; }
            if (!old || !same(*old, source)) return result(GeometryCacheCheck::RevisionConflict, E_INVALIDARG);
            ++m->stats.unchangedUpdates; touch(entry); return result(GeometryCacheCheck::Unchanged);
        }
        const auto indexBytes = source.indexCount * 4;
        if (source.vertexBytes > geometryCacheInvalid - indexBytes) return result(GeometryCacheCheck::Invalid, E_INVALIDARG);
        const auto bytes = source.vertexBytes + indexBytes;
        const GeometrySnapshotLimits snapshotLimits;
        const auto copy = m->queue.telemetry();
        if (source.vertexBytes > snapshotLimits.maxVertexBytes || indexBytes > snapshotLimits.maxIndexBytes ||
            bytes > snapshotLimits.maxPacketBytes || bytes > copy.uploadSlotCapacityBytes)
            return result(GeometryCacheCheck::Oversize, E_INVALIDARG);
        std::uint64_t allocated = 0;
        const auto allocation = allocationBytes(source.vertexBytes, indexBytes, allocated);
        if (allocation != GeometryCacheCheck::Ready) return allocation;
        if (allocated > m->config.copy.destinationBytes) return result(GeometryCacheCheck::Oversize, E_OUTOFMEMORY);
        const bool replacing = entry.waiting.ready();
        if (!replacing && telemetry().pendingJobs == m->config.maxPendingJobs) return blocked(GeometryCacheCheck::JobsFull);
        // During capture BOTH old and candidate payloads exist. Do not subtract
        // the old waiting reservation until the candidate is owned and valid.
        const auto cpu = m->policy.stats().cpuBytes;
        if (bytes > m->config.cpuBytes || bytes > m->config.cpuBytes - cpu) return blocked(GeometryCacheCheck::CpuBudget);
        GeometryCpuReservation reservation{};
        if (!replacing)
        {
            const auto reserved = m->policy.reserveCpu(handle, bytes, reservation);
            if (reserved != GeometryCachePolicyCheck::Ready) return blocked(policyCheck(reserved));
        }
        GeometryPhysicalUpload physical;
        const auto issued = m->policy.nextUpload(handle, physical);
        if (issued != GeometryCachePolicyCheck::Ready)
        { if (reservation.valid()) (void)releaseCpu(reservation); return result(policyCheck(issued), E_FAIL); }
        GeometrySnapshot candidate;
        GeometrySnapshotSource stamped{physical.resource, physical.revision, source.vertices, source.vertexBytes,
            source.vertexStride, source.indices, source.indexCount};
        const auto captured = GeometrySnapshot::capture(stamped, candidate);
        if (captured != GeometrySnapshotCheck::Ready)
        {
            if (reservation.valid()) (void)releaseCpu(reservation);
            return result(captured == GeometrySnapshotCheck::AllocationFailure ? GeometryCacheCheck::AllocationFailure : GeometryCacheCheck::Invalid,
                captured == GeometrySnapshotCheck::AllocationFailure ? E_OUTOFMEMORY : E_INVALIDARG);
        }
        m->stats.cpuPeakBytes = (std::max)(m->stats.cpuPeakBytes, cpu + bytes);
        if (replacing)
        {
            const auto replaced = m->policy.replaceCpu(entry.cpu, bytes, reservation);
            if (replaced != GeometryCachePolicyCheck::Ready) return result(policyCheck(replaced), E_OUTOFMEMORY);
            ++m->stats.coalescedUpdates;
        }
        entry.waiting = std::move(candidate); entry.cpu = reservation; entry.waitingRevision = source.revision;
        entry.highestRevision = source.revision; touch(entry); ++m->stats.acceptedUpdates;
        return result(GeometryCacheCheck::Accepted);
    }
    GeometryCacheCheck pump(unsigned maximumJobs = 1) noexcept
    {
        if (!maximumJobs)
        {
            const auto ready = admission();
            return ready == GeometryCacheCheck::Ready ? result(GeometryCacheCheck::Invalid, E_INVALIDARG) : ready;
        }
        NativeGeometryCachePumpReceipt ignored;
        return pumpBounded(maximumJobs, geometryCacheInvalid, ignored);
    }
    GeometryCacheCheck pumpBounded(unsigned maximumJobs, std::uint64_t maximumPayloadBytes,
        NativeGeometryCachePumpReceipt& output) noexcept
    {
        output = {};
        const auto ready = admission(); if (ready != GeometryCacheCheck::Ready) return ready;
        const auto polled = m->queue.poll(); if (FAILED(polled)) return poison(polled);
        if (!sweep()) return GeometryCacheCheck::Poison;
        // A previous call may have enqueued real owned work before a later
        // ordinary allocation failure. It must progress without another update.
        const auto oldQueued = m->queue.telemetry().queuedJobs;
        if (oldQueued && maximumJobs && maximumPayloadBytes)
        {
            NativeGeometryCopySubmitReceipt recovered;
            const auto submitted = m->queue.submitPendingBounded(maximumJobs, maximumPayloadBytes, recovered);
            output.recoveredJobs = recovered.attemptedJobs;
            output.recoveredPayloadBytes = recovered.attemptedPayloadBytes;
            output.attemptedJobs = recovered.attemptedJobs; output.submittedJobs = recovered.submittedJobs;
            output.attemptedPayloadBytes = recovered.attemptedPayloadBytes;
            output.submittedPayloadBytes = recovered.submittedPayloadBytes;
            if (FAILED(submitted)) return poison(submitted);
        }
        for (auto& entry : m->entries)
        {
            if (entry.uploading == none) continue;
            auto& version = m->versions[entry.uploading]; NativeGeometryCopyView view;
            const auto hr = m->queue.ready(version.ticket, view);
            if (FAILED(hr)) return poison(hr);
            if (hr != S_OK) continue;
            if (!retireVersion(entry.published)) return GeometryCacheCheck::Poison;
            entry.published = entry.uploading; entry.uploading = none;
            version.phase = Phase::Published; ++m->stats.publishedUpdates;
        }
        // A bounded call may leave an older queued prefix for another frame.
        // Do not let fresh enqueue bypass it. Zero caps still observe, reclaim
        // and publish completed COPY versions above, without new GPU work.
        if (m->queue.telemetry().queuedJobs)
            return output.recoveredJobs ? result(GeometryCacheCheck::Accepted) : blocked(GeometryCacheCheck::FrameBudget);
        if (!maximumJobs || !maximumPayloadBytes)
        {
            const auto state = telemetry();
            return result(state.pendingJobs || state.copy.inFlightCopies ? GeometryCacheCheck::PendingCopy : GeometryCacheCheck::Ready);
        }
        GeometryCacheCheck pressure = GeometryCacheCheck::Ready;
        unsigned admitted = 0;
        const auto start = m->nextPump;
        for (std::size_t step = 0; step < m->entries.size() && admitted < maximumJobs - output.recoveredJobs; ++step)
        {
            const auto index = (start + step) % m->entries.size(); auto& entry = m->entries[index];
            if (!entry.waiting.ready() || entry.uploading != none) continue;
            const auto payloadBytes = entry.waiting.totalBytes();
            if (payloadBytes > maximumPayloadBytes - output.chargedPayloadBytes())
            { pressure = GeometryCacheCheck::FrameBudget; continue; }
            m->nextPump = (index + 1) % m->entries.size();
            std::size_t free = none;
            for (std::size_t i = 0; i < m->versions.size(); ++i) if (m->versions[i].phase == Phase::Free) { free = i; break; }
            if (free == none) { pressure = GeometryCacheCheck::VersionsFull; continue; }
            const auto copy = m->queue.telemetry();
            if (copy.queuedJobs + copy.inFlightCopies == m->config.copy.slotCount)
            { pressure = GeometryCacheCheck::UploadFull; continue; }
            std::uint64_t bytes = 0;
            if (allocationBytes(entry.waiting.vertexBytes(), entry.waiting.indexBytes(), bytes) != GeometryCacheCheck::Ready)
                return poison(E_FAIL);
            if (copy.residentDestinationBytes > m->config.copy.destinationBytes) return poison(E_UNEXPECTED);
            if (bytes > m->config.copy.destinationBytes - copy.residentDestinationBytes)
            { pressure = GeometryCacheCheck::ResidentBudget; continue; }
            NativeGeometryCopyTicket ticket;
            HRESULT hr = S_OK;
#if defined(FIREDODO_GEOMETRY_CACHE_TEST_HOOKS)
            if (m->failAdmission && admitted == m->failAfterAdmissions)
            { hr = m->admissionFailure; m->failAdmission = false; }
            else
#endif
                hr = m->queue.enqueue(entry.waiting, ticket);
            if (hr == S_FALSE) { pressure = GeometryCacheCheck::VersionsFull; continue; }
            if (hr != S_OK)
            {
                if (m->queue.telemetry().poisoned) return result(GeometryCacheCheck::Poison, hr);
                return result(GeometryCacheCheck::AllocationFailure, hr);
            }
            // Charge immediately: a later ordinary OOM can leave this exact
            // staged job queued, and must not erase the caller's frame work.
            ++output.admittedJobs; output.admittedPayloadBytes += payloadBytes;
            auto& version = m->versions[free]; version.handle = entry.handle;
            version.logicalRevision = entry.waitingRevision; version.source = std::move(entry.waiting);
            version.cpu = entry.cpu; version.ticket = ticket; version.phase = Phase::Uploading;
            entry.cpu = {}; entry.waitingRevision = 0; entry.uploading = free; ++admitted;
        }
        if (admitted)
        {
            NativeGeometryCopySubmitReceipt fresh;
            const auto submitted = m->queue.submitPendingBounded(admitted, output.admittedPayloadBytes, fresh);
            output.attemptedJobs += fresh.attemptedJobs; output.submittedJobs += fresh.submittedJobs;
            output.attemptedPayloadBytes += fresh.attemptedPayloadBytes;
            output.submittedPayloadBytes += fresh.submittedPayloadBytes;
            if (submitted != S_OK || fresh.submittedJobs != admitted)
                return poison(FAILED(submitted) ? submitted : E_UNEXPECTED);
            return result(GeometryCacheCheck::Accepted);
        }
        if (pressure != GeometryCacheCheck::Ready) return blocked(pressure);
        if (output.recoveredJobs) return result(GeometryCacheCheck::Accepted);
        const auto state = telemetry();
        return result(state.pendingJobs || state.copy.inFlightCopies ? GeometryCacheCheck::PendingCopy : GeometryCacheCheck::Ready);
    }
    GeometryCacheCheck latest(GeometryCacheHandle handle, NativeGeometryCacheView& output) noexcept
    {
        output = {}; const auto checked = valid(handle); if (checked != GeometryCacheCheck::Ready) return checked;
        auto& entry = m->entries[handle.slot];
        if (entry.published == none)
            return result(entry.highestRevision ? GeometryCacheCheck::PendingCopy : GeometryCacheCheck::Missing);
        auto& version = m->versions[entry.published]; NativeGeometryCopyView view;
        const auto hr = m->queue.ready(version.ticket, view);
        if (FAILED(hr)) return poison(hr);
        if (hr != S_OK) return result(GeometryCacheCheck::PendingCopy, hr);
        output = {handle, m->policy.resource(handle), version.logicalRevision, view}; touch(entry);
        return result(GeometryCacheCheck::Ready);
    }
    GeometryCacheCheck exact(GeometryCacheHandle handle, std::uint64_t revision, NativeGeometryCacheView& output) noexcept
    {
        output = {};
        if (!revision || revision == geometryCacheInvalid) return result(GeometryCacheCheck::Invalid, E_INVALIDARG);
        const auto checked = latest(handle, output);
        if (checked == GeometryCacheCheck::Ready && output.logicalRevision == revision) return checked;
        output = {};
        if (checked != GeometryCacheCheck::Ready && checked != GeometryCacheCheck::PendingCopy && checked != GeometryCacheCheck::Missing) return checked;
        const auto& entry = m->entries[handle.slot];
        if ((entry.waiting.ready() && entry.waitingRevision == revision) ||
            (entry.uploading != none && m->versions[entry.uploading].logicalRevision == revision)) return result(GeometryCacheCheck::PendingCopy);
        return result(revision < entry.highestRevision ? GeometryCacheCheck::Stale : GeometryCacheCheck::Missing);
    }
    HRESULT acquire(const NativeGeometryCacheView& expected, TimelineKey timeline,
        NativeGeometryCacheLease& lease, NativeGeometryCopyView& output) noexcept
    {
        lease = {}; output = {};
        NativeGeometryCacheView current;
        const auto check = exact(expected.handle, expected.logicalRevision, current);
        if (check != GeometryCacheCheck::Ready)
        {
            if (check == GeometryCacheCheck::PendingCopy || check == GeometryCacheCheck::Missing) return E_PENDING;
            if (check == GeometryCacheCheck::Poison) return FAILED(mLastError) ? mLastError : E_FAIL;
            if (check == GeometryCacheCheck::Closing || check == GeometryCacheCheck::Removed) return E_ABORT;
            return E_INVALIDARG;
        }
        if (current.logicalResource != expected.logicalResource || !sameTicket(current.geometry.ticket, expected.geometry.ticket)) return E_INVALIDARG;
        auto& version = m->versions[m->entries[expected.handle.slot].published];
        auto available = std::find_if(version.leases.begin(), version.leases.end(), [](const auto& item) { return !item.valid(); });
        if (available == version.leases.end()) return S_FALSE;
        NativeGeometryCopyLease held; const auto hr = m->queue.acquire(version.ticket, timeline, held, output);
        if (hr != S_OK) return hr;
        *available = held; lease = {expected.handle, expected.logicalRevision, held}; return S_OK;
    }
    HRESULT seal(const NativeGeometryCacheLease& lease, CompletionPoint& output) noexcept
    {
        output = {}; NativeGeometryCopyLease* held = nullptr;
        if (!leaseVersion(lease, held)) return E_INVALIDARG;
        const auto hr = m->queue.seal(lease.geometry, output);
        if (hr == S_OK) *held = {};
        return hr;
    }
    HRESULT cancel(const NativeGeometryCacheLease& lease) noexcept
    {
        NativeGeometryCopyLease* held = nullptr;
        if (!leaseVersion(lease, held)) return E_INVALIDARG;
        const auto hr = m->queue.cancel(lease.geometry);
        if (hr == S_OK) *held = {};
        return hr;
    }
    GeometryCacheCheck remove(GeometryCacheHandle handle) noexcept
    {
        const auto ready = admission(); if (ready != GeometryCacheCheck::Ready) return ready;
        if (m->policy.isRetiring(handle)) return result(GeometryCacheCheck::Removed);
        const auto checked = m->policy.remove(handle);
        if (checked != GeometryCachePolicyCheck::Ready) return result(policyCheck(checked));
        auto& entry = m->entries[handle.slot];
        if (!releaseCpu(entry.cpu)) return GeometryCacheCheck::Poison;
        entry.waiting = {}; entry.waitingRevision = 0;
        for (std::size_t i = 0; i < m->versions.size(); ++i)
            if (m->versions[i].phase != Phase::Free && m->versions[i].handle == handle && !retireVersion(i)) return GeometryCacheCheck::Poison;
        entry.published = entry.uploading = none; ++m->stats.removals;
        if (!sweep()) return GeometryCacheCheck::Poison;
        return result(GeometryCacheCheck::Removed);
    }
    GeometryCacheCheck evictLeastRecent() noexcept
    {
        const auto ready = admission(); if (ready != GeometryCacheCheck::Ready) return ready;
        Entry* selected = nullptr;
        for (auto& entry : m->entries)
        {
            if (m->policy.validate(entry.handle) != GeometryCachePolicyCheck::Ready || entry.waiting.ready() || entry.uploading != none) continue;
            bool held = false;
            for (const auto& version : m->versions)
                if (version.phase != Phase::Free && version.handle == entry.handle && hasLeases(version)) held = true;
            if (!held && (!selected || entry.lastUse < selected->lastUse)) selected = &entry;
        }
        if (!selected) return blocked(GeometryCacheCheck::Protected);
        const auto removed = remove(selected->handle);
        if (removed != GeometryCacheCheck::Removed) return removed;
        ++m->stats.evictions; return result(GeometryCacheCheck::Evicted);
    }
    void poisonUncertainSubmission(HRESULT hr = E_FAIL) noexcept { (void)poison(FAILED(hr) ? hr : E_FAIL); }
    HRESULT closeNonBlocking() noexcept
    {
        mAttempted = true;
        if (!m) return S_OK;
        m->closing = true;
        // queue retains every COPY/consumer requirement and active lease. It
        // alone proves final GPU retirement; intent never substitutes for it.
        const auto hr = m->queue.closeNonBlocking();
        if (hr != S_OK) return hr;
        m.reset(); return S_OK;
    }
    NativeGeometryCacheTelemetry telemetry() const noexcept
    {
        if (!m) return {};
        auto output = m->stats; output.copy = m->queue.telemetry();
        const auto policy = m->policy.stats(); output.cpuBytes = policy.cpuBytes;
        output.cpuPeakBytes = (std::max)(output.cpuPeakBytes, policy.peakCpuBytes);
        output.entries = policy.liveSlots; output.retiringEntries = policy.retiringSlots;
        output.liveVersions = output.copy.liveVersions;
        for (const auto& entry : m->entries) if (entry.waiting.ready()) ++output.pendingJobs;
        output.active = m->created; output.closing = m->closing; output.poisoned = output.copy.poisoned;
        return output;
    }
#if defined(FIREDODO_GEOMETRY_CACHE_TEST_HOOKS)
    void failAdmissionForTesting(unsigned afterSuccessfulEnqueues, HRESULT reason = E_OUTOFMEMORY) noexcept
    {
        if (m && FAILED(reason))
        { m->failAdmission = true; m->failAfterAdmissions = afterSuccessfulEnqueues; m->admissionFailure = reason; }
    }
#if defined(FIREDODO_GEOMETRY_COPY_TEST_HOOKS)
    ID3D12CommandQueue* copyQueueForTesting() const noexcept
    { return m ? m->queue.copyQueueForTesting() : nullptr; }
#endif
#endif
};
}
