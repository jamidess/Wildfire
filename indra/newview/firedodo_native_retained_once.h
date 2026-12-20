// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Render-thread-only retained CPU source + exact early texture leases + one
// geometry COPY packet. Renderer/readbacks remain with the caller. Caller owns
// at most ONE instance globally and retains it/cache/inbox through all renderer
// bindings and safe close. No viewer, GL, recapture, new fetch or fence wait.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "firedodo_native_once_status.h"
#include "firedodo_native_grass_copy_geometry.h"
#include "firedodo_native_copy_texture_bindings.h"
#include "firedodo_native_lighting_parameters.h"
#include <memory>
#include <utility>

namespace firedodo_native
{
enum class RetainedOnceResult { Inactive, Pending, Ready, Submitted, Failed };
enum class RetainedOnceFailure
{
    None, InvalidRequest, SourceLimit, PayloadLimit, Busy, WrongRequest,
    StaleEpoch, Reset, Removed, Expired, ReversedFrame, Closing,
    TextureUnavailable, GeometryFailure, Cancelled, RenderFailure, Poisoned, AllocationFailure
};

class RetainedGrassOnceRequest
{
    struct State
    {
        NativeOnceClock clock;
        GrassSnapshot source;
        GrassFrameView view;
        TerrainLightingParameters lighting;
        bool hasLighting = false;
        NativeCopyTextureCache* cache = nullptr;
        ViewerTextureInbox* inbox = nullptr;
        std::uint64_t inboxGeneration = 0;
        std::size_t selectedSourceDrawCount = 0;
        std::uint64_t retainedCpuBytes = 0;
        NativeCopyTextureBindings earlyTextures;
        GrassGeometryCopyPacket geometry;
        RetainedOnceResult phase = RetainedOnceResult::Pending;
        RetainedOnceFailure reason = RetainedOnceFailure::None;
        HRESULT failure = S_OK;
        bool closing = false, uncertain = false;
    };
    std::unique_ptr<State> m;
    HRESULT mCreationFailure = S_OK;

