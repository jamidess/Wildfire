// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Process-local D3DBlob bytecode cache for deterministic HLSL compilations.
#pragma once
#include "firedodo_native_pso_cache.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace firedodo_native
{
struct NativeShaderCacheStats
{
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t invalidations = 0;
    std::uint64_t optionsRevision = 1;
    std::size_t liveBlobs = 0;
};

namespace detail
{
struct ShaderBytecodeCacheState
{
    std::mutex mutex;
    std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3DBlob>> cache;
    NativeShaderCacheStats stats{};
};

inline ShaderBytecodeCacheState& shaderBytecodeCacheState() noexcept
{
    static ShaderBytecodeCacheState state;
    return state;
}
}

inline void invalidateCachedD3DShaders() noexcept
{
    auto& state = detail::shaderBytecodeCacheState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.cache.clear();
    ++state.stats.invalidations;
    ++state.stats.optionsRevision;
    state.stats.liveBlobs = 0;
}

inline NativeShaderCacheStats cachedD3DShaderStats() noexcept
{
    auto& state = detail::shaderBytecodeCacheState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.stats.liveBlobs = state.cache.size();
    return state.stats;
}

inline HRESULT compileCachedD3DShader(LPCVOID pSrcData,SIZE_T SrcDataSize,LPCSTR pSourceName,
    const D3D_SHADER_MACRO* pDefines,ID3DInclude* pInclude,LPCSTR pEntrypoint,
    LPCSTR pTarget,UINT Flags1,UINT Flags2,ID3DBlob** ppCode,ID3DBlob** ppErrorMsgs)
{
    if(!pSrcData || !SrcDataSize || !pEntrypoint || !pTarget || !ppCode || pInclude)
        return (::D3DCompile)(pSrcData,SrcDataSize,pSourceName,pDefines,pInclude,
            pEntrypoint,pTarget,Flags1,Flags2,ppCode,ppErrorMsgs);
    auto& state=detail::shaderBytecodeCacheState();
    std::string key;
    key.reserve(SrcDataSize+128);
    key.append(reinterpret_cast<const char*>(&Flags1),sizeof(Flags1));
    key.append(reinterpret_cast<const char*>(&Flags2),sizeof(Flags2));
    if(pSourceName)key.append(pSourceName);
    key.push_back('\0');
    key.append(pEntrypoint);key.push_back('\0');
    key.append(pTarget);key.push_back('\0');
    if(pDefines)
    {
        for(const D3D_SHADER_MACRO* macro=pDefines;macro->Name || macro->Definition;++macro)
        {
            if(macro->Name)key.append(macro->Name);
            key.push_back('=');
            if(macro->Definition)key.append(macro->Definition);
            key.push_back('\0');
        }
    }
    key.push_back('\0');
    key.append(static_cast<const char*>(pSrcData),SrcDataSize);
    std::uint64_t capturedRevision=0;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        capturedRevision=state.stats.optionsRevision;
        key.append(reinterpret_cast<const char*>(&capturedRevision),sizeof(capturedRevision));
        const auto found=state.cache.find(key);
        if(found!=state.cache.end() && found->second)
        {
            ++state.stats.hits;
            state.stats.liveBlobs=state.cache.size();
            if(ppErrorMsgs)*ppErrorMsgs=nullptr;
            *ppCode=found->second.Get();
            (*ppCode)->AddRef();
            return S_OK;
        }
    }
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    const HRESULT hr=(::D3DCompile)(pSrcData,SrcDataSize,pSourceName,pDefines,pInclude,
        pEntrypoint,pTarget,Flags1,Flags2,&code,ppErrorMsgs);
    if(SUCCEEDED(hr) && code)
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        ++state.stats.misses;
        if(state.stats.optionsRevision==capturedRevision)
        {
            if(state.cache.size()>=1024)state.cache.clear();
            state.cache[std::move(key)]=code;
        }
        state.stats.liveBlobs=state.cache.size();
        *ppCode=code.Detach();
        return hr;
    }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        ++state.stats.misses;
    }
    *ppCode=code.Detach();
    return hr;
}
}
#ifndef D3DCompile
#define D3DCompile firedodo_native::compileCachedD3DShader
#endif
