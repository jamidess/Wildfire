// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_copy_texture_cache.h"
#include <cstring>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Render-thread descriptor borrows. Every recorded read has an unsealed cache
// lease; only the actual DIRECT submit may seal it. This is not a COM owner or
// a replacement for keeping the descriptor heap/command owner alive as well.
class NativeCopyTextureBindings
{
    struct Binding
    {
        std::uint64_t resource=0,revision=0;
        NativeCopyTextureView view{};
        NativeCopyConsumerLease lease{};
        D3D12_SAMPLER_DESC sampler{};
    };
    NativeCopyTextureCache* mCache=nullptr;
    std::vector<Binding> mBindings;
    bool mExecutionPossible=false;

    static D3D12_SAMPLER_DESC sourceSampler(const SkyTextureSnapshot& source) noexcept
    {
        D3D12_SAMPLER_DESC sampler{};
        sampler.Filter=skyTextureNativeFilter(source.filter);
        const auto address=[](SkyTextureWrap wrap) {
            return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        sampler.AddressU=address(source.u); sampler.AddressV=address(source.v);
        sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sampler.MaxAnisotropy=1;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
        sampler.MaxLOD=skyTextureNativeMaxLOD(source.filter,source.mips.size()); return sampler;
    }
    bool hasLeases() const noexcept
    {
        for(const auto& binding:mBindings) if(binding.lease.valid()) return true;
        return false;
    }
    void abandon() noexcept
    {
        if(!mCache || !hasLeases()) return;
        if(mExecutionPossible) mCache->queue().poisonUncertainSubmission();
        else (void)cancelUnsubmitted();
    }
    void transition(ID3D12GraphicsCommandList* list,D3D12_RESOURCE_STATES from,
        D3D12_RESOURCE_STATES to) const
    {
        for(const auto& binding:mBindings)
        {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={binding.view.texture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
            list->ResourceBarrier(1,&barrier);
        }
    }
public:
    NativeCopyTextureBindings()=default;
    NativeCopyTextureBindings(const NativeCopyTextureBindings&)=delete;
    NativeCopyTextureBindings& operator=(const NativeCopyTextureBindings&)=delete;
    ~NativeCopyTextureBindings() { abandon(); }
    NativeCopyTextureBindings(NativeCopyTextureBindings&& other) noexcept
        :mCache(std::exchange(other.mCache,nullptr)),mBindings(std::move(other.mBindings)),
         mExecutionPossible(std::exchange(other.mExecutionPossible,false)) {}
    NativeCopyTextureBindings& operator=(NativeCopyTextureBindings&& other) noexcept
    {
        if(this!=&other)
        {
            abandon();
            mCache=std::exchange(other.mCache,nullptr);
            mBindings=std::move(other.mBindings);
            mExecutionPossible=std::exchange(other.mExecutionPossible,false);
        }
        return *this;
    }
    HRESULT create(NativeCopyTextureCache& cache,const std::vector<SkyTextureSnapshot>& sources)
    {
        if(mCache || sources.empty()) return E_UNEXPECTED;
        std::vector<Binding> candidate;
        candidate.reserve(sources.size());
        for(const auto& source:sources)
        {
            Binding binding;
            binding.resource=source.resource; binding.revision=source.revision;
            NativeCopyTextureTicket ticket;
            const HRESULT hr=cache.view(source.resource,source.revision,ticket,binding.view);
            if(hr!=S_OK) return hr==S_FALSE?E_PENDING:hr;
            binding.sampler=sourceSampler(source);
            candidate.push_back(std::move(binding));
        }
        mCache=&cache; mBindings=std::move(candidate); return S_OK;
    }
    bool created() const noexcept { return mCache!=nullptr; }
    bool acquired() const noexcept
    {
        if(!mCache || mBindings.empty() || mExecutionPossible) return false;
        for(const auto& binding:mBindings) if(!binding.lease.valid()) return false;
        return true;
    }
    bool preparedFor(const std::vector<SkyTextureSnapshot>& sources) const noexcept
    {
        if(!acquired() || sources.size()!=mBindings.size()) return false;
        for(std::size_t i=0;i<sources.size();++i)
        {
            const auto& source=sources[i]; const auto& binding=mBindings[i];
            const auto sampler=sourceSampler(source);
            if(source.validate()!=SkyTextureCheck::Ready || source.resource!=binding.resource ||
               source.revision!=binding.revision || std::memcmp(&sampler,&binding.sampler,sizeof(sampler))) return false;
        }
        return true;
    }
    NativeCopyTextureCache* cache() const noexcept { return mCache; }
    const NativeCopyTextureView& view(std::size_t index) const { return mBindings.at(index).view; }
    const D3D12_SAMPLER_DESC& sampler(std::size_t index) const { return mBindings.at(index).sampler; }

    HRESULT acquire()
    {
        if(!mCache || hasLeases() || mExecutionPossible) return E_UNEXPECTED;
        for(auto& binding:mBindings)
        {
            NativeCopyTextureView actual;
            HRESULT hr=mCache->acquire(binding.resource,binding.revision,binding.lease,actual);
            // A descriptor was built for this exact physical version. Never
            // silently rebind it to a new publication while recording.
            if(hr==S_OK && (actual.ticket.owner!=binding.view.ticket.owner ||
                actual.ticket.serial!=binding.view.ticket.serial)) hr=E_UNEXPECTED;
            if(hr!=S_OK)
            {
                (void)cancelUnsubmitted();
                return hr==S_FALSE?E_PENDING:hr;
            }
            binding.view=actual;
        }
        return S_OK;
    }
    HRESULT cancelUnsubmitted() noexcept
    {
        if(mExecutionPossible) return E_UNEXPECTED;
        HRESULT result=S_OK;
        for(auto& binding:mBindings)
        {
            if(!binding.lease.valid()) continue;
            const HRESULT hr=mCache->cancel(binding.lease);
            if(FAILED(hr)) result=hr;
            else binding.lease={};
        }
        return result;
    }
    void beginReads(ID3D12GraphicsCommandList* list) const
    {
        transition(list,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    void endReads(ID3D12GraphicsCommandList* list) const
    {
        transition(list,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
    }
    // Mark BEFORE calling any operation which may Execute. Close/Signal failure
    // after this mark is conservatively uncertain and must never cancel leases.
    void executionPossible() noexcept { if(mCache) mExecutionPossible=true; }
    HRESULT sealSubmitted() noexcept
    {
        if(!mCache) return S_OK;
        if(!mExecutionPossible) return E_UNEXPECTED;
        for(auto& binding:mBindings)
        {
            if(!binding.lease.valid()) continue;
            CompletionPoint actual;
            const HRESULT hr=mCache->seal(binding.lease,actual);
            if(FAILED(hr)) { mCache->queue().poisonUncertainSubmission(hr); return hr; }
            binding.lease={};
        }
        mExecutionPossible=false; return S_OK;
    }
    void poison(HRESULT reason) noexcept
    {
        if(mCache) mCache->queue().poisonUncertainSubmission(reason);
    }
};
}
