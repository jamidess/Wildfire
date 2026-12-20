// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Read-only observation of the actual linked probe UBO binding. No buffer
// binding, allocation, payload read, texture access or GL dependency is needed.
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace firedodo_native
{
struct ProbeUniformBufferObservation
{
    bool captured=false;
    int blockBytes=0,binding=-1;
    std::uint32_t buffer=0;
    std::int64_t indexedStart=0,indexedSize=0;
    int allocationBytes=0;
    std::uint64_t effectiveBytes=0;
    void clear() { *this={}; }
    bool valid() const
    {
        return captured && blockBytes>0 && binding>=0 && buffer && indexedStart==0 && indexedSize>=0 &&
            allocationBytes>=blockBytes && effectiveBytes>=static_cast<std::uint64_t>(blockBytes) &&
            effectiveBytes<=static_cast<std::uint64_t>(allocationBytes) &&
            effectiveBytes==static_cast<std::uint64_t>(indexedSize?indexedSize:allocationBytes);
    }
};

template<class Api>
bool captureProbeUniformBufferBinding(Api& api,std::uint32_t program,std::uint32_t blockIndex,
    std::uint32_t expectedBuffer,std::size_t cpuBytes,
    ProbeUniformBufferObservation& output,std::string& diagnostic)
{
    output.clear(); diagnostic.clear();
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(!program || blockIndex==0xffffffffu || !expectedBuffer || !cpuBytes ||
       cpuBytes>static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return fail("probe-ubo-invalid-expected-metadata");
    if(!api.glGetActiveUniformBlockiv || !api.glGetIntegerv || !api.glGetIntegeri_v ||
       !api.glGetInteger64i_v || !api.glGetNamedBufferParameteriv || !api.glGetError)
        return fail("probe-ubo-missing-entry-point");
    try
    {
        if(api.glGetError()!=0) return fail("probe-ubo-upstream-error");
        int blockBytes=0,binding=-1,bindingLimit=0;
        api.glGetActiveUniformBlockiv(program,blockIndex,0x8a40,&blockBytes); // BLOCK_DATA_SIZE
        api.glGetActiveUniformBlockiv(program,blockIndex,0x8a3f,&binding); // BLOCK_BINDING
        api.glGetIntegerv(0x8a2f,&bindingLimit); // MAX_UNIFORM_BUFFER_BINDINGS
        if(api.glGetError()!=0) return fail("probe-ubo-block-query-error");
        if(blockBytes<=0 || static_cast<std::size_t>(blockBytes)>cpuBytes ||
           binding<0 || bindingLimit<=0 || binding>=bindingLimit)
            return fail("probe-ubo-block-layout-or-binding");

        int bound=0;
        std::int64_t start=-1,size=-1;
        api.glGetIntegeri_v(0x8a28,static_cast<std::uint32_t>(binding),&bound); // BUFFER_BINDING
        api.glGetInteger64i_v(0x8a29,static_cast<std::uint32_t>(binding),&start); // BUFFER_START
        api.glGetInteger64i_v(0x8a2a,static_cast<std::uint32_t>(binding),&size); // BUFFER_SIZE
        if(api.glGetError()!=0) return fail("probe-ubo-binding-query-error");
        if(bound<=0 || static_cast<std::uint32_t>(bound)!=expectedBuffer)
            return fail("probe-ubo-buffer-identity");
        if(start!=0 || size<0) return fail("probe-ubo-buffer-layout-or-range");

        int allocationBytes=0;
        api.glGetNamedBufferParameteriv(expectedBuffer,0x8764,&allocationBytes); // GL_BUFFER_SIZE
        if(api.glGetError()!=0) return fail("probe-ubo-allocation-query-error");
        // BindBufferBase may report indexed size zero: its effective range is
        // the complete named allocation. BindBufferRange cannot establish a
        // zero-sized range. Both forms still require this exact manager object,
        // sufficient linked-block storage, and the complete CPU allocation.
        if(allocationBytes<=0 || static_cast<std::size_t>(allocationBytes)!=cpuBytes ||
           (size!=0 && (size<blockBytes || size>allocationBytes)))
            return fail("probe-ubo-buffer-layout-or-range");

        ProbeUniformBufferObservation result;
        result.captured=true; result.blockBytes=blockBytes; result.binding=binding;
        result.buffer=expectedBuffer; result.indexedStart=start; result.indexedSize=size;
        result.allocationBytes=allocationBytes;
        result.effectiveBytes=static_cast<std::uint64_t>(size?size:allocationBytes);
        output=result;
        return true;
    }
    catch(...) { return fail("probe-ubo-api-exception"); }
}
}