    static bool payloadBytes(const GrassSnapshot& source, const GrassFrameView& view,
        std::uint64_t& output) noexcept
    {
        output = sizeof(State);
        const auto charge = [&](std::uint64_t bytes) {
            if (bytes > maxRetainedCpuBytes - output) return false;
            output += bytes; return true;
        };
        const auto vertexBytes = static_cast<std::uint64_t>(source.vertices().size()) * sizeof(GrassVertex);
        const auto indexBytes = static_cast<std::uint64_t>(source.indices().size()) * sizeof(std::uint32_t);
        const GeometrySnapshotLimits geometryLimits;
        if (vertexBytes > geometryLimits.maxVertexBytes || indexBytes > geometryLimits.maxIndexBytes ||
            vertexBytes + indexBytes > geometryLimits.maxPacketBytes) return false;
        // Both the retained GrassSnapshot AND immutable packet CPU geometry.
        if (!charge(2 * (vertexBytes + indexBytes)) || !charge(source.draws().size() * sizeof(GrassDraw)) ||
            !charge(source.textures().size() * sizeof(SkyTextureSnapshot)) ||
            !charge(view.matrices.size() * sizeof(GrassDrawMatrices))) return false;
        std::uint64_t textureBytes = 0;
        for (const auto& texture : source.textures())
        {
            if (!charge(texture.mips.size() * sizeof(texture.mips.front()))) return false;
            for (const auto& mip : texture.mips)
            {
                if (mip.bytes.size() > maxTextureBytes - textureBytes || !charge(mip.bytes.size())) return false;
                textureBytes += mip.bytes.size();
            }
        }
        for (const auto& matrix : view.matrices)
            if (!charge(matrix.skin.joints.size() * sizeof(std::array<float, 12>))) return false;
        return true;
    }
    bool keyMatches(RetainedOnceKey key) const noexcept { return m && key == m->clock.key(); }
    HRESULT cancelEarly() noexcept
    {
        if (!m) return S_OK;
        const auto hr = m->earlyTextures.cancelUnsubmitted();
        if (hr != S_OK) { m->uncertain = true; poisonOwners(hr); }
        return hr;
    }
    void poisonOwners(HRESULT reason) noexcept
    {
        if (!m) return;
        m->geometry.poison(reason);
        // Keep the original cache pointer: earlyTextures can be moved-from
        // after adoption, but uncertain Execute still poisons BOTH owners.
        if (m->cache) m->cache->queue().poisonUncertainSubmission(reason);
    }
    HRESULT stop(HRESULT failure, RetainedOnceFailure reason, bool uncertain = false) noexcept
    {
        if (!m) return E_UNEXPECTED;
        if (m->phase == RetainedOnceResult::Failed)
        {
            if (uncertain && !m->uncertain) { m->uncertain = true; poisonOwners(failure); }
            return m->failure;
        }
        m->phase = RetainedOnceResult::Failed; m->reason = reason;
        m->failure = FAILED(failure) ? failure : E_FAIL; m->closing = true;
        if (uncertain) { m->uncertain = true; poisonOwners(m->failure); }
        else (void)cancelEarly();
        // Actual close is explicit. In particular a submitted renderer/its
        // bindings must remain alive until its real DIRECT completion.
        return m->failure;
    }
    HRESULT freshness(std::uint64_t epoch, std::uint64_t frame) noexcept
    {
        const auto check = m->clock.advance(m->clock.key(), epoch, frame);
        if (check == NativeOnceCheck::StaleEpoch) return stop(E_ABORT, RetainedOnceFailure::StaleEpoch);
        if (check == NativeOnceCheck::Expired) return stop(HRESULT_FROM_WIN32(WAIT_TIMEOUT), RetainedOnceFailure::Expired);
        if (check != NativeOnceCheck::Ready) return stop(E_INVALIDARG, RetainedOnceFailure::ReversedFrame);
        if (!m->inbox->enabled() || m->inbox->epoch() != m->clock.key().deviceEpoch ||
            m->inbox->generation() != m->inboxGeneration) return stop(E_ABORT, RetainedOnceFailure::Reset);
        const auto cache = m->cache->telemetry();
        if (cache.poisoned) return stop(E_FAIL, RetainedOnceFailure::Poisoned);
        if (!cache.active || cache.closing) return stop(E_ABORT, RetainedOnceFailure::Closing);
        for (const auto& texture : m->source.textures())
            // The frame cache pump can already have consumed the Remove event.
            // Check its durable logical tombstone, not current publication N.
            if (m->inbox->pendingStatus(texture.resource, m->clock.key().deviceEpoch) == TextureCopyMiss::Removed ||
                !m->cache->retainedResourceValid(texture.resource, m->clock.key().deviceEpoch))
                return stop(E_ABORT, RetainedOnceFailure::Removed);
        return S_OK;
    }
public:
    static constexpr std::uint64_t maxRetainedCpuBytes = 64ull * 1024 * 1024;
    static constexpr std::uint64_t maxTextureBytes = 32ull * 1024 * 1024;
    static constexpr std::size_t maxSourceDraws = 8, maxTextures = 16;
    RetainedGrassOnceRequest() = default;
    RetainedGrassOnceRequest(const RetainedGrassOnceRequest&) = delete;
    RetainedGrassOnceRequest& operator=(const RetainedGrassOnceRequest&) = delete;
    ~RetainedGrassOnceRequest()
    {
        // No late callbacks/GPU cleanup. Explicit close is mandatory; poison
        // and forgotten close keep source, early leases and packet together.
        if (m) (void)m.release();
    }

    // selectedSourceDrawCount counts selected original draws (<=8), not the
    // entire scanned pool nor texture-expanded native draws (<=2048).
    HRESULT accept(ID3D12Device* device, ID3D12CommandQueue* queue, NativeCopyTextureCache& cache,
        ViewerTextureInbox& inbox, RetainedOnceKey key, std::uint64_t start, std::uint64_t frame,
        std::uint64_t deadline, std::size_t selectedSourceDrawCount, const GrassSnapshot& source,
        const GrassFrameView& view, const TerrainLightingParameters* lighting = nullptr,
        GrassGeometryCache* geometryCache = nullptr) noexcept
    {
        if (m) return HRESULT_FROM_WIN32(ERROR_BUSY);
        mCreationFailure = E_INVALIDARG;
        NativeOnceClock clock;
        if (clock.arm(key, start, frame, deadline) != NativeOnceCheck::Ready || !device || !queue ||
            !selectedSourceDrawCount || selectedSourceDrawCount > maxSourceDraws || !source.ready() ||
            source.identity().resource != key.ownerId || source.draws().empty() ||
            source.draws().size() > GrassSnapshot::maxDraws || source.textures().empty() ||
            source.textures().size() > maxTextures || !view.valid(source.draws().size()) ||
            (lighting && !lighting->valid())) return mCreationFailure;
        if (!cache.matchesConsumerQueue(queue) || cache.consumerKey().deviceEpoch != key.deviceEpoch ||
            !inbox.enabled() || inbox.epoch() != key.deviceEpoch) return mCreationFailure;
        if (geometryCache && (!geometryCache->matchesConsumerQueue(queue) ||
            geometryCache->deviceEpoch() != key.deviceEpoch)) return mCreationFailure;
        std::uint64_t bytes = 0;
        if (!payloadBytes(source, view, bytes)) { mCreationFailure = E_OUTOFMEMORY; return mCreationFailure; }
        try
        {
            auto candidate = std::make_unique<State>();
            candidate->clock = clock; candidate->cache = &cache; candidate->inbox = &inbox;
            candidate->inboxGeneration = inbox.generation();
            candidate->selectedSourceDrawCount = selectedSourceDrawCount; candidate->retainedCpuBytes = bytes;
            // Freeze exact N BEFORE a later frame can publish N+1. These leases
            // are adopted by the real renderer; no later cache.view(N) lookup.
            HRESULT hr = candidate->earlyTextures.create(cache, source.textures());
            if (hr == S_OK) hr = candidate->earlyTextures.acquire();
            if (hr != S_OK) { mCreationFailure = hr == S_FALSE ? E_PENDING : hr; return mCreationFailure; }
            candidate->source = source; candidate->view = view;
            if (lighting) { candidate->lighting = *lighting; candidate->hasLighting = true; }
            auto config = GrassGeometryCopyPacket::defaultConfig(); config.deviceEpoch = key.deviceEpoch;
            hr = geometryCache ? candidate->geometry.createCached(*geometryCache, candidate->source,
                key.kind == NativeOnceKind::Simple ? GrassGeometryFamily::Simple : GrassGeometryFamily::Grass) :
                candidate->geometry.create(device, queue, candidate->source, config);
            if (hr != S_OK)
            {
                mCreationFailure = hr;
                (void)candidate->earlyTextures.cancelUnsubmitted();
                if (candidate->geometry.closeNonBlocking() != S_OK)
                {
                    candidate->phase = RetainedOnceResult::Failed; candidate->reason = RetainedOnceFailure::GeometryFailure;
                    candidate->failure = hr; candidate->closing = true; m = std::move(candidate);
                }
                return hr;
            }
            m = std::move(candidate); mCreationFailure = S_OK;
            // Catch a same-epoch reset during CPU copying, still before ANY
            // geometry Execute or actual texture read can have occurred.
            const auto accepted = freshness(key.deviceEpoch, frame);
            mCreationFailure = accepted;
            if (accepted != S_OK && closeNonBlocking() == S_OK) return accepted;
            return accepted;
        }
        catch (const std::bad_alloc&) { mCreationFailure = E_OUTOFMEMORY; return mCreationFailure; }
        catch (...) { mCreationFailure = E_FAIL; return mCreationFailure; }
    }

    HRESULT poll(RetainedOnceKey key, std::uint64_t backendEpoch, std::uint64_t frame) noexcept
    {
        if (!keyMatches(key)) return E_INVALIDARG; // Wrong caller never cancels the real owner.
        if (m->phase == RetainedOnceResult::Failed) return m->failure;
        const auto current = freshness(backendEpoch, frame);
        if (current != S_OK) return current;
        if (m->phase == RetainedOnceResult::Submitted) return S_OK;
        const auto hr = m->geometry.poll();
        if (hr == E_PENDING) { m->phase = RetainedOnceResult::Pending; return hr; }
        if (hr != S_OK) return stop(hr, RetainedOnceFailure::GeometryFailure, m->geometry.poisoned());
        m->phase = RetainedOnceResult::Ready; return S_OK;
    }
    HRESULT markSubmitted(RetainedOnceKey key) noexcept
    {
        if (!keyMatches(key)) return E_INVALIDARG;
        if (m->phase != RetainedOnceResult::Ready || m->closing || m->earlyTextures.created()) return E_UNEXPECTED;
        m->phase = RetainedOnceResult::Submitted; return S_OK;
    }
    // The finalized Once pilot reads the frozen CPU snapshot through its own
    // producer. It never reads the original COPY destination. Drop these unused
    // early GPU leases while retaining the original cache/inbox freshness gates.
    HRESULT releaseEarlyTexturesForFinalization() noexcept
    {
        if (!m || m->closing || m->phase == RetainedOnceResult::Failed ||
            m->phase == RetainedOnceResult::Submitted) return E_UNEXPECTED;
        const auto hr = cancelEarly();
        if (hr == S_OK) m->earlyTextures = NativeCopyTextureBindings{};
        return hr;
    }
    HRESULT fail(RetainedOnceKey key, HRESULT reason, bool uncertain = false) noexcept
    {
        if (!keyMatches(key)) return E_INVALIDARG;
        return stop(reason, uncertain ? RetainedOnceFailure::Poisoned : RetainedOnceFailure::RenderFailure, uncertain);
    }
    HRESULT cancel(RetainedOnceKey key) noexcept
    {
        if (!keyMatches(key)) return E_INVALIDARG;
        (void)stop(E_ABORT, RetainedOnceFailure::Cancelled); return S_OK;
    }
    HRESULT closeNonBlocking() noexcept
    {
        if (!m) return S_OK;
        m->closing = true;
        const auto cancelled = cancelEarly();
        if (cancelled != S_OK) return cancelled;
        const auto closed = m->geometry.closeNonBlocking();
        if (closed != S_OK) return closed;
        m.reset(); return S_OK;
    }
    bool created() const noexcept { return m != nullptr; }
    RetainedOnceResult status() const noexcept { return m ? m->phase : RetainedOnceResult::Inactive; }
    NativeOnceResult result() const noexcept
    {
        switch (status())
        {
        case RetainedOnceResult::Inactive: return NativeOnceResult::Inactive;
        case RetainedOnceResult::Pending: case RetainedOnceResult::Ready: return NativeOnceResult::Pending;
        case RetainedOnceResult::Submitted: return NativeOnceResult::Submitted;
        case RetainedOnceResult::Failed: return NativeOnceResult::Failed;
        }
        return NativeOnceResult::Failed;
    }
    RetainedOnceKey key() const noexcept { return m ? m->clock.key() : RetainedOnceKey{}; }
    RetainedOnceFailure failureReason() const noexcept { return m ? m->reason : RetainedOnceFailure::None; }
    HRESULT failure() const noexcept { return m ? m->failure : mCreationFailure; }
    HRESULT creationFailure() const noexcept { return mCreationFailure; }
    std::uint64_t deadline() const noexcept { return m ? m->clock.deadline() : 0; }
    std::uint64_t retainedCpuBytes() const noexcept { return m ? m->retainedCpuBytes : 0; }
    std::size_t selectedSourceDrawCount() const noexcept { return m ? m->selectedSourceDrawCount : 0; }
    const GrassSnapshot* source() const noexcept { return m ? &m->source : nullptr; }
    const GrassFrameView* view() const noexcept { return m ? &m->view : nullptr; }
    const TerrainLightingParameters* lighting() const noexcept { return m && m->hasLighting ? &m->lighting : nullptr; }
    GrassGeometryCopyPacket* geometry() noexcept { return m ? &m->geometry : nullptr; }
    NativeCopyTextureBindings* texturesForAdoption() noexcept { return m ? &m->earlyTextures : nullptr; }
};
}
